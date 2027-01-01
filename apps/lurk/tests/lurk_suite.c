/* Companion host suite for lurk: parser, cache, UI input and failure paths.
 * Compile with app.c; uses a self-contained in-memory mock host. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../lurk_types.h"
#include "../lurk_json.h"

static int g_checks;
static int g_failures;
#define CHECK(cond, msg) do { \
    ++g_checks; \
    if (!(cond)) { ++g_failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, (msg)); } \
} while (0)

/* ---------------- mock host state ---------------- */
enum { MW_LABEL, MW_BUTTON, MW_CANVAS, MW_TEXTAREA };
typedef struct {
    int kind;
    char text[512];
    char input[300];
    mos_rect_t rect;
    mos_event_cb cb;
    void *ctx;
    bool visible;
    bool enabled;
} MWidget;

#define MW_MAX 128
static MWidget g_widgets[MW_MAX];
static int g_widget_count;
static int g_focus_idx;

#define FRAME_MAX 160
static char g_frame_text[FRAME_MAX][256];
static int32_t g_frame_x[FRAME_MAX];
static int g_frame_count;
static int g_commit_count;
static int g_refresh_count;
static uint32_t g_last_refresh_mode;
static bool g_keyboard_visible;
static char g_last_toast[160];
static bool g_exited;
static int32_t g_exit_code;

static int64_t g_now = 1765000000LL;
static int32_t g_screen_w = 684;
static int32_t g_screen_h = 1172;
static bool g_short_api;
static mos_caps_t g_caps_clear;

/* ---------------- mock files ---------------- */
#define MF_MAX 32
typedef struct {
    char name[96];
    char *data;
    size_t len;
    size_t cap;
    bool present;
} MFile;
static MFile g_files[MF_MAX];
static bool g_deny_open;
static bool g_fail_write;
static bool g_fail_rename;
static bool g_fail_remove;
static char g_removed_names[32][96];
static int g_removed_count;

typedef struct {
    int file;
    size_t pos;
    uint32_t flags;
    bool used;
} MHandle;
#define MH_MAX 32
static MHandle g_handles[MH_MAX];

static MFile *mock_file_find(const char *name) {
    for (int i = 0; i < MF_MAX; ++i) {
        if (g_files[i].present && strcmp(g_files[i].name, name) == 0) return &g_files[i];
    }
    return NULL;
}
static MFile *mock_file_create(const char *name) {
    MFile *f = mock_file_find(name);
    if (f != NULL) return f;
    for (int i = 0; i < MF_MAX; ++i) {
        if (!g_files[i].present) {
            memset(&g_files[i], 0, sizeof(g_files[i]));
            snprintf(g_files[i].name, sizeof(g_files[i].name), "%s", name);
            g_files[i].present = true;
            return &g_files[i];
        }
    }
    return NULL;
}
static void mock_file_store(MFile *f, const char *data, size_t len) {
    if (f->cap < len + 1) {
        size_t ncap = len + 1 + 256;
        f->data = (char *)realloc(f->data, ncap);
        f->cap = ncap;
    }
    if (len > 0 && data != NULL) memcpy(f->data, data, len);
    f->len = len;
    f->data[len] = '\0';
}
static void mock_set_file(const char *name, const char *data) {
    MFile *f = mock_file_create(name);
    if (f == NULL) return;
    mock_file_store(f, data, data != NULL ? strlen(data) : 0);
}
static bool mock_file_has(const char *name) { return mock_file_find(name) != NULL; }
static const char *mock_file_text(const char *name) {
    MFile *f = mock_file_find(name);
    return f != NULL && f->data != NULL ? f->data : NULL;
}
static bool mock_file_contains(const char *name, const char *needle) {
    const char *t = mock_file_text(name);
    return t != NULL && strstr(t, needle) != NULL;
}

/* ---------------- mock HTTP routes ---------------- */
#define MR_MAX 8
typedef struct {
    char match[80];
    char *body;
    size_t len;
    int32_t status;
    int32_t ret;
    bool used;
} MR;
static MR g_routes[MR_MAX];
static int g_http_calls;
static char g_last_url[320];
static char g_last_method[16];

static void mock_clear_routes(void) {
    for (int i = 0; i < MR_MAX; ++i) {
        free(g_routes[i].body);
        memset(&g_routes[i], 0, sizeof(g_routes[i]));
    }
}
static void mock_set_route(const char *match, const char *body, int32_t status, int32_t ret) {
    MR *slot = NULL;
    for (int i = 0; i < MR_MAX; ++i) {
        if (g_routes[i].used && strcmp(g_routes[i].match, match) == 0) { slot = &g_routes[i]; break; }
    }
    if (slot == NULL) {
        for (int i = 0; i < MR_MAX; ++i) {
            if (!g_routes[i].used) { slot = &g_routes[i]; break; }
        }
    }
    if (slot == NULL) return;
    free(slot->body);
    memset(slot, 0, sizeof(*slot));
    slot->used = true;
    snprintf(slot->match, sizeof(slot->match), "%s", match);
    slot->len = body != NULL ? strlen(body) : 0;
    slot->body = (char *)malloc(slot->len + 1);
    if (slot->body != NULL) {
        if (body != NULL) memcpy(slot->body, body, slot->len);
        slot->body[slot->len] = '\0';
    }
    slot->status = status;
    slot->ret = ret;
}

