/*
 * host_drive.c - scripted host test for the RSS Digest app (not shipped).
 *
 *   sh apps/rss/test/run.sh
 *
 * Includes app.c so it can read the app's state and hit rectangles, and
 * supplies a full host: deterministic metrics (8 px/char, 1.3 x size line
 * height), a greedy word wrapper, an in-memory filesystem, a settings store
 * and canned RSS/Atom/HTML replies. It asserts the whole contract:
 *
 *   - RSS 2.0 and Atom parsing, entities, CDATA, dates, newest-first order
 *   - the daily queue is capped, built once, and excludes done/kept items
 *   - full article text is fetched and stripped; the cache is used offline
 *   - pagination and per-item position survive a reopen
 *   - Done / Keep / Skip, the end screen, and no "more" action
 *   - skipped items return the next day; done and kept do not
 *   - auto-fetch off makes no request; feed add/edit/remove; suggestions
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../app.c"

/* --------------------------------------------------------------- failures */

static int g_fail;
static int g_checks;

static void Check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_fail;
        printf("  FAIL  %s\n", what);
    } else {
        printf("  ok    %s\n", what);
    }
}

static void Section(const char* name) {
    printf("\n== %s ==\n", name);
}

/* ------------------------------------------------------------- in-memory FS */

#define FS_MAX 40
#define FS_CAP (200 * 1024)

typedef struct {
    bool used;
    char path[96];
    int len;
    unsigned char data[FS_CAP];
} VFile;

static VFile g_fs[FS_MAX];

static VFile* FsFind(const char* path) {
    for (int i = 0; i < FS_MAX; ++i) {
        if (g_fs[i].used && strcmp(g_fs[i].path, path) == 0) {
            return &g_fs[i];
        }
    }
    return NULL;
}

static VFile* FsCreate(const char* path) {
    VFile* f = FsFind(path);
    if (f != NULL) {
        f->len = 0;
        f->data[0] = 0;
        return f;
    }
    for (int i = 0; i < FS_MAX; ++i) {
        if (!g_fs[i].used) {
            g_fs[i].used = true;
            snprintf(g_fs[i].path, sizeof(g_fs[i].path), "%s", path);
            g_fs[i].len = 0;
            g_fs[i].data[0] = 0;
            return &g_fs[i];
        }
    }
    return NULL;
}

static void FsReset(void) {
    memset(g_fs, 0, sizeof(g_fs));
}

static void FsWrite(const char* path, const char* text) {
    VFile* f = FsCreate(path);
    if (f == NULL) {
        return;
    }
    int n = (int)strlen(text);
    if (n > FS_CAP) {
        n = FS_CAP;
    }
    memcpy(f->data, text, (size_t)n);
    f->len = n;
}

static bool FsHas(const char* path) {
    return FsFind(path) != NULL;
}

static char* FsText(const char* path) {
    VFile* f = FsFind(path);
    return f != NULL ? (char*)f->data : (char*)"";
}

typedef struct {
    bool used;
    VFile* file;
    int pos;
    bool write;
} FHandle;

static FHandle g_handles[16];

static void* M_FileOpen(void* h, const char* path, uint32_t flags) {
    (void)h;
    VFile* f = FsFind(path);
    if ((flags & MOS_FILE_WRITE) || (flags & MOS_FILE_CREATE)) {
        if (f == NULL && (flags & MOS_FILE_CREATE)) {
            f = FsCreate(path);
        }
        if (f == NULL) {
            return NULL;
        }
        if (flags & MOS_FILE_TRUNCATE) {
            f->len = 0;
        }
    } else if (f == NULL) {
        return NULL;
    }
    for (int i = 0; i < 16; ++i) {
        if (!g_handles[i].used) {
            g_handles[i].used = true;
            g_handles[i].file = f;
            g_handles[i].write = (flags & (MOS_FILE_WRITE | MOS_FILE_CREATE)) != 0;
            g_handles[i].pos = (flags & MOS_FILE_APPEND) ? f->len : 0;
            return &g_handles[i];
        }
    }
    return NULL;
}

static int32_t M_FileRead(void* h, void* fh, void* buf, uint32_t n) {
    (void)h;
    FHandle* f = (FHandle*)fh;
    if (f == NULL || !f->used) {
        return -1;
    }
    int left = f->file->len - f->pos;
    if (left < 0) {
        left = 0;
    }
    int take = (int)n < left ? (int)n : left;
    if (take > 0) {
        memcpy(buf, f->file->data + f->pos, (size_t)take);
        f->pos += take;
    }
    return take;
}

static int32_t M_FileWrite(void* h, void* fh, const void* buf, uint32_t n) {
    (void)h;
    FHandle* f = (FHandle*)fh;
    if (f == NULL || !f->used) {
        return -1;
    }
    int take = (int)n;
    if (f->pos + take > FS_CAP) {
        take = FS_CAP - f->pos;
    }
    if (take <= 0) {
        return -1;
    }
    memcpy(f->file->data + f->pos, buf, (size_t)take);
    f->pos += take;
    if (f->pos > f->file->len) {
        f->file->len = f->pos;
    }
    return take;
}

static int32_t M_FileSeek(void* h, void* fh, int64_t off, int whence) {
    (void)h;
    FHandle* f = (FHandle*)fh;
    if (f == NULL || !f->used) {
        return -1;
    }
    int base = whence == 0 ? 0 : (whence == 1 ? f->pos : f->file->len);
    int pos = base + (int)off;
    if (pos < 0) {
        pos = 0;
    }
    f->pos = pos;
    return pos;
}

static int64_t M_FileSize(void* h, void* fh) {
    (void)h;
    FHandle* f = (FHandle*)fh;
    return f != NULL && f->used ? f->file->len : 0;
}

static void M_FileClose(void* h, void* fh) {
    (void)h;
    FHandle* f = (FHandle*)fh;
    if (f != NULL) {
        f->used = false;
    }
}

static mos_result_t M_FileTruncate(void* h, const char* path, int64_t size) {
    (void)h;
    VFile* f = FsFind(path);
    if (f == NULL) {
        return MOS_ERR_IO;
    }
    f->len = (int)size;
    return MOS_OK;
}

static mos_result_t M_FileRemove(void* h, const char* path) {
    (void)h;
    VFile* f = FsFind(path);
    if (f == NULL) {
        return MOS_ERR_IO;
    }
    f->used = false;
    return MOS_OK;
}

