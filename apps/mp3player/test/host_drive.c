/*
 * host_drive.c — scripted host test for apps/mp3player (not shipped).
 *
 *   apps/mp3player/test/run.sh
 *
 * An in-memory card with user/music and the app's music/ fallback, a mock audio
 * service that can be paused "by a call", error or vanish, settings that survive
 * a relaunch, and a widget/canvas recorder. It asserts the library states, the
 * whole transport, the two-second repaint rule, both audio-absent hosts and the
 * persisted track/position/volume/route.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../app.c"

/* ---------------------------------------------------------------- console */

static int g_failures;
static int g_checks;

static void Check(bool ok, const char* what) {
    ++g_checks;
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) {
        ++g_failures;
    }
}

static void Note(const char* text) { printf("      %s\n", text); }

/* --------------------------------------------------------------- fake card */

typedef struct {
    char path[192];
    bool used;
    bool is_dir;
    int64_t size;
} F;

static F g_fs[160];

static void FsReset(void) { memset(g_fs, 0, sizeof(g_fs)); }

static F* Find(const char* path) {
    if (path == NULL) {
        return NULL;
    }
    for (int i = 0; i < (int)(sizeof(g_fs) / sizeof(g_fs[0])); ++i) {
        if (g_fs[i].used && strcmp(g_fs[i].path, path) == 0) {
            return &g_fs[i];
        }
    }
    return NULL;
}

static F* Create(const char* path, bool dir) {
    F* f = Find(path);
    if (f != NULL) {
        return f;
    }
    for (int i = 0; i < (int)(sizeof(g_fs) / sizeof(g_fs[0])); ++i) {
        if (!g_fs[i].used) {
            memset(&g_fs[i], 0, sizeof(g_fs[i]));
            snprintf(g_fs[i].path, sizeof(g_fs[i].path), "%s", path);
            g_fs[i].used = true;
            g_fs[i].is_dir = dir;
            return &g_fs[i];
        }
    }
    return NULL;
}

static void Mkdir(const char* path) {
    char part[192];
    int32_t len = (int32_t)strlen(path);
    for (int32_t i = 1; i <= len; ++i) {
        if (i == len || path[i] == '/') {
            if (i >= (int32_t)sizeof(part)) {
                break;
            }
            memcpy(part, path, (size_t)i);
            part[i] = '\0';
            Create(part, true);
        }
    }
}

static void Put(const char* path, int64_t size) {
    char parent[192];
    snprintf(parent, sizeof(parent), "%s", path);
    char* slash = strrchr(parent, '/');
    if (slash != NULL) {
        *slash = '\0';
        Mkdir(parent);
    }
    F* f = Create(path, false);
    if (f != NULL) {
        f->size = size;
    }
}

static void Del(const char* path) {
    F* f = Find(path);
    if (f != NULL) {
        memset(f, 0, sizeof(*f));
    }
}

/* --------------------------------------------------------------- settings */

typedef struct {
    char key[32];
    char value[192];
    bool used;
} S;

static S g_settings[48];

static void SettingsReset(void) { memset(g_settings, 0, sizeof(g_settings)); }

static bool SettingsGetRaw(const char* key, char* out, int32_t cap) {
    for (int i = 0; i < (int)(sizeof(g_settings) / sizeof(g_settings[0])); ++i) {
        if (g_settings[i].used && strcmp(g_settings[i].key, key) == 0) {
            snprintf(out, (size_t)cap, "%s", g_settings[i].value);
            return true;
        }
    }
    return false;
}

/* ---------------------------------------------------------------- widgets */

typedef struct {
    int id;
    char kind[16];
    char text[768];
    mos_event_cb cb;
    void* ctx;
    bool live;
    bool filled;
    bool enabled;
    mos_rect_t rect;
} Tw;

static Tw g_w[4000];
static int g_wn;
static void* g_key_target;
static char g_rows[64][512];
static int g_row_count;
static char g_last_toast[192];
static uint32_t g_modes[512];
static int g_mode_n;
static int g_commits;
static int g_drawn_rects;
static int g_drawn_lines;

static Tw* NewWidget(const char* kind, const char* text, mos_event_cb cb, void* ctx,
                     mos_rect_t rect) {
    if (g_wn >= (int)(sizeof(g_w) / sizeof(g_w[0]))) {
        return NULL;
    }
    Tw* w = &g_w[g_wn];
    memset(w, 0, sizeof(*w));
    w->id = g_wn++;
    snprintf(w->kind, sizeof(w->kind), "%s", kind);
    snprintf(w->text, sizeof(w->text), "%s", text != NULL ? text : "");
    w->cb = cb;
    w->ctx = ctx;
    w->live = true;
    w->enabled = true;
    w->rect = rect;
    return w;
}

static void* M_Root(void* h) {
    (void)h;
    return (void*)0x1000;
}

static void* M_Label(void* h, void* p, mos_rect_t r, const char* t) {
    (void)h;
    (void)p;
    return NewWidget("label", t, NULL, NULL, r);
}

static void* M_Button(void* h, void* p, mos_rect_t r, const char* t, mos_event_cb cb, void* c) {
    (void)h;
    (void)p;
    return NewWidget("button", t, cb, c, r);
}

static void* M_TextArea(void* h, void* p, mos_rect_t r, const char* t, uint32_t m, mos_event_cb cb,
                        void* c) {
    (void)h;
    (void)p;
    (void)m;
    return NewWidget("text_area", t, cb, c, r);
}

static void* M_List(void* h, void* p, mos_rect_t r, mos_event_cb cb, void* c) {
    (void)h;
    (void)p;
    g_row_count = 0;
    return NewWidget("list", "", cb, c, r);
}

static int32_t M_RowAdd(void* h, void* list, const char* text) {
    (void)h;
    (void)list;
    if (g_row_count < (int)(sizeof(g_rows) / sizeof(g_rows[0]))) {
        snprintf(g_rows[g_row_count], sizeof(g_rows[0]), "%s", text != NULL ? text : "");
    }
    return g_row_count++;
}

static void* M_Image(void* h, void* p, mos_rect_t r, const mos_bitmap_t* b) {
    (void)h;
    (void)p;
    (void)r;
    (void)b;
    return NULL;
}

static void* M_Canvas(void* h, void* p, mos_rect_t r, mos_event_cb cb, void* c) {
    (void)h;
    (void)p;
    return NewWidget("canvas", "", cb, c, r);
}

static void M_SetText(void* h, void* w, const char* t) {
    (void)h;
    if (w != NULL) {
        snprintf(((Tw*)w)->text, sizeof(((Tw*)w)->text), "%s", t != NULL ? t : "");
    }
}

static const char* M_GetText(void* h, void* w) {
    (void)h;
    return w != NULL ? ((Tw*)w)->text : "";
}

static void M_SetStyle(void* h, void* w, const mos_style_t* s) {
    (void)h;
    if (w != NULL) {
        ((Tw*)w)->filled = s->filled;
    }
}

static void M_SetEnabled(void* h, void* w, bool e) {
    (void)h;
    if (w != NULL) {
        ((Tw*)w)->enabled = e;
    }
}

static void M_SetVisible(void* h, void* w, bool v) {
    (void)h;
    (void)w;
    (void)v;
}

static void M_SetRect(void* h, void* w, mos_rect_t r) {
    (void)h;
    (void)w;
    (void)r;
}

static void M_Clear(void* h, void* w) {
    (void)h;
    (void)w;
}

static void M_Destroy(void* h, void* w) {
    (void)h;
    if (w != NULL) {
        ((Tw*)w)->live = false;
        if (g_key_target == w) {
            g_key_target = NULL;
        }
    }
}

static void M_Invalidate(void* h, void* w) {
    (void)h;
    (void)w;
}

static int32_t M_GetCursor(void* h, void* w) {
    (void)h;
    (void)w;
    return 0;
}

static void M_SetCursor(void* h, void* w, int32_t o) {
    (void)h;
    (void)w;
    (void)o;
}

static void M_InsertText(void* h, void* w, int32_t o, const char* t) {
    (void)h;
    (void)w;
    (void)o;
    (void)t;
}

static void M_ReplaceText(void* h, void* w, int32_t a, int32_t b, const char* t) {
    (void)h;
    (void)w;
    (void)a;
    (void)b;
    (void)t;
}

static void M_Focus(void* h, void* w) {
    (void)h;
    g_key_target = w;
}

static void M_Keyboard(void* h, void* w, bool s) {
    (void)h;
    (void)w;
    (void)s;
}

static void M_DialogMessage(void* h, const char* t, const char* x, mos_event_cb cb, void* c) {
    (void)h;
    (void)t;
    (void)x;
    (void)cb;
    (void)c;
}

static void M_DialogConfirm(void* h, const char* t, const char* x, mos_event_cb cb, void* c) {
    (void)h;
    (void)t;
    (void)x;
    int32_t answer = 1;
    if (cb != NULL) {
        cb(NULL, MOS_EVENT_SUBMIT, &answer, c);
    }
}

static void M_Toast(void* h, const char* t) {
    (void)h;
    snprintf(g_last_toast, sizeof(g_last_toast), "%s", t != NULL ? t : "");
    printf("      toast: %s\n", g_last_toast);
}

/* ---------------------------------------------------------------- metrics */

static const void* M_FontLoad(void* h, const char* n, int32_t s) {
    (void)h;
    (void)n;
    return (const void*)(intptr_t)(s > 0 ? s : 16);
}

static void M_FontFree(void* h, const void* f) {
    (void)h;
    (void)f;
}

static int32_t FontSize(const void* f) {
    intptr_t v = (intptr_t)f;
    return v > 0 && v < 200 ? (int32_t)v : 16;
}

static void M_Measure(void* h, const void* f, const char* t, int32_t max_w, int32_t* w,
                      int32_t* hh) {
    int32_t tw = (int32_t)strlen(t != NULL ? t : "") * 10;
    int32_t size = FontSize(f);
    (void)h;
    if (w != NULL) {
        *w = (max_w > 0 && tw > max_w) ? max_w : tw;
    }
    if (hh != NULL) {
        *hh = (size * 13) / 10;
    }
}

static int32_t M_Wrap(void* h, const void* f, const char* t, int32_t width, int32_t* off,
                      int32_t max) {
    (void)h;
    (void)f;
    (void)width;
    (void)off;
    (void)max;
    return (int32_t)strlen(t != NULL ? t : "") * 10 > width ? 2 : 1;
}

/* ---------------------------------------------------------------- drawing */

static void M_CClear(void* h, void* c, uint8_t level) {
    (void)h;
    (void)c;
    (void)level;
}

static void M_CPixel(void* h, void* c, int32_t x, int32_t y, uint8_t l) {
    (void)h;
    (void)c;
    (void)x;
    (void)y;
    (void)l;
}

static void M_CLine(void* h, void* c, int32_t a, int32_t b, int32_t d, int32_t e, uint8_t l) {
    (void)h;
    (void)c;
    (void)a;
    (void)b;
    (void)d;
    (void)e;
    (void)l;
    ++g_drawn_lines;
}

static void M_CRect(void* h, void* c, mos_rect_t r, uint8_t l, int32_t t, bool f) {
    (void)h;
    (void)c;
    (void)r;
    (void)l;
    (void)t;
    (void)f;
    if (f) {
        ++g_drawn_rects;
    }
}

static void M_CText(void* h, void* c, const void* f, int32_t x, int32_t y, const char* t,
                    uint8_t l) {
    (void)h;
    (void)c;
    (void)f;
    (void)x;
    (void)y;
    (void)t;
    (void)l;
}

static void M_CBlit(void* h, void* c, const mos_bitmap_t* b, int32_t x, int32_t y, uint8_t t) {
    (void)h;
    (void)c;
    (void)b;
    (void)x;
    (void)y;
    (void)t;
}

static void M_CCommit(void* h, void* c) {
    (void)h;
    (void)c;
    ++g_commits;
}

static void M_DisplayRefresh(void* h, uint32_t mode) {
    (void)h;
    if (g_mode_n < (int)(sizeof(g_modes) / sizeof(g_modes[0]))) {
        g_modes[g_mode_n++] = mode;
    }
}

/* ---------------------------------------------------------------- storage */

static void* M_FOpen(void* h, const char* p, uint32_t flags) {
    (void)h;
    (void)flags;
    F* f = Find(p);
    if (f == NULL || f->is_dir) {
        return NULL;
    }
    return (void*)f;
}

static int32_t M_FRead(void* h, void* fp, void* b, uint32_t n) {
    (void)h;
    (void)fp;
    (void)b;
    (void)n;
    return 0;
}

static int32_t M_FWrite(void* h, void* fp, const void* b, uint32_t n) {
    (void)h;
    (void)fp;
    (void)b;
    (void)n;
    return 0;
}

static int32_t M_FSeek(void* h, void* fp, int64_t o, int w) {
    (void)h;
    (void)fp;
    (void)o;
    (void)w;
    return 0;
}

static int64_t M_FSize(void* h, void* fp) {
    (void)h;
    return fp != NULL ? ((F*)fp)->size : 0;
}

static void M_FClose(void* h, void* fp) {
    (void)h;
    (void)fp;
}

static mos_result_t M_FTrunc(void* h, const char* p, int64_t s) {
    (void)h;
    (void)p;
    (void)s;
    return MOS_OK;
}

static mos_result_t M_FRemove(void* h, const char* p) {
    (void)h;
    Del(p);
    return MOS_OK;
}

static mos_result_t M_FRename(void* h, const char* a, const char* b) {
    (void)h;
    (void)a;
    (void)b;
    return MOS_OK;
}

static bool DirectChild(const char* dir, const char* path, const char** name) {
    int32_t dl = (int32_t)strlen(dir);
    if (dl == 0) {
        if (strchr(path, '/') != NULL) {
            return false;
        }
        *name = path;
        return true;
    }
    if (strncmp(path, dir, (size_t)dl) != 0 || path[dl] != '/') {
        return false;
    }
    const char* rest = path + dl + 1;
    if (*rest == '\0' || strchr(rest, '/') != NULL) {
        return false;
    }
    *name = rest;
    return true;
}

static void JsonName(char* out, size_t cap, const char* s) {
    size_t w = 0;
    for (int32_t i = 0; s[i] != '\0' && w + 8 < cap;) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x80) {
            if (c == '"' || c == '\\') {
                out[w++] = '\\';
            }
            out[w++] = (char)c;
            ++i;
            continue;
        }
        uint32_t cp = 0;
        int32_t step = 1;
        if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1Fu;
            step = 2;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0Fu;
            step = 3;
        } else if ((c & 0xF8) == 0xF0) {
            cp = c & 0x07u;
            step = 4;
        } else {
            cp = c;
        }
        for (int32_t k = 1; k < step; ++k) {
            cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3Fu);
        }
        if (cp > 0xFFFFu) {
            cp -= 0x10000u;
            w += (size_t)snprintf(out + w, cap - w, "\\u%04x\\u%04x",
                                  0xD800u + (cp >> 10), 0xDC00u + (cp & 0x3FFu));
        } else {
            w += (size_t)snprintf(out + w, cap - w, "\\u%04x", cp);
        }
        i += step;
    }
    out[w] = '\0';
}

static bool g_legacy_dir;