/* ---------------- mock widgets/API ---------------- */
static MWidget *mock_widget_new(int kind, mos_rect_t r, const char *text, mos_event_cb cb, void *ctx) {
    if (g_widget_count >= MW_MAX) return NULL;
    MWidget *w = &g_widgets[g_widget_count++];
    memset(w, 0, sizeof(*w));
    w->kind = kind;
    w->rect = r;
    w->cb = cb;
    w->ctx = ctx;
    w->visible = true;
    w->enabled = true;
    if (text != NULL) {
        snprintf(w->text, sizeof(w->text), "%s", text);
        snprintf(w->input, sizeof(w->input), "%s", text);
    }
    return w;
}
static void *MockRoot(void *h) { (void)h; return g_widget_count > 0 ? &g_widgets[0] : NULL; }
static void *MockLabel(void *h, void *p, mos_rect_t r, const char *text) {
    (void)h; (void)p; return mock_widget_new(MW_LABEL, r, text, NULL, NULL);
}
static void *MockButton(void *h, void *p, mos_rect_t r, const char *text, mos_event_cb cb, void *ctx) {
    (void)h; (void)p; return mock_widget_new(MW_BUTTON, r, text, cb, ctx);
}
static void *MockTextArea(void *h, void *p, mos_rect_t r, const char *text, uint32_t max,
                          mos_event_cb cb, void *ctx) {
    (void)h; (void)p; (void)max;
    return mock_widget_new(MW_TEXTAREA, r, text, cb, ctx);
}
static void *MockCanvas(void *h, void *p, mos_rect_t r, mos_event_cb cb, void *ctx) {
    (void)h; (void)p; return mock_widget_new(MW_CANVAS, r, "", cb, ctx);
}
static void MockSetText(void *h, void *w, const char *text) {
    (void)h;
    MWidget *mw = (MWidget *)w;
    if (mw == NULL) return;
    snprintf(mw->text, sizeof(mw->text), "%s", text != NULL ? text : "");
    if (mw->kind == MW_TEXTAREA) snprintf(mw->input, sizeof(mw->input), "%s", text != NULL ? text : "");
}
static const char *MockGetText(void *h, void *w) {
    (void)h;
    MWidget *mw = (MWidget *)w;
    if (mw == NULL) return "";
    if (mw->kind == MW_TEXTAREA) return mw->input;
    return mw->text;
}
static void MockSetStyle(void *h, void *w, const mos_style_t *s) { (void)h; (void)w; (void)s; }
static void MockSetEnabled(void *h, void *w, bool e) {
    (void)h;
    MWidget *mw = (MWidget *)w;
    if (mw != NULL) mw->enabled = e;
}
static void MockSetVisible(void *h, void *w, bool v) {
    (void)h;
    MWidget *mw = (MWidget *)w;
    if (mw != NULL) mw->visible = v;
}
static void MockSetRect(void *h, void *w, mos_rect_t r) {
    (void)h;
    MWidget *mw = (MWidget *)w;
    if (mw != NULL) mw->rect = r;
}
static void MockClear(void *h, void *w) { (void)h; (void)w; }
static void MockDestroy(void *h, void *w) { (void)h; (void)w; }
static void MockInvalidate(void *h, void *w) { (void)h; (void)w; }
static void MockFocus(void *h, void *w) {
    (void)h;
    MWidget *mw = (MWidget *)w;
    g_focus_idx = mw != NULL ? (int)(mw - g_widgets) : -1;
}
static void MockShowKeyboard(void *h, void *w, bool show) { (void)h; (void)w; g_keyboard_visible = show; }
static void MockToast(void *h, const char *text) {
    (void)h;
    snprintf(g_last_toast, sizeof(g_last_toast), "%s", text != NULL ? text : "");
}
static const void *MockFontLoad(void *h, const char *name, int32_t size) {
    (void)h; (void)name; (void)size;
    static int token;
    return &token;
}
static void MockFontFree(void *h, const void *f) { (void)h; (void)f; }
static void MockTextMeasure(void *h, const void *f, const char *t, int32_t maxw, int32_t *w, int32_t *ht) {
    (void)h; (void)f;
    int32_t len = t != NULL ? (int32_t)strlen(t) : 0;
    if (w != NULL) {
        *w = len * 8;
        if (maxw > 0 && *w > maxw) *w = maxw;
    }
    if (ht != NULL) *ht = 22;
}
static int32_t MockTextWrap(void *h, const void *f, const char *text, int32_t width,
                            int32_t *offsets, int32_t max_lines) {
    (void)h; (void)f;
    if (text == NULL || max_lines <= 0) return 0;
    int32_t len = (int32_t)strlen(text);
    if (len <= 0) return 0;
    int32_t chars = width / 8;
    if (chars < 6) chars = 6;
    int32_t lines = 0;
    int32_t start = 0;
    while (start < len && lines < max_lines) {
        if (offsets != NULL) offsets[lines] = start;
        int32_t pos = start;
        int32_t last_space = -1;
        int32_t best = len;
        while (pos < len) {
            if (text[pos] == '\n') { best = pos + 1; break; }
            if (text[pos] == ' ') last_space = pos;
            if (pos - start + 1 > chars) {
                best = (last_space > start) ? last_space + 1 : pos;
                break;
            }
            ++pos;
        }
        if (best <= start) best = start + 1;
        if (best > len) best = len;
        ++lines;
        start = best;
    }
    return lines > 0 ? lines : 1;
}
static void MockCanvasClear(void *h, void *c, uint8_t level) { (void)h; (void)c; (void)level; g_frame_count = 0; }
static void MockCanvasText(void *h, void *c, const void *f, int32_t x, int32_t y,
                           const char *text, uint8_t level) {
    (void)h; (void)c; (void)f; (void)y; (void)level;
    if (g_frame_count < FRAME_MAX && text != NULL) {
        snprintf(g_frame_text[g_frame_count], sizeof(g_frame_text[g_frame_count]), "%s", text);
        g_frame_x[g_frame_count] = x;
        ++g_frame_count;
    }
}
static void MockCanvasCommit(void *h, void *c) { (void)h; (void)c; ++g_commit_count; }

static void *MockFileOpen(void *h, const char *path, uint32_t flags) {
    (void)h;
    if (g_deny_open || path == NULL) return NULL;
    MFile *f = mock_file_find(path);
    bool write = (flags & MOS_FILE_WRITE) != 0;
    bool create = (flags & MOS_FILE_CREATE) != 0;
    bool trunc = (flags & MOS_FILE_TRUNCATE) != 0;
    if (f == NULL) {
        if (!create || !write) return NULL;
        f = mock_file_create(path);
        if (f == NULL) return NULL;
    }
    if (trunc) f->len = 0;
    for (int i = 0; i < MH_MAX; ++i) {
        if (!g_handles[i].used) {
            g_handles[i].used = true;
            g_handles[i].file = (int)(f - g_files);
            g_handles[i].pos = 0;
            g_handles[i].flags = flags;
            return &g_handles[i];
        }
    }
    return NULL;
}
static int32_t MockFileRead(void *h, void *fh, void *buffer, uint32_t bytes) {
    (void)h;
    MHandle *mh = (MHandle *)fh;
    if (mh == NULL || !mh->used || buffer == NULL) return MOS_ERR_INVALID;
    MFile *f = &g_files[mh->file];
    if (mh->pos >= f->len) return 0;
    size_t avail = f->len - mh->pos;
    if (avail > bytes) avail = bytes;
    memcpy(buffer, f->data + mh->pos, avail);
    mh->pos += avail;
    return (int32_t)avail;
}
static int32_t MockFileWrite(void *h, void *fh, const void *buffer, uint32_t bytes) {
    (void)h;
    MHandle *mh = (MHandle *)fh;
    if (mh == NULL || !mh->used || buffer == NULL) return MOS_ERR_INVALID;
    if (g_fail_write) return MOS_ERR_IO;
    MFile *f = &g_files[mh->file];
    if (f->cap < f->len + bytes + 1) {
        size_t ncap = f->len + bytes + 512;
        f->data = (char *)realloc(f->data, ncap);
        if (f->data == NULL) return MOS_ERR_NOMEM;
        f->cap = ncap;
    }
    if (mh->pos > f->len) {
        memset(f->data + f->len, 0, mh->pos - f->len);
    }
    memcpy(f->data + mh->pos, buffer, bytes);
    mh->pos += bytes;
    if (mh->pos > f->len) f->len = mh->pos;
    f->data[f->len] = '\0';
    return (int32_t)bytes;
}
static int32_t MockFileSeek(void *h, void *fh, int64_t offset, int whence) {
    (void)h;
    MHandle *mh = (MHandle *)fh;
    if (mh == NULL || !mh->used) return MOS_ERR_INVALID;
    MFile *f = &g_files[mh->file];
    int64_t base = whence == 1 ? (int64_t)mh->pos : (whence == 2 ? (int64_t)f->len : 0);
    int64_t np = base + offset;
    if (np < 0) return MOS_ERR_INVALID;
    mh->pos = (size_t)np;
    return MOS_OK;
}
static int64_t MockFileSize(void *h, void *fh) {
    (void)h;
    MHandle *mh = (MHandle *)fh;
    if (mh == NULL || !mh->used) return MOS_ERR_INVALID;
    return (int64_t)g_files[mh->file].len;
}
static void MockFileClose(void *h, void *fh) {
    (void)h;
    MHandle *mh = (MHandle *)fh;
    if (mh != NULL) mh->used = false;
}
static mos_result_t MockFileTruncate(void *h, const char *path, int64_t size) {
    (void)h;
    MFile *f = mock_file_find(path);
    if (f == NULL || size < 0) return MOS_ERR_IO;
    if ((size_t)size < f->len) { f->len = (size_t)size; f->data[f->len] = '\0'; }
    return MOS_OK;
}
static mos_result_t MockFileRemove(void *h, const char *path) {
    (void)h;
    if (g_fail_remove || path == NULL) return MOS_ERR_IO;
    if (g_removed_count < 32) snprintf(g_removed_names[g_removed_count++], 96, "%s", path);
    MFile *f = mock_file_find(path);
    if (f == NULL) return MOS_ERR_IO;
    free(f->data);
    memset(f, 0, sizeof(*f));
    return MOS_OK;
}
static mos_result_t MockFileRename(void *h, const char *from, const char *to) {
    (void)h;
    if (g_fail_rename || from == NULL || to == NULL) return MOS_ERR_IO;
    MFile *src = mock_file_find(from);
    if (src == NULL) return MOS_ERR_IO;
    MFile *dst = mock_file_find(to);
    if (dst == NULL) dst = mock_file_create(to);
    if (dst == NULL) return MOS_ERR_IO;
    free(dst->data);
    dst->data = src->data;
    dst->len = src->len;
    dst->cap = src->cap;
    memset(src, 0, sizeof(*src));
    return MOS_OK;
}
static int32_t MockDirList(void *h, const char *p, void *o, uint32_t n) {
    (void)h; (void)p; (void)o; (void)n; return 0;
}
static mos_result_t MockSharedRead(void *h, const char *p, void *b, uint32_t n, uint32_t *r) {
    (void)h; (void)p; (void)b; (void)n;
    if (r != NULL) *r = 0;
    return MOS_OK;
}
static int64_t MockTime(void *h) { (void)h; return g_now; }
static int32_t MockBattery(void *h) { (void)h; return 90; }
static void MockNotify(void *h, const char *t, const char *x) { (void)h; (void)t; (void)x; }
static void MockVibrate(void *h, uint32_t ms) { (void)h; (void)ms; }
static void MockKeepAwake(void *h, bool on) { (void)h; (void)on; }
static void MockExit(void *h, int32_t code) { (void)h; g_exited = true; g_exit_code = code; }
static bool MockSettingGet(void *h, const char *k, char *out, uint32_t n) {
    (void)h; (void)k; (void)out; (void)n; return false;
}
static bool MockSettingSet(void *h, const char *k, const char *v) { (void)h; (void)k; (void)v; return true; }
static void *MockTaskSpawn(void *h, void (*fn)(void *), void *a, const char *n, uint32_t s, int32_t p) {
    (void)h; (void)fn; (void)a; (void)n; (void)s; (void)p; return NULL;
}
static void MockTaskJoin(void *h, void *t) { (void)h; (void)t; }
static int32_t MockHttpDo(const char *method, const char *url, int32_t *status_out,
                          void (*cb)(void *, const uint8_t *, uint32_t), void *ctx) {
    ++g_http_calls;
    snprintf(g_last_method, sizeof(g_last_method), "%s", method != NULL ? method : "");
    snprintf(g_last_url, sizeof(g_last_url), "%s", url != NULL ? url : "");
    if (status_out != NULL) *status_out = 0;
    for (int i = 0; i < MR_MAX; ++i) {
        if (!g_routes[i].used) continue;
        if (strstr(url != NULL ? url : "", g_routes[i].match) == NULL) continue;
        if (status_out != NULL) *status_out = g_routes[i].status;
        if (g_routes[i].ret != MOS_OK) return g_routes[i].ret;
        if (cb != NULL && g_routes[i].len > 0) {
            size_t half = g_routes[i].len / 2;
            if (half > 0) cb(ctx, (const uint8_t *)g_routes[i].body, (uint32_t)half);
            if (g_routes[i].len > half) cb(ctx, (const uint8_t *)g_routes[i].body + half,
                                           (uint32_t)(g_routes[i].len - half));
        }
        return MOS_OK;
    }
    if (status_out != NULL) *status_out = 0;
    return 16; /* offline-ish error for unmocked URL */
}
static int32_t MockHttp(void *h, const char *m, const char *url, const char *headers,
                        const uint8_t *body, uint32_t len,
                        void (*cb)(void *, const uint8_t *, uint32_t), void *ctx) {
    (void)h; (void)headers; (void)body; (void)len;
    int32_t status = 0;
    int32_t r = MockHttpDo(m, url, &status, cb, ctx);
    return r;
}
static int32_t MockHttpEx(void *h, const char *m, const char *url, const char *headers,
                          const uint8_t *body, uint32_t len, uint32_t timeout,
                          int32_t *status_out, void (*cb)(void *, const uint8_t *, uint32_t),
                          void *ctx) {
    (void)h; (void)headers; (void)body; (void)len; (void)timeout;
    return MockHttpDo(m, url, status_out, cb, ctx);
}
static void MockDisplayRefresh(void *h, uint32_t mode) {
    (void)h;
    ++g_refresh_count;
    g_last_refresh_mode = mode;
}
static int32_t MockDirCreate(void *h, const char *p) { (void)h; (void)p; return MOS_OK; }
static int32_t MockSharedReadAt(void *h, const char *p, int64_t off, void *b, uint32_t n, uint32_t *r) {
    (void)h; (void)p; (void)off; (void)b; (void)n;
    if (r != NULL) *r = 0;
    return MOS_OK;
}

