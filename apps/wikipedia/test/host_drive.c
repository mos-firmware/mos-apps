/*
 * host_drive.c - scripted host test for the Wikipedia app (not shipped).
 *
 *   sh apps/wikipedia/test/run.sh
 *
 * mos_host.c proves the app loads with a useless host (one-line wrap, no
 * storage, http returns 0). This harness is the real check: deterministic
 * metrics (8 px/char, line height 1.3 x size), a greedy word wrapper, an
 * in-memory filesystem, canned Wikimedia JSON with HTML snippets, and scripted
 * taps/keys/touches. It asserts:
 *
 *   - search: URL shape, User-Agent, snippets stripped and entities decoded
 *   - article: summary + extract, headings kept, text paginated, one commit
 *   - page turns: keys and tap zones, position saved and restored
 *   - offline: cached article and cached search open with no network
 *   - 429: backoff starts at 30 s, a second request is blocked, success resets
 *   - missing/404: a clear state with Retry
 *   - edition switch: persisted, next request goes to de.wikipedia.org
 *   - cache: 8 articles max, oldest evicted, index reloads
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../app.c"

/* ---------------------------------------------------------------- widgets */

typedef struct {
    int id;
    char kind[16];
    char text[4096];
    mos_event_cb cb;
    void* ctx;
    bool live;
} W;

static W g_w[1500];
static int g_wn;
static int g_failures;
static bool g_fail_rename; /* simulate an interrupted cache rename */

static W* NewWidget(const char* kind, const char* text, mos_event_cb cb, void* ctx) {
    if (g_wn >= 1500) {
        return NULL;
    }
    W* w = &g_w[g_wn];
    memset(w, 0, sizeof(*w));
    w->id = g_wn++;
    snprintf(w->kind, sizeof(w->kind), "%s", kind);
    snprintf(w->text, sizeof(w->text), "%s", text != NULL ? text : "");
    w->cb = cb;
    w->ctx = ctx;
    w->live = true;
    return w;
}

static void* g_focus;

static void* M_Root(void* h) { (void)h; return (void*)0x1000; }
static void* M_Label(void* h, void* p, mos_rect_t r, const char* t) {
    (void)h; (void)p; (void)r;
    return NewWidget("label", t, NULL, NULL);
}
static void* M_Button(void* h, void* p, mos_rect_t r, const char* t, mos_event_cb cb, void* c) {
    (void)h; (void)p; (void)r;
    return NewWidget("button", t, cb, c);
}
static void* M_Area(void* h, void* p, mos_rect_t r, const char* t, uint32_t max, mos_event_cb cb, void* c) {
    (void)h; (void)p; (void)r; (void)max;
    return NewWidget("text_area", t, cb, c);
}

static char g_rows[64][512];
static int g_mock_row_count;

static void* M_List(void* h, void* p, mos_rect_t r, mos_event_cb cb, void* c) {
    (void)h; (void)p; (void)r;
    g_mock_row_count = 0;
    return NewWidget("list", "", cb, c);
}

