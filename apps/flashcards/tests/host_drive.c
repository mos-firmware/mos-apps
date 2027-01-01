/*
 * host_drive.c — scripted host test for the Flashcards app (not shipped).
 *
 *   sh apps/flashcards/tests/run.sh
 *
 * Includes app.c so the test can read the deck and the queue directly, and
 * drives the same callbacks the widgets would fire. The mock host has a real
 * in-memory filesystem (directories, rename, truncate), persisted settings and
 * a settable clock, so import, save, export, the daily cap and the corrupt-file
 * recovery are exercised end to end.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mos_api.h"

#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"

#include "../app.c"

/* ---------------------------------------------------------------- widgets */

typedef struct {
    int id;
    char kind[16];
    char text[1200];
    mos_event_cb cb;
    void* ctx;
    bool live;
    bool visible;
    bool enabled;
    mos_rect_t rect;
    int32_t font;
} TW;

static TW g_tw[700];
static int g_twn;
static void* g_area[8];
static int g_area_n;
static char g_rows[128][400];
static int g_row_count;

static TW* T_New(const char* kind, mos_rect_t r, const char* text, mos_event_cb cb, void* ctx) {
    TW* w;
    if (g_twn >= 700) {
        return NULL;
    }
    w = &g_tw[g_twn];
    memset(w, 0, sizeof(*w));
    w->id = g_twn++;
    snprintf(w->kind, sizeof(w->kind), "%s", kind);
    snprintf(w->text, sizeof(w->text), "%s", text != NULL ? text : "");
    w->cb = cb;
    w->ctx = ctx;
    w->live = true;
    w->visible = true;
    w->enabled = true;
    w->rect = r;
    w->font = 20;
    return w;
}

static void* M_Root(void* h) { (void)h; return (void*)0x1000; }
static void* M_Label(void* h, void* p, mos_rect_t r, const char* t) {
    (void)h; (void)p;
    return T_New("label", r, t, NULL, NULL);
}
static void* M_Button(void* h, void* p, mos_rect_t r, const char* t, mos_event_cb cb, void* c) {
    (void)h; (void)p;
    return T_New("button", r, t, cb, c);
}
static void* M_TextArea(void* h, void* p, mos_rect_t r, const char* t, uint32_t max, mos_event_cb cb,
                        void* c) {
    TW* w;
    (void)h; (void)p; (void)max;
    w = T_New("text_area", r, t, cb, c);
    if (g_area_n < 8) {
        g_area[g_area_n++] = w;
    }
    return w;
}
static void* M_List(void* h, void* p, mos_rect_t r, mos_event_cb cb, void* c) {
    (void)h; (void)p;
    g_row_count = 0;
    return T_New("list", r, "", cb, c);
}
static int32_t M_Row(void* h, void* list, const char* text) {
    (void)h; (void)list;
    if (g_row_count < 128) {
        snprintf(g_rows[g_row_count], sizeof(g_rows[0]), "%s", text != NULL ? text : "");
    }
    return g_row_count++;
}
static void* M_Image(void* h, void* p, mos_rect_t r, const mos_bitmap_t* b) {
    (void)h; (void)p; (void)b;
    return T_New("image", r, "", NULL, NULL);
}
static void* M_Canvas(void* h, void* p, mos_rect_t r, mos_event_cb cb, void* c) {
    (void)h; (void)p; (void)r;
    return T_New("canvas", r, "", cb, c);
}
static void M_SetText(void* h, void* w, const char* t) {
    (void)h;
    if (w != NULL) {
        snprintf(((TW*)w)->text, sizeof(((TW*)w)->text), "%s", t != NULL ? t : "");
    }
}
static const char* M_GetText(void* h, void* w) {
    (void)h;
    return w != NULL ? ((TW*)w)->text : "";
}
static void M_SetStyle(void* h, void* w, const mos_style_t* s) {
    (void)h;
    if (w != NULL && s != NULL && s->font_size > 0) {
        ((TW*)w)->font = s->font_size;
    }
}
static void M_SetEnabled(void* h, void* w, bool e) { (void)h; if (w) ((TW*)w)->enabled = e; }
static void M_SetVisible(void* h, void* w, bool v) { (void)h; if (w) ((TW*)w)->visible = v; }
static void M_SetRect(void* h, void* w, mos_rect_t r) { (void)h; if (w) ((TW*)w)->rect = r; }
static void M_Clear(void* h, void* w) { (void)h; (void)w; g_row_count = 0; }
static void M_Destroy(void* h, void* w) { (void)h; if (w) ((TW*)w)->live = false; }
static void M_Invalidate(void* h, void* w) { (void)h; (void)w; }
static int32_t M_Cursor(void* h, void* w) { (void)h; (void)w; return 0; }
static void M_SetCursor(void* h, void* w, int32_t o) { (void)h; (void)w; (void)o; }
static void M_Insert(void* h, void* w, int32_t o, const char* t) { (void)h; (void)w; (void)o; (void)t; }
static void M_Replace(void* h, void* w, int32_t a, int32_t b, const char* t) {
    (void)h; (void)w; (void)a; (void)b; (void)t;
}
static void M_Focus(void* h, void* w) { (void)h; (void)w; }
static void M_Keyboard(void* h, void* w, bool s) { (void)h; (void)w; (void)s; }
static void M_DialogMessage(void* h, const char* t, const char* x, mos_event_cb cb, void* c) {
    (void)h; (void)t; (void)x; (void)cb; (void)c;
}
static void M_DialogConfirm(void* h, const char* t, const char* x, mos_event_cb cb, void* c) {
    (void)h; (void)t; (void)x;
    if (cb != NULL) {
        int32_t answer = 1;
        cb(NULL, MOS_EVENT_SUBMIT, &answer, c);
    }
}
static char g_toast[160];
static int g_toast_count;
static void M_Toast(void* h, const char* t) {
    (void)h;
    snprintf(g_toast, sizeof(g_toast), "%s", t != NULL ? t : "");
    ++g_toast_count;
}
static const void* M_Font(void* h, const char* n, int32_t s) { (void)h; (void)n; (void)s; return (void*)1; }
static void M_FontFree(void* h, const void* f) { (void)h; (void)f; }
static void M_Measure(void* h, const void* f, const char* t, int32_t mw, int32_t* w, int32_t* hh) {
    (void)h; (void)f;
    if (w) *w = (int32_t)strlen(t != NULL ? t : "") * 8;
    if (hh) *hh = 20;
    (void)mw;
}
static int32_t M_Wrap(void* h, const void* f, const char* t, int32_t width, int32_t* off, int32_t max) {
    (void)h; (void)f; (void)t; (void)width; (void)off;
    return max > 0 ? 1 : 0;
}