static struct mos_api g_mock_api;

static void mock_build_api(void) {
    memset(&g_mock_api, 0, sizeof(g_mock_api));
    g_mock_api.abi_version = MOS_ABI_VERSION;
    g_mock_api.struct_size = g_short_api ? (uint32_t)offsetof(struct mos_api, display_refresh)
                                         : (uint32_t)sizeof(struct mos_api);
    g_mock_api.caps = (MOS_CAP_UI | MOS_CAP_FONTS | MOS_CAP_CANVAS | MOS_CAP_TOUCH |
                       MOS_CAP_KEYBOARD | MOS_CAP_STORAGE | MOS_CAP_NET) & ~g_caps_clear;
    g_mock_api.language = "en-US";
    g_mock_api.width = g_screen_w;
    g_mock_api.height = g_screen_h;
    g_mock_api.host_context = NULL;
    g_mock_api.root = MockRoot;
    g_mock_api.label = MockLabel;
    g_mock_api.button = MockButton;
    g_mock_api.text_area = MockTextArea;
    g_mock_api.canvas = MockCanvas;
    g_mock_api.set_text = MockSetText;
    g_mock_api.get_text = MockGetText;
    g_mock_api.set_style = MockSetStyle;
    g_mock_api.set_enabled = MockSetEnabled;
    g_mock_api.set_visible = MockSetVisible;
    g_mock_api.set_rect = MockSetRect;
    g_mock_api.clear = MockClear;
    g_mock_api.destroy = MockDestroy;
    g_mock_api.invalidate = MockInvalidate;
    g_mock_api.focus = MockFocus;
    g_mock_api.show_keyboard = MockShowKeyboard;
    g_mock_api.toast = MockToast;
    g_mock_api.font_load = MockFontLoad;
    g_mock_api.font_free = MockFontFree;
    g_mock_api.text_measure = MockTextMeasure;
    g_mock_api.text_wrap = MockTextWrap;
    g_mock_api.canvas_clear = MockCanvasClear;
    g_mock_api.canvas_text = MockCanvasText;
    g_mock_api.canvas_commit = MockCanvasCommit;
    g_mock_api.file_open = MockFileOpen;
    g_mock_api.file_read = MockFileRead;
    g_mock_api.file_write = MockFileWrite;
    g_mock_api.file_seek = MockFileSeek;
    g_mock_api.file_size = MockFileSize;
    g_mock_api.file_close = MockFileClose;
    g_mock_api.file_truncate = MockFileTruncate;
    g_mock_api.file_remove = MockFileRemove;
    g_mock_api.file_rename = MockFileRename;
    g_mock_api.dir_list = MockDirList;
    g_mock_api.shared_read = MockSharedRead;
    g_mock_api.time_epoch = MockTime;
    g_mock_api.battery_percent = MockBattery;
    g_mock_api.notify = MockNotify;
    g_mock_api.vibrate = MockVibrate;
    g_mock_api.keep_awake = MockKeepAwake;
    g_mock_api.exit = MockExit;
    g_mock_api.setting_get = MockSettingGet;
    g_mock_api.setting_set = MockSettingSet;
    g_mock_api.task_spawn = MockTaskSpawn;
    g_mock_api.task_join = MockTaskJoin;
    g_mock_api.http_request = MockHttp;
    g_mock_api.http_request_ex = MockHttpEx;
    g_mock_api.display_refresh = MockDisplayRefresh;
    g_mock_api.dir_create = MockDirCreate;
    g_mock_api.shared_read_at = MockSharedReadAt;
}

static void mock_reset_launch(void) {
    g_widget_count = 0;
    g_focus_idx = -1;
    g_frame_count = 0;
    g_commit_count = 0;
    g_refresh_count = 0;
    g_last_refresh_mode = 99;
    g_keyboard_visible = false;
    g_last_toast[0] = '\0';
    g_exited = false;
    g_exit_code = -1;
    g_http_calls = 0;
    g_last_url[0] = '\0';
    for (int i = 0; i < MH_MAX; ++i) g_handles[i].used = false;
    mock_build_api();
}
static void mock_reset_all(void) {
    for (int i = 0; i < MF_MAX; ++i) {
        if (g_files[i].present) free(g_files[i].data);
        memset(&g_files[i], 0, sizeof(g_files[i]));
    }
    mock_clear_routes();
    g_now = 1765000000LL;
    g_screen_w = 684;
    g_screen_h = 1172;
    g_short_api = false;
    g_caps_clear = 0;
    g_deny_open = false;
    g_fail_write = false;
    g_fail_rename = false;
    g_fail_remove = false;
    g_removed_count = 0;
    mock_reset_launch();
}
static bool mock_launch(void) {
    mock_reset_launch();
    char *argv[1] = {(char *)&g_mock_api};
    int rc = mos_app_main(1, argv);
    return rc == 0;
}