static int32_t M_Row(void* h, void* list, const char* text) {
    (void)h; (void)list;
    if (g_mock_row_count < 64) {
        snprintf(g_rows[g_mock_row_count], 512, "%s", text != NULL ? text : "");
    }
    int idx = g_mock_row_count++;
    return idx;
}
static void* M_Image(void* h, void* p, mos_rect_t r, const mos_bitmap_t* b) {
    (void)h; (void)p; (void)r; (void)b;
    return NULL;
}
static void* M_Canvas(void* h, void* p, mos_rect_t r, mos_event_cb cb, void* c) {
    (void)h; (void)p; (void)r;
    return NewWidget("canvas", "", cb, c);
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
static void M_SetStyle(void* h, void* w, const mos_style_t* s) { (void)h; (void)w; (void)s; }
static void M_SetEnabled(void* h, void* w, bool e) { (void)h; (void)w; (void)e; }
static void M_SetVisible(void* h, void* w, bool v) { (void)h; (void)w; (void)v; }
static void M_SetRect(void* h, void* w, mos_rect_t r) { (void)h; (void)w; (void)r; }
static void M_Clear(void* h, void* w) { (void)h; (void)w; }
static void M_Destroy(void* h, void* w) {
    (void)h;
    if (w != NULL) {
        ((W*)w)->live = false;
        if (g_focus == w) {
            g_focus = NULL;
        }
    }
}
static void M_Invalidate(void* h, void* w) { (void)h; (void)w; }
static int32_t M_GetCursor(void* h, void* w) { (void)h; (void)w; return 0; }
static void M_SetCursor(void* h, void* w, int32_t o) { (void)h; (void)w; (void)o; }
static void M_Insert(void* h, void* w, int32_t o, const char* t) { (void)h; (void)w; (void)o; (void)t; }
static void M_Replace(void* h, void* w, int32_t a, int32_t b, const char* t) {
    (void)h; (void)w; (void)a; (void)b; (void)t;
}
static void M_Focus(void* h, void* w) { (void)h; g_focus = w; }
static void M_Keyboard(void* h, void* w, bool s) { (void)h; (void)w; (void)s; }
static void M_DialogMessage(void* h, const char* t, const char* x, mos_event_cb cb, void* c) {
    (void)h; (void)t; (void)x; (void)cb; (void)c;
}
static void M_DialogConfirm(void* h, const char* t, const char* x, mos_event_cb cb, void* c) {
    (void)h; (void)t; (void)x;
    int answer = 1;
    if (cb != NULL) {
        cb(NULL, MOS_EVENT_SUBMIT, &answer, c);
    }
}
static void M_Toast(void* h, const char* t) {
    (void)h;
    printf("    toast: %s\n", t != NULL ? t : "");
}
static const void* M_Font(void* h, const char* n, int32_t s) {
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
static void M_Measure(void* h, const void* f, const char* t, int32_t mw, int32_t* w, int32_t* hh) {
    (void)h;
    int32_t tw = (int32_t)strlen(t != NULL ? t : "") * 8;
    if (w != NULL) *w = (mw > 0 && tw > mw) ? mw : tw;
    if (hh != NULL) *hh = (FontSize(f) * 13) / 10;
}
static int32_t M_Wrap(void* h, const void* f, const char* t, int32_t width, int32_t* off, int32_t max) {
    (void)h; (void)f;
    int32_t limit = width / 8;
    int32_t len = (int32_t)strlen(t);
    int32_t n = 0;
    int32_t start = 0;
    int32_t last_space = -1;
    if (limit < 1) limit = 1;
    for (int32_t i = 0; i <= len; ++i) {
        if (i == len || t[i] == ' ') last_space = i;
        if (i == len) break;
        if (i - start + 1 > limit && last_space > start) {
            if (n < max) off[n++] = start;
            start = last_space + 1;
            last_space = -1;
            i = start - 1;
        }
    }
    if (start <= len - 1 && n < max) off[n++] = start;
    if (n == 0 && max > 0) off[n++] = 0;
    return n;
}

/* ---------------------------------------------------------------- drawing */

typedef struct {
    char text[512];
    int32_t x, y;
    int kind; /* 0 small/ui, 1 body, 2 heading */
} Drawn;

static Drawn g_drawn[2000];
static int g_drawn_n;
static int g_commits;
static uint32_t g_last_mode;
static int g_out_of_box;

static void M_CClear(void* h, void* c, uint8_t l) {
    (void)h; (void)c; (void)l;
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
    int kind = 0;
    if (f == g_body_font) {
        kind = 1;
    } else if (f == g_head_font) {
        kind = 2;
    }
    if (g_drawn_n < 2000) {
        Drawn* d = &g_drawn[g_drawn_n++];
        snprintf(d->text, sizeof(d->text), "%s", t != NULL ? t : "");
        d->x = x;
        d->y = y;
        d->kind = kind;
    }
    if (kind != 0 && g_screen == SCR_ARTICLE) {
        int32_t lh = (kind == 2) ? g_layout.head_h : g_layout.line_h;
        if (y < BODY_TOP - 1 || y + lh > BODY_BOTTOM + 1) {
            ++g_out_of_box;
        }
    }
}
static void M_CBlit(void* h, void* c, const mos_bitmap_t* b, int32_t x, int32_t y, uint8_t t) {
    (void)h; (void)c; (void)b; (void)x; (void)y; (void)t;
}
static void M_CCommit(void* h, void* c) { (void)h; (void)c; ++g_commits; }

/* ---------------------------------------------------------------- storage */

typedef struct {
    char name[64];
    char* data;
    int size;
    int cap;
    int pos;
    bool used;
} MFile;

static MFile g_files[64];
static int g_dir_creates;

static MFile* FindFile(const char* name) {
    for (int i = 0; i < 64; ++i) {
        if (g_files[i].used && strcmp(g_files[i].name, name) == 0) {
            return &g_files[i];
        }
    }
    return NULL;
}
static MFile* MakeFile(const char* name) {
    for (int i = 0; i < 64; ++i) {
        if (!g_files[i].used) {
            g_files[i].used = true;
            snprintf(g_files[i].name, sizeof(g_files[i].name), "%s", name);
            g_files[i].data = NULL;
            g_files[i].size = 0;
            g_files[i].cap = 0;
            g_files[i].pos = 0;
            return &g_files[i];
        }
    }
    return NULL;
}
static void FreeFile(MFile* f) {
    if (f != NULL) {
        free(f->data);
        memset(f, 0, sizeof(*f));
    }
}

static void* M_FOpen(void* h, const char* p, uint32_t flags) {
    (void)h;
    MFile* f = FindFile(p);
    if (f == NULL) {
        if ((flags & (MOS_FILE_WRITE | MOS_FILE_CREATE)) == 0) {
            return NULL;
        }
        f = MakeFile(p);
        if (f == NULL) {
            return NULL;
        }
    }
    if (flags & MOS_FILE_TRUNCATE) {
        f->size = 0;
    }
    f->pos = (flags & MOS_FILE_APPEND) ? f->size : 0;
    return f;
}
static int32_t M_FRead(void* h, void* fp, void* b, uint32_t n) {
    (void)h;
    MFile* f = (MFile*)fp;
    if (f == NULL) return -1;
    int left = f->size - f->pos;
    if (left <= 0) return 0;
    if ((int)n > left) n = (uint32_t)left;
    memcpy(b, f->data + f->pos, n);
    f->pos += (int)n;
    return (int32_t)n;
}
static int32_t M_FWrite(void* h, void* fp, const void* b, uint32_t n) {
    (void)h;
    MFile* f = (MFile*)fp;
    if (f == NULL) return -1;
    if (f->pos + (int)n > f->cap) {
        int cap = f->pos + (int)n + 256;
        f->data = (char*)realloc(f->data, (size_t)cap);
        f->cap = cap;
    }
    memcpy(f->data + f->pos, b, n);
    f->pos += (int)n;
    if (f->pos > f->size) f->size = f->pos;
    return (int32_t)n;
}
static int32_t M_FSeek(void* h, void* fp, int64_t o, int w) {
    (void)h;
    MFile* f = (MFile*)fp;
    if (f == NULL) return -1;
    if (w == 0) f->pos = (int)o;
    else if (w == 1) f->pos += (int)o;
    else f->pos = f->size + (int)o;
    if (f->pos < 0) f->pos = 0;
    return 0;
}
static int64_t M_FSize(void* h, void* fp) { (void)h; return ((MFile*)fp)->size; }
static void M_FClose(void* h, void* fp) { (void)h; (void)fp; }
static mos_result_t M_FTrunc(void* h, const char* p, int64_t size) {
    (void)h;
    MFile* f = FindFile(p);
    if (f == NULL) return MOS_ERR_IO;
    if (size < f->size) f->size = (int)size;
    return MOS_OK;
}
static mos_result_t M_FRemove(void* h, const char* p) {
    (void)h;
    MFile* f = FindFile(p);
    if (f != NULL) FreeFile(f);
    return MOS_OK;
}
static mos_result_t M_FRename(void* h, const char* a, const char* b) {
    (void)h;
    if (g_fail_rename) {
        return MOS_ERR_IO;
    }
    MFile* f = FindFile(a);
    if (f == NULL) return MOS_ERR_IO;
    MFile* dest = FindFile(b);
    if (dest != NULL && dest != f) {
        FreeFile(dest);
    }
    snprintf(f->name, sizeof(f->name), "%s", b);
    return MOS_OK;
}
static int32_t M_DirList(void* h, const char* p, void* o, uint32_t n) {
    (void)h;
    char* b = (char*)o;
    if (b == NULL || n < 8) return MOS_ERR_INVALID;
    const char* pre = NULL;
    if (p != NULL && strcmp(p, "sd/wikipedia") == 0) {
        pre = "sd/wikipedia/";
    } else if (p != NULL && strcmp(p, "packs") == 0) {
        pre = "packs/";
    } else {
        b[0] = '\0';
        return 0;
    }
    int at = 0;
    at += snprintf(b + at, n - (uint32_t)at, "[");
    bool first = true;
    size_t plen = strlen(pre);
    for (int i = 0; i < 64; ++i) {
        if (!g_files[i].used || strncmp(g_files[i].name, pre, plen) != 0) continue;
        const char* nm = g_files[i].name + plen;
        if (strchr(nm, '/') != NULL) continue;
        int k = snprintf(b + at, n - (uint32_t)at,
                         "%s{\"name\":\"%s\",\"type\":\"file\",\"size\":%d}",
                         first ? "" : ",", nm, g_files[i].size);
        if (k < 0 || (uint32_t)(at + k) >= n) return MOS_ERR_NOMEM;
        at += k;
        first = false;
    }
    if (at + 2 > (int)n) return MOS_ERR_NOMEM;
    b[at++] = ']';
    b[at] = '\0';
    return at;
}
static mos_result_t M_Shared(void* h, const char* p, void* b, uint32_t n, uint32_t* r) {
    (void)h; (void)p; (void)b; (void)n;
    if (r != NULL) *r = 0;
    return MOS_OK;
}

/* ---------------------------------------------------------------- settings */

static char g_set_keys[64][64];
static char g_set_vals[64][256];
static int g_set_count;

static int SetIndex(const char* key) {
    for (int i = 0; i < g_set_count; ++i) {
        if (strcmp(g_set_keys[i], key) == 0) return i;
    }
    return -1;
}
static bool M_SetGet(void* h, const char* key, char* out, uint32_t cap) {
    (void)h;
    int i = SetIndex(key);
    if (i < 0) {
        if (cap > 0) out[0] = '\0';
        return false;
    }
    snprintf(out, cap, "%s", g_set_vals[i]);
    return true;
}
static bool M_SetSet(void* h, const char* key, const char* v) {
    (void)h;
    int i = SetIndex(key);
    if (i < 0) {
        if (g_set_count >= 64) return false;
        i = g_set_count++;
        snprintf(g_set_keys[i], sizeof(g_set_keys[i]), "%s", key);
    }
    snprintf(g_set_vals[i], sizeof(g_set_vals[i]), "%s", v != NULL ? v : "");
    return true;
}

/* ------------------------------------------------------------------ clock */

static int64_t g_now = 1797202600; /* 2026-12-11 (UTC) */
static int64_t M_Time(void* h) { (void)h; return g_now; }
static int32_t M_Battery(void* h) { (void)h; return 88; }
static void M_Notify(void* h, const char* t, const char* x) { (void)h; (void)t; (void)x; }
static void M_Vibrate(void* h, uint32_t ms) { (void)h; (void)ms; }
static void M_KeepAwake(void* h, bool on) { (void)h; (void)on; }
static void M_Exit(void* h, int32_t c) { (void)h; (void)c; }

/* ------------------------------------------------------------------ tasks */

static void* M_TaskSpawn(void* h, void (*fn)(void*), void* a, const char* n, uint32_t s, int32_t p) {
    (void)h; (void)fn; (void)a; (void)n; (void)s; (void)p;
    return NULL;
}
static void M_TaskJoin(void* h, void* t) { (void)h; (void)t; }
static void* M_Mutex(void* h) { (void)h; return NULL; }
static bool M_Lock(void* h, void* m, uint32_t t) { (void)h; (void)m; (void)t; return true; }
static void M_Unlock(void* h, void* m) { (void)h; (void)m; }
static void M_Sleep(void* h, uint32_t ms) { (void)h; (void)ms; }

/* ------------------------------------------------------------- fake wiki */

static bool g_offline;
static int g_force_status;   /* non-zero: every request fails with this HTTP code */
static int g_http_count;
static char g_last_url[1200];
static char g_last_headers[400];
static bool g_seen_summary;
static bool g_seen_extract;
static bool g_seen_search;

static char g_article[12000];
static char g_article_esc[24000];

static void BuildArticle(void) {
    int n = 0;
    n += snprintf(g_article + n, sizeof(g_article) - n,
                  "Linked Topic is another article in this test wiki. "
                  "Albert Einstein (14 March 1879 - 18 April 1955) was a German-born theoretical physicist. "
                  "He is best known for developing the theory of relativity, one of the two pillars of modern "
                  "physics. His mass-energy equivalence formula was described in 1905.\n\n");
    for (int i = 0; i < 5; ++i) {
        n += snprintf(g_article + n, sizeof(g_article) - n,
                      "Paragraph %d of the lead describes how Einstein lived and worked while the century "
                      "turned, how he moved between universities and countries, and how his letters, lectures "
                      "and notebooks record the slow construction of a new picture of space and time. "
                      "The sentence is deliberately long so the paginator has to wrap it many times.\n\n",
                      i + 1);
    }
    n += snprintf(g_article + n, sizeof(g_article) - n, "== Life ==\n");
    for (int i = 0; i < 5; ++i) {
        n += snprintf(g_article + n, sizeof(g_article) - n,
                      "The life section %d follows the family, the schools and the patent office: a steady "
                      "stream of ordinary prose that has to be laid out with real metrics, never guessed, "
                      "so that no line is clipped at the edge of the column on the panel.\n\n",
                      i + 1);
    }
    n += snprintf(g_article + n, sizeof(g_article) - n, "=== 1905 ===\n");
    for (int i = 0; i < 4; ++i) {
        n += snprintf(g_article + n, sizeof(g_article) - n,
                      "In 1905 he published four papers. Item %d remains important for the history of the "
                      "subject and for the way the article is paginated across several readings on an "
                      "electronic ink panel.\n\n",
                      i + 1);
    }
    n += snprintf(g_article + n, sizeof(g_article) - n, "== References ==\n");
    for (int i = 0; i < 3; ++i) {
        n += snprintf(g_article + n, sizeof(g_article) - n,
                      "Reference %d points at a long citation that the reader can skip without losing the "
                      "thread of the text.\n\n",
                      i + 1);
    }
}

static void JsonEscape(const char* in, char* out, int cap) {
    int w = 0;
    for (const char* p = in; *p != 0 && w < cap - 8; ++p) {
        if (*p == '"' || *p == '\\') {
            out[w++] = '\\';
            out[w++] = *p;
        } else if (*p == '\n') {
            out[w++] = '\\';
            out[w++] = 'n';
        } else if (*p == '\t') {
            out[w++] = '\\';
            out[w++] = 't';
        } else {
            out[w++] = *p;
        }
    }
    out[w] = '\0';
}

static int MakeArticleJson(char* out, int cap, const char* title) {
    JsonEscape(g_article, g_article_esc, sizeof(g_article_esc));
    return snprintf(out, cap,
                    "{\"batchcomplete\":\"\",\"query\":{\"pages\":{\"736\":{\"pageid\":736,\"ns\":0,"
                    "\"title\":\"%s\",\"extract\":\"%s\","
                    "\"links\":[{\"ns\":0,\"title\":\"Linked Topic\"},{\"ns\":0,\"title\":\"Alpha Article\"}]}}}}",
                    title, g_article_esc);
}

static int MakeSummaryJson(char* out, int cap, const char* title) {
    return snprintf(out, cap,
                    "{\"type\":\"standard\",\"title\":\"%s\",\"description\":\"German-born theoretical "
                    "physicist (1879-1955)\",\"thumbnail\":{\"source\":\"https://img.example/x.jpg\","
                    "\"width\":320,\"height\":400},\"extract\":\"Lead only.\"}",
                    title);
}

static int MakeRandomJson(char* out, int cap) {
    return snprintf(out, cap,
                    "{\"batchcomplete\":\"\",\"query\":{\"pages\":{\"501\":{\"pageid\":501,\"ns\":0,"
                    "\"title\":\"Random Topic\",\"extract\":\"Random Topic is a short introduction to the "
                    "suggestion card. It mentions Albert Einstein.\","
                    "\"links\":[{\"ns\":0,\"title\":\"Albert Einstein\"},{\"ns\":0,\"title\":\"Linked Topic\"}]}}}}");
}

static void UrlDecode(const char* in, int len, char* out, int cap) {
    int w = 0;
    for (int i = 0; i < len && w < cap - 1; ++i) {
        if (in[i] == '%' && i + 2 < len) {
            int hi = in[i + 1], lo = in[i + 2];
            int hv = (hi >= '0' && hi <= '9') ? hi - '0' : ((hi >= 'A' && hi <= 'F') ? hi - 'A' + 10 : -1);
            int lv = (lo >= '0' && lo <= '9') ? lo - '0' : ((lo >= 'A' && lo <= 'F') ? lo - 'A' + 10 : -1);
            if (hv >= 0 && lv >= 0) {
                out[w++] = (char)((hv << 4) | lv);
                i += 2;
                continue;
            }
        }
        out[w++] = in[i] == '+' ? ' ' : in[i];
    }
    out[w] = '\0';
}

static void UrlParam(const char* url, const char* key, char* out, int cap) {
    out[0] = '\0';
    if (url == NULL || key == NULL) {
        return;
    }
    const char* p = strstr(url, key);
    if (p == NULL) {
        return;
    }
    p += strlen(key);
    int len = 0;
    while (p[len] != '\0' && p[len] != '&') {
        ++len;
    }
    UrlDecode(p, len, out, cap);
}

static int32_t Deliver(const char* body, void (*cb)(void*, const uint8_t*, uint32_t), void* ctx) {
    int32_t len = (int32_t)strlen(body);
    if (cb != NULL) {
        int32_t at = 0;
        while (at < len) {
            int32_t n = len - at;
            if (n > 7) n = 7;
            cb(ctx, (const uint8_t*)body + at, (uint32_t)n);
            at += n;
        }
    }
    return 200;
}

static int32_t M_Http(void* h, const char* method, const char* url, const char* headers,
                      const uint8_t* body, uint32_t len, void (*cb)(void*, const uint8_t*, uint32_t),
                      void* ctx) {
    (void)h; (void)method; (void)body; (void)len;
    ++g_http_count;
    snprintf(g_last_url, sizeof(g_last_url), "%s", url != NULL ? url : "");
    snprintf(g_last_headers, sizeof(g_last_headers), "%s", headers != NULL ? headers : "");
    printf("    http: %s\n", g_last_url);

    if (g_offline) {
        return MOS_ERR_IO;
    }
    if (g_force_status != 0) {
        return g_force_status;
    }
    if (url == NULL) {
        return MOS_ERR_INVALID;
    }
    if (strstr(url, "generator=random") != NULL) {
        static char json[2048];
        MakeRandomJson(json, sizeof(json));
        return Deliver(json, cb, ctx);
    }
    if (strstr(url, "srsearch=Malformed") != NULL) {
        static const char* broken = "{\"query\":";
        return Deliver(broken, cb, ctx);
    }
    if (strstr(url, "srsearch=RateLimit") != NULL) {
        return 429;
    }
    if (strstr(url, "/page/summary/RateLimit") != NULL) {
        return 429;
    }
    if (strstr(url, "srsearch=Empty") != NULL) {
        static const char* empty = "{\"batchcomplete\":\"\",\"query\":{\"searchinfo\":{\"totalhits\":0},\"search\":[]}}";
        return Deliver(empty, cb, ctx);
    }
    if (strstr(url, "list=search") != NULL) {
        g_seen_search = true;
        static char json[4096];
        if (strstr(url, "srsearch=Missing") != NULL) {
            snprintf(json, sizeof(json),
                     "{\"batchcomplete\":\"\",\"query\":{\"search\":[{\"title\":\"Missing\","
                     "\"snippet\":\"A <span class=\\\"searchmatch\\\">missing</span> page.\"}]}}");
        } else {
            snprintf(json, sizeof(json),
                     "{\"batchcomplete\":\"\",\"query\":{\"search\":["
                     "{\"title\":\"Albert Einstein\",\"snippet\":\"<span class=\\\"searchmatch\\\">Albert"
                     "</span> Einstein was a German-born &quot;theoretical&quot; physicist&#39;s theorist.\"},"
                     "{\"title\":\"A &amp; B\",\"snippet\":\"A &amp; B &#39;quoted&#39; &lt;tag&gt;\"}]}}");
        }
        return Deliver(json, cb, ctx);
    }
    if (strstr(url, "/api/rest_v1/page/summary/") != NULL) {
        g_seen_summary = true;
        if (strstr(url, "Missing") != NULL || strstr(url, "NotFound") != NULL) {
            return 404;
        }
        static char json[1024];
        char title[WIKI_TITLE_MAX];
        const char* sp = strstr(url, "/page/summary/");
        int sl = 0;
        if (sp != NULL) {
            sp += 14;
            while (sp[sl] != '\0' && sp[sl] != '?') {
                ++sl;
            }
        }
        UrlDecode(sp != NULL ? sp : "", sl, title, (int)sizeof(title));
        if (strstr(url, "/page/summary/Malformed") != NULL) {
            snprintf(title, sizeof(title), "Malformed");
        }
        MakeSummaryJson(json, sizeof(json), title);
        return Deliver(json, cb, ctx);
    }
    if (strstr(url, "prop=extracts") != NULL) {
        g_seen_extract = true;
        static char json[30000];
        if (strstr(url, "titles=Missing") != NULL) {
            snprintf(json, sizeof(json),
                     "{\"batchcomplete\":\"\",\"query\":{\"pages\":{\"-1\":{\"title\":\"Missing\","
                     "\"missing\":\"\"}}}}");
            return Deliver(json, cb, ctx);
        }
        if (strstr(url, "titles=NotFound") != NULL) {
            return 404;
        }
        if (strstr(url, "titles=Malformed") != NULL) {
            static const char* broken = "{\"query\":";
            return Deliver(broken, cb, ctx);
        }
        char title[WIKI_TITLE_MAX];
        UrlParam(url, "titles=", title, (int)sizeof(title));
        if (title[0] == '\0') {
            snprintf(title, sizeof(title), "Albert Einstein");
        }
        MakeArticleJson(json, sizeof(json), title);
        return Deliver(json, cb, ctx);
    }
    return 404;
}

static int32_t M_HttpEx(void* h, const char* method, const char* url, const char* headers,
                        const uint8_t* body, uint32_t len, uint32_t timeout, int32_t* status,
                        void (*cb)(void*, const uint8_t*, uint32_t), void* ctx) {
    (void)timeout;
    int32_t rc = M_Http(h, method, url, headers, body, len, cb, ctx);
    if (status != NULL) {
        *status = rc >= 100 ? rc : 0;
    }
    return rc >= 100 ? 0 : rc;
}

static void M_DisplayRefresh(void* h, uint32_t mode) {
    (void)h;
    g_last_mode = mode;
}

static int32_t M_DirCreate(void* h, const char* p) {
    (void)h;
    ++g_dir_creates;
    (void)p;
    return MOS_OK;
}
static int32_t M_SharedAt(void* h, const char* p, int64_t o, void* b, uint32_t n, uint32_t* r) {
    (void)h; (void)p; (void)o; (void)b; (void)n;
    if (r) *r = 0;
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
            MOS_CAP_STORAGE | MOS_CAP_NET | MOS_CAP_NOTIFY | MOS_CAP_DIALOGS | MOS_CAP_SECRETS,
    .language = "en-US",
    .width = 684,
    .height = 1216,
    .host_context = NULL,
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

/* ------------------------------------------------------------------- tools */

static void Check(bool ok, const char* what) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) {
        ++g_failures;
    }
}

static W* FindButton(const char* text) {
    W* found = NULL;
    for (int i = 0; i < g_wn; ++i) {
        if (g_w[i].live && strcmp(g_w[i].kind, "button") == 0 && strstr(g_w[i].text, text) != NULL) {
            found = &g_w[i];
        }
    }
    return found;
}

static W* FindLive(const char* kind) {
    W* found = NULL;
    for (int i = 0; i < g_wn; ++i) {
        if (g_w[i].live && strcmp(g_w[i].kind, kind) == 0) {
            found = &g_w[i];
        }
    }
    return found;
}

static W* QueryArea(void) { return FindLive("text_area"); }

static void TapButton(const char* text) {
    W* b = FindButton(text);
    Check(b != NULL, text);
    if (b != NULL && b->cb != NULL) {
        b->cb(b, MOS_EVENT_CLICK, NULL, b->ctx);
    }
}

static void SetQuery(const char* text) {
    W* a = QueryArea();
    Check(a != NULL, "query field exists");
    if (a != NULL) {
        snprintf(a->text, sizeof(a->text), "%s", text);
        if (a->cb != NULL) {
            a->cb(a, MOS_EVENT_CHANGED, NULL, a->ctx);
        }
    }
}

static void TapRow(int index) {
    W* list = FindLive("list");
    Check(list != NULL, "list exists");
    if (list != NULL && list->cb != NULL) {
        int32_t idx = index;
        list->cb(list, MOS_EVENT_CLICK, &idx, list->ctx);
    }
}

static void TapRowContaining(const char* needle) {
    for (int i = 0; i < g_mock_row_count; ++i) {
        if (strstr(g_rows[i], needle) != NULL) {
            TapRow(i);
            return;
        }
    }
    Check(false, "row containing the requested text exists");
}

static bool AnyLabel(const char* needle) {
    for (int i = 0; i < g_wn; ++i) {
        if (g_w[i].live && strcmp(g_w[i].kind, "label") == 0 && strstr(g_w[i].text, needle) != NULL) {
            return true;
        }
    }
    return false;
}

static bool RowContains(const char* needle) {
    for (int i = 0; i < g_mock_row_count; ++i) {
        if (strstr(g_rows[i], needle) != NULL) {
            return true;
        }
    }
    return false;
}

static bool DrawnContains(const char* needle) {
    for (int i = 0; i < g_drawn_n; ++i) {
        if (strstr(g_drawn[i].text, needle) != NULL) {
            return true;
        }
    }
    return false;
}

static int DrawnCountKind(int kind) {
    int n = 0;
    for (int i = 0; i < g_drawn_n; ++i) {
        if (g_drawn[i].kind == kind) ++n;
    }
    return n;
}

static bool FileExists(const char* name) { return FindFile(name) != NULL; }

static bool FileHas(const char* name, const char* needle) {
    MFile* f = FindFile(name);
    if (f == NULL || f->data == NULL) {
        return false;
    }
    char* tmp = (char*)malloc((size_t)f->size + 1);
    memcpy(tmp, f->data, (size_t)f->size);
    tmp[f->size] = '\0';
    bool ok = strstr(tmp, needle) != NULL;
    free(tmp);
    return ok;
}

static void SendKey(mos_key_t key) {
    W* w = (W*)g_focus;
    if (w == NULL || w->cb == NULL) {
        return;
    }
    mos_key_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.key = key;
    w->cb(w, MOS_EVENT_KEY, &ev, w->ctx);
}

static void TapCanvas(int x, int y) {
    W* c = FindLive("canvas");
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
    ev.time_ms = (uint32_t)(g_now * 1000);
    c->cb(c, MOS_EVENT_TOUCH, &ev, c->ctx);
}

static void Advance(int32_t seconds) { g_now += seconds; }

static void SwipeCanvas(int x0, int y0, int x1, int y1) {
    W* c = FindLive("canvas");
    Check(c != NULL, "canvas exists");
    if (c == NULL || c->cb == NULL) {
        return;
    }
    mos_touch_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.phase = MOS_TOUCH_UP;
    ev.x = x1;
    ev.y = y1;
    ev.start_x = x0;
    ev.start_y = y0;
    ev.fingers = 1;
    ev.time_ms = (uint32_t)(g_now * 1000);
    c->cb(c, MOS_EVENT_TOUCH, &ev, c->ctx);
}

static W* FindButtonExact(const char* text) {
    W* found = NULL;
    for (int i = 0; i < g_wn; ++i) {
        if (g_w[i].live && strcmp(g_w[i].kind, "button") == 0 && strcmp(g_w[i].text, text) == 0) {
            found = &g_w[i];
        }
    }
    return found;
}

static bool TapArticleLink(const char* title) {
    for (int k = 0; k < g_links.count; ++k) {
        const WikiLinkSpan* sp = &g_links.spans[k];
        if (strcmp(wl_title(&g_links, sp), title) != 0) {
            continue;
        }
        for (int i = 0; i < g_line_count; ++i) {
            if (sp->start >= g_line_off[i] && sp->start < g_line_off[i] + g_line_len[i]) {
                int32_t x = MARGIN + (sp->start - g_line_off[i]) * 8 + 4;
                int32_t y = g_line_y[i] + 4;
                TapCanvas(x, y);
                return true;
            }
        }
    }
    return false;
}

static bool ArticleLinkTitle(const char* title) {
    for (int k = 0; k < g_links.count; ++k) {
        if (strcmp(wl_title(&g_links, &g_links.spans[k]), title) == 0) {
            return true;
        }
    }
    return false;
}

static void SeedFile(const char* name, const void* data, int len) {
    MFile* f = FindFile(name);
    if (f == NULL) {
        f = MakeFile(name);
    }
    if (f == NULL) {
        return;
    }
    f->data = (char*)malloc((size_t)len);
    if (f->data == NULL) {
        return;
    }
    memcpy(f->data, data, (size_t)len);
    f->size = len;
    f->cap = len;
    f->pos = 0;
}

/* Optional packs built by tools/make_offline_pack.py in test/run.sh. */
static void SeedPackEnv(const char* env, const char* dest) {
    const char* path = getenv(env);
    if (path == NULL || path[0] == '\0') {
        return;
    }
    FILE* fp = fopen(path, "rb");
    if (fp == NULL) {
        return;
    }
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz <= 0) {
        fclose(fp);
        return;
    }
    char* buf = (char*)malloc((size_t)sz);
    if (buf == NULL) {
        fclose(fp);
        return;
    }
    size_t got = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    if (got != (size_t)sz) {
        free(buf);
        return;
    }
    MFile* f = MakeFile(dest);
    if (f == NULL) {
        free(buf);
        return;
    }
    f->data = buf;
    f->size = (int)sz;
    f->cap = (int)sz;
    f->pos = 0;
}