static mos_result_t M_FileRename(void* h, const char* from, const char* to) {
    (void)h;
    VFile* f = FsFind(from);
    if (f == NULL) {
        return MOS_ERR_IO;
    }
    VFile* t = FsCreate(to);
    if (t == NULL) {
        return MOS_ERR_NOMEM;
    }
    memcpy(t->data, f->data, (size_t)f->len);
    t->len = f->len;
    f->used = false;
    return MOS_OK;
}

static int32_t M_DirList(void* h, const char* path, void* out, uint32_t max) {
    (void)h; (void)path;
    if (out != NULL && max > 0) {
        ((char*)out)[0] = '[';
        ((char*)out)[1] = ']';
        ((char*)out)[2] = '\0';
        return 2;
    }
    return 0;
}

static mos_result_t M_SharedRead(void* h, const char* path, void* buf, uint32_t n, uint32_t* read) {
    (void)h; (void)path; (void)buf; (void)n;
    if (read != NULL) {
        *read = 0;
    }
    return MOS_OK;
}

/* --------------------------------------------------------------- settings */

typedef struct {
    char key[32];
    char value[64];
} VSetting;
static VSetting g_settings[24];
static int g_setting_n;

static bool M_SettingGet(void* h, const char* key, char* out, uint32_t max) {
    (void)h;
    for (int i = 0; i < g_setting_n; ++i) {
        if (strcmp(g_settings[i].key, key) == 0) {
            snprintf(out, max, "%s", g_settings[i].value);
            return true;
        }
    }
    return false;
}

static bool M_SettingSet(void* h, const char* key, const char* value) {
    (void)h;
    for (int i = 0; i < g_setting_n; ++i) {
        if (strcmp(g_settings[i].key, key) == 0) {
            snprintf(g_settings[i].value, sizeof(g_settings[i].value), "%s", value);
            return true;
        }
    }
    if (g_setting_n < 24) {
        snprintf(g_settings[g_setting_n].key, sizeof(g_settings[g_setting_n].key), "%s", key);
        snprintf(g_settings[g_setting_n].value, sizeof(g_settings[g_setting_n].value), "%s", value);
        ++g_setting_n;
    }
    return true;
}

static const char* SettingValue(const char* key) {
    for (int i = 0; i < g_setting_n; ++i) {
        if (strcmp(g_settings[i].key, key) == 0) {
            return g_settings[i].value;
        }
    }
    return "";
}

/* ----------------------------------------------------------------- widgets */

typedef struct {
    int id;
    bool live;
    char kind[16];
    char text[8192];
    mos_event_cb cb;
    void* ctx;
    mos_rect_t rect;
} MW;

static MW g_mw[1500];
static int g_mwn;

static void* NewMW(const char* kind, mos_rect_t r, const char* text, mos_event_cb cb, void* ctx) {
    if (g_mwn >= 1500) {
        return NULL;
    }
    MW* w = &g_mw[g_mwn];
    memset(w, 0, sizeof(*w));
    w->id = g_mwn++;
    w->live = true;
    snprintf(w->kind, sizeof(w->kind), "%s", kind);
    snprintf(w->text, sizeof(w->text), "%s", text != NULL ? text : "");
    w->cb = cb;
    w->ctx = ctx;
    w->rect = r;
    return w;
}

static void* M_Root(void* h) { (void)h; return (void*)0x1000; }

static void* M_Label(void* h, void* p, mos_rect_t r, const char* t) {
    (void)h; (void)p;
    return NewMW("label", r, t, NULL, NULL);
}

static void* M_Button(void* h, void* p, mos_rect_t r, const char* t, mos_event_cb cb, void* c) {
    (void)h; (void)p;
    return NewMW("button", r, t, cb, c);
}

static void* M_TextArea(void* h, void* p, mos_rect_t r, const char* t, uint32_t max, mos_event_cb cb, void* c) {
    (void)h; (void)p; (void)max;
    return NewMW("text_area", r, t, cb, c);
}

static void* M_List(void* h, void* p, mos_rect_t r, mos_event_cb cb, void* c) {
    (void)h; (void)p;
    return NewMW("list", r, "", cb, c);
}

static int32_t M_ListRow(void* h, void* list, const char* text) {
    (void)h; (void)list; (void)text;
    return 0;
}

static void* M_Image(void* h, void* p, mos_rect_t r, const mos_bitmap_t* b) {
    (void)h; (void)p; (void)r; (void)b;
    return NULL;
}

static mos_event_cb g_canvas_cb;
static void* g_canvas_ptr;

static void* M_Canvas(void* h, void* p, mos_rect_t r, mos_event_cb cb, void* c) {
    (void)h; (void)p;
    g_canvas_cb = cb;
    void* w = NewMW("canvas", r, "", cb, c);
    g_canvas_ptr = w;
    return w;
}

static void M_SetText(void* h, void* w, const char* t) {
    (void)h;
    if (w != NULL) {
        snprintf(((MW*)w)->text, sizeof(((MW*)w)->text), "%s", t != NULL ? t : "");
    }
}

static const char* M_GetText(void* h, void* w) {
    (void)h;
    return w != NULL ? ((MW*)w)->text : "";
}

static void M_SetStyle(void* h, void* w, const mos_style_t* s) { (void)h; (void)w; (void)s; }
static void M_SetEnabled(void* h, void* w, bool e) { (void)h; (void)w; (void)e; }
static void M_SetVisible(void* h, void* w, bool v) { (void)h; (void)w; (void)v; }
static void M_SetRect(void* h, void* w, mos_rect_t r) { (void)h; (void)w; (void)r; }
static void M_Clear(void* h, void* w) { (void)h; (void)w; }

static void M_Destroy(void* h, void* w) {
    (void)h;
    if (w == NULL) {
        return;
    }
    intptr_t base = (intptr_t)g_mw;
    intptr_t p = (intptr_t)w;
    if (p >= base && p < base + (intptr_t)sizeof(g_mw)) {
        ((MW*)w)->live = false;
    }
}

static void M_Invalidate(void* h, void* w) { (void)h; (void)w; }
static int32_t M_GetCursor(void* h, void* w) { (void)h; (void)w; return 0; }
static void M_SetCursor(void* h, void* w, int32_t o) { (void)h; (void)w; (void)o; }
static void M_Insert(void* h, void* w, int32_t o, const char* t) { (void)h; (void)w; (void)o; (void)t; }
static void M_Replace(void* h, void* w, int32_t a, int32_t b, const char* t) {
    (void)h; (void)w; (void)a; (void)b; (void)t;
}
static void M_Focus(void* h, void* w) { (void)h; (void)w; }
static void M_Keyboard(void* h, void* w, bool s) { (void)h; (void)w; (void)s; }