static MWidget *mock_find_widget(int kind, const char *needle, bool visible_only) {
    for (int i = 0; i < g_widget_count; ++i) {
        MWidget *w = &g_widgets[i];
        if (w->kind != kind) continue;
        if (visible_only && !w->visible) continue;
        if (needle == NULL || strstr(w->text, needle) != NULL) return w;
    }
    return NULL;
}
static bool mock_click_text(const char *needle) {
    MWidget *w = mock_find_widget(MW_BUTTON, needle, true);
    if (w == NULL || !w->enabled || w->cb == NULL) return false;
    w->cb(w, MOS_EVENT_CLICK, NULL, w->ctx);
    return true;
}
static bool mock_type_text(const char *text) {
    MWidget *w = g_focus_idx >= 0 ? &g_widgets[g_focus_idx] : NULL;
    if (w == NULL || w->kind != MW_TEXTAREA) {
        w = mock_find_widget(MW_TEXTAREA, NULL, true);
    }
    if (w == NULL) return false;
    size_t len = strlen(w->input);
    snprintf(w->input + len, sizeof(w->input) - len, "%s", text);
    snprintf(w->text, sizeof(w->text), "%s", w->input);
    return true;
}
static bool mock_input_submit(void) {
    MWidget *w = mock_find_widget(MW_TEXTAREA, NULL, true);
    if (w == NULL || w->cb == NULL) return false;
    w->cb(w, MOS_EVENT_SUBMIT, NULL, w->ctx);
    return true;
}
static bool mock_status_contains(const char *needle) {
    MWidget *w = mock_find_widget(MW_LABEL, needle, true);
    return w != NULL;
}
static bool mock_frame_contains(const char *needle) {
    for (int i = 0; i < g_frame_count; ++i) {
        if (strstr(g_frame_text[i], needle) != NULL) return true;
    }
    return false;
}
static int32_t mock_frame_x(const char *needle) {
    for (int i = 0; i < g_frame_count; ++i) {
        if (strstr(g_frame_text[i], needle) != NULL) return g_frame_x[i];
    }
    return -1;
}

/* ---------------- direct parser tests ---------------- */
static char g_big[500000];

static void test_parser_feed(void) {
    const char *json =
        "{\"kind\":\"Listing\",\"data\":{\"children\":["
        "{\"kind\":\"t3\",\"data\":{\"id\":\"good1\",\"subreddit\":\"news\",\"author\":\"alice\","
        "\"title\":\"Hello \\u00e9\",\"selftext\":\"Line1\\nLine2\",\"created_utc\":1764990000.0,"
        "\"score\":42,\"num_comments\":3,\"is_self\":true}},"
        "{\"kind\":\"t3\",\"data\":{\"id\":\"link1\",\"subreddit\":\"news\",\"title\":\"A link\","
        "\"is_self\":false,\"created_utc\":1764990000,\"selftext\":\"\"}},"
        "{\"kind\":\"t3\",\"data\":{\"id\":\"poll1\",\"subreddit\":\"news\",\"title\":\"A poll\","
        "\"is_self\":true,\"poll_data\":{\"options\":[]},\"created_utc\":1764990000}},"
        "{\"kind\":\"t3\",\"data\":{\"id\":\"good2\",\"subreddit\":\"news\",\"author\":null,"
        "\"title\":\"Second\",\"selftext\":null,\"created_utc\":1764995000,\"score\":null,"
        "\"num_comments\":null,\"is_self\":true}}"
        "]}}";
    lurk_feed_t f;
    memset(&f, 0, sizeof(f));
    bool trunc = false;
    CHECK(lurk_parse_feed_json(json, strlen(json), &f, &trunc), "feed parse normal");
    CHECK(f.count == 2, "feed text-only count 2");
    CHECK(strcmp(f.posts[0].id, "good1") == 0, "feed id");
    CHECK(strcmp(f.posts[0].title, "Hello \xc3\xa9") == 0, "feed unicode title");
    CHECK(strcmp(f.posts[0].body, "Line1\nLine2") == 0, "feed body newline");
    CHECK(f.posts[0].score == 42 && f.posts[0].num_comments == 3, "feed metadata");
    CHECK(strcmp(f.posts[1].id, "good2") == 0, "feed second");
    CHECK(f.posts[1].body[0] == '\0' && f.posts[1].author[0] == '\0', "feed null fields");
    CHECK(!lurk_parse_feed_json("{\"data\":", 8, &f, &trunc), "feed malformed rejected");
    CHECK(!lurk_parse_feed_json("[]", 2, &f, &trunc), "feed wrong root rejected");
}

static void test_parser_thread(void) {
    const char *json =
        "[{\"kind\":\"Listing\",\"data\":{\"children\":[{\"kind\":\"t3\",\"data\":{"
        "\"id\":\"p1\",\"subreddit\":\"news\",\"author\":\"alice\",\"title\":\"Post\","
        "\"selftext\":\"Body\",\"created_utc\":1764990000,\"score\":5,\"num_comments\":3}}]}},"
        "{\"kind\":\"Listing\",\"data\":{\"children\":["
        "{\"kind\":\"t1\",\"data\":{\"id\":\"t1_c1\",\"parent_id\":\"t3_p1\",\"author\":\"bob\","
        "\"body\":\"Top one\",\"created_utc\":1764990100,\"score\":2,"
        "\"replies\":{\"kind\":\"Listing\",\"data\":{\"children\":["
        "{\"kind\":\"t1\",\"data\":{\"id\":\"c2\",\"parent_id\":\"t1_c1\",\"author\":\"carol\","
        "\"body\":\"Reply two\",\"created_utc\":1764990200,\"score\":1,\"replies\":\"\"}}]}}}},"
        "{\"kind\":\"more\",\"data\":{\"count\":5,\"children\":[\"x\"]}},"
        "{\"kind\":\"t1\",\"data\":{\"id\":\"c3\",\"parent_id\":\"t3_p1\",\"author\":\"dan\","
        "\"body\":\"Top two\",\"created_utc\":1764990300,\"score\":0,\"replies\":\"\"}}]}}]";
    lurk_thread_t th;
    memset(&th, 0, sizeof(th));
    const char *prev[1] = {"c1"};
    CHECK(lurk_parse_thread_json(json, strlen(json), "p1", NULL, 0, false, NULL), "thread dry-run valid");
    CHECK(lurk_parse_thread_json(json, strlen(json), "p1", prev, 1, true, &th), "thread parse ok");
    CHECK(strcmp(th.post.id, "p1") == 0 && strcmp(th.post.body, "Body") == 0, "thread post parse");
    CHECK(th.comment_count == 3, "thread comment count");
    CHECK(strcmp(th.comments[0].id, "c1") == 0 && th.comments[0].depth == 1, "comment 1 depth");
    CHECK(strcmp(th.comments[1].id, "c2") == 0 && th.comments[1].depth == 2, "reply depth 2");
    CHECK(strcmp(th.comments[2].id, "c3") == 0 && th.comments[2].depth == 1, "API order top two");
    CHECK((th.comments[0].flags & LURK_COMMENT_NEW) == 0, "existing comment not new");
    CHECK((th.comments[1].flags & LURK_COMMENT_NEW) != 0, "new reply marked new");
    CHECK((th.trunc_flags & LURK_TRUNC_MORE) != 0, "more node sets truncation");
    CHECK(!lurk_parse_thread_json(json, strlen(json), "other", NULL, 0, false, &th), "thread wrong id rejected");
    CHECK(!lurk_parse_thread_json("not json", 8, "p1", NULL, 0, false, &th), "thread malformed rejected");

    /* Cap 200 comments and depth 8. */
    size_t at = 0;
    at += (size_t)snprintf(g_big + at, sizeof(g_big) - at,
        "[{\"kind\":\"Listing\",\"data\":{\"children\":[{\"kind\":\"t3\",\"data\":{"
        "\"id\":\"big\",\"subreddit\":\"news\",\"title\":\"Big\",\"selftext\":\"x\","
        "\"created_utc\":1,\"score\":0,\"num_comments\":201}}]}},"
        "{\"kind\":\"Listing\",\"data\":{\"children\":[");
    for (int i = 0; i < 205; ++i) {
        if (i > 0) at += (size_t)snprintf(g_big + at, sizeof(g_big) - at, ",");
        at += (size_t)snprintf(g_big + at, sizeof(g_big) - at,
            "{\"kind\":\"t1\",\"data\":{\"id\":\"k%d\",\"parent_id\":\"t3_big\",\"author\":\"a\","
            "\"body\":\"b\",\"created_utc\":1,\"score\":1,\"replies\":\"\"}}", i);
    }
    at += (size_t)snprintf(g_big + at, sizeof(g_big) - at, "]}}]");
    memset(&th, 0, sizeof(th));
    CHECK(lurk_parse_thread_json(g_big, at, "big", NULL, 0, false, &th), "205 comments parse");
    CHECK(th.comment_count == LURK_MAX_COMMENTS, "comment cap 200");
    CHECK((th.trunc_flags & LURK_TRUNC_COUNT) != 0, "count truncation flag");

    /* depth chain: 10 nested replies */
    at = 0;
    at += (size_t)snprintf(g_big + at, sizeof(g_big) - at,
        "[{\"kind\":\"Listing\",\"data\":{\"children\":[{\"kind\":\"t3\",\"data\":{"
        "\"id\":\"deep\",\"subreddit\":\"news\",\"title\":\"Deep\",\"selftext\":\"x\","
        "\"created_utc\":1,\"score\":0,\"num_comments\":10}}]}},"
        "{\"kind\":\"Listing\",\"data\":{\"children\":[");
    for (int i = 1; i <= 10; ++i) {
        at += (size_t)snprintf(g_big + at, sizeof(g_big) - at,
            "{\"kind\":\"t1\",\"data\":{\"id\":\"d%d\",\"parent_id\":\"p\",\"author\":\"a\","
            "\"body\":\"deep%d\",\"created_utc\":1,\"score\":0,\"replies\":", i, i);
        if (i < 10) {
            at += (size_t)snprintf(g_big + at, sizeof(g_big) - at,
                "{\"kind\":\"Listing\",\"data\":{\"children\":[");
        } else {
            at += (size_t)snprintf(g_big + at, sizeof(g_big) - at, "\"\"");
        }
    }
    at += (size_t)snprintf(g_big + at, sizeof(g_big) - at, "}}");
    for (int i = 9; i >= 1; --i) {
        at += (size_t)snprintf(g_big + at, sizeof(g_big) - at, "]}}}}");
    }
    at += (size_t)snprintf(g_big + at, sizeof(g_big) - at, "]}}]");
    memset(&th, 0, sizeof(th));
    CHECK(lurk_parse_thread_json(g_big, at, "deep", NULL, 0, false, &th), "deep chain parse");
    CHECK(th.comment_count == LURK_MAX_REPLY_DEPTH, "depth 8 stops storing deeper");
    CHECK((th.trunc_flags & LURK_TRUNC_DEPTH) != 0, "depth truncation flag");
}