static int32_t M_DirList(void* h, const char* path, void* out, uint32_t max) {
    (void)h;
    char json[8192];
    int32_t n = 0;
    bool first = true;
    F* dir = Find(path);
    if (dir == NULL || !dir->is_dir) {
        return MOS_ERR_IO;
    }
    json[n++] = '[';
    for (int i = 0; i < (int)(sizeof(g_fs) / sizeof(g_fs[0])); ++i) {
        const char* name = NULL;
        if (!g_fs[i].used) {
            continue;
        }
        if (strcmp(g_fs[i].path, path) == 0 || !DirectChild(path, g_fs[i].path, &name)) {
            continue;
        }
        if (!first) {
            json[n++] = ',';
        }
        first = false;
        char escaped[512];
        JsonName(escaped, sizeof(escaped), name);
        if (g_legacy_dir) {
            n += snprintf(json + n, sizeof(json) - (size_t)n,
                          "{\"name\":\"%s\",\"dir\":%s,\"size\":%d}", escaped,
                          g_fs[i].is_dir ? "true" : "false", (int)g_fs[i].size);
        } else {
            n += snprintf(json + n, sizeof(json) - (size_t)n,
                          "{\"name\":\"%s\",\"type\":\"%s\",\"size\":%d}", escaped,
                          g_fs[i].is_dir ? "dir" : "file", (int)g_fs[i].size);
        }
        if (n > (int32_t)sizeof(json) - 64) {
            break;
        }
    }
    json[n++] = ']';
    if ((uint32_t)n > max) {
        n = (int32_t)max - 1;
    }
    for (int32_t i = 0; i < n; ++i) {
        ((char*)out)[i] = json[i];
    }
    ((char*)out)[n] = '\0';
    return n;
}

static mos_result_t M_SharedRead(void* h, const char* p, void* b, uint32_t n, uint32_t* r) {
    (void)h;
    (void)p;
    (void)b;
    (void)n;
    if (r != NULL) {
        *r = 0;
    }
    return MOS_OK;
}

static int32_t M_DirCreate(void* h, const char* p) {
    (void)h;
    Mkdir(p);
    return MOS_OK;
}

/* ---------------------------------------------------------------- system */

static int64_t M_Time(void* h) {
    (void)h;
    return 1797300000;
}

static int32_t M_Battery(void* h) {
    (void)h;
    return 88;
}

static void M_Notify(void* h, const char* t, const char* x) {
    (void)h;
    (void)t;
    (void)x;
}

static void M_Vibrate(void* h, uint32_t ms) {
    (void)h;
    (void)ms;
}

static void M_KeepAwake(void* h, bool on) {
    (void)h;
    (void)on;
}

static void M_Exit(void* h, int32_t c) {
    (void)h;
    (void)c;
}

static bool M_SetGet(void* h, const char* k, char* o, uint32_t n) {
    (void)h;
    return SettingsGetRaw(k, o, (int32_t)n);
}

static bool M_SetSet(void* h, const char* k, const char* v) {
    (void)h;
    for (int i = 0; i < (int)(sizeof(g_settings) / sizeof(g_settings[0])); ++i) {
        if (g_settings[i].used && strcmp(g_settings[i].key, k) == 0) {
            snprintf(g_settings[i].value, sizeof(g_settings[i].value), "%s", v);
            return true;
        }
    }
    for (int i = 0; i < (int)(sizeof(g_settings) / sizeof(g_settings[0])); ++i) {
        if (!g_settings[i].used) {
            g_settings[i].used = true;
            snprintf(g_settings[i].key, sizeof(g_settings[i].key), "%s", k);
            snprintf(g_settings[i].value, sizeof(g_settings[i].value), "%s", v);
            return true;
        }
    }
    return false;
}

static void* M_TaskSpawn(void* h, void (*fn)(void*), void* a, const char* n, uint32_t s,
                         int32_t p) {
    (void)h;
    (void)fn;
    (void)a;
    (void)n;
    (void)s;
    (void)p;
    return (void*)0x2222; /* started; the test drives TickOnce() directly */
}

static void M_TaskJoin(void* h, void* t) {
    (void)h;
    (void)t;
}

static void* M_Mutex(void* h) {
    (void)h;
    return NULL;
}

static bool M_Lock(void* h, void* m, uint32_t t) {
    (void)h;
    (void)m;
    (void)t;
    return true;
}

static void M_Unlock(void* h, void* m) {
    (void)h;
    (void)m;
}

static void M_Sleep(void* h, uint32_t ms) {
    (void)h;
    (void)ms;
}

static int32_t M_Http(void* h, const char* m, const char* u, const char* hd, const uint8_t* b,
                      uint32_t l, void (*cb)(void*, const uint8_t*, uint32_t), void* c) {
    (void)h;
    (void)m;
    (void)u;
    (void)hd;
    (void)b;
    (void)l;
    (void)cb;
    (void)c;
    return MOS_ERR_UNSUPPORTED;
}

static int32_t M_HttpEx(void* h, const char* m, const char* u, const char* hd, const uint8_t* b,
                        uint32_t l, uint32_t t, int32_t* s,
                        void (*cb)(void*, const uint8_t*, uint32_t), void* c) {
    (void)h;
    (void)m;
    (void)u;
    (void)hd;
    (void)b;
    (void)l;
    (void)t;
    (void)cb;
    (void)c;
    if (s != NULL) {
        *s = 0;
    }
    return MOS_ERR_UNSUPPORTED;
}

static int32_t M_SharedAt(void* h, const char* p, int64_t o, void* b, uint32_t n, uint32_t* r) {
    (void)h;
    (void)p;
    (void)o;
    (void)b;
    (void)n;
    if (r != NULL) {
        *r = 0;
    }
    return MOS_OK;
}

static bool M_SecSet(void* h, const char* k, const char* v) {
    (void)h;
    (void)k;
    (void)v;
    return true;
}

static bool M_SecGet(void* h, const char* k, char* o, uint32_t n) {
    (void)h;
    (void)k;
    (void)o;
    (void)n;
    return false;
}

static bool M_SecRemove(void* h, const char* k) {
    (void)h;
    (void)k;
    return true;
}

static int32_t M_FontCount(void* h) {
    (void)h;
    return 1;
}

static const char* M_FontName(void* h, int32_t i) {
    (void)h;
    return i == 0 ? "Montserrat" : NULL;
}

static bool M_FontAvail(void* h, const char* n) {
    (void)h;
    return n != NULL && strcmp(n, "Montserrat") == 0;
}

/* ------------------------------------------------------------- audio mock */

typedef struct {
    uint32_t count;
    uint32_t index;
    char paths[MOS_AUDIO_QUEUE_MAX_ENTRIES][MOS_AUDIO_QUEUE_PATH_MAX + 1];
    char titles[MOS_AUDIO_QUEUE_MAX_ENTRIES][MOS_AUDIO_QUEUE_TITLE_MAX + 1];
} MockQueue;

typedef struct {
    mos_audio_state_t state;
    uint32_t pos;
    uint32_t duration;
    int32_t volume;
    uint32_t route;
    char track[192];
    bool fail_play;
    int32_t fail_rc;
    int play_calls;
    int pause_calls;
    int resume_calls;
    int stop_calls;
    int seek_calls;
    int volume_calls;
    int route_calls;
    int32_t last_seek;
    int32_t last_volume;
    uint32_t last_route;

    /* Service-owned session mock (P1-03a contract). */
    uint32_t s_source;
    uint32_t s_state; /* requested MOS_AUDIO_PLAYBACK_PLAYING/PAUSED/IDLE */
    bool s_ready;
    bool s_error;
    char s_error_text[MOS_AUDIO_SESSION_ERROR_MAX + 1];
    uint32_t s_route;
    int32_t s_volume;
    uint32_t s_pos;
    uint32_t s_dur;
    uint32_t s_interruptions;
    char s_path[MOS_AUDIO_SESSION_PATH_MAX + 1];
    char s_title[MOS_AUDIO_SESSION_TITLE_MAX + 1];
    bool s_user_paused;
    bool s_remembered;
    uint32_t s_revision;
    char r_path[MOS_AUDIO_SESSION_PATH_MAX + 1];
    char r_title[MOS_AUDIO_SESSION_TITLE_MAX + 1];
    uint32_t r_pos;
    uint32_t r_dur;
    bool r_user_paused;
    int play_session_calls;
    int restore_calls;
    int info_calls;
    int next_calls;
    int prev_calls;
    bool fail_pause;
    bool fail_resume;
    bool fail_stop;
    bool fail_seek;
    bool fail_volume;
    bool fail_route;
    bool fail_session_play;
    bool fail_restore;
    bool fail_session_info;

    /* Service-owned queue mock (P1-03c). */
    MockQueue music_q;
    MockQueue book_q;
    int queue_set_calls;
    int queue_start_calls;
    int queue_info_calls;
    uint32_t next_accepted;
    uint32_t prev_accepted;
    bool fail_queue_set;
    bool fail_queue_start;
    bool fail_queue_info;
    bool s_pending_error;
    char s_pending_error_text[MOS_AUDIO_SESSION_ERROR_MAX + 1];
    uint32_t r_q_index;
} MockAudio;

static MockQueue* QueueFor(MockAudio* m, uint32_t source) {
    if (source == MOS_AUDIO_SOURCE_MUSIC) {
        return &m->music_q;
    }
    if (source == MOS_AUDIO_SOURCE_BOOK) {
        return &m->book_q;
    }
    return NULL;
}

static MockAudio g_audio_mock;

static void AudioReset(void) {
    memset(&g_audio_mock, 0, sizeof(g_audio_mock));
    g_audio_mock.state = MOS_AUDIO_IDLE;
    g_audio_mock.duration = 180000;
    g_audio_mock.volume = 60;
    g_audio_mock.route = MOS_AUDIO_ROUTE_LOCAL;
    g_audio_mock.s_route = MOS_AUDIO_ROUTE_LOCAL;
    g_audio_mock.s_volume = 60;
    g_audio_mock.s_revision = 1;
}

/* Seed an active Music session. ready=false exercises observed STARTING. */
static void SessionMusic(const char* path, const char* title, uint32_t state, uint32_t pos,
                         uint32_t dur, bool ready) {
    g_audio_mock.s_source = MOS_AUDIO_SOURCE_MUSIC;
    g_audio_mock.s_state = state;
    g_audio_mock.s_ready = ready;
    g_audio_mock.s_error = false;
    g_audio_mock.s_error_text[0] = '\0';
    g_audio_mock.s_pos = pos;
    g_audio_mock.s_dur = dur;
    g_audio_mock.s_user_paused = state == MOS_AUDIO_PLAYBACK_PAUSED;
    g_audio_mock.s_remembered = false;
    g_audio_mock.s_interruptions = 0;
    snprintf(g_audio_mock.s_path, sizeof(g_audio_mock.s_path), "%s", path);
    snprintf(g_audio_mock.s_title, sizeof(g_audio_mock.s_title), "%s", title);
    ++g_audio_mock.s_revision;
}

static void SessionRemember(const char* path, const char* title, uint32_t pos, uint32_t dur,
                            bool user_paused) {
    snprintf(g_audio_mock.r_path, sizeof(g_audio_mock.r_path), "%s", path);
    snprintf(g_audio_mock.r_title, sizeof(g_audio_mock.r_title), "%s", title);
    g_audio_mock.r_pos = pos;
    g_audio_mock.r_dur = dur;
    g_audio_mock.r_user_paused = user_paused;
    g_audio_mock.s_remembered = true;
}

static bool QueueEntryMissing(const char* path) {
    return path == NULL || Find(path) == NULL || strstr(path, ".bad") != NULL ||
           strstr(path, "missing") != NULL;
}

/* Accepted queue activation: the observed session moves to this entry; a
 * missing entry is reported as observed ERROR on the next poll, without
 * skipping it or changing the queue index. */
static bool ActivateQueuedEntry(MockAudio* m, uint32_t source, uint32_t index) {
    MockQueue* q = QueueFor(m, source);
    if (q == NULL || q->count == 0 || index >= q->count) {
        return false;
    }
    if (source == MOS_AUDIO_SOURCE_BOOK && m->s_source == MOS_AUDIO_SOURCE_MUSIC) {
        snprintf(m->r_path, sizeof(m->r_path), "%s", m->s_path);
        snprintf(m->r_title, sizeof(m->r_title), "%s", m->s_title);
        m->r_pos = m->s_pos;
        m->r_dur = m->s_dur;
        m->r_user_paused = m->s_user_paused;
        m->r_q_index = m->music_q.index;
        m->s_remembered = true;
    }
    if (source == MOS_AUDIO_SOURCE_MUSIC) {
        memset(m->r_path, 0, sizeof(m->r_path));
        memset(m->r_title, 0, sizeof(m->r_title));
        m->r_pos = 0;
        m->r_dur = 0;
        m->r_user_paused = false;
        m->s_remembered = false;
    }
    q->index = index;
    m->s_source = source;
    m->s_state = MOS_AUDIO_PLAYBACK_PLAYING;
    m->s_ready = false;
    m->s_error = false;
    m->s_error_text[0] = '\0';
    m->s_pending_error = QueueEntryMissing(q->paths[index]);
    m->s_pending_error_text[0] = '\0';
    if (m->s_pending_error) {
        snprintf(m->s_pending_error_text, sizeof(m->s_pending_error_text),
                 "cannot open queue entry");
    }
    m->s_pos = 0;
    m->s_dur = 180000;
    m->s_user_paused = false;
    snprintf(m->s_path, sizeof(m->s_path), "%s", q->paths[index]);
    snprintf(m->s_title, sizeof(m->s_title), "%s", q->titles[index]);
    ++m->s_revision;
    return true;
}

static void SessionOther(uint32_t source, const char* path, const char* title, uint32_t state) {
    g_audio_mock.s_source = source;
    g_audio_mock.s_state = state;
    g_audio_mock.s_ready = true;
    g_audio_mock.s_error = false;
    g_audio_mock.s_error_text[0] = '\0';
    g_audio_mock.s_pos = 0;
    g_audio_mock.s_dur = 1000;
    g_audio_mock.s_user_paused = state == MOS_AUDIO_PLAYBACK_PAUSED;
    snprintf(g_audio_mock.s_path, sizeof(g_audio_mock.s_path), "%s", path);
    snprintf(g_audio_mock.s_title, sizeof(g_audio_mock.s_title), "%s", title);
    ++g_audio_mock.s_revision;
}

static int32_t M_AudioPlay(void* h, const char* path, uint32_t flags) {
    (void)h;
    (void)flags;
    ++g_audio_mock.play_calls;
    if (g_audio_mock.fail_play) {
        return g_audio_mock.fail_rc;
    }
    snprintf(g_audio_mock.track, sizeof(g_audio_mock.track), "%s", path);
    g_audio_mock.state = MOS_AUDIO_PLAYING;
    g_audio_mock.pos = 0;
    return MOS_OK;
}

static int32_t MockFailure(void) {
    return g_audio_mock.fail_rc != MOS_OK ? g_audio_mock.fail_rc : MOS_ERR_IO;
}

static int32_t M_AudioPause(void* h) {
    (void)h;
    ++g_audio_mock.pause_calls;
    if (g_audio_mock.fail_pause) {
        return MockFailure();
    }
    g_audio_mock.state = MOS_AUDIO_PAUSED;
    if (g_audio_mock.s_source != MOS_AUDIO_SOURCE_NONE) {
        if (g_audio_mock.s_error) {
            return MOS_ERR_IO;
        }
        if (g_audio_mock.s_interruptions != 0) {
            g_audio_mock.s_user_paused = true;
        }
        g_audio_mock.s_state = MOS_AUDIO_PLAYBACK_PAUSED;
        g_audio_mock.s_user_paused = true;
        ++g_audio_mock.s_revision;
    }
    return MOS_OK;
}