/* ---------------------------------------------------------------- canvas */

static int g_refresh_count;
static uint32_t g_last_mode;
static void M_CClear(void* h, void* c, uint8_t l) { (void)h; (void)c; (void)l; }
static void M_CPixel(void* h, void* c, int32_t a, int32_t b, uint8_t l) { (void)h; (void)c; (void)a; (void)b; (void)l; }
static void M_CLine(void* h, void* c, int32_t a, int32_t b, int32_t d, int32_t e, uint8_t l) {
    (void)h; (void)c; (void)a; (void)b; (void)d; (void)e; (void)l;
}
static void M_CRect(void* h, void* c, mos_rect_t r, uint8_t l, int32_t t, bool f) {
    (void)h; (void)c; (void)r; (void)l; (void)t; (void)f;
}
static void M_CText(void* h, void* c, const void* f, int32_t x, int32_t y, const char* t, uint8_t l) {
    (void)h; (void)c; (void)f; (void)x; (void)y; (void)t; (void)l;
}
static void M_CBlit(void* h, void* c, const mos_bitmap_t* b, int32_t x, int32_t y, uint8_t t) {
    (void)h; (void)c; (void)b; (void)x; (void)y; (void)t;
}
static void M_CCommit(void* h, void* c) { (void)h; (void)c; }
static void M_DisplayRefresh(void* h, uint32_t mode) {
    (void)h;
    ++g_refresh_count;
    g_last_mode = mode;
}

/* -------------------------------------------------------------- filesystem */

#define TF_NODES 64
#define TF_DATA 65536

typedef struct {
    char path[160];
    bool dir;
    bool used;
    int size;
    char data[TF_DATA];
} TNode;

typedef struct {
    bool used;
    int node;
    int pos;
} THandle;

static TNode g_nodes[TF_NODES];
static THandle g_handles[16];
static bool g_storage_ok;

static TNode* T_Node(const char* path) {
    int i;
    for (i = 0; i < TF_NODES; ++i) {
        if (g_nodes[i].used && strcmp(g_nodes[i].path, path) == 0) {
            return &g_nodes[i];
        }
    }
    return NULL;
}

static TNode* T_NewNode(const char* path, bool dir) {
    int i;
    for (i = 0; i < TF_NODES; ++i) {
        if (!g_nodes[i].used) {
            memset(&g_nodes[i], 0, sizeof(g_nodes[i]));
            g_nodes[i].used = true;
            g_nodes[i].dir = dir;
            snprintf(g_nodes[i].path, sizeof(g_nodes[i].path), "%s", path);
            return &g_nodes[i];
        }
    }
    return NULL;
}

static void T_PutFile(const char* path, const char* text) {
    TNode* n = T_Node(path);
    int len;
    if (n == NULL) {
        n = T_NewNode(path, false);
    }
    if (n == NULL) {
        return;
    }
    n->dir = false;
    len = (int)strlen(text != NULL ? text : "");
    if (len > TF_DATA - 1) {
        len = TF_DATA - 1;
    }
    memcpy(n->data, text, (size_t)len);
    n->data[len] = '\0';
    n->size = len;
}