/* ---------------- end-to-end app tests ---------------- */
static const char *FEED_NEWS =
    "{\"kind\":\"Listing\",\"data\":{\"children\":["
    "{\"kind\":\"t3\",\"data\":{\"id\":\"p1\",\"subreddit\":\"news\",\"author\":\"alice\","
    "\"title\":\"Post One\",\"selftext\":\"Body one\",\"created_utc\":1764996400,"
    "\"score\":12,\"num_comments\":2,\"is_self\":true}},"
    "{\"kind\":\"t3\",\"data\":{\"id\":\"p2\",\"subreddit\":\"news\",\"author\":\"bob\","
    "\"title\":\"Link post\",\"is_self\":false,\"created_utc\":1764997000}},"
    "{\"kind\":\"t3\",\"data\":{\"id\":\"p3\",\"subreddit\":\"news\",\"author\":\"carol\","
    "\"title\":\"Old post\",\"selftext\":\"old\",\"created_utc\":1764900000,"
    "\"score\":1,\"num_comments\":0,\"is_self\":true}},"
    "{\"kind\":\"t3\",\"data\":{\"id\":\"p4\",\"subreddit\":\"news\",\"author\":\"dan\","
    "\"title\":\"Poll post\",\"selftext\":\"poll\",\"poll_data\":{\"options\":[]},"
    "\"created_utc\":1764997500,\"is_self\":true}},"
    "{\"kind\":\"t3\",\"data\":{\"id\":\"p5\",\"subreddit\":\"news\",\"author\":\"eve\","
    "\"title\":\"Post Five\",\"selftext\":\"Body five\",\"created_utc\":1764999000,"
    "\"score\":7,\"num_comments\":1,\"is_self\":true}},"
    "{\"kind\":\"t3\",\"data\":{\"id\":\"p6\",\"subreddit\":\"news\",\"author\":\"fay\","
    "\"title\":\"Post Six\",\"selftext\":\"Body six\",\"created_utc\":1764999500,"
    "\"score\":3,\"num_comments\":0,\"is_self\":true}}"
    "]}}";

static char g_thread_p1_v1[20000];
static char g_thread_p2[20000];

static void build_long_phrase(char *out, size_t cap, const char *seed, int target_len) {
    size_t at = 0;
    while ((int)at + (int)strlen(seed) + 1 < target_len && at + strlen(seed) + 1 < cap) {
        size_t n = strlen(seed);
        memcpy(out + at, seed, n);
        at += n;
        out[at++] = ' ';
    }
    out[at] = '\0';
}

static void build_thread_fixtures(void) {
    char body1[2450], body2[2450];
    build_long_phrase(body1, sizeof(body1),
        "A quiet text post about reading deliberately on a small e-ink screen with pages and no media.",
        2300);
    build_long_phrase(body2, sizeof(body2),
        "Second text post body keeps scrolling finite and deliberate with many ordinary words and commas.",
        2250);
    snprintf(g_thread_p1_v1, sizeof(g_thread_p1_v1),
        "[{\"kind\":\"Listing\",\"data\":{\"children\":[{\"kind\":\"t3\",\"data\":{"
        "\"id\":\"p1\",\"subreddit\":\"news\",\"author\":\"alice\",\"title\":\"Post One\","
        "\"selftext\":\"%s\",\"created_utc\":1764996400,\"score\":12,\"num_comments\":2}}]}},"
        "{\"kind\":\"Listing\",\"data\":{\"children\":["
        "{\"kind\":\"t1\",\"data\":{\"id\":\"c1\",\"parent_id\":\"t3_p1\",\"author\":\"bob\","
        "\"body\":\"Alpha comment\",\"created_utc\":1764997000,\"score\":4,"
        "\"replies\":{\"kind\":\"Listing\",\"data\":{\"children\":["
        "{\"kind\":\"t1\",\"data\":{\"id\":\"c2\",\"parent_id\":\"t1_c1\",\"author\":\"carol\","
        "\"body\":\"Beta reply\",\"created_utc\":1764997200,\"score\":2,\"replies\":\"\"}}]}}}},"
        "{\"kind\":\"t1\",\"data\":{\"id\":\"c3\",\"parent_id\":\"t3_p1\",\"author\":\"dan\","
        "\"body\":\"Gamma deep\",\"created_utc\":1764997400,\"score\":1,"
        "\"replies\":{\"kind\":\"Listing\",\"data\":{\"children\":["
        "{\"kind\":\"t1\",\"data\":{\"id\":\"c4\",\"parent_id\":\"t1_c3\",\"author\":\"deep\","
        "\"body\":\"Deep reply text\",\"created_utc\":1764997500,\"score\":0,\"replies\":"
        "{\"kind\":\"Listing\",\"data\":{\"children\":["
        "{\"kind\":\"t1\",\"data\":{\"id\":\"c5\",\"parent_id\":\"t1_c4\",\"author\":\"deeper\","
        "\"body\":\"Deeper reply text\",\"created_utc\":1764997600,\"score\":0,\"replies\":"
        "{\"kind\":\"Listing\",\"data\":{\"children\":["
        "{\"kind\":\"t1\",\"data\":{\"id\":\"c6\",\"parent_id\":\"t1_c5\",\"author\":\"deepest\","
        "\"body\":\"Deepest reply text\",\"created_utc\":1764997700,\"score\":0,\"replies\":\"\"}}]}}"
        "}}]}}}}]}}"
        "}},"
        "{\"kind\":\"more\",\"data\":{\"count\":4,\"children\":[\"c9\"]}}"
        "]}}]", body1);
    snprintf(g_thread_p2, sizeof(g_thread_p2),
        "[{\"kind\":\"Listing\",\"data\":{\"children\":[{\"kind\":\"t3\",\"data\":{"
        "\"id\":\"p2\",\"subreddit\":\"news\",\"author\":\"bob\",\"title\":\"Post Two\","
        "\"selftext\":\"%s\",\"created_utc\":1764998000,\"score\":3,\"num_comments\":4}}]}},"
        "{\"kind\":\"Listing\",\"data\":{\"children\":["
        "{\"kind\":\"t1\",\"data\":{\"id\":\"k1\",\"parent_id\":\"t3_p2\",\"author\":\"kim\","
        "\"body\":\"Keep comment one with enough words to wrap over several lines on this narrow e-ink page so that scroll mode has real finite content to move through deliberately without automatic loading. More words follow here to make the comment longer and readable.\","
        "\"created_utc\":1764998100,\"score\":1,\"replies\":\"\"}},"
        "{\"kind\":\"t1\",\"data\":{\"id\":\"k2\",\"parent_id\":\"t3_p2\",\"author\":\"lee\","
        "\"body\":\"Second keep comment also adds several lines of ordinary text so the scroll viewport cannot show the whole snapshot at once and the reader has to press Down deliberately. Extra text keeps it long enough.\","
        "\"created_utc\":1764998200,\"score\":2,\"replies\":\"\"}},"
        "{\"kind\":\"t1\",\"data\":{\"id\":\"k3\",\"parent_id\":\"t3_p2\",\"author\":\"max\","
        "\"body\":\"Third keep comment with more words that wrap across the page width and add height to the finite snapshot so scroll percentage changes when Down is pressed near the bottom of the thread snapshot.\","
        "\"created_utc\":1764998300,\"score\":3,\"replies\":\"\"}},"
        "{\"kind\":\"t1\",\"data\":{\"id\":\"k4\",\"parent_id\":\"t3_p2\",\"author\":\"nia\","
        "\"body\":\"Fourth keep comment ends the cached snapshot with a clear final line for testing mark read keep following behavior and later explicit updates.\","
        "\"created_utc\":1764998400,\"score\":4,\"replies\":\"\"}}"
        "]}}]", body2);
}