static int32_t M_AudioResume(void* h) {
    (void)h;
    ++g_audio_mock.resume_calls;
    if (g_audio_mock.fail_resume) {
        return MockFailure();
    }
    g_audio_mock.state = MOS_AUDIO_PLAYING;
    if (g_audio_mock.s_source != MOS_AUDIO_SOURCE_NONE) {
        if (g_audio_mock.s_error) {
            return MOS_ERR_IO;
        }
        if (g_audio_mock.s_interruptions != 0) {
            return MOS_ERR_BUSY;
        }
        g_audio_mock.s_state = MOS_AUDIO_PLAYBACK_PLAYING;
        g_audio_mock.s_user_paused = false;
        ++g_audio_mock.s_revision;
    }
    return MOS_OK;
}

static int32_t M_AudioStop(void* h) {
    (void)h;
    ++g_audio_mock.stop_calls;
    if (g_audio_mock.fail_stop) {
        return MockFailure();
    }
    g_audio_mock.state = MOS_AUDIO_IDLE;
    g_audio_mock.pos = 0;
    if (g_audio_mock.s_source != MOS_AUDIO_SOURCE_NONE) {
        uint32_t route = g_audio_mock.s_route;
        int32_t volume = g_audio_mock.s_volume;
        memset(&g_audio_mock.s_path, 0, sizeof(g_audio_mock.s_path));
        memset(&g_audio_mock.s_title, 0, sizeof(g_audio_mock.s_title));
        g_audio_mock.s_source = MOS_AUDIO_SOURCE_NONE;
        g_audio_mock.s_state = MOS_AUDIO_PLAYBACK_IDLE;
        g_audio_mock.s_ready = false;
        g_audio_mock.s_error = false;
        g_audio_mock.s_error_text[0] = '\0';
        g_audio_mock.s_pending_error = false;
        g_audio_mock.s_pending_error_text[0] = '\0';
        g_audio_mock.s_pos = 0;
        g_audio_mock.s_dur = 0;
        g_audio_mock.s_user_paused = false;
        g_audio_mock.s_route = route;
        g_audio_mock.s_volume = volume;
        ++g_audio_mock.s_revision;
    }
    return MOS_OK;
}

static int32_t M_AudioSeek(void* h, uint32_t ms) {
    (void)h;
    ++g_audio_mock.seek_calls;
    if (g_audio_mock.fail_seek) {
        return MockFailure();
    }
    if (g_audio_mock.s_source != MOS_AUDIO_SOURCE_NONE) {
        if (g_audio_mock.s_state == MOS_AUDIO_PLAYBACK_IDLE || g_audio_mock.s_error) {
            return MOS_ERR_INVALID;
        }
        if (g_audio_mock.s_interruptions != 0) {
            return MOS_ERR_BUSY;
        }
        if (g_audio_mock.s_dur != 0 && ms > g_audio_mock.s_dur) {
            ms = g_audio_mock.s_dur;
        }
        g_audio_mock.s_pos = ms;
        ++g_audio_mock.s_revision;
    }
    g_audio_mock.pos = ms;
    g_audio_mock.last_seek = (int32_t)ms;
    return MOS_OK;
}

static int32_t M_AudioVolume(void* h, int32_t percent) {
    (void)h;
    ++g_audio_mock.volume_calls;
    if (g_audio_mock.fail_volume) {
        return MockFailure();
    }
    g_audio_mock.volume = percent;
    g_audio_mock.s_volume = percent;
    g_audio_mock.last_volume = percent;
    return MOS_OK;
}

static int32_t M_AudioRoute(void* h, uint32_t route) {
    (void)h;
    ++g_audio_mock.route_calls;
    if (g_audio_mock.fail_route) {
        return MockFailure();
    }
    if (g_audio_mock.s_interruptions != 0) {
        return MOS_ERR_BUSY;
    }
    g_audio_mock.route = route;
    g_audio_mock.s_route = route;
    g_audio_mock.last_route = route;
    return MOS_OK;
}

static int32_t M_AudioInfo(void* h, mos_audio_info_t* out) {
    (void)h;
    if (out == NULL) {
        return MOS_ERR_INVALID;
    }
    if (g_audio_mock.s_source != MOS_AUDIO_SOURCE_NONE) {
        if (g_audio_mock.s_error) {
            out->state = MOS_AUDIO_ERROR;
        } else if (!g_audio_mock.s_ready) {
            out->state = MOS_AUDIO_IDLE;
        } else if (g_audio_mock.s_state == MOS_AUDIO_PLAYBACK_PLAYING) {
            out->state = MOS_AUDIO_PLAYING;
        } else if (g_audio_mock.s_state == MOS_AUDIO_PLAYBACK_PAUSED) {
            out->state = MOS_AUDIO_PAUSED;
        } else {
            out->state = MOS_AUDIO_IDLE;
        }
        out->position_ms = g_audio_mock.s_pos;
        out->duration_ms = g_audio_mock.s_dur;
        out->route = g_audio_mock.s_route;
        out->volume = g_audio_mock.s_volume;
        out->track = g_audio_mock.s_path;
        out->source_rate = 44100;
        out->output_rate = 44100;
        return MOS_OK;
    }
    out->state = g_audio_mock.state;
    out->position_ms = g_audio_mock.pos;
    out->duration_ms = g_audio_mock.duration;
    out->source_rate = 44100;
    out->output_rate = 44100;
    out->route = g_audio_mock.route;
    out->volume = g_audio_mock.volume;
    out->track = g_audio_mock.track;
    return MOS_OK;
}

/* ------------------------------------------------------- session mock */

static int32_t M_AudioPlaySession(void* h, const char* path, const char* title, uint32_t source,
                                  uint32_t flags) {
    char derived[MOS_AUDIO_SESSION_TITLE_MAX + 1];
    (void)h;
    (void)flags;
    ++g_audio_mock.play_session_calls;
    if (g_audio_mock.fail_session_play) {
        return MockFailure();
    }
    if (path == NULL || path[0] == '\0') {
        return MOS_ERR_INVALID;
    }
    if (g_audio_mock.s_interruptions != 0) {
        return MOS_ERR_BUSY;
    }
    if (source != MOS_AUDIO_SOURCE_MUSIC) {
        if (g_audio_mock.s_source == MOS_AUDIO_SOURCE_MUSIC) {
            snprintf(g_audio_mock.r_path, sizeof(g_audio_mock.r_path), "%s", g_audio_mock.s_path);
            snprintf(g_audio_mock.r_title, sizeof(g_audio_mock.r_title), "%s",
                     g_audio_mock.s_title);
            g_audio_mock.r_pos = g_audio_mock.s_pos;
            g_audio_mock.r_dur = g_audio_mock.s_dur;
            g_audio_mock.r_user_paused = g_audio_mock.s_user_paused;
            g_audio_mock.r_q_index = g_audio_mock.music_q.index;
            g_audio_mock.s_remembered = true;
        }
    } else {
        memset(g_audio_mock.r_path, 0, sizeof(g_audio_mock.r_path));
        memset(g_audio_mock.r_title, 0, sizeof(g_audio_mock.r_title));
        g_audio_mock.r_pos = 0;
        g_audio_mock.r_dur = 0;
        g_audio_mock.r_user_paused = false;
        g_audio_mock.s_remembered = false;
    }
    /* A direct single-track play clears that source's owned queue. */
    if (source == MOS_AUDIO_SOURCE_MUSIC) {
        memset(&g_audio_mock.music_q, 0, sizeof(g_audio_mock.music_q));
    } else if (source == MOS_AUDIO_SOURCE_BOOK) {
        memset(&g_audio_mock.book_q, 0, sizeof(g_audio_mock.book_q));
    }
    g_audio_mock.s_pending_error = false;
    g_audio_mock.s_pending_error_text[0] = '\0';
    if (title == NULL || title[0] == '\0') {
        const char* base = strrchr(path, '/');
        base = base != NULL ? base + 1 : path;
        snprintf(derived, sizeof(derived), "%s", base);
        title = derived;
    }
    g_audio_mock.s_source = source;
    g_audio_mock.s_state = MOS_AUDIO_PLAYBACK_PLAYING;
    g_audio_mock.s_ready = false;
    g_audio_mock.s_error = false;
    g_audio_mock.s_error_text[0] = '\0';
    g_audio_mock.s_pos = 0;
    g_audio_mock.s_dur = 180000;
    g_audio_mock.s_user_paused = false;
    snprintf(g_audio_mock.s_path, sizeof(g_audio_mock.s_path), "%s", path);
    snprintf(g_audio_mock.s_title, sizeof(g_audio_mock.s_title), "%s", title);
    ++g_audio_mock.s_revision;
    return MOS_OK;
}

static mos_result_t M_AudioSessionInfo(void* h, mos_audio_session_t* out, uint32_t out_size) {
    mos_audio_session_t snap;
    (void)h;
    ++g_audio_mock.info_calls;
    if (g_audio_mock.fail_session_info) {
        return (mos_result_t)MockFailure();
    }
    if (out == NULL || out_size < (uint32_t)sizeof(mos_audio_session_t)) {
        return MOS_ERR_INVALID;
    }
    if (out->version != MOS_AUDIO_SESSION_VERSION) {
        return MOS_ERR_UNSUPPORTED;
    }
    if (out->struct_size != (uint32_t)sizeof(mos_audio_session_t) ||
        out->struct_size != out_size) {
        return MOS_ERR_INVALID;
    }
    memset(&snap, 0, sizeof(snap));
    snap.struct_size = (uint32_t)sizeof(snap);
    snap.version = MOS_AUDIO_SESSION_VERSION;
    snap.revision = g_audio_mock.s_revision;
    snap.source = g_audio_mock.s_source;
    if (g_audio_mock.s_source == MOS_AUDIO_SOURCE_NONE) {
        snap.state = MOS_AUDIO_PLAYBACK_IDLE;
    } else if (g_audio_mock.s_error) {
        snap.state = MOS_AUDIO_PLAYBACK_ERROR;
        snprintf(snap.error, sizeof(snap.error), "%s", g_audio_mock.s_error_text);
    } else if (!g_audio_mock.s_ready) {
        snap.state = MOS_AUDIO_PLAYBACK_STARTING;
    } else {
        snap.state = g_audio_mock.s_state;
    }
    snap.route = g_audio_mock.s_route;
    snap.volume = g_audio_mock.s_volume;
    snap.position_ms = g_audio_mock.s_pos;
    snap.duration_ms = g_audio_mock.s_dur;
    snap.interruptions = g_audio_mock.s_interruptions;
    snap.next_request = g_audio_mock.next_accepted;
    snap.prev_request = g_audio_mock.prev_accepted;
    if (g_audio_mock.s_user_paused) {
        snap.flags |= MOS_AUDIO_SESSION_FLAG_USER_PAUSED;
    }
    if (g_audio_mock.s_remembered) {
        snap.flags |= MOS_AUDIO_SESSION_FLAG_MUSIC_REMEMBERED;
    }
    if (g_audio_mock.s_interruptions != 0) {
        snap.flags |= MOS_AUDIO_SESSION_FLAG_INTERRUPTED;
    }
    if (g_audio_mock.s_source != MOS_AUDIO_SOURCE_NONE && snap.state == MOS_AUDIO_PLAYBACK_IDLE &&
        g_audio_mock.s_state == MOS_AUDIO_PLAYBACK_IDLE) {
        snap.flags |= MOS_AUDIO_SESSION_FLAG_ENDED;
    }
    snprintf(snap.title, sizeof(snap.title), "%s", g_audio_mock.s_title);
    snprintf(snap.path, sizeof(snap.path), "%s", g_audio_mock.s_path);
    memcpy(out, &snap, sizeof(snap));
    /* Deterministic decoder ack: the first poll exposes STARTING, the next
     * exposes the decoded state, matching the SDK host and simulator. A queue
     * entry that cannot be opened surfaces observed ERROR after STARTING. */
    if (g_audio_mock.s_source != MOS_AUDIO_SOURCE_NONE && !g_audio_mock.s_error &&
        !g_audio_mock.s_ready) {
        g_audio_mock.s_ready = true;
        if (g_audio_mock.s_pending_error) {
            g_audio_mock.s_error = true;
            snprintf(g_audio_mock.s_error_text, sizeof(g_audio_mock.s_error_text), "%s",
                     g_audio_mock.s_pending_error_text);
            g_audio_mock.s_pending_error = false;
        }
        ++g_audio_mock.s_revision;
    }
    return MOS_OK;
}

static mos_result_t M_AudioRestoreMusic(void* h) {
    (void)h;
    ++g_audio_mock.restore_calls;
    if (g_audio_mock.fail_restore) {
        return (mos_result_t)MockFailure();
    }
    if (!g_audio_mock.s_remembered) {
        return MOS_ERR_INVALID;
    }
    if (g_audio_mock.s_interruptions != 0) {
        return MOS_ERR_BUSY;
    }
    g_audio_mock.s_source = MOS_AUDIO_SOURCE_MUSIC;
    g_audio_mock.s_state = g_audio_mock.r_user_paused ? MOS_AUDIO_PLAYBACK_PAUSED
                                                       : MOS_AUDIO_PLAYBACK_PLAYING;
    g_audio_mock.s_ready = false;
    g_audio_mock.s_error = false;
    g_audio_mock.s_error_text[0] = '\0';
    g_audio_mock.s_pending_error = false;
    g_audio_mock.s_pending_error_text[0] = '\0';
    g_audio_mock.s_pos = g_audio_mock.r_pos;
    g_audio_mock.s_dur = g_audio_mock.r_dur;
    g_audio_mock.s_user_paused = g_audio_mock.r_user_paused;
    if (g_audio_mock.music_q.count > 0 && g_audio_mock.r_q_index < g_audio_mock.music_q.count) {
        g_audio_mock.music_q.index = g_audio_mock.r_q_index;
    }
    snprintf(g_audio_mock.s_path, sizeof(g_audio_mock.s_path), "%s", g_audio_mock.r_path);
    snprintf(g_audio_mock.s_title, sizeof(g_audio_mock.s_title), "%s", g_audio_mock.r_title);
    memset(g_audio_mock.r_path, 0, sizeof(g_audio_mock.r_path));
    memset(g_audio_mock.r_title, 0, sizeof(g_audio_mock.r_title));
    g_audio_mock.r_pos = 0;
    g_audio_mock.r_dur = 0;
    g_audio_mock.r_user_paused = false;
    g_audio_mock.s_remembered = false;
    ++g_audio_mock.s_revision;
    return MOS_OK;
}

static int32_t M_AudioQueueSet(void* h, const mos_audio_queue_t* queue, uint32_t queue_size,
                               uint32_t source, uint32_t flags) {
    MockQueue* q;
    MockQueue next;
    (void)h;
    ++g_audio_mock.queue_set_calls;
    if (g_audio_mock.fail_queue_set) {
        return MockFailure();
    }
    if (queue == NULL || queue_size < (uint32_t)sizeof(mos_audio_queue_t) ||
        queue->struct_size != (uint32_t)sizeof(mos_audio_queue_t) ||
        queue->struct_size != queue_size) {
        return MOS_ERR_INVALID;
    }
    if (queue->version != MOS_AUDIO_QUEUE_VERSION) {
        return MOS_ERR_UNSUPPORTED;
    }
    if (source < (uint32_t)MOS_AUDIO_SOURCE_MUSIC || source > (uint32_t)MOS_AUDIO_SOURCE_VOICE ||
        flags != 0 || queue->count > MOS_AUDIO_QUEUE_MAX_ENTRIES ||
        (queue->count > 0 && queue->start_index >= queue->count)) {
        return MOS_ERR_INVALID;
    }
    if (source == MOS_AUDIO_SOURCE_VOICE) {
        return MOS_ERR_UNSUPPORTED;
    }
    q = QueueFor(&g_audio_mock, source);
    if (q == NULL) {
        return MOS_ERR_UNSUPPORTED;
    }
    if (g_audio_mock.s_interruptions != 0) {
        return MOS_ERR_BUSY;
    }
    memset(&next, 0, sizeof(next));
    next.count = queue->count;
    next.index = queue->count > 0 ? queue->start_index : 0;
    for (uint32_t i = 0; i < queue->count; ++i) {
        const char* title = queue->titles[i];
        if (queue->paths[i][0] == '\0' ||
            strlen(queue->paths[i]) > MOS_AUDIO_QUEUE_PATH_MAX ||
            strlen(title) > MOS_AUDIO_QUEUE_TITLE_MAX) {
            return MOS_ERR_INVALID;
        }
        snprintf(next.paths[i], sizeof(next.paths[i]), "%s", queue->paths[i]);
        if (title[0] == '\0') {
            mp3_stem(mp3_basename(queue->paths[i]), next.titles[i],
                     (int32_t)sizeof(next.titles[i]));
        } else {
            snprintf(next.titles[i], sizeof(next.titles[i]), "%s", title);
        }
    }
    *q = next;
    return MOS_OK;
}

