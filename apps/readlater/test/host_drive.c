/*
 * host_drive.c — scripted host test for apps/readlater (not shipped).
 *
 *   apps/readlater/test/run.sh
 *
 * mos/sdk/host/mos_host.c only proves the app loads against a stub. This harness
 * is the real check: an in-memory app filesystem with real dir_list JSON,
 * deterministic font metrics, a greedy word wrapper, canvas text recording,
 * scripted taps / keys / touches and dialogs. It asserts:
 *
 *   - missing inbox: an explicit state with How to send / Try again
 *   - queue scan: header title + decoded entities, newest-first sort, ignored
 *     directories and non-articles, unreadable files still listed
 *   - open: pagination from text_wrap, body inside the box, FULL refresh
 *   - turns: keys, tap zones, FAST refresh, CLEAN every ten, saved byte offset
 *   - restore: reopen lands on the saved page
 *   - done: file moved to archive/, position dropped, queue reloaded
 *   - delete: dialog answer yes removes, no keeps; reader stays put on no
 *   - empty state once everything is done/deleted
 *   - pure helpers: entities, body clean-up, words, minutes, sizes, dates,
 *     hosts, headers (BOM/CRLF/title:), UTF-8 clipping
 *   - fallback wrapper: pagination still works when the host has no text_wrap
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

/* --------------------------------------------------------------- fake FS */

typedef struct {
    char path[192];
    char* data;
    int32_t size;
    int32_t cap;
    int32_t pos;
    bool used;
    bool is_dir;
    bool locked;
} F;

static F g_fs[96];

static void FsReset(void) {
    for (int i = 0; i < 96; ++i) {
        free(g_fs[i].data);
        memset(&g_fs[i], 0, sizeof(g_fs[i]));
    }
}