/* -------------------------------------------------------------------- main */

int main(void) {
    char* argv[1] = {(char*)&g_api};
    BuildArticle();
    SeedPackEnv("WIKI_TEST_PACK", "sd/wikipedia/fr.moswiki");
    SeedPackEnv("WIKI_TEST_PACK2", "packs/it.moswiki");
    SeedFile("sd/wikipedia/bad.moswiki", "not a wikipedia pack at all", 29);
    printf("wikipedia host test: ABI %d %dx%d\n", MOS_ABI_VERSION, g_api.width, g_api.height);

    /* ---------------------------------------------------------- start */
    int rc = mos_app_main(1, argv);
    Check(rc == 0, "mos_app_main returns 0");
    Check(AnyLabel("Wikipedia"), "text masthead when bitmap is unavailable");
    Check(AnyLabel("The Free Encyclopedia"), "masthead tagline");
    Check(FindLive("canvas") != NULL, "home shows the suggestion canvas");
    Check(DrawnContains("SUGGESTED ARTICLE"), "home names the suggested article");
    Check(DrawnContains("Random Topic"), "home draws the suggested article title");
    Check(g_sugg.valid && strcmp(g_sugg.title, "Random Topic") == 0, "online suggestion parsed");
    Check(g_sugg.link_count == 2 && strcmp(g_sugg.links[0], "Albert Einstein") == 0,
          "suggestion links parsed");
    Check(DrawnContains("Albert Einstein") && DrawnContains("Linked Topic"),
          "home draws links to other articles");
    Check(FindButton("Search") != NULL, "Search button");
    Check(FindButton("History") != NULL, "home offers History");
    TapButton("History");
    Check(RowContains("No saved articles"), "empty recent state is text-first");
    TapButton("Clear");
    Check(FindLive("canvas") != NULL, "Clear returns to the home card");
    Check(FindButton("English / en") != NULL, "Edition button");
    Check(g_dir_creates >= 1, "cache directory created");
    Check(g_http_count == 1, "one request for the home suggestion");

    /* home swipe + card open */
    Advance(1);
    SwipeCanvas(80, 80, 260, 82);
    Check(g_sugg_seq == 1, "swipe right advances to the next suggestion");
    Check(g_http_count == 2, "next suggestion is one request");
    Advance(1);
    TapCanvas(g_home_card_rect.x + 20, g_home_card_rect.y + 20);
    Check(strcmp(g_art.title, "Random Topic") == 0, "tapping the card opens the suggested article");
    Check(g_http_count == 4, "card open = summary + extract");
    SendKey(MOS_KEY_ESC);
    Check(FindLive("canvas") != NULL && g_screen == SCR_SEARCH, "Esc returns to the home card");

    /* --------------------------------------------------------- search */
    Advance(1);
    int before_search = g_http_count;
    SetQuery("Albert Einstein");
    TapButton("Search");
    Check(g_seen_search, "search request sent");
    Check(strstr(g_last_url, "en.wikipedia.org/w/api.php?action=query&list=search") != NULL,
          "search uses the English Action API");
    Check(strstr(g_last_url, "srsearch=Albert%20Einstein") != NULL, "query is percent-encoded");
    Check(strstr(g_last_url, "format=json") != NULL && strstr(g_last_url, "srlimit=10") != NULL,
          "JSON, 10 results");
    Check(strstr(g_last_headers, "User-Agent: Mos/0.1 (") != NULL, "descriptive User-Agent");
    Check(strstr(g_last_headers, "Accept-Encoding: identity") != NULL, "asks for identity encoding");
    Check(g_http_count == before_search + 1, "exactly one request for a search");
    Check(g_search.count == 2, "two hits parsed");
    Check(RowContains("Albert Einstein\n"), "snippet begins below the title");
    Check(RowContains("Albert Einstein") && RowContains("German-born"), "first hit has title and snippet");
    Check(!RowContains("<span"), "HTML tags stripped from snippets");
    Check(RowContains("theoretical"), "snippet text survives");
    Check(RowContains("A & B 'quoted'"), "entities decoded in a title/snippet");
    Check(g_cache.search_count == 1, "search cached");
    Check(FileExists("cache/s1.txt"), "search cache file written");
    Check(AnyLabel("2 results") && AnyLabel("en.wikipedia.org"), "status reports the result count");

    /* -------------------------------------------------------- article */
    int before_art_open = g_http_count;
    int commits_before = g_commits;
    TapRow(0);
    Check(g_http_count == before_art_open + 2, "open = summary + extract");
    Check(g_seen_summary && g_seen_extract, "both header and text fetched");
    Check(strstr(g_last_url, "prop=extracts%7Clinks&explaintext=1&titles=Albert%20Einstein") != NULL,
          "article uses Action API extracts + links");
    Check(strstr(g_last_url, "redirects=1") != NULL, "redirects followed");
    Check(g_pages >= 3, "article paginated into several pages");
    Check(g_page == 0, "starts on page 1");
    Check(DrawnContains("Linked Topic is another article"), "body text drawn");
    Check(DrawnContains("German-born theoretical physicist"), "description line drawn");
    Check(DrawnContains("image on Wikipedia"), "thumbnail presence reported (not decoded)");
    Check(ArticleLinkTitle("Linked Topic"), "online reply links matched in the body");
    Check(!ArticleLinkTitle("Albert Einstein"), "the article's own title is not linked");
    Check(DrawnContains("Linked Topic"), "linked title is drawn in the article");
    {
        bool heading = false;
        bool markers = false;
        for (int pg = 0; pg < g_pages; ++pg) {
            WikiPage tmp;
            if (!wp_build(&g_layout, g_text, g_text_len, g_page_off[pg], &tmp)) {
                continue;
            }
            for (int i = 0; i < tmp.count; ++i) {
                if (tmp.lines[i].kind == 1) {
                    char line[256];
                    int n = tmp.lines[i].len;
                    if (n > (int)sizeof(line) - 1) n = (int)sizeof(line) - 1;
                    memcpy(line, g_text + tmp.lines[i].off, (size_t)n);
                    line[n] = '\0';
                    if (strstr(line, "Life") != NULL) heading = true;
                    if (strstr(line, "==") != NULL) markers = true;
                }
            }
        }
        Check(heading && !markers, "section heading kept, markers removed");
    }
    Check(DrawnCountKind(1) + DrawnCountKind(2) > 10, "many body lines on the page");
    Check(g_out_of_box == 0, "no body line outside the body box");
    Check(g_commits == commits_before + 1, "one canvas commit per page");
    Check(g_last_mode == MOS_REFRESH_FULL, "new view asks for a full refresh");
    {
        int ai = wc_find_article(&g_cache, "en", "Albert Einstein");
        Check(ai >= 0, "article cached");
        char afile[32] = "cache/a1.txt";
        if (ai >= 0) {
            snprintf(afile, sizeof(afile), "%s", g_cache.art[ai].file);
        }
        Check(FileExists(afile) && FileHas(afile, "body:"), "article cache file written");
        Check(FileHas(afile, "Albert Einstein"), "cache stores the title");
    }

    /* ------------------------------------------- link hop + back/home */
    Advance(1);
    int before_hop = g_http_count;
    Check(TapArticleLink("Linked Topic"), "linked phrase is tappable");
    Check(strcmp(g_art.title, "Linked Topic") == 0, "tapping a link opens its article");
    Check(g_http_count == before_hop + 2, "link open fetches the target article");
    Check(g_hist_n == 1, "link trail remembers the previous article");
    TapCanvas(g_width / 2, g_height / 3);
    Check(FindButtonExact("Previous article") != NULL && FindButtonExact("Home") != NULL,
          "menu offers Previous article and Home");
    TapButton("Previous article");
    Check(strcmp(g_art.title, "Albert Einstein") == 0, "Previous article returns to the source");
    Check(g_hist_n == 0, "back pops the link trail");
    Advance(1);

    /* ----------------------------------------------------- page turns */
    int commits_turn = g_commits;
    SendKey(MOS_KEY_RIGHT);
    Check(g_page == 1, "key right turns the page");
    Check(g_commits == commits_turn + 1, "one commit for the turn");
    Check(g_last_mode == MOS_REFRESH_FAST, "page turn uses fast refresh");
    Check(DrawnContains("2 / "), "header shows the new page number");
    Check(!DrawnContains("Paragraph 1 of the lead"), "page 2 does not repeat page 1's text");

    int guard = 0;
    while (g_page < g_pages - 1 && guard++ < 50) {
        SendKey(MOS_KEY_PAGEDOWN);
    }
    Check(g_page == g_pages - 1, "can page to the end");
    int32_t last_off = g_page_off[g_page];
    SendKey(MOS_KEY_PAGEDOWN);
    Check(g_page == g_pages - 1, "past the end stays on the last page");
    Check(DrawnContains("100%") || g_page_off[g_page] > 0, "progress reaches the end");

    /* menu + saved position */
    TapCanvas(g_width / 2, g_height / 3);
    Check(FindButton("Resume reading") && FindButton("Back to search"),
          "center tap opens the article menu");
    Check(FindButton("Resume reading") != NULL, "menu offers Resume");
    Check(FindButton("Refresh article") != NULL, "menu offers Refresh");
    Check(FindButtonExact("Home") != NULL, "menu offers Home");
    TapButton("Back to search");
    char pos_key[64];
    PosKey(pos_key, (int)sizeof(pos_key));
    int pi = SetIndex(pos_key);
    Check(pi >= 0, "reading position written to settings");
    Check(pi >= 0 && atoi(g_set_vals[pi]) == last_off, "saved offset is the current page start");
    Check(RowContains("Albert Einstein"), "search results are still there after Back");

    /* -------------------------------------------------------- offline */
    g_offline = true;
    Advance(1);
    TapButton("History");
    Check(RowContains("Albert Einstein") && RowContains("saved"), "recent list shows the saved article");
    TapRowContaining("Albert Einstein");
    Check(g_art_offline, "offline open uses the cached copy");
    Check(g_page == wp_page_at(g_page_off, g_pages, last_off), "reading position restored offline");
    Check(DrawnContains("Saved copy"), "reader labels the offline copy");
    Check(strncmp(g_text, "Linked Topic is another", 23) == 0, "cached text is intact");
    Check(DrawnCountKind(1) + DrawnCountKind(2) > 0, "cached page still has text");
    TapCanvas(g_width / 2, g_height / 3);
    Check(AnyLabel("Offline copy"), "menu says the copy is offline");
    TapButton("Back to search");

    SetQuery("Albert Einstein");
    TapButton("Search");
    Check(AnyLabel("Saved results"), "offline search replays the cached result set");
    Check(RowContains("Albert Einstein"), "cached hits shown");
    Advance(1);
    SetQuery("Nothing here");
    TapButton("Search");
    Check(AnyLabel("No network") || AnyLabel("Recent lists saved articles"), "offline state is explicit");
    Check(RowContains("Albert Einstein"), "falls back to saved articles");
    g_offline = false;

    /* ------------------------------------------- relaunch persistence */
    g_offline = true;
    g_wn = 0; /* fresh process: same app storage and settings, new widgets */
    g_focus = NULL;
    int rc2 = mos_app_main(1, argv);
    Check(rc2 == 0, "relaunch returns 0");
    Check(FindButton("English / en") != NULL, "edition survives relaunch");
    Check(FindLive("canvas") != NULL, "relaunch shows the home suggestion card");
    TapButton("History");
    Check(RowContains("Albert Einstein") && RowContains("saved"), "saved article list survives relaunch");
    Advance(1);
    SetQuery("Albert Einstein");
    TapButton("Search");
    Check(AnyLabel("Saved results"), "saved search survives relaunch");
    TapRow(0);
    Check(g_art_offline, "saved article opens offline after relaunch");
    Check(g_page == wp_page_at(g_page_off, g_pages, last_off), "reading position survives relaunch");
    Check(DrawnContains("Saved copy"), "reader still labels the relaunched copy");
    SendKey(MOS_KEY_ESC);
    Check(FindButton("English / en") != NULL, "Esc returns to search after relaunch");
    g_offline = false;

    /* ------------------------------------------------ clear and empty */
    Advance(1);
    TapButton("Clear");
    {
        W* qa = QueryArea();
        Check(qa != NULL && qa->text[0] == '\0', "Clear empties the query field");
    }
    Check(DrawnContains("SUGGESTED ARTICLE"), "Clear returns to the home card");
    TapButton("History");
    Check(RowContains("Albert Einstein"), "History returns to the saved-article list");
    TapButton("Clear");
    int before_empty = g_http_count;
    TapButton("Search");
    Check(g_http_count == before_empty, "empty query after Clear sends no request");
    Check(AnyLabel("Type a topic first"), "empty query asks for a topic");
    SetQuery("Empty");
    TapButton("Search");
    Check(RowContains("No results"), "empty result set has a clear row");
    Check(AnyLabel("0 results"), "empty result set reports zero results");

    /* -------------------------------------- failed fetch with cache */
    Advance(1);
    g_force_status = 500;
    int before_fail = g_http_count;
    OpenArticle("Albert Einstein", "en");
    Check(g_http_count == before_fail + 2, "a failed article open tries both requests");
    Check(g_art_offline, "HTTP 500 falls back to the saved copy");
    Check(strstr(g_art_status, "HTTP 500") != NULL, "fallback names the server error");
    Check(DrawnContains("Saved copy"), "failed-fetch fallback still labels the copy");
    g_force_status = 0;
    SendKey(MOS_KEY_ESC);

    /* --------------------------------------- missing offline article */
    g_offline = true;
    Advance(1);
    OpenArticle("NoSavedCopy", "en");
    Check(AnyLabel("Can't open this article"), "offline missing article gets an error state");
    Check(AnyLabel("No network (offline)"), "offline missing article explains no network");
    Check(FindButton("Retry") != NULL && FindButton("Back to search") != NULL,
          "offline missing article offers Retry/Back");
    TapButton("Back to search");
    g_offline = false;

    /* ------------------------------------------- malformed JSON */
    Advance(1);
    SetQuery("Malformed");
    TapButton("Search");
    Check(AnyLabel("Unreadable reply from Wikipedia."), "malformed search JSON is an explicit failure");
    Check(!AnyLabel("OK"), "malformed search JSON is not reported as OK");
    Check(RowContains("Albert Einstein"), "malformed search falls back to saved articles");
    Advance(1);
    OpenArticle("Malformed", "en");
    Check(AnyLabel("Can't open this article"), "malformed article JSON gets an error state");
    Check(AnyLabel("Unreadable reply from Wikipedia."), "malformed article JSON is named");
    TapButton("Back to search");

    /* ------------------------------------------------------- 429 + 429 */
    Advance(1);
    SetQuery("RateLimit");
    TapButton("Search");
    Check(AnyLabel("rate limit"), "429 named as a rate limit");
    Check(AnyLabel("429") && AnyLabel("Retry in 30"), "backoff starts at 30 s and says so");
    Check(g_rate.block_until_s > g_now - 2, "cooldown recorded");
    Check(g_rate.backoff_s == 30, "first backoff is 30 s");
    int before = g_http_count;
    TapButton("Search");
    Check(g_http_count == before, "a second request during cooldown is not sent");
    Check(AnyLabel("Too many requests"), "cooldown message is clear");
    /* A cooldown does not lock the reader out of a saved copy. */
    OpenArticle("Albert Einstein", "en");
    Check(g_http_count == before, "cooldown open uses the cache without a request");
    Check(g_art_offline, "cooldown open falls back to the saved article");
    Check(DrawnContains("Saved copy"), "cooldown fallback labels the saved copy");
    SendKey(MOS_KEY_ESC);
    Advance(31);
    SetQuery("Albert Einstein");
    TapButton("Search");
    Check(g_http_count > before, "search works again after the cooldown");
    Check(g_rate.backoff_s == 0 && g_rate.block_until_s == 0, "success resets the backoff");

    /* A 429 on the article's first request must not send the second. */
    Advance(1);
    int before_open = g_http_count;
    OpenArticle("RateLimit", "en");
    Check(g_http_count == before_open + 1, "an article open stops after the 429 summary");
    Check(g_rate.backoff_s == 30, "article 429 starts the same backoff");
    Check(AnyLabel("rate limit") && AnyLabel("Retry in 30"), "article 429 is explicit");
    TapButton("Back to search");
    Advance(31);

    /* --------------------------------------------------- missing / 404 */
    Advance(1);
    SetQuery("Missing");
    TapButton("Search");
    TapRow(0);
    Check(AnyLabel("Can't open this article"), "missing page gets an error state");
    Check(AnyLabel("No article found"), "message says the article does not exist");
    Check(FindButton("Retry") != NULL && FindButton("Back to search") != NULL, "Retry and Back offered");
    TapButton("Back to search");

    Advance(1);
    OpenArticle("NotFound", "en");
    Check(AnyLabel("Not found (HTTP 404)"), "HTTP 404 has its own message");
    TapButton("Back to search");

    /* --------------------------------------------------------- edition */
    TapButton("English / en");
    Check(strcmp(g_lang, "de") == 0, "edition cycles to German");
    int li = SetIndex("wikipedia.lang");
    Check(li >= 0 && strcmp(g_set_vals[li], "de") == 0, "edition persisted");
    Check(FindButton("Deutsch / de") != NULL, "header shows the new edition");
    Check(AnyLabel("Edition: Deutsch"), "status names it");
    Advance(1);
    SetQuery("Albert Einstein");
    TapButton("Search");
    Check(strstr(g_last_url, "de.wikipedia.org") != NULL, "next request goes to de.wikipedia.org");
    Check(strcmp(g_search.lang, "de") == 0, "results remember their edition");

    /* ----------------------------------------------------------- cache */
    for (int i = 0; i < 11; ++i) {
        char title[32];
        char text[64];
        snprintf(title, sizeof(title), "T%d", i);
        snprintf(text, sizeof(text), "body of T%d", i);
        wc_put_article(&g_cache, "en", title, "d", 1000 + i, text);
    }
    Check(g_cache.art_count == WIKI_CACHE_ARTICLES, "cache holds at most 8 articles");
    WikiCache c2;
    wc_load(&c2);
    Check(c2.art_count == WIKI_CACHE_ARTICLES, "index reloads with 8 entries");
    Check(wc_find_article(&c2, "en", "T10") >= 0, "newest article present after reload");
    Check(wc_find_article(&c2, "en", "T0") < 0 && wc_find_article(&c2, "en", "T2") < 0,
          "oldest articles evicted");
    Check(!FileExists("cache/tmp.txt"), "cache writes leave no temp file behind");
    {
        int t10 = wc_find_article(&g_cache, "en", "T10");
        char t10file[32] = "cache/a4.txt";
        bool atomic_ok = false;
        if (t10 >= 0) {
            snprintf(t10file, sizeof(t10file), "%s", g_cache.art[t10].file);
            g_fail_rename = true;
            int put = wc_put_article(&g_cache, "en", "T10", "new desc", 2000, "new body");
            g_fail_rename = false;
            atomic_ok = (put == -1) && FileHas(t10file, "body of T10") && !FileHas(t10file, "new body") &&
                        !FileExists("cache/tmp.txt");
        }
        Check(atomic_ok, "failed cache rename keeps the old copy and removes the temp");
    }

    /* ----------------------------------------- offline Wikipedia pack */
    Check(wo_pack_count() == 2, "valid packs discovered (sd and app packs; corrupt ignored)");
    Check(wo_available("fr"), "French sd/wikipedia pack available");
    Check(wo_available("it") && wo_pack_for_lang("it") != NULL &&
          strcmp(wo_pack_for_lang("it")->name, "Test Wiki IT") == 0,
          "app-scoped packs/ Italian pack available");
    Check(!wo_available("es"), "edition without a pack stays online");
    Check(wo_pack_for_lang("fr") != NULL && strcmp(wo_pack_for_lang("fr")->lang, "fr") == 0,
          "pack language matches");
    M_SetSet(NULL, "wikipedia.lang", "fr");
    g_wn = 0;
    g_focus = NULL;
    g_offline = true; /* the pack must work with no network at all */
    int rc3 = mos_app_main(1, argv);
    Check(rc3 == 0, "pack relaunch returns 0");
    Check(FindButton("Francais / fr") != NULL, "pack edition selected");
    Check(AnyLabel("Offline pack: Test Wiki"), "search hint names the offline pack");
    int before_pack = g_http_count;
    SetQuery("alpha");
    TapButton("Search");
    Check(g_http_count == before_pack, "offline pack search sends no HTTP request");
    Check(g_search.count >= 1 && RowContains("Alpha Article"), "title prefix finds the article");
    Check(AnyLabel("from offline pack"), "status names offline pack results");
    SetQuery("relativity");
    TapButton("Search");
    Check(g_http_count == before_pack, "full-text search stays offline");
    Check(RowContains("Albert Einstein"), "full-text index finds a body word");
    SetQuery("zqxv");
    TapButton("Search");
    Check(g_http_count == before_pack && RowContains("No results"), "no offline match is clear");
    SetQuery("alpha");
    TapButton("Search");
    TapRow(0);
    Check(g_http_count == before_pack, "opening a pack article sends no request");
    Check(g_art_pack && g_art_offline, "pack article is marked offline pack");
    Check(g_links.count == 0, "v1 pack articles have no inline links");
    Check(DrawnContains("quick brown fox") || DrawnContains("Alpha Article"), "pack body drawn");
    Check(g_pages >= 2, "pack body paginated");
    Check(DrawnContains("Offline pack"), "reader labels the offline pack");
    SendKey(MOS_KEY_RIGHT);
    Check(g_page == 1, "pack article turns a page");
    TapCanvas(g_width / 2, g_height / 3);
    Check(AnyLabel("Offline pack copy"), "article menu says offline pack");
    TapButton("Back to search");
    Check(RowContains("Alpha Article"), "results stay after Back");
    OpenArticle("Missing Topic", "fr");
    Check(g_http_count == before_pack, "missing pack title sends no request");
    Check(AnyLabel("Not in this offline pack"), "missing pack title is named");
    Check(FindButton("Retry") != NULL && FindButton("Back to search") != NULL,
          "missing pack title offers Retry/Back");
    TapButton("Back to search");
    SetQuery("alpha");
    TapButton("Search");
    TapRow(0);
    int expect_page = g_page;
    g_wn = 0;
    g_focus = NULL;
    int rc4 = mos_app_main(1, argv);
    Check(rc4 == 0, "second pack relaunch returns 0");
    SetQuery("alpha");
    TapButton("Search");
    TapRow(0);
    Check(g_art_pack && g_page == expect_page, "pack reading position restored after relaunch");
    Check(g_page == wp_page_at(g_page_off, g_pages, g_art_offset),
          "resumed pack page matches the saved offset");
    SendKey(MOS_KEY_ESC);
    wc_put_article(&g_cache, "fr", "Cache Only", "desc", 1234, "saved body text");
    OpenArticle("Cache Only", "fr");
    Check(g_art_offline && !g_art_pack && strstr(g_art_status, "saved copy") != NULL,
          "missing pack title falls back to the saved copy");
    SendKey(MOS_KEY_ESC);
    TapButton("Francais / fr");
    Check(strcmp(g_lang, "es") == 0, "edition cycles past the pack edition");
    Check(!AnyLabel("Offline pack: Test Wiki"), "no pack hint for an edition without one");
    g_offline = false;

    /* ------------------------------------ v2 pack: home links + link chain */
    M_SetSet(NULL, "wikipedia.lang", "it");
    g_wn = 0;
    g_focus = NULL;
    g_offline = true;
    int before_v2 = g_http_count;
    int rc5 = mos_app_main(1, argv);
    Check(rc5 == 0, "v2 pack relaunch returns 0");
    Check(FindButton("Italiano / it") != NULL, "v2 pack edition selected");
    Check(g_sugg.valid && g_sugg.title[0] != '\0', "v2 pack provides a suggested article");
    Check(g_sugg.link_count >= 1, "v2 pack suggestion carries links");
    Check(g_home_link_count >= 1, "home draws a link row");
    {
        char link_target[WIKI_TITLE_MAX];
        wt_copy(link_target, (int)sizeof(link_target), g_sugg.links[0]);
        Advance(1);
        TapCanvas(g_home_link_rect[0].x + 20, g_home_link_rect[0].y + 10);
        Check(g_art_pack && strcmp(g_art.title, link_target) == 0,
              "tapping a home link opens that article from the pack");
        Check(g_http_count == before_v2, "home link open stays offline");
        Check(g_links.count >= 1, "v2 pack article carries inline link spans");
        char hop_title[WIKI_TITLE_MAX];
        wt_copy(hop_title, (int)sizeof(hop_title), wl_title(&g_links, &g_links.spans[0]));
        Check(TapArticleLink(hop_title), "v2 pack inline link is tappable");
        Check(g_art_pack && strcmp(g_art.title, hop_title) == 0,
              "tapping an inline link opens its pack article");
        Check(g_hist_n == 1, "link trail records the previous pack article");
        Check(g_http_count == before_v2, "link hop stays offline");
        TapCanvas(g_width / 2, g_height / 3);
        TapButton("Previous article");
        Check(strcmp(g_art.title, link_target) == 0, "Previous article returns in the pack");
        TapCanvas(g_width / 2, g_height / 3);
        TapButton("Home");
        Check(g_screen == SCR_SEARCH && FindLive("canvas") != NULL, "Home returns to the suggestion card");
        Check(g_hist_n == 0, "Home clears the link trail");
    }
    g_offline = false;

    /* ----------------------------------------------------- text helpers */
    char buf[64];
    wt_url_encode("a b&c", buf, sizeof(buf));
    Check(strcmp(buf, "a%20b%26c") == 0, "URL encoding");
    wt_url_encode("Gr\xC3\xBC\xC3\x9F" "e", buf, sizeof(buf));
    Check(strcmp(buf, "Gr%C3%BC%C3%9Fe") == 0, "UTF-8 URL encoding");
    wt_html_strip("<b>Hi</b> &amp; &#39;x&#39;", buf, sizeof(buf));
    Check(strcmp(buf, "Hi & 'x'") == 0, "HTML strip + entities");
    wt_plain_text("a\r\n\r\n\r\nb &amp; c", buf, sizeof(buf));
    Check(strcmp(buf, "a\n\nb & c") == 0, "plain text normalisation");
    wt_date(86400, buf, sizeof(buf));
    Check(strcmp(buf, "1970-01-02") == 0, "epoch to date");
    Check(wt_parse_i64("1797202600", 0) == 1797202600LL, "64-bit epoch parse is not clamped");
    long long iv = 0;
    Check(wj_string("\"a\\n\\u00e9\"", buf, sizeof(buf)) && strcmp(buf, "a\n\xC3\xA9") == 0,
          "JSON escapes and UTF-8");
    Check(wj_int(" -42", &iv) && iv == -42, "JSON integer");

    printf("%s (%d failure%s)\n", g_failures == 0 ? "ALL PASS" : "FAILURES", g_failures,
           g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