static int g_dialog_answer = 1;
static void M_DialogMessage(void* h, const char* t, const char* x, mos_event_cb cb, void* c) {
    (void)h; (void)t; (void)x; (void)cb; (void)c;
}
static void M_DialogConfirm(void* h, const char* t, const char* x, mos_event_cb cb, void* c) {
    (void)h; (void)t; (void)x;
    if (cb != NULL) {
        cb(NULL, MOS_EVENT_SUBMIT, &g_dialog_answer, c);
    }
}
static void M_Toast(void* h, const char* t) {
    (void)h;
    printf("        toast: %s\n", t != NULL ? t : "");
}

/* ------------------------------------------------------------------ fonts */

static const void* M_FontLoad(void* h, const char* name, int32_t size) {
    (void)h; (void)name;
    if (size <= 0) {
        size = 16;
    }
    return (const void*)(intptr_t)(size + 1000);
}

static void M_FontFree(void* h, const void* f) { (void)h; (void)f; }

static int FontSize(const void* f) {
    intptr_t v = (intptr_t)f;
    return v > 1000 ? (int32_t)(v - 1000) : 16;
}

static void M_Measure(void* h, const void* f, const char* text, int32_t mw, int32_t* w, int32_t* hh) {
    (void)h;
    int32_t tw = (int32_t)strlen(text != NULL ? text : "") * 8;
    if (w != NULL) {
        *w = (mw > 0 && tw > mw) ? mw : tw;
    }
    if (hh != NULL) {
        *hh = (FontSize(f) * 13) / 10;
    }
}

static int32_t M_Wrap(void* h, const void* f, const char* t, int32_t width, int32_t* off, int32_t max) {
    (void)h; (void)f;
    if (t == NULL) {
        return 0;
    }
    int limit = width / 8;
    if (limit < 1) {
        limit = 1;
    }
    int len = (int)strlen(t);
    int n = 0;
    int start = 0;
    int last_space = -1;
    int i = 0;
    for (;;) {
        char c = i < len ? t[i] : '\0';
        if (c == ' ' || c == '\t') {
            last_space = i;
        }
        bool hard = (c == '\n' || i == len);
        if (hard || i - start + 1 > limit) {
            if (n < max && off != NULL) {
                off[n] = start;
            }
            ++n;
            if (hard) {
                start = i + 1;
                if (i >= len) {
                    break;
                }
                last_space = -1;
                ++i;
                continue;
            }
            if (last_space > start) {
                start = last_space + 1;
                i = start;
                last_space = -1;
                continue;
            }
            start = i;
            last_space = -1;
            continue;
        }
        if (i >= len) {
            break;
        }
        ++i;
    }
    if (n < max && off != NULL) {
        off[n] = len;
    }
    return n;
}

/* ----------------------------------------------------------------- canvas */

typedef struct {
    int x, y;
    char text[256];
} CLine;

static CLine g_lines[4000];
static int g_line_n;
static int g_clear_n;
static int g_commit_n;

static void M_CanvasClear(void* h, void* c, uint8_t level) {
    (void)h; (void)c; (void)level;
    ++g_clear_n;
    g_line_n = 0;
}

static void M_CanvasPixel(void* h, void* c, int32_t x, int32_t y, uint8_t l) {
    (void)h; (void)c; (void)x; (void)y; (void)l;
}

static void M_CanvasLine(void* h, void* c, int32_t a, int32_t b, int32_t d, int32_t e, uint8_t l) {
    (void)h; (void)c; (void)a; (void)b; (void)d; (void)e; (void)l;
}

static void M_CanvasRect(void* h, void* c, mos_rect_t r, uint8_t l, int32_t t, bool f) {
    (void)h; (void)c; (void)r; (void)l; (void)t; (void)f;
}

static void M_CanvasText(void* h, void* c, const void* f, int32_t x, int32_t y, const char* t, uint8_t l) {
    (void)h; (void)c; (void)f; (void)l;
    if (t == NULL || g_line_n >= 4000) {
        return;
    }
    g_lines[g_line_n].x = x;
    g_lines[g_line_n].y = y;
    snprintf(g_lines[g_line_n].text, sizeof(g_lines[g_line_n].text), "%s", t);
    ++g_line_n;
}

static void M_CanvasBlit(void* h, void* c, const mos_bitmap_t* b, int32_t x, int32_t y, uint8_t t) {
    (void)h; (void)c; (void)b; (void)x; (void)y; (void)t;
}

static void M_CanvasCommit(void* h, void* c) {
    (void)h; (void)c;
    ++g_commit_n;
}

static bool CanvasHas(const char* needle) {
    for (int i = 0; i < g_line_n; ++i) {
        if (strstr(g_lines[i].text, needle) != NULL) {
            return true;
        }
    }
    return false;
}

static int CanvasCount(const char* needle) {
    int n = 0;
    for (int i = 0; i < g_line_n; ++i) {
        if (strstr(g_lines[i].text, needle) != NULL) {
            ++n;
        }
    }
    return n;
}

/* ------------------------------------------------------------------- misc */

static int64_t g_now = 1797238800; /* 2026-12-14 09:00:00 UTC */
static int g_battery = 82;
static int g_exit_code = -1;
static int64_t M_Time(void* h) { (void)h; return g_now; }
static int32_t M_Battery(void* h) { (void)h; return g_battery; }
static void M_Notify(void* h, const char* t, const char* x) { (void)h; (void)t; (void)x; }
static void M_Vibrate(void* h, uint32_t ms) { (void)h; (void)ms; }
static void M_KeepAwake(void* h, bool on) { (void)h; (void)on; }
static void M_Exit(void* h, int32_t code) { (void)h; g_exit_code = code; }
static void* M_TaskSpawn(void* h, void (*fn)(void*), void* a, const char* n, uint32_t s, int32_t p) {
    (void)h; (void)fn; (void)a; (void)n; (void)s; (void)p;
    return NULL;
}
static void M_TaskJoin(void* h, void* t) { (void)h; (void)t; }
static void* M_MutexCreate(void* h) { (void)h; return NULL; }
static bool M_MutexLock(void* h, void* m, uint32_t t) { (void)h; (void)m; (void)t; return true; }
static void M_MutexUnlock(void* h, void* m) { (void)h; (void)m; }
static void M_Sleep(void* h, uint32_t ms) { (void)h; (void)ms; }

static void M_DisplayRefresh(void* h, uint32_t mode) {
    (void)h;
    (void)mode;
}