static F* Find(const char* path) {
    if (path == NULL) {
        return NULL;
    }
    for (int i = 0; i < 96; ++i) {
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
    for (int i = 0; i < 96; ++i) {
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

static void DirMake(const char* path) {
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

static void Put(const char* path, const char* text, bool locked) {
    char parent[192];
    snprintf(parent, sizeof(parent), "%s", path);
    char* slash = strrchr(parent, '/');
    if (slash != NULL) {
        *slash = '\0';
        DirMake(parent);
    }
    F* f = Create(path, false);
    if (f == NULL) {
        return;
    }
    int32_t n = (int32_t)strlen(text);
    f->data = (char*)realloc(f->data, (size_t)n + 1);
    memcpy(f->data, text, (size_t)n + 1);
    f->size = n;
    f->cap = n + 1;
    f->pos = 0;
    f->locked = locked;
}

static void RemovePath(const char* path) {
    F* f = Find(path);
    if (f != NULL) {
        free(f->data);
        memset(f, 0, sizeof(*f));
    }
}

static bool FileExists(const char* path) {
    F* f = Find(path);
    return f != NULL && !f->is_dir;
}

static char* FileText(const char* path) {
    F* f = Find(path);
    if (f == NULL || f->is_dir || f->data == NULL) {
        return NULL;
    }
    char* copy = (char*)malloc((size_t)f->size + 1);
    memcpy(copy, f->data, (size_t)f->size);
    copy[f->size] = '\0';
    return copy;
}

/* ---------------------------------------------------------------- widgets */

typedef struct {
    int id;
    char kind[16];
    char text[4096];
    mos_event_cb cb;
    void* ctx;
    bool live;
    int32_t x, y, w, h;
    void* parent;
} Tw;

static Tw g_w[700];
static int g_wn;
static void* g_key_target;
static char g_rows[64][512];
static int g_row_count;

static Tw* NewWidget(const char* kind, const char* text, mos_event_cb cb, void* ctx) {
    if (g_wn >= 700) {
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
    return w;
}

static void* M_Root(void* h) { (void)h; return (void*)0x1000; }

static void* M_Label(void* h, void* p, mos_rect_t r, const char* t) {
    (void)h;
    Tw* w = NewWidget("label", t, NULL, NULL);
    if (w != NULL) {
        w->x = r.x; w->y = r.y; w->w = r.w; w->h = r.h;
        w->parent = p;
    }
    return w;
}

static void* M_Button(void* h, void* p, mos_rect_t r, const char* t, mos_event_cb cb, void* c) {
    (void)h;
    Tw* w = NewWidget("button", t, cb, c);
    if (w != NULL) {
        w->x = r.x; w->y = r.y; w->w = r.w; w->h = r.h;
        w->parent = p;
    }
    return w;
}

static void* M_TextArea(void* h, void* p, mos_rect_t r, const char* t, uint32_t m, mos_event_cb cb,
                        void* c) {
    (void)h; (void)m;
    Tw* w = NewWidget("text_area", t, cb, c);
    if (w != NULL) {
        w->x = r.x; w->y = r.y; w->w = r.w; w->h = r.h;
        w->parent = p;
    }
    return w;
}

static void* M_List(void* h, void* p, mos_rect_t r, mos_event_cb cb, void* c) {
    (void)h;
    g_row_count = 0;
    Tw* w = NewWidget("list", "", cb, c);
    if (w != NULL) {
        w->x = r.x; w->y = r.y; w->w = r.w; w->h = r.h;
        w->parent = p;
    }
    return w;
}

static int32_t M_RowAdd(void* h, void* list, const char* text) {
    (void)h; (void)list;
    if (g_row_count < 64) {
        snprintf(g_rows[g_row_count], sizeof(g_rows[0]), "%s", text != NULL ? text : "");
    }
    return g_row_count++;
}

static void* M_Image(void* h, void* p, mos_rect_t r, const mos_bitmap_t* b) {
    (void)h; (void)p; (void)r; (void)b;
    return NULL;
}

static void* M_Canvas(void* h, void* p, mos_rect_t r, mos_event_cb cb, void* c) {
    (void)h;
    Tw* w = NewWidget("canvas", "", cb, c);
    if (w != NULL) {
        w->x = r.x; w->y = r.y; w->w = r.w; w->h = r.h;
        w->parent = p;
    }
    return w;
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
    (void)h; (void)w; (void)s;
}
static void M_SetEnabled(void* h, void* w, bool e) { (void)h; (void)w; (void)e; }
static void M_SetVisible(void* h, void* w, bool v) { (void)h; (void)w; (void)v; }
static void M_SetRect(void* h, void* w, mos_rect_t r) { (void)h; (void)w; (void)r; }
static void M_Clear(void* h, void* w) { (void)h; (void)w; }

static void M_Destroy(void* h, void* w) {
    (void)h;
    if (w != NULL) {
        ((Tw*)w)->live = false;
        if (g_key_target == w) {
            g_key_target = NULL;
        }
    }
}

static void M_Invalidate(void* h, void* w) { (void)h; (void)w; }
static int32_t M_GetCursor(void* h, void* w) { (void)h; (void)w; return 0; }
static void M_SetCursor(void* h, void* w, int32_t o) { (void)h; (void)w; (void)o; }
static void M_InsertText(void* h, void* w, int32_t o, const char* t) { (void)h; (void)w; (void)o; (void)t; }
static void M_ReplaceText(void* h, void* w, int32_t a, int32_t b, const char* t) {
    (void)h; (void)w; (void)a; (void)b; (void)t;
}
static void M_Focus(void* h, void* w) { (void)h; g_key_target = w; }
static void M_Keyboard(void* h, void* w, bool s) { (void)h; (void)w; (void)s; }

static bool g_dialog_shown;
static int g_dialog_answer = 1;
static char g_dialog_title[128];
static char g_dialog_text[256];
static bool g_auto_answer = true;

static void M_DialogMessage(void* h, const char* t, const char* x, mos_event_cb cb, void* c) {
    (void)h;
    snprintf(g_dialog_title, sizeof(g_dialog_title), "%s", t != NULL ? t : "");
    snprintf(g_dialog_text, sizeof(g_dialog_text), "%s", x != NULL ? x : "");
    g_dialog_shown = true;
    int32_t answer = 1;
    if (cb != NULL) {
        cb(NULL, MOS_EVENT_SUBMIT, &answer, c);
    }
}

static void M_DialogConfirm(void* h, const char* t, const char* x, mos_event_cb cb, void* c) {
    (void)h;
    snprintf(g_dialog_title, sizeof(g_dialog_title), "%s", t != NULL ? t : "");
    snprintf(g_dialog_text, sizeof(g_dialog_text), "%s", x != NULL ? x : "");
    g_dialog_shown = true;
    if (g_auto_answer && cb != NULL) {
        int32_t answer = g_dialog_answer;
        cb(NULL, MOS_EVENT_SUBMIT, &answer, c);
    }
}

static char g_last_toast[160];

static void M_Toast(void* h, const char* t) {
    (void)h;
    snprintf(g_last_toast, sizeof(g_last_toast), "%s", t != NULL ? t : "");
    printf("      toast: %s\n", g_last_toast);
}

/* ---------------------------------------------------------------- metrics */

static const void* M_FontLoad(void* h, const char* n, int32_t s) {
    (void)h; (void)n;
    if (s <= 0) {
        s = 16;
    }
    return (const void*)(intptr_t)(s + 1000);
}

static void M_FontFree(void* h, const void* f) { (void)h; (void)f; }

static int32_t FontSize(const void* f) {
    intptr_t v = (intptr_t)f;
    return v > 1000 ? (int32_t)(v - 1000) : 16;
}

static void M_Measure(void* h, const void* f, const char* t, int32_t max_w, int32_t* w, int32_t* hh) {
    (void)h;
    int32_t tw = (int32_t)strlen(t != NULL ? t : "") * 8;
    if (w != NULL) {
        *w = (max_w > 0 && tw > max_w) ? max_w : tw;
    }
    if (hh != NULL) {
        *hh = (FontSize(f) * 13) / 10;
    }
}

static int32_t Utf8Step(const char* s, int32_t at, int32_t len) {
    unsigned char c = (unsigned char)s[at];
    int32_t n = 1;
    if ((c & 0xE0) == 0xC0) {
        n = 2;
    } else if ((c & 0xF0) == 0xE0) {
        n = 3;
    } else if ((c & 0xF8) == 0xF0) {
        n = 4;
    }
    return at + n > len ? len - at : n;
}

static bool g_wrap_broken;
static bool g_rename_ok = true;

static int32_t M_Wrap(void* h, const void* f, const char* t, int32_t width, int32_t* off,
                      int32_t max) {
    (void)h; (void)f;
    if (g_wrap_broken) {
        return 0;
    }
    int32_t limit = width / 8;
    int32_t len = (int32_t)strlen(t != NULL ? t : "");
    int32_t starts[4096];
    int32_t n = 0;
    int32_t pos = 0;
    int32_t line_start = 0;
    int32_t col = 0;
    int32_t last_space = -1;
    if (limit < 1) {
        limit = 1;
    }
    starts[n++] = 0;
    while (pos < len) {
        char c = t[pos];
        if (c == '\n') {
            ++pos;
            line_start = pos;
            col = 0;
            last_space = -1;
            if (n < 4096) {
                starts[n++] = pos;
            }
            continue;
        }
        if (c == ' ') {
            last_space = pos;
        }
        pos += Utf8Step(t, pos, len);
        ++col;
        if (col >= limit && pos < len) {
            int32_t brk = (last_space > line_start) ? last_space : pos;
            line_start = brk;
            while (line_start < len && t[line_start] == ' ') {
                ++line_start;
            }
            pos = line_start;
            col = 0;
            last_space = -1;
            if (n < 4096) {
                starts[n++] = line_start;
            }
        }
    }
    if (off != NULL) {
        int32_t count = max < n ? max : n;
        for (int32_t i = 0; i < count; ++i) {
            off[i] = starts[i];
        }
        return count;
    }
    return n;
}

/* ---------------------------------------------------------------- drawing */

typedef struct {
    char text[512];
    int32_t x;
    int32_t y;
    int32_t font_size;
} Drawn;

static Drawn g_drawn[4000];
static int g_drawn_n;
static int g_commits;
static int g_out_of_box;
static uint32_t g_modes[128];
static int g_mode_n;

static void M_CClear(void* h, void* c, uint8_t level) {
    (void)h; (void)c; (void)level;
    g_drawn_n = 0;
}
static void M_CPixel(void* h, void* c, int32_t x, int32_t y, uint8_t l) { (void)h; (void)c; (void)x; (void)y; (void)l; }
static void M_CLine(void* h, void* c, int32_t a, int32_t b, int32_t d, int32_t e, uint8_t l) {
    (void)h; (void)c; (void)a; (void)b; (void)d; (void)e; (void)l;
}
static void M_CRect(void* h, void* c, mos_rect_t r, uint8_t l, int32_t t, bool f) {
    (void)h; (void)c; (void)r; (void)l; (void)t; (void)f;
}
static void M_CText(void* h, void* c, const void* f, int32_t x, int32_t y, const char* t, uint8_t l) {
    (void)h; (void)c; (void)l;
    if (g_drawn_n < 4000) {
        Drawn* d = &g_drawn[g_drawn_n++];
        snprintf(d->text, sizeof(d->text), "%s", t != NULL ? t : "");
        d->x = x;
        d->y = y;
        d->font_size = FontSize(f);
    }
    if (f == g_font_body && g_line_h > 0) {
        if (y < 0 || y + g_line_h > g_body_rect.h - 30) {
            ++g_out_of_box;
        }
    }
}
static void M_CBlit(void* h, void* c, const mos_bitmap_t* b, int32_t x, int32_t y, uint8_t t) {
    (void)h; (void)c; (void)b; (void)x; (void)y; (void)t;
}
static void M_CCommit(void* h, void* c) { (void)h; (void)c; ++g_commits; }

static void M_DisplayRefresh(void* h, uint32_t mode) {
    (void)h;
    if (g_mode_n < 128) {
        g_modes[g_mode_n++] = mode;
    }
}

/* ---------------------------------------------------------------- storage */

static void* M_FOpen(void* h, const char* p, uint32_t flags) {
    (void)h;
    F* f = Find(p);
    if (f != NULL && f->is_dir) {
        return NULL;
    }
    if (f != NULL && f->locked) {
        return NULL;
    }
    if (f == NULL) {
        if ((flags & (MOS_FILE_WRITE | MOS_FILE_CREATE)) == 0) {
            return NULL;
        }
        f = Create(p, false);
        if (f == NULL) {
            return NULL;
        }
    }
    if (flags & MOS_FILE_TRUNCATE) {
        f->size = 0;
        if (f->data != NULL) {
            f->data[0] = '\0';
        }
    }
    f->pos = (flags & MOS_FILE_APPEND) ? f->size : 0;
    return f;
}

static int32_t M_FRead(void* h, void* fp, void* b, uint32_t n) {
    (void)h;
    F* f = (F*)fp;
    if (f == NULL || f->is_dir) {
        return -1;
    }
    int32_t left = f->size - f->pos;
    if (left <= 0) {
        return 0;
    }
    if ((int32_t)n > left) {
        n = (uint32_t)left;
    }
    if (f->data != NULL) {
        memcpy(b, f->data + f->pos, n);
    }
    f->pos += (int32_t)n;
    return (int32_t)n;
}

static int32_t M_FWrite(void* h, void* fp, const void* b, uint32_t n) {
    (void)h;
    F* f = (F*)fp;
    if (f == NULL || f->is_dir) {
        return -1;
    }
    if (f->pos + (int32_t)n > f->cap) {
        int32_t cap = f->pos + (int32_t)n + 256;
        f->data = (char*)realloc(f->data, (size_t)cap);
        f->cap = cap;
    }
    memcpy(f->data + f->pos, b, n);
    f->pos += (int32_t)n;
    if (f->pos > f->size) {
        f->size = f->pos;
    }
    return (int32_t)n;
}

static int32_t M_FSeek(void* h, void* fp, int64_t o, int w) {
    (void)h;
    F* f = (F*)fp;
    if (f == NULL) {
        return -1;
    }
    if (w == 0) {
        f->pos = (int32_t)o;
    } else if (w == 1) {
        f->pos += (int32_t)o;
    } else {
        f->pos = f->size + (int32_t)o;
    }
    if (f->pos < 0) {
        f->pos = 0;
    }
    return 0;
}

static int64_t M_FSize(void* h, void* fp) { (void)h; return fp != NULL ? ((F*)fp)->size : 0; }
static void M_FClose(void* h, void* fp) { (void)h; (void)fp; }
static mos_result_t M_FTrunc(void* h, const char* p, int64_t size) {
    (void)h;
    F* f = Find(p);
    if (f == NULL) {
        return MOS_ERR_IO;
    }
    if (size < f->size) {
        f->size = (int32_t)size;
    }
    return MOS_OK;
}
static mos_result_t M_FRemove(void* h, const char* p) {
    (void)h;
    F* f = Find(p);
    if (f == NULL) {
        return MOS_OK;
    }
    free(f->data);
    memset(f, 0, sizeof(*f));
    return MOS_OK;
}
static mos_result_t M_FRename(void* h, const char* a, const char* b) {
    (void)h;
    if (!g_rename_ok) {
        return MOS_ERR_IO;
    }
    F* f = Find(a);
    if (f == NULL) {
        return MOS_ERR_IO;
    }
    F* dest = Find(b);
    if (dest != NULL && dest != f) {
        free(dest->data);
        memset(dest, 0, sizeof(*dest));
    }
    snprintf(f->path, sizeof(f->path), "%s", b);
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

/* JSON-escape a file name the way a device host may: raw ASCII, \uXXXX for
 * everything else (so the app's unescaper is exercised). */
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

static int32_t M_DirList(void* h, const char* path, void* out, uint32_t max) {
    (void)h;
    if (path != NULL && path[0] != '\0' && Find(path) == NULL) {
        return MOS_ERR_IO;
    }
    char json[8192];
    int32_t n = 0;
    json[n++] = '[';
    bool first = true;
    for (int i = 0; i < 96; ++i) {
        if (!g_fs[i].used) {
            continue;
        }
        const char* name = NULL;
        if (!DirectChild(path != NULL ? path : "", g_fs[i].path, &name)) {
            continue;
        }
        if (strcmp(g_fs[i].path, path != NULL ? path : "") == 0) {
            continue;
        }
        if (!first) {
            json[n++] = ',';
        }
        first = false;
        char escaped[512];
        JsonName(escaped, sizeof(escaped), name);
        n += snprintf(json + n, sizeof(json) - (size_t)n,
                      "{\"name\":\"%s\",\"type\":\"%s\",\"size\":%d}", escaped,
                      g_fs[i].is_dir ? "dir" : "file", g_fs[i].size);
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
    (void)h; (void)p; (void)b; (void)n;
    if (r != NULL) {
        *r = 0;
    }
    return MOS_OK;
}

static int32_t M_DirCreate(void* h, const char* p) {
    (void)h;
    DirMake(p);
    return MOS_OK;
}

/* ---------------------------------------------------------------- system */

static int64_t M_Time(void* h) { (void)h; return 1797300000; }
static int32_t M_Battery(void* h) { (void)h; return 88; }
static void M_Notify(void* h, const char* t, const char* x) { (void)h; (void)t; (void)x; }
static void M_Vibrate(void* h, uint32_t ms) { (void)h; (void)ms; }
static void M_KeepAwake(void* h, bool on) { (void)h; (void)on; }
static void M_Exit(void* h, int32_t c) { (void)h; (void)c; }
static bool M_SetGet(void* h, const char* k, char* o, uint32_t n) {
    (void)h; (void)k; (void)o; (void)n;
    return false;
}
static bool M_SetSet(void* h, const char* k, const char* v) { (void)h; (void)k; (void)v; return true; }
static void* M_TaskSpawn(void* h, void (*fn)(void*), void* a, const char* n, uint32_t s, int32_t p) {
    (void)h; (void)fn; (void)a; (void)n; (void)s; (void)p;
    return NULL;
}
static void M_TaskJoin(void* h, void* t) { (void)h; (void)t; }
static void* M_Mutex(void* h) { (void)h; return NULL; }
static bool M_Lock(void* h, void* m, uint32_t t) { (void)h; (void)m; (void)t; return true; }
static void M_Unlock(void* h, void* m) { (void)h; (void)m; }
static void M_Sleep(void* h, uint32_t ms) { (void)h; (void)ms; }
static int32_t M_Http(void* h, const char* m, const char* u, const char* hd, const uint8_t* b,
                      uint32_t l, void (*cb)(void*, const uint8_t*, uint32_t), void* c) {
    (void)h; (void)m; (void)u; (void)hd; (void)b; (void)l; (void)cb; (void)c;
    return MOS_ERR_UNSUPPORTED;
}
static int32_t M_HttpEx(void* h, const char* m, const char* u, const char* hd, const uint8_t* b,
                        uint32_t l, uint32_t t, int32_t* s,
                        void (*cb)(void*, const uint8_t*, uint32_t), void* c) {
    (void)h; (void)m; (void)u; (void)hd; (void)b; (void)l; (void)t; (void)cb; (void)c;
    if (s != NULL) {
        *s = 0;
    }
    return MOS_ERR_UNSUPPORTED;
}
static int32_t M_SharedAt(void* h, const char* p, int64_t o, void* b, uint32_t n, uint32_t* r) {
    (void)h; (void)p; (void)o; (void)b; (void)n;
    if (r != NULL) {
        *r = 0;
    }
    return MOS_OK;
}
static bool M_SecSet(void* h, const char* k, const char* v) { (void)h; (void)k; (void)v; return true; }
static bool M_SecGet(void* h, const char* k, char* o, uint32_t n) { (void)h; (void)k; (void)o; (void)n; return false; }
static bool M_SecRemove(void* h, const char* k) { (void)h; (void)k; return true; }
static int32_t M_FontCount(void* h) { (void)h; return 1; }
static const char* M_FontName(void* h, int32_t i) { (void)h; return i == 0 ? "Montserrat" : NULL; }
static bool M_FontAvail(void* h, const char* n) { (void)h; return n != NULL && strcmp(n, "Montserrat") == 0; }

static struct mos_api g_api = {
    .abi_version = MOS_ABI_VERSION,
    .struct_size = sizeof(struct mos_api),
    .caps = MOS_CAP_UI | MOS_CAP_CANVAS | MOS_CAP_FONTS | MOS_CAP_TOUCH | MOS_CAP_KEYBOARD |
            MOS_CAP_STORAGE | MOS_CAP_DIALOGS | MOS_CAP_NOTIFY,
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
};

/* ------------------------------------------------------------------ tools */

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

static void TapButton(const char* text) {
    Tw* b = FindLive("button", text);
    Check(b != NULL, text);
    if (b != NULL && b->cb != NULL) {
        b->cb(b, MOS_EVENT_CLICK, NULL, b->ctx);
    }
}

static bool AnyLabel(const char* needle) {
    for (int i = 0; i < g_wn; ++i) {
        if (g_w[i].live && strcmp(g_w[i].kind, "label") == 0 && strstr(g_w[i].text, needle) != NULL) {
            return true;
        }
    }
    return false;
}

static bool AnyButton(const char* needle) { return FindLive("button", needle) != NULL; }

static bool ListRowContains(const char* needle) {
    for (int i = 0; i < g_row_count; ++i) {
        if (strstr(g_rows[i], needle) != NULL) {
            return true;
        }
    }
    return false;
}

/* A queue article is a borderless-text button (empty own label, row index as
 * the click context) whose child labels hold the card's stamp and title. */
static bool IsCardWidget(const Tw* w) {
    return w->live && strcmp(w->kind, "button") == 0 && w->ctx != NULL && w->text[0] == '\0';
}

static Tw* LiveCardAt(int32_t row) {
    int32_t n = 0;
    for (int i = 0; i < g_wn; ++i) {
        if (!IsCardWidget(&g_w[i])) {
            continue;
        }
        if (n == row) {
            return &g_w[i];
        }
        ++n;
    }
    return NULL;
}

static int32_t LiveCardCount(void) {
    int32_t n = 0;
    for (int i = 0; i < g_wn; ++i) {
        if (IsCardWidget(&g_w[i])) {
            ++n;
        }
    }
    return n;
}

static bool CardWidgetHas(const Tw* card, const char* needle) {
    for (int i = 0; i < g_wn; ++i) {
        const Tw* w = &g_w[i];
        if (w->live && strcmp(w->kind, "label") == 0 && w->parent == (const void*)card &&
            strstr(w->text, needle) != NULL) {
            return true;
        }
    }
    return false;
}

static bool RowContains(const char* needle) {
    for (int i = 0; i < g_wn; ++i) {
        if (IsCardWidget(&g_w[i]) && CardWidgetHas(&g_w[i], needle)) {
            return true;
        }
    }
    return false;
}

static bool RowIs(int index, const char* needle) {
    Tw* card = LiveCardAt(index);
    return card != NULL && CardWidgetHas(card, needle);
}

/* Card for a queue item index (works on later pages too). */
static bool CardHas(int32_t item, const char* needle) {
    for (int i = 0; i < g_wn; ++i) {
        if (IsCardWidget(&g_w[i]) && *(const int32_t*)g_w[i].ctx == item &&
            CardWidgetHas(&g_w[i], needle)) {
            return true;
        }
    }
    return false;
}

static void TapRow(int index) {
    Tw* card = LiveCardAt(index);
    Check(card != NULL, "card exists");
    if (card != NULL && card->cb != NULL) {
        card->cb(card, MOS_EVENT_CLICK, NULL, card->ctx);
    }
}

static void TapListRow(int index) {
    Tw* list = FindLive("list", NULL);
    Check(list != NULL, "done list exists");
    if (list != NULL && list->cb != NULL) {
        int32_t idx = index;
        list->cb(list, MOS_EVENT_CLICK, &idx, list->ctx);
    }
}

/* Every live widget sits inside api->width/height, after the parent offset
 * (card labels are positioned relative to their card). */
static Tw* FindWidgetPtr(void* p) {
    for (int i = 0; i < g_wn; ++i) {
        if ((void*)&g_w[i] == p) {
            return &g_w[i];
        }
    }
    return NULL;
}

static bool WidgetsInsideScreen(void) {
    for (int i = 0; i < g_wn; ++i) {
        Tw* w = &g_w[i];
        if (!w->live) {
            continue;
        }
        int32_t x = w->x;
        int32_t y = w->y;
        Tw* parent = w->parent != NULL ? FindWidgetPtr(w->parent) : NULL;
        if (parent != NULL) {
            x += parent->x;
            y += parent->y;
        }
        if (x < 0 || y < 0 || x + w->w > g_api.width || y + w->h > g_api.height) {
            return false;
        }
    }
    return true;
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

static void TapCanvas(int32_t x, int32_t y) {
    Tw* c = FindLive("canvas", NULL);
    Check(c != NULL, "canvas exists");
    if (c == NULL || c->cb == NULL) {
        return;
    }
    mos_touch_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.phase = MOS_TOUCH_UP;
    ev.x = x;
    ev.y = y;
    ev.start_x = x;
    ev.start_y = y;
    ev.fingers = 1;
    ev.time_ms = 1000;
    c->cb(c, MOS_EVENT_TOUCH, &ev, c->ctx);
}

static bool DrawnContains(const char* needle) {
    for (int i = 0; i < g_drawn_n; ++i) {
        if (strstr(g_drawn[i].text, needle) != NULL) {
            return true;
        }
    }
    return false;
}

static const char* MetaText(void) {
    return g_meta_label != NULL ? ((Tw*)g_meta_label)->text : "";
}

static bool ModeSeen(uint32_t mode) {
    for (int i = 0; i < g_mode_n; ++i) {
        if (g_modes[i] == mode) {
            return true;
        }
    }
    return false;
}

static bool PositionIs(const char* name, int32_t offset) {
    char* text = FileText("state/positions.txt");
    if (text == NULL) {
        return false;
    }
    bool found = false;
    char* line = text;
    while (line != NULL && *line != '\0') {
        char* nl = strchr(line, '\n');
        if (nl != NULL) {
            *nl = '\0';
        }
        char* tab = strchr(line, '\t');
        if (tab != NULL) {
            *tab = '\0';
            if (strcmp(line, name) == 0) {
                found = atoi(tab + 1) == offset;
            }
            *tab = '\t';
        }
        line = nl != NULL ? nl + 1 : NULL;
    }
    free(text);
    return found;
}

static bool PositionEntry(const char* name) {
    char* text = FileText("state/positions.txt");
    if (text == NULL) {
        return false;
    }
    char needle[128];
    snprintf(needle, sizeof(needle), "%s\t", name);
    bool found = strstr(text, needle) != NULL;
    free(text);
    return found;
}

static void FsResetAll(void) {
    FsReset();
    memset(g_w, 0, sizeof(g_w));
    g_wn = 0;
    g_key_target = NULL;
    g_row_count = 0;
    g_drawn_n = 0;
    g_commits = 0;
    g_mode_n = 0;
    g_out_of_box = 0;
    g_last_toast[0] = '\0';
    g_dialog_shown = false;
    g_auto_answer = true;
    g_dialog_answer = 1;
    g_wrap_broken = false;
}

/* Simulate a fresh app launch without discarding the fake card: clears only
 * the host widget/draw state and the app's screen/queue-view globals. */
static void WidgetsReset(void) {
    memset(g_w, 0, sizeof(g_w));
    g_wn = 0;
    g_key_target = NULL;
    g_row_count = 0;
    g_drawn_n = 0;
    g_commits = 0;
    g_mode_n = 0;
    g_out_of_box = 0;
    g_last_toast[0] = '\0';
    g_dialog_shown = false;
    g_auto_answer = true;
    g_dialog_answer = 1;
    g_wrap_broken = false;
    g_widget_count = 0;
    g_canvas = NULL;
    g_meta_label = NULL;
    g_screen = SCR_QUEUE;
    g_index = -1;
    g_tab = TAB_UNREAD;
    g_qpage = 0;
    g_per_page = 0;
    g_has_pager = false;
    g_queue.count = 0;
    g_queue.error = MOS_OK;
}

/* ------------------------------------------------------------------- data */

static char g_article_a[64000];

static void BuildArticleA(void) {
    int n = 0;
    n += snprintf(g_article_a + n, sizeof(g_article_a) - (size_t)n,
                  "The Quiet Web\n"
                  "source: https://example.com/quiet-web\n"
                  "saved: 1797300000\n\n");
    for (int i = 1; i <= 160; ++i) {
        n += snprintf(g_article_a + n, sizeof(g_article_a) - (size_t)n,
                      "Paragraph %d of the quiet web essay follows a reader who saves one article, "
                      "closes the laptop, and returns when there is time to sit with a page instead "
                      "of a scroll. The queue is finite and the reading is deliberate.\n\n",
                      i);
    }
    n += snprintf(g_article_a + n, sizeof(g_article_a) - (size_t)n,
                  "Closing line for the quiet web.\n");
}

/* A deterministic series of dated synthetic articles for geometry/paging and
 * archive tests. Card 1 is newest; every file keeps the documented format. */
static void SeedSeries(int32_t n) {
    DirMake("inbox");
    for (int32_t i = 0; i < n; ++i) {
        char path[192];
        char text[4096];
        snprintf(path, sizeof(path), "inbox/card-%02d.txt", i + 1);
        int32_t at = snprintf(text, sizeof(text),
                              "Card %d\n"
                              "source: https://site%d.example.org/a\n"
                              "saved: %lld\n\n",
                              i + 1, i + 1, (long long)(1797300000 - i * 86400));
        for (int k = 0; k < 10 && at > 0 && at < (int32_t)sizeof(text) - 200; ++k) {
            at += snprintf(text + at, sizeof(text) - (size_t)at,
                           "A synthetic paragraph for card %d. It is long enough to estimate a "
                           "reading time and has a stable source host and date stamp. ",
                           i + 1);
        }
        Put(path, text, false);
    }
}

static void SeedInbox(void) {
    DirMake("inbox");
    Put("inbox/a-newest.txt", g_article_a, false);
    Put("inbox/b-older.md",
        "A &amp; B: Notes\n"
        "source: https://notes.example.org/post/1\n"
        "saved: 1797200000\n\n"
        "A short note about reading queues and the difference between saving and hoarding.\n",
        false);
    Put("inbox/e-broken.txt",
        "This file cannot be opened\n"
        "source: https://broken.example.net/x\n\n"
        "The body is unreadable in this test.\n",
        true);
    Put("inbox/c-unsaved.txt",
        "Recent notes without metadata\n\n"
        "Just one paragraph without a source or a saved date. It should sort after the dated "
        "articles and show no host.\n",
        false);
    DirMake("inbox/subdir");
    Put("inbox/subdir/not-listed.txt", "nested article\nbody\n", false);
    Put("inbox/ignored.pdf", "%PDF-1.4 not an article\n", false);
}

/* ------------------------------------------------------------- pure tests */

static void PureTests(void) {
    char buf[256];
    char small[32];

    rl_entity_decode("a &amp; b &#39;q&#39; &mdash; c &unknown; &#x41;", buf, (int32_t)sizeof(buf));
    Check(strcmp(buf, "a & b 'q' \xE2\x80\x94 c &unknown; A") == 0, "entity decode: named, numeric, hex, unknown");

    int32_t n = rl_prepare_body(
        "\r\n\r\nHello &amp; <b>world</b><br>next\r\n\r\n\r\nlast  ",
        (int32_t)strlen("\r\n\r\nHello &amp; <b>world</b><br>next\r\n\r\n\r\nlast  "), buf,
        (int32_t)sizeof(buf));
    Check(n == (int32_t)strlen("Hello & <b>world</b>\nnext\n\nlast"), "body length after clean-up");
    Check(strcmp(buf, "Hello & <b>world</b>\nnext\n\nlast") == 0,
          "body: CRLF, entities, <br>, collapsed blank lines, trimmed tail");

    Check(rl_count_words("one two  three\nfour \xE2\x80\x94 five",
                         (int32_t)strlen("one two  three\nfour \xE2\x80\x94 five")) == 5,
          "word count ignores a lone dash token");
    Check(rl_reading_minutes(0) == 0 && rl_reading_minutes(1) == 1 && rl_reading_minutes(220) == 1 &&
              rl_reading_minutes(221) == 2,
          "reading minutes: ceil(words/220)");

    rl_format_size(512, small, (int32_t)sizeof(small));
    Check(strcmp(small, "512 B") == 0, "size bytes");
    rl_format_size(12800, small, (int32_t)sizeof(small));
    Check(strcmp(small, "12.5 KB") == 0, "size KB with one decimal");

    rl_url_host("https://www.example.com/a?b=1", buf, (int32_t)sizeof(buf));
    Check(strcmp(buf, "example.com") == 0, "url host strips scheme/www/path");
    rl_url_host("file:///tmp/page.html", buf, (int32_t)sizeof(buf));
    Check(buf[0] == '\0', "file: source has no host to show");

    rl_format_date(1797300000, small, (int32_t)sizeof(small));
    Check(strcmp(small, "2026-12-15") == 0, "epoch to UTC date");

    rl_clip("abcdef", buf, (int32_t)sizeof(buf), 3);
    Check(strcmp(buf, "abc...") == 0, "title clip adds an ellipsis");

    rl_meta_t meta;
    const char* with_bom =
        "\xEF\xBB\xBFTitle: Caf\xC3\xA9\r\n"
        "source: https://x.test/a\r\n"
        "saved: 1700000000\r\n"
        "\r\n"
        "Body starts here.";
    rl_parse_header(with_bom, (int32_t)strlen(with_bom), &meta);
    Check(strcmp(meta.title, "Caf\xC3\xA9") == 0, "header: BOM + title: key + UTF-8");
    Check(strcmp(meta.source, "https://x.test/a") == 0, "header: source");
    Check(meta.saved == 1700000000, "header: saved epoch");
    Check(strcmp(with_bom + meta.body_at, "Body starts here.") == 0, "header: body offset after CRLF blank");

    const char* tight = "A title\nsource: https://y.test\nFirst body line\n";
    rl_parse_header(tight, (int32_t)strlen(tight), &meta);
    Check(strcmp(meta.title, "A title") == 0 && strcmp(meta.source, "https://y.test") == 0,
          "header: no blank line still works");
    Check(strcmp(tight + meta.body_at, "First body line\n") == 0, "header: body starts at the first text line");

    /* fallback wrapper: no host text_wrap */
    static char big[6000];
    int32_t at = 0;
    for (int i = 0; i < 120 && at < (int32_t)sizeof(big) - 24; ++i) {
        at += snprintf(big + at, sizeof(big) - (size_t)at, "mot %d \xC3\xA9t\xC3\xA9 ", i);
    }
    g_wrap_broken = true;
    rl_layout_t layout;
    static int32_t offsets[RL_MAX_LINES];
    int32_t pages = rl_layout_build(&g_api, g_api.host_context, (const void*)(intptr_t)(30 + 1000), big,
                                    at, 200, 39, 500, &layout, offsets, RL_MAX_LINES);
    g_wrap_broken = false;
    Check(pages > 1 && !layout.wrapped_by_host, "fallback wrapper paginates without text_wrap");
    bool boundaries_ok = layout.line_count > 1;
    for (int32_t i = 0; i < layout.line_count; ++i) {
        int32_t off = offsets[i];
        if (off < 0 || off > at || (off < at && ((unsigned char)big[off] & 0xC0) == 0x80)) {
            boundaries_ok = false;
        }
    }
    Check(boundaries_ok, "fallback wrapper keeps UTF-8 boundaries");
    Check(layout.line_count > 10 && layout.page_count >= 1, "fallback line/page counts are sane");
}

/* ---------------------------------------------------------- geometry suite */

static void GeometrySuite(int32_t width, int32_t height, const char* label) {
    char note[64];
    snprintf(note, sizeof(note), "geometry %s %dx%d", label, (int)width, (int)height);
    Note(note);
    g_api.width = width;
    g_api.height = height;
    FsResetAll();
    BuildArticleA();
    char* argv[1] = {(char*)&g_api};

    /* error state, without an inbox folder */
    int rc = mos_app_main(1, argv);
    Check(rc == 0, "app starts at this geometry");
    Check(AnyLabel("Inbox not found"), "missing inbox is named at this geometry");
    Check(AnyButton("How to send") && AnyButton("Try again"), "missing inbox actions fit");
    Check(WidgetsInsideScreen(), "error state fits the drawable area");

    TapButton("How to send");
    Check(AnyLabel("How to send") && AnyLabel("inbox/"), "how-to opens at this geometry");
    Check(AnyLabel("source:") && AnyLabel("saved:"), "how-to keeps the format labels");
    Check(WidgetsInsideScreen(), "how-to fits the drawable area");
    TapButton("Back");
    Check(AnyLabel("Inbox not found"), "Back returns to the inbox error");

    /* unread cards, stamps, state and paging */
    SeedSeries(7);
    TapButton("Try again");
    Check(g_queue.count == 7 && g_tab == TAB_UNREAD, "seven unread articles load");
    Check(WidgetsInsideScreen(), "unread cards fit the drawable area");
    Check(g_per_page >= 1 && LiveCardCount() == (g_per_page < 7 ? g_per_page : 7),
          "cards per page match the pager layout");
    Check(CardHas(0, "Card 1") && CardHas(0, "UNREAD") && CardHas(0, "site1.example.org") &&
              CardHas(0, "min read") && CardHas(0, "KB") && CardHas(0, " - "),
          "card shows source/time/reading stamps and an Unread state");
    Check(CardHas(0, "2026-12-15"), "card carries the saved date stamp");
    Check(!CardHas(0, "Card 2"), "card text does not bleed into the next article");
    Check(RowIs(0, "Card 1"), "newest article is the first card");
    Check(g_has_pager, "seven cards need a page control");
    Check(AnyButton("Newer") && AnyButton("Older"), "both page controls are present");
    Check(AnyLabel("Page 1 of"), "page indicator is present");
    TapButton("Older");
    Check(g_qpage == 1, "Older moves to the next page");
    char next_title[32];
    snprintf(next_title, sizeof(next_title), "Card %d", (int)g_per_page + 1);
    Check(CardHas(g_per_page, next_title), "second page shows the next cards");
    Check(WidgetsInsideScreen(), "next card page fits the drawable area");
    int32_t pages = g_per_page > 0 ? (7 + g_per_page - 1) / g_per_page : 1;
    for (int32_t guard = 0; g_qpage + 1 < pages && guard < 8; ++guard) {
        TapButton("Older");
    }
    Check(g_qpage == pages - 1, "Older reaches the last page");
    Check(CardHas(6, "Card 7"), "last article opens on the last page");
    for (int32_t guard = 0; g_qpage > 0 && guard < 8; ++guard) {
        TapButton("Newer");
    }
    Check(g_qpage == 0, "Newer returns to the first page");

    /* article reading page keeps working at this geometry */
    TapRow(0);
    Check(g_screen == SCR_READER, "a card opens the reader");
    Check(g_out_of_box == 0, "reader body stays inside its box");
    Check(WidgetsInsideScreen(), "reader fits the drawable area");
    Check(AnyLabel("Card 1"), "reader shows the card title");
    TapButton("Back");
    Check(g_screen == SCR_QUEUE, "reader Back returns to the queue");

    /* Unread -> Done transition and the archive ledger */
    TapRow(0);
    TapButton("Done");
    Check(g_screen == SCR_QUEUE && g_queue.count == 6, "Done removes the card from Unread");
    Check(FileExists("archive/card-01.txt") && !FileExists("inbox/card-01.txt"),
          "Done moves the file to archive/");
    char* archived = FileText("archive/card-01.txt");
    Check(archived != NULL && strstr(archived, "Card 1") != NULL,
          "archived file keeps its content");
    free(archived);
    Check(AnyLabel("6 articles"), "Unread subtitle updates after Done");
    TapButton("Done"); /* the queue tab; the reader is gone */
    Check(g_tab == TAB_DONE, "Done tab opens the archive ledger");
    Check(g_queue.count == 1 && ListRowContains("Card 1") && ListRowContains(" - done"),
          "archive lists the done article with its Done state");
    Check(WidgetsInsideScreen(), "archive ledger fits the drawable area");
    TapListRow(0);
    Check(strncmp(g_last_toast, "Done article", 12) == 0, "archive row explains its state");
    TapButton("Unread");
    Check(g_tab == TAB_UNREAD && g_queue.count == 6 && RowIs(0, "Card 2"),
          "Unread tab shows the remaining queue newest first");

    /* persistence: a fresh launch still sees the queue and the archive */
    WidgetsReset();
    rc = mos_app_main(1, argv);
    Check(rc == 0 && g_tab == TAB_UNREAD && g_queue.count == 6,
          "relaunch restores the unread queue");
    Check(RowIs(0, "Card 2"), "relaunch keeps the newest remaining card");
    TapButton("Done");
    Check(g_tab == TAB_DONE && g_queue.count == 1 && ListRowContains("Card 1"),
          "relaunch keeps the archive ledger");
    TapButton("Unread");

    /* empty states */
    for (int32_t i = 2; i <= 7; ++i) {
        char path[64];
        snprintf(path, sizeof(path), "inbox/card-%02d.txt", i);
        RemovePath(path);
    }
    TapButton("Refresh");
    Check(g_queue.count == 0, "refresh sees an empty inbox");
    Check(AnyLabel("No saved articles") && AnyLabel("send-to-mos"),
          "empty Unread state is text-first and explains sending");
    Check(WidgetsInsideScreen(), "empty Unread state fits the drawable area");

    RemovePath("archive/card-01.txt");
    TapButton("Done");
    Check(g_tab == TAB_DONE && g_queue.count == 0,
          "archive is empty after its last file leaves");
    Check(AnyLabel("No done articles yet"), "empty Done state is text-first");
    Check(WidgetsInsideScreen(), "empty Done state fits the drawable area");

    g_api.width = 684;
    g_api.height = 1216;
}

/* -------------------------------------------------------------------- main */

int main(void) {
    char* argv[1] = {(char*)&g_api};
    FsResetAll();
    BuildArticleA();

    printf("read later host test: ABI %d, %dx%d\n", MOS_ABI_VERSION, g_api.width, g_api.height);

    /* ------------------------------------------------- missing inbox */
    Note("missing inbox");
    int rc = mos_app_main(1, argv);
    Check(rc == 0, "mos_app_main returns 0");
    Check(AnyLabel("Inbox not found"), "missing inbox is named");
    Check(AnyButton("How to send") && AnyButton("Try again"), "missing inbox offers How to send + Try again");

    TapButton("How to send");
    Check(AnyLabel("How to send") && AnyLabel("inbox/"), "how-to screen shows the inbox path");
    Check(AnyLabel("metalio/e-ink/apps/readlater/data/inbox/"), "how-to shows the SD path");
    Check(AnyLabel("source:") && AnyLabel("saved:"), "how-to explains the header format");
    TapButton("Back");
    Check(AnyLabel("Inbox not found"), "Back returns to the inbox error");

    /* ---------------------------------------------------------- queue */
    Note("queue scan");
    SeedInbox();
    TapButton("Try again");
    Check(g_queue.error == MOS_OK, "inbox reads after it exists");
    Check(g_queue.count == 4, "four articles in the inbox (pdf, subdir and nested file ignored)");
    Check(!RowContains("ignored.pdf") && !RowContains("not-listed"), "non-articles are not listed");
    Check(RowIs(0, "The Quiet Web"), "newest saved article is first");
    Check(RowIs(1, "A & B: Notes"), "second by saved date, entities decoded in the title");
    Check(!RowContains("A &amp; B"), "no raw entity in the title");
    Check(RowIs(2, "e-broken.txt"), "unreadable file is still listed (so it can be deleted)");
    Check(RowIs(3, "Recent notes without metadata"), "undated article sorts after dated ones");
    Check(RowContains("2026-12-15") && RowContains("example.com"), "row shows saved date and source host");
    Check(RowContains(" min ") && RowContains(" KB"), "row shows reading time and size");
    Check(AnyLabel("4 articles") && AnyLabel("newest first"), "subtitle counts the queue");

    /* --------------------------------------------------------- reader */
    Note("open + paginate");
    TapRow(0);
    Check(g_screen == SCR_READER, "row opens the reader");
    Check(g_index == 0 && strcmp(g_queue.items[0].name, "a-newest.txt") == 0, "reader points at the row");
    Check(AnyLabel("The Quiet Web"), "reader header shows the title");
    Check(strstr(MetaText(), "example.com") != NULL, "reader meta shows the source");
    Check(strstr(MetaText(), "1 / ") != NULL, "reader meta shows page 1");
    Check(strstr(MetaText(), " min") != NULL && strstr(MetaText(), "KB") != NULL,
          "reader meta shows minutes and size");
    Check(g_layout.page_count >= 10, "article paginated into many pages");
    Check(g_layout.wrapped_by_host, "host text_wrap used when it returns lines");
    Check(DrawnContains("Paragraph 1 of the quiet web"), "page 1 text drawn");
    Check(DrawnContains("tap sides") && DrawnContains("1 / "), "canvas footer shows help and page number");
    Check(g_out_of_box == 0, "no body line outside the reading box");
    Check(g_commits == 1, "one canvas commit for the new view");
    Check(g_modes[g_mode_n - 1] == MOS_REFRESH_FULL, "new view asks for a full refresh");
    Check(!PositionEntry("a-newest.txt"), "no position before the first turn");

    /* --------------------------------------------------------- turns */
    Note("page turns");
    int32_t page_before = g_page;
    SendKey(MOS_KEY_RIGHT);
    Check(g_page == page_before + 1, "RIGHT turns the page");
    Check(strstr(MetaText(), "2 / ") != NULL, "meta follows the page");
    Check(g_modes[g_mode_n - 1] == MOS_REFRESH_FAST, "page turn uses fast refresh");
    Check(g_commits == 2, "one commit per turn");
    Check(PositionIs("a-newest.txt", rl_page_offset(&g_layout, g_page)), "position saved as page byte offset");

    TapCanvas(g_body_rect.w - 20, 300);
    Check(g_page == page_before + 2, "tap on the right turns forward");
    TapCanvas(20, 300);
    Check(g_page == page_before + 1, "tap on the left turns back");
    Check(!DrawnContains("Paragraph 1 of the quiet web"), "page 2 does not repeat page 1");

    int turn_guard = 0;
    while (g_page < g_layout.page_count - 1 && turn_guard++ < 40) {
        SendKey(MOS_KEY_PAGEDOWN);
    }
    Check(g_page == g_layout.page_count - 1, "can page to the end");
    Check(DrawnContains("End of article"), "last page marks the end");
    int32_t last_page = g_page;
    SendKey(MOS_KEY_PAGEDOWN);
    Check(g_page == last_page, "past the end stays on the last page");
    Check(strcmp(g_last_toast, "End of article") == 0, "past the end says so");

    /* ------------------------------------------------------- restore */
    Note("saved position");
    TapButton("Back");
    Check(g_screen == SCR_QUEUE, "Back returns to the queue");
    Check(g_queue.count == 4, "queue still has four articles");
    TapRow(0);
    Check(g_page == last_page, "reopen restores the saved page");
    char want[40];
    snprintf(want, sizeof(want), "%d / %d", g_page + 1, g_layout.page_count);
    Check(strstr(MetaText(), want) != NULL, "restored meta shows the saved page number");

    /* CLEAN every ten turns: go to the first page, then ten forward */
    SendKey(MOS_KEY_PAGEUP);
    int guard = 0;
    while (g_page > 0 && guard++ < 40) {
        SendKey(MOS_KEY_LEFT);
    }
    Check(g_page == 0, "can page back to the start");
    for (int i = 0; i < CLEAN_EVERY; ++i) {
        SendKey(MOS_KEY_RIGHT);
    }
    Check(ModeSeen(MOS_REFRESH_CLEAN), "a clean refresh arrives every ten turns");
    Check(g_page >= 1, "ten turns moved forward");

    /* ----------------------------------------------------------- done */
    Note("mark done");
    TapButton("Done");
    Check(g_screen == SCR_QUEUE, "Done returns to the queue");
    Check(FileExists("archive/a-newest.txt"), "article moved to archive/");
    Check(!FileExists("inbox/a-newest.txt"), "article left the inbox");
    Check(g_queue.count == 3, "queue reloaded with three articles");
    Check(!PositionEntry("a-newest.txt"), "done drops the saved position");
    Check(strcmp(g_last_toast, "Moved to archive") == 0, "done says what happened");

    /* --------------------------------------------------------- delete */
    Note("delete");
    TapRow(0);
    Check(AnyLabel("A & B: Notes"), "second article opens");
    g_dialog_shown = false;
    g_dialog_answer = 1;
    TapButton("Delete");
    Check(g_dialog_shown && strstr(g_dialog_title, "Delete") != NULL, "delete asks first");
    Check(g_screen == SCR_QUEUE, "confirmed delete returns to the queue");
    Check(!FileExists("inbox/b-older.md"), "confirmed delete removes the file");
    Check(g_queue.count == 2, "queue reloaded after delete");

    g_dialog_shown = false;
    g_dialog_answer = 0;
    TapRow(1); /* c-unsaved */
    Check(AnyLabel("Recent notes without metadata"), "undated article opens");
    TapButton("Delete");
    Check(g_dialog_shown, "delete dialog shown for the second article");
    Check(g_screen == SCR_READER && FileExists("inbox/c-unsaved.txt"), "cancelled delete keeps the file and the reader");

    /* ------------------------------------------------------ broken file */
    Note("unreadable file");
    TapButton("Back");
    Check(g_screen == SCR_QUEUE, "Back from the reader");
    TapRow(0); /* e-broken */
    Check(g_screen == SCR_QUEUE, "unreadable file does not open");
    Check(strcmp(g_last_toast, "Could not open this file") == 0, "unreadable file is reported");

    /* ------------------------------------------------------ empty queue */
    Note("empty state");
    TapRow(1); /* c-unsaved */
    TapButton("Done");
    Check(g_queue.count == 1, "one article left");
    TapRow(0); /* e-broken: cannot open */
    Check(g_screen == SCR_QUEUE, "still on the queue");
    g_dialog_answer = 1;
    /* delete the broken one from the queue: it is row 0, but deletion is a reader action */
    Check(FileExists("inbox/e-broken.txt"), "broken file still on disk");

    /* Remove the last file through the app's own delete path by opening another
     * readable article first would need a new file; instead create one, open,
     * delete, then delete the broken file the same way. */
    Put("inbox/z-last.txt", "Last one\n\nA final readable article.\n", false);
    TapButton("Refresh");
    Check(g_queue.count == 2, "refresh picks up a new file");
    TapRow(0); /* z-last (saved 0, name z > e) */
    Check(AnyLabel("Last one"), "new file opens");
    g_dialog_answer = 1;
    TapButton("Delete");
    Check(!FileExists("inbox/z-last.txt"), "new file deleted");
    Check(g_queue.count == 1, "only the broken file remains");
    TapRow(0);
    Check(g_screen == SCR_QUEUE, "broken file cannot be opened");
    g_dialog_answer = 1;
    /* Deleting the broken file requires the reader; instead use the queue's
     * Refresh after removing it outside the app (a card reader does this). */
    RemovePath("inbox/e-broken.txt");
    TapButton("Refresh");
    Check(g_queue.count == 0, "empty after removing the last file");
    Check(AnyLabel("No saved articles"), "empty state is text-first");
    Check(AnyLabel("send-to-mos"), "empty state explains how to send");
    Check(AnyButton("How to send") && AnyButton("Refresh"), "empty state offers How to send + Refresh");
    Check(FileExists("archive/a-newest.txt") && FileExists("archive/c-unsaved.txt"), "two articles archived");

    /* ------------------------------------------------- unicode file name */
    Note("unicode file name");
    Put("inbox/\xE4\xB8\xAD.txt", "Chinese filename\n\nA body from a unicode-named file.\n", false);
    TapButton("Refresh");
    Check(g_queue.count == 1, "unicode-named file listed");
    Check(strcmp(g_queue.items[0].name, "\xE4\xB8\xAD.txt") == 0, "JSON \\u escape decoded in dir_list");
    Check(RowIs(0, "Chinese filename"), "title from the unicode-named file");

    /* A host that cannot rename across folders must fall back to copy+remove. */
    g_rename_ok = false;
    TapRow(0);
    Check(g_screen == SCR_READER, "unicode-named file opens");
    TapButton("Done");
    Check(FileExists("archive/\xE4\xB8\xAD.txt") && !FileExists("inbox/\xE4\xB8\xAD.txt"),
          "done falls back to copy + remove when rename fails");
    Check(g_queue.count == 0, "queue empty after the fallback move");
    g_rename_ok = true;

    /* ------------------------------------------------------------ pure */
    Note("pure helpers");
    PureTests();

    /* ------------------------------------------- cards, archive, geometry */
    Note("card layout, states and both geometries");
    GeometrySuite(684, 1216, "portrait");
    GeometrySuite(800, 480, "landscape drawable area under the 800x524 screen");

    printf("\n%d checks, %d failure%s\n", g_checks, g_failures, g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