static const char *THREAD_P1_V2 =
    "[{\"kind\":\"Listing\",\"data\":{\"children\":[{\"kind\":\"t3\",\"data\":{"
    "\"id\":\"p1\",\"subreddit\":\"news\",\"author\":\"alice\",\"title\":\"Post One\","
    "\"selftext\":\"Updated body text.\",\"created_utc\":1764996400,\"score\":15,\"num_comments\":3}}]}},"
    "{\"kind\":\"Listing\",\"data\":{\"children\":["
    "{\"kind\":\"t1\",\"data\":{\"id\":\"c1\",\"parent_id\":\"t3_p1\",\"author\":\"bob\","
    "\"body\":\"Alpha comment edited\",\"created_utc\":1764997000,\"score\":5,\"replies\":\"\"}},"
    "{\"kind\":\"t1\",\"data\":{\"id\":\"c7\",\"parent_id\":\"t3_p1\",\"author\":\"newbie\","
    "\"body\":\"Brand new take\",\"created_utc\":1764999000,\"score\":1,\"replies\":\"\"}}"
    "]}}]";

static const char *FEED_P2_ONLY =
    "{\"kind\":\"Listing\",\"data\":{\"children\":["
    "{\"kind\":\"t3\",\"data\":{\"id\":\"p2\",\"subreddit\":\"news\",\"author\":\"bob\","
    "\"title\":\"Post Two\",\"selftext\":\"Second body\",\"created_utc\":1764998000,"
    "\"score\":3,\"num_comments\":1,\"is_self\":true}}]}}";

static void add_news_via_ui(void) {
    CHECK(mock_click_text("Settings"), "open settings");
    CHECK(mock_click_text("Add subreddit"), "open add subreddit");
    CHECK(mock_type_text("news"), "type subreddit");
    CHECK(mock_click_text("Add subreddit"), "confirm add subreddit");
}

static void test_app_fresh_and_add(void) {
    mock_reset_all();
    CHECK(mock_launch(), "fresh launch returns 0");
    CHECK(mock_status_contains("Add subreddits in Settings"), "fresh hint");
    CHECK(mock_find_widget(MW_BUTTON, "Close", true) != NULL, "fresh Close button");
    add_news_via_ui();
    CHECK(mock_file_contains("lurk_state.dat", "sub\tnews"), "state saved sub");
    CHECK(mock_find_widget(MW_BUTTON, "r/news", true) != NULL, "settings lists news");
    CHECK(mock_click_text("Back"), "settings back to feed");
    CHECK(mock_find_widget(MW_BUTTON, "Update", true) != NULL, "feed update button");

    /* invalid, duplicate and keyboard submit */
    CHECK(mock_click_text("Settings"), "settings again");
    CHECK(mock_click_text("Add subreddit"), "add again");
    CHECK(mock_type_text("bad/name"), "type invalid");
    CHECK(mock_click_text("Add subreddit"), "reject invalid");
    CHECK(mock_status_contains("Invalid subreddit name"), "invalid message");
    CHECK(mock_click_text("Back"), "back to settings after invalid");
    CHECK(mock_click_text("Add subreddit"), "add duplicate");
    CHECK(mock_type_text("news"), "type duplicate");
    CHECK(mock_input_submit(), "submit via keyboard event");
    CHECK(mock_status_contains("already added"), "duplicate message");
    CHECK(mock_click_text("Back"), "back to settings after duplicate");

    /* relaunch keeps subscription */
    CHECK(mock_launch(), "relaunch 1");
    CHECK(mock_click_text("Settings"), "relaunch settings");
    CHECK(mock_find_widget(MW_BUTTON, "r/news", true) != NULL, "subscription persisted");
}

static void test_app_feed_update_and_source(void) {
    mock_reset_all();
    mock_set_route("/r/news/new.json", FEED_NEWS, 200, MOS_OK);
    CHECK(mock_launch(), "launch update test");
    add_news_via_ui();
    CHECK(mock_click_text("Back"), "back feed");
    int before_calls = g_http_calls;
    CHECK(mock_click_text("Update"), "update feed");
    CHECK(g_http_calls == before_calls + 1, "one feed fetch");
    CHECK(strstr(g_last_url, "https://www.reddit.com/r/news/new.json?limit=25&raw_json=1") != NULL,
          "feed URL and no login query");
    CHECK(g_last_method[0] == 'G', "GET method");
    CHECK(mock_status_contains("Feed updated"), "feed updated status");
    CHECK(mock_file_has("lurk_feed.dat"), "feed cache saved");
    CHECK(mock_file_contains("lurk_feed.dat", "p1") && mock_file_contains("lurk_feed.dat", "p6"),
          "text posts cached");
    CHECK(!mock_file_contains("lurk_feed.dat", "Link post") &&
          !mock_file_contains("lurk_feed.dat", "Poll post") &&
          !mock_file_contains("lurk_feed.dat", "Old post"), "non-text/poll/old filtered");
    CHECK(mock_find_widget(MW_BUTTON, "Post Six", true) != NULL &&
          mock_find_widget(MW_BUTTON, "Post One", true) != NULL, "feed rows show unread");
    CHECK(mock_find_widget(MW_BUTTON, "Post Five", true) != NULL, "newest text row visible");

    /* offline update keeps cache */
    g_mock_api.caps &= ~MOS_CAP_NET;
    CHECK(mock_click_text("Update"), "offline update click");
    CHECK(mock_status_contains("Offline"), "offline message");
    CHECK(mock_find_widget(MW_BUTTON, "Post Six", true) != NULL, "cache kept offline");
    g_mock_api.caps |= MOS_CAP_NET;

    /* rate limit keeps cache and reports */
    mock_set_route("/r/news/new.json", "", 429, MOS_OK);
    CHECK(mock_click_text("Update"), "rate limit click");
    CHECK(mock_status_contains("rate limited") && mock_status_contains("cache kept"),
          "rate limit message");
    CHECK(mock_find_widget(MW_BUTTON, "Post Six", true) != NULL, "cache kept rate limit");

    /* partial parse failure preserves cache */
    mock_set_route("/r/news/new.json", "not json", 200, MOS_OK);
    CHECK(mock_click_text("Update"), "bad response click");
    CHECK(mock_status_contains("unexpected response"), "bad response message");
    CHECK(mock_find_widget(MW_BUTTON, "Post Six", true) != NULL, "cache kept bad response");

    /* custom JSON source URL + validation */
    CHECK(mock_click_text("Settings"), "settings for source");
    CHECK(mock_click_text("JSON source"), "open source screen");
    MWidget *inp = mock_find_widget(MW_TEXTAREA, NULL, true);
    CHECK(inp != NULL, "source text input");
    if (inp != NULL) snprintf(inp->input, sizeof(inp->input), "http://insecure.example");
    CHECK(mock_click_text("Save URL"), "reject insecure source");
    CHECK(mock_status_contains("https://"), "source validation message");
    if (inp != NULL) snprintf(inp->input, sizeof(inp->input), "https://helper.local/base/");
    CHECK(mock_click_text("Save URL"), "save custom source");
    CHECK(mock_status_contains("JSON source saved"), "source saved message");
    CHECK(mock_file_contains("lurk_state.dat", "https://helper.local/base"), "source persisted");
    mock_set_route("helper.local/base/r/news/new.json", FEED_NEWS, 200, MOS_OK);
    CHECK(mock_click_text("Back"), "back feed from settings");
    CHECK(mock_click_text("Update"), "update via custom source");
    CHECK(strstr(g_last_url, "https://helper.local/base/r/news/new.json") != NULL,
          "custom source URL used");
}