static int32_t M_DirCreate(void* h, const char* path) {
    (void)h; (void)path;
    return MOS_OK;
}

static int32_t M_SharedReadAt(void* h, const char* p, int64_t o, void* b, uint32_t n, uint32_t* r) {
    (void)h; (void)p; (void)o; (void)b; (void)n;
    if (r != NULL) {
        *r = 0;
    }
    return MOS_OK;
}

static bool M_SecretSet(void* h, const char* k, const char* v) { (void)h; (void)k; (void)v; return false; }
static bool M_SecretGet(void* h, const char* k, char* o, uint32_t n) { (void)h; (void)k; (void)o; (void)n; return false; }
static bool M_SecretRemove(void* h, const char* k) { (void)h; (void)k; return true; }
static int32_t M_FontCount(void* h) { (void)h; return 2; }
static const char* M_FontName(void* h, int32_t i) {
    (void)h;
    return i == 0 ? "serif" : (i == 1 ? "sans" : NULL);
}
static bool M_FontAvailable(void* h, const char* n) {
    (void)h;
    return n != NULL && (strcmp(n, "serif") == 0 || strcmp(n, "sans") == 0);
}

/* ---------------------------------------------------------------- canned net */

typedef struct {
    const char* url;
    int status;
    const char* body;
} Canned;

static Canned g_can[16];
static int g_can_n;
static bool g_mock_offline;
static int g_requests;
static int g_ua_ok;
static char g_last_url[256];

static char g_article[12000];

static void BuildLongArticle(void) {
    int n = 0;
    n += snprintf(g_article + n, sizeof(g_article) - n, "%s",
                  "<!DOCTYPE html><html><head><title>Cats</title>"
                  "<style>.x{color:red}</style><script>window.evil=\"SCRIPT\";</script></head>"
                  "<body><nav>NAVNOISE</nav><article><h1>Cats &amp; Dogs</h1>");
    for (int i = 1; i <= 60; ++i) {
        n += snprintf(g_article + n, sizeof(g_article) - (size_t)n,
                      "<p>Paragraph %d of the article has enough words to wrap onto more than one "
                      "line when the test font measures eight pixels per character, which keeps the "
                      "pagination check honest.</p>", i);
        if (n > (int)sizeof(g_article) - 600) {
            break;
        }
    }
    snprintf(g_article + n, sizeof(g_article) - (size_t)n,
             "<p>Final paragraph &mdash; with &#8220;quotes&#8221; &amp; an entity.</p>"
             "</article><footer>FOOTNOISE</footer></body></html>");
}

static void CannedReset(void) {
    memset(g_can, 0, sizeof(g_can));
    g_can_n = 0;
    g_mock_offline = false;
    g_requests = 0;
    g_ua_ok = 0;
    g_last_url[0] = '\0';
}

static void CannedAdd(const char* url, int status, const char* body) {
    if (g_can_n < 16) {
        g_can[g_can_n].url = url;
        g_can[g_can_n].status = status;
        g_can[g_can_n].body = body;
        ++g_can_n;
    }
}

static int32_t M_HttpEx(void* h, const char* method, const char* url, const char* headers, const uint8_t* body,
                        uint32_t len, uint32_t timeout, int32_t* status,
                        void (*cb)(void*, const uint8_t*, uint32_t), void* ctx) {
    (void)h; (void)method; (void)body; (void)len; (void)timeout;
    ++g_requests;
    snprintf(g_last_url, sizeof(g_last_url), "%s", url != NULL ? url : "");
    if (headers != NULL && strstr(headers, "User-Agent: Mos/0.1 RSS") != NULL) {
        ++g_ua_ok;
    }
    if (status != NULL) {
        *status = 0;
    }
    if (g_mock_offline) {
        return MOS_ERR_TIMEOUT;
    }
    for (int i = 0; i < g_can_n; ++i) {
        if (strcmp(g_can[i].url, url) == 0) {
            if (status != NULL) {
                *status = g_can[i].status;
            }
            if (g_can[i].status >= 200 && g_can[i].status < 300 && cb != NULL) {
                const char* p = g_can[i].body;
                int total = (int)strlen(p);
                for (int off = 0; off < total; off += 173) {
                    int take = total - off < 173 ? total - off : 173;
                    cb(ctx, (const uint8_t*)(p + off), (uint32_t)take);
                }
            }
            return 0;
        }
    }
    if (status != NULL) {
        *status = 404;
    }
    return 0;
}

static int32_t M_Http(void* h, const char* method, const char* url, const char* headers, const uint8_t* body,
                      uint32_t len, void (*cb)(void*, const uint8_t*, uint32_t), void* ctx) {
    int32_t status = 0;
    int rc = M_HttpEx(h, method, url, headers, body, len, 0, &status, cb, ctx);
    return rc < 0 ? rc : (status > 0 ? status : 200);
}

/* -------------------------------------------------------------------- api */

static struct mos_api g_api = {
    .abi_version = MOS_ABI_VERSION,
    .struct_size = sizeof(struct mos_api),
    .caps = MOS_CAP_UI | MOS_CAP_FONTS | MOS_CAP_TOUCH | MOS_CAP_KEYBOARD | MOS_CAP_STORAGE |
            MOS_CAP_CANVAS | MOS_CAP_NOTIFY | MOS_CAP_DIALOGS | MOS_CAP_NET,
    .language = "en-US",
    .width = 684,
    .height = 1212,
    .host_context = (void*)0x1,
    .root = M_Root,
    .label = M_Label,
    .button = M_Button,
    .text_area = M_TextArea,
    .list = M_List,
    .list_row_add = M_ListRow,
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
    .insert_text = M_Insert,
    .replace_text = M_Replace,
    .focus = M_Focus,
    .show_keyboard = M_Keyboard,
    .dialog_message = M_DialogMessage,
    .dialog_confirm = M_DialogConfirm,
    .toast = M_Toast,
    .font_load = M_FontLoad,
    .font_free = M_FontFree,
    .text_measure = M_Measure,
    .text_wrap = M_Wrap,
    .canvas_clear = M_CanvasClear,
    .canvas_pixel = M_CanvasPixel,
    .canvas_line = M_CanvasLine,
    .canvas_rect = M_CanvasRect,
    .canvas_text = M_CanvasText,
    .canvas_blit = M_CanvasBlit,
    .canvas_commit = M_CanvasCommit,
    .file_open = M_FileOpen,
    .file_read = M_FileRead,
    .file_write = M_FileWrite,
    .file_seek = M_FileSeek,
    .file_size = M_FileSize,
    .file_close = M_FileClose,
    .file_truncate = M_FileTruncate,
    .file_remove = M_FileRemove,
    .file_rename = M_FileRename,
    .dir_list = M_DirList,
    .shared_read = M_SharedRead,
    .time_epoch = M_Time,
    .battery_percent = M_Battery,
    .notify = M_Notify,
    .vibrate = M_Vibrate,
    .keep_awake = M_KeepAwake,
    .exit = M_Exit,
    .setting_get = M_SettingGet,
    .setting_set = M_SettingSet,
    .task_spawn = M_TaskSpawn,
    .task_join = M_TaskJoin,
    .mutex_create = M_MutexCreate,
    .mutex_lock = M_MutexLock,
    .mutex_unlock = M_MutexUnlock,
    .sleep_ms = M_Sleep,
    .http_request = M_Http,
    .display_refresh = M_DisplayRefresh,
    .dir_create = M_DirCreate,
    .shared_read_at = M_SharedReadAt,
    .secret_set = M_SecretSet,
    .secret_get = M_SecretGet,
    .secret_remove = M_SecretRemove,
    .font_count = M_FontCount,
    .font_name = M_FontName,
    .font_available = M_FontAvailable,
    .http_request_ex = M_HttpEx,
};