static int32_t M_AudioQueueStart(void* h, uint32_t source, uint32_t index) {
    MockQueue* q;
    (void)h;
    ++g_audio_mock.queue_start_calls;
    if (g_audio_mock.fail_queue_start) {
        return MockFailure();
    }
    if (source < (uint32_t)MOS_AUDIO_SOURCE_MUSIC || source > (uint32_t)MOS_AUDIO_SOURCE_VOICE) {
        return MOS_ERR_INVALID;
    }
    if (source == MOS_AUDIO_SOURCE_VOICE) {
        return MOS_ERR_UNSUPPORTED;
    }
    q = QueueFor(&g_audio_mock, source);
    if (q == NULL || q->count == 0 || index >= q->count) {
        return MOS_ERR_INVALID;
    }
    if (g_audio_mock.s_interruptions != 0) {
        return MOS_ERR_BUSY;
    }
    return ActivateQueuedEntry(&g_audio_mock, source, index) ? MOS_OK : MOS_ERR_INVALID;
}

static mos_result_t M_AudioQueueInfo(void* h, mos_audio_queue_info_t* out, uint32_t out_size) {
    mos_audio_queue_info_t snap;
    MockQueue* q;
    (void)h;
    ++g_audio_mock.queue_info_calls;
    if (g_audio_mock.fail_queue_info) {
        return MOS_ERR_IO;
    }
    if (out == NULL || out_size < (uint32_t)sizeof(mos_audio_queue_info_t)) {
        return MOS_ERR_INVALID;
    }
    if (out->version != MOS_AUDIO_QUEUE_VERSION) {
        return MOS_ERR_UNSUPPORTED;
    }
    if (out->struct_size != (uint32_t)sizeof(mos_audio_queue_info_t) ||
        out->struct_size != out_size) {
        return MOS_ERR_INVALID;
    }
    memset(&snap, 0, sizeof(snap));
    snap.struct_size = (uint32_t)sizeof(snap);
    snap.version = MOS_AUDIO_QUEUE_VERSION;
    snap.source = g_audio_mock.s_source;
    q = QueueFor(&g_audio_mock, g_audio_mock.s_source);
    if (q != NULL) {
        snap.count = q->count;
        snap.index = q->index;
    }
    *out = snap;
    return MOS_OK;
}

static mos_result_t M_AudioNextPrev(bool next) {
    MockQueue* q = QueueFor(&g_audio_mock, g_audio_mock.s_source);
    uint32_t target;
    if (next) {
        ++g_audio_mock.next_calls;
    } else {
        ++g_audio_mock.prev_calls;
    }
    if (q == NULL || q->count == 0) {
        return MOS_ERR_UNSUPPORTED;
    }
    if (g_audio_mock.s_interruptions != 0) {
        return MOS_ERR_BUSY;
    }
    if (next ? (q->index + 1 >= q->count) : (q->index == 0)) {
        return MOS_ERR_INVALID;
    }
    target = next ? q->index + 1 : q->index - 1;
    if (!ActivateQueuedEntry(&g_audio_mock, g_audio_mock.s_source, target)) {
        return MOS_ERR_INVALID;
    }
    if (next) {
        ++g_audio_mock.next_accepted;
    } else {
        ++g_audio_mock.prev_accepted;
    }
    return MOS_OK;
}

static mos_result_t M_AudioNext(void* h) {
    (void)h;
    return M_AudioNextPrev(true);
}

static mos_result_t M_AudioPrev(void* h) {
    (void)h;
    return M_AudioNextPrev(false);
}

/* ------------------------------------------------------------------- API */

static struct mos_api g_api = {
    .abi_version = MOS_ABI_VERSION,
    .struct_size = sizeof(struct mos_api),
    .caps = MOS_CAP_UI | MOS_CAP_CANVAS | MOS_CAP_FONTS | MOS_CAP_TOUCH | MOS_CAP_KEYBOARD |
            MOS_CAP_STORAGE | MOS_CAP_TASKS | MOS_CAP_DIALOGS | MOS_CAP_NOTIFY | MOS_CAP_AUDIO,
    .language = "en-US",
    .width = 684,
    .height = 1216,
    .host_context = NULL,
    .root = M_Root,
    .label = M_Label,
    .button = M_Button,
    .text_area = M_TextArea,
    .list = M_List,
    .list_row_add = M_RowAdd,
    .image = M_Image,
    .canvas = M_Canvas,
    .set_text = M_SetText,
    .get_text = M_GetText,
    .set_style = M_SetStyle,
    .set_enabled = M_SetEnabled,
    .set_visible = M_SetVisible,
    .set_rect = M_SetRect,
    .clear = M_Clear,
    .destroy = M_Destroy,
    .invalidate = M_Invalidate,
    .get_cursor = M_GetCursor,
    .set_cursor = M_SetCursor,
    .insert_text = M_InsertText,
    .replace_text = M_ReplaceText,
    .focus = M_Focus,
    .show_keyboard = M_Keyboard,
    .dialog_message = M_DialogMessage,
    .dialog_confirm = M_DialogConfirm,
    .toast = M_Toast,
    .font_load = M_FontLoad,
    .font_free = M_FontFree,
    .text_measure = M_Measure,
    .text_wrap = M_Wrap,
    .canvas_clear = M_CClear,
    .canvas_pixel = M_CPixel,
    .canvas_line = M_CLine,
    .canvas_rect = M_CRect,
    .canvas_text = M_CText,
    .canvas_blit = M_CBlit,
    .canvas_commit = M_CCommit,
    .file_open = M_FOpen,
    .file_read = M_FRead,
    .file_write = M_FWrite,
    .file_seek = M_FSeek,
    .file_size = M_FSize,
    .file_close = M_FClose,
    .file_truncate = M_FTrunc,
    .file_remove = M_FRemove,
    .file_rename = M_FRename,
    .dir_list = M_DirList,
    .shared_read = M_SharedRead,
    .time_epoch = M_Time,
    .battery_percent = M_Battery,
    .notify = M_Notify,
    .vibrate = M_Vibrate,
    .keep_awake = M_KeepAwake,
    .exit = M_Exit,
    .setting_get = M_SetGet,
    .setting_set = M_SetSet,
    .task_spawn = M_TaskSpawn,
    .task_join = M_TaskJoin,
    .mutex_create = M_Mutex,
    .mutex_lock = M_Lock,
    .mutex_unlock = M_Unlock,
    .sleep_ms = M_Sleep,
    .http_request = M_Http,
    .display_refresh = M_DisplayRefresh,
    .dir_create = M_DirCreate,
    .shared_read_at = M_SharedAt,
    .secret_set = M_SecSet,
    .secret_get = M_SecGet,
    .secret_remove = M_SecRemove,
    .font_count = M_FontCount,
    .font_name = M_FontName,
    .font_available = M_FontAvail,
    .http_request_ex = M_HttpEx,
    .audio_play = M_AudioPlay,
    .audio_pause = M_AudioPause,
    .audio_resume = M_AudioResume,
    .audio_stop = M_AudioStop,
    .audio_seek_ms = M_AudioSeek,
    .audio_volume = M_AudioVolume,
    .audio_route = M_AudioRoute,
    .audio_info = M_AudioInfo,
};

static struct mos_api g_api_noaudio;
static struct mos_api g_api_nullplay;
static struct mos_api g_api_noinfo;
static struct mos_api g_api_noseek;
static struct mos_api g_api_novolroute;
static struct mos_api g_api_session;
static struct mos_api g_api_session_land;
static struct mos_api g_api_session_nocap;
static struct mos_api g_api_session_short;
static struct mos_api g_api_session_noinfo;
static struct mos_api g_api_session_noplay;
static struct mos_api g_api_session_norestore;
static struct mos_api g_api_session_nocapaudio;
static struct mos_api g_api_queue;
static struct mos_api g_api_queue_land;
static struct mos_api g_api_queue_nocap;
static struct mos_api g_api_queue_short;
static struct mos_api g_api_queue_missingset;
static struct mos_api g_api_queue_missingnext;

static void SetupApis(void) {
    g_api_noaudio = g_api;
    g_api_noaudio.caps &= ~MOS_CAP_AUDIO;

    g_api_nullplay = g_api;
    g_api_nullplay.audio_play = NULL;

    g_api_noinfo = g_api;
    g_api_noinfo.audio_info = NULL;

    g_api_noseek = g_api;
    g_api_noseek.audio_seek_ms = NULL;

    g_api_novolroute = g_api;
    g_api_novolroute.audio_volume = NULL;
    g_api_novolroute.audio_route = NULL;

    g_api_session = g_api;
    g_api_session.caps |= MOS_CAP_AUDIO_SESSION;
    g_api_session.audio_play_session = M_AudioPlaySession;
    g_api_session.audio_session_info = M_AudioSessionInfo;
    g_api_session.audio_restore_music = M_AudioRestoreMusic;
    g_api_session.audio_next = M_AudioNext;
    g_api_session.audio_prev = M_AudioPrev;

    g_api_session_land = g_api_session;
    g_api_session_land.width = 800;
    g_api_session_land.height = 524;

    /* Session fields present but the capability bit is off: legacy fallback. */
    g_api_session_nocap = g_api_session;
    g_api_session_nocap.caps &= ~MOS_CAP_AUDIO_SESSION;

    /* Short table: even the capability bit is advertised, but the appended
     * fields are outside struct_size. The app must not read them. */
    g_api_session_short = g_api;
    g_api_session_short.caps |= MOS_CAP_AUDIO_SESSION;
    g_api_session_short.struct_size = (uint32_t)offsetof(struct mos_api, audio_play_session);

    /* Session capability bit but the observe hook is missing: fallback. */
    g_api_session_noinfo = g_api_session;
    g_api_session_noinfo.audio_session_info = NULL;

    /* Session play works without the legacy audio_play hook. */
    g_api_session_noplay = g_api_session;
    g_api_session_noplay.audio_play = NULL;

    /* Remembered Music cannot be restored if the hook is missing. */
    g_api_session_norestore = g_api_session;
    g_api_session_norestore.audio_restore_music = NULL;

    /* Session capability without the audio capability at all. */
    g_api_session_nocapaudio = g_api_session;
    g_api_session_nocapaudio.caps &= ~MOS_CAP_AUDIO;

    /* Queue-capable host (P1-03c): session + queue caps and all queue hooks. */
    g_api_queue = g_api_session;
    g_api_queue.caps |= MOS_CAP_AUDIO_QUEUE;
    g_api_queue.audio_queue_set = M_AudioQueueSet;
    g_api_queue.audio_queue_start = M_AudioQueueStart;
    g_api_queue.audio_queue_info = M_AudioQueueInfo;
    g_api_queue_land = g_api_queue;
    g_api_queue_land.width = 800;
    g_api_queue_land.height = 524;
    /* Queue hooks present but the queue capability bit is off. */
    g_api_queue_nocap = g_api_queue;
    g_api_queue_nocap.caps &= ~MOS_CAP_AUDIO_QUEUE;
    /* Short table: the queue capability is advertised but the queue fields
     * fall outside struct_size, so the app must not read/call them. */
    g_api_queue_short = g_api_session;
    g_api_queue_short.caps |= MOS_CAP_AUDIO_QUEUE;
    g_api_queue_short.struct_size = (uint32_t)offsetof(struct mos_api, audio_queue_set);
    g_api_queue_missingset = g_api_queue;
    g_api_queue_missingset.audio_queue_set = NULL;
    g_api_queue_missingnext = g_api_queue;
    g_api_queue_missingnext.audio_next = NULL;
}

/* ---------------------------------------------------------------- helpers */

static Tw* FindLive(const char* kind, const char* needle) {
    Tw* found = NULL;
    for (int i = 0; i < g_wn; ++i) {
        if (!g_w[i].live || strcmp(g_w[i].kind, kind) != 0) {
            continue;
        }
        if (needle == NULL || strstr(g_w[i].text, needle) != NULL) {
            found = &g_w[i];
        }
    }
    return found;
}

static bool AnyLabel(const char* needle) { return FindLive("label", needle) != NULL; }

static bool LabelIs(const char* text) {
    for (int i = 0; i < g_wn; ++i) {
        if (g_w[i].live && strcmp(g_w[i].kind, "label") == 0 && strcmp(g_w[i].text, text) == 0) {
            return true;
        }
    }
    return false;
}

static bool AnyButton(const char* text) { return FindLive("button", text) != NULL; }

static bool ButtonFilled(const char* text) {
    Tw* b = FindLive("button", text);
    return b != NULL && b->filled;
}

static bool ButtonEnabled(const char* text) {
    Tw* b = FindLive("button", text);
    return b != NULL && b->enabled;
}

static bool RowContains(const char* needle) {
    for (int i = 0; i < g_row_count; ++i) {
        if (strstr(g_rows[i], needle) != NULL) {
            return true;
        }
    }
    return false;
}

static bool RowIs(int index, const char* needle) {
    return index >= 0 && index < g_row_count && strstr(g_rows[index], needle) != NULL;
}

static void TapButton(const char* text) {
    Tw* b = FindLive("button", text);
    Check(b != NULL, text);
    if (b != NULL && b->cb != NULL) {
        b->cb(b, MOS_EVENT_CLICK, NULL, b->ctx);
    }
}

static void TapRow(int index) {
    Tw* list = FindLive("list", NULL);
    Check(list != NULL, "list exists");
    if (list != NULL && list->cb != NULL) {
        int32_t idx = index;
        list->cb(list, MOS_EVENT_CLICK, &idx, list->ctx);
    }
}

static void SendKey(mos_key_t key) {
    Tw* w = (Tw*)g_key_target;
    if (w == NULL || w->cb == NULL) {
        return;
    }
    mos_key_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.key = key;
    w->cb(w, MOS_EVENT_KEY, &ev, w->ctx);
}

static uint32_t LastMode(void) { return g_mode_n > 0 ? g_modes[g_mode_n - 1] : 0xFFFFFFFFu; }

static bool SettingIs(const char* key, const char* value) {
    char v[192];
    return SettingsGetRaw(key, v, (int32_t)sizeof(v)) && strcmp(v, value) == 0;
}

/* Every live button is inside the drawable area, at least 44 px in both
 * directions, and does not overlap another live button. */
static bool ButtonGeometryOk(void) {
    for (int i = 0; i < g_wn; ++i) {
        const Tw* a = &g_w[i];
        if (!a->live || strcmp(a->kind, "button") != 0) {
            continue;
        }
        if (a->rect.x < 0 || a->rect.y < 0 || a->rect.w < 44 || a->rect.h < 44 ||
            a->rect.x + a->rect.w > W || a->rect.y + a->rect.h > HGT) {
            return false;
        }
        for (int j = i + 1; j < g_wn; ++j) {
            const Tw* b = &g_w[j];
            if (!b->live || strcmp(b->kind, "button") != 0) {
                continue;
            }
            if (!(a->rect.x + a->rect.w <= b->rect.x || b->rect.x + b->rect.w <= a->rect.x ||
                  a->rect.y + a->rect.h <= b->rect.y || b->rect.y + b->rect.h <= a->rect.y)) {
                return false;
            }
        }
    }
    return true;
}

