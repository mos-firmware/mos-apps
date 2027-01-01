/*
 * host_drive.c — scripted host test for the Dictionary app (not shipped).
 *
 *   gcc -Wall -Wextra -I mos/sdk/include -I apps/dictionary \
 *       apps/dictionary/app.c apps/dictionary/dict_util.c \
 *       apps/dictionary/dict_json.c apps/dictionary/dict_parse.c \
 *       apps/dictionary/dict_net.c apps/dictionary/dict_store.c \
 *       apps/dictionary/test/host_drive.c -o dictionary_test && ./dictionary_test
 *
 * The harness models the parts of the ABI the app uses: widgets, text areas,
 * lists with row indexes, display_refresh, settings, an in-memory file system
 * and a mock Free Dictionary API (found / 404 / 429 / 500 / offline /
 * truncated). It is deliberately separate from mos/sdk/host/mos_host.c so the app
 * can also be checked against the stock, storage-less harness.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "dict_mosdict.h"
#include "mos_api.h"

typedef struct {
    int id;
    char kind[16];
    char text[600];
    mos_rect_t rect;
    mos_event_cb cb;
    void* ctx;
    bool live;
} W;

#define MAX_WIDGETS 4096
static W g_w[MAX_WIDGETS];
static int g_wn;
static int g_failures;

/* rows of the most recently created list */
static char g_rows[512][512];
static int g_row_count;

/* last HTTP request */
static char g_req_url[512];
static char g_req_headers[512];
static int g_http_count;

/* mock network mode */
static bool g_force_offline;
static bool g_force_unsupported;

/* display refreshes */
static int g_refresh_count;
static int g_refresh_partial;
static uint32_t g_last_refresh;

/* shared SD dictionary (the mock of metalio/e-ink/shared/dictionary/) */
static char* g_shared;
static int g_shared_len;

/* settings (unused by the app, kept for the ABI shape) */
static char g_set_keys[16][40];
static char g_set_vals[16][200];
static int g_set_count;

static int g_dialog_answer = 1;

/* ------------------------------------------------------------------ widgets */

static W* NewWidget(const char* kind, mos_rect_t r, const char* text, mos_event_cb cb, void* ctx) {
    W* w;
    if (g_wn >= MAX_WIDGETS) {
        return NULL;
    }
    w = &g_w[g_wn];
    memset(w, 0, sizeof(*w));
    w->id = g_wn++;
    snprintf(w->kind, sizeof(w->kind), "%s", kind);
    snprintf(w->text, sizeof(w->text), "%s", text != NULL ? text : "");
    w->rect = r;
    w->cb = cb;
    w->ctx = ctx;
    w->live = true;
    return w;
}

