/*
 * Vault — host drive: a scripted filesystem, widgets and input for testing
 * the app and its modules on a PC. No device, no ESP-IDF, no LVGL.
 *
 *   apps/vault/test/run.sh            (all scenarios)
 *   cc ... host_drive.c app.c vault_*.c -o vault_test && ./vault_test unit
 *
 * Each scenario runs in its own process so the app's statics start clean.
 * The vault contents are plain strings below; nothing is read from disk.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mos_api.h"
#include "vault.h"
#include "vault_index.h"
#include "vault_md.h"
#include "vault_render.h"
#include "vault_state.h"
#include "vault_util.h"

/* ------------------------------------------------------------------ checks */

static int g_checks;
static int g_fails;

static void CheckImpl(int ok, const char* text, int line) {
    ++g_checks;
    if (!ok) {
        ++g_fails;
        printf("  FAIL line %d: %s\n", line, text);
    }
}

static void CheckStrImpl(const char* got, const char* want, int line) {
    ++g_checks;
    if (got == NULL || strcmp(got, want) != 0) {
        ++g_fails;
        printf("  FAIL line %d: got \"%s\", want \"%s\"\n", line, got ? got : "(null)", want);
    }
}

#define CHECK(cond) CheckImpl((cond) ? 1 : 0, #cond, __LINE__)
#define CHECKEQ(got, want) CheckStrImpl((got), (want), __LINE__)

/* ------------------------------------------------------------- scripted FS */

#define FS_MAX 64
#define WR_MAX 8
#define OPEN_MAX 16

typedef struct {
    char path[220];
    const char* data;
    int32_t len;
    int32_t list_size;
    int unreadable;
} HFile;

typedef struct {
    char path[220];
    unsigned char* data;
    int32_t len;
    int32_t cap;
} HWFile;

typedef struct {
    int used;
    int writable;
    HWFile* w;
    HFile* f;
    int32_t pos;
} HOpen;

static HFile g_fs[FS_MAX];
static int g_fs_count;
static HWFile g_wr[WR_MAX];
static int g_wr_count;
static HOpen g_open[OPEN_MAX];
static int g_fs_missing;
static int g_legacy_json;
static int g_vault_writes;
static int64_t g_epoch = 1765000000;

static void FsReset(void) {
    g_fs_count = 0;
    for (int i = 0; i < g_wr_count; ++i) {
        free(g_wr[i].data);
    }
    g_wr_count = 0;
    memset(g_open, 0, sizeof(g_open));
    g_fs_missing = 0;
    g_legacy_json = 0;
    g_vault_writes = 0;
    g_epoch = 1765000000;
}

static void FsAddData(const char* path, const char* data, int32_t list_size, int unreadable) {
    HFile* f;
    if (g_fs_count >= FS_MAX) {
        return;
    }
    f = &g_fs[g_fs_count++];
    snprintf(f->path, sizeof(f->path), "%s", path);
    f->data = data;
    f->len = data != NULL ? (int32_t)strlen(data) : 0;
    f->list_size = list_size >= 0 ? list_size : f->len;
    f->unreadable = unreadable;
}

static void FsAdd(const char* path, const char* data) {
    FsAddData(path, data, -1, 0);
}

static void FsAddSize(const char* path, const char* data, int32_t list_size) {
    FsAddData(path, data, list_size, 0);
}

static void FsAddUnreadable(const char* path) {
    FsAddData(path, NULL, 0, 1);
}

static HFile* FsFind(const char* path) {
    for (int i = 0; i < g_fs_count; ++i) {
        if (strcmp(g_fs[i].path, path) == 0) {
            return &g_fs[i];
        }
    }
    return NULL;
}

static HWFile* WrFind(const char* path) {
    for (int i = 0; i < g_wr_count; ++i) {
        if (strcmp(g_wr[i].path, path) == 0) {
            return &g_wr[i];
        }
    }
    return NULL;
}

static HWFile* WrEnsure(const char* path) {
    HWFile* w = WrFind(path);
    if (w != NULL) {
        return w;
    }
    if (g_wr_count >= WR_MAX) {
        return NULL;
    }
    w = &g_wr[g_wr_count++];
    snprintf(w->path, sizeof(w->path), "%s", path);
    w->cap = 1 << 20;
    w->data = (unsigned char*)calloc(1, (size_t)w->cap);
    w->len = 0;
    if (w->data == NULL) {
        --g_wr_count;
        return NULL;
    }
    return w;
}

/* ------------------------------------------------------------ mos_api stubs */

static int g_root_token;
static void* g_focus_widget;
static char g_toast_text[200];
static uint32_t g_last_refresh = 0xFFFFFFFFu;
static int g_exit_code = -1;

enum { W_LABEL = 1, W_BUTTON, W_TEXTAREA, W_LIST, W_CANVAS };

#define ROW_MAX 80
typedef struct {
    int kind;
    int used;
    char text[600];
    mos_event_cb cb;
    void* ctx;
    mos_rect_t rect;
    int rows;
    char row[ROW_MAX][420];
    int32_t commits;
    int32_t texts;
    int32_t lines;
    int32_t rects;
    char drawn[12000];
} HW;

static HW g_w[400];
static int g_wc;

static void WReset(void) {
    memset(g_w, 0, sizeof(g_w));
    g_wc = 0;
    g_focus_widget = NULL;
    g_toast_text[0] = '\0';
    g_last_refresh = 0xFFFFFFFFu;
    g_exit_code = -1;
}

static HW* NewW(int kind, mos_rect_t rect, const char* text, mos_event_cb cb, void* ctx) {
    HW* w;
    if (g_wc >= (int)(sizeof(g_w) / sizeof(g_w[0]))) {
        return NULL;
    }
    w = &g_w[g_wc++];
    memset(w, 0, sizeof(*w));
    w->used = 1;
    w->kind = kind;
    w->rect = rect;
    w->cb = cb;
    w->ctx = ctx;
    if (text != NULL) {
        snprintf(w->text, sizeof(w->text), "%s", text);
    }
    return w;
}

static HW* LastOf(int kind) {
    for (int i = g_wc - 1; i >= 0; --i) {
        if (g_w[i].used && g_w[i].kind == kind) {
            return &g_w[i];
        }
    }
    return NULL;
}

static void* MockRoot(void* host) {
    (void)host;
    return &g_root_token;
}

static void* MockLabel(void* h, void* parent, mos_rect_t r, const char* text) {
    (void)h;
    (void)parent;
    return NewW(W_LABEL, r, text, NULL, NULL);
}

static void* MockButton(void* h, void* parent, mos_rect_t r, const char* text, mos_event_cb cb, void* ctx) {
    (void)h;
    (void)parent;
    return NewW(W_BUTTON, r, text, cb, ctx);
}

static void* MockTextArea(void* h, void* parent, mos_rect_t r, const char* text, uint32_t max, mos_event_cb cb,
                          void* ctx) {
    (void)h;
    (void)parent;
    (void)max;
    return NewW(W_TEXTAREA, r, text, cb, ctx);
}

static void* MockList(void* h, void* parent, mos_rect_t r, mos_event_cb cb, void* ctx) {
    (void)h;
    (void)parent;
    return NewW(W_LIST, r, "", cb, ctx);
}

static int32_t MockRowAdd(void* h, void* list, const char* text) {
    HW* w = (HW*)list;
    (void)h;
    if (w == NULL || !w->used || w->rows >= ROW_MAX) {
        return -1;
    }
    snprintf(w->row[w->rows], sizeof(w->row[0]), "%s", text != NULL ? text : "");
    ++w->rows;
    return w->rows - 1;
}

static void* MockCanvas(void* h, void* parent, mos_rect_t r, mos_event_cb cb, void* ctx) {
    (void)h;
    (void)parent;
    return NewW(W_CANVAS, r, "", cb, ctx);
}

static void MockSetText(void* h, void* widget, const char* text) {
    HW* w = (HW*)widget;
    (void)h;
    if (w != NULL) {
        snprintf(w->text, sizeof(w->text), "%s", text != NULL ? text : "");
    }
}

static const char* MockGetText(void* h, void* widget) {
    HW* w = (HW*)widget;
    (void)h;
    return w != NULL ? w->text : "";
}

static void MockSetStyle(void* h, void* w, const mos_style_t* s) {
    (void)h;
    (void)w;
    (void)s;
}

static void MockSetEnabled(void* h, void* w, bool e) { (void)h; (void)w; (void)e; }
static void MockSetVisible(void* h, void* w, bool v) { (void)h; (void)w; (void)v; }
static void MockSetRect(void* h, void* w, mos_rect_t r) { (void)h; (void)w; (void)r; }

static void MockClear(void* h, void* widget) {
    HW* w = (HW*)widget;
    (void)h;
    if (w != NULL) {
        w->rows = 0;
    }
}

static void MockDestroy(void* h, void* widget) {
    HW* w = (HW*)widget;
    (void)h;
    if (w != NULL) {
        w->used = 0;
    }
}

static void MockInvalidate(void* h, void* w) { (void)h; (void)w; }
static void MockFocus(void* h, void* w) { (void)h; g_focus_widget = w; }
static void MockShowKeyboard(void* h, void* w, bool show) { (void)h; (void)w; (void)show; }
static void MockToast(void* h, const char* text) {
    (void)h;
    snprintf(g_toast_text, sizeof(g_toast_text), "%s", text != NULL ? text : "");
}