/* ------------------------------------------------------------- test helpers */

static void ResetUi(void) {
    g_dialog_answer = 1;
    g_exit_code = -1;
    g_clear_n = 0;
    g_commit_n = 0;
    g_line_n = 0;
    g_canvas_cb = NULL;
    g_canvas_ptr = NULL;
}

static void ResetAll(void) {
    FsReset();
    memset(g_settings, 0, sizeof(g_settings));
    g_setting_n = 0;
    ResetUi();
}

static int Launch(void) {
    char* argv[1] = {(char*)&g_api};
    return mos_app_main(1, argv);
}

static MW* FindLive(const char* kind, const char* text) {
    for (int i = g_mwn - 1; i >= 0; --i) {
        MW* w = &g_mw[i];
        if (!w->live || strcmp(w->kind, kind) != 0) {
            continue;
        }
        if (text == NULL || strcmp(w->text, text) == 0) {
            return w;
        }
    }
    return NULL;
}

static MW* FindLivePrefix(const char* kind, const char* prefix) {
    for (int i = g_mwn - 1; i >= 0; --i) {
        MW* w = &g_mw[i];
        if (!w->live || strcmp(w->kind, kind) != 0) {
            continue;
        }
        if (strncmp(w->text, prefix, strlen(prefix)) == 0) {
            return w;
        }
    }
    return NULL;
}

static void Click(MW* w) {
    if (w != NULL && w->cb != NULL) {
        w->cb(w, MOS_EVENT_CLICK, NULL, w->ctx);
    }
}

static void ClickButton(const char* text) {
    MW* w = FindLive("button", text);
    if (w == NULL) {
        printf("        (no button \"%s\")\n", text);
        ++g_fail;
        ++g_checks;
        return;
    }
    Click(w);
}

static void ClickButtonPrefix(const char* prefix) {
    MW* w = FindLivePrefix("button", prefix);
    if (w == NULL) {
        printf("        (no button starting \"%s\")\n", prefix);
        ++g_fail;
        ++g_checks;
        return;
    }
    Click(w);
}

static void ClickListRow(int idx) {
    MW* list = FindLive("list", NULL);
    if (list == NULL || list->cb == NULL) {
        printf("        (no list)\n");
        ++g_fail;
        ++g_checks;
        return;
    }
    int32_t i = idx;
    list->cb(list, MOS_EVENT_CLICK, &i, list->ctx);
}

static int HitAction(int action) {
    for (int i = 0; i < g_hit_n; ++i) {
        if (g_hits[i].action == action) {
            return i;
        }
    }
    return -1;
}

static void TapAction(int action) {
    int at = HitAction(action);
    if (at < 0) {
        printf("        (no hit for action %d; screen %d)\n", action, g_screen);
        ++g_fail;
        ++g_checks;
        return;
    }
    if (g_canvas_cb == NULL) {
        printf("        (no canvas callback)\n");
        ++g_fail;
        ++g_checks;
        return;
    }
    mos_touch_event_t t;
    memset(&t, 0, sizeof(t));
    t.x = g_hits[at].x + g_hits[at].w / 2;
    t.y = g_hits[at].y + g_hits[at].h / 2;
    t.start_x = t.x;
    t.start_y = t.y;
    t.fingers = 1;
    t.phase = MOS_TOUCH_UP;
    t.time_ms = (uint32_t)g_now;
    g_canvas_cb(g_canvas_ptr, MOS_EVENT_TOUCH, &t, NULL);
}

static void Key(mos_key_t key) {
    if (g_canvas_cb == NULL) {
        return;
    }
    mos_key_event_t k;
    memset(&k, 0, sizeof(k));
    k.key = key;
    g_canvas_cb(g_canvas_ptr, MOS_EVENT_KEY, &k, NULL);
}

static const char* kFeedA =
    "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
    "<rss version=\"2.0\"><channel><title>Example Feed</title>"
    "<link>https://example.com/</link><description>Test feed</description>"
    "<item><title>Cats &amp; Dogs</title><link>https://example.com/cats</link>"
    "<description><![CDATA[<p>Cats &amp; dogs, <b>together</b>.</p>]]></description>"
    "<pubDate>Mon, 14 Dec 2026 08:00:00 GMT</pubDate>"
    "<guid>https://example.com/cats</guid></item>"
    "<item><title>Second story &mdash; now</title><link>https://example.com/second</link>"
    "<description>Plain &lt;text&gt; summary with &nbsp; spaces.</description>"
    "<pubDate>Sun, 13 Dec 2026 12:30:00 GMT</pubDate></item>"
    "<item><title>Older one</title><link>https://example.com/older</link>"
    "<description>Older.</description><pubDate>Sat, 12 Dec 2026 09:00:00 GMT</pubDate></item>"
    "</channel></rss>";