static void ResetCounters(void) {
    memset(g_w, 0, sizeof(g_w));
    g_wn = 0;
    g_key_target = NULL;
    g_row_count = 0;
    g_last_toast[0] = '\0';
    g_mode_n = 0;
    g_commits = 0;
    g_drawn_rects = 0;
    g_drawn_lines = 0;
}

static void RunApp(struct mos_api* api) {
    char* argv[1] = {(char*)api};
    DestroyWidgets();
    g_mode_n = 0;
    g_commits = 0;
    g_drawn_rects = 0;
    g_drawn_lines = 0;
    g_last_toast[0] = '\0';
    mos_app_main(1, argv);
}

static void SeedLibrary(void) {
    FsReset();
    Mkdir("user/music");
    Put("user/music/01_Intro.mp3", 4200000);
    Put("user/music/02_The_Quiet_Hour.mp3", 5200000);
    Put("user/music/notes.txt", 100);
    Put("user/music/cover.jpg", 900);
    Put("user/music/.hidden.mp3", 100);
    Mkdir("user/music/Albums");
    Put("user/music/Albums/03_Deep_Cut.mp3", 3000000);
    Put("user/music/Albums/cover.jpg", 900);
    Mkdir("user/music/Albums/More");
    Put("user/music/Albums/More/04_Nested.mp3", 1000);
    Mkdir("user/music/Long");
    for (int i = 1; i <= 19; ++i) {
        char name[96];
        snprintf(name, sizeof(name), "user/music/Long/Track_%02d.mp3", i);
        Put(name, 1000000 + i);
    }
}

/* ------------------------------------------------------------- pure tests */

static void PureTests(void) {
    mp3_dirent_t entries[4];
    bool truncated = false;
    char buf[128];

    mp3_format_time(0, buf, (int32_t)sizeof(buf));
    Check(strcmp(buf, "0:00") == 0, "time 0:00");
    mp3_format_time(67000, buf, (int32_t)sizeof(buf));
    Check(strcmp(buf, "1:07") == 0, "time 1:07");
    mp3_format_time(3723000, buf, (int32_t)sizeof(buf));
    Check(strcmp(buf, "1:02:03") == 0, "time 1:02:03");

    mp3_format_size(512, buf, (int32_t)sizeof(buf));
    Check(strcmp(buf, "512 B") == 0, "size bytes");
    mp3_format_size(12800, buf, (int32_t)sizeof(buf));
    Check(strcmp(buf, "12.5 KB") == 0, "size KB");
    mp3_format_size(4200000, buf, (int32_t)sizeof(buf));
    Check(strcmp(buf, "4.0 MB") == 0, "size MB");

    mp3_stem("01_Intro.mp3", buf, (int32_t)sizeof(buf));
    Check(strcmp(buf, "01 Intro") == 0, "stem drops extension and underscores");
    Check(mp3_is_mp3("A.MP3") && !mp3_is_mp3("A.mp4") && !mp3_is_mp3(".hidden.mp3"),
          "mp3 suffix is case-insensitive, hidden ignored");

    Check(mp3_depth("user/music") == 0 && mp3_depth("user/music/Albums") == 1,
          "folder depth");
    Check(mp3_split_root("music/Albums", buf, (int32_t)sizeof(buf)) && strcmp(buf, "music") == 0,
          "split app root");
    Check(mp3_split_root("user/music/Albums", buf, (int32_t)sizeof(buf)) &&
              strcmp(buf, "user/music") == 0,
          "split user root");

    int32_t n = mp3_dir_parse(
        "[{\"name\":\"a.mp3\",\"type\":\"file\",\"size\":12},"
        "{\"name\":\"Albums\",\"type\":\"dir\",\"size\":0}]",
        (int32_t)strlen("[{\"name\":\"a.mp3\",\"type\":\"file\",\"size\":12},"
                        "{\"name\":\"Albums\",\"type\":\"dir\",\"size\":0}]"),
        entries, 4, &truncated);
    Check(n == 2 && strcmp(entries[0].name, "a.mp3") == 0 && !entries[0].is_dir &&
              entries[0].size == 12 && entries[1].is_dir,
          "dir_list JSON: type form");

    n = mp3_dir_parse("[{\"name\":\"x\",\"dir\":true,\"size\":0},"
                      "{\"name\":\"y\",\"dir\":false,\"size\":7}]",
                      (int32_t)strlen("[{\"name\":\"x\",\"dir\":true,\"size\":0},"
                                      "{\"name\":\"y\",\"dir\":false,\"size\":7}]"),
                      entries, 4, &truncated);
    Check(n == 2 && entries[0].is_dir && !entries[1].is_dir && entries[1].size == 7,
          "dir_list JSON: legacy dir form");

    n = mp3_dir_parse("[{\"name\":\"\\u4e2d\\u6587.mp3\",\"type\":\"file\",\"size\":1},"
                      "{\"name\":\"a\\\"b\\\\c.mp3\",\"type\":\"file\",\"size\":2}]",
                      (int32_t)strlen("[{\"name\":\"\\u4e2d\\u6587.mp3\",\"type\":\"file\",\"size\":1},"
                                      "{\"name\":\"a\\\"b\\\\c.mp3\",\"type\":\"file\",\"size\":2}]"),
                      entries, 4, &truncated);
    Check(n == 2 && strcmp(entries[0].name, "\xE4\xB8\xAD\xE6\x96\x87.mp3") == 0 &&
              strcmp(entries[1].name, "a\"b\\c.mp3") == 0,
          "dir_list JSON: unicode escapes and quoted names");

    n = mp3_dir_parse("[{\"name\":\"a\",\"type\":\"file\",\"size\":1},"
                      "{\"name\":\"b\",\"type\":\"file\",\"size\":2}]",
                      (int32_t)strlen("[{\"name\":\"a\",\"type\":\"file\",\"size\":1},"
                                      "{\"name\":\"b\",\"type\":\"file\",\"size\":2}]"),
                      entries, 1, &truncated);
    Check(n == 1 && truncated, "dir_list parser reports truncation");

    mp3_clip("abcdef", buf, (int32_t)sizeof(buf), 3);
    Check(strcmp(buf, "abc...") == 0, "clip adds an ellipsis");
    Check(mp3_parse_int("-15", 0) == -15 && mp3_parse_int("x", 7) == 7, "parse int");
}

/* ---------------------------------------------------------- session tests */