static const void* MockFontLoad(void* h, const char* name, int32_t size) {
    (void)h;
    (void)size;
    if (name != NULL && strstr(name, "Mono") != NULL) {
        return (const void*)2;
    }
    return (const void*)1;
}

static void MockTextMeasure(void* h, const void* f, const char* text, int32_t max_w, int32_t* w, int32_t* h2) {
    (void)h;
    (void)f;
    if (w != NULL) {
        *w = (int32_t)strlen(text) * 8;
        if (max_w > 0 && *w > max_w) {
            *w = max_w;
        }
    }
    if (h2 != NULL) {
        *h2 = 20;
    }
}

/* Greedy 8 px/char wrapper, close enough to a real host to exercise paging. */
static int32_t MockTextWrap(void* h, const void* f, const char* text, int32_t width, int32_t* off,
                            int32_t max) {
    int32_t len = (int32_t)strlen(text);
    int32_t max_chars = width / 8;
    int32_t n = 0;
    int32_t at = 0;
    (void)h;
    (void)f;
    if (off == NULL || max <= 0) {
        return 0;
    }
    if (max_chars < 1) {
        max_chars = 1;
    }
    while (at < len && n < max) {
        int32_t take = 0;
        off[n++] = at;
        while (at + take < len && text[at + take] != '\n' && take < max_chars) {
            ++take;
        }
        if (at + take < len && text[at + take] == '\n') {
            at += take + 1;
            continue;
        }
        if (at + take >= len) {
            at = len;
            break;
        }
        int32_t brk = take;
        while (brk > 0 && text[at + brk] != ' ') {
            --brk;
        }
        at += brk > 0 ? brk + 1 : take;
    }
    return n;
}

static void MockCanvasClear(void* h, void* c, uint8_t level) {
    HW* w = (HW*)c;
    (void)h;
    (void)level;
    if (w != NULL) {
        w->drawn[0] = '\0';
        w->texts = 0;
        w->lines = 0;
        w->rects = 0;
    }
}

static void MockCanvasPixel(void* h, void* c, int32_t a, int32_t b, uint8_t l) {
    (void)h; (void)c; (void)a; (void)b; (void)l;
}

static void MockCanvasLine(void* h, void* c, int32_t a, int32_t b, int32_t d, int32_t e, uint8_t l) {
    HW* w = (HW*)c;
    (void)h; (void)a; (void)b; (void)d; (void)e; (void)l;
    if (w != NULL) {
        ++w->lines;
    }
}

static void MockCanvasRect(void* h, void* c, mos_rect_t r, uint8_t l, int32_t t, bool fill) {
    HW* w = (HW*)c;
    (void)h; (void)r; (void)l; (void)t; (void)fill;
    if (w != NULL) {
        ++w->rects;
    }
}

static void MockCanvasText(void* h, void* c, const void* f, int32_t x, int32_t y, const char* t, uint8_t l) {
    HW* w = (HW*)c;
    int32_t used;
    (void)h; (void)f; (void)x; (void)y; (void)l;
    if (w == NULL || t == NULL) {
        return;
    }
    ++w->texts;
    used = (int32_t)strlen(w->drawn);
    if (used + (int32_t)strlen(t) + 2 < (int32_t)sizeof(w->drawn)) {
        snprintf(w->drawn + used, sizeof(w->drawn) - (size_t)used, "%s\n", t);
    }
}

static void MockCanvasBlit(void* h, void* c, const mos_bitmap_t* b, int32_t x, int32_t y, uint8_t t) {
    (void)h; (void)c; (void)b; (void)x; (void)y; (void)t;
}

static void MockCanvasCommit(void* h, void* c) {
    HW* w = (HW*)c;
    (void)h;
    if (w != NULL) {
        ++w->commits;
    }
}

static void* MockFileOpen(void* h, const char* path, uint32_t flags) {
    HOpen* slot = NULL;
    HWFile* w;
    HFile* f;
    (void)h;
    for (int i = 0; i < OPEN_MAX; ++i) {
        if (!g_open[i].used) {
            slot = &g_open[i];
            break;
        }
    }
    if (slot == NULL || path == NULL) {
        return NULL;
    }
    memset(slot, 0, sizeof(*slot));
    if ((flags & (MOS_FILE_WRITE | MOS_FILE_CREATE | MOS_FILE_TRUNCATE | MOS_FILE_APPEND)) != 0) {
        if (strncmp(path, "user/notes/", 11) == 0) {
            ++g_vault_writes;
        }
        if ((flags & MOS_FILE_EXCLUSIVE) && (WrFind(path) || FsFind(path))) return NULL;
        w = WrEnsure(path);
        if (w == NULL) {
            return NULL;
        }
        if ((flags & (MOS_FILE_TRUNCATE | MOS_FILE_CREATE)) != 0) {
            w->len = 0;
        }
        slot->used = 1;
        slot->writable = 1;
        slot->w = w;
        slot->pos = w->len;
        return slot;
    }
    w = WrFind(path);
    if (w != NULL) {
        slot->used = 1;
        slot->w = w;
        slot->pos = 0;
        return slot;
    }
    f = FsFind(path);
    if (f == NULL || f->unreadable) {
        return NULL;
    }
    slot->used = 1;
    slot->f = f;
    slot->pos = 0;
    return slot;
}

static int32_t MockFileRead(void* h, void* file, void* buffer, uint32_t bytes) {
    HOpen* o = (HOpen*)file;
    int32_t avail;
    int32_t take;
    (void)h;
    if (o == NULL || !o->used || buffer == NULL) {
        return -1;
    }
    if (o->w != NULL) {
        avail = o->w->len - o->pos;
        take = (int32_t)bytes < avail ? (int32_t)bytes : avail;
        if (take > 0) {
            memcpy(buffer, o->w->data + o->pos, (size_t)take);
        }
    } else if (o->f != NULL) {
        avail = o->f->len - o->pos;
        take = (int32_t)bytes < avail ? (int32_t)bytes : avail;
        if (take > 0) {
            memcpy(buffer, o->f->data + o->pos, (size_t)take);
        }
    } else {
        return -1;
    }
    if (take < 0) {
        take = 0;
    }
    o->pos += take;
    return take;
}

static char g_file_write_fail_path[256] = "";
static int32_t MockFileWrite(void* h, void* file, const void* buffer, uint32_t bytes) {
    HOpen* o = (HOpen*)file;
    (void)h;
    if (g_file_write_fail_path[0] != '\0' && o != NULL && o->w != NULL &&
        strcmp(o->w->path, g_file_write_fail_path) == 0) {
        return -1;
    }
    if (o == NULL || !o->used || !o->writable || o->w == NULL) {
        return -1;
    }
    if (o->pos + (int32_t)bytes > o->w->cap) {
        return -1;
    }
    memcpy(o->w->data + o->pos, buffer, bytes);
    o->pos += (int32_t)bytes;
    if (o->pos > o->w->len) {
        o->w->len = o->pos;
    }
    return (int32_t)bytes;
}

static int32_t MockFileSeek(void* h, void* file, int64_t offset, int whence) {
    HOpen* o = (HOpen*)file;
    int32_t size = 0;
    int32_t base = 0;
    (void)h;
    if (o == NULL || !o->used) {
        return -1;
    }
    size = o->w != NULL ? o->w->len : o->f != NULL ? o->f->len : 0;
    if (whence == 0) {
        base = 0;
    } else if (whence == 1) {
        base = o->pos;
    } else {
        base = size;
    }
    o->pos = base + (int32_t)offset;
    if (o->pos < 0) {
        o->pos = 0;
    }
    return o->pos;
}

static int64_t MockFileSize(void* h, void* file) {
    HOpen* o = (HOpen*)file;
    (void)h;
    if (o == NULL || !o->used) {
        return -1;
    }
    return o->w != NULL ? o->w->len : o->f != NULL ? o->f->len : 0;
}

static void MockFileClose(void* h, void* file) {
    HOpen* o = (HOpen*)file;
    (void)h;
    if (o != NULL) {
        o->used = 0;
    }
}

static mos_result_t MockFileTruncate(void* h, const char* path, int64_t size) {
    HWFile* w;
    (void)h;
    w = WrFind(path);
    if (w == NULL) {
        return MOS_ERR_IO;
    }
    w->len = (int32_t)size;
    return MOS_OK;
}

static mos_result_t MockFileRemove(void* h, const char* path) {
    (void)h;
    for (int i = 0; i < g_wr_count; ++i) {
        if (strcmp(g_wr[i].path, path) == 0) {
            free(g_wr[i].data);
            for (int k = i; k < g_wr_count - 1; ++k) {
                g_wr[k] = g_wr[k + 1];
            }
            --g_wr_count;
            return MOS_OK;
        }
    }
    return MOS_ERR_IO;
}

static mos_result_t MockFileRename(void* h, const char* from, const char* to) {
    HWFile* w;
    (void)h;
    if (WrFind(from) == NULL) {
        return MOS_ERR_IO;
    }
    /* Remove first: removal shifts the table, so look the source up again. */
    (void)MockFileRemove(h, to);
    w = WrFind(from);
    if (w == NULL) {
        return MOS_ERR_IO;
    }
    snprintf(w->path, sizeof(w->path), "%s", to);
    return MOS_OK;
}

/* ------------------------------------------------------------ dir_list JSON */