static void test_app_thread_pages_update_mark(void) {
    mock_reset_all();
    mock_set_route("/r/news/new.json", FEED_NEWS, 200, MOS_OK);
    mock_set_route("/comments/p1.json", g_thread_p1_v1, 200, MOS_OK);
    CHECK(mock_launch(), "launch thread test");
    add_news_via_ui();
    CHECK(mock_click_text("Back"), "back feed");
    CHECK(mock_click_text("Update"), "feed update");
    int calls = g_http_calls;
    CHECK(mock_click_text("Post One"), "open p1");
    CHECK(g_http_calls == calls + 1, "first open fetches thread");
    CHECK(strstr(g_last_url, "/comments/p1.json?limit=200&depth=8&raw_json=1") != NULL,
          "thread URL caps");
    CHECK(mock_file_has("lurk_t_p1.dat"), "thread snapshot cached");
    CHECK(mock_frame_contains("Post One"), "thread title rendered");
    CHECK(mock_frame_contains("Alpha comment"), "comment rendered");
    CHECK(mock_frame_contains("Beta reply"), "nested reply rendered");
    CHECK(mock_frame_contains("Pages"), "Pages mode default");
    CHECK(mock_find_widget(MW_BUTTON, "Mark read", true) != NULL, "mark read available");

    /* cached second open does not fetch */
    calls = g_http_calls;
    CHECK(mock_click_text("Back"), "back from thread");
    CHECK(mock_click_text("Post One"), "reopen p1");
    CHECK(g_http_calls == calls, "cached open does not auto fetch");
    CHECK(mock_status_contains("Cached snapshot"), "cached snapshot status");

    /* Next page finite; later comments and truncation note are on page 2 */
    int commits = g_commit_count;
    CHECK(mock_click_text("Next"), "thread next page");
    CHECK(g_commit_count == commits + 1, "one canvas commit per page turn");
    CHECK(mock_find_widget(MW_LABEL, "Page 2 of", true) != NULL, "page indicator advances");
    CHECK(mock_frame_contains("Deepest reply text"), "deep comment rendered on page 2");
    CHECK(mock_frame_contains("Note:"), "truncation note rendered");
    int32_t max_x = mock_frame_x("Deepest");
    CHECK(max_x >= 0 && max_x <= 60, "visual indent capped at depth 4");

    /* explicit Update with changed thread marks new and keeps anchor */
    mock_set_route("/comments/p1.json", THREAD_P1_V2, 200, MOS_OK);
    calls = g_http_calls;
    CHECK(mock_click_text("Update"), "explicit thread update");
    CHECK(g_http_calls == calls + 1, "update fetches once");
    CHECK(mock_status_contains("Updated - 1 new comment"), "new comment message");
    CHECK(mock_frame_contains("Brand new take"), "new comment displayed");
    CHECK(mock_frame_contains("NEW"), "new comment flagged");
    CHECK(!mock_frame_contains("Beta reply"), "removed comment disappears");
    CHECK(mock_file_contains("lurk_t_p1.dat", "Brand new take"), "updated snapshot saved");
    CHECK(mock_file_contains("lurk_t_p1.dat", "\t1\t1\t1\tBrand new take"), "new flag persisted");

    /* Update failure preserves snapshot */
    mock_set_route("/comments/p1.json", "", 500, MOS_OK);
    CHECK(mock_click_text("Update"), "thread update failure");
    CHECK(mock_status_contains("server refused") || mock_status_contains("cache kept"),
          "update error message");
    CHECK(mock_file_contains("lurk_t_p1.dat", "Brand new take"), "snapshot kept after failure");

    /* Mark read default Delete */
    CHECK(mock_click_text("Mark read"), "open mark read confirm");
    CHECK(mock_find_widget(MW_BUTTON, "Delete and move on (default)", true) != NULL,
          "delete default offered");
    CHECK(mock_find_widget(MW_BUTTON, "Keep following", true) != NULL, "keep override offered");
    CHECK(mock_click_text("Delete and move on"), "delete mark read");
    CHECK(mock_file_contains("lurk_state.dat", "dismissed\tp1"), "dismissed id saved");
    CHECK(!mock_file_has("lurk_t_p1.dat"), "snapshot removed on delete");
    CHECK(mock_find_widget(MW_BUTTON, "Post One", true) == NULL, "dismissed post leaves feed");

    /* relaunch: dismissed persists and feed refresh does not bring it back */
    CHECK(mock_launch(), "relaunch after delete");
    mock_set_route("/r/news/new.json", FEED_NEWS, 200, MOS_OK);
    CHECK(mock_click_text("Update"), "feed refresh after delete");
    CHECK(mock_find_widget(MW_BUTTON, "Post One", true) == NULL, "dismissed stays hidden");

    /* per-post Keep override and Kept list */
    mock_set_route("/r/news/new.json", FEED_P2_ONLY, 200, MOS_OK);
    mock_set_route("/comments/p2.json", g_thread_p2, 200, MOS_OK);
    CHECK(mock_click_text("Update"), "feed returns p2");
    CHECK(mock_click_text("Post Two"), "open p2");
    CHECK(mock_frame_contains("Keep comment"), "p2 comment loaded");
    CHECK(mock_click_text("Mark read"), "mark read p2");
    CHECK(mock_click_text("Keep following"), "keep override");
    CHECK(mock_file_contains("lurk_state.dat", "kept\tp2"), "kept entry saved");
    CHECK(mock_file_has("lurk_t_p2.dat"), "kept snapshot retained");
    CHECK(mock_find_widget(MW_BUTTON, "Post Two", true) == NULL, "kept post leaves unread feed");
    CHECK(mock_click_text("Kept"), "open kept list");
    CHECK(mock_find_widget(MW_BUTTON, "Post Two", true) != NULL, "kept list row");
    g_mock_api.caps &= ~MOS_CAP_NET;
    CHECK(mock_click_text("Post Two"), "open kept cached");
    CHECK(mock_frame_contains("Keep comment"), "kept cached snapshot shown offline");
    CHECK(mock_click_text("Update"), "kept update offline");
    CHECK(mock_status_contains("Offline") && mock_status_contains("cached snapshot kept"),
          "kept offline update keeps cache");
    CHECK(mock_frame_contains("Keep comment"), "kept snapshot still shown");
    CHECK(mock_click_text("Mark read"), "remove kept");
    CHECK(mock_click_text("Delete and move on"), "delete kept");
    CHECK(!mock_file_has("lurk_t_p2.dat"), "kept delete removes snapshot");
    CHECK(mock_file_contains("lurk_state.dat", "dismissed\tp2"), "kept delete dismisses");
    g_mock_api.caps |= MOS_CAP_NET;
}