static void SessionTests(void) {
    Note("session: attach, service title/path, controls");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    (void)M_SetSet(NULL, "mp3.track", "user/music/01_Intro.mp3");
    (void)M_SetSet(NULL, "mp3.position", "5");
    SessionMusic("user/music/Albums/03_Deep_Cut.mp3", "Service Owned Title",
                 MOS_AUDIO_PLAYBACK_PLAYING, 42000, 210000, true);
    ResetCounters();
    RunApp(&g_api_session);
    Check(g_has_track && strcmp(g_track_path, "user/music/Albums/03_Deep_Cut.mp3") == 0,
          "relaunch attaches to the service-owned path");
    Check(strcmp(g_track_title, "Service Owned Title") == 0,
          "relaunch uses the service-owned title, not the saved file stem");
    Check(g_playback == PLAY_PLAYING && g_position_ms == 42000,
          "relaunch reflects the observed PLAYING position");
    Check(g_audio_mock.play_session_calls == 0 && g_audio_mock.play_calls == 0,
          "attaching does not start a duplicate track");
    Check(g_audio_mock.stop_calls == 0, "attaching does not stop the session");
    Check(AnyLabel("Playing  Service Owned Title"), "the library banner shows the observed track");
    TapButton("Now playing");
    Check(g_screen == SCR_NOW && AnyLabel("Service Owned Title"),
          "the player uses the service title");
    Check(AnyLabel("Album  Albums") && AnyLabel("Folder  user/music/Albums"),
          "album and folder are derived from the service path");
    Check(AnyLabel("0:42 / 3:30"), "the observed position and duration are shown");
    TapButton("Pause");
    Check(g_audio_mock.pause_calls == 1 && g_playback == PLAY_PAUSED &&
              g_audio_mock.s_state == MOS_AUDIO_PLAYBACK_PAUSED && g_audio_mock.s_user_paused,
          "Pause reaches the session and observes PAUSED");
    Check(AnyLabel("Paused") && AnyButton("Resume"), "the UI follows the observed pause");
    TapButton("Resume");
    Check(g_audio_mock.resume_calls == 1 && g_playback == PLAY_PLAYING,
          "Resume reaches the session and observes PLAYING");
    g_audio_mock.s_pos = 50000;
    TickOnce();
    Check(AnyLabel("0:50 / 3:30"), "a tick pulls the position from the session");
    TapButton("+15s");
    Check(g_audio_mock.s_pos == 65000 && AnyLabel("1:05 / 3:30"),
          "+15s seeks through the service and reads the position back");
    TapButton("-15s");
    Check(g_audio_mock.s_pos == 50000 && AnyLabel("0:50 / 3:30"), "-15s seeks back");
    TapButton("Vol -");
    Check(g_audio_mock.s_volume == 55 && g_volume == 55 && LabelIs("55"),
          "volume reaches the service and is shown");
    Check(SettingIs("mp3.volume", "55"), "volume is persisted");
    TapButton("Vol +");
    Check(g_audio_mock.s_volume == 60 && g_volume == 60, "volume steps back");
    TapButton("Speaker");
    Check(g_audio_mock.s_route == MOS_AUDIO_ROUTE_BT && g_route == MOS_AUDIO_ROUTE_BT &&
              AnyButton("Headphones"),
          "route change reaches the service");
    Check(SettingIs("mp3.route", "headphones"), "route is persisted");
    TapButton("Headphones");
    Check(g_audio_mock.s_route == MOS_AUDIO_ROUTE_LOCAL && AnyButton("Speaker"),
          "route toggles back");
    TapButton("Stop");
    Check(g_audio_mock.stop_calls == 1 && g_audio_mock.s_source == MOS_AUDIO_SOURCE_NONE &&
              g_playback == PLAY_STOPPED,
          "explicit Stop ends the session");
    Check(AnyLabel("Stopped") && AnyButton("Play"), "the UI follows the explicit Stop");

    Note("session: observed STARTING / PLAYING and ERROR");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_session);
    Check(g_audio_mock.play_session_calls == 0 && g_audio_mock.play_calls == 0,
          "an idle session does not start a track");
    TapRow(2);
    Check(g_screen == SCR_NOW, "a library tap opens the player");
    Check(g_playback == PLAY_STARTING, "an accepted session request is STARTING, not fake PLAYING");
    Check(AnyLabel("Starting") && AnyButton("Pause"), "the player shows Starting/Pause");
    Check(g_audio_mock.play_session_calls == 1 && strcmp(g_audio_mock.s_title, "01 Intro") == 0,
          "session play receives the album title");
    Check(g_audio_mock.stop_calls == 0, "playing does not stop anything");
    TickOnce();
    Check(g_playback == PLAY_PLAYING && AnyLabel("Playing"),
          "the next poll observes PLAYING");
    TapButton("Pause");
    Check(g_audio_mock.pause_calls == 1 && AnyLabel("Paused"), "pause is observed");
    TapButton("Resume");
    Check(g_audio_mock.resume_calls == 1 && AnyLabel("Playing"), "resume is observed");
    g_audio_mock.s_error = true;
    g_audio_mock.s_ready = true;
    g_audio_mock.s_state = MOS_AUDIO_PLAYBACK_PLAYING;
    snprintf(g_audio_mock.s_error_text, sizeof(g_audio_mock.s_error_text), "cannot open MP3");
    TickOnce();
    Check(g_screen == SCR_ERROR && AnyLabel("Playback error"),
          "an observed ERROR opens the error view");
    Check(AnyLabel("cannot open MP3"), "the service-owned error text is shown");
    Check(g_audio_mock.play_session_calls == 1 && g_audio_mock.stop_calls == 0,
          "ERROR does not restart or stop the session");
    Check(g_playback == PLAY_ERROR, "the error state is reflected");
    TapButton("Back");
    Check(g_screen == SCR_LIBRARY && AnyLabel("Playback error  01 Intro"),
          "the library banner reflects the observed ERROR");

    Note("session: survives leaving, relaunch and another source");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_session);
    TapRow(2);
    TickOnce();
    Check(g_playback == PLAY_PLAYING, "the new session is playing");
    {
        int pauses = g_audio_mock.pause_calls;
        int stops = g_audio_mock.stop_calls;
        mos_app_pause(NULL);
        Check(g_audio_mock.pause_calls == pauses && g_audio_mock.stop_calls == stops,
              "leaving the app does not pause or stop the service session");
        Check(g_audio_mock.s_source == MOS_AUDIO_SOURCE_MUSIC &&
                  g_audio_mock.s_state == MOS_AUDIO_PLAYBACK_PLAYING && !g_ticker_running,
              "the service keeps playing while the app ticker is off");
    }
    mos_app_resume(NULL);
    Check(g_audio_mock.s_source == MOS_AUDIO_SOURCE_MUSIC &&
              g_audio_mock.s_state == MOS_AUDIO_PLAYBACK_PLAYING && g_playback == PLAY_PLAYING,
          "resume observes the still-playing session");
    Check(g_audio_mock.play_session_calls == 1, "resume does not duplicate the track");
    Check(g_ticker_running, "the ticker restarts on resume");
    ResetCounters();
    RunApp(&g_api_session);
    Check(g_has_track && strcmp(g_track_path, "user/music/01_Intro.mp3") == 0,
          "relaunch attaches to the active session path");
    Check(g_playback == PLAY_PLAYING, "relaunch shows the active session playing");
    Check(g_audio_mock.play_session_calls == 1 && g_audio_mock.stop_calls == 0,
          "relaunch neither restarts nor stops the session");

    Note("session: another source and remembered Music");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    SessionMusic("user/music/01_Intro.mp3", "01 Intro", MOS_AUDIO_PLAYBACK_PLAYING, 12000, 180000,
                 true);
    SessionRemember("user/music/01_Intro.mp3", "01 Intro", 12000, 180000, false);
    SessionOther(MOS_AUDIO_SOURCE_BOOK, "user/books/ch1.mp3", "Chapter One",
                 MOS_AUDIO_PLAYBACK_PLAYING);
    ResetCounters();
    RunApp(&g_api_session);
    Check(g_other_source && g_other_kind == MOS_AUDIO_SOURCE_BOOK && g_remembered,
          "the app observes the other source and remembered Music");
    Check(g_audio_mock.play_session_calls == 0 && g_audio_mock.stop_calls == 0,
          "observing another source does not start or stop anything");
    Check(AnyLabel("Audiobook Playing  Chapter One  -  Music remembered"),
          "the library banner shows the other source and remembered Music");
    TapButton("Now playing");
    Check(g_screen == SCR_NOW && AnyLabel("Audiobook") && AnyLabel("Chapter One"),
          "the session view names the observed source and title");
    Check(AnyButton("Restore music") && AnyButton("Library"), "restore and Library are offered");
    Check(!AnyButton("Pause") && !AnyButton("Stop"), "no fake Music transport is shown");
    TapButton("Restore music");
    Check(g_audio_mock.restore_calls == 1 && g_audio_mock.play_session_calls == 0 &&
              g_audio_mock.stop_calls == 0,
          "restore uses audio_restore_music and does not restart the track");
    Check(!g_other_source && !g_remembered && g_playback == PLAY_STARTING &&
              strcmp(g_track_title, "01 Intro") == 0,
          "restore is observed as STARTING with the remembered title");
    Check(AnyLabel("Starting") && AnyLabel("0:12 / 3:00"), "restore shows STARTING and saved position");
    TickOnce();
    Check(g_playback == PLAY_PLAYING && AnyLabel("Playing"), "the restored track reaches PLAYING");

    Note("session: lifecycle pause does not stop another source");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    SessionMusic("user/music/01_Intro.mp3", "01 Intro", MOS_AUDIO_PLAYBACK_PLAYING, 12000, 180000,
                 true);
    SessionRemember("user/music/01_Intro.mp3", "01 Intro", 12000, 180000, false);
    SessionOther(MOS_AUDIO_SOURCE_BOOK, "user/books/ch1.mp3", "Chapter One",
                 MOS_AUDIO_PLAYBACK_PLAYING);
    ResetCounters();
    RunApp(&g_api_session);
    mos_app_pause(NULL);
    Check(g_audio_mock.pause_calls == 0 && g_audio_mock.stop_calls == 0 &&
              g_audio_mock.s_source == MOS_AUDIO_SOURCE_BOOK,
          "a lifecycle pause never stops the other source");

    Note("session: failed restore and missing restore hook");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    SessionMusic("user/music/01_Intro.mp3", "01 Intro", MOS_AUDIO_PLAYBACK_PLAYING, 12000, 180000,
                 true);
    SessionRemember("user/music/01_Intro.mp3", "01 Intro", 12000, 180000, false);
    SessionOther(MOS_AUDIO_SOURCE_BOOK, "user/books/ch1.mp3", "Chapter One",
                 MOS_AUDIO_PLAYBACK_PLAYING);
    ResetCounters();
    RunApp(&g_api_session);
    TapButton("Now playing");
    g_audio_mock.fail_restore = true;
    g_audio_mock.fail_rc = MOS_ERR_BUSY;
    TapButton("Restore music");
    Check(g_audio_mock.restore_calls == 1 && g_other_source && g_remembered,
          "a failed restore keeps the remembered session");
    Check(strcmp(g_last_toast, "The audio service is busy.") == 0,
          "a failed restore explains why");
    g_audio_mock.fail_restore = false;

    SeedLibrary();
    SettingsReset();
    AudioReset();
    SessionMusic("user/music/01_Intro.mp3", "01 Intro", MOS_AUDIO_PLAYBACK_PLAYING, 12000, 180000,
                 true);
    SessionRemember("user/music/01_Intro.mp3", "01 Intro", 12000, 180000, false);
    SessionOther(MOS_AUDIO_SOURCE_BOOK, "user/books/ch1.mp3", "Chapter One",
                 MOS_AUDIO_PLAYBACK_PLAYING);
    ResetCounters();
    RunApp(&g_api_session_norestore);
    TapButton("Now playing");
    Check(!AnyButton("Restore music"), "no restore button without the restore hook");
    Check(AnyLabel("Restoring Music is not supported by this firmware."),
          "a missing restore hook is explained honestly");

    Note("session: remembered Music with no active source");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    SessionRemember("user/music/01_Intro.mp3", "01 Intro", 30000, 200000, true);
    ResetCounters();
    RunApp(&g_api_session);
    Check(g_remembered && !g_other_source && g_audio_mock.s_source == MOS_AUDIO_SOURCE_NONE,
          "remembered Music is observed without an active source");
    Check(AnyLabel("Music remembered - tap Now playing to restore"),
          "the library points at the restore path");
    TapButton("Now playing");
    Check(AnyLabel("Music remembered") && AnyButton("Restore music"),
          "the session view offers restore");
    TapButton("Restore music");
    Check(g_audio_mock.restore_calls == 1 && g_audio_mock.s_source == MOS_AUDIO_SOURCE_MUSIC &&
              g_playback == PLAY_STARTING,
          "remembered Music restores as observed STARTING");
    TickOnce();
    Check(g_playback == PLAY_PAUSED && AnyLabel("Paused"),
          "remembered user pause is followed on restore");
    Check(g_position_ms == 30000 && AnyLabel("0:30 / 3:20"),
          "restore keeps the remembered position");

    Note("session: legacy fallback on old and short hosts");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_session_nocap);
    TapRow(2);
    Check(g_audio_mock.play_calls == 1 && g_audio_mock.play_session_calls == 0,
          "a host without the session cap uses audio_play");
    Check(g_playback == PLAY_PLAYING, "the legacy host still shows playing");
    Check(g_audio_mock.info_calls == 0, "no session poll without the capability");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_session_short);
    TapRow(2);
    Check(g_audio_mock.play_calls == 1 && g_audio_mock.play_session_calls == 0 &&
              g_audio_mock.info_calls == 0,
          "a short API table falls back to the legacy audio group");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_session_noinfo);
    TapRow(2);
    Check(g_audio_mock.play_calls == 1 && g_audio_mock.play_session_calls == 0,
          "a missing session_info hook falls back to legacy");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_session_noplay);
    TapRow(2);
    Check(g_audio_mock.play_session_calls == 1 && g_audio_mock.play_calls == 0 &&
              g_playback == PLAY_STARTING,
          "a session host without legacy audio_play still plays");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_session_nocapaudio);
    Check(!g_audio.available, "session fields without MOS_CAP_AUDIO are unavailable");
    TapRow(2);
    Check(g_screen == SCR_ERROR && AnyLabel("Audio unavailable") &&
              g_audio_mock.play_calls == 0 && g_audio_mock.play_session_calls == 0,
          "no audio capability is explained and nothing is called");

    Note("session: failed control calls preserve state");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    SessionMusic("user/music/01_Intro.mp3", "01 Intro", MOS_AUDIO_PLAYBACK_PLAYING, 30000, 180000,
                 true);
    ResetCounters();
    RunApp(&g_api_session);
    TapButton("Now playing");
    Check(g_playback == PLAY_PLAYING && AnyLabel("0:30 / 3:00"),
          "the failure fixture starts playing");
    g_audio_mock.fail_pause = true;
    g_audio_mock.fail_rc = MOS_ERR_IO;
    TapButton("Pause");
    Check(g_playback == PLAY_PLAYING && AnyLabel("Playing") && AnyButton("Pause"),
          "a failed pause preserves playing state");
    Check(strcmp(g_last_toast, "The file could not be read from the card.") == 0,
          "a failed pause explains");
    g_audio_mock.fail_pause = false;
    TapButton("Pause");
    Check(g_playback == PLAY_PAUSED, "pause works after the failure clears");
    g_audio_mock.fail_resume = true;
    g_audio_mock.fail_rc = MOS_ERR_BUSY;
    TapButton("Resume");
    Check(g_playback == PLAY_PAUSED && AnyButton("Resume"),
          "a failed resume preserves paused state");
    Check(strcmp(g_last_toast, "The audio service is busy.") == 0, "a failed resume explains");
    g_audio_mock.fail_resume = false;
    TapButton("Resume");
    Check(g_playback == PLAY_PLAYING, "resume works after the failure clears");
    g_audio_mock.s_pos = 30000;
    TickOnce();
    g_audio_mock.fail_seek = true;
    g_audio_mock.fail_rc = MOS_ERR_IO;
    {
        int seeks = g_audio_mock.seek_calls;
        TapButton("+15s");
        Check(g_audio_mock.seek_calls == seeks + 1 && g_position_ms == 30000 &&
                  AnyLabel("0:30 / 3:00"),
              "a failed seek preserves the position");
    }
    g_audio_mock.fail_seek = false;
    g_audio_mock.fail_volume = true;
    g_audio_mock.fail_rc = MOS_ERR_IO;
    TapButton("Vol -");
    Check(g_volume == 60 && g_audio_mock.s_volume == 60 && LabelIs("60"),
          "a failed volume change preserves the value");
    g_audio_mock.fail_volume = false;
    g_audio_mock.fail_route = true;
    g_audio_mock.fail_rc = MOS_ERR_IO;
    TapButton("Speaker");
    Check(g_route == MOS_AUDIO_ROUTE_LOCAL && g_audio_mock.s_route == MOS_AUDIO_ROUTE_LOCAL &&
              AnyButton("Speaker"),
          "a failed route change preserves the route");
    g_audio_mock.fail_route = false;
    g_audio_mock.fail_stop = true;
    g_audio_mock.fail_rc = MOS_ERR_IO;
    TapButton("Stop");
    Check(g_playback == PLAY_PLAYING && g_audio_mock.s_source == MOS_AUDIO_SOURCE_MUSIC &&
              AnyButton("Stop"),
          "a failed stop preserves playback");
    g_audio_mock.fail_stop = false;
    g_audio_mock.s_pos = 90000;
    g_audio_mock.fail_session_info = true;
    g_audio_mock.fail_rc = MOS_ERR_TIMEOUT;
    TickOnce();
    Check(g_position_ms == 30000 && g_playback == PLAY_PLAYING && AnyLabel("0:30 / 3:00"),
          "a failed session_info poll preserves the last good state");
    g_audio_mock.fail_session_info = false;
    TickOnce();
    Check(g_position_ms == 90000 && AnyLabel("1:30 / 3:00"),
          "polling recovers after the failure clears");
    TapButton("Library");
    g_audio_mock.fail_session_play = true;
    g_audio_mock.fail_rc = MOS_ERR_BUSY;
    {
        int plays = g_audio_mock.play_session_calls;
        TapRow(2);
        Check(g_screen == SCR_ERROR && AnyLabel("Cannot play") &&
                  AnyLabel("The audio service is busy."),
              "a failed session play is shown honestly");
        Check(g_playback == PLAY_PLAYING && g_audio_mock.s_source == MOS_AUDIO_SOURCE_MUSIC &&
                  strcmp(g_track_path, "user/music/01_Intro.mp3") == 0 &&
                  g_audio_mock.play_session_calls == plays + 1,
              "a rejected play keeps the previously observed session");
        TapButton("Back");
        Check(g_screen == SCR_LIBRARY && AnyLabel("Playing  01 Intro"),
              "Back returns to the still-playing observed track");
    }
    g_audio_mock.fail_session_play = false;

    Note("session: local next/prev and end of track");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    SessionMusic("user/music/01_Intro.mp3", "01 Intro", MOS_AUDIO_PLAYBACK_PLAYING, 0, 180000, true);
    ResetCounters();
    RunApp(&g_api_session);
    TapButton("Now playing");
    Check(AnyLabel("2 s progress updates."),
          "the player says progress uses the 2 s ticker and Next/Prev are local");
    {
        int plays = g_audio_mock.play_session_calls;
        TapButton("Next");
        Check(g_audio_mock.play_session_calls == plays + 1 &&
                  strcmp(g_audio_mock.s_path, "user/music/02_The_Quiet_Hour.mp3") == 0,
              "Next starts the next file in the open album");
        Check(g_audio_mock.next_calls == 0 && g_audio_mock.prev_calls == 0,
              "local Next never calls audio_next");
        TapButton("Prev");
        Check(strstr(g_audio_mock.s_path, "01_Intro") != NULL, "Prev goes back locally");
        Check(g_audio_mock.next_calls == 0 && g_audio_mock.prev_calls == 0,
              "local Prev never calls audio_prev");
    }
    g_audio_mock.s_state = MOS_AUDIO_PLAYBACK_IDLE;
    g_audio_mock.s_ready = true;
    g_audio_mock.s_pos = 180000;
    {
        int plays = g_audio_mock.play_session_calls;
        TickOnce();
        Check(g_audio_mock.play_session_calls == plays + 1 &&
                  strcmp(g_audio_mock.s_path, "user/music/02_The_Quiet_Hour.mp3") == 0,
              "the end of a track starts the next file while Music is open");
    }
    SeedLibrary();
    SettingsReset();
    AudioReset();
    SessionMusic("user/music/01_Intro.mp3", "01 Intro", MOS_AUDIO_PLAYBACK_IDLE, 180000, 180000,
                 true);
    ResetCounters();
    RunApp(&g_api_session);
    Check(g_playback == PLAY_ENDED && !g_ticker_running,
          "launch observes ENDED without restarting");
    Check(g_audio_mock.play_session_calls == 0,
          "an ENDED session does not auto-start on launch");
    Check(AnyLabel("Ended  01 Intro"), "the library banner reflects ENDED");
    TapButton("Now playing");
    Check(AnyLabel("Ended") && AnyButton("Play"), "Now playing shows Ended/Play");

    Note("layout: portrait 684x1216");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    SessionMusic("user/music/Albums/03_Deep_Cut.mp3", "Deep Cut", MOS_AUDIO_PLAYBACK_PLAYING, 1000,
                 180000, true);
    ResetCounters();
    RunApp(&g_api_session);
    Check(ButtonGeometryOk(), "library buttons fit 684x1216");
    TapButton("Now playing");
    Check(ButtonGeometryOk(), "now playing buttons fit 684x1216");
    TapButton("Library");
    TapButton("Settings");
    Check(ButtonGeometryOk(), "settings buttons fit 684x1216");
    TapButton("Back");
    TapRow(2);
    g_audio_mock.s_error = true;
    g_audio_mock.s_ready = true;
    g_audio_mock.s_state = MOS_AUDIO_PLAYBACK_PLAYING;
    snprintf(g_audio_mock.s_error_text, sizeof(g_audio_mock.s_error_text), "cannot open MP3");
    TickOnce();
    Check(g_screen == SCR_ERROR && ButtonGeometryOk(), "error buttons fit 684x1216");

    Note("layout: landscape 800x524");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    SessionMusic("user/music/Albums/03_Deep_Cut.mp3", "Deep Cut", MOS_AUDIO_PLAYBACK_PLAYING, 1000,
                 180000, true);
    ResetCounters();
    RunApp(&g_api_session_land);
    Check(ButtonGeometryOk(), "library buttons fit 800x524");
    TapRow(1);
    Check(g_lib.count == 19 && g_row_count == 4 && AnyLabel("1 / 5"),
          "landscape lists four album rows per page");
    Check(ButtonGeometryOk(), "album buttons fit 800x524");
    TapRow(0);
    TickOnce();
    Check(g_screen == SCR_NOW && AnyLabel("Playing"), "landscape opens the player");
    Check(ButtonGeometryOk(), "now playing buttons fit 800x524");
    g_audio_mock.s_error = true;
    g_audio_mock.s_ready = true;
    g_audio_mock.s_state = MOS_AUDIO_PLAYBACK_PLAYING;
    snprintf(g_audio_mock.s_error_text, sizeof(g_audio_mock.s_error_text), "cannot open MP3");
    TickOnce();
    Check(g_screen == SCR_ERROR && ButtonGeometryOk(), "landscape error buttons fit 800x524");
    TapButton("Back");
    TapButton("Settings");
    Check(ButtonGeometryOk(), "landscape settings buttons fit 800x524");

    Note("layout: landscape session view");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    SessionMusic("user/music/01_Intro.mp3", "01 Intro", MOS_AUDIO_PLAYBACK_PLAYING, 12000, 180000,
                 true);
    SessionRemember("user/music/01_Intro.mp3", "01 Intro", 12000, 180000, false);
    SessionOther(MOS_AUDIO_SOURCE_BOOK, "user/books/ch1.mp3", "Chapter One",
                 MOS_AUDIO_PLAYBACK_PLAYING);
    ResetCounters();
    RunApp(&g_api_session_land);
    TapButton("Now playing");
    Check(AnyButton("Restore music") && ButtonGeometryOk(),
          "landscape session buttons fit 800x524");

    Check(g_audio_mock.next_calls == 0 && g_audio_mock.prev_calls == 0,
          "the app never calls the reserved audio_next/audio_prev hooks");
}