static void* M_FOpen(void* h, const char* path, uint32_t flags) {
    TNode* n;
    int i;
    bool read = (flags & MOS_FILE_READ) != 0;
    bool write = (flags & MOS_FILE_WRITE) != 0;
    bool create = (flags & MOS_FILE_CREATE) != 0;
    (void)h;
    if (!g_storage_ok) {
        return NULL;
    }
    n = T_Node(path);
    if (n == NULL) {
        if (!write || !create) {
            return NULL;
        }
        n = T_NewNode(path, false);
        if (n == NULL) {
            return NULL;
        }
    } else if (n->dir) {
        return NULL;
    }
    if (!read && write) {
        if (flags & MOS_FILE_TRUNCATE) {
            n->size = 0;
        }
    }
    for (i = 0; i < 16; ++i) {
        if (!g_handles[i].used) {
            g_handles[i].used = true;
            g_handles[i].node = (int)(n - g_nodes);
            g_handles[i].pos = (flags & MOS_FILE_APPEND) ? n->size : 0;
            return &g_handles[i];
        }
    }
    return NULL;
}
static int32_t M_FRead(void* h, void* fp, void* b, uint32_t bytes) {
    THandle* f = (THandle*)fp;
    TNode* n;
    int left;
    (void)h;
    if (f == NULL || !f->used) return -1;
    n = &g_nodes[f->node];
    left = n->size - f->pos;
    if (left <= 0) return 0;
    if ((int)bytes > left) bytes = (uint32_t)left;
    memcpy(b, n->data + f->pos, bytes);
    f->pos += (int)bytes;
    return (int32_t)bytes;
}
static int32_t M_FWrite(void* h, void* fp, const void* b, uint32_t bytes) {
    THandle* f = (THandle*)fp;
    TNode* n;
    (void)h;
    if (f == NULL || !f->used) return -1;
    n = &g_nodes[f->node];
    if (f->pos + (int)bytes > TF_DATA) return -1;
    memcpy(n->data + f->pos, b, bytes);
    f->pos += (int)bytes;
    if (f->pos > n->size) n->size = f->pos;
    n->data[n->size] = '\0';
    return (int32_t)bytes;
}
static int32_t M_FSeek(void* h, void* fp, int64_t o, int w) {
    THandle* f = (THandle*)fp;
    TNode* n;
    (void)h;
    if (f == NULL || !f->used) return -1;
    n = &g_nodes[f->node];
    if (w == 0) f->pos = (int)o;
    else if (w == 1) f->pos += (int)o;
    else f->pos = n->size + (int)o;
    if (f->pos < 0) f->pos = 0;
    return 0;
}
static int64_t M_FSize(void* h, void* fp) {
    THandle* f = (THandle*)fp;
    (void)h;
    if (f == NULL || !f->used) return 0;
    return g_nodes[f->node].size;
}
static void M_FClose(void* h, void* fp) {
    (void)h;
    if (fp != NULL) ((THandle*)fp)->used = false;
}
static mos_result_t M_FTrunc(void* h, const char* path, int64_t size) {
    TNode* n = T_Node(path);
    (void)h;
    if (n == NULL) return MOS_ERR_IO;
    if (size < n->size) n->size = (int)size;
    return MOS_OK;
}
static mos_result_t M_FRemove(void* h, const char* path) {
    TNode* n = T_Node(path);
    (void)h;
    if (n != NULL) {
        n->used = false;
    }
    return MOS_OK;
}
static mos_result_t M_FRename(void* h, const char* a, const char* b) {
    TNode* from = T_Node(a);
    TNode* to;
    (void)h;
    if (from == NULL) return MOS_ERR_IO;
    to = T_Node(b);
    if (to != NULL && to != from) {
        to->used = false;
    }
    snprintf(from->path, sizeof(from->path), "%s", b);
    return MOS_OK;
}

static bool T_Child(const char* full, const char* dir, char* name, size_t cap) {
    size_t d = strlen(dir);
    const char* rest;
    if (d > 0) {
        if (strncmp(full, dir, d) != 0 || full[d] != '/') return false;
        rest = full + d + 1;
        if (*rest == '\0' || strchr(rest, '/') != NULL) return false;
        snprintf(name, cap, "%s", rest);
        return true;
    }
    if (strchr(full, '/') != NULL) return false;
    snprintf(name, cap, "%s", full);
    return true;
}

static int32_t M_DirList(void* h, const char* path, void* out, uint32_t max_bytes) {
    char buffer[4096];
    int used = 0;
    bool first = true;
    int i;
    (void)h;
    if (!g_storage_ok) return MOS_ERR_IO;
    buffer[0] = '\0';
    used = snprintf(buffer, sizeof(buffer), "[");
    for (i = 0; i < TF_NODES; ++i) {
        char name[160];
        int n;
        if (!g_nodes[i].used) continue;
        if (!T_Child(g_nodes[i].path, path, name, sizeof(name))) continue;
        n = snprintf(buffer + used, sizeof(buffer) - used, "%s{\"name\":\"%s\",\"size\":%d,\"dir\":%s}",
                     first ? "" : ",", name, g_nodes[i].size, g_nodes[i].dir ? "true" : "false");
        if (n < 0 || used + n >= (int)sizeof(buffer) - 2) break;
        used += n;
        first = false;
    }
    used += snprintf(buffer + used, sizeof(buffer) - used, "]");
    if (out != NULL) {
        uint32_t copy = (uint32_t)used + 1 <= max_bytes ? (uint32_t)used + 1 : max_bytes;
        memcpy(out, buffer, copy > (uint32_t)used ? (uint32_t)used : copy);
        if (copy > (uint32_t)used) ((char*)out)[used] = '\0';
        else if (max_bytes > 0) ((char*)out)[max_bytes - 1] = '\0';
        return (int32_t)(copy > (uint32_t)used ? (uint32_t)used : copy);
    }
    return used;
}

static int32_t M_DirCreate(void* h, const char* path) {
    TNode* n;
    (void)h;
    n = T_Node(path);
    if (n == NULL) {
        n = T_NewNode(path, true);
        if (n == NULL) return MOS_ERR_NOMEM;
    } else {
        n->dir = true;
    }
    return MOS_OK;
}
static mos_result_t M_Shared(void* h, const char* p, void* b, uint32_t n, uint32_t* r) {
    (void)h; (void)p; (void)b; (void)n;
    if (r) *r = 0;
    return MOS_ERR_IO;
}
static mos_result_t M_SharedAt(void* h, const char* p, int64_t o, void* b, uint32_t n, uint32_t* r) {
    (void)h; (void)p; (void)o; (void)b; (void)n;
    if (r) *r = 0;
    return MOS_ERR_IO;
}

/* ---------------------------------------------------------------- system */

#define T_BASE 1797206400LL /* day 20801, 2026-12-14 00:00 UTC */