typedef struct {
    char name[80];
    int is_dir;
    int32_t size;
} HEntry;

static HEntry g_ent[160];
static int g_ent_count;

static void AddEntry(const char* name, int is_dir, int32_t size) {
    if (strlen(name) >= sizeof(g_ent[0].name)) {
        return;
    }
    for (int i = 0; i < g_ent_count; ++i) {
        if (g_ent[i].is_dir == is_dir && strcmp(g_ent[i].name, name) == 0) {
            return;
        }
    }
    if (g_ent_count >= (int)(sizeof(g_ent) / sizeof(g_ent[0]))) {
        return;
    }
    snprintf(g_ent[g_ent_count].name, sizeof(g_ent[0].name), "%s", name);
    g_ent[g_ent_count].is_dir = is_dir;
    g_ent[g_ent_count].size = size;
    ++g_ent_count;
}

static void CollectUnder(const char* path) {
    int32_t plen = (int32_t)strlen(path);
    for (int pass = 0; pass < 2; ++pass) {
        int count = pass == 0 ? g_fs_count : g_wr_count;
        for (int i = 0; i < count; ++i) {
            const char* p = pass == 0 ? g_fs[i].path : g_wr[i].path;
            int32_t size = pass == 0 ? g_fs[i].list_size : g_wr[i].len;
            const char* rest;
            const char* slash;
            if (strncmp(p, path, (size_t)plen) != 0) {
                continue;
            }
            if (plen > 0 && p[plen] != '/') {
                continue;
            }
            rest = p + plen + (plen > 0 ? 1 : 0);
            if (*rest == '\0') {
                continue;
            }
            slash = strchr(rest, '/');
            if (slash != NULL) {
                char name[80];
                int32_t n = (int32_t)(slash - rest);
                if (n >= (int32_t)sizeof(name)) {
                    continue;
                }
                memcpy(name, rest, (size_t)n);
                name[n] = '\0';
                AddEntry(name, 1, 0);
            } else {
                AddEntry(rest, 0, size);
            }
        }
    }
}

static int32_t HostDirList(void* host, const char* path, void* out, uint32_t max_bytes) {
    char* o = (char*)out;
    int32_t len = 0;
    int32_t cap;
    (void)host;
    if (out == NULL || max_bytes < 4 || path == NULL) {
        return MOS_ERR_INVALID;
    }
    if (g_fs_missing && strcmp(path, "user/notes") == 0) {
        return MOS_ERR_IO;
    }
    g_ent_count = 0;
    CollectUnder(path);
    for (int a = 1; a < g_ent_count; ++a) {
        HEntry hold = g_ent[a];
        int b = a - 1;
        while (b >= 0 && strcmp(g_ent[b].name, hold.name) > 0) {
            g_ent[b + 1] = g_ent[b];
            --b;
        }
        g_ent[b + 1] = hold;
    }
    cap = (int32_t)max_bytes - 1;
    o[len++] = '[';
    for (int i = 0; i < g_ent_count; ++i) {
        char name[400];
        char item[600];
        size_t k = 0;
        if (i > 0) {
            if (len < cap) {
                o[len++] = ',';
            }
        }
        name[0] = '\0';
        for (const char* s = g_ent[i].name; *s != '\0' && k + 2 < sizeof(name); ++s) {
            if (*s == '"' || *s == '\\') {
                name[k++] = '\\';
            }
            name[k++] = *s;
        }
        name[k] = '\0';
        if (g_legacy_json) {
            snprintf(item, sizeof(item), "{\"name\":\"%s\",\"dir\":%s,\"size\":%d}", name,
                     g_ent[i].is_dir ? "true" : "false", (int)g_ent[i].size);
        } else {
            snprintf(item, sizeof(item), "{\"name\":\"%s\",\"type\":\"%s\",\"size\":%d}", name,
                     g_ent[i].is_dir ? "dir" : "file", (int)g_ent[i].size);
        }
        for (const char* s = item; *s != '\0'; ++s) {
            if (len < cap) {
                o[len++] = *s;
            }
        }
    }
    if (len < cap) {
        o[len++] = ']';
    }
    o[len] = '\0';
    return len;
}

static int64_t MockTime(void* h) {
    (void)h;
    return g_epoch;
}

static void MockDisplayRefresh(void* h, uint32_t mode) {
    (void)h;
    g_last_refresh = mode;
}

static int32_t MockDirCreate(void* h, const char* path) {
    (void)h;
    (void)path;
    if (g_fs_missing) {
        g_fs_missing = 0;   /* "creating" vault/ makes it appear */
    }
    return MOS_OK;
}

static void MockExit(void* h, int32_t code) {
    (void)h;
    g_exit_code = code;
}

static int32_t MockFontCount(void* h) { (void)h; return 2; }
static const char* MockFontName(void* h, int32_t index) {
    (void)h;
    (void)index;
    return index == 0 ? "Montserrat" : index == 1 ? "DejaVu Sans Mono" : NULL;
}
static bool MockFontAvailable(void* h, const char* name) { (void)h; return name != NULL; }

static int g_local_time_valid = 0;
static int g_local_time_offset_min = 0;
static int g_local_year = 0;
static int g_local_month = 0;
static int g_local_day = 0;
static int g_local_hour = 0;
static int g_local_minute = 0;
static int g_local_second = 0;

static int32_t MockLocalTimeSnapshot(void* host, mos_local_time_snapshot_t* out, uint32_t size) {
    (void)host;
    if (out == NULL || size < sizeof(mos_local_time_snapshot_t)) {
        return MOS_ERR_INVALID;
    }
    if (out->struct_size != (uint32_t)sizeof(mos_local_time_snapshot_t) ||
        out->version != MOS_LOCAL_TIME_SNAPSHOT_VERSION) {
        return MOS_ERR_INVALID;
    }
    out->valid = (uint32_t)g_local_time_valid;
    out->offset_min = g_local_time_offset_min;
    out->utc_epoch = g_epoch;
    out->year = g_local_year;
    out->month = g_local_month;
    out->day = g_local_day;
    out->hour = g_local_hour;
    out->minute = g_local_minute;
    out->second = g_local_second;
    out->weekday = 0;
    return MOS_OK;
}

static int32_t g_intent_submit_rc = MOS_OK;
static uint32_t g_intent_last_submit_id = 0;
static mos_intent_t g_submitted_intent;
static int g_submitted_count = 0;

static int32_t MockIntentSubmit(void* host, const mos_intent_t* intent, uint32_t size, uint32_t* request_id) {
    (void)host;
    (void)size;
    if (intent != NULL) {
        g_submitted_intent = *intent;
    }
    ++g_submitted_count;
    if (request_id != NULL) {
        *request_id = ++g_intent_last_submit_id;
    }
    return g_intent_submit_rc;
}

static int32_t MockIntentStatus(void* host, mos_intent_result_t* out, uint32_t size) {
    (void)host;
    (void)size;
    if (out != NULL) {
        memset(out, 0, sizeof(*out));
        out->struct_size = (uint32_t)sizeof(*out);
        out->version = MOS_INTENT_VERSION;
        out->state = MOS_INTENT_STATE_IDLE;
    }
    return MOS_OK;
}

static struct mos_api g_api = {
    .abi_version = MOS_ABI_VERSION,
    .struct_size = sizeof(struct mos_api),
    .caps = MOS_CAP_UI | MOS_CAP_FONTS | MOS_CAP_TOUCH | MOS_CAP_KEYBOARD | MOS_CAP_STORAGE |
            MOS_CAP_CANVAS | MOS_CAP_NOTIFY | MOS_CAP_DIALOGS | MOS_CAP_INTENTS |
            MOS_CAP_INTENT_NOTE_HANDOFF | MOS_CAP_LOCAL_TIME | MOS_CAP_FILE_EXCLUSIVE,
    .language = "en-US",
    .width = 684,
    .height = 1216,
    .host_context = NULL,
    .root = MockRoot,
    .label = MockLabel,
    .button = MockButton,
    .text_area = MockTextArea,
    .list = MockList,
    .list_row_add = MockRowAdd,
    .image = NULL,
    .canvas = MockCanvas,
    .set_text = MockSetText,
    .get_text = MockGetText,
    .set_style = MockSetStyle,
    .set_enabled = MockSetEnabled,
    .set_visible = MockSetVisible,
    .set_rect = MockSetRect,
    .clear = MockClear,
    .destroy = MockDestroy,
    .invalidate = MockInvalidate,
    .focus = MockFocus,
    .show_keyboard = MockShowKeyboard,
    .toast = MockToast,
    .font_load = MockFontLoad,
    .text_measure = MockTextMeasure,
    .text_wrap = MockTextWrap,
    .canvas_pixel = MockCanvasPixel,
    .canvas_line = MockCanvasLine,
    .canvas_rect = MockCanvasRect,
    .canvas_text = MockCanvasText,
    .canvas_blit = MockCanvasBlit,
    .canvas_clear = MockCanvasClear,
    .canvas_commit = MockCanvasCommit,
    .file_open = MockFileOpen,
    .file_read = MockFileRead,
    .file_write = MockFileWrite,
    .file_seek = MockFileSeek,
    .file_size = MockFileSize,
    .file_close = MockFileClose,
    .file_truncate = MockFileTruncate,
    .file_remove = MockFileRemove,
    .file_rename = MockFileRename,
    .dir_list = HostDirList,
    .time_epoch = MockTime,
    .exit = MockExit,
    .display_refresh = MockDisplayRefresh,
    .dir_create = MockDirCreate,
    .local_time_snapshot = MockLocalTimeSnapshot,
    .intent_submit = MockIntentSubmit,
    .intent_status = MockIntentStatus,
    .font_count = MockFontCount,
    .font_name = MockFontName,
    .font_available = MockFontAvailable,
};