/* ------------------------------------------------------------ queue tests */

static void QueueTests(void) {
    Note("queue: set/start, index and next/prev");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_queue);
    Check(g_audio.has_queue && g_audio.has_queue_set && g_audio.has_queue_start &&
              g_audio.has_queue_info && g_audio.has_next && g_audio.has_prev,
          "the queue capability and every queue hook are detected");
    TapRow(2);
    Check(g_audio_mock.queue_set_calls == 1 && g_audio_mock.queue_start_calls == 1,
          "album play sets then starts the service-owned queue");
    Check(g_audio_mock.play_session_calls == 0 && g_audio_mock.play_calls == 0,
          "album play does not use a direct single-track call");
    Check(g_audio_mock.music_q.count == 2 && g_audio_mock.music_q.index == 0,
          "the queue holds the open album and starts at the selected track");
    Check(strcmp(g_audio_mock.music_q.paths[0], "user/music/01_Intro.mp3") == 0 &&
              strcmp(g_audio_mock.music_q.titles[0], "01 Intro") == 0 &&
              strcmp(g_audio_mock.music_q.paths[1], "user/music/02_The_Quiet_Hour.mp3") == 0 &&
              strcmp(g_audio_mock.music_q.titles[1], "02 The Quiet Hour") == 0,
          "entries are copied in album order with file-stem titles");
    Check(g_queue_valid && g_queue.source == MOS_AUDIO_SOURCE_MUSIC && g_queue.count == 2 &&
              g_queue.index == 0,
          "the queue snapshot drives local state");
    Check(g_playback == PLAY_STARTING && AnyLabel("Starting"),
          "a queue start is observed STARTING, not fake PLAYING");
    Check(AnyLabel("Album queue 1/2"), "the player shows the queue position");
    Check(!ButtonEnabled("Prev") && ButtonEnabled("Next"),
          "queue info disables Prev at the first entry");
    TickOnce();
    Check(g_playback == PLAY_PLAYING && AnyLabel("Playing"), "the next poll observes PLAYING");
    TapButton("Next");
    Check(g_audio_mock.next_calls == 1 && g_audio_mock.next_accepted == 1,
          "Next calls audio_next and the service advances");
    Check(g_audio_mock.music_q.index == 1 && g_queue.index == 1 &&
              strstr(g_audio_mock.s_path, "02_The_Quiet_Hour.mp3") != NULL,
          "Next moves to the next owned entry");
    Check(g_audio_mock.play_session_calls == 0, "queue Next never starts a direct track");
    Check(ButtonEnabled("Prev") && !ButtonEnabled("Next"),
          "queue info disables Next at the last entry");
    TickOnce();
    Check(g_playback == PLAY_PLAYING && AnyLabel("02 The Quiet Hour"),
          "the service entry becomes the observed track");
    TapButton("Prev");
    Check(g_audio_mock.prev_calls == 1 && g_audio_mock.prev_accepted == 1 &&
              g_audio_mock.music_q.index == 0 && g_queue.index == 0,
          "Prev moves back through the owned queue");
    TickOnce();
    Check(g_playback == PLAY_PLAYING && AnyLabel("01 Intro"), "Prev observes the first entry");

    Note("queue: boundary and busy results");
    TapButton("Prev");
    Check(g_audio_mock.prev_calls == 2 && g_audio_mock.prev_accepted == 1 &&
              g_queue.index == 0 && g_playback == PLAY_PLAYING &&
              strcmp(g_last_toast, "Already at the first queued track.") == 0,
          "a first-boundary result is honest and changes nothing");
    TapButton("Next");
    TickOnce();
    TapButton("Next");
    Check(g_audio_mock.next_calls == 3 && g_audio_mock.next_accepted == 2 &&
              g_queue.index == 1 && g_playback == PLAY_PLAYING &&
              strcmp(g_last_toast, "Already at the last queued track.") == 0,
          "a last-boundary result is honest and changes nothing");
    g_audio_mock.s_interruptions = MOS_AUDIO_INTERRUPT_CALL;
    TapButton("Prev");
    Check(g_audio_mock.prev_calls == 3 && g_audio_mock.prev_accepted == 1 &&
              g_audio_mock.music_q.index == 1 && g_queue.index == 1 &&
              g_playback == PLAY_PLAYING &&
              strcmp(g_last_toast, "The audio service is busy.") == 0,
          "a BUSY queue transition is reported without changing the entry");
    g_audio_mock.s_interruptions = 0;

    Note("queue: EOF advanced by the service while Music is closed");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_queue);
    TapRow(2);
    TickOnce();
    Check(g_playback == PLAY_PLAYING && g_queue.index == 0, "the queue fixture is playing");
    {
        int pauses = g_audio_mock.pause_calls;
        int stops = g_audio_mock.stop_calls;
        int sets = g_audio_mock.queue_set_calls;
        int starts = g_audio_mock.queue_start_calls;
        mos_app_pause(NULL);
        Check(g_audio_mock.pause_calls == pauses && g_audio_mock.stop_calls == stops &&
                  !g_ticker_running,
              "leaving Music never pauses or stops the queue");
        /* The service's decoder advances EOF while the app is not loaded. */
        ActivateQueuedEntry(&g_audio_mock, MOS_AUDIO_SOURCE_MUSIC, 1);
        mos_app_resume(NULL);
        Check(g_audio_mock.queue_set_calls == sets && g_audio_mock.queue_start_calls == starts &&
                  g_audio_mock.play_session_calls == 0,
              "resume attaches to the service-advanced entry without replaying");
        Check(strcmp(g_track_path, "user/music/02_The_Quiet_Hour.mp3") == 0 &&
                  g_queue.index == 1 && g_audio_mock.next_accepted == 0,
              "resume observes the next queued track, not an app next");
        Check(g_playback == PLAY_STARTING, "the advanced generation is observed STARTING");
        TickOnce();
        Check(g_playback == PLAY_PLAYING && AnyLabel("02 The Quiet Hour"),
              "the advanced track reaches PLAYING");
    }

    Note("queue: relaunch attaches to the existing owned queue");
    {
        int sets = g_audio_mock.queue_set_calls;
        int starts = g_audio_mock.queue_start_calls;
        int plays = g_audio_mock.play_session_calls;
        int stops = g_audio_mock.stop_calls;
        ResetCounters();
        RunApp(&g_api_queue);
        Check(g_audio_mock.queue_set_calls == sets && g_audio_mock.queue_start_calls == starts &&
                  g_audio_mock.play_session_calls == plays && g_audio_mock.stop_calls == stops,
              "relaunch does not re-set, restart or stop the queue session");
        Check(strcmp(g_track_path, "user/music/02_The_Quiet_Hour.mp3") == 0 && g_queue_valid &&
                  g_queue.count == 2 && g_queue.index == 1 && g_playback == PLAY_PLAYING,
              "relaunch attaches to the active queue entry and index");
        TapButton("Now playing");
        Check(ButtonEnabled("Prev") && !ButtonEnabled("Next"),
              "attached queue info drives the boundary buttons");
    }

    Note("queue: missing entry surfaces observed ERROR at the honest index");
    SeedLibrary();
    Put("user/music/Albums/04_Second.mp3", 3100000);
    Put("user/music/Albums/05_Third.mp3", 3200000);
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_queue);
    TapRow(0);
    TapRow(0);
    TickOnce();
    Check(g_audio_mock.music_q.count == 3 && g_audio_mock.music_q.index == 0 &&
              strstr(g_track_path, "03_Deep_Cut.mp3") != NULL,
          "the three-track album is queued from its first row");
    Del("user/music/Albums/04_Second.mp3");
    TapButton("Next");
    Check(g_audio_mock.next_accepted == 1 && g_audio_mock.music_q.index == 1 &&
              g_playback == PLAY_STARTING,
          "Next moves to the queued entry that is now missing");
    TickOnce();
    Check(g_playback == PLAY_ERROR && g_screen == SCR_ERROR,
          "the missing entry becomes an observed ERROR");
    Check(AnyLabel("Queue entry 2 of 3 could not be played."),
          "the error names the honest queue index");
    Check(AnyLabel("cannot open queue entry") && g_queue.index == 1 &&
              g_audio_mock.music_q.index == 1,
          "the failed entry is kept, not silently skipped");

    Note("queue: album larger than 16 falls back honestly");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_queue);
    TapRow(1);
    TapRow(0);
    Check(g_audio_mock.queue_set_calls == 0 && g_audio_mock.queue_start_calls == 0,
          "a >16 album is not partially queued");
    Check(g_audio_mock.play_session_calls == 1 && g_audio_mock.music_q.count == 0 &&
              strstr(g_track_path, "Long/Track_01.mp3") != NULL,
          "the >16 album falls back to direct single-track play");
    Check(g_queue_fallback && g_queue_fallback_count == 19,
          "the fallback and album size are recorded");
    Check(strstr(g_last_toast, "queue limit is 16") != NULL,
          "the >16 fallback is stated in the toast");
    TickOnce();
    Check(g_playback == PLAY_PLAYING && AnyLabel("queue limit is 16"),
          "the player hint states the queue limit honestly");
    TapButton("Next");
    Check(g_audio_mock.next_calls == 0 && g_audio_mock.play_session_calls == 2 &&
              strstr(g_track_path, "Long/Track_02.mp3") != NULL,
          ">16 Next uses the open-album fallback, not audio_next");

    Note("queue: failed set/start falls back honestly");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_queue);
    g_audio_mock.fail_queue_set = true;
    g_audio_mock.fail_rc = MOS_ERR_BUSY;
    TapRow(2);
    Check(g_audio_mock.queue_set_calls == 2 && g_audio_mock.play_session_calls == 1 &&
              g_audio_mock.music_q.count == 0,
          "a rejected queue set clears any attempt and plays one track");
    Check(g_queue_fallback && g_queue.count == 0 &&
              strcmp(g_last_toast, "Queue unavailable - playing one track only") == 0,
          "a failed queue set is explained and no queue is claimed");
    g_audio_mock.fail_queue_set = false;

    SeedLibrary();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_queue);
    g_audio_mock.fail_queue_start = true;
    g_audio_mock.fail_rc = MOS_ERR_BUSY;
    TapRow(2);
    Check(g_audio_mock.queue_set_calls == 2 && g_audio_mock.queue_start_calls == 1 &&
              g_audio_mock.play_session_calls == 1 && g_audio_mock.music_q.count == 0,
          "a rejected queue start clears the replaced queue and falls back");
    Check(g_queue_fallback && g_queue.count == 0 &&
              strcmp(g_last_toast, "Queue unavailable - playing one track only") == 0,
          "a failed queue start leaves no partial queue and explains");
    g_audio_mock.fail_queue_start = false;

    Note("queue: old and short hosts keep the accepted fallback");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_queue_nocap);
    Check(!g_audio.has_queue, "queue fields without the capability are not treated as a queue");
    TapRow(2);
    Check(g_audio_mock.play_session_calls == 1 && g_audio_mock.queue_set_calls == 0 &&
              g_audio_mock.queue_start_calls == 0,
          "a host without MOS_CAP_AUDIO_QUEUE plays directly");
    {
        int plays = g_audio_mock.play_session_calls;
        TapButton("Next");
        Check(g_audio_mock.play_session_calls == plays + 1 && g_audio_mock.next_calls == 0,
              "without the queue capability Next stays in the open album");
    }
    SeedLibrary();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_queue_short);
    Check(!g_audio.has_queue && !g_audio.has_queue_set,
          "a short API table never exposes queue hooks");
    TapRow(2);
    Check(g_audio_mock.play_session_calls == 1 && g_audio_mock.queue_set_calls == 0 &&
              g_audio_mock.queue_start_calls == 0,
          "a short table falls back to session/direct play");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_queue_missingset);
    Check(!g_audio.has_queue, "a missing audio_queue_set hook disables queue support");
    TapRow(2);
    Check(g_audio_mock.play_session_calls == 1 && g_audio_mock.queue_set_calls == 0,
          "a missing queue set hook plays the direct fallback");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_queue_missingnext);
    Check(!g_audio.has_queue, "a missing audio_next hook disables queue support");
    TapRow(2);
    Check(g_audio_mock.play_session_calls == 1 && g_audio_mock.queue_set_calls == 0,
          "a missing next hook plays the direct fallback");

    Note("queue: direct single-track play clears the source queue");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_queue);
    TapRow(2);
    TickOnce();
    Check(g_audio_mock.music_q.count == 2 && g_queue.count == 2,
          "the album queue is active before Stop");
    TapButton("Stop");
    Check(g_audio_mock.music_q.count == 2 && !QueueMatchesMusic(),
          "Stop keeps the owned queue but the active source is idle");
    Check(ButtonEnabled("Prev") && ButtonEnabled("Next"),
          "idle queue info enables the open-album fallback buttons");
    TapButton("Play");
    Check(g_audio_mock.play_session_calls == 1 && g_audio_mock.music_q.count == 0 &&
              g_queue.count == 0,
          "Play after Stop is a direct single-track play that clears the queue");

    Note("layout: queue-capable portrait 684x1216");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_queue);
    TapRow(2);
    TickOnce();
    Check(ButtonGeometryOk(), "queue now-playing buttons fit 684x1216");
    Check(!ButtonEnabled("Prev") && ButtonEnabled("Next"),
          "queue boundary state is reflected in portrait");
    Note("layout: queue-capable landscape 800x524");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_queue_land);
    TapRow(2);
    TickOnce();
    Check(g_screen == SCR_NOW && ButtonGeometryOk(),
          "queue now-playing buttons fit 800x524");
    Check(!ButtonEnabled("Prev") && ButtonEnabled("Next"),
          "queue boundary state is reflected in landscape");
}

/* ------------------------------------------------------------------- main */