static void* M_Root(void* h) {
    (void)h;
    return (void*)0x1000;
}
static void* M_RootNull(void* h) {
    (void)h;
    return NULL;
}
static void* M_Label(void* h, void* p, mos_rect_t r, const char* t) {
    (void)h;
    (void)p;
    return NewWidget("label", r, t, NULL, NULL);
}
static void* M_Button(void* h, void* p, mos_rect_t r, const char* t, mos_event_cb cb, void* c) {
    (void)h;
    (void)p;
    return NewWidget("button", r, t, cb, c);
}
static void* M_Area(void* h, void* p, mos_rect_t r, const char* t, uint32_t max, mos_event_cb cb,
                    void* c) {
    (void)h;
    (void)p;
    (void)max;
    return NewWidget("text_area", r, t, cb, c);
}
static int g_area_ex_calls;
static void* M_AreaEx(void* h, void* p, mos_rect_t r, const char* t, uint32_t max,
                      uint32_t flags, mos_event_cb cb, void* c) {
    (void)h;
    (void)p;
    (void)max;
    (void)flags;
    ++g_area_ex_calls;
    return NewWidget("text_area", r, t, cb, c);
}
static void* M_List(void* h, void* p, mos_rect_t r, mos_event_cb cb, void* c) {
    (void)h;
    (void)p;
    g_row_count = 0;
    return NewWidget("list", r, "", cb, c);
}
static int32_t M_Row(void* h, void* list, const char* text) {
    (void)h;
    (void)list;
    if (g_row_count < 512) {
        snprintf(g_rows[g_row_count++], sizeof(g_rows[0]), "%s", text != NULL ? text : "");
    }
    return 0;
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
    (void)r;
    (void)cb;
    (void)c;
    return NULL;
}
static void M_SetText(void* h, void* w, const char* t) {
    (void)h;
    if (w != NULL) {
        snprintf(((W*)w)->text, sizeof(((W*)w)->text), "%s", t != NULL ? t : "");
    }
}
static const char* M_GetText(void* h, void* w) {
    (void)h;
    return w != NULL ? ((W*)w)->text : "";
}
static void M_SetStyle(void* h, void* w, const mos_style_t* s) {
    (void)h;
    (void)w;
    (void)s;
}
static void M_SetEnabled(void* h, void* w, bool e) {
    (void)h;
    (void)w;
    (void)e;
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
static int g_focus_calls;
static int g_keyboard_calls;
static bool g_keyboard_showing;
static int g_destroy_calls;

static void M_Destroy(void* h, void* w) {
    (void)h;
    ++g_destroy_calls;
    if (w != NULL) {
        ((W*)w)->live = false;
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
static void M_Insert(void* h, void* w, int32_t o, const char* t) {
    (void)h;
    (void)w;
    (void)o;
    (void)t;
}
static void M_Replace(void* h, void* w, int32_t a, int32_t b, const char* t) {
    (void)h;
    (void)w;
    (void)a;
    (void)b;
    (void)t;
}
static void M_Focus(void* h, void* w) {
    (void)h;
    ++g_focus_calls;
    (void)w;
}
static void M_Keyboard(void* h, void* w, bool s) {
    (void)h;
    ++g_keyboard_calls;
    g_keyboard_showing = s;
    (void)w;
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
    if (cb != NULL) {
        int answer = g_dialog_answer;
        cb(NULL, MOS_EVENT_SUBMIT, &answer, c);
    }
}
static void M_Toast(void* h, const char* t) {
    (void)h;
    (void)t;
}
static const void* M_Font(void* h, const char* n, int32_t s) {
    (void)h;
    (void)n;
    (void)s;
    return (void*)1;
}
static void M_FontFree(void* h, const void* f) {
    (void)h;
    (void)f;
}
static void M_Measure(void* h, const void* f, const char* t, int32_t mw, int32_t* w, int32_t* hh) {
    (void)h;
    (void)f;
    if (w != NULL) {
        *w = (int32_t)strlen(t) * 13;
    }
    if (hh != NULL) {
        *hh = 32;
    }
    if (mw > 0 && w != NULL && *w > mw) {
        *w = mw;
    }
}

/* A real word-wrap: char width 13 px, break at the last space. Offsets are
 * byte positions and are what AddWrapped consumes. */
static int32_t M_Wrap(void* h, const void* f, const char* text, int32_t width, int32_t* off,
                      int32_t max) {
    int len;
    int per;
    int start = 0;
    int lines = 0;
    (void)h;
    (void)f;
    if (text == NULL) {
        return 0;
    }
    len = (int)strlen(text);
    per = (int)(width / 13);
    if (per < 4) {
        per = 4;
    }
    while (start < len && (max <= 0 || lines < max)) {
        int end = start + per;
        if (off != NULL) {
            off[lines] = start;
        }
        if (end >= len) {
            ++lines;
            break;
        }
        {
            int cut = end;
            while (cut > start && text[cut] != ' ') {
                --cut;
            }
            end = (cut > start) ? cut + 1 : start + per;
        }
        ++lines;
        start = end;
        while (start < len && text[start] == ' ') {
            ++start;
        }
    }
    return lines;
}

static void M_CClear(void* h, void* c, uint8_t l) {
    (void)h;
    (void)c;
    (void)l;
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
}
static void M_CRect(void* h, void* c, mos_rect_t r, uint8_t l, int32_t t, bool f) {
    (void)h;
    (void)c;
    (void)r;
    (void)l;
    (void)t;
    (void)f;
}
static void M_CText(void* h, void* c, const void* f, int32_t x, int32_t y, const char* t, uint8_t l) {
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
}

/* --------------------------------------------------------------- in-memory fs */

#define MAX_FILES 256

typedef struct {
    char name[128];
    char* data;
    int len;
    int cap;
} MockFile;

typedef struct {
    MockFile* file;
    int pos;
} MockHandle;

static MockFile g_files[MAX_FILES];
static int g_file_count;

static MockFile* FindFile(const char* name) {
    int i;
    for (i = 0; i < g_file_count; ++i) {
        if (strcmp(g_files[i].name, name) == 0) {
            return &g_files[i];
        }
    }
    return NULL;
}

static MockFile* TouchFile(const char* name) {
    MockFile* f = FindFile(name);
    if (f != NULL) {
        return f;
    }
    if (g_file_count >= MAX_FILES) {
        return NULL;
    }
    f = &g_files[g_file_count++];
    memset(f, 0, sizeof(*f));
    snprintf(f->name, sizeof(f->name), "%s", name);
    return f;
}

static void* M_FOpen(void* h, const char* p, uint32_t flags) {
    MockFile* f;
    MockHandle* handle;
    bool wants_write = (flags & (MOS_FILE_WRITE | MOS_FILE_CREATE | MOS_FILE_TRUNCATE)) != 0;
    (void)h;
    if (p == NULL) {
        return NULL;
    }
    f = FindFile(p);
    if (f == NULL) {
        if (!wants_write) {
            return NULL;
        }
        f = TouchFile(p);
        if (f == NULL) {
            return NULL;
        }
    }
    if ((flags & MOS_FILE_TRUNCATE) != 0) {
        f->len = 0;
        if (f->data != NULL) {
            f->data[0] = '\0';
        }
    }
    handle = (MockHandle*)malloc(sizeof(*handle));
    if (handle == NULL) {
        return NULL;
    }
    handle->file = f;
    handle->pos = ((flags & (MOS_FILE_APPEND | MOS_FILE_TRUNCATE)) != 0) ? f->len : 0;
    return handle;
}
static int32_t M_FRead(void* h, void* fp, void* b, uint32_t n) {
    MockHandle* hd = (MockHandle*)fp;
    int avail;
    (void)h;
    if (hd == NULL || b == NULL) {
        return -1;
    }
    avail = hd->file->len - hd->pos;
    if (avail < 0) {
        avail = 0;
    }
    if ((uint32_t)avail > n) {
        avail = (int)n;
    }
    if (avail > 0) {
        memcpy(b, hd->file->data + hd->pos, (size_t)avail);
        hd->pos += avail;
    }
    return avail;
}
static int32_t M_FWrite(void* h, void* fp, const void* b, uint32_t n) {
    MockHandle* hd = (MockHandle*)fp;
    int need;
    (void)h;
    if (hd == NULL || b == NULL) {
        return -1;
    }
    need = hd->pos + (int)n + 1;
    if (need > hd->file->cap) {
        int cap = hd->file->cap ? hd->file->cap : 256;
        char* grown;
        while (cap < need) {
            cap *= 2;
        }
        grown = (char*)realloc(hd->file->data, (size_t)cap);
        if (grown == NULL) {
            return -1;
        }
        hd->file->data = grown;
        hd->file->cap = cap;
    }
    memcpy(hd->file->data + hd->pos, b, n);
    hd->pos += (int)n;
    if (hd->pos > hd->file->len) {
        hd->file->len = hd->pos;
    }
    hd->file->data[hd->file->len] = '\0';
    return (int32_t)n;
}
static int32_t M_FSeek(void* h, void* fp, int64_t o, int w) {
    MockHandle* hd = (MockHandle*)fp;
    int64_t pos;
    (void)h;
    if (hd == NULL) {
        return -1;
    }
    if (w == 0) {
        pos = o;
    } else if (w == 1) {
        pos = hd->pos + o;
    } else {
        pos = hd->file->len + o;
    }
    if (pos < 0) {
        pos = 0;
    }
    hd->pos = (int)pos;
    return (int32_t)pos; /* the runtime returns the new position, not 0 */
}
static int64_t M_FSize(void* h, void* fp) {
    (void)h;
    return fp != NULL ? ((MockHandle*)fp)->file->len : 0;
}
static void M_FClose(void* h, void* fp) {
    (void)h;
    free(fp);
}
static mos_result_t M_FTrunc(void* h, const char* p, int64_t size) {
    MockFile* f = FindFile(p);
    (void)h;
    if (f == NULL) {
        return MOS_ERR_IO;
    }
    if (size < 0) {
        return MOS_ERR_INVALID;
    }
    f->len = (int)size;
    if (f->data != NULL) {
        f->data[f->len] = '\0';
    }
    return MOS_OK;
}
static mos_result_t M_FRemove(void* h, const char* p) {
    MockFile* f = FindFile(p);
    (void)h;
    if (f == NULL) {
        return MOS_OK;
    }
    free(f->data);
    *f = g_files[--g_file_count];
    memset(&g_files[g_file_count], 0, sizeof(g_files[g_file_count]));
    return MOS_OK;
}
static mos_result_t M_FRename(void* h, const char* a, const char* b) {
    MockFile* f = FindFile(a);
    (void)h;
    if (f == NULL) {
        return MOS_ERR_IO;
    }
    if (FindFile(b) != NULL) {
        M_FRemove(h, b);
    }
    snprintf(f->name, sizeof(f->name), "%s", b);
    return MOS_OK;
}
static int32_t M_Dir(void* h, const char* p, void* o, uint32_t n) {
    (void)h;
    (void)p;
    (void)o;
    (void)n;
    return 0;
}
static mos_result_t M_Shared(void* h, const char* p, void* b, uint32_t n, uint32_t* r) {
    (void)h;
    (void)p;
    (void)b;
    (void)n;
    if (r != NULL) {
        *r = 0;
    }
    return MOS_OK;
}

static int64_t M_Time(void* h) {
    (void)h;
    return 1765000000; /* 2025-12-06 UTC: word-of-day index 16 = solitude */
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

static int SetIndex(const char* key) {
    int i;
    for (i = 0; i < g_set_count; ++i) {
        if (strcmp(g_set_keys[i], key) == 0) {
            return i;
        }
    }
    return -1;
}
static bool M_SettingGet(void* h, const char* k, char* out, uint32_t n) {
    int i = SetIndex(k);
    (void)h;
    if (i < 0) {
        if (n > 0) {
            out[0] = '\0';
        }
        return false;
    }
    snprintf(out, n, "%s", g_set_vals[i]);
    return true;
}
static bool M_SettingSet(void* h, const char* k, const char* v) {
    int i = SetIndex(k);
    (void)h;
    if (i < 0) {
        if (g_set_count >= 16) {
            return false;
        }
        i = g_set_count++;
        snprintf(g_set_keys[i], sizeof(g_set_keys[i]), "%s", k);
    }
    snprintf(g_set_vals[i], sizeof(g_set_vals[i]), "%s", v != NULL ? v : "");
    return true;
}

static void* M_TaskSpawn(void* h, void (*fn)(void*), void* a, const char* n, uint32_t s, int32_t p) {
    (void)h;
    (void)fn;
    (void)a;
    (void)n;
    (void)s;
    (void)p;
    return NULL;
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

/* ---------------------------------------------------------------- mock API */

static void Deliver(const char* body, void (*cb)(void*, const uint8_t*, uint32_t), void* ctx) {
    size_t len = strlen(body);
    size_t at = 0;
    if (cb == NULL) {
        return;
    }
    while (at < len) {
        size_t n = len - at;
        if (n > 13) {
            n = 13;
        }
        cb(ctx, (const uint8_t*)body + at, (uint32_t)n);
        at += n;
    }
}

static void MakeJson(const char* word, char* out, size_t cap) {
    if (strcmp(word, "hello") == 0) {
        snprintf(out, cap,
                 "[{\"word\":\"hello\",\"phonetic\":\"həˈləʊ\",\"phonetics\":[{\"text\":\"həˈləʊ\","
                 "\"audio\":\"https://example.invalid/hello.mp3\"}],"
                 "\"meanings\":[{\"partOfSpeech\":\"noun\",\"definitions\":["
                 "{\"definition\":\"A greeting said when meeting someone.\",\"example\":\"She said hello.\"},"
                 "{\"definition\":\"An utterance of \\\"hello\\\".\",\"example\":\"A chorus of hellos.\"}]},"
                 "{\"partOfSpeech\":\"verb\",\"definitions\":["
                 "{\"definition\":\"To greet with the word hello.\",\"example\":\"He helloed the crowd.\"}]}]},"
                 "{\"word\":\"hello\",\"phonetic\":\"hɛˈloʊ\",\"meanings\":[{\"partOfSpeech\":"
                 "\"interjection\",\"definitions\":[{\"definition\":\"A call for attention.\","
                 "\"example\":\"Hello! Is anyone there?\"}]}]}]");
        return;
    }
    snprintf(out, cap,
             "[{\"word\":\"%s\",\"phonetic\":\"tɛst\",\"phonetics\":[{\"text\":\"tɛst\","
             "\"audio\":\"https://example.invalid/%s.mp3\"}],\"meanings\":[{\"partOfSpeech\":"
             "\"noun\",\"definitions\":[{\"definition\":\"A generated definition for %s.\","
             "\"example\":\"An example sentence with %s.\"}]}]}]",
             word, word, word, word);
}

static int32_t MockHttp(const char* method, const char* url, const char* headers,
                        void (*cb)(void*, const uint8_t*, uint32_t), void* ctx, int32_t* status_out) {
    const char* word;
    const char* prefix = "/api/v2/entries/en/";
    char body[65536];
    int32_t status = 200;

    ++g_http_count;
    snprintf(g_req_url, sizeof(g_req_url), "%s", url != NULL ? url : "");
    snprintf(g_req_headers, sizeof(g_req_headers), "%s", headers != NULL ? headers : "");
    (void)method;

    if (status_out != NULL) {
        *status_out = 0;
    }
    if (g_force_unsupported) {
        return MOS_ERR_UNSUPPORTED;
    }
    if (g_force_offline) {
        return MOS_ERR_IO;
    }
    word = strstr(g_req_url, prefix);
    if (word == NULL) {
        status = 404;
        snprintf(body, sizeof(body), "{\"title\":\"No Definitions Found\"}");
    } else {
        word += strlen(prefix);
        if (strncmp(word, "missing", 7) == 0) {
            status = 404;
            snprintf(body, sizeof(body),
                     "{\"title\":\"No Definitions Found\",\"message\":\"No word found\"}");
        } else if (strncmp(word, "limited", 7) == 0) {
            status = 429;
            snprintf(body, sizeof(body), "{\"title\":\"Too Many Requests\"}");
        } else if (strncmp(word, "servererr", 9) == 0) {
            status = 500;
            snprintf(body, sizeof(body), "{\"title\":\"Internal Server Error\"}");
        } else if (strncmp(word, "broken", 6) == 0) {
            status = 200;
            snprintf(body, sizeof(body), "[{\"word\":");
        } else {
            status = 200;
            MakeJson(word, body, sizeof(body));
        }
    }
    if (status >= 200 && status < 300) {
        Deliver(body, cb, ctx);
    }
    if (status_out != NULL) {
        *status_out = status;
    }
    return 0;
}

static int32_t M_Http(void* h, const char* method, const char* url, const char* headers,
                      const uint8_t* body, uint32_t len, void (*cb)(void*, const uint8_t*, uint32_t),
                      void* ctx) {
    (void)h;
    (void)body;
    (void)len;
    return MockHttp(method, url, headers, cb, ctx, NULL);
}

static int32_t M_HttpEx(void* h, const char* method, const char* url, const char* headers,
                        const uint8_t* body, uint32_t len, uint32_t timeout, int32_t* status,
                        void (*cb)(void*, const uint8_t*, uint32_t), void* ctx) {
    (void)h;
    (void)body;
    (void)len;
    (void)timeout;
    return MockHttp(method, url, headers, cb, ctx, status);
}

/* ABI 2.1 extras */
static void M_Refresh(void* h, uint32_t mode) {
    (void)h;
    ++g_refresh_count;
    if (mode == MOS_REFRESH_PARTIAL) {
        ++g_refresh_partial;
    }
    g_last_refresh = mode;
}
static int32_t M_DirCreate(void* h, const char* path) {
    (void)h;
    (void)path;
    return MOS_OK;
}
static int32_t M_SharedAt(void* h, const char* path, int64_t off, void* b, uint32_t n,
                          uint32_t* read) {
    uint32_t avail;
    (void)h;
    if (read != NULL) {
        *read = 0;
    }
    if (g_shared == NULL || path == NULL || strcmp(path, "dictionary/mosdict.bin") != 0 ||
        off < 0 || off >= g_shared_len) {
        return MOS_OK;
    }
    avail = (uint32_t)(g_shared_len - off);
    if (avail > n) {
        avail = n;
    }
    memcpy(b, g_shared + off, avail);
    if (read != NULL) {
        *read = avail;
    }
    return MOS_OK;
}
static bool M_SecretSet(void* h, const char* k, const char* v) {
    (void)h;
    (void)k;
    (void)v;
    return false;
}
static bool M_SecretGet(void* h, const char* k, char* o, uint32_t n) {
    (void)h;
    (void)k;
    if (n > 0) {
        o[0] = '\0';
    }
    return false;
}
static bool M_SecretRemove(void* h, const char* k) {
    (void)h;
    (void)k;
    return true;
}
static int32_t M_FontCount(void* h) {
    (void)h;
    return 1;
}
static const char* M_FontName(void* h, int32_t index) {
    (void)h;
    return index == 0 ? "Montserrat" : NULL;
}
static bool M_FontAvailable(void* h, const char* name) {
    (void)h;
    return name != NULL && strcmp(name, "Montserrat") == 0;
}

static struct mos_api g_api = {
    .abi_version = MOS_ABI_VERSION,
    .struct_size = sizeof(struct mos_api),
    .caps = MOS_CAP_UI | MOS_CAP_FONTS | MOS_CAP_TOUCH | MOS_CAP_KEYBOARD | MOS_CAP_STORAGE |
            MOS_CAP_SHARED_FS | MOS_CAP_NET | MOS_CAP_NOTIFY | MOS_CAP_DIALOGS,
    .language = "en-US",
    .width = 684,
    .height = 1216,
    .root = M_Root,
    .label = M_Label,
    .button = M_Button,
    .text_area = M_Area,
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
    .get_cursor = M_GetCursor,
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
    .dir_list = M_Dir,
    .shared_read = M_Shared,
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
    .mutex_create = M_Mutex,
    .mutex_lock = M_Lock,
    .mutex_unlock = M_Unlock,
    .sleep_ms = M_Sleep,
    .http_request = M_Http,
    .display_refresh = M_Refresh,
    .dir_create = M_DirCreate,
    .shared_read_at = M_SharedAt,
    .secret_set = M_SecretSet,
    .secret_get = M_SecretGet,
    .secret_remove = M_SecretRemove,
    .font_count = M_FontCount,
    .font_name = M_FontName,
    .font_available = M_FontAvailable,
    .http_request_ex = M_HttpEx,
    .text_area_ex = M_AreaEx,
};

/* --------------------------------------------------------------- test tools */

static void Check(bool ok, const char* what) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) {
        ++g_failures;
    }
}

static W* FindButton(const char* text, bool exact) {
    W* found = NULL;
    int i;
    for (i = 0; i < g_wn; ++i) {
        if (g_w[i].live && strcmp(g_w[i].kind, "button") == 0 &&
            (exact ? strcmp(g_w[i].text, text) == 0 : strstr(g_w[i].text, text) != NULL)) {
            found = &g_w[i];
        }
    }
    return found;
}

static W* FindArea(void) {
    int i;
    for (i = g_wn - 1; i >= 0; --i) {
        if (g_w[i].live && strcmp(g_w[i].kind, "text_area") == 0) {
            return &g_w[i];
        }
    }
    return NULL;
}

static W* FindList(void) {
    int i;
    for (i = g_wn - 1; i >= 0; --i) {
        if (g_w[i].live && strcmp(g_w[i].kind, "list") == 0) {
            return &g_w[i];
        }
    }
    return NULL;
}

static void Tap(W* button, const char* what) {
    Check(button != NULL, what);
    if (button != NULL && button->cb != NULL) {
        button->cb(button, MOS_EVENT_CLICK, NULL, button->ctx);
    }
}

static void TapExact(const char* text) {
    char what[128];
    snprintf(what, sizeof(what), "tap \"%s\"", text);
    Tap(FindButton(text, true), what);
}

static void TapContains(const char* text) {
    char what[128];
    snprintf(what, sizeof(what), "tap button containing \"%s\"", text);
    Tap(FindButton(text, false), what);
}

static void TapRow(int index) {
    W* list = FindList();
    int32_t row = index;
    Check(list != NULL, "list exists for row tap");
    if (list != NULL && list->cb != NULL) {
        list->cb(list, MOS_EVENT_CLICK, &row, list->ctx);
    }
}

static void SetSearch(const char* text) {
    W* area = FindArea();
    Check(area != NULL, "search field exists");
    if (area != NULL) {
        snprintf(area->text, sizeof(area->text), "%s", text);
    }
}

static bool LabelContains(const char* needle) {
    int i;
    for (i = 0; i < g_wn; ++i) {
        if (g_w[i].live && strcmp(g_w[i].kind, "label") == 0 && strstr(g_w[i].text, needle) != NULL) {
            return true;
        }
    }
    return false;
}

static bool ButtonContains(const char* needle) {
    return FindButton(needle, false) != NULL;
}

static bool RowContains(const char* needle) {
    int i;
    for (i = 0; i < g_row_count; ++i) {
        if (strstr(g_rows[i], needle) != NULL) {
            return true;
        }
    }
    return false;
}

static int LiveWidgetCount(void) {
    int i;
    int count = 0;
    for (i = 0; i < g_wn; ++i) {
        if (g_w[i].live) {
            ++count;
        }
    }
    return count;
}

static bool PointInRect(int x, int y, mos_rect_t r) {
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

static W* FindWidgetAt(int x, int y, const char* kind) {
    int i;
    for (i = g_wn - 1; i >= 0; --i) {
        if (g_w[i].live && (kind == NULL || strcmp(g_w[i].kind, kind) == 0) &&
            PointInRect(x, y, g_w[i].rect)) {
            return &g_w[i];
        }
    }
    return NULL;
}

static bool TapAt(int x, int y, const char* kind) {
    W* w = FindWidgetAt(x, y, kind);
    if (w == NULL || w->cb == NULL) {
        return false;
    }
    w->cb((void*)w, MOS_EVENT_CLICK, NULL, w->ctx);
    return true;
}

static void CheckLayoutFits(const char* tag) {
    char what[160];
    int i;
    int bad = 0;
    int live = 0;
    for (i = 0; i < g_wn; ++i) {
        W* w = &g_w[i];
        if (!w->live) {
            continue;
        }
        ++live;
        if (w->rect.w <= 0 || w->rect.h <= 0 || w->rect.x < 0 || w->rect.y < 0 ||
            w->rect.x + w->rect.w > g_api.width || w->rect.y + w->rect.h > g_api.height) {
            ++bad;
        }
    }
    snprintf(what, sizeof(what), "%s: %d live widgets fit inside %dx%d", tag, live,
             (int)g_api.width, (int)g_api.height);
    Check(bad == 0 && live > 0, what);
}

static void CheckButtonTargets(const char* tag) {
    char what[160];
    int i;
    int bad = 0;
    int count = 0;
    for (i = 0; i < g_wn; ++i) {
        W* w = &g_w[i];
        if (w->live && strcmp(w->kind, "button") == 0) {
            ++count;
            if (w->rect.h < 44 || w->rect.w < 80) {
                ++bad;
            }
        }
    }
    snprintf(what, sizeof(what), "%s: %d buttons meet 44px touch height", tag, count);
    Check(count > 0 && bad == 0, what);
}

static void ResetWidgetsForRelaunch(void) {
    int i;
    for (i = 0; i < g_wn; ++i) {
        g_w[i].live = false;
    }
    g_wn = 0;
    g_row_count = 0;
    g_focus_calls = 0;
    g_keyboard_calls = 0;
    g_keyboard_showing = false;
    g_destroy_calls = 0;
    g_area_ex_calls = 0;
}

static bool UrlIs(const char* word) {
    char suffix[128];
    size_t u;
    size_t s;
    snprintf(suffix, sizeof(suffix), "/api/v2/entries/en/%s", word);
    u = strlen(g_req_url);
    s = strlen(suffix);
    return u >= s && strcmp(g_req_url + (u - s), suffix) == 0;
}

static bool HasHeader(const char* line) {
    return strstr(g_req_headers, line) != NULL;
}

static char* FileData(const char* path) {
    MockFile* f = FindFile(path);
    return f != NULL ? f->data : NULL;
}

static int FileLen(const char* path) {
    MockFile* f = FindFile(path);
    return f != NULL ? f->len : 0;
}

static int LineCount(const char* path) {
    char* data = FileData(path);
    int count = 0;
    bool in_line = false;
    int i;
    if (data == NULL) {
        return 0;
    }
    for (i = 0; data[i] != '\0'; ++i) {
        if (data[i] == '\n') {
            if (in_line) {
                ++count;
            }
            in_line = false;
        } else {
            in_line = true;
        }
    }
    return in_line ? count + 1 : count;
}

static bool FirstLineIs(const char* path, const char* expected) {
    char* data = FileData(path);
    size_t n = strlen(expected);
    if (data == NULL) {
        return false;
    }
    return strncmp(data, expected, n) == 0 && (data[n] == '\n' || data[n] == '\0');
}

static void WordForIndex(int i, char* out) {
    snprintf(out, 16, "word%c%c", 'a' + (i % 26), 'a' + ((i / 26) % 26));
}

static bool LoadMockFile(const char* disk_path, const char* mock_path) {
    FILE* f = fopen(disk_path, "rb");
    long len;
    char* buf;
    MockFile* file;

    if (f == NULL) {
        return false;
    }
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len <= 0) {
        fclose(f);
        return false;
    }
    buf = (char*)malloc((size_t)len + 1);
    if (buf == NULL) {
        fclose(f);
        return false;
    }
    if (fread(buf, 1, (size_t)len, f) != (size_t)len) {
        free(buf);
        fclose(f);
        return false;
    }
    fclose(f);
    buf[len] = '\0';
    file = TouchFile(mock_path);
    if (file == NULL) {
        free(buf);
        return false;
    }
    free(file->data);
    file->data = buf;
    file->len = (int)len;
    file->cap = (int)len + 1;
    return true;
}

static bool SetSharedFromMock(const char* mock_path) {
    MockFile* file = FindFile(mock_path);
    free(g_shared);
    g_shared = NULL;
    g_shared_len = 0;
    if (file == NULL || file->data == NULL || file->len <= 0) {
        return false;
    }
    g_shared = (char*)malloc((size_t)file->len);
    if (g_shared == NULL) {
        return false;
    }
    memcpy(g_shared, file->data, (size_t)file->len);
    g_shared_len = file->len;
    return true;
}

static void ClearShared(void) {
    free(g_shared);
    g_shared = NULL;
    g_shared_len = 0;
}

static const char* SettingValue(const char* key) {
    int index = SetIndex(key);
    return index >= 0 ? g_set_vals[index] : "";
}

int main(void) {
    char* argv[1];
    int rc;
    int i;
    int http_before;
    char saved_byte;

    argv[0] = (char*)&g_api;
    printf("dictionary host test: ABI %d %dx%d\n", MOS_ABI_VERSION, g_api.width, g_api.height);
    if (!LoadMockFile("apps/dictionary/assets/seed.mosdict", "assets/seed.mosdict")) {
        printf("FAIL  seed file missing: apps/dictionary/assets/seed.mosdict\n");
        return 1;
    }
    rc = mos_app_main(1, argv);
    Check(rc == 0, "mos_app_main returned 0");

    /* --- empty state, with the bundled offline dictionary --- */
    Check(LabelContains("Dictionary"), "home title");
    Check(LabelContains("WORD OF THE DAY"), "word-of-the-day block");
    Check(LabelContains("solitude"), "deterministic word of the day (index 16)");
    Check(ButtonContains("Try solitude"), "word-of-the-day action");
    Check(LabelContains("Type a word"), "empty-state helper text");
    Check(LabelContains("Offline: bundled seed"), "seed dictionary is the offline source");
    Check(g_refresh_count > 0 && g_last_refresh == MOS_REFRESH_FULL, "full refresh on first view");

    /* --- switch to Online for the web API tests --- */
    TapExact("Mode: Auto");
    Check(ButtonContains("Mode: Online"), "mode cycles Auto -> Online");

    /* --- found: normalization, entry, audio note, multiple entries --- */
    SetSearch("  Hello  ");
    TapExact("Look up");
    Check(UrlIs("hello"), "URL uses the trimmed/lower-cased word");
    Check(HasHeader("Accept: application/json"), "JSON Accept header");
    Check(LabelContains("hello"), "entry shows the word");
    Check(LabelContains("həˈləʊ"), "entry shows phonetic text");
    Check(LabelContains("playback is not supported"), "audio is explained as a note");
    Check(RowContains("NOUN"), "part of speech section");
    Check(RowContains("A greeting said when meeting someone."), "first definition");
    Check(RowContains("e.g. She said hello."), "example sentence");
    Check(RowContains("VERB"), "second part of speech");
    Check(RowContains("ENTRY 2"), "second API entry becomes a section");
    Check(RowContains("INTERJECTION"), "second entry's meaning");
    Check(FileLen("history.txt") > 0 && FileLen("cache/hello.json") > 0,
          "history and cache written on success");
    Check(g_refresh_partial > 0, "status updates use a partial refresh");

    /* --- history: newest first, tap re-opens --- */
    TapExact("Back");
    Check(LabelContains("Dictionary"), "back returns home");
    TapContains("History");
    Check(RowContains("hello"), "history lists the word");
    TapRow(0);
    Check(UrlIs("hello") && LabelContains("hello"), "history row re-opens the entry");

    /* --- distinct failure states --- */
    TapExact("Back");
    SetSearch("missing");
    TapExact("Look up");
    Check(LabelContains("No such word"), "404 is its own state");

    SetSearch("limited");
    TapExact("Look up");
    Check(LabelContains("Rate limited"), "429 is its own state");

    SetSearch("servererr");
    TapExact("Look up");
    Check(LabelContains("HTTP 500"), "5xx is a service-error state");

    SetSearch("offlineword");
    g_force_offline = true;
    TapExact("Look up");
    g_force_offline = false;
    Check(LabelContains("No connection"), "offline is its own state");

    g_force_unsupported = true;
    SetSearch("novocab");
    TapExact("Look up");
    g_force_unsupported = false;
    Check(LabelContains("No network support"), "host without networking is distinct");

    SetSearch("broken");
    TapExact("Look up");
    Check(LabelContains("Unexpected response"), "truncated JSON is handled");

    /* --- online cache fallback --- */
    SetSearch("hello");
    TapExact("Look up");
    Check(LabelContains("hello"), "hello cached again (online)");
    TapExact("Back");
    SetSearch("hello");
    g_force_offline = true;
    TapExact("Look up");
    g_force_offline = false;
    Check(LabelContains("OFFLINE"), "offline shows the saved-copy banner");
    Check(RowContains("A greeting said when meeting someone."), "offline renders the cached entry");

    /* --- history cap + ordering --- */
    TapExact("Back");
    for (i = 0; i < 55; ++i) {
        char word[16];
        WordForIndex(i, word);
        SetSearch(word);
        TapExact("Look up");
        TapExact("Back");
    }
    Check(LineCount("history.txt") == 50, "history is capped at 50");
    Check(FirstLineIs("history.txt", "wordcc"), "newest word is first (wordcc)");
    Check(!strstr(FileData("history.txt"), "wordaa"), "oldest word is dropped");
    TapContains("History");
    Check(RowContains("wordcc"), "history view shows the newest word");

    /* --- clear history, cancel then confirm --- */
    g_dialog_answer = 0;
    TapExact("Clear history");
    Check(LineCount("history.txt") == 50, "cancelled clear keeps the history");
    g_dialog_answer = 1;
    TapExact("Clear history");
    Check(LabelContains("No words yet"), "clear shows the empty history state");
    Check(FileLen("history.txt") == 0, "history file is empty after clear");
    TapExact("Back");

    /* --- word of the day, online --- */
    Check(ButtonContains("Try solitude"), "word of the day survives navigation");
    TapContains("Try solitude");
    Check(UrlIs("solitude"), "word-of-the-day lookup uses the bundled word");
    Check(LabelContains("solitude") && RowContains("A generated definition for solitude."),
          "word-of-the-day entry renders");
    TapExact("Back");
    Check(ButtonContains("Try solitude"), "same word after a rebuild (deterministic by day)");

    /* --- offline mode: real .mosdict lookup --- */
    TapExact("Mode: Online");
    Check(ButtonContains("Mode: Offline"), "mode cycles Online -> Offline");
    Check(LabelContains("Offline: bundled seed"), "offline source remains visible");

    http_before = g_http_count;
    SetSearch("dog");
    TapExact("Look up");
    Check(LabelContains("dog"), "offline hit shows the word");
    Check(RowContains("NOUN"), "offline hit has parts of speech");
    Check(LabelContains("Source: WordNet 3.1"), "offline footer attributes WordNet");
    Check(LabelContains("bundled seed"), "offline footer names the seed");
    Check(LabelContains("Offline entry"), "offline entry says there is no phonetic/audio");
    Check(FirstLineIs("history.txt", "dog"), "offline hit is added to history");
    Check(g_http_count == http_before, "offline hit makes no network request");

    TapExact("Back");
    SetSearch("person");
    TapExact("Look up");
    Check(LabelContains("person") && RowContains("NOUN"), "offline block scan (person)");
    TapExact("Back");
    SetSearch("personal");
    TapExact("Look up");
    Check(LabelContains("personal") && RowContains("NOUN"), "offline prefix scan (personal)");
    TapExact("Back");
    SetSearch("zero");
    TapExact("Look up");
    Check(LabelContains("zero"), "offline lookup in the last block (zero)");

    TapExact("Back");
    http_before = g_http_count;
    SetSearch("zyrian");
    TapExact("Look up");
    Check(LabelContains("Not in the offline dictionary"), "offline miss is its own state");
    Check(g_http_count == http_before, "offline miss makes no network request");

    SetSearch("wordcc");
    TapExact("Look up");
    Check(LabelContains("OFFLINE") && LabelContains("saved copy"),
          "Offline mode falls back to the saved online copy");
    TapExact("Back");

    http_before = g_http_count;
    TapContains("Try solitude");
    Check(LabelContains("solitude") && LabelContains("Source: WordNet 3.1"),
          "word of the day works offline");
    Check(g_http_count == http_before, "offline word of the day makes no network request");
    TapExact("Back");

    /* --- About + full license --- */
    TapExact("About");
    Check(LabelContains("Offline source: bundled seed"), "About names the offline source");
    Check(LabelContains("WordNet 3.1") && LabelContains("Wiktionary"), "About attributes both data sets");
    TapExact("License");
    Check(LabelContains("WordNet License"), "license screen title");
    Check(RowContains("Copyright 2011 by Princeton University"), "WordNet license text is shown");
    TapExact("Back");

    /* --- corrupt seed --- */
    saved_byte = FileData("assets/seed.mosdict")[0];
    FileData("assets/seed.mosdict")[0] = 'X';
    TapExact("Reload offline");
    Check(LabelContains("seed unreadable"), "corrupt seed is reported, not crashed");
    FileData("assets/seed.mosdict")[0] = saved_byte;
    TapExact("Reload offline");
    Check(LabelContains("Offline source: bundled seed"), "restored seed reloads");

    /* --- missing seed --- */
    M_FRemove(NULL, "assets/seed.mosdict");
    TapExact("Reload offline");
    Check(LabelContains("Offline source: not installed"), "missing seed is reported");
    Check(LoadMockFile("apps/dictionary/assets/seed.mosdict", "assets/seed.mosdict"),
          "seed restored for the SD test");
    TapExact("Reload offline");
    Check(LabelContains("Offline source: bundled seed"), "seed can be restored at runtime");

    /* --- SD full file wins over the seed --- */
    Check(SetSharedFromMock("assets/seed.mosdict"), "SD mock loaded");
    TapExact("Reload offline");
    Check(LabelContains("Offline source: SD full"), "SD file is picked up automatically");
    TapExact("Back");
    Check(LabelContains("Offline: SD full"), "home names the SD source");
    SetSearch("dog");
    TapExact("Look up");
    Check(LabelContains("Source: WordNet 3.1 | SD full"), "entry footer names the SD source");
    TapExact("Back");
    TapExact("About");
    if (g_shared != NULL && g_shared_len > 0) {
        char sd_saved = g_shared[0];
        g_shared[0] = 'X';
        TapExact("Reload offline");
        Check(LabelContains("SD file unreadable"), "corrupt SD file is reported, seed is used");
        g_shared[0] = sd_saved;
        TapExact("Reload offline");
        Check(LabelContains("Offline source: SD full"), "restored SD file reloads");
    }
    ClearShared();
    TapExact("Reload offline");
    Check(LabelContains("Offline source: bundled seed"), "removing the SD file falls back to the seed");
    TapExact("Back");

    /* --- Auto: offline first, online fallback on a miss --- */
    TapExact("Mode: Offline");
    Check(ButtonContains("Mode: Auto"), "mode cycles Offline -> Auto");
    http_before = g_http_count;
    SetSearch("zyrian");
    TapExact("Look up");
    Check(g_http_count == http_before + 1, "Auto falls back to the network on an offline miss");
    Check(LabelContains("Source: dictionaryapi.dev"), "online fallback is attributed");
    Check(LabelContains("zyrian") && RowContains("A generated definition for zyrian."),
          "online fallback renders the entry");
    Check(strcmp(SettingValue("dictionary.mode"), "auto") == 0, "mode is persisted");

    /* --- Lexicon layout, hit testing, editable input and relaunch --- */
    {
        int home_live;
        W* area;
        int32_t row0 = 0;

        TapExact("Back");
        Check(LabelContains("Dictionary") && LabelContains("THE MOS LEXICON"),
              "Lexicon home masthead and title");
        Check(LabelContains("SEARCH"), "search field has a label");
        Check(FindList() == NULL, "home has no leftover entry list");
        CheckLayoutFits("portrait home");
        CheckButtonTargets("portrait home");

        TapExact("About");
        CheckLayoutFits("portrait about");
        CheckButtonTargets("portrait about");
        TapExact("License");
        CheckLayoutFits("portrait license");
        TapExact("Back");
        TapExact("Back");
        Check(LabelContains("Dictionary"), "Back twice returns to home");

        home_live = LiveWidgetCount();
        area = FindArea();
        Check(area != NULL, "editable search field exists on home");
        g_focus_calls = 0;
        g_keyboard_calls = 0;
        g_keyboard_showing = false;
        Check(area != NULL &&
                  TapAt(area->rect.x + area->rect.w / 2, area->rect.y + area->rect.h / 2,
                        "text_area"),
              "tap on search field hits the text area");
        Check(g_focus_calls > 0, "search tap focuses the field");
        Check(g_keyboard_calls > 0 && g_keyboard_showing, "search tap opens the keyboard");
        if (area != NULL) {
            snprintf(area->text, sizeof(area->text), "Dog");
            area->cb((void*)area, MOS_EVENT_CHANGED, NULL, area->ctx);
            Check(FindArea() != NULL && strcmp(FindArea()->text, "Dog") == 0,
                  "editable search keeps typed text");
            area->cb((void*)area, MOS_EVENT_SUBMIT, NULL, area->ctx);
        }
        Check(LabelContains("dog") && FindList() != NULL, "search SUBMIT runs the lookup");
        Check(RowContains("NOUN") && RowContains("1. "), "entry has numbered senses");
        Check(LabelContains("No phonetic available."), "entry shows pronunciation strip fallback");
        CheckLayoutFits("portrait entry");
        CheckButtonTargets("portrait entry");

        Check(TapAt(250, 34, "button"), "tap top-bar History button");
        Check(LabelContains("History") && RowContains("01  dog"),
              "history index numbers the newest word");
        CheckLayoutFits("portrait history");
        CheckButtonTargets("portrait history");
        if (FindWidgetAt(200, 180, "list") != NULL &&
            FindWidgetAt(200, 180, "list")->cb != NULL) {
            W* list = FindWidgetAt(200, 180, "list");
            list->cb((void*)list, MOS_EVENT_CLICK, &row0, list->ctx);
        }
        Check(LabelContains("dog") && FindList() != NULL, "history row tap reopens the entry");
        Check(TapAt(94, 34, "button"), "tap entry Back button");
        Check(LabelContains("Dictionary") && FindList() == NULL, "Back returns home");
        Check(LiveWidgetCount() == home_live, "entry widgets are destroyed on Back");
        Check(g_destroy_calls > 0, "navigation destroys old widgets");

        if (FindArea() != NULL) {
            mos_key_event_t key;
            area = FindArea();
            snprintf(area->text, sizeof(area->text), "person");
            area->cb((void*)area, MOS_EVENT_CHANGED, NULL, area->ctx);
            memset(&key, 0, sizeof(key));
            key.key = MOS_KEY_ENTER;
            area->cb((void*)area, MOS_EVENT_KEY, &key, area->ctx);
        }
        Check(LabelContains("person") && FindList() != NULL, "KEY Enter runs the lookup");
        TapExact("Back");

        SetSearch("two words");
        TapExact("Look up");
        Check(LabelContains("One word at a time") && FindList() == NULL,
              "multi-word input is rejected on home");
        SetSearch("");
        TapExact("Look up");
        Check(LabelContains("Type a word first"), "empty input is rejected");
        SetSearch("dog!");
        TapExact("Look up");
        Check(LabelContains("letters, apostrophes or hyphens"),
              "invalid characters are rejected");
        SetSearch("abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz");
        TapExact("Look up");
        Check(LabelContains("too long"), "overlong input is rejected");

        TapExact("Mode: Auto");
        Check(ButtonContains("Mode: Online"), "mode switches to Online");
        TapExact("Mode: Online");
        Check(ButtonContains("Mode: Offline"), "mode switches to Offline");
        SetSearch("zero");
        TapExact("Look up");
        Check(LabelContains("zero") && LabelContains("Source: WordNet 3.1"),
              "offline lookup before relaunch");
        TapExact("Back");

        ResetWidgetsForRelaunch();
        rc = mos_app_main(1, argv);
        Check(rc == 0, "relaunch returns 0");
        Check(ButtonContains("Mode: Offline"), "saved mode survives relaunch");
        TapContains("History");
        Check(RowContains("zero"), "saved history survives relaunch");
        CheckLayoutFits("portrait history after relaunch");
        TapExact("Back");

        /* ABI 2.2 text_area_ex: feature-checked, falls back when absent or NULL. */
        g_area_ex_calls = 0;
        g_api.struct_size = (uint32_t)offsetof(struct mos_api, text_area_ex);
        ResetWidgetsForRelaunch();
        rc = mos_app_main(1, argv);
        Check(rc == 0 && FindArea() != NULL && g_area_ex_calls == 0,
              "older struct_size uses text_area fallback");
        g_api.struct_size = (uint32_t)sizeof(struct mos_api);
        ResetWidgetsForRelaunch();
        rc = mos_app_main(1, argv);
        Check(rc == 0 && FindArea() != NULL && g_area_ex_calls == 1,
              "text_area_ex is used when advertised");
        g_api.text_area_ex = NULL;
        ResetWidgetsForRelaunch();
        rc = mos_app_main(1, argv);
        Check(rc == 0 && FindArea() != NULL && g_area_ex_calls == 0,
              "NULL text_area_ex falls back to text_area");
        g_api.text_area_ex = M_AreaEx;

        /* Failure/exit codes from the entry point. */
        Check(mos_app_main(0, argv) == 1, "entry rejects wrong argc");
        Check(mos_app_main(1, NULL) == 1, "entry rejects NULL argv");
        {
            uint32_t saved_abi = g_api.abi_version;
            g_api.abi_version = 1;
            Check(mos_app_main(1, argv) == 2, "entry rejects ABI mismatch");
            g_api.abi_version = saved_abi;
        }
        {
            mos_caps_t saved_caps = g_api.caps;
            g_api.caps = saved_caps & ~(mos_caps_t)MOS_CAP_UI;
            Check(mos_app_main(1, argv) == 2, "entry rejects host without MOS_CAP_UI");
            g_api.caps = saved_caps;
        }
        {
            void* (*saved_root)(void*) = g_api.root;
            g_api.root = M_RootNull;
            Check(mos_app_main(1, argv) == 2, "entry rejects NULL root");
            g_api.root = saved_root;
        }
        {
            int32_t (*saved_row_add)(void*, void*, const char*) = g_api.list_row_add;
            g_api.list_row_add = NULL;
            Check(mos_app_main(1, argv) == 2, "entry rejects missing list_row_add");
            g_api.list_row_add = saved_row_add;
        }

        /* Compact 800x524 panel (480px drawable height) and shared flow points. */
        g_api.width = 800;
        g_api.height = 480;
        ResetWidgetsForRelaunch();
        rc = mos_app_main(1, argv);
        Check(rc == 0, "relaunch at 800x480 returns 0");
        Check(LabelContains("Dictionary") && LabelContains("WORD OF THE DAY") &&
                  ButtonContains("Mode: Offline"),
              "compact home renders its main blocks");
        CheckLayoutFits("compact home");
        CheckButtonTargets("compact home");
        g_focus_calls = 0;
        Check(TapAt(200, 166, "text_area"), "compact tap at 200,166 hits search field");
        Check(g_focus_calls > 0, "compact search tap focuses the field");
        if (FindArea() != NULL) {
            area = FindArea();
            snprintf(area->text, sizeof(area->text), "dog");
            area->cb((void*)area, MOS_EVENT_CHANGED, NULL, area->ctx);
        }
        Check(TapAt(640, 166, "button"), "compact tap at 640,166 hits Look up");
        Check(LabelContains("dog") && RowContains("NOUN") && RowContains("1. "),
              "compact offline entry renders headword and numbered senses");
        Check(LabelContains("Source: WordNet 3.1"), "compact entry footer fits");
        CheckLayoutFits("compact entry");
        CheckButtonTargets("compact entry");
        Check(TapAt(250, 34, "button"), "compact tap at 250,34 hits entry History");
        Check(LabelContains("History") && RowContains("dog"), "compact history index opens");
        CheckLayoutFits("compact history");
        CheckButtonTargets("compact history");
        if (FindWidgetAt(200, 180, "list") != NULL &&
            FindWidgetAt(200, 180, "list")->cb != NULL) {
            W* list = FindWidgetAt(200, 180, "list");
            list->cb((void*)list, MOS_EVENT_CLICK, &row0, list->ctx);
        }
        Check(LabelContains("dog") && FindList() != NULL,
              "compact tap at 200,180 reopens history row");
        Check(TapAt(94, 34, "button"), "compact tap at 94,34 hits Back");
        Check(LabelContains("Dictionary") && FindList() == NULL, "compact Back returns home");
        TapExact("About");
        CheckLayoutFits("compact about");
        CheckButtonTargets("compact about");
        TapExact("License");
        CheckLayoutFits("compact license");
        TapExact("Back");
        TapExact("Back");
        CheckLayoutFits("compact home after about");
    }

    /* --- host CPU benchmark and full-file check (optional) --- */
    {
        dict_offline_t bench;
        dict_result_t result;
        clock_t start;
        clock_t end;
        int hits = 0;
        int rounds = 2000;

        ClearShared();
        dict_mosdict_init(&g_api, NULL);
        memset(&bench, 0, sizeof(bench));
        if (dict_mosdict_open(&bench)) {
            start = clock();
            for (i = 0; i < rounds; ++i) {
                if (dict_mosdict_lookup(&bench, "personal", &result)) {
                    ++hits;
                }
            }
            end = clock();
            printf("bench seed: %d/%d hits, %.2f ms total, %.3f ms/lookup (host CPU, in-memory FS)\n",
                   hits, rounds, (double)(end - start) * 1000.0 / (double)CLOCKS_PER_SEC,
                   (double)(end - start) * 1000.0 / (double)CLOCKS_PER_SEC / (double)rounds);
            Check(hits == rounds, "seed lookup is stable over repeated hits");
            {
                FILE* words = fopen("apps/dictionary/test/seed_words.txt", "r");
                int total_words = 0;
                int total_hits = 0;
                char line[96];
                if (words != NULL) {
                    while (fgets(line, sizeof(line), words) != NULL) {
                        char* p = line;
                        char* e;
                        while (*p == ' ' || *p == '\t') {
                            ++p;
                        }
                        e = p + strlen(p);
                        while (e > p && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ')) {
                            *--e = '\0';
                        }
                        if (*p == '\0') {
                            continue;
                        }
                        ++total_words;
                        if (dict_mosdict_lookup(&bench, p, &result)) {
                            ++total_hits;
                        } else {
                            printf("  seed sample miss: %s\n", p);
                        }
                    }
                    fclose(words);
                }
                Check(total_words >= 500 && total_hits == total_words,
                      "seed word sample decodes end to end");
            }
            dict_mosdict_close(&bench);
        }

        if (LoadMockFile("/tmp/wn-full.mosdict", "full.mosdict") &&
            SetSharedFromMock("full.mosdict")) {
            memset(&bench, 0, sizeof(bench));
            if (dict_mosdict_open(&bench)) {
                Check(bench.source == DICT_OFFLINE_SD && bench.count > 80000,
                      "full SD file opens with the expected entry count");
                Check(dict_mosdict_lookup(&bench, "zyrian", &result) &&
                          strcmp(result.entries[0].word, "zyrian") == 0,
                      "full SD file resolves its last headword");
                hits = 0;
                rounds = 1000;
                start = clock();
                for (i = 0; i < rounds; ++i) {
                    if (dict_mosdict_lookup(&bench, "personal", &result)) {
                        ++hits;
                    }
                }
                end = clock();
                printf("bench full: %d/%d hits, %.2f ms total, %.3f ms/lookup (host CPU, in-memory FS)\n",
                       hits, rounds, (double)(end - start) * 1000.0 / (double)CLOCKS_PER_SEC,
                       (double)(end - start) * 1000.0 / (double)CLOCKS_PER_SEC / (double)rounds);
                Check(hits == rounds, "full SD lookup is stable over repeated hits");
                dict_mosdict_close(&bench);
            }
            ClearShared();
        } else {
            printf("bench full: skipped (/tmp/wn-full.mosdict not present)\n");
        }
    }

    printf("\n%d failure(s)\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