/* ------------------------------------------------------------------ vault */

static const char* N_WELCOME =
    "---\n"
    "tags: [start, readme]\n"
    "---\n"
    "# Welcome to Vault\n"
    "\n"
    "This is a **plain** Obsidian folder. It links to [[Notes/Second note]]\n"
    "and to a [[Missing note]]. A Markdown link works too:\n"
    "[the second note](Notes/Second%20note.md).\n"
    "\n"
    "- [ ] a task\n"
    "- [x] a done task\n"
    "- a bullet with `inline code`\n"
    "\n"
    "> A quote with *italic* words.\n"
    "\n"
    "```c\n"
    "int main(void) { return 0; } // [[not a link]] #nottag\n"
    "```\n"
    "\n"
    "---\n"
    "\n"
    "An inline tag #welcome and a #project/mos tag.\n";

static const char* N_SECOND =
    "# Second note\n"
    "\n"
    "Back to [[Welcome|the start]] and up with [up](../Welcome.md).\n"
    "\n"
    "Tagged #project/mos just here.\n";

static const char* N_THIRD =
    "No heading here, so the filename is the title.\n"
    "\n"
    "Same tag #start, a link to [[Second note]], and a lowercase\n"
    "link to [[welcome]].\n";

static const char* N_NESTED =
    "# Nested\n"
    "\n"
    "Deep note with #nested and a link back to [[Welcome]].\n";

static const char* N_QUOTED =
    "# Quoted\n"
    "\n"
    "The file name has a quote in it.\n";

static const char* N_BIG = "# Big\n\nnot really big\n";

static const char* N_DAILY =
    "# Daily one\n"
    "\n"
    "A daily note, created on a computer.\n";

static char g_long_note[40000];

static void MakeLongNote(void) {
    int n = 0;
    n += snprintf(g_long_note + n, sizeof(g_long_note) - (size_t)n, "# Long note\n\n");
    for (int i = 0; i < 130 && n < (int)sizeof(g_long_note) - 160; ++i) {
        n += snprintf(g_long_note + n, sizeof(g_long_note) - (size_t)n,
                      "Paragraph %d has enough words to wrap over a line or two at this width, and it "
                      "keeps going for a while.\n\n",
                      i);
    }
}

/* 7 notes: Welcome, Big (large), Unreadable, Quoted, Second, Third, Nested. */
static void MainVault(void) {
    FsAdd("user/notes/Welcome.md", N_WELCOME);
    FsAddSize("user/notes/Big.md", N_BIG, 300000);
    FsAddUnreadable("user/notes/Unreadable.md");
    FsAdd("user/notes/Odd \"quote\" name.md", N_QUOTED);
    FsAdd("user/notes/Notes/Second note.md", N_SECOND);
    FsAdd("user/notes/Notes/Third.md", N_THIRD);
    FsAdd("user/notes/Deep/A/B/Nested.md", N_NESTED);
    FsAdd("user/notes/.obsidian/app.json", "{\"legacy\":false}");
    FsAdd("user/notes/.hidden.md", "# Hidden\n");
    FsAdd("user/notes/assets/pic.png", "PNG");
}

/* -------------------------------------------------------------- UI helpers */

static void RunApp(void) {
    char* argv[1] = {(char*)&g_api};
    int rc = mos_app_main(1, argv);
    printf("  mos_app_main -> %d\n", rc);
}

static HW* FindButton(const char* text) {
    for (int i = 0; i < g_wc; ++i) {
        if (g_w[i].used && g_w[i].kind == W_BUTTON && strcmp(g_w[i].text, text) == 0) {
            return &g_w[i];
        }
    }
    return NULL;
}

static int ClickButton(const char* text) {
    HW* w = FindButton(text);
    if (w == NULL) {
        printf("  (no button \"%s\")\n", text);
        return 0;
    }
    if (w->cb != NULL) {
        w->cb(w, MOS_EVENT_CLICK, NULL, w->ctx);
    }
    return 1;
}

static int LabelHas(const char* needle) {
    for (int i = 0; i < g_wc; ++i) {
        if (g_w[i].used && g_w[i].kind == W_LABEL && strstr(g_w[i].text, needle) != NULL) {
            return 1;
        }
    }
    return 0;
}

static HW* LastList(void) {
    return LastOf(W_LIST);
}

static int RowHasPrefix(const char* prefix) {
    HW* list = LastList();
    if (list == NULL) {
        return 0;
    }
    for (int i = 0; i < list->rows; ++i) {
        if (strncmp(list->row[i], prefix, strlen(prefix)) == 0) {
            return 1;
        }
    }
    return 0;
}

static int RowCount(void) {
    HW* list = LastList();
    return list != NULL ? list->rows : 0;
}

static int ClickRowPrefix(const char* prefix) {
    HW* list = LastList();
    int32_t index = -1;
    if (list == NULL) {
        return 0;
    }
    for (int i = 0; i < list->rows; ++i) {
        if (strncmp(list->row[i], prefix, strlen(prefix)) == 0) {
            index = i;
            break;
        }
    }
    if (index < 0) {
        printf("  (no row \"%s\")\n", prefix);
        return 0;
    }
    if (list->cb != NULL) {
        list->cb(list, MOS_EVENT_CLICK, &index, list->ctx);
    }
    return 1;
}

static void TapCanvas(int32_t x, int32_t y) {
    HW* w = LastOf(W_CANVAS);
    mos_touch_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.x = x;
    ev.y = y;
    ev.start_x = x;
    ev.start_y = y;
    ev.fingers = 1;
    ev.phase = MOS_TOUCH_UP;
    ev.time_ms = 100;
    if (w != NULL && w->cb != NULL) {
        w->cb(w, MOS_EVENT_TOUCH, &ev, w->ctx);
    }
}

static void SendKey(mos_key_t key) {
    HW* w = LastOf(W_CANVAS);
    mos_key_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.key = key;
    if (w != NULL && w->cb != NULL) {
        w->cb(w, MOS_EVENT_KEY, &ev, w->ctx);
    }
}

static int CanvasHas(const char* needle) {
    HW* w = LastOf(W_CANVAS);
    return w != NULL && strstr(w->drawn, needle) != NULL;
}

static HW* LastTextArea(void) {
    return LastOf(W_TEXTAREA);
}

static void TypeAndFind(const char* text) {
    HW* ta = LastTextArea();
    if (ta == NULL) {
        return;
    }
    snprintf(ta->text, sizeof(ta->text), "%s", text);
    if (ta->cb != NULL) {
        ta->cb(ta, MOS_EVENT_CHANGED, NULL, ta->ctx);
    }
    (void)ClickButton("Find");
}

/* --------------------------------------------------------------- unit tests */

static void TestUtil(void) {
    char out[V_PATH_MAX];
    char clipped[32];
    char date[16];
    char size[16];

    CHECK(v_path_join("", "Notes/Second note.md", out, (int32_t)sizeof(out)));
    CHECKEQ(out, "Notes/Second note.md");
    CHECK(v_path_join("Notes", "../Welcome.md", out, (int32_t)sizeof(out)));
    CHECKEQ(out, "Welcome.md");
    CHECK(v_path_join("Notes/Sub", "../../x.md", out, (int32_t)sizeof(out)));
    CHECKEQ(out, "x.md");
    CHECK(!v_path_join("Notes", "../../x.md", out, (int32_t)sizeof(out)));
    CHECK(v_path_join("", "/abs/x.md", out, (int32_t)sizeof(out)));
    CHECKEQ(out, "abs/x.md");

    v_stem("a.b.md", out, (int32_t)sizeof(out));
    CHECKEQ(out, "a.b");
    v_stem("README", out, (int32_t)sizeof(out));
    CHECKEQ(out, "README");
    CHECK(v_is_md_name("x.MD"));
    CHECK(v_is_hidden(".obsidian"));
    CHECK(!v_is_hidden("notes"));

    v_clip("abcdef", clipped, (int32_t)sizeof(clipped), 4);
    CHECKEQ(clipped, "abcd...");

    v_format_date(1767225600, date, (int32_t)sizeof(date));
    CHECKEQ(date, "2026-01-01");
    v_format_date(1765000000, date, (int32_t)sizeof(date));
    CHECKEQ(date, "2025-12-06");
    v_format_size(512, size, (int32_t)sizeof(size));
    CHECKEQ(size, "512 B");
    v_format_size(1536, size, (int32_t)sizeof(size));
    CHECKEQ(size, "1.5 KB");

    strcpy(out, "ab\xE2\x82");
    CHECK(v_utf8_trim(out) == 2);
    CHECKEQ(out, "ab");
}