static int64_t g_now = T_BASE;
static int64_t M_Time(void* h) { (void)h; return g_now; }
static int32_t M_Battery(void* h) { (void)h; return 90; }
static void M_Notify(void* h, const char* t, const char* x) { (void)h; (void)t; (void)x; }
static void M_Vibrate(void* h, uint32_t ms) { (void)h; (void)ms; }
static void M_KeepAwake(void* h, bool on) { (void)h; (void)on; }
static void M_Exit(void* h, int32_t c) { (void)h; (void)c; }

#define T_SET_MAX 40
static char g_set_keys[T_SET_MAX][40];
static char g_set_vals[T_SET_MAX][64];
static int g_set_count;

static int T_SetIndex(const char* key) {
    int i;
    for (i = 0; i < g_set_count; ++i) {
        if (strcmp(g_set_keys[i], key) == 0) return i;
    }
    return -1;
}
static bool M_SetGet(void* h, const char* key, char* out, uint32_t max) {
    int i;
    (void)h;
    i = T_SetIndex(key);
    if (i < 0) {
        if (max > 0) out[0] = '\0';
        return false;
    }
    snprintf(out, max, "%s", g_set_vals[i]);
    return true;
}
static bool M_SetSet(void* h, const char* key, const char* v) {
    int i;
    (void)h;
    i = T_SetIndex(key);
    if (i < 0) {
        if (g_set_count >= T_SET_MAX) return false;
        i = g_set_count++;
        snprintf(g_set_keys[i], sizeof(g_set_keys[i]), "%s", key);
    }
    snprintf(g_set_vals[i], sizeof(g_set_vals[i]), "%s", v != NULL ? v : "");
    return true;
}

static void* M_TaskSpawn(void* h, void (*fn)(void*), void* a, const char* n, uint32_t s, int32_t p) {
    (void)h; (void)fn; (void)a; (void)n; (void)s; (void)p;
    return NULL;
}
static void M_TaskJoin(void* h, void* t) { (void)h; (void)t; }
static void* M_Mutex(void* h) { (void)h; return NULL; }
static bool M_Lock(void* h, void* m, uint32_t t) { (void)h; (void)m; (void)t; return true; }
static void M_Unlock(void* h, void* m) { (void)h; (void)m; }
static void M_Sleep(void* h, uint32_t ms) { (void)h; (void)ms; }
static int32_t M_Http(void* h, const char* m, const char* u, const char* hd, const uint8_t* b, uint32_t l,
                      void (*cb)(void*, const uint8_t*, uint32_t), void* c) {
    (void)h; (void)m; (void)u; (void)hd; (void)b; (void)l; (void)cb; (void)c;
    return MOS_ERR_UNSUPPORTED;
}
static int32_t M_HttpEx(void* h, const char* m, const char* u, const char* hd, const uint8_t* b,
                        uint32_t l, uint32_t t, int32_t* s,
                        void (*cb)(void*, const uint8_t*, uint32_t), void* c) {
    (void)h; (void)m; (void)u; (void)hd; (void)b; (void)l; (void)t; (void)cb; (void)c;
    if (s) *s = 0;
    return MOS_ERR_UNSUPPORTED;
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
            MOS_CAP_STORAGE | MOS_CAP_NOTIFY | MOS_CAP_DIALOGS,
    .language = "en-US",
    .width = 684,
    .height = 1216,
    .host_context = NULL,
    .root = M_Root,
    .label = M_Label,
    .button = M_Button,
    .text_area = M_TextArea,
    .list = M_List,
    .list_row_add = M_Row,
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
    .get_cursor = M_Cursor,
    .set_cursor = M_SetCursor,
    .insert_text = M_Insert,
    .replace_text = M_Replace,
    .focus = M_Focus,
    .show_keyboard = M_Keyboard,
    .dialog_message = M_DialogMessage,
    .dialog_confirm = M_DialogConfirm,
    .toast = M_Toast,
    .font_load = M_Font,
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
    .shared_read = M_Shared,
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

/* ---------------------------------------------------------------- harness */

static int g_failures;

static void Check(bool ok, const char* what) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) {
        ++g_failures;
    }
}

static void ResetDevice(void) {
    int i;
    for (i = 0; i < TF_NODES; ++i) {
        g_nodes[i].used = false;
    }
    for (i = 0; i < 16; ++i) {
        g_handles[i].used = false;
    }
    g_set_count = 0;
    g_storage_ok = true;
    g_now = T_BASE;
    g_toast[0] = '\0';
    g_toast_count = 0;
    g_refresh_count = 0;
    g_last_mode = 0;
    g_row_count = 0;
}

static int Boot(void) {
    char* argv[1];
    int rc;
    g_twn = 0;
    g_area_n = 0;
    g_row_count = 0;
    g_toast[0] = '\0';
    memset(g_tw, 0, sizeof(g_tw));
    argv[0] = (char*)&g_api;
    rc = mos_app_main(1, argv);
    return rc;
}

static TW* FindWidget(const char* kind, const char* text, bool visible_only) {
    int i;
    for (i = g_twn - 1; i >= 0; --i) {
        TW* w = &g_tw[i];
        if (!w->live || !w->visible || strcmp(w->kind, kind) != 0) continue;
        if (text == NULL || strstr(w->text, text) != NULL) return w;
    }
    (void)visible_only;
    return NULL;
}

static bool Tap(const char* text) {
    TW* w = FindWidget("button", text, true);
    if (w == NULL || w->cb == NULL) {
        printf("  (button \"%s\" not visible)\n", text);
        return false;
    }
    w->cb(w, MOS_EVENT_CLICK, NULL, w->ctx);
    return true;
}