static void test_app_modes_and_input_flow(void) {
    mock_reset_all();
    mock_set_route("/r/news/new.json", FEED_P2_ONLY, 200, MOS_OK);
    mock_set_route("/comments/p2.json", g_thread_p2, 200, MOS_OK);
    CHECK(mock_launch(), "launch mode test");
    add_news_via_ui();
    CHECK(mock_click_text("Back"), "back");
    CHECK(mock_click_text("Update"), "update");
    /* default after-read toggle */
    CHECK(mock_click_text("Settings"), "settings");
    CHECK(mock_click_text("After read default"), "toggle after read");
    CHECK(mock_find_widget(MW_BUTTON, "After read default: Keep following", true) != NULL,
          "after default now keep");
    CHECK(mock_click_text("Reading mode: Pages"), "toggle reading mode");
    CHECK(mock_find_widget(MW_BUTTON, "Reading mode: Scroll", true) != NULL, "mode now scroll");
    CHECK(mock_file_contains("lurk_state.dat", "mode\t1"), "mode persisted");
    /* per-sub overrides */
    CHECK(mock_click_text("r/news"), "open sub editor");
    CHECK(mock_click_text("Age window"), "cycle sub age");
    CHECK(mock_click_text("Post cap"), "cycle sub cap");
    CHECK(mock_click_text("Back"), "back to settings");
    CHECK(mock_click_text("Back"), "back to feed");
    /* open thread in scroll mode; Up/Down finite and bottom labels */
    CHECK(mock_click_text("Post Two"), "open in scroll");
    CHECK(mock_find_widget(MW_BUTTON, "Down", true) != NULL, "scroll Down label");
    CHECK(mock_find_widget(MW_BUTTON, "Up", true) != NULL, "scroll Up label");
    int commits = g_commit_count;
    CHECK(mock_click_text("Down"), "scroll down");
    bool moved = g_commit_count == commits + 1;
    CHECK(moved, "scroll redraws once");
    CHECK(mock_click_text("Mark read"), "mark read with keep default");
    CHECK(mock_find_widget(MW_BUTTON, "Keep following (default)", true) != NULL,
          "keep marked as default");
    CHECK(mock_find_widget(MW_BUTTON, "Delete and move on", true) != NULL,
          "delete override still offered");
    CHECK(mock_click_text("Back"), "back to thread from confirm");
    CHECK(mock_click_text("Back"), "back to feed from thread");
    CHECK(mock_click_text("Close"), "close app");
    CHECK(g_exited && g_exit_code == 0, "exit called with 0");
}

static void test_storage_failures(void) {
    /* valid state first */
    mock_reset_all();
    mock_set_file("lurk_state.dat",
        "LURKSTATE\t1\nmode\t0\nafter\t0\nage\t86400\ncap\t25\ninterval\t0\n"
        "source\thttps://www.reddit.com\nsub\tnews\t0\t0\nEND\n");
    CHECK(mock_launch(), "launch valid state");
    CHECK(mock_status_contains("No unread posts"), "launch state loaded");
    const char *old_state = mock_file_text("lurk_state.dat");
    char old_copy[2048];
    snprintf(old_copy, sizeof(old_copy), "%s", old_state != NULL ? old_state : "");

    /* rename failure must preserve old save and not remove final */
    g_fail_rename = true;
    g_removed_count = 0;
    CHECK(mock_launch(), "relaunch with rename fail");
    CHECK(mock_click_text("Settings"), "settings rename fail");
    CHECK(mock_click_text("Add subreddit"), "add view rename fail");
    CHECK(mock_type_text("books"), "type books");
    CHECK(mock_click_text("Add subreddit"), "attempt save");
    CHECK(mock_status_contains("save failed"), "save failure reported");
    CHECK(mock_file_text("lurk_state.dat") != NULL &&
          strcmp(mock_file_text("lurk_state.dat"), old_copy) == 0,
          "old state preserved on rename failure");
    bool removed_state = false;
    for (int i = 0; i < g_removed_count; ++i) {
        if (strcmp(g_removed_names[i], "lurk_state.dat") == 0) removed_state = true;
    }
    CHECK(!removed_state, "existing save never removed for rename");
    g_fail_rename = false;

    /* write failure preserves old save */
    g_fail_write = true;
    CHECK(mock_launch(), "relaunch write fail");
    CHECK(mock_click_text("Settings"), "settings write fail");
    CHECK(mock_click_text("Add subreddit"), "add write fail");
    CHECK(mock_type_text("books"), "type books write fail");
    CHECK(mock_click_text("Add subreddit"), "save write fail");
    CHECK(mock_status_contains("save failed"), "write failure reported");
    CHECK(mock_file_text("lurk_state.dat") != NULL &&
          strcmp(mock_file_text("lurk_state.dat"), old_copy) == 0,
          "old state preserved on write failure");
    g_fail_write = false;

    /* corrupt state starts defaults, preserves file until next save */
    mock_set_file("lurk_state.dat", "garbage without header");
    CHECK(mock_launch(), "launch corrupt state");
    CHECK(mock_status_contains("unreadable"), "corrupt state message");
    CHECK(mock_file_contains("lurk_state.dat", "garbage"), "corrupt state file preserved");
    add_news_via_ui();
    CHECK(mock_file_contains("lurk_state.dat", "LURKSTATE\t1"), "next save replaces corrupt state");

    /* corrupt feed ignored; offline keeps it */
    mock_set_file("lurk_feed.dat", "bad feed");
    CHECK(mock_launch(), "launch corrupt feed");
    CHECK(mock_status_contains("Feed cache unreadable"), "corrupt feed message");
    CHECK(mock_file_contains("lurk_feed.dat", "bad feed"), "corrupt feed preserved");

    /* missing storage capability stays in-memory and usable */
    mock_reset_all();
    g_caps_clear = MOS_CAP_STORAGE;
    CHECK(mock_launch(), "launch no storage");
    CHECK(mock_status_contains("Storage unavailable"), "no storage message");
    add_news_via_ui();
    CHECK(mock_find_widget(MW_BUTTON, "r/news", true) != NULL, "session sub added without storage");
    CHECK(!mock_file_has("lurk_state.dat"), "no file write without storage");

    /* denied open: pointers present, every open fails */
    mock_reset_all();
    g_deny_open = true;
    CHECK(mock_launch(), "launch denied open");
    CHECK(mock_status_contains("Add subreddits in Settings"), "denied open defaults");
    add_news_via_ui();
    CHECK(mock_find_widget(MW_BUTTON, "r/news", true) != NULL, "denied open session works");
    CHECK(mock_status_contains("save failed"), "denied save failure reported");
    g_deny_open = false;

    /* optional display_refresh absent (shorter API table) */
    mock_reset_all();
    g_short_api = true;
    CHECK(mock_launch(), "launch without refresh field");
    CHECK(g_refresh_count == 0, "no optional refresh call when absent");

    /* http_request_ex absent falls back to http_request */
    mock_reset_all();
    mock_set_route("/r/news/new.json", FEED_P2_ONLY, 200, MOS_OK);
    CHECK(mock_launch(), "launch fallback http");
    g_mock_api.http_request_ex = NULL;
    add_news_via_ui();
    CHECK(mock_click_text("Back"), "back");
    CHECK(mock_click_text("Update"), "update fallback http");
    CHECK(mock_status_contains("Feed updated"), "fallback http works");
}

int main(void) {
    char formatted[32];
    lr_builder_t b;
    int64_t value;
    lr_b_init(&b, formatted, sizeof(formatted));
    lr_b_int(&b, INT64_MIN);
    CHECK(strcmp(formatted, "-9223372036854775808") == 0, "format minimum timestamp");
    CHECK(lurk_parse_i64(formatted, &value) && value == INT64_MIN, "parse minimum timestamp");
    CHECK(!lurk_parse_i64("9223372036854775808", &value), "reject timestamp overflow");
    CHECK(lr_div_small(INT64_MAX, 86400, NULL) == INT64_MAX / 86400, "long duration");
    build_thread_fixtures();
    test_parser_feed();
    test_parser_thread();
    test_app_fresh_and_add();
    test_app_feed_update_and_source();
    test_app_thread_pages_update_mark();
    test_app_modes_and_input_flow();
    test_storage_failures();
    printf("lurk_suite: %s (%d checks, %d failures)\n",
           g_failures == 0 ? "PASS" : "FAIL", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