static void TestMarkdown(void) {
    static const char* sample =
        "---\n"
        "tags: [Alpha, beta]\n"
        "---\n"
        "# My Title #\n"
        "\n"
        "#tag One #two\n"
        "Text [[Target|Alias]] and [[Folder/Note#Head]].\n"
        "A `#code` span, then #real.\n"
        "[rel](Sub/Other.md#Head) [spaced](<Sub/With space.md>) and [web](https://example.com/x).\n"
        "```\n"
        "[[Fenced]] #nottag\n"
        "```\n";
    char title[V_TITLE_MAX];
    v_md_tags_t tags;
    v_md_links_t links;

    v_md_extract(sample, (int32_t)strlen(sample), title, (int32_t)sizeof(title), &tags, &links);
    CHECKEQ(title, "My Title");
    CHECK(tags.count == 5);
    CHECKEQ(tags.items[0], "alpha");
    CHECKEQ(tags.items[1], "beta");
    CHECKEQ(tags.items[2], "tag");
    CHECKEQ(tags.items[3], "two");
    CHECKEQ(tags.items[4], "real");
    CHECK(links.count == 4);
    CHECKEQ(links.items[0], "Target");
    CHECK(links.kinds[0] == V_MD_LINK_WIKI);
    CHECKEQ(links.items[1], "Folder/Note");
    CHECKEQ(links.items[2], "Sub/Other.md");
    CHECK(links.kinds[2] == V_MD_LINK_FILE);
    CHECKEQ(links.items[3], "Sub/With space.md");

    static const char* frontmatter =
        "---\n"
        "tags:\n"
        "  - one\n"
        "  - \"two\"\n"
        "other: x\n"
        "---\n"
        "# Body\n";
    v_md_extract(frontmatter, (int32_t)strlen(frontmatter), title, (int32_t)sizeof(title), &tags, &links);
    CHECKEQ(title, "Body");
    CHECK(tags.count == 2);
    CHECKEQ(tags.items[0], "one");
    CHECKEQ(tags.items[1], "two");

    char body[] = "# Heading\n\nBody";
    CHECK(v_md_body_start(body, (int32_t)strlen(body)) == 0);
}

static v_index_t g_ix;
static v_index_t g_ix2;
static v_doc_t g_doc;
static v_layout_t g_layout;
static v_fonts_t g_fonts_test;

static const v_index_t* g_resolve_ix;
static const char* g_resolve_from;

static int32_t ResolveCb(void* context, const char* target, uint8_t kind) {
    (void)context;
    return v_index_resolve_link(g_resolve_ix, g_resolve_from, target, kind);
}

static int IndexNote(const char* path) {
    return v_index_find_path(&g_ix, path);
}

static int DocTextHas(const v_doc_t* doc, const char* needle) {
    for (int i = 0; i < doc->block_count; ++i) {
        if (strstr(doc->text + doc->blocks[i].start, needle) != NULL) {
            return 1;
        }
    }
    return 0;
}

static int LinkOf(int note, const char* target) {
    const v_note_t* n = &g_ix.notes[note];
    for (int k = 0; k < n->link_count; ++k) {
        if (strcmp(g_ix.links[n->link_start + k].target, target) == 0) {
            return n->link_start + k;
        }
    }
    return -1;
}

static int TagId(const char* tag) {
    for (int i = 0; i < g_ix.tag_count; ++i) {
        if (strcmp(g_ix.tags[i], tag) == 0) {
            return i;
        }
    }
    return -1;
}

static void TestIndex(void) {
    uint64_t hash = 0;
    int32_t files = 0;
    int welcome;
    int second;
    int third;
    int nested;
    int unreadable;
    int big;
    int quoted;
    int link;

    MainVault();
    CHECK(v_index_fingerprint(&g_api, NULL, &hash, &files, NULL) == MOS_OK);
    CHECK(files == 7);
    CHECK(hash != 0);
    CHECK(v_index_scan(&g_api, NULL, &g_ix, hash, NULL, NULL, files) == MOS_OK);
    CHECK(g_ix.note_count == 7);
    CHECK(g_ix.tag_count == 5);
    CHECK(g_ix.link_count == 8);
    CHECK(g_ix.skipped_large == 1);
    CHECK(g_ix.unreadable == 1);
    CHECK(g_ix.backlink_count == 5);
    CHECK(g_ix.words_truncated == false);

    welcome = IndexNote("Welcome.md");
    second = IndexNote("Notes/Second note.md");
    third = IndexNote("Notes/Third.md");
    nested = IndexNote("Deep/A/B/Nested.md");
    unreadable = IndexNote("Unreadable.md");
    big = IndexNote("Big.md");
    quoted = IndexNote("Odd \"quote\" name.md");
    CHECK(welcome >= 0 && second >= 0 && third >= 0 && nested >= 0 && unreadable >= 0 && big >= 0 &&
          quoted >= 0);
    CHECKEQ(g_ix.notes[welcome].title, "Welcome to Vault");
    CHECKEQ(g_ix.notes[second].title, "Second note");
    CHECKEQ(g_ix.notes[third].title, "Third");
    CHECKEQ(g_ix.notes[quoted].title, "Quoted");
    CHECK((g_ix.notes[unreadable].flags & V_NOTE_UNREADABLE) != 0);
    CHECK((g_ix.notes[big].flags & V_NOTE_LARGE) != 0);

    CHECK(TagId("start") >= 0);
    CHECK(TagId("readme") >= 0);
    CHECK(TagId("welcome") >= 0);
    CHECK(TagId("project/mos") >= 0);
    CHECK(TagId("nested") >= 0);
    CHECK(TagId("nottag") < 0);
    CHECK(g_ix.tag_use[TagId("start")] == 2);
    CHECK(g_ix.tag_use[TagId("project/mos")] == 2);

    link = LinkOf(welcome, "Notes/Second note");
    CHECK(link >= 0 && g_ix.links[link].note == (uint16_t)(second + 1));
    CHECK(g_ix.links[link].ambiguous == 1);
    CHECK(g_ix.links[link].kind == V_LINK_WIKI);
    link = LinkOf(welcome, "Missing note");
    CHECK(link >= 0 && g_ix.links[link].note == 0);
    CHECK(g_ix.links[link].ambiguous == 0);
    link = LinkOf(welcome, "Notes/Second note.md");
    CHECK(link >= 0 && g_ix.links[link].kind == V_LINK_MD);
    CHECK(g_ix.links[link].note == (uint16_t)(second + 1));
    CHECK(LinkOf(second, "../Welcome.md") >= 0);
    CHECK(LinkOf(third, "welcome") >= 0);

    CHECK(g_ix.notes[second].back_count == 2);   /* Welcome (deduped) + Third */
    CHECK(g_ix.notes[welcome].back_count == 3);  /* Second (deduped) + Third + Nested */

    int32_t backs[8];
    int32_t n = v_index_backlinks(&g_ix, welcome, backs, 8);
    CHECK(n == 3);
    int seen_second = 0;
    for (int i = 0; i < n; ++i) {
        if (backs[i] == second) {
            seen_second = 1;
        }
    }
    CHECK(seen_second == 1);
    (void)third;
    (void)nested;

    /* words come from the body, so code words are searchable too */
    CHECK(v_index_find_basename(&g_ix, "Second note") == second);
    CHECK(v_index_find_basename(&g_ix, "2026-01-01") < 0);

    /* save + load round trip */
    CHECK(v_index_save(&g_api, NULL, &g_ix) == MOS_OK);
    CHECK(WrFind("index/vault.idx") != NULL);
    memset(&g_ix2, 0, sizeof(g_ix2));
    CHECK(v_index_load(&g_api, NULL, &g_ix2) == MOS_OK);
    CHECK(g_ix2.note_count == g_ix.note_count);
    CHECK(g_ix2.tag_count == g_ix.tag_count);
    CHECK(g_ix2.link_count == g_ix.link_count);
    CHECK(g_ix2.backlink_count == g_ix.backlink_count);
    CHECK(g_ix2.listing_hash == hash);
    CHECK(strcmp(g_ix2.notes[welcome].title, "Welcome to Vault") == 0);
    CHECK(g_ix2.notes[second].back_count == g_ix.notes[second].back_count);
    CHECK(g_ix2.tag_use[TagId("start")] == 2);

    /* a new note changes the fingerprint and the next scan sees it */
    FsAdd("user/notes/New note.md", "# New\n");
    uint64_t hash2 = 0;
    int32_t files2 = 0;
    CHECK(v_index_fingerprint(&g_api, NULL, &hash2, &files2, NULL) == MOS_OK);
    CHECK(files2 == 8);
    CHECK(hash2 != hash);

    /* search ranking */
    v_hit_t hits[16];
    int count = v_index_search(&g_ix, "second", hits, 16);
    CHECK(count == 3);
    CHECK(hits[0].note == second);
    CHECK(hits[0].where == 2);
    count = v_index_search(&g_ix, "start", hits, 16);
    CHECK(count == 3);
    CHECK(hits[0].note == third);      /* "Third" < "Welcome to Vault" */
    CHECK(hits[0].where == 1);
    count = v_index_search(&g_ix, "welcome", hits, 16);
    CHECK(count == 4);
    CHECK(hits[0].note == welcome);
    count = v_index_search(&g_ix, "inline code", hits, 16);
    CHECK(count == 1);
    CHECK(hits[0].note == welcome);
    CHECK(v_index_search(&g_ix, "zzz", hits, 16) == 0);
    CHECK(v_index_search(&g_ix, "", hits, 16) == 0);

    /* tag order: most used first, then name */
    int32_t tags[8];
    int tag_count = v_index_tags_sorted(&g_ix, tags, 8);
    CHECK(tag_count == 5);
    CHECK(g_ix.tag_use[tags[0]] == 2);
    CHECK(strcmp(g_ix.tags[tags[0]], "project/mos") == 0);
}