static bool TapRow(int row) {
    TW* list = FindWidget("list", NULL, true);
    int32_t index = row;
    if (list == NULL || list->cb == NULL) return false;
    list->cb(list, MOS_EVENT_CLICK, &index, list->ctx);
    return true;
}

static void SetArea(int index, const char* text) {
    TW* w;
    if (index < 0 || index >= g_area_n) return;
    w = (TW*)g_area[index];
    snprintf(w->text, sizeof(w->text), "%s", text);
}

static bool VisibleLabel(const char* needle) {
    return FindWidget("label", needle, true) != NULL;
}

static bool RowHas(const char* needle) {
    int i;
    for (i = 0; i < g_row_count; ++i) {
        if (strstr(g_rows[i], needle) != NULL) return true;
    }
    return false;
}

static void CheckBounds(int32_t w, int32_t h, const char* what) {
    int i;
    bool ok = true;
    for (i = 0; i < g_twn; ++i) {
        TW* widget = &g_tw[i];
        if (widget->rect.w <= 0 || widget->rect.h <= 0) {
            printf("  widget %d %s has empty size\n", i, widget->kind);
            ok = false;
        }
        if (widget->rect.x < 0 || widget->rect.y < 0 || widget->rect.x + widget->rect.w > w ||
            widget->rect.y + widget->rect.h > h) {
            printf("  widget %d %s \"%.20s\" escapes: %d,%d %dx%d\n", i, widget->kind, widget->text,
                   widget->rect.x, widget->rect.y, widget->rect.w, widget->rect.h);
            ok = false;
        }
    }
    Check(ok, what);
}

static char* FileText(const char* path) {
    TNode* n = T_Node(path);
    return n != NULL && !n->dir ? n->data : NULL;
}

static TNode* FindExport(void) {
    int i;
    for (i = 0; i < TF_NODES; ++i) {
        if (g_nodes[i].used && !g_nodes[i].dir && strncmp(g_nodes[i].path, "export/cards-", 13) == 0 &&
            strstr(g_nodes[i].path, ".tsv") != NULL) {
            return &g_nodes[i];
        }
    }
    return NULL;
}

static void PutDeck(int32_t count) {
    /* `count` cards named "front N" / "back N" in deck/test. */
    int32_t i;
    for (i = 0; i < count; ++i) {
        FcCard card;
        char line[FC_LINE_MAX];
        memset(&card, 0, sizeof(card));
        snprintf(card.front, sizeof(card.front), "front %d", (int)i);
        snprintf(card.back, sizeof(card.back), "back %d", (int)i);
        snprintf(card.deck, sizeof(card.deck), "test");
        fc_new_card(&card, (int32_t)(g_now / 86400));
        fc_format_card_line(&card, line, sizeof(line));
        if (i == 0) {
            T_PutFile("cards.jsonl", line);
        } else {
            TNode* n = T_Node("cards.jsonl");
            int len = (int)strlen(n->data);
            snprintf(n->data + len, sizeof(n->data) - len, "%s", line);
            n->size = (int)strlen(n->data);
        }
    }
}

/* ------------------------------------------------------------------ main */