static const char* kFeedB =
    "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
    "<feed xmlns=\"http://www.w3.org/2005/Atom\"><title>Atom Daily</title>"
    "<link href=\"https://atom.example/\"/>"
    "<entry><title type=\"html\">Atom &lt;b&gt;first&lt;/b&gt;</title>"
    "<link rel=\"self\" href=\"https://atom.example/self/1\"/>"
    "<link rel=\"alternate\" type=\"text/html\" href=\"https://atom.example/1\"/>"
    "<id>tag:atom.example,2026:1</id>"
    "<updated>2026-12-14T07:30:00Z</updated>"
    "<published>2026-12-14T07:00:00Z</published>"
    "<summary type=\"html\">&lt;p&gt;Atom summary with &amp;amp; and &amp;mdash; dash.&lt;/p&gt;</summary>"
    "</entry>"
    "<entry><title>Atom second</title><link href=\"https://atom.example/2\"/>"
    "<id>tag:atom.example,2026:2</id><published>2026-12-13T10:00:00Z</published>"
    "<content type=\"html\">&lt;p&gt;Content fallback.&lt;/p&gt;</content></entry>"
    "</feed>";

static void WriteTwoFeeds(void) {
    FsWrite("feeds.txt",
            "F\thttps://example.com/rss\t\t0\t0\t0\t\n"
            "F\thttps://atom.example/feed\t\t0\t0\t0\t\n");
}

static void SetupNet(void) {
    CannedReset();
    CannedAdd("https://example.com/rss", 200, kFeedA);
    CannedAdd("https://atom.example/feed", 200, kFeedB);
    CannedAdd("https://example.com/cats", 200, g_article);
}

static void LaunchWithFeeds(void) {
    WriteTwoFeeds();
    SetupNet();
    int rc = Launch();
    Check(rc == 0, "app entry returned 0");
}

/* ------------------------------------------------------------------ tests */

static void TestParsers(void) {
    Section("parser: dates, RSS, Atom, HTML");
    int32_t rfc = rss_parse_date("Mon, 14 Dec 2026 08:00:00 GMT");
    int32_t iso = rss_parse_date("2026-12-14T08:00:00Z");
    Check(rfc == 1797235200, "RFC 822 date parses to the right epoch");
    Check(iso == rfc, "ISO 8601 date agrees with RFC 822");
    Check(rss_parse_date("Mon, 14 Dec 2026 10:00:00 +0200") == rfc, "RFC 822 numeric zone is applied");
    Check(rss_parse_date("nonsense") == 0, "garbage date returns 0");
    char longdate[64];
    int32_t dec6 = rss_parse_date("2026-12-06T00:00:00Z");
    ru_date_long(dec6, longdate, (int)sizeof(longdate));
    Check(strcmp(longdate, "Sunday 6 December") == 0, "calendar weekday is correct");

    RssFeedMeta meta;
    RssItem items[8];
    meta.title[0] = '\0';
    int n = rss_xml_parse(kFeedA, (int)strlen(kFeedA), &meta, items, 8);
    Check(n == 3, "RSS 2.0 yields three items");
    Check(strcmp(meta.title, "Example Feed") == 0, "channel title captured");
    Check(strcmp(items[0].title, "Cats & Dogs") == 0, "CDATA title entity-decoded");
    Check(strcmp(items[1].title, "Second story — now") == 0, "named entity decoded in title");
    Check(strcmp(items[1].summary, "Plain <text> summary with spaces.") == 0, "summary stripped and spaced");
    Check(items[0].pub == rfc, "pubDate parsed");

    meta.title[0] = '\0';
    n = rss_xml_parse(kFeedB, (int)strlen(kFeedB), &meta, items, 8);
    Check(n == 2, "Atom yields two entries");
    Check(strcmp(meta.title, "Atom Daily") == 0, "feed title captured");
    Check(strcmp(items[0].title, "Atom first") == 0, "Atom html title stripped");
    Check(strcmp(items[0].link, "https://atom.example/1") == 0, "alternate link preferred over self");
    Check(items[0].pub == 1797231600, "Atom published date parsed");
    Check(strcmp(items[0].summary, "Atom summary with & and — dash.") == 0, "Atom summary decoded");

    const char* html =
        "<html><head><style>x</style><script>var bad=1;</script></head><body>"
        "<nav>menu</nav><h1>Title</h1><p>One &amp; two <b>bold</b>.</p>"
        "<p>Three&nbsp;four &#8220;quoted&#8221;.</p><footer>foot</footer></body></html>";
    char text[512];
    bool cut = false;
    int len = rh_html_to_text(html, (int)strlen(html), text, (int)sizeof(text), &cut);
    Check(len > 0 && strstr(text, "One & two bold.") != NULL, "HTML text keeps paragraph text");
    Check(strstr(text, "Three four “quoted”.") != NULL, "nbsp and numeric entities decoded");
    Check(strstr(text, "bad") == NULL && strstr(text, "menu") == NULL, "script and nav dropped");
    Check(strstr(text, "<") == NULL, "no tags left");

    char a[20], b[20], c[20];
    ru_key(a, "https://example.com/x", "X", "F");
    ru_key(b, "https://example.com/x", "Other", "G");
    ru_key(c, "https://example.com/y", "X", "F");
    Check(strcmp(a, b) == 0, "same link gives the same key");
    Check(strcmp(a, c) != 0, "different links give different keys");
}

static void TestFirstRunFetch(void) {
    Section("first run: fetch, digest, order");
    ResetAll();
    BuildLongArticle();
    LaunchWithFeeds();

    Check(S.feed_count == 2, "two feeds loaded");
    Check(S.item_count == 5, "five items merged from two feeds");
    Check(S.queue_count == 5, "all five fit the ten-item digest");
    Check(S.queue_day == ru_day(g_now), "queue is marked for today");
    Check(strcmp(S.queue[0].title, "Cats & Dogs") == 0, "newest item first");
    Check(strcmp(S.queue[1].title, "Atom first") == 0, "second newest next");
    Check(strcmp(S.feeds[0].title, "Example Feed") == 0, "feed title learned from the document");
    Check(S.feeds[0].ok && S.feeds[1].ok, "both feeds report success");
    Check(S.feeds[0].last_fetch == g_now, "last fetch time recorded");
    Check(g_requests == 2, "one request per feed");
    Check(g_ua_ok == 2, "User-Agent identifies Mos");
    Check(FsHas("feeds.txt") && FsHas("items.txt") && FsHas("queue.txt"), "state files written");
    Check(g_screen == SCR_DIGEST, "digest screen shown");
    Check(CanvasHas("Cats & Dogs"), "digest draws the first title");
    Check(CanvasHas("TODAY'S DIGEST"), "digest header drawn");
}