static void TestRender(void) {
    int welcome;

    welcome = IndexNote("Welcome.md");
    CHECK(welcome >= 0);
    g_resolve_ix = &g_ix;
    g_resolve_from = "Welcome.md";
    v_doc_parse(&g_doc, N_WELCOME, (int32_t)strlen(N_WELCOME), ResolveCb, NULL);

    CHECK(g_doc.block_count >= 9);
    CHECK(g_doc.blocks[0].kind == V_BLK_H1);
    CHECK(g_doc.link_count == 2);
    CHECKEQ(g_doc.links[0].target, "Notes/Second note");
    CHECK(g_doc.links[0].kind == V_LINK_WIKI);
    CHECKEQ(g_doc.links[1].target, "Notes/Second note.md");
    CHECK(g_doc.links[1].kind == V_LINK_MD);
    CHECK(DocTextHas(&g_doc, "[Missing note]"));
    CHECK(!DocTextHas(&g_doc, "[[Missing"));

    int list_items = 0;
    int have_quote = 0;
    int have_code = 0;
    int have_hr = 0;
    int have_bold = 0;
    int have_italic = 0;
    int have_code_run = 0;
    int have_link = 0;
    for (int i = 0; i < g_doc.block_count; ++i) {
        if (g_doc.blocks[i].kind == V_BLK_LIST) {
            ++list_items;
        }
        if (g_doc.blocks[i].kind == V_BLK_QUOTE) {
            have_quote = 1;
        }
        if (g_doc.blocks[i].kind == V_BLK_CODE) {
            have_code = 1;
        }
        if (g_doc.blocks[i].kind == V_BLK_HR) {
            have_hr = 1;
        }
    }
    for (int i = 0; i < g_doc.run_count; ++i) {
        if ((g_doc.runs[i].style & V_FMT_BOLD) != 0 && strncmp(g_doc.text + g_doc.runs[i].start, "plain", 5) == 0) {
            have_bold = 1;
        }
        if ((g_doc.runs[i].style & V_FMT_ITALIC) != 0 && strncmp(g_doc.text + g_doc.runs[i].start, "italic", 6) == 0) {
            have_italic = 1;
        }
        if ((g_doc.runs[i].style & V_FMT_CODE) != 0) {
            have_code_run = 1;
        }
        if (g_doc.runs[i].link != 0) {
            have_link = 1;
        }
    }
    CHECK(list_items == 3);
    CHECK(have_quote && have_code && have_hr);
    CHECK(have_bold && have_italic && have_code_run && have_link);

    v_layout_build(&g_api, NULL, &g_doc, &g_fonts_test, &g_layout, 628, 972);
    CHECK(g_layout.line_count > 8);
    CHECK(g_layout.page_count >= 1);
    CHECK(g_layout.page_line[g_layout.page_count] == g_layout.line_count);
    CHECK(g_layout.lines[0].kind == V_BLK_H1);

    /* hit testing: scan the page grid and expect both resolved links to be found */
    int found_wiki = 0;
    int found_md = 0;
    for (int y = 0; y < 972; y += 4) {
        for (int x = 28; x < 656; x += 4) {
            int hit = v_layout_hit_link(&g_api, NULL, &g_doc, &g_layout, &g_fonts_test, 0, x, y, 28);
            if (hit == 0) {
                found_wiki = 1;
            } else if (hit == 1) {
                found_md = 1;
            }
        }
    }
    CHECK(found_wiki == 1);
    CHECK(found_md == 1);

    /* the fallback wrapper (no text_wrap) still paginates */
    g_api.text_wrap = NULL;
    v_layout_build(&g_api, NULL, &g_doc, &g_fonts_test, &g_layout, 628, 972);
    g_api.text_wrap = MockTextWrap;
    CHECK(g_layout.line_count > 8);
    CHECK(g_layout.page_count >= 1);
}

/* fonts for direct layout calls */
static void InitFonts(void) {
    for (int i = 0; i < V_FONT_COUNT; ++i) {
        g_fonts_test.f[i] = (const void*)1;
    }
}

/* --------------------------------------------------------------- scenarios */

static int WrittenIs(const char* path) {
    return WrFind(path) != NULL;
}

static int NoVaultWrites(void) {
    for (int i = 0; i < g_wr_count; ++i) {
        if (strncmp(g_wr[i].path, "user/notes/", 11) == 0) {
            return 0;
        }
    }
    return g_vault_writes == 0;
}

static void StartUi(void) {
    FsReset();
    WReset();
}

static void ScenarioUnit(void) {
    FsReset();
    InitFonts();
    TestUtil();
    TestMarkdown();
    TestIndex();
    TestRender();
}

static void ScenarioScan(void) {
    StartUi();
    MainVault();
    RunApp();
    CHECK(LabelHas("Vault"));
    CHECK(LabelHas("7 notes"));
    CHECK(LabelHas("5 tags"));
    CHECK(RowHasPrefix("Deep/"));
    CHECK(RowHasPrefix("Notes/"));
    CHECK(RowHasPrefix("Welcome"));
    CHECK(RowHasPrefix("Quoted"));
    CHECK(!RowHasPrefix(".obsidian"));
    CHECK(!RowHasPrefix("pic.png"));
    CHECK(NoVaultWrites());
    CHECK(WrittenIs("index/vault.idx"));
    CHECK(LastOf(W_CANVAS) == NULL);   /* the scan progress canvas was destroyed */
    CHECK(FindButton("Folders") != NULL);
    CHECK(FindButton("Search") != NULL);
    CHECK(FindButton("Daily") != NULL);
}

static void ScenarioBrowse(void) {
    StartUi();
    MainVault();
    RunApp();

    CHECK(ClickRowPrefix("Notes/"));
    CHECK(RowHasPrefix(".."));
    CHECK(RowHasPrefix("Second note"));
    CHECK(RowHasPrefix("Third"));
    CHECK(RowCount() == 3);
    CHECKEQ(LastList()->row[0], "..\nUp one folder");

    CHECK(ClickRowPrefix(".."));
    CHECK(RowHasPrefix("Welcome"));

    CHECK(ClickButton("Tags"));
    CHECK(RowHasPrefix("#project/mos"));
    CHECK(RowHasPrefix("#start"));
    CHECK(strncmp(LastList()->row[0], "#project/mos", 12) == 0);
    CHECK(ClickRowPrefix("#start"));
    CHECK(RowCount() == 2);
    CHECK(RowHasPrefix("Third"));
    CHECK(RowHasPrefix("Welcome"));
    CHECK(LabelHas("press Tags to go back"));

    CHECK(ClickButton("Recent"));
    CHECK(RowHasPrefix("Big"));

    /* open one note so Recent really has a recent one */
    CHECK(ClickButton("Folders"));
    CHECK(ClickRowPrefix("Welcome"));
    CHECK(ClickButton("Back"));
    CHECK(ClickButton("Recent"));
    CHECK(ClickRowPrefix("Welcome"));
    CHECK(LabelHas("Welcome to Vault"));
}

static void ScenarioNote(void) {
    StartUi();
    MainVault();
    RunApp();

    CHECK(ClickRowPrefix("Welcome"));
    CHECK(LabelHas("Welcome to Vault"));
    CHECK(LastOf(W_CANVAS) != NULL);
    CHECK(CanvasHas("Welcome to Vault"));
    CHECK(CanvasHas("A quote with"));
    CHECK(CanvasHas("int main(void)"));
    CHECK(CanvasHas("Missing note"));
    CHECK(CanvasHas("inline code"));
    CHECK(LastOf(W_CANVAS)->lines > 0);   /* link underlines / rules */

    /* Tapping an inline link follows it. Scan the middle band only: the side
     * bands turn pages. */
    int tapped = 0;
    for (int ty = 10; ty < 960 && !tapped; ty += 5) {
        for (int tx = 200; tx < 480 && !tapped; tx += 10) {
            TapCanvas(tx, ty);
            if (LabelHas("Second note")) {
                tapped = 1;
            }
        }
    }
    CHECK(tapped == 1);
    CHECK(ClickButton("Back"));
    CHECK(LabelHas("Welcome to Vault"));

    CHECK(FindButton("Links 3") != NULL);
    CHECK(FindButton("Backlinks 3") != NULL);
    CHECK(ClickButton("Links 3"));
    CHECK(RowHasPrefix("-- Links from this note --"));
    CHECK(RowHasPrefix("Second note"));
    CHECK(RowHasPrefix("Missing note"));
    CHECK(RowHasPrefix("-- Backlinks"));
    CHECK(ClickRowPrefix("Missing note"));
    CHECKEQ(g_toast_text, "That note does not exist yet");

    CHECK(ClickButton("Back to the note"));
    CHECK(LabelHas("Welcome to Vault"));

    CHECK(ClickButton("Links 3"));
    CHECK(ClickRowPrefix("Second note"));
    CHECK(LabelHas("Second note"));
    CHECK(!LabelHas("Welcome to Vault"));
    CHECK(ClickButton("Back"));
    CHECK(LabelHas("Welcome to Vault"));
    CHECK(ClickButton("Back"));
    CHECK(FindButton("Folders") != NULL);
    CHECK(NoVaultWrites());
}