int main(void) {
    SetupApis();
    printf("mp3player host test: ABI %d, %dx%d\n", MOS_ABI_VERSION, g_api.width, g_api.height);

    Note("pure helpers");
    PureTests();

    /* ---------------------------------------------- no audio capability */
    Note("no audio capability");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_noaudio);
    Check(g_screen == SCR_LIBRARY, "library still opens without audio");
    Check(AnyLabel("Music") && RowIs(2, "01_Intro.mp3"), "tracks are listed");
    Check(AnyLabel("Audio unavailable"), "a clear audio-unavailable banner is shown");
    Check(g_audio.reason != NULL && strstr(g_audio.reason, "no audio") != NULL,
          "reason says the build has no audio");
    TapRow(2);
    Check(g_screen == SCR_ERROR && AnyLabel("Audio unavailable"), "opening a track explains why");
    Check(g_audio_mock.play_calls == 0, "no audio call is attempted");
    TapButton("Back");
    Check(g_screen == SCR_LIBRARY, "Back returns to the library");

    Note("audio pointer missing");
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_nullplay);
    Check(g_audio.reason != NULL && strstr(g_audio.reason, "audio_play is NULL") != NULL,
          "a non-NULL audio group with no audio_play is reported");
    TapRow(2);
    Check(g_screen == SCR_ERROR && AnyLabel("Audio unavailable"), "opening still explains it");
    TapButton("Back");

    /* ------------------------------------------------ empty / fallback */
    Note("empty library");
    FsReset();
    Mkdir("user/music");
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api);
    Check(g_lib.ok && g_lib.count == 0, "empty user/music is readable");
    Check(AnyLabel("No MP3 files"), "empty state is text-first");
    Check(AnyButton("Refresh") && AnyButton("Settings"), "empty state offers Refresh and Settings");

    Note("app music/ fallback");
    FsReset();
    Mkdir("music");
    Put("music/app_song.mp3", 2500000);
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api);
    Check(g_lib.ok && !g_lib.user_area && g_lib.count == 1, "app music/ is used when user/music is absent");
    Check(RowIs(0, "app_song.mp3"), "fallback track is listed");
    Check(AnyLabel("(app folder)"), "the library says it is the app folder");

    Note("fresh install");
    FsReset();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api);
    Check(g_lib.ok && g_lib.count == 0 && AnyLabel("No MP3 files"),
          "a fresh install creates music/ and shows the empty state");
    Check(Find("music") != NULL, "the app created its own music/ folder");

    /* ----------------------------------------------------- library scan */
    Note("library scan");
    SeedLibrary();
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api);
    Check(g_lib.ok && g_lib.count == 4, "root lists 2 folders + 2 tracks");
    Check(RowIs(0, "Albums") && RowIs(1, "Long") && RowIs(2, "01_Intro.mp3") &&
              RowIs(3, "02_The_Quiet_Hour.mp3"),
          "folders first, then tracks alphabetically");
    Check(!RowContains("notes.txt") && !RowContains("cover.jpg") && !RowContains(".hidden"),
          "non-mp3 and hidden files are ignored");
    Check(!RowContains("04_Nested"), "a deeper folder is not listed at the root");
    Check(g_audio_mock.play_calls == 0, "browsing does not touch the audio service");

    TapRow(0);
    Check(g_lib.count == 1 && RowIs(0, "03_Deep_Cut.mp3"), "album lists its track");
    Check(!RowContains("cover.jpg") && !RowContains("More"), "album hides files and deeper folders");
    Check(strcmp(g_lib.folder, "user/music/Albums") == 0, "album path is tracked");
    TapButton("Up");
    Check(g_lib.count == 4 && strcmp(g_lib.folder, "user/music") == 0, "Up returns to the root");

    TapRow(1);
    Check(g_lib.count == 19, "Long lists 19 tracks");
    Check(AnyLabel("1 / 3"), "page 1 of 3");
    Check(RowIs(0, "Track_01.mp3") && !RowContains("Track_09"), "the page holds 8 rows");
    TapButton("Next");
    Check(AnyLabel("2 / 3") && RowIs(0, "Track_09.mp3"), "Next moves to page 2");
    TapButton("Next");
    Check(AnyLabel("3 / 3") && RowIs(2, "Track_19.mp3"), "page 3 holds the last three");
    Check(SettingIs("mp3.folder", "user/music/Long"), "the last folder is remembered");
    TapButton("Prev");
    Check(AnyLabel("2 / 3"), "Prev returns to page 2");
    TapButton("Up");
    Check(g_lib.count == 4, "Up from the album folder returns to the root");

    /* ---------------------------------------------------------- playback */
    Note("play");
    TapRow(2);
    Check(g_screen == SCR_NOW, "a file opens the player");
    Check(g_audio_mock.play_calls == 1, "audio_play is called once");
    Check(strcmp(g_audio_mock.track, "user/music/01_Intro.mp3") == 0, "the full path is played");
    Check(AnyLabel("01 Intro"), "the title is the file stem");
    Check(AnyLabel("0:00 / 3:00"), "elapsed and total are shown");
    Check(AnyLabel("Playing") && AnyButton("Pause"), "the player shows Playing / Pause");
    Check(AnyButton("Speaker") && LabelIs("60"), "route and volume are shown");
    Check(LastMode() == MOS_REFRESH_FULL, "a new view asks for a FULL refresh");
    Check(g_commits == 1, "one canvas commit for the new view");
    Check(g_audio_mock.volume_calls >= 1 && g_audio_mock.last_volume == 60,
          "the saved volume is applied on play");
    Check(SettingIs("mp3.track", "user/music/01_Intro.mp3"), "the track is persisted");

    Note("pause and resume");
    TapButton("Pause");
    Check(g_audio_mock.pause_calls == 1, "Pause reaches the service");
    Check(AnyLabel("Paused") && AnyButton("Resume"), "the player shows Paused / Resume");
    Check(LastMode() == MOS_REFRESH_PARTIAL, "pause is a partial update");
    TapButton("Resume");
    Check(g_audio_mock.resume_calls == 1, "Resume reaches the service");
    Check(AnyLabel("Playing") && AnyButton("Pause"), "playback resumes");

    Note("seek");
    g_audio_mock.pos = 30000;
    TickOnce();
    Check(AnyLabel("0:30 / 3:00"), "the ticker pulls the position from audio_info");
    TapButton("+15s");
    Check(g_audio_mock.last_seek == 45000 && AnyLabel("0:45 / 3:00"), "+15s seeks forward");
    TapButton("-15s");
    Check(g_audio_mock.last_seek == 30000 && AnyLabel("0:30 / 3:00"), "-15s seeks back");
    g_audio_mock.pos = 175000;
    TickOnce();
    TapButton("+15s");
    Check(g_audio_mock.last_seek == 180000, "+15s clamps at the duration");
    g_audio_mock.pos = 5000;
    TickOnce();
    TapButton("-15s");
    Check(g_audio_mock.last_seek == 0, "-15s clamps at zero");

    Note("keys");
    g_audio_mock.pos = 10000;
    TickOnce();
    int seeks = g_audio_mock.seek_calls;
    SendKey(MOS_KEY_RIGHT);
    Check(g_audio_mock.seek_calls == seeks + 1 && g_audio_mock.last_seek == 25000,
          "RIGHT seeks forward 15 s");
    SendKey(MOS_KEY_LEFT);
    Check(g_audio_mock.last_seek == 10000, "LEFT seeks back 15 s");

    Note("volume");
    TapButton("Vol -");
    Check(g_audio_mock.last_volume == 55 && LabelIs("55"), "Vol - steps down and shows the value");
    Check(SettingIs("mp3.volume", "55"), "volume is persisted");
    TapButton("Vol +");
    Check(g_audio_mock.last_volume == 60 && LabelIs("60"), "Vol + steps up");
    for (int i = 0; i < 10; ++i) {
        TapButton("Vol +");
    }
    Check(g_volume == 100 && g_audio_mock.last_volume == 100, "volume clamps at 100");
    for (int i = 0; i < 8; ++i) {
        TapButton("Vol -");
    }
    Check(g_volume == 60, "volume returns to 60");

    Note("route");
    TapButton("Speaker");
    Check(g_audio_mock.last_route == 1, "Speaker toggles to the Bluetooth route");
    Check(AnyButton("Headphones"), "the button now names Headphones");
    Check(SettingIs("mp3.route", "headphones"), "the route is persisted");
    TapButton("Headphones");
    Check(g_audio_mock.last_route == 0 && AnyButton("Speaker"), "the route toggles back");

    /* ---------------------------------------------------------- settings */
    Note("settings");
    TapButton("Library");
    Check(g_screen == SCR_LIBRARY, "Library returns to the list");
    TapButton("Settings");
    Check(g_screen == SCR_SETTINGS && AnyLabel("Default output") && AnyLabel("Default volume"),
          "settings shows both defaults");
    Check(ButtonFilled("Speaker") && !ButtonFilled("Headphones"), "the current route is inverted");
    TapButton("Headphones");
    Check(g_audio_mock.last_route == 1, "a settings route change reaches the service");
    Check(ButtonFilled("Headphones") && !ButtonFilled("Speaker"), "the selection inverts in place");
    Check(LastMode() == MOS_REFRESH_PARTIAL, "the settings change is a partial update");
    TapButton("Vol +");
    Check(g_volume == 65 && LabelIs("65"), "settings Vol + updates the value");
    TapButton("Vol -");
    Check(g_volume == 60, "settings Vol - updates the value");
    TapButton("Back");
    Check(g_screen == SCR_LIBRARY, "Back leaves settings");

    /* ------------------------------------------------ ticker discipline */
    Note("ticker");
    TapButton("Now playing");
    Check(g_screen == SCR_NOW, "Now playing opens the loaded track");
    g_audio_mock.pos = 32000;
    TickOnce();
    Check(AnyLabel("0:32 / 3:00"), "a tick updates the clock");
    Check(g_mode_n > 0 && LastMode() == MOS_REFRESH_PARTIAL, "a tick asks for PARTIAL");
    int commits = g_commits;
    TickOnce();
    Check(g_commits == commits, "a tick with the same second does not redraw");

    Note("end of track");
    g_audio_mock.duration = 180000;
    g_audio_mock.pos = 180000;
    g_audio_mock.state = MOS_AUDIO_IDLE;
    int plays = g_audio_mock.play_calls;
    TickOnce();
    Check(g_audio_mock.play_calls == plays + 1, "the end of a track starts the next one");
    Check(strcmp(g_audio_mock.track, "user/music/02_The_Quiet_Hour.mp3") == 0,
          "the next file in the folder plays");
    Check(AnyLabel("02 The Quiet Hour"), "the title follows the new track");
    Check(AnyLabel("Playing"), "the new track is playing");

    Note("next and previous");
    plays = g_audio_mock.play_calls;
    TapButton("Next");
    Check(g_audio_mock.play_calls == plays + 1 && strstr(g_audio_mock.track, "01_Intro") != NULL,
          "Next wraps to the first file");
    TapButton("Prev");
    Check(strstr(g_audio_mock.track, "02_The_Quiet_Hour") != NULL, "Prev goes back");

    Note("stop");
    TapButton("Stop");
    Check(g_audio_mock.stop_calls == 1, "Stop reaches the service");
    Check(AnyLabel("Stopped") && AnyButton("Play"), "the player shows Stopped / Play");
    Check(AnyLabel("0:00 / 3:00"), "Stop resets the position");
    seeks = g_audio_mock.seek_calls;
    TapButton("+15s");
    Check(g_position_ms == 15000 && g_audio_mock.seek_calls == seeks &&
              AnyLabel("0:15 / 3:00"),
          "seeking while stopped moves the saved start position");
    TapButton("+15s");
    Check(g_position_ms == 30000, "the saved start can be adjusted again");
    plays = g_audio_mock.play_calls;
    TapButton("Play");
    Check(g_audio_mock.play_calls == plays + 1 && g_audio_mock.last_seek == 30000,
          "Play starts at the chosen position");
    Check(AnyLabel("Playing"), "the track is playing");

    /* ------------------------------------------------------------ errors */
    Note("missing file");
    TapButton("Library");
    Del("user/music/02_The_Quiet_Hour.mp3");
    TapButton("Now playing");
    plays = g_audio_mock.play_calls;
    TapButton("Next"); /* from track 02 -> 01; then Prev to hit the missing 02 */
    TapButton("Prev");
    Check(g_screen == SCR_ERROR && AnyLabel("File not found"), "a missing file is named");
    Check(g_audio_mock.play_calls == plays + 1, "the missing file is not sent to the decoder");
    Put("user/music/02_The_Quiet_Hour.mp3", 5200000);
    TapButton("Try again");
    Check(g_screen == SCR_NOW && AnyLabel("Playing"), "Try again plays the restored file");

    Note("play error");
    TapButton("Library");
    g_audio_mock.fail_play = true;
    g_audio_mock.fail_rc = MOS_ERR_IO;
    TapRow(2);
    Check(g_screen == SCR_ERROR && AnyLabel("Cannot play"), "a decoder error opens the error view");
    Check(AnyLabel("could not be read"), "the IO reason is shown");
    g_audio_mock.fail_play = false;
    TapButton("Back");
    Check(g_screen == SCR_LIBRARY, "Back leaves the play error");

    Note("decode error");
    TapRow(2);
    g_audio_mock.state = MOS_AUDIO_ERROR;
    plays = g_audio_mock.play_calls;
    TickOnce();
    Check(g_screen == SCR_ERROR && AnyLabel("Playback error"), "a decoder failure mid-file is shown");
    Check(g_audio_mock.play_calls == plays, "no new play is started");
    TapButton("Back");

    /* --------------------------------------------------- call interruption */
    Note("interrupted by a call");
    TapRow(2);
    g_audio_mock.pos = 42000;
    g_audio_mock.state = MOS_AUDIO_PAUSED; /* the call service paused us */
    mos_app_pause(NULL);
    Check(SettingIs("mp3.position", "42"), "pause saves the position for a call");
    mos_app_resume(NULL);
    Check(g_screen == SCR_NOW, "the player view survives the interruption");
    Check(AnyLabel("Paused") && AnyButton("Resume"), "the UI is rebuilt from audio_info");
    Check(AnyLabel("0:42 / 3:00"), "the position comes from the service");
    Check(LastMode() == MOS_REFRESH_PARTIAL, "the resume repaint is partial");
    TapButton("Resume");
    Check(AnyLabel("Playing"), "resume continues playback");

    /* ---------------------------------------------------- persistence */
    Note("relaunch persistence");
    TapButton("Library");
    TapRow(1); /* Long */
    TapRow(4); /* Track_05 */
    TapButton("+15s");
    TapButton("Pause");
    ApplyVolume(75);
    ApplyRoute(MOS_AUDIO_ROUTE_BT);
    Check(SettingIs("mp3.track", "user/music/Long/Track_05.mp3"), "the track is saved");
    Check(SettingIs("mp3.position", "15"), "the position is saved");

    AudioReset();
    ResetCounters();
    RunApp(&g_api);
    Check(strcmp(g_folder, "user/music/Long") == 0, "the folder is restored");
    Check(g_has_track && strcmp(g_track_name, "Track_05.mp3") == 0, "the track is restored");
    Check(g_position_ms == 15000, "the position is restored");
    Check(g_volume == 75 && g_route == MOS_AUDIO_ROUTE_BT, "volume and route are restored");
    Check(g_playback == PLAY_STOPPED, "a restored track waits for Play");
    TapButton("Now playing");
    Check(AnyLabel("Stopped") && AnyLabel("0:15 / --:--"), "the saved position is shown paused");
    TapButton("Play");
    Check(strcmp(g_audio_mock.track, "user/music/Long/Track_05.mp3") == 0, "Play uses the restored path");
    Check(g_audio_mock.last_seek == 15000, "Play seeks to the saved position");
    Check(AnyLabel("75"), "the restored volume is shown");

    /* ------------------------------------------------- no audio_info */
    Note("host without audio_info");
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_noinfo);
    TapRow(2);
    Check(g_screen == SCR_NOW, "playback works without audio_info");
    Check(AnyLabel("--:-- / --:--"), "time is explicitly unknown");
    Check(!g_ticker_running, "no ticker is started without audio_info");
    TapButton("Pause");
    Check(AnyLabel("Paused"), "pause still works");

    Note("host without seek");
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_noseek);
    TapRow(2);
    TapButton("+15s");
    Check(strcmp(g_last_toast, "Seeking is not supported by this firmware") == 0,
          "a host without seek says so");
    Check(g_screen == SCR_NOW, "the player stays usable");

    Note("host without volume or route");
    SettingsReset();
    AudioReset();
    ResetCounters();
    RunApp(&g_api_novolroute);
    TapRow(2);
    Check(g_volume == 60, "the saved volume is displayed");
    TapButton("Vol +");
    Check(strcmp(g_last_toast, "Volume is not supported by this firmware") == 0,
          "a host without volume says so");
    Check(g_volume == 60 && LabelIs("60"), "the volume does not pretend to change");
    TapButton("Speaker");
    Check(strcmp(g_last_toast, "Output switching is not supported by this firmware") == 0,
          "a host without route says so");
    Check(g_route == MOS_AUDIO_ROUTE_LOCAL && AnyButton("Speaker"),
          "the route does not pretend to change");

    SessionTests();
    QueueTests();

    printf("\n%d checks, %d failure%s\n", g_checks, g_failures, g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