static void TestReading(void) {
    Section("reading: full text, pagination, position, cache");
    // state carried from TestFirstRunFetch
    int before = g_requests;
    TapAction(ACT_OPEN + 0);
    Check(g_screen == SCR_READ, "tapping an item opens the reader");
    Check(g_requests == before + 1, "one page request when not cached");
    Check(g_view_source == 0, "full article text used");
    Check(g_text_len > 2000, "article text is substantial");
    Check(CanvasHas("First paragraph") == false, "long article starts at paragraph 1");
    Check(CanvasHas("Paragraph 1 of the article"), "article body drawn");
    Check(CanvasCount("Cats & Dogs") == 1, "title is not repeated in the body");
    Check(CanvasHas("NAVNOISE") == false && CanvasHas("SCRIPT") == false, "page noise stripped");
    Check(g_pages >= 3, "article paginates over several pages");
    char path[64];
    snprintf(path, sizeof(path), "articles/%s.txt", S.queue[0].key);
    Check(FsHas(path), "article text cached under its key");

    TapAction(ACT_NEXT);
    Check(g_page == 1, "tap right turns the page");
    TapAction(ACT_NEXT);
    TapAction(ACT_NEXT);
    Check(g_turns == 3, "three page turns counted");
    Key(MOS_KEY_RIGHT);
    Check(g_page == 4, "keyboard turn works");
    Check(FsHas("pos.txt"), "position saved after four turns");
    Check(strstr(FsText("pos.txt"), S.queue[0].key) != NULL, "position line carries the item key");

    TapAction(ACT_BACK);
    Check(g_screen == SCR_DIGEST, "back returns to the digest");

    int saved_page = g_page;
    TapAction(ACT_OPEN + 0);
    Check(g_page == saved_page, "reopening restores the saved page");
    Check(g_requests == before + 1, "cached article is not fetched again");
}

static void TestMarkDoneKeepSkip(void) {
    Section("actions: done, keep, skip");
    char first_key[20];
    snprintf(first_key, sizeof(first_key), "%s", S.queue[0].key);
    int queue_before = S.queue_count;
    TapAction(ACT_DONE);
    Check(S.queue_count == queue_before - 1, "done removes the item from the queue");
    Check(g_screen == SCR_DIGEST, "done returns to the digest");
    Check(!Eligible(first_key, ru_day(g_now)), "a done item never returns");

    // next item: Atom first - its page is not canned, so the summary is used
    TapAction(ACT_OPEN + 0);
    Check(g_screen == SCR_READ, "second item opens");
    Check(g_view_source == 1, "summary used when the page is unavailable");
    Check(CanvasHas("Atom summary"), "summary text is shown");
    Check(S.kept_count == 0, "nothing kept yet");
    TapAction(ACT_KEEP);
    Check(S.kept_count == 1, "keep adds to the archive");
    Check(g_screen == SCR_DIGEST, "keep returns to the digest");
    char kpath[64];
    snprintf(kpath, sizeof(kpath), "articles/%s.txt", S.kept[0].key);
    Check(FsHas(kpath), "kept item's text is cached for offline reading");
    Check(FsHas("kept.txt"), "kept.txt written");

    // skip the next one: it should open the following item
    int skip_index = S.queue_count;
    char skip_key[20];
    snprintf(skip_key, sizeof(skip_key), "%s", S.queue[0].key);
    TapAction(ACT_OPEN + 0);
    TapAction(ACT_SKIP);
    Check(S.queue_count == skip_index - 1, "skip removes it from today's queue");
    Check(g_screen == SCR_READ, "skip moves straight to the next item");
    Check(g_view_index == 0, "the next item took the same place");
    Check(!Eligible(skip_key, ru_day(g_now)), "skipped item is out for today");
    Check(Eligible(skip_key, ru_day(g_now) + 1), "skipped item returns tomorrow");
}

static void TestEndState(void) {
    Section("end state: done for today, no more");
    // finish the two items left
    while (S.queue_count > 0) {
        if (g_screen != SCR_READ) {
            TapAction(ACT_OPEN + 0);
        }
        TapAction(ACT_DONE);
    }
    Check(g_screen == SCR_END, "empty queue lands on the end screen");
    Check(CanvasHas("Done for today."), "end screen says done for today");
    Check(CanvasHas("Next fetch:"), "next fetch time shown");
    Check(HitAction(ACT_GET) < 0, "no 'get more' action on the end screen");
    Check(HitAction(ACT_FEEDS) >= 0 && HitAction(ACT_ARCHIVE) >= 0, "feeds and archive remain reachable");
    Check(S.queue_day == ru_day(g_now), "the day stays closed");
}

static void TestOfflineNextDay(void) {
    Section("offline next day: cache, skipped returns, no retry loop");
    ResetUi();
    CannedReset();
    g_mock_offline = true;
    g_now += 86400; /* next day */
    int rc = Launch();
    Check(rc == 0, "app starts with no network");
    Check(g_requests == 1, "fetch stops after the first transport failure");
    Check(S.queue_count == 1, "only the skipped item is eligible today");
    Check(strcmp(S.queue[0].title, "Second story — now") == 0, "the skipped item came back");
    Check(g_notice[0] != '\0', "offline notice set");
    Check(g_screen == SCR_DIGEST, "digest shown from saved items");
    Check(CanvasHas("Second story"), "saved item listed offline");

    int before = g_requests;
    TapAction(ACT_OPEN + 0);
    Check(g_screen == SCR_READ, "saved item opens offline");
    Check(g_view_source == 1, "summary text readable without network");
    Check(g_requests == before, "no network request for an uncached page when offline");
    Check(CanvasHas("Plain <text> summary"), "summary is the article body");

    // archived item is readable from the cache with no request at all
    TapAction(ACT_BACK);
    TapAction(ACT_ARCHIVE);
    Check(g_screen == SCR_ARCHIVE, "archive opens");
    Check(CanvasHas("Atom first"), "kept item listed");
    int before2 = g_requests;
    TapAction(ACT_KEPT + 0);
    Check(g_screen == SCR_READ, "kept item opens");
    Check(g_requests == before2, "kept text comes from the cache");
    Check(CanvasHas("Atom summary"), "kept summary text readable offline");
    TapAction(ACT_BACK);
    Check(g_screen == SCR_ARCHIVE, "back returns to the archive");
    TapAction(ACT_BACK);
    Check(g_screen == SCR_END || g_screen == SCR_DIGEST, "back leaves the archive");
}