static void ScenarioSearch(void) {
    StartUi();
    MainVault();
    RunApp();
    CHECK(ClickButton("Search"));
    CHECK(LabelHas("Search"));

    TypeAndFind("second");
    CHECK(RowCount() == 3);
    CHECK(strncmp(LastList()->row[0], "Second note", 11) == 0);
    CHECK(strstr(LastList()->row[0], "title match") != NULL);
    CHECK(RowHasPrefix("Welcome"));

    TypeAndFind("zzz");
    CHECK(RowCount() == 0);
    CHECK(LabelHas("0 matches"));

    TypeAndFind("start");
    CHECK(RowCount() == 3);
    CHECK(strncmp(LastList()->row[0], "Third", 5) == 0);
    CHECK(strstr(LastList()->row[0], "tag match") != NULL);

    CHECK(ClickRowPrefix("Third"));
    CHECK(LabelHas("Third"));
    CHECK(ClickButton("Back"));
    CHECK(FindButton("Search") != NULL);
}

static void ScenarioMissing(void) {
    StartUi();
    g_fs_missing = 1;
    RunApp();
    CHECK(LabelHas("No vault folder yet"));
    CHECK(FindButton("Create folder") != NULL);
    CHECK(ClickButton("Create folder"));
    CHECK(LabelHas("The vault is empty"));
    CHECK(NoVaultWrites());
}

static void ScenarioNoStorage(void) {
    StartUi();
    MainVault();
    g_api.caps = MOS_CAP_UI | MOS_CAP_FONTS;
    RunApp();
    g_api.caps = MOS_CAP_UI | MOS_CAP_FONTS | MOS_CAP_TOUCH | MOS_CAP_KEYBOARD | MOS_CAP_STORAGE |
                 MOS_CAP_CANVAS | MOS_CAP_NOTIFY | MOS_CAP_DIALOGS;
    CHECK(LabelHas("no app storage"));
}

static void ScenarioEmpty(void) {
    StartUi();
    FsAdd("user/notes/.obsidian/app.json", "{}");
    FsAdd("user/notes/assets/pic.png", "PNG");
    RunApp();
    CHECK(LabelHas("The vault is empty"));
    CHECK(NoVaultWrites());
}

static void ScenarioUnreadable(void) {
    StartUi();
    MainVault();
    RunApp();
    CHECK(ClickRowPrefix("Unreadable"));
    CHECK(LabelHas("Could not read this note"));
    CHECK(ClickButton("Back to the vault"));
    CHECK(FindButton("Folders") != NULL);
}

static void ScenarioAmbig(void) {
    StartUi();
    FsAdd("user/notes/Welcome.md", "# Welcome A\n");
    FsAdd("user/notes/Other/Welcome.md", "# Welcome B\n");
    FsAdd("user/notes/Linker.md", "# Linker\n\nGo to [[Welcome]].\n");
    g_resolve_ix = &g_ix;
    g_resolve_from = "Linker.md";
    CHECK(v_index_scan(&g_api, NULL, &g_ix, 1, NULL, NULL, 3) == MOS_OK);
    CHECK(g_ix.note_count == 3);
    int linker = IndexNote("Linker.md");
    int other = IndexNote("Other/Welcome.md");
    CHECK(linker >= 0 && other >= 0);
    int link = LinkOf(linker, "Welcome");
    CHECK(link >= 0);
    CHECK(g_ix.links[link].ambiguous == 2);
    CHECK(g_ix.links[link].note == (uint16_t)(other + 1));   /* lexicographically first */
    CHECK(strcmp(g_ix.notes[other].path, "Other/Welcome.md") == 0);
}

static void ScenarioLegacy(void) {
    StartUi();
    MainVault();
    g_legacy_json = 1;
    CHECK(v_index_scan(&g_api, NULL, &g_ix, 1, NULL, NULL, 7) == MOS_OK);
    CHECK(g_ix.note_count == 7);
    CHECK(g_ix.tag_count == 5);
    CHECK(g_ix.notes[IndexNote("Welcome.md")].back_count == 3);

    WReset();
    RunApp();
    CHECK(LabelHas("7 notes"));
}

static void ScenarioDaily(void) {
    StartUi();
    FsAdd("user/notes/2026-01-01.md", N_DAILY);
    g_epoch = 1767225600;
    g_local_time_valid = 1;
    g_local_year = 2026;
    g_local_month = 1;
    g_local_day = 1;
    g_local_hour = 0;
    g_local_minute = 0;
    g_local_second = 0;
    RunApp();
    CHECK(ClickButton("Daily"));
    CHECK(LabelHas("Daily one"));
    CHECK(CanvasHas("A daily note"));
}

static void ScenarioDailyMissing(void) {
    StartUi();
    MainVault();
    g_epoch = 1765000000;
    g_local_time_valid = 1;
    g_local_year = 2025;
    g_local_month = 12;
    g_local_day = 6;
    g_local_hour = 5;
    g_local_minute = 46;
    g_local_second = 40;
    RunApp();
    CHECK(ClickButton("Daily"));
    CHECK(LabelHas("No daily note yet"));
    CHECK(LabelHas("user/notes/2025-12-06.md"));
    CHECK(LabelHas("never creates notes"));
    CHECK(NoVaultWrites());
}

static void ScenarioPages(void) {
    int32_t commits;
    StartUi();
    MakeLongNote();
    FsAdd("user/notes/Long.md", g_long_note);
    RunApp();
    CHECK(ClickRowPrefix("Long note"));
    CHECK(CanvasHas("1 / "));
    CHECK(LastOf(W_CANVAS) != NULL);
    commits = LastOf(W_CANVAS)->commits;
    CHECK(commits > 0);

    SendKey(MOS_KEY_RIGHT);
    CHECK(CanvasHas("2 / "));
    CHECK(LastOf(W_CANVAS)->commits == commits + 1);
    SendKey(MOS_KEY_PAGEDOWN);
    CHECK(CanvasHas("3 / "));
    TapCanvas(660, 300);
    CHECK(CanvasHas("4 / "));
    TapCanvas(20, 300);
    CHECK(CanvasHas("3 / "));
    CHECK(ClickButton("Prev page"));
    CHECK(CanvasHas("2 / "));
    CHECK(ClickButton("Next page"));
    CHECK(CanvasHas("3 / "));
    SendKey(MOS_KEY_HOME);
    CHECK(CanvasHas("1 / "));
    SendKey(MOS_KEY_END);
    CHECK(!CanvasHas("1 / "));

    /* tapping the middle only shows the position */
    g_toast_text[0] = '\0';
    TapCanvas(342, 400);
    CHECK(strstr(g_toast_text, "Page ") != NULL);

    CHECK(NoVaultWrites());
}

static void ScenarioFidelity(void) {
    StartUi();
    MainVault();
    RunApp();
    CHECK(ClickRowPrefix("Welcome"));
    CHECK(LabelHas("Welcome to Vault"));
    CHECK(ClickButton("Search") == 0);   /* not on the note screen */
    CHECK(ClickButton("Back"));
    CHECK(ClickButton("Search"));
    TypeAndFind("welcome");
    CHECK(ClickRowPrefix("Welcome"));
    CHECK(LabelHas("Welcome to Vault"));
    CHECK(ClickButton("Back"));
    CHECK(NoVaultWrites());
    CHECK(WrittenIs("index/vault.idx"));
    if (!WrittenIs("state/recent.txt")) {
        printf("  written files:\n");
        for (int i = 0; i < g_wr_count; ++i) {
            printf("    [%s] %d bytes\n", g_wr[i].path, g_wr[i].len);
        }
    }
    CHECK(WrittenIs("state/recent.txt"));
    CHECK(!WrittenIs("user/notes/Welcome.md"));
    CHECK(!WrittenIs("user/notes/.obsidian/app.json"));
    for (int i = 0; i < g_wr_count; ++i) {
        CHECK(strncmp(g_wr[i].path, "user/notes/", 11) != 0);
    }
    /* the scripted bytes were only ever read */
    HFile* f = FsFind("user/notes/Welcome.md");
    CHECK(f != NULL && f->data == N_WELCOME && f->len == (int32_t)strlen(N_WELCOME));
}

static void ScenarioLegacyWriteFail(void) {
    StartUi();
    FsAdd("vault/sub/Nested.md", "# Nested\n");
    MainVault();
    RunApp();
    strcpy(g_file_write_fail_path, "user/notes/imported/sub/Nested.md");
    int32_t c = 0, s = 0;
    int32_t rc = v_legacy_import(&g_api, NULL, &c, &s);
    CHECK(rc == MOS_OK);
    CHECK(c == 0);
    CHECK(s >= 1);
    CHECK(WrFind("user/notes/imported/sub/Nested.md") == NULL);
    g_file_write_fail_path[0] = '\0';
}