int main(void) {
    ResetDevice();
    printf("flashcards host test: ABI %d %dx%d\n", MOS_ABI_VERSION, g_api.width, g_api.height);

    /* ------------------------------------------------------- ABI guard */
    {
        char* wrong[1] = {NULL};
        Check(mos_app_main(2, wrong) == 1, "wrong argc is rejected");
    }

    /* ------------------------------------------ empty state + import + review */
    {
        printf("\n-- import, review, stats, export --\n");
        ResetDevice();
        Check(Boot() == 0, "empty deck boots");
        Check(s_count == 0, "no cards loaded");
        Check(VisibleLabel("No cards yet"), "empty state is text-first");
        Check(VisibleLabel("inbox/"), "empty state explains the inbox");
        Check(FindWidget("button", "Import TSV", true) != NULL, "Import is offered");
        Check(FindWidget("button", "Review", true) == NULL, "Review is hidden when empty");
        Check(s_new_cap == 20, "default new-card cap is 20");

        T_PutFile("inbox/deck.tsv",
                  "capital of France\tParis\tgeo\n"
                  "2 + 2\t4\n"
                  "line\\nbreak\tfirst line\\nsecond line\tmisc\n"
                  "# a comment\n"
                  "not a card without a tab\n");
        Check(Tap("Import TSV"), "tap Import");
        Check(s_count == 3, "three cards imported");
        Check(strstr(g_toast, "Imported 3") != NULL, "toast reports the import");
        Check(T_Node("inbox/deck.tsv") == NULL, "consumed TSV removed from inbox");
        Check(T_Node("inbox/deck.tsv.imported") != NULL, "consumed TSV archived");
        Check(fc_same(s_cards[0].front, "capital of France"), "front parsed");
        Check(fc_same(s_cards[0].back, "Paris"), "back parsed");
        Check(fc_same(s_cards[0].deck, "geo"), "deck parsed");
        Check(fc_same(s_cards[1].deck, "default"), "missing deck defaults");
        Check(fc_same(s_cards[2].back, "first line\nsecond line"), "\\n becomes a real newline");
        Check(s_cards[0].interval_days == 0 && s_cards[0].reps == 0, "imported card is new");
        Check(s_cards[0].ease == 250, "default ease 2.50");
        Check(VisibleLabel("0 due"), "home shows the due count");
        Check(VisibleLabel("3 new"), "home shows available new cards");

        /* Duplicate file: nothing is added, both lines are seen as duplicates. */
        T_PutFile("inbox/again.tsv", "capital of France\tParis\tgeo\n2 + 2\t4\n");
        Check(Tap("Import TSV"), "tap Import again");
        Check(s_count == 3, "duplicates are not added");
        Check(strstr(g_toast, "0 cards") != NULL && strstr(g_toast, "duplicate") != NULL,
              "toast explains the duplicates");

        /* Review: front only until reveal. */
        Check(Tap("Review"), "start review");
        Check(s_screen == SC_REVIEW, "review screen active");
        Check(s_queue_len == 3, "all three new cards are queued");
        Check(FindWidget("label", "capital of France", true) != NULL, "front is shown");
        Check(FindWidget("label", "Paris", true) == NULL, "back is hidden before reveal");
        Check(FindWidget("button", "Again", true) == NULL, "grades are hidden before reveal");
        Check(Tap("Show answer"), "reveal");
        Check(FindWidget("label", "Paris", true) != NULL, "back appears after reveal");
        Check(FindWidget("button", "Again", true) != NULL, "grades appear after reveal");
        Check(Tap("Good"), "grade Good");
        Check(s_cards[0].reps == 1 && s_cards[0].interval_days == 1, "Good on a new card -> 1 day");
        Check(s_cards[0].due_day == s_today + 1, "due tomorrow");
        Check(s_queue_pos == 1, "queue advanced");
        Check(FindWidget("label", "2 + 2", true) != NULL, "next front shown");
        Check(FindWidget("label", "4", true) == NULL, "back hidden for the next card");
        Check(Tap("Show answer") && Tap("Easy"), "grade Easy");
        Check(s_cards[1].interval_days == 4, "Easy on a new card -> 4 days");
        Check(s_cards[1].ease == 265, "Easy raises ease to 2.65");
        Check(Tap("Show answer") && Tap("Again"), "grade Again");
        Check(s_cards[2].interval_days == 0 && s_cards[2].due_day == s_today, "Again requeues today");
        Check(s_cards[2].lapses == 1, "Again counts a lapse");
        Check(s_cards[2].ease == 230, "Again lowers ease to 2.30");
        Check(VisibleLabel("Done for today"), "session complete screen");
        Check(VisibleLabel("Reviewed 3 cards"), "session summary counts reviews");
        Check(Tap("Back"), "leave review");
        Check(s_screen == SC_HOME, "back on home");
        Check(VisibleLabel("1 due"), "the lapsed card is due today");
        Check(VisibleLabel("0 new"), "new-card cap consumed");
        Check(CountDueTomorrow() == 1, "one card due tomorrow");
        Check(g_refresh_count > 0 && g_last_mode == MOS_REFRESH_FULL, "card transitions repaint");

        /* Stats. */
        Check(Tap("Statistics"), "open statistics");
        Check(VisibleLabel("Reviews today: 3"), "reviews today");
        Check(VisibleLabel("Day streak: 1"), "streak started");
        Check(VisibleLabel("Due tomorrow: 1"), "due-tomorrow math");
        Check(VisibleLabel("Total cards: 3"), "total cards");
        Check(VisibleLabel("New / learning / mature: 0 / 3 / 0"), "card states");
        Check(VisibleLabel("Lapses: 1"), "lapses total");
        Check(Tap("Back"), "leave statistics");

        /* Export. */
        Check(Tap("Export TSV"), "tap export");
        {
            TNode* out = FindExport();
            Check(out != NULL, "export file written under export/");
            Check(out != NULL && strstr(out->data, "capital of France\tParis\tgeo") != NULL,
                  "export has three TSV columns");
            Check(out != NULL && strstr(out->data, "first line\\nsecond line") != NULL,
                  "export escapes newlines");
            Check(out != NULL && out->size > 0, "export is not empty");
        }
        Check(strstr(g_toast, "Exported 3 cards") != NULL, "export toast");

        /* The exported file re-imports (round trip through TSV). */
        if (FindExport() != NULL) {
            char copy[2048];
            fc_copy(copy, (int32_t)sizeof(copy), FindExport()->data);
            T_PutFile("inbox/roundtrip.tsv", copy);
            Check(Tap("Import TSV"), "re-import the export");
            Check(s_count == 3, "round trip adds no duplicates");
            Check(strstr(g_toast, "duplicate") != NULL, "round trip lines are duplicates");
        }
    }

    /* ---------------------------------------------------- scheduler rules */
    {
        printf("\n-- scheduler --\n");
        FcCard c;
        memset(&c, 0, sizeof(c));
        fc_new_card(&c, 100);
        Check(c.due_day == 100 && c.ease == 250 && c.interval_days == 0, "new card defaults");

        fc_grade(&c, FC_GOOD, 100);
        Check(c.interval_days == 1 && c.due_day == 101 && c.reps == 1, "Good #1 = 1 day");
        fc_grade(&c, FC_GOOD, 101);
        Check(c.interval_days == 3 && c.due_day == 104, "Good #2 = 3 days");
        fc_grade(&c, FC_GOOD, 104);
        Check(c.interval_days == 8 && c.due_day == 112, "Good #3 = interval x ease (3 x 2.5 -> 8)");
        fc_grade(&c, FC_GOOD, 112);
        Check(c.interval_days == 20, "Good then grows by ease (8 x 2.5)");

        memset(&c, 0, sizeof(c));
        fc_new_card(&c, 0);
        c.interval_days = 10;
        c.reps = 3;
        c.ease = 250;
        c.due_day = 5;
        fc_grade(&c, FC_HARD, 10);
        Check(c.interval_days == 12 && c.ease == 235 && c.due_day == 22, "Hard = x1.2, ease -0.15");
        c.interval_days = 10;
        c.reps = 3;
        c.ease = 250;
        fc_grade(&c, FC_EASY, 10);
        Check(c.interval_days == 33 && c.ease == 265 && c.due_day == 43, "Easy = x1.3, ease +0.15");
        c.interval_days = 10;
        c.reps = 3;
        c.ease = 250;
        c.lapses = 0;
        fc_grade(&c, FC_AGAIN, 10);
        Check(c.interval_days == 0 && c.due_day == 10 && c.reps == 0, "Again resets the interval");
        Check(c.lapses == 1 && c.ease == 230, "Again counts a lapse, lowers ease");

        c.ease = 135;
        fc_grade(&c, FC_AGAIN, 10);
        Check(c.ease == 130, "ease floor is 1.30");
        c.ease = 395;
        c.reps = 3;
        c.interval_days = 10;
        fc_grade(&c, FC_EASY, 10);
        Check(c.ease == 400, "ease ceiling is 4.00");
        c.interval_days = 3000;
        c.reps = 5;
        c.ease = 400;
        fc_grade(&c, FC_GOOD, 10);
        Check(c.interval_days == FC_INTERVAL_MAX, "interval is capped at 10 years");
        memset(&c, 0, sizeof(c));
        fc_new_card(&c, 0);
        fc_grade(&c, FC_HARD, 0);
        Check(c.interval_days == 1 && c.reps == 1, "Hard on a new card = 1 day");
        memset(&c, 0, sizeof(c));
        fc_new_card(&c, 0);
        fc_grade(&c, FC_EASY, 0);
        Check(c.interval_days == 4, "Easy on a new card = 4 days");
    }

    /* ------------------------------------------------ worst-case field lengths */
    {
        FcCard edge;
        FcCard back;
        char line[FC_LINE_MAX];
        int i;
        printf("\n-- worst-case escaping --\n");
        memset(&edge, 0, sizeof(edge));
        for (i = 0; i < FC_FRONT_MAX - 1; ++i) edge.front[i] = '\\';
        for (i = 0; i < FC_BACK_MAX - 1; ++i) edge.back[i] = '\\';
        for (i = 0; i < FC_DECK_MAX - 1; ++i) edge.deck[i] = '\\';
        edge.created_day = 20801;
        edge.due_day = 20801;
        edge.ease = 250;
        fc_format_card_line(&edge, line, (int32_t)sizeof(line));
        Check((int32_t)strlen(line) < FC_LINE_MAX, "worst-case JSON line fits");
        Check(fc_parse_card_line(line, &back), "worst-case JSON line parses");
        Check(fc_same(back.front, edge.front), "front survives escaping");
        Check(fc_same(back.back, edge.back), "back survives escaping");
        Check(fc_same(back.deck, edge.deck), "deck survives escaping");
    }

    /* --------------------------------------------------------- new daily cap */
    {
        int i;
        char tsv[1024];
        int at = 0;
        printf("\n-- new-card cap --\n");
        ResetDevice();
        g_set_count = 0;
        M_SetSet(NULL, "fc.newcap", "10");
        for (i = 0; i < 15; ++i) {
            at += snprintf(tsv + at, sizeof(tsv) - at, "q%d\ta%d\ttest\n", i, i);
        }
        T_PutFile("inbox/cap.tsv", tsv);
        Check(Boot() == 0, "deck boots with cap 10");
        Check(Tap("Import TSV") && s_count == 15, "fifteen cards imported");
        Check(Tap("Review"), "start review");
        Check(s_queue_len == 10 && s_new_done == 10, "only 10 new cards enter the queue");
        for (i = 0; i < 10; ++i) {
            Check(Tap("Show answer"), "reveal card");
            Check(Tap("Good"), "grade Good");
        }
        Check(VisibleLabel("Done for today"), "ten-card session ends");
        Check(Tap("Back"), "back home");
        Check(CountNewAvailable() == 0, "cap exhausted for today");
        g_now += 86400;
        SyncDay();
        RenderHome();
        Check(s_new_done == 0, "new-card count resets next day");
        Check(CountNewAvailable() == 5, "five new cards left");
        Check(CountDue() == 10, "ten cards are due the next day");
        Check(Tap("Review"), "second session");
        Check(s_queue_len == 15, "due reviews plus the remaining new cards");
        Check(Tap("Exit"), "exit review");
    }

    /* ------------------------------------------------------ corrupt recovery */
    {
        printf("\n-- corrupt file --\n");
        ResetDevice();
        {
            FcCard a;
            char line[FC_LINE_MAX];
            char two[FC_LINE_MAX];
            memset(&a, 0, sizeof(a));
            snprintf(a.front, sizeof(a.front), "good one");
            snprintf(a.back, sizeof(a.back), "b1");
            snprintf(a.deck, sizeof(a.deck), "d");
            fc_new_card(&a, (int32_t)(g_now / 86400));
            fc_format_card_line(&a, line, sizeof(line));
            snprintf(a.front, sizeof(a.front), "good two");
            fc_new_card(&a, (int32_t)(g_now / 86400));
            fc_format_card_line(&a, two, sizeof(two));
            {
                char all[4096];
                snprintf(all, sizeof(all), "%s{garbage not json\n%s{\"f\":\"truncated\"\n", line, two);
                T_PutFile("cards.jsonl", all);
            }
        }
        Check(Boot() == 0, "boots with a damaged deck");
        Check(s_count == 2, "valid lines recovered");
        Check(g_toast_count > 0 && strstr(g_toast, "damaged") != NULL, "damage is reported");
        Check(FileText("cards.jsonl") != NULL && strstr(FileText("cards.jsonl"), "garbage") != NULL,
              "load does not rewrite the file");
        Check(Tap("Add card"), "add a card");
        SetArea(0, "after repair");
        SetArea(1, "ok");
        SetArea(2, "d");
        Check(Tap("Save"), "save repairs the file");
        Check(s_count == 3, "new card stored");
        Check(FileText("cards.jsonl") != NULL && strstr(FileText("cards.jsonl"), "garbage") == NULL,
              "save drops the damaged lines");
        {
            const char* text = FileText("cards.jsonl");
            int lines = 0;
            const char* p;
            for (p = text; p != NULL && *p != '\0'; ++p) {
                if (*p == '\n') ++lines;
            }
            Check(lines == 3, "one line per card");
        }
    }

    /* --------------------------------------------------- add / edit / delete */
    {
        printf("\n-- add, edit, delete --\n");
        ResetDevice();
        PutDeck(2);
        Check(Boot() == 0, "two-card deck boots");
        Check(Tap("Cards"), "open card list");
        Check(RowHas("front 0"), "rows list fronts");
        Check(RowHas("test"), "rows show the deck");
        Check(TapRow(0), "open the first card");
        Check(s_screen == SC_EDIT, "editor open");
        Check(VisibleLabel("Edit card"), "edit title");
        s_cards[0].interval_days = 5;
        s_cards[0].due_day = s_today + 2;
        s_cards[0].reps = 3;
        s_cards[0].ease = 260;
        SetArea(0, "edited front");
        Check(Tap("Save"), "save an edit");
        Check(s_screen == SC_LIST, "returns to the list");
        Check(s_cards[0].interval_days == 5 && s_cards[0].due_day == s_today + 2,
              "editing text keeps scheduling");
        Check(s_cards[0].ease == 260 && s_cards[0].reps == 3, "ease and reps survive");
        Check(RowHas("edited front"), "list reflects the edit");
        Check(TapRow(0), "reopen the card");
        Check(Tap("Delete"), "delete the card");
        Check(s_count == 1, "delete removes the card");
        Check(strstr(g_toast, "deleted") != NULL, "delete toast");
        Check(Tap("Back"), "leave the list");
        Check(s_count == 1 && VisibleLabel("1 new"), "home is consistent after delete");
        Check(Tap("Add card"), "new card editor");
        SetArea(0, "brand new");
        SetArea(1, "answer");
        SetArea(2, "");
        Check(Tap("Save"), "save a new card");
        Check(s_count == 2, "new card added");
        Check(fc_same(s_cards[1].deck, "default"), "empty deck defaults");
        Check(s_cards[1].interval_days == 0 && s_cards[1].due_day == s_today, "new card is due today");
        /* Empty front is refused. */
        Check(Tap("Add card"), "open another editor");
        SetArea(0, "   ");
        SetArea(1, "x");
        Check(Tap("Save"), "save with an empty front");
        Check(s_count == 2, "empty front is not stored");
        Check(strstr(g_toast, "Front cannot be empty") != NULL, "empty front is explained");
        Check(Tap("Cancel"), "cancel the editor");
    }

    /* ------------------------------------------------------------- storage off */
    {
        printf("\n-- no storage --\n");
        ResetDevice();
        g_storage_ok = false;
        g_api.caps &= ~MOS_CAP_STORAGE;
        Check(Boot() == 0, "boots without storage");
        Check(VisibleLabel("Storage unavailable"), "storage state is explicit");
        Check(VisibleLabel("inbox/"), "import instructions still visible");
        g_api.caps |= MOS_CAP_STORAGE;
        g_storage_ok = true;
    }

    /* --------------------------------------------------------------- landscape */
    {
        printf("\n-- landscape --\n");
        ResetDevice();
        g_api.width = 1216;
        g_api.height = 684;
        Check(Boot() == 0, "landscape boots");
        CheckBounds(1216, 684, "all widgets fit 1216x684");
        Check(Tap("Add card"), "editor opens in landscape");
        CheckBounds(1216, 684, "editor fits 1216x684");
        Check(Tap("Cancel"), "cancel");
        T_PutFile("inbox/land.tsv", "a\tb\nc\td\n");
        Check(Tap("Import TSV") && s_count == 2, "import works in landscape");
        Check(Tap("Review"), "review opens in landscape");
        CheckBounds(1216, 684, "review fits 1216x684");
        Check(Tap("Show answer"), "reveal in landscape");
        CheckBounds(1216, 684, "revealed card fits 1216x684");
        Check(Tap("Exit") || Tap("Back"), "leave review");
        Check(Tap("Statistics"), "stats in landscape");
        CheckBounds(1216, 684, "stats fit 1216x684");
        g_api.width = 684;
        g_api.height = 1216;
    }

    /* --------------------------------------------------------------- portrait bounds */
    {
        printf("\n-- portrait bounds --\n");
        ResetDevice();
        PutDeck(5);
        Check(Boot() == 0, "portrait boots");
        CheckBounds(684, 1216, "all widgets fit 684x1216");
        Check(Tap("Cards"), "list");
        CheckBounds(684, 1216, "list fits 684x1216");
        Check(Tap("Back"), "back");
        Check(Tap("Statistics"), "stats");
        CheckBounds(684, 1216, "stats fit 684x1216");
    }

    printf("\n%s (%d failure%s)\n", g_failures == 0 ? "ALL PASS" : "FAILURES", g_failures,
           g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