static void TestSettings(void) {
    Section("settings: daily cap, auto-fetch off");
    if (g_screen != SCR_END && g_screen != SCR_DIGEST) {
        Section("(reset to home)");
        ResetAll();
        CannedReset();
        WriteTwoFeeds();
        LaunchWithFeeds();
    }
    TapAction(ACT_SETTINGS);
    Check(g_screen == SCR_SETTINGS, "settings screen opens");
    ClickButton("5");
    Check(S.daily == 5, "five-a-day selected");
    Check(strcmp(SettingValue("rss.daily"), "5") == 0, "daily setting persisted");
    ClickButtonPrefix("Auto-fetch:");
    Check(!S.auto_fetch, "auto-fetch toggled off");
    Check(strcmp(SettingValue("rss.auto"), "0") == 0, "auto setting persisted");
    ClickButton("Back");
    Check(g_screen == SCR_DIGEST || g_screen == SCR_END || g_screen == SCR_EMPTY, "back leaves settings");

    // next day with auto off: no requests, queue capped at 5
    g_now += 86400;
    CannedReset();
    WriteTwoFeeds();
    int rc = Launch();
    Check(rc == 0, "app starts with auto-fetch off");
    Check(g_requests == 0, "no automatic request when auto-fetch is off");
    Check(S.daily == 5, "daily cap survives a restart");
    Check(S.queue_count <= 5, "queue respects the cap");
}

static void TestFeedsScreen(void) {
    Section("feeds: add, edit, remove, suggestions");
    Launch(); /* rebuild the UI on the current state */
    TapAction(ACT_FEEDS);
    Check(g_screen == SCR_FEEDS, "feeds screen opens");

    int before = S.feed_count;
    ClickButton("Add"); /* empty URL: rejected */
    Check(S.feed_count == before, "empty URL is rejected");

    A->set_text(H, w_url, "example.org/newfeed");
    ClickButton("Add");
    Check(S.feed_count == before + 1, "URL without a scheme is added");
    Check(strstr(FsText("feeds.txt"), "https://example.org/newfeed") != NULL, "normalized URL persisted");

    A->set_text(H, w_url, "https://example.org/newfeed");
    ClickButton("Add");
    Check(S.feed_count == before + 1, "duplicate feed is rejected");

    ClickListRow(0);
    A->set_text(H, w_url, "https://example.com/rss2");
    ClickButton("Save");
    Check(strcmp(S.feeds[0].url, "https://example.com/rss2") == 0, "selected feed URL edited");

    ClickListRow(0);
    ClickButton("Remove");
    Check(S.feed_count == before, "feed removed after confirmation");

    ClickButton("Suggested");
    Check(g_screen == SCR_SUGGEST, "suggestions screen opens");
    Check(CanvasHas("Offered, never added for you"), "suggestions are offered, not added");
    int before_s = S.feed_count;
    TapAction(ACT_SUGGEST + 0);
    Check(S.feed_count == before_s + 1, "tapping a suggestion adds it");
    TapAction(ACT_BACK);
    Check(g_screen == SCR_FEEDS, "back from suggestions");
}

static void TestPersistence(void) {
    Section("persistence: reload the stores");
    RssState fresh;
    bool ok = rs_load(&fresh, &g_api, g_api.host_context);
    Check(ok, "rs_load succeeds");
    Check(fresh.feed_count == S.feed_count, "feed count survives reload");
    Check(fresh.seen_count == S.seen_count, "seen records survive reload");
    Check(fresh.kept_count == S.kept_count, "kept records survive reload");
    Check(fresh.queue_day == S.queue_day, "queue day survives reload");
    Check(fresh.pos_count > 0, "positions survive reload");
    Check(fresh.daily == S.daily && fresh.auto_fetch == S.auto_fetch, "settings survive reload");
}

static void TestIdentityAndLandscape(void) {
    Section("identity: masthead, read states, landscape layout");
    ResetAll();
    BuildLongArticle();
    LaunchWithFeeds();
    Check(CanvasHas("QUEUE"), "digest masthead carries the QUEUE state");
    Check(CanvasHas("0 OF 10 READ"), "digest masthead shows the day's read count");
    TapAction(ACT_OPEN + 0);
    Check(CanvasHas("READING"), "reader masthead carries the READING state");
    TapAction(ACT_BACK);
    TapAction(ACT_OPEN + 1);
    TapAction(ACT_KEEP);
    Check(g_screen == SCR_DIGEST, "keep returns to the queue");
    TapAction(ACT_ARCHIVE);
    Check(CanvasHas("KEPT"), "archive carries the KEPT state");
    Check(CanvasHas("Kept items"), "archive keeps its title");
    TapAction(ACT_BACK);
    Check(g_screen == SCR_DIGEST, "archive back returns to the queue");

    while (S.queue_count > 0) {
        if (g_screen != SCR_READ) {
            TapAction(ACT_OPEN + 0);
        }
        TapAction(ACT_DONE);
    }
    Check(CanvasHas("EDITION CLOSED"), "end state carries the closed-edition banner");

    /* The simulator's landscape app area is 800x480 (800x524 minus 44). */
    g_api.width = 800;
    g_api.height = 480;
    ResetAll();
    BuildLongArticle();
    LaunchWithFeeds();
    Check(g_screen == SCR_DIGEST, "digest launches at landscape");
    Check(CanvasHas("QUEUE"), "landscape digest carries the QUEUE state");
    Check(HitAction(ACT_OPEN + 0) >= 0, "landscape digest rows remain tappable");
    TapAction(ACT_OPEN + 0);
    Check(g_screen == SCR_READ, "landscape opens the reader");
    Check(CanvasHas("READING"), "landscape reader carries the READING state");
    TapAction(ACT_DONE);
    while (S.queue_count > 0) {
        if (g_screen != SCR_READ) {
            TapAction(ACT_OPEN + 0);
        }
        TapAction(ACT_DONE);
    }
    Check(g_screen == SCR_END, "landscape reaches the end state");
    Check(CanvasHas("Done for today."), "landscape end state names done for today");
    Check(HitAction(ACT_FEEDS) >= 0 && HitAction(ACT_ARCHIVE) >= 0,
          "landscape end buttons remain reachable");
    g_api.width = 684;
    g_api.height = 1212;
    ResetAll();
}

int main(void) {
    printf("rss host_drive: ABI %d, %dx%d\n", MOS_ABI_VERSION, g_api.width, g_api.height);
    TestParsers();
    TestFirstRunFetch();
    TestReading();
    TestMarkDoneKeepSkip();
    TestEndState();
    TestOfflineNextDay();
    TestSettings();
    TestFeedsScreen();
    TestPersistence();
    TestIdentityAndLandscape();
    printf("\n%d checks, %d failures\n", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