static void ScenarioLegacyImport(void) {
    StartUi();
    FsAdd("vault/Legacy.md", "# Legacy\n");
    FsAdd("vault/sub/Nested.md", "# Nested\n");
    FsAdd("user/notes/imported/Legacy.md", "# Existing\n");
    FsFind("user/notes/imported/Legacy.md")->unreadable = 1;
    g_api.caps &= ~MOS_CAP_FILE_EXCLUSIVE;
    CHECK(v_legacy_import(&g_api, NULL, NULL, NULL) == MOS_ERR_UNSUPPORTED);
    CHECK(WrFind("user/notes/imported/sub/Nested.md") == NULL);
    g_api.caps |= MOS_CAP_FILE_EXCLUSIVE;
    MainVault();
    RunApp();
    CHECK(WrFind("user/notes/imported/Nested.md") == NULL);
    CHECK(ClickButton("Legacy"));
    CHECK(ClickButton("Import legacy"));
    CHECK(WrFind("user/notes/imported/sub/Nested.md") != NULL);
    CHECK(WrFind("user/notes/imported/Legacy.md") == NULL);
    HFile* lf = FsFind("user/notes/imported/Legacy.md");
    CHECK(lf != NULL && strcmp(lf->data, "# Existing\n") == 0);
    int32_t c2 = 0, s2 = 0;
    (void)v_legacy_import(&g_api, NULL, &c2, &s2);
    CHECK(c2 == 0);
    CHECK(s2 >= 2);
    CHECK(FsFind("vault/Legacy.md") != NULL);
    CHECK(FsFind("vault/sub/Nested.md") != NULL);
}

static void ScenarioHandoff(void) {
    StartUi();
    MainVault();
    RunApp();
    /* open a note */
    CHECK(ClickRowPrefix("Welcome"));
    g_submitted_count = 0;
    g_intent_submit_rc = MOS_OK;
    g_api.caps |= MOS_CAP_INTENTS | MOS_CAP_INTENT_NOTE_HANDOFF;
    g_api.time_epoch = MockTime;
    ClickButton("Edit");
    CHECK(g_submitted_count == 1);
    CHECK(g_submitted_intent.action == MOS_INTENT_EDIT_NOTE);
    CHECKEQ(g_submitted_intent.path, "user/notes/Welcome.md");
    CHECK((g_submitted_intent.flags & MOS_INTENT_FLAG_RETURN_TO_ORIGIN) != 0);
    CHECK((g_submitted_intent.flags & MOS_INTENT_FLAG_CREATE_NEW) == 0);

    RunApp();

    /* New */
    g_local_time_valid = 1;
    g_local_year = 2025;
    g_local_month = 12;
    g_local_day = 6;
    g_local_hour = 5;
    g_local_minute = 46;
    g_local_second = 40;
    g_submitted_count = 0;
    g_intent_submit_rc = MOS_OK;
    CHECK(ClickButton("New"));
    CHECK(g_submitted_count == 1);
    CHECK(g_submitted_intent.action == MOS_INTENT_EDIT_NOTE);
    CHECK((g_submitted_intent.flags & MOS_INTENT_FLAG_CREATE_NEW) != 0);
    CHECK((g_submitted_intent.flags & MOS_INTENT_FLAG_RETURN_TO_ORIGIN) != 0);
    CHECKEQ(g_submitted_intent.path, "user/notes/note-20251206-054640.md");

    /* New with local snapshot */
    RunApp();
    g_local_time_valid = 1;
    g_local_time_offset_min = 330;
    g_local_year = 2025;
    g_local_month = 12;
    g_local_day = 7;
    g_local_hour = 1;
    g_local_minute = 2;
    g_local_second = 3;
    g_submitted_count = 0;
    g_intent_submit_rc = MOS_OK;
    CHECK(ClickButton("New"));
    CHECK(g_submitted_count == 1);
    CHECKEQ(g_submitted_intent.path, "user/notes/note-20251207-010203.md");
    g_local_time_valid = 0;

    /* Today */
    RunApp();
    g_local_time_valid = 1;
    g_local_year = 2025;
    g_local_month = 12;
    g_local_day = 6;
    g_local_hour = 5;
    g_local_minute = 46;
    g_local_second = 40;
    g_submitted_count = 0;
    g_intent_submit_rc = MOS_OK;
    CHECK(ClickButton("Today"));

    CHECK(g_submitted_count == 1);
    CHECK(g_submitted_intent.action == MOS_INTENT_EDIT_DAILY_NOTE);
    CHECK((g_submitted_intent.flags & MOS_INTENT_FLAG_RETURN_TO_ORIGIN) != 0);
    CHECKEQ(g_submitted_intent.date, "2025-12-06");

    /* local snapshot valid with non-UTC offset near midnight */
    RunApp();
    g_local_time_valid = 1;
    g_local_time_offset_min = 330; /* +05:30 */
    g_local_year = 2025;
    g_local_month = 12;
    g_local_day = 7;
    g_local_hour = 0;
    g_local_minute = 30;
    g_local_second = 0;
    g_submitted_count = 0;
    g_intent_submit_rc = MOS_OK;
    CHECK(ClickButton("Today"));
    CHECK(g_submitted_count == 1);
    CHECKEQ(g_submitted_intent.date, "2025-12-07");

    /* invalid snapshot -> INVALID, no submit */
    RunApp();
    g_local_time_valid = 0;
    g_submitted_count = 0;
    g_intent_submit_rc = MOS_OK;
    CHECK(ClickButton("Today"));
    /* button may submit? GetLocalDateStrings returns false, so OnTodayEdit shows INVALID and no submit */
    CHECK(g_submitted_count == 0);

    /* old host without cap -> epoch fallback */
    RunApp();
    g_local_time_valid = 0;
    g_api.caps &= ~MOS_CAP_LOCAL_TIME;
    g_submitted_count = 0;
    g_intent_submit_rc = MOS_OK;
    CHECK(ClickButton("Today"));
    CHECK(g_submitted_count == 1);
    CHECKEQ(g_submitted_intent.date, "2025-12-06");
    g_api.caps |= MOS_CAP_LOCAL_TIME;

    g_local_time_valid = 0;

    /* reopen note for edit fallbacks */
    RunApp();
    CHECK(ClickRowPrefix("Welcome"));

    /* cap absent */
    g_submitted_count = 0;
    uint32_t saved_caps = g_api.caps;
    g_api.caps &= ~MOS_CAP_INTENT_NOTE_HANDOFF;
    ClickButton("Edit");
    CHECK(g_submitted_count == 0);
    g_api.caps = saved_caps;

    /* submit denied */
    g_submitted_count = 0;
    g_intent_submit_rc = MOS_ERR_DENIED;
    ClickButton("Edit");
    CHECK(g_submitted_count == 1);
    CHECK(strstr(g_toast_text, "DENIED") != NULL);
    g_intent_submit_rc = MOS_OK;

    /* submit busy */
    g_submitted_count = 0;
    g_intent_submit_rc = MOS_ERR_BUSY;
    ClickButton("Edit");
    CHECK(g_submitted_count == 1);
    CHECK(strstr(g_toast_text, "BUSY") != NULL);
    g_intent_submit_rc = MOS_OK;

    /* submit invalid */
    g_submitted_count = 0;
    g_intent_submit_rc = MOS_ERR_INVALID;
    ClickButton("Edit");
    CHECK(g_submitted_count == 1);
    CHECK(strstr(g_toast_text, "INVALID") != NULL);
    g_intent_submit_rc = MOS_OK;

    /* submit failure */
    g_submitted_count = 0;
    g_intent_submit_rc = MOS_ERR_IO;
    ClickButton("Edit");
    CHECK(g_submitted_count == 1);
    CHECK(strstr(g_toast_text, "failed") != NULL);
    g_intent_submit_rc = MOS_OK;

    /* clock unavailable */
    RunApp();
    g_submitted_count = 0;
    g_api.time_epoch = NULL;
    g_epoch = 0;
    ClickButton("New");
    CHECK(g_submitted_count == 0);
    ClickButton("Today");
    CHECK(g_submitted_count == 0);
    g_api.time_epoch = MockTime;
    g_epoch = 1765000000;
}

/* -------------------------------------------------------------------- main */

int main(int argc, char** argv) {
    const char* which = argc > 1 ? argv[1] : "unit";
    if (strcmp(which, "unit") == 0) {
        ScenarioUnit();
    } else if (strcmp(which, "scan") == 0) {
        ScenarioScan();
    } else if (strcmp(which, "browse") == 0) {
        ScenarioBrowse();
    } else if (strcmp(which, "note") == 0) {
        ScenarioNote();
    } else if (strcmp(which, "search") == 0) {
        ScenarioSearch();
    } else if (strcmp(which, "missing") == 0) {
        ScenarioMissing();
    } else if (strcmp(which, "nostorage") == 0) {
        ScenarioNoStorage();
    } else if (strcmp(which, "empty") == 0) {
        ScenarioEmpty();
    } else if (strcmp(which, "unreadable") == 0) {
        ScenarioUnreadable();
    } else if (strcmp(which, "ambig") == 0) {
        ScenarioAmbig();
    } else if (strcmp(which, "legacy") == 0) {
        ScenarioLegacy();
    } else if (strcmp(which, "daily") == 0) {
        ScenarioDaily();
    } else if (strcmp(which, "dailymissing") == 0) {
        ScenarioDailyMissing();
    } else if (strcmp(which, "pages") == 0) {
        ScenarioPages();
    } else if (strcmp(which, "fidelity") == 0) {
        ScenarioFidelity();
    } else if (strcmp(which, "handoff") == 0) {
        ScenarioHandoff();
    } else if (strcmp(which, "legacyimport") == 0) {
        ScenarioLegacyImport();
    } else if (strcmp(which, "legacywritefail") == 0) {
        ScenarioLegacyWriteFail();
    } else {
        printf("unknown scenario: %s\n", which);
        return 2;
    }
    printf("%s: %d checks, %d failure(s)\n", which, g_checks, g_fails);
    return g_fails == 0 ? 0 : 1;
}
