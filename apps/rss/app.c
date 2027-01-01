/*
 * RSS Digest for Mos - a finite daily digest, not a feed.
 *
 * Read today's N items, newest first, then the app says "Done for today" and
 * offers nothing else. There is no infinite scroll, no recommendations and no
 * second fetch for the day: the queue is built once from the cached items and
 * the end state has no "more" button.
 *
 * E-ink: every view is a canvas cleared once and committed once; page turns
 * use FAST (CLEAN every 8), new views FULL, the fetch progress PARTIAL.
 * No timers, no background work beyond the one explicit/automatic fetch.
 */
#include "mos_api.h"

#include <string.h>

#include "rss_html.h"
#include "rss_net.h"
#include "rss_store.h"
#include "rss_types.h"
#include "rss_util.h"
#include "rss_xml.h"

#define M 34
#define FONT_BIG 46
#define FONT_TITLE 34
#define FONT_BODY 32
#define FONT_UI 24
#define FONT_SMALL 20

#define ROW_H 96
#define DIGEST_TOP 132
#define BODY_TOP 112
#define BODY_BOTTOM (g_h - 122)

enum {
    SCR_DIGEST = 0,
    SCR_END,
    SCR_EMPTY,
    SCR_READ,
    SCR_FEEDS,
    SCR_SUGGEST,
    SCR_ARCHIVE,
    SCR_SETTINGS,
    SCR_FETCH,
    SCR_LOADING,
};

/* actions for canvas hit rectangles */
enum {
    ACT_NONE = 0,
    ACT_OPEN = 1000,   /* + queue index */
    ACT_KEPT = 2000,   /* + kept index */
    ACT_SUGGEST = 3000,/* + suggestion index */
    ACT_BACK = 100,
    ACT_DONE,
    ACT_KEEP,
    ACT_SKIP,
    ACT_FEEDS,
    ACT_ARCHIVE,
    ACT_SETTINGS,
    ACT_GET,
    ACT_ADDFEEDS,
    ACT_SUGGESTED,
    ACT_PREV,
    ACT_NEXT,
    ACT_DIGEST_PREV,
    ACT_DIGEST_NEXT,
};

typedef struct {
    int x, y, w, h;
    int action;
} Hit;

static const struct mos_api* A;
static void* H;
static void* ROOT;
static int g_w;
static int g_h;

static RssState S;
static int g_screen = SCR_DIGEST;
static char g_notice[160];
static bool g_net_down;

static const void* g_f_big;
static const void* g_f_title;
static const void* g_f_body;
static const void* g_f_ui;
static const void* g_f_small;

static void* g_widgets[64];
static int g_widget_n;
static void* g_canvas;
static void* w_url;
static void* w_url_label;

static Hit g_hits[40];
static int g_hit_n;

static char g_rx[RSS_RX_MAX];
static char g_text[RSS_TEXT_MAX];
static int g_text_len;
static int32_t g_line_off[RSS_LINES_MAX];
static int g_line_count;
static int g_lpp;
static int g_pages;
static int g_page;
static int32_t g_art_off;
static int g_turns;
static int g_turns_saved;
static int g_view_source; /* 0 full text, 1 feed summary, 2 none */

static char g_view_key[RSS_KEY_MAX];
static char g_view_feed[RSS_FEED_NAME_MAX];
static char g_view_title[RSS_TITLE_MAX];
static char g_view_link[RSS_URL_MAX];
static char g_view_summary[RSS_SUMMARY_MAX];
static int32_t g_view_pub;
static int g_view_archive;
static int g_view_index;

static int g_feed_sel = -1;
static int g_digest_page;

/* ------------------------------------------------------------- prototypes */

static void ShowHome(void);
static void ShowDigest(void);
static void ShowEnd(void);
static void ShowEmpty(void);
static void ShowFeeds(void);
static void ShowSuggest(void);
static void ShowArchive(void);
static void ShowSettings(void);
static void ShowReader(void);
static void ShowLoading(void);
static void OpenQueueItem(int index);
static void OpenKeptItem(int index);
static void OnCanvasEvent(void* widget, mos_event_t event, void* data, void* context);
static void OnAddFeed(void* widget, mos_event_t event, void* data, void* context);
static void OnSaveFeed(void* widget, mos_event_t event, void* data, void* context);
static void OnRemoveFeed(void* widget, mos_event_t event, void* data, void* context);
static void OnFetchAll(void* widget, mos_event_t event, void* data, void* context);
static void OnShowSuggest(void* widget, mos_event_t event, void* data, void* context);
static void OnFeedsBack(void* widget, mos_event_t event, void* data, void* context);

/* ---------------------------------------------------------------- basics */

static int32_t Now(void) {
    if (A == NULL || A->time_epoch == NULL) {
        return 0;
    }
    int64_t t = A->time_epoch(H);
    if (t <= 0) {
        return 0;
    }
    if (t > 2000000000LL) {
        t = 2000000000LL;
    }
    return (int32_t)t;
}

static void Refresh(uint32_t mode) {
    if (A != NULL && MOS_HAS_FIELD(A, display_refresh) && A->display_refresh != NULL) {
        A->display_refresh(H, mode);
    }
}

static void Toast(const char* text) {
    if (A != NULL && A->toast != NULL && text != NULL) {
        A->toast(H, text);
    }
}

static void ClearWidgets(void) {
    if (A != NULL && A->destroy != NULL) {
        for (int i = g_widget_n - 1; i >= 0; --i) {
            A->destroy(H, g_widgets[i]);
        }
    }
    g_widget_n = 0;
    g_canvas = NULL;
    w_url = NULL;
    w_url_label = NULL;
}

static void Track(void* w) {
    if (w != NULL && g_widget_n < (int)sizeof(g_widgets) / (int)sizeof(g_widgets[0])) {
        g_widgets[g_widget_n++] = w;
    }
}

static void* MakeCanvas(mos_event_cb cb) {
    ClearWidgets();
    mos_rect_t r = {0, 0, g_w, g_h};
    g_canvas = A->canvas(H, ROOT, r, cb, NULL);
    Track(g_canvas);
    g_hit_n = 0;
    return g_canvas;
}

static void AddHit(int x, int y, int w, int h, int action) {
    if (g_hit_n < (int)(sizeof(g_hits) / sizeof(g_hits[0]))) {
        g_hits[g_hit_n].x = x;
        g_hits[g_hit_n].y = y;
        g_hits[g_hit_n].w = w;
        g_hits[g_hit_n].h = h;
        g_hits[g_hit_n].action = action;
        ++g_hit_n;
    }
}

static int HitAt(int x, int y) {
    for (int i = g_hit_n - 1; i >= 0; --i) {
        Hit* h = &g_hits[i];
        if (x >= h->x && x < h->x + h->w && y >= h->y && y < h->y + h->h) {
            return h->action;
        }
    }
    return ACT_NONE;
}

static void CT(const void* font, int x, int y, const char* text) {
    if (g_canvas != NULL && A->canvas_text != NULL && text != NULL) {
        A->canvas_text(H, g_canvas, font, x, y, text, 0);
    }
}

static void CTWhite(const void* font, int x, int y, const char* text) {
    if (g_canvas != NULL && A->canvas_text != NULL && text != NULL) {
        A->canvas_text(H, g_canvas, font, x, y, text, 255);
    }
}

static void CRect(int x, int y, int w, int h, bool fill) {
    if (g_canvas == NULL || A->canvas_rect == NULL || w <= 0 || h <= 0) {
        return;
    }
    mos_rect_t r = {x, y, w, h};
    A->canvas_rect(H, g_canvas, r, 0, 1, fill);
}

static void HRule(int y) {
    CRect(M, y, g_w - 2 * M, 1, true);
}

static int TextW(const void* font, const char* text) {
    int32_t w = 0;
    int32_t h = 0;
    if (A != NULL && A->text_measure != NULL) {
        A->text_measure(H, font, text != NULL ? text : "", 0, &w, &h);
    }
    return (int)w;
}

static int TextH(const void* font) {
    int32_t w = 0;
    int32_t h = 0;
    if (A != NULL && A->text_measure != NULL) {
        A->text_measure(H, font, "Ag", 0, &w, &h);
    }
    return h > 0 ? (int)h : 20;
}

static void Ellipsize(char* s, int cap, const void* font, int max_w) {
    if (s == NULL || cap <= 0 || max_w <= 0) {
        return;
    }
    if (TextW(font, s) <= max_w) {
        return;
    }
    int n = ru_len(s);
    while (n > 1) {
        --n;
        while (n > 0 && (((unsigned char)s[n]) & 0xC0) == 0x80) {
            --n;
        }
        s[n] = '\0';
        if (TextW(font, s) <= max_w) {
            break;
        }
    }
    int k = ru_len(s);
    if (k + 3 < cap) {
        s[k] = '.';
        s[k + 1] = '.';
        s[k + 2] = '.';
        s[k + 3] = '\0';
    }
}

static void Centered(const void* font, int y, const char* text) {
    int w = TextW(font, text);
    int x = (g_w - w) / 2;
    if (x < M) {
        x = M;
    }
    CT(font, x, y, text);
}

static void Box(int x, int y, int w, int h, const char* label, bool filled) {
    CRect(x, y, w, h, filled);
    if (!filled) {
        /* canvas_rect with fill=false already drew the 1 px outline */
    }
    int tw = TextW(g_f_ui, label);
    int th = TextH(g_f_ui);
    int tx = x + (w - tw) / 2;
    if (tx < x + 8) {
        tx = x + 8;
    }
    int ty = y + (h - th) / 2;
    if (filled) {
        CTWhite(g_f_ui, tx, ty, label);
    } else {
        CT(g_f_ui, tx, ty, label);
    }
}

/* The digest is a one-day edition, not a feed. These small editorial marks
 * (the double-rule masthead, the inverted state stamp and the closed-edition
 * banner) are how a glance at the panel tells Queue, Reading, Kept and Done
 * apart. All of it is canvas text/rect only; no new fonts or assets. */
static int StampBox(int x, int y, const char* label, bool filled) {
    int tw = TextW(g_f_small, label);
    int th = TextH(g_f_small);
    int w = tw + 18;
    int h = th + 6;
    CRect(x, y, w, h, filled);
    if (filled) {
        CTWhite(g_f_small, x + 9, y + 3, label);
    } else {
        CT(g_f_small, x + 9, y + 3, label);
    }
    return w;
}

static int StampRight(int y, const char* label, bool filled) {
    int w = TextW(g_f_small, label) + 18;
    int x = g_w - M - w;
    if (x < M) {
        x = M;
    }
    StampBox(x, y, label, filled);
    return w;
}

static void BannerAt(int y, int h, const char* label) {
    CRect(M, y, g_w - 2 * M, h, true);
    int tw = TextW(g_f_ui, label);
    int th = TextH(g_f_ui);
    int x = (g_w - tw) / 2;
    if (x < M + 8) {
        x = M + 8;
    }
    CTWhite(g_f_ui, x, y + (h - th) / 2, label);
}

static void DrawMasthead(const char* kicker, const char* title, const char* stamp) {
    if (g_canvas == NULL) {
        return;
    }
    if (kicker != NULL && kicker[0] != '\0') {
        CT(g_f_small, M, 16, kicker);
    }
    if (stamp != NULL && stamp[0] != '\0') {
        StampRight(14, stamp, true);
    }
    char tmp[RSS_TITLE_MAX];
    ru_copy(tmp, (int)sizeof(tmp), title != NULL ? title : "");
    Ellipsize(tmp, (int)sizeof(tmp), g_f_big, g_w - 2 * M);
    CT(g_f_big, M, 36, tmp);
    CRect(M, 100, g_w - 2 * M, 2, true);
    HRule(105);
}

static void NoticeLine(int y) {
    if (g_notice[0] == '\0') {
        return;
    }
    char tmp[160];
    ru_copy(tmp, (int)sizeof(tmp), g_notice);
    Ellipsize(tmp, (int)sizeof(tmp), g_f_small, g_w - 2 * M);
    CT(g_f_small, M, y, tmp);
}

/* Draw a paragraph with the host's own wrapper, so no line is clipped on the
 * panel and the host test sees the same breaks. */
static void Wrapped(const void* font, int x, int y, int width, const char* text, int line_h, int max_lines) {
    if (text == NULL || text[0] == '\0') {
        return;
    }
    char tmp[720];
    ru_copy(tmp, (int)sizeof(tmp), text);
    int32_t off[48];
    int n = A->text_wrap(H, font, tmp, width, off, 48);
    if (n > 48) {
        n = 48;
    }
    if (max_lines > 0 && n > max_lines) {
        n = max_lines;
    }
    int len = ru_len(tmp);
    for (int i = 0; i < n; ++i) {
        if (off[i] < 0 || off[i] >= len) {
            continue;
        }
        int end = (i + 1 < n) ? off[i + 1] : len;
        if (end <= off[i] || end > len) {
            end = len;
        }
        char saved = tmp[end];
        tmp[end] = '\0';
        CT(font, x, y + i * line_h, tmp + off[i]);
        tmp[end] = saved;
    }
}

static void CenteredWrapped(const void* font, int y, const char* text, int line_h, int max_lines) {
    if (text == NULL) {
        return;
    }
    char tmp[720];
    ru_copy(tmp, (int)sizeof(tmp), text);
    int32_t off[48];
    int n = A->text_wrap(H, font, tmp, g_w - 2 * M, off, 48);
    if (n > 48) {
        n = 48;
    }
    if (max_lines > 0 && n > max_lines) {
        n = max_lines;
    }
    int len = ru_len(tmp);
    for (int i = 0; i < n; ++i) {
        if (off[i] < 0 || off[i] >= len) {
            continue;
        }
        int end = (i + 1 < n) ? off[i + 1] : len;
        if (end <= off[i] || end > len) {
            end = len;
        }
        char saved = tmp[end];
        tmp[end] = '\0';
        int w = TextW(font, tmp + off[i]);
        int x = (g_w - w) / 2;
        if (x < M) {
            x = M;
        }
        CT(font, x, y + i * line_h, tmp + off[i]);
        tmp[end] = saved;
    }
}

/* ------------------------------------------------------------ state utils */

static int SeenFind(const char* key) {
    for (int i = 0; i < S.seen_count; ++i) {
        if (ru_eq(S.seen[i].key, key)) {
            return i;
        }
    }
    return -1;
}

static bool Eligible(const char* key, int32_t today) {
    int at = SeenFind(key);
    if (at < 0) {
        return true;
    }
    if (S.seen[at].state == RSS_SEEN_SKIPPED) {
        return S.seen[at].day < today;
    }
    return false; /* done or kept: never again */
}

static void SeenMark(const char* key, uint8_t state) {
    int32_t today = ru_day(Now());
    int at = SeenFind(key);
    if (at >= 0) {
        S.seen[at].state = state;
        S.seen[at].day = today;
        return;
    }
    if (S.seen_count >= RSS_MAX_SEEN) {
        /* drop the oldest record (the array is append-ordered) */
        for (int i = 1; i < S.seen_count; ++i) {
            S.seen[i - 1] = S.seen[i];
        }
        --S.seen_count;
    }
    ru_copy(S.seen[S.seen_count].key, (int)sizeof(S.seen[0].key), key);
    S.seen[S.seen_count].day = today;
    S.seen[S.seen_count].state = state;
    ++S.seen_count;
}

static bool IsQueuedKey(const char* key) {
    for (int i = 0; i < S.queue_count; ++i) {
        if (ru_eq(S.queue[i].key, key)) {
            return true;
        }
    }
    return false;
}

static void HostOf(const char* url, char* out, int cap) {
    out[0] = '\0';
    if (url == NULL) {
        return;
    }
    const char* p = url;
    const char* scheme = ru_strstr(url, "://");
    if (scheme != NULL) {
        p = scheme + 3;
    }
    int n = 0;
    while (*p != '\0' && *p != '/' && *p != ':' && n + 1 < cap) {
        out[n++] = *p++;
    }
    out[n] = '\0';
    if (ru_starts_ci(out, "www.")) {
        int i = 0;
        for (; out[i + 4] != '\0'; ++i) {
            out[i] = out[i + 4];
        }
        out[i] = '\0';
    }
    if (out[0] == '\0') {
        ru_copy(out, cap, "Feed");
    }
}

static const char* FeedLabel(const RssFeed* f) {
    static char label[RSS_FEED_NAME_MAX];
    if (f->title[0] != '\0') {
        return f->title;
    }
    HostOf(f->url, label, (int)sizeof(label));
    return label;
}

static int FindItem(const char* key) {
    for (int i = 0; i < S.item_count; ++i) {
        if (ru_eq(S.items[i].key, key)) {
            return i;
        }
    }
    return -1;
}

static void EvictOneItem(void) {
    int victim = -1;
    int32_t oldest = 0x7FFFFFFF;
    for (int i = 0; i < S.item_count; ++i) {
        if (IsQueuedKey(S.items[i].key)) {
            continue;
        }
        if (victim < 0 || S.items[i].fetched < oldest) {
            victim = i;
            oldest = S.items[i].fetched;
        }
    }
    if (victim < 0) {
        victim = 0;
    }
    for (int i = victim + 1; i < S.item_count; ++i) {
        S.items[i - 1] = S.items[i];
    }
    --S.item_count;
}

static void MergeParsed(RssItem* src, const char* label, int32_t now) {
    ru_key(src->key, src->link, src->title, label);
    ru_copy(src->feed, (int)sizeof(src->feed), label);
    src->fetched = now;
    int at = FindItem(src->key);
    if (at >= 0) {
        RssItem* it = &S.items[at];
        if (src->title[0] != '\0') {
            ru_copy(it->title, (int)sizeof(it->title), src->title);
        }
        if (src->link[0] != '\0') {
            ru_copy(it->link, (int)sizeof(it->link), src->link);
        }
        if (src->summary[0] != '\0') {
            ru_copy(it->summary, (int)sizeof(it->summary), src->summary);
        }
        if (src->pub > 0) {
            it->pub = src->pub;
        }
        it->fetched = now;
        return;
    }
    if (S.item_count >= RSS_MAX_ITEMS) {
        EvictOneItem();
    }
    S.items[S.item_count++] = *src;
}

static bool Better(const RssItem* a, const RssItem* b) {
    if (a->pub != b->pub) {
        return a->pub > b->pub;
    }
    return a->fetched > b->fetched;
}

/* Build today's queue from the cache. Runs once per day: when the queue for
 * today is already built (even if empty after reading) it does nothing. */
static bool BuildQueue(int32_t now) {
    int32_t today = ru_day(now);
    if (S.queue_day == today) {
        return false;
    }
    S.queue_count = 0;
    int order[RSS_MAX_ITEMS];
    for (int i = 0; i < S.item_count; ++i) {
        order[i] = i;
    }
    /* insertion sort: stable, newest first, then most recently fetched */
    for (int i = 1; i < S.item_count; ++i) {
        int v = order[i];
        int j = i - 1;
        while (j >= 0 && Better(&S.items[v], &S.items[order[j]])) {
            order[j + 1] = order[j];
            --j;
        }
        order[j + 1] = v;
    }
    for (int k = 0; k < S.item_count && S.queue_count < S.daily && S.queue_count < RSS_MAX_QUEUE; ++k) {
        RssItem* it = &S.items[order[k]];
        if (!Eligible(it->key, today)) {
            continue;
        }
        RssQueueItem* q = &S.queue[S.queue_count++];
        ru_copy(q->key, (int)sizeof(q->key), it->key);
        ru_copy(q->feed, (int)sizeof(q->feed), it->feed);
        ru_copy(q->title, (int)sizeof(q->title), it->title);
        ru_copy(q->link, (int)sizeof(q->link), it->link);
        ru_copy(q->summary, (int)sizeof(q->summary), it->summary);
        q->pub = it->pub;
    }
    S.queue_day = S.queue_count > 0 ? today : -1;
    return true;
}

/* ---------------------------------------------------------------- fetching */

static void DrawFetch(int done, int total, const char* name) {
    if (g_canvas == NULL) {
        return;
    }
    A->canvas_clear(H, g_canvas, 255);
    Centered(g_f_small, 170, "TODAY'S DIGEST");
    Centered(g_f_big, 210, "Getting today's items");
    char step[48];
    int n = ru_append_int(step, (int)sizeof(step), 0, done + 1);
    n = ru_append(step, (int)sizeof(step), n, " of ");
    ru_append_int(step, (int)sizeof(step), n, total);
    Centered(g_f_ui, 290, step);
    if (name != NULL && name[0] != '\0') {
        Centered(g_f_title, 330, name);
    }
    Centered(g_f_small, 390, "One fetch a day. This may take a moment.");
    int bar_w = g_w - 2 * M;
    int filled = total > 0 ? (bar_w * done) / total : 0;
    CRect(M, 440, bar_w, 2, true);
    if (filled > 0) {
        CRect(M, 436, filled, 10, true);
    }
    Refresh(MOS_REFRESH_PARTIAL);
    A->canvas_commit(H, g_canvas);
}

static bool FetchAll(bool show_progress) {
    int32_t now = Now();
    int ok = 0;
    int fail = 0;
    static RssItem parsed[RSS_ITEMS_PER_FETCH];
    g_net_down = false;
    if (show_progress) {
        g_screen = SCR_FETCH;
        MakeCanvas(NULL);
    }
    for (int i = 0; i < S.feed_count; ++i) {
        RssFeed* f = &S.feeds[i];
        if (show_progress) {
            DrawFetch(i, S.feed_count, FeedLabel(f));
        }
        if (g_net_down) {
            f->last_fetch = now;
            f->ok = false;
            f->items = 0;
            ru_copy(f->error, (int)sizeof(f->error), "no network");
            ++fail;
            continue;
        }
        int len = 0;
        int32_t status = 0;
        bool trunc = false;
        int rc = rss_http_get(A, H, f->url, RSS_GET_FEED, g_rx, RSS_RX_MAX, &len, &status, &trunc);
        f->last_fetch = now;
        if (rc < 0) {
            /* one failure is enough to know the network is not there; do not
             * spend a timeout per feed */
            g_net_down = true;
        }
        if (rc == 0 && len > 0) {
            RssFeedMeta meta;
            meta.title[0] = '\0';
            int count = rss_xml_parse(g_rx, len, &meta, parsed, RSS_ITEMS_PER_FETCH);
            if (meta.title[0] != '\0') {
                ru_copy(f->title, (int)sizeof(f->title), meta.title);
            }
            if (count <= 0) {
                f->ok = false;
                f->items = 0;
                ru_copy(f->error, (int)sizeof(f->error), "no RSS/Atom items found");
                ++fail;
            } else {
                const char* label = FeedLabel(f);
                for (int k = 0; k < count; ++k) {
                    MergeParsed(&parsed[k], label, now);
                }
                f->ok = true;
                f->items = count;
                f->error[0] = '\0';
                ++ok;
            }
        } else {
            f->ok = false;
            f->items = 0;
            rss_http_reason(rc, f->error, (int)sizeof(f->error));
            ++fail;
        }
    }
    S.last_fetch = now;
    rs_save_feeds(&S, A, H);
    rs_save_items(&S, A, H);
    if (ok == 0 && fail > 0) {
        ru_copy(g_notice, (int)sizeof(g_notice), "Offline or feeds unreachable - showing saved items.");
    } else if (fail > 0) {
        ru_copy(g_notice, (int)sizeof(g_notice), "Some feeds failed - see Feeds for the error.");
    } else {
        g_notice[0] = '\0';
    }
    return ok > 0;
}

/* ---------------------------------------------------------------- article */

static void SaveReaderPos(void) {
    if (g_view_key[0] != '\0' && g_text_len > 0) {
        rs_pos_set(&S, g_view_key, g_art_off);
        g_turns_saved = g_turns;
    }
}

static int PageForOffset(int32_t off) {
    if (g_line_count <= 0 || g_lpp <= 0) {
        return 0;
    }
    int line = 0;
    for (int i = 0; i < g_line_count; ++i) {
        if (g_line_off[i] <= off) {
            line = i;
        } else {
            break;
        }
    }
    int page = line / g_lpp;
    if (page >= g_pages) {
        page = g_pages - 1;
    }
    return page < 0 ? 0 : page;
}

static void Paginate(void) {
    g_line_count = 0;
    g_pages = 1;
    g_page = 0;
    g_lpp = 1;
    if (g_text_len <= 0) {
        return;
    }
    int width = g_w - 2 * M;
    int32_t got = A->text_wrap(H, g_f_body, g_text, width, g_line_off, RSS_LINES_MAX);
    g_line_count = got > 0 ? (int)got : 0;
    if (g_line_count <= 0) {
        g_line_count = 1;
        g_line_off[0] = 0;
    }
    int line_h = TextH(g_f_body);
    int body_h = BODY_BOTTOM - BODY_TOP;
    g_lpp = line_h > 0 ? body_h / line_h : 1;
    if (g_lpp < 1) {
        g_lpp = 1;
    }
    g_pages = (g_line_count + g_lpp - 1) / g_lpp;
    if (g_pages < 1) {
        g_pages = 1;
    }
    g_art_off = rs_pos_get(&S, g_view_key);
    if (g_art_off > g_text_len) {
        g_art_off = 0;
    }
    g_page = PageForOffset(g_art_off);
}

static bool LooksLikeUrl(const char* s) {
    return s != NULL && (ru_starts_ci(s, "http://") || ru_starts_ci(s, "https://"));
}

/* Many article pages repeat the title as their first heading after stripping.
 * Drop it so the reader header is not duplicated in the body. */
static void StripDuplicateTitle(void) {
    if (g_text_len <= 0 || g_view_title[0] == '\0') {
        return;
    }
    int line_end = 0;
    while (line_end < g_text_len && g_text[line_end] != '\n') {
        ++line_end;
    }
    if (line_end <= 0 || line_end >= RSS_TITLE_MAX) {
        return;
    }
    char first[RSS_TITLE_MAX];
    memcpy(first, g_text, (size_t)line_end);
    first[line_end] = '\0';
    ru_trim(first);
    char want[RSS_TITLE_MAX];
    ru_copy(want, (int)sizeof(want), g_view_title);
    ru_trim(want);
    if (!ru_eq_ci(first, want)) {
        return;
    }
    int skip = line_end;
    while (skip < g_text_len && (g_text[skip] == '\n' || g_text[skip] == ' ')) {
        ++skip;
    }
    int remaining = g_text_len - skip;
    if (remaining <= 0) {
        return;
    }
    memmove(g_text, g_text + skip, (size_t)remaining);
    g_text[remaining] = '\0';
    g_text_len = remaining;
}

/* Full text: cached file first, then the page (once), then the feed summary. */
static void LoadArticleText(void) {
    g_text_len = rs_article_read(A, H, g_view_key, g_text, RSS_TEXT_MAX);
    if (g_text_len > 0) {
        g_view_source = 0;
        return;
    }
    if (LooksLikeUrl(g_view_link) && !g_net_down) {
        ShowLoading();
        int len = 0;
        int32_t status = 0;
        bool trunc = false;
        int rc = rss_http_get(A, H, g_view_link, RSS_GET_PAGE, g_rx, RSS_RX_MAX, &len, &status, &trunc);
        if (rc < 0) {
            g_net_down = true;
        }
        if (rc == 0 && len > 0) {
            bool cut = false;
            int n = rh_html_to_text(g_rx, len, g_text, RSS_TEXT_MAX, &cut);
            if (n >= RSS_MIN_ARTICLE) {
                g_text_len = n;
                StripDuplicateTitle();
                g_view_source = 0;
                (void)rs_article_write(A, H, g_view_key, g_text, g_text_len);
                return;
            }
        }
    }
    ru_copy(g_text, RSS_TEXT_MAX, g_view_summary);
    g_text_len = ru_len(g_text);
    g_view_source = g_text_len > 0 ? 1 : 2;
    if (g_text_len == 0) {
        ru_copy(g_text, RSS_TEXT_MAX, "No text for this item. Open the link on another device.");
        g_text_len = ru_len(g_text);
    }
}

static void DrawReader(uint32_t mode) {
    if (g_canvas == NULL) {
        return;
    }
    A->canvas_clear(H, g_canvas, 255);
    int width = g_w - 2 * M;

    int sw = StampBox(M, 12, g_view_archive ? "KEPT" : "READING", true);

    char pages[24];
    int pn = ru_append_int(pages, (int)sizeof(pages), 0, g_page + 1);
    pn = ru_append(pages, (int)sizeof(pages), pn, " / ");
    ru_append_int(pages, (int)sizeof(pages), pn, g_pages);
    int pw = TextW(g_f_small, pages);
    CT(g_f_small, g_w - M - pw, 15, pages);

    char meta[RSS_FEED_NAME_MAX + 48];
    char age[24];
    age[0] = '\0';
    ru_age(g_view_pub, Now(), age, (int)sizeof(age));
    int mn = 0;
    if (g_view_feed[0] != '\0') {
        mn = ru_append(meta, (int)sizeof(meta), mn, g_view_feed);
        if (age[0] != '\0') {
            mn = ru_append(meta, (int)sizeof(meta), mn, "  -  ");
            mn = ru_append(meta, (int)sizeof(meta), mn, age);
        }
    } else {
        mn = ru_append(meta, (int)sizeof(meta), mn, "Saved");
    }
    if (g_view_archive) {
        mn = ru_append(meta, (int)sizeof(meta), mn, "  -  kept");
    } else if (g_view_source == 1) {
        mn = ru_append(meta, (int)sizeof(meta), mn, "  -  feed summary");
    }
    int meta_x = M + sw + 10;
    int meta_w = g_w - M - pw - 10 - meta_x;
    if (meta_w < 40) {
        meta_w = 40;
    }
    Ellipsize(meta, (int)sizeof(meta), g_f_small, meta_w);
    CT(g_f_small, meta_x, 15, meta);

    char title[RSS_TITLE_MAX];
    ru_copy(title, (int)sizeof(title), g_view_title);
    if (title[0] == '\0') {
        ru_copy(title, (int)sizeof(title), "Untitled");
    }
    Ellipsize(title, (int)sizeof(title), g_f_title, width);
    CT(g_f_title, M, 46, title);
    HRule(96);

    int line_h = TextH(g_f_body);
    int y = BODY_TOP;
    int first = g_page * g_lpp;
    int last = first + g_lpp;
    if (last > g_line_count) {
        last = g_line_count;
    }
    for (int i = first; i < last; ++i) {
        int32_t off = g_line_off[i];
        int32_t end = (i + 1 < g_line_count) ? g_line_off[i + 1] : g_text_len;
        if (off < 0 || off >= g_text_len) {
            continue;
        }
        if (end <= off || end > g_text_len) {
            end = g_text_len;
        }
        char saved = g_text[end];
        g_text[end] = '\0';
        CT(g_f_body, M, y, g_text + off);
        g_text[end] = saved;
        y += line_h;
    }

    HRule(g_h - 112);
    int bar_w = (width * (g_page + 1)) / g_pages;
    if (bar_w > 0) {
        CRect(M, g_h - 110, bar_w, 2, true);
    }

    int by = g_h - 96;
    int bh = 56;
    if (g_view_archive) {
        Box(M, by, 150, bh, "Back", false);
        AddHit(M, by, 150, bh, ACT_BACK);
        const char* kept = "Saved to the archive";
        int kw = TextW(g_f_small, kept);
        CT(g_f_small, g_w - M - kw, by + 18, kept);
    } else {
        int gap = 8;
        int bw = (g_w - 2 * M - gap * 3) / 4;
        Box(M, by, bw, bh, "Back", false);
        Box(M + bw + gap, by, bw, bh, "Done", true);
        Box(M + (bw + gap) * 2, by, bw, bh, "Keep", false);
        Box(M + (bw + gap) * 3, by, bw, bh, "Skip", false);
        AddHit(M, by, bw, bh, ACT_BACK);
        AddHit(M + bw + gap, by, bw, bh, ACT_DONE);
        AddHit(M + (bw + gap) * 2, by, bw, bh, ACT_KEEP);
        AddHit(M + (bw + gap) * 3, by, bw, bh, ACT_SKIP);
    }
    /* body: left third previous page, right two thirds next page */
    AddHit(0, BODY_TOP, g_w / 3, g_h - 112 - BODY_TOP, ACT_PREV);
    AddHit(g_w / 3, BODY_TOP, g_w - g_w / 3, g_h - 112 - BODY_TOP, ACT_NEXT);

    Refresh(mode);
    A->canvas_commit(H, g_canvas);
}

static void ShowReader(void) {
    g_screen = SCR_READ;
    MakeCanvas(OnCanvasEvent);
    Paginate();
    DrawReader(MOS_REFRESH_FULL);
}

static void ShowLoading(void) {
    g_screen = SCR_LOADING;
    MakeCanvas(NULL);
    if (g_canvas == NULL) {
        return;
    }
    A->canvas_clear(H, g_canvas, 255);
    Centered(g_f_small, 220, "TODAY'S DIGEST");
    Centered(g_f_big, 260, "Getting the article");
    char title[RSS_TITLE_MAX];
    ru_copy(title, (int)sizeof(title), g_view_title);
    Ellipsize(title, (int)sizeof(title), g_f_ui, g_w - 2 * M);
    Centered(g_f_ui, 340, title);
    Refresh(MOS_REFRESH_FULL);
    A->canvas_commit(H, g_canvas);
}

/* ---------------------------------------------------------------- screens */

static int RowsPerPage(void) {
    int bottom = g_h - 150;
    int rows = (bottom - DIGEST_TOP) / ROW_H;
    return rows > 0 ? rows : 1;
}

static void ShowDigest(void) {
    g_screen = SCR_DIGEST;
    MakeCanvas(OnCanvasEvent);
    A->canvas_clear(H, g_canvas, 255);

    int32_t now = Now();
    char date[RSS_DATE_MAX];
    if (now > 0) {
        ru_date_long(now, date, (int)sizeof(date));
    } else {
        ru_copy(date, (int)sizeof(date), "Today");
    }
    int read_today = 0;
    int32_t today = ru_day(now);
    for (int i = 0; i < S.seen_count; ++i) {
        if (S.seen[i].day == today) {
            ++read_today;
        }
    }
    char kicker[64];
    int kn = ru_append(kicker, (int)sizeof(kicker), 0, "TODAY'S DIGEST  -  ");
    kn = ru_append_int(kicker, (int)sizeof(kicker), kn, read_today);
    kn = ru_append(kicker, (int)sizeof(kicker), kn, " OF ");
    kn = ru_append_int(kicker, (int)sizeof(kicker), kn, S.daily);
    ru_append(kicker, (int)sizeof(kicker), kn, " READ");
    DrawMasthead(kicker, date, "QUEUE");

    int rows = RowsPerPage();
    int pages = (S.queue_count + rows - 1) / rows;
    if (pages < 1) {
        pages = 1;
    }
    if (g_digest_page >= pages) {
        g_digest_page = pages - 1;
    }
    int first = g_digest_page * rows;
    int y = DIGEST_TOP;
    for (int r = first; r < S.queue_count && r < first + rows; ++r) {
        RssQueueItem* q = &S.queue[r];
        char num[8];
        int nn = 0;
        int idx = r + 1;
        if (idx < 10) {
            nn = ru_append_char(num, (int)sizeof(num), nn, '0');
        }
        ru_append_int(num, (int)sizeof(num), nn, idx);
        CT(g_f_small, M, y + 4, num);

        int tx = M + 48;
        int tw = g_w - M - tx;
        char title[RSS_TITLE_MAX];
        ru_copy(title, (int)sizeof(title), q->title[0] != '\0' ? q->title : "Untitled");
        Ellipsize(title, (int)sizeof(title), g_f_title, tw);
        CT(g_f_title, tx, y, title);

        char meta[RSS_FEED_NAME_MAX + 40];
        char age[24];
        age[0] = '\0';
        ru_age(q->pub, now, age, (int)sizeof(age));
        int n = ru_append(meta, (int)sizeof(meta), 0, q->feed[0] != '\0' ? q->feed : "Feed");
        if (age[0] != '\0') {
            n = ru_append(meta, (int)sizeof(meta), n, "  -  ");
            (void)ru_append(meta, (int)sizeof(meta), n, age);
        }
        Ellipsize(meta, (int)sizeof(meta), g_f_small, tw);
        CT(g_f_small, tx, y + 42, meta);
        HRule(y + 76);
        AddHit(M, y - 8, g_w - 2 * M, ROW_H - 10, ACT_OPEN + r);
        y += ROW_H;
    }

    NoticeLine(g_h - 164);

    if (pages > 1) {
        char ptext[40];
        int ptn = ru_append_int(ptext, (int)sizeof(ptext), 0, g_digest_page + 1);
        ptn = ru_append(ptext, (int)sizeof(ptext), ptn, " / ");
        ru_append_int(ptext, (int)sizeof(ptext), ptn, pages);
        CT(g_f_small, M, g_h - 120, "Tap right for the next page");
        int tw = TextW(g_f_small, ptext);
        CT(g_f_small, g_w - M - tw, g_h - 120, ptext);
        AddHit(0, g_h - 132, g_w / 2, 30, ACT_DIGEST_PREV);
        AddHit(g_w / 2, g_h - 132, g_w / 2, 30, ACT_DIGEST_NEXT);
    }

    int by = g_h - 84;
    int bh = 52;
    int gap = 10;
    int bw = 150;
    Box(M, by, bw, bh, "Feeds", false);
    Box(M + bw + gap, by, bw, bh, "Archive", false);
    Box(M + (bw + gap) * 2, by, bw, bh, "Settings", false);
    AddHit(M, by, bw, bh, ACT_FEEDS);
    AddHit(M + bw + gap, by, bw, bh, ACT_ARCHIVE);
    AddHit(M + (bw + gap) * 2, by, bw, bh, ACT_SETTINGS);

    Refresh(MOS_REFRESH_FULL);
    A->canvas_commit(H, g_canvas);
}

static void NextFetchText(char* out, int cap) {
    int32_t now = Now();
    out[0] = '\0';
    if (now <= 0) {
        ru_copy(out, cap, "Next fetch: tomorrow morning.");
        return;
    }
    int32_t day = now / 86400;
    int32_t six = day * 86400 + 6 * 3600;
    if (six <= now) {
        six += 86400;
    }
    char clock[8];
    ru_clock(six, clock, (int)sizeof(clock));
    int n = ru_append(out, cap, 0, "Next fetch: ");
    if (six - now >= 12 * 3600) {
        n = ru_append(out, cap, n, "tomorrow at ");
    } else {
        n = ru_append(out, cap, n, "today at ");
    }
    (void)ru_append(out, cap, n, clock);
}

static void ShowEnd(void) {
    g_screen = SCR_END;
    MakeCanvas(OnCanvasEvent);
    A->canvas_clear(H, g_canvas, 255);
    bool tight = g_h < 600;
    Centered(g_f_small, tight ? 56 : 180, "TODAY'S DIGEST");
    BannerAt(tight ? 84 : 212, tight ? 34 : 42, "EDITION CLOSED");
    Centered(g_f_big, tight ? 126 : 264, "Done for today.");
    CenteredWrapped(g_f_body, tight ? 188 : 350,
                    tight ? "Today's digest is empty. Nothing more today."
                          : "Today's digest is empty. There is nothing more to scroll, and nothing more to ask for.",
                    TextH(g_f_body) + 6, tight ? 2 : 4);
    HRule(tight ? 292 : 540);
    char next[80];
    NextFetchText(next, (int)sizeof(next));
    Centered(g_f_ui, tight ? 302 : 556, next);
    if (tight && g_notice[0] != '\0') {
        NoticeLine(340);
    } else {
        Centered(g_f_small, tight ? 340 : 594,
                 "Saved items stay readable. The digest is empty until tomorrow.");
        if (g_notice[0] != '\0') {
            NoticeLine(tight ? 366 : 634);
        }
    }

    int by = g_h - 84;
    int bh = 52;
    int bw = 150;
    int gap = 10;
    Box(M, by, bw, bh, "Feeds", false);
    Box(M + bw + gap, by, bw, bh, "Archive", false);
    Box(M + (bw + gap) * 2, by, bw, bh, "Settings", false);
    AddHit(M, by, bw, bh, ACT_FEEDS);
    AddHit(M + bw + gap, by, bw, bh, ACT_ARCHIVE);
    AddHit(M + (bw + gap) * 2, by, bw, bh, ACT_SETTINGS);
    Refresh(MOS_REFRESH_FULL);
    A->canvas_commit(H, g_canvas);
}

static void ShowEmpty(void) {
    g_screen = SCR_EMPTY;
    MakeCanvas(OnCanvasEvent);
    A->canvas_clear(H, g_canvas, 255);
    bool tight = g_h < 600;
    int by = tight ? g_h - 170 : g_h - 260;
    int half = (g_w - 2 * M - 10) / 2;

    if (S.feed_count == 0) {
        DrawMasthead("TODAY'S DIGEST", "No feeds yet.", "NO FEEDS");
        Wrapped(g_f_body, M, 122, g_w - 2 * M,
                "Pick a few feeds and this app will set aside one small digest each day. It never becomes a feed.",
                TextH(g_f_body) + 6, tight ? 3 : 4);
        Box(M, by, g_w - 2 * M, 62, "Add feeds", true);
        AddHit(M, by, g_w - 2 * M, 62, ACT_ADDFEEDS);
        Box(M, by + 76, half, 56, "Suggested feeds", false);
        AddHit(M, by + 76, half, 56, ACT_SUGGESTED);
        Box(M + half + 10, by + 76, half, 56, "Settings", false);
        AddHit(M + half + 10, by + 76, half, 56, ACT_SETTINGS);
    } else if (S.item_count == 0) {
        DrawMasthead("TODAY'S DIGEST", "Nothing saved yet.", "EMPTY");
        Wrapped(g_f_body, M, 122, g_w - 2 * M,
                "Connect to Wi-Fi and fetch once. Today's digest is built from the items the feeds bring in.",
                TextH(g_f_body) + 6, tight ? 3 : 4);
        Box(M, by, g_w - 2 * M, 62, "Get today's items", true);
        AddHit(M, by, g_w - 2 * M, 62, ACT_GET);
        Box(M, by + 76, half, 56, "Feeds", false);
        AddHit(M, by + 76, half, 56, ACT_FEEDS);
        Box(M + half + 10, by + 76, half, 56, "Settings", false);
        AddHit(M + half + 10, by + 76, half, 56, ACT_SETTINGS);
    } else {
        DrawMasthead("TODAY'S DIGEST", "Nothing unread.", "ALL READ");
        Wrapped(g_f_body, M, 122, g_w - 2 * M,
                "Every saved item has been read. Fetch again to see what these feeds published since.",
                TextH(g_f_body) + 6, tight ? 3 : 4);
        Box(M, by, g_w - 2 * M, 62, "Get today's items", true);
        AddHit(M, by, g_w - 2 * M, 62, ACT_GET);
        Box(M, by + 76, half, 56, "Feeds", false);
        AddHit(M, by + 76, half, 56, ACT_FEEDS);
        Box(M + half + 10, by + 76, half, 56, "Archive", false);
        AddHit(M + half + 10, by + 76, half, 56, ACT_ARCHIVE);
    }

    if (g_notice[0] != '\0') {
        NoticeLine(by - 40);
    }
    Refresh(MOS_REFRESH_FULL);
    A->canvas_commit(H, g_canvas);
}

/* ------------------------------------------------------------ feed screens */

static void Styled(void* widget, int size, mos_align_t align, bool filled) {
    if (widget == NULL || A == NULL || A->set_style == NULL) {
        return;
    }
    mos_style_t st;
    st.font_size = size;
    st.align = align;
    st.radius = -1;
    st.border = -1;
    st.filled = filled;
    A->set_style(H, widget, &st);
}

static void* LabelAt(int x, int y, int w, int h, const char* text, int size) {
    mos_rect_t r = {x, y, w, h};
    void* l = A->label(H, ROOT, r, text != NULL ? text : "");
    Track(l);
    Styled(l, size, MOS_ALIGN_LEFT, false);
    return l;
}

static void* ButtonAt(int x, int y, int w, int h, const char* text, mos_event_cb cb, void* ctx) {
    mos_rect_t r = {x, y, w, h};
    void* b = A->button(H, ROOT, r, text, cb, ctx);
    Track(b);
    Styled(b, FONT_UI, MOS_ALIGN_CENTER, false);
    return b;
}

static void OnFeedRow(void* widget, mos_event_t event, void* data, void* context);

static void ShowFeeds(void) {
    g_screen = SCR_FEEDS;
    ClearWidgets();
    LabelAt(M, 18, g_w - 2 * M, 46, "Feeds", FONT_TITLE);

    char sub[120];
    if (S.feed_count == 0) {
        ru_copy(sub, (int)sizeof(sub), "No feeds yet. Add one below or pick a suggestion.");
    } else if (S.last_fetch > 0) {
        char age[24];
        ru_age(S.last_fetch, Now(), age, (int)sizeof(age));
        int n;
        if (ru_eq(age, "now")) {
            n = ru_append(sub, (int)sizeof(sub), 0, "Last fetch just now  -  ");
        } else {
            n = ru_append(sub, (int)sizeof(sub), 0, "Last fetch ");
            n = ru_append(sub, (int)sizeof(sub), n, age);
            n = ru_append(sub, (int)sizeof(sub), n, " ago  -  ");
        }
        ru_append_int(sub, (int)sizeof(sub), n, S.feed_count);
        ru_append(sub, (int)sizeof(sub), ru_len(sub), S.feed_count == 1 ? " feed" : " feeds");
    } else {
        ru_copy(sub, (int)sizeof(sub), "Not fetched yet.");
    }
    LabelAt(M, 68, g_w - 2 * M, 30, sub, FONT_SMALL);

    int list_y = 104;
    int list_h = g_h - 104 - 344;
    if (list_h < 120) {
        list_h = 120;
    }
    mos_rect_t lr = {M, list_y, g_w - 2 * M, list_h};
    void* list = A->list(H, ROOT, lr, OnFeedRow, NULL);
    Track(list);
    if (S.feed_count == 0) {
        A->list_row_add(H, list, "No feeds. Add a URL below, or use Suggested.");
    } else {
        int32_t now = Now();
        for (int i = 0; i < S.feed_count; ++i) {
            RssFeed* f = &S.feeds[i];
            char row[260];
            int n = ru_append(row, (int)sizeof(row), 0, FeedLabel(f));
            if (!f->ok && f->error[0] != '\0') {
                n = ru_append(row, (int)sizeof(row), n, "  !  ");
                n = ru_append(row, (int)sizeof(row), n, f->error);
            } else if (f->last_fetch > 0) {
                char age[24];
                ru_age(f->last_fetch, now, age, (int)sizeof(age));
                n = ru_append(row, (int)sizeof(row), n, "  -  ");
                ru_append_int(row, (int)sizeof(row), n, f->items);
                n = ru_append(row, (int)sizeof(row), ru_len(row), " items  -  ");
                n = ru_append(row, (int)sizeof(row), n, age);
            } else {
                ru_append(row, (int)sizeof(row), n, "  -  not fetched yet");
            }
            A->list_row_add(H, list, row);
        }
    }

    int area_y = g_h - 206;
    w_url_label = LabelAt(M, area_y - 30, g_w - 2 * M, 26, "Feed URL (select a feed to edit it)", FONT_SMALL);
    mos_rect_t ar = {M, area_y, g_w - 2 * M, 56};
    w_url = A->text_area(H, ROOT, ar, "", RSS_URL_MAX, NULL, NULL);
    Track(w_url);
    Styled(w_url, FONT_SMALL, MOS_ALIGN_LEFT, false);
    if (g_feed_sel >= 0 && g_feed_sel < S.feed_count) {
        A->set_text(H, w_url, S.feeds[g_feed_sel].url);
        char sel[140];
        ru_copy(sel, (int)sizeof(sel), "Editing: ");
        ru_append(sel, (int)sizeof(sel), ru_len(sel), FeedLabel(&S.feeds[g_feed_sel]));
        if (w_url_label != NULL) {
            A->set_text(H, w_url_label, sel);
        }
    }

    int bw = (g_w - 2 * M - 20) / 3;
    int row1 = g_h - 138;
    int row2 = g_h - 76;
    ButtonAt(M, row1, bw, 52, "Add", OnAddFeed, NULL);
    ButtonAt(M + bw + 10, row1, bw, 52, "Save", OnSaveFeed, NULL);
    ButtonAt(M + (bw + 10) * 2, row1, bw, 52, "Remove", OnRemoveFeed, NULL);
    ButtonAt(M, row2, bw, 52, "Fetch all", OnFetchAll, NULL);
    ButtonAt(M + bw + 10, row2, bw, 52, "Suggested", OnShowSuggest, NULL);
    ButtonAt(M + (bw + 10) * 2, row2, bw, 52, "Back", OnFeedsBack, NULL);
    Refresh(MOS_REFRESH_FULL);
}

static void OnFeedRow(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if (event != MOS_EVENT_CLICK || data == NULL) {
        return;
    }
    int idx = *(const int32_t*)data;
    if (idx < 0 || idx >= S.feed_count) {
        return;
    }
    g_feed_sel = idx;
    if (w_url != NULL) {
        A->set_text(H, w_url, S.feeds[idx].url);
    }
    char sel[140];
    ru_copy(sel, (int)sizeof(sel), "Editing: ");
    ru_append(sel, (int)sizeof(sel), ru_len(sel), FeedLabel(&S.feeds[idx]));
    if (w_url_label != NULL) {
        A->set_text(H, w_url_label, sel);
    }
}

static bool NormalizeUrl(const char* in, char* out, int cap) {
    char tmp[RSS_URL_MAX];
    ru_copy(tmp, (int)sizeof(tmp), in != NULL ? in : "");
    ru_trim(tmp);
    if (tmp[0] == '\0') {
        return false;
    }
    for (int i = 0; tmp[i] != '\0'; ++i) {
        if (tmp[i] == ' ' || tmp[i] == '\t' || tmp[i] == '\n') {
            return false;
        }
    }
    int n;
    if (ru_starts_ci(tmp, "feed://")) {
        n = ru_append(out, cap, 0, "https://");
        n = ru_append(out, cap, n, tmp + 7);
    } else if (ru_starts_ci(tmp, "http://") || ru_starts_ci(tmp, "https://")) {
        n = ru_append(out, cap, 0, tmp);
    } else {
        n = ru_append(out, cap, 0, "https://");
        n = ru_append(out, cap, n, tmp);
    }
    return n > 8;
}

static int FindFeedByUrl(const char* url) {
    for (int i = 0; i < S.feed_count; ++i) {
        if (ru_eq_ci(S.feeds[i].url, url)) {
            return i;
        }
    }
    return -1;
}

static bool AddFeedUrl(const char* raw) {
    char url[RSS_URL_MAX];
    if (!NormalizeUrl(raw, url, (int)sizeof(url))) {
        Toast("Enter a valid feed URL");
        return false;
    }
    if (S.feed_count >= RSS_MAX_FEEDS) {
        Toast("Feed list is full");
        return false;
    }
    if (FindFeedByUrl(url) >= 0) {
        Toast("That feed is already in the list");
        return false;
    }
    RssFeed* f = &S.feeds[S.feed_count++];
    memset(f, 0, sizeof(*f));
    ru_copy(f->url, (int)sizeof(f->url), url);
    rs_save_feeds(&S, A, H);
    return true;
}

static void PurgeFeed(const char* label) {
    int w = 0;
    for (int i = 0; i < S.item_count; ++i) {
        if (!ru_eq(S.items[i].feed, label)) {
            S.items[w++] = S.items[i];
        }
    }
    S.item_count = w;
    w = 0;
    for (int i = 0; i < S.queue_count; ++i) {
        if (!ru_eq(S.queue[i].feed, label)) {
            S.queue[w++] = S.queue[i];
        }
    }
    S.queue_count = w;
    rs_save_items(&S, A, H);
    rs_save_queue(&S, A, H);
}

static void RemoveFeed(int idx) {
    if (idx < 0 || idx >= S.feed_count) {
        return;
    }
    char label[RSS_FEED_NAME_MAX];
    ru_copy(label, (int)sizeof(label), FeedLabel(&S.feeds[idx]));
    PurgeFeed(label);
    for (int i = idx + 1; i < S.feed_count; ++i) {
        S.feeds[i - 1] = S.feeds[i];
    }
    --S.feed_count;
    g_feed_sel = -1;
    S.last_fetch = 0;
    for (int i = 0; i < S.feed_count; ++i) {
        if (S.feeds[i].last_fetch > S.last_fetch) {
            S.last_fetch = S.feeds[i].last_fetch;
        }
    }
    rs_save_feeds(&S, A, H);
    ShowFeeds();
}

static void OnAddFeed(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK || w_url == NULL) {
        return;
    }
    const char* text = A->get_text(H, w_url);
    if (AddFeedUrl(text)) {
        Toast("Feed added");
        g_feed_sel = -1;
        ShowFeeds();
    }
}

static void OnSaveFeed(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (g_feed_sel < 0 || g_feed_sel >= S.feed_count || w_url == NULL) {
        Toast("Select a feed first");
        return;
    }
    char url[RSS_URL_MAX];
    if (!NormalizeUrl(A->get_text(H, w_url), url, (int)sizeof(url))) {
        Toast("Enter a valid feed URL");
        return;
    }
    int dup = FindFeedByUrl(url);
    if (dup >= 0 && dup != g_feed_sel) {
        Toast("That feed is already in the list");
        return;
    }
    RssFeed* f = &S.feeds[g_feed_sel];
    bool changed = !ru_eq_ci(f->url, url);
    ru_copy(f->url, (int)sizeof(f->url), url);
    if (changed) {
        f->title[0] = '\0';
        f->last_fetch = 0;
        f->ok = false;
        f->items = 0;
        f->error[0] = '\0';
    }
    rs_save_feeds(&S, A, H);
    Toast("Feed saved");
    ShowFeeds();
}

static void OnRemoveAnswer(void* widget, mos_event_t event, void* data, void* context);

static void OnRemoveFeed(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (g_feed_sel < 0 || g_feed_sel >= S.feed_count) {
        Toast("Select a feed first");
        return;
    }
    A->dialog_confirm(H, "Remove feed?", "The feed and its saved items are removed. Kept items stay.",
                      OnRemoveAnswer, NULL);
}

static void OnRemoveAnswer(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if (event != MOS_EVENT_SUBMIT || data == NULL) {
        return;
    }
    if (*(const int*)data != 0) {
        RemoveFeed(g_feed_sel);
    }
}

static void OnFetchAll(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (S.feed_count == 0) {
        Toast("Add a feed first");
        return;
    }
    FetchAll(true);
    int32_t now = Now();
    bool rebuilt = BuildQueue(now);
    if (rebuilt) {
        rs_save_queue(&S, A, H);
    }
    if (S.queue_count == 0 && S.queue_day == -1) {
        ShowEmpty();
    } else {
        ShowHome();
    }
}

static void OnShowSuggest(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        ShowSuggest();
    }
}

static void OnFeedsBack(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        ShowHome();
    }
}

static void ShowSuggest(void) {
    g_screen = SCR_SUGGEST;
    MakeCanvas(OnCanvasEvent);
    A->canvas_clear(H, g_canvas, 255);
    CT(g_f_small, M, 22, "SUGGESTED FEEDS");
    CT(g_f_title, M, 44, "Offered, never added for you");
    HRule(100);
    int y = 126;
    for (int i = 0; i < RSS_SUGGESTED_COUNT; ++i) {
        bool added = FindFeedByUrl(kRssSuggested[i].url) >= 0;
        char row[220];
        int n = ru_append(row, (int)sizeof(row), 0, added ? "" : "+  ");
        n = ru_append(row, (int)sizeof(row), n, kRssSuggested[i].name);
        if (added) {
            ru_append(row, (int)sizeof(row), n, "  -  added");
        }
        CT(g_f_body, M, y, row);
        CT(g_f_small, M, y + 34, kRssSuggested[i].url);
        HRule(y + 72);
        if (!added) {
            AddHit(M, y - 8, g_w - 2 * M, 82, ACT_SUGGEST + i);
        }
        y += 92;
    }
    if (S.feed_count == 0) {
        CT(g_f_small, M, y + 8, "Tap a row to add it. You can remove it later in Feeds.");
    }
    int by = g_h - 76;
    Box(M, by, 150, 52, "Back", false);
    AddHit(M, by, 150, 52, ACT_BACK);
    Refresh(MOS_REFRESH_FULL);
    A->canvas_commit(H, g_canvas);
}

static void ShowArchive(void) {
    g_screen = SCR_ARCHIVE;
    MakeCanvas(OnCanvasEvent);
    A->canvas_clear(H, g_canvas, 255);
    DrawMasthead("ARCHIVE", "Kept items", "KEPT");

    if (S.kept_count == 0) {
        CT(g_f_body, M, 140, "Nothing kept yet.");
        CT(g_f_ui, M, 196, "Tap Keep while reading and the item waits here,");
        CT(g_f_ui, M, 232, "with its text saved for offline reading.");
    } else {
        int rows = (g_h - 150 - 130) / 92;
        if (rows < 1) {
            rows = 1;
        }
        int pages = (S.kept_count + rows - 1) / rows;
        if (g_digest_page >= pages) {
            g_digest_page = pages - 1;
        }
        int first = g_digest_page * rows;
        int y = 122;
        for (int i = first; i < S.kept_count && i < first + rows; ++i) {
            RssKept* k = &S.kept[i];
            int stamp_w = TextW(g_f_small, "KEPT") + 18;
            int title_w = g_w - 2 * M - stamp_w - 10;
            char title[RSS_TITLE_MAX];
            ru_copy(title, (int)sizeof(title), k->title[0] != '\0' ? k->title : "Untitled");
            Ellipsize(title, (int)sizeof(title), g_f_title, title_w);
            CT(g_f_title, M, y, title);
            StampRight(y + 2, "KEPT", false);
            char meta[RSS_FEED_NAME_MAX + 48];
            char age[24];
            age[0] = '\0';
            ru_age(k->saved, Now(), age, (int)sizeof(age));
            int n = ru_append(meta, (int)sizeof(meta), 0, k->feed[0] != '\0' ? k->feed : "Feed");
            n = ru_append(meta, (int)sizeof(meta), n, "  -  kept ");
            (void)ru_append(meta, (int)sizeof(meta), n, age);
            Ellipsize(meta, (int)sizeof(meta), g_f_small, g_w - 2 * M);
            CT(g_f_small, M, y + 40, meta);
            HRule(y + 74);
            AddHit(M, y - 8, g_w - 2 * M, 82, ACT_KEPT + i);
            y += 92;
        }
        if (pages > 1) {
            char page[24];
            int pn = ru_append_int(page, (int)sizeof(page), 0, g_digest_page + 1);
            pn = ru_append(page, (int)sizeof(page), pn, " / ");
            ru_append_int(page, (int)sizeof(page), pn, pages);
            int pw = TextW(g_f_small, page);
            CT(g_f_small, g_w - M - pw, g_h - 118, page);
            AddHit(0, g_h - 130, g_w / 2, 28, ACT_DIGEST_PREV);
            AddHit(g_w / 2, g_h - 130, g_w / 2, 28, ACT_DIGEST_NEXT);
        }
    }

    int by = g_h - 76;
    Box(M, by, 150, 52, "Back", false);
    AddHit(M, by, 150, 52, ACT_BACK);
    Refresh(MOS_REFRESH_FULL);
    A->canvas_commit(H, g_canvas);
}

static void OnDaily(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    int n = (int)(intptr_t)context;
    if (n < 5 || n > 20) {
        return;
    }
    S.daily = n;
    rs_setting_store(A, H, S.daily, S.auto_fetch);
    ShowSettings();
}

static void OnToggleAuto(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    S.auto_fetch = !S.auto_fetch;
    rs_setting_store(A, H, S.daily, S.auto_fetch);
    ShowSettings();
}

static void OnSettingsBack(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        ShowHome();
    }
}

static void ShowSettings(void) {
    g_screen = SCR_SETTINGS;
    ClearWidgets();
    LabelAt(M, 18, g_w - 2 * M, 46, "Digest settings", FONT_TITLE);
    LabelAt(M, 74, g_w - 2 * M, 30, "The digest never grows to more than this in a day.", FONT_SMALL);

    LabelAt(M, 130, g_w - 2 * M, 30, "Items a day", FONT_UI);
    int bw = (g_w - 2 * M - 30) / 4;
    int choices[4] = {5, 10, 15, 20};
    for (int i = 0; i < 4; ++i) {
        char label[8];
        ru_append_int(label, (int)sizeof(label), 0, choices[i]);
        void* b = ButtonAt(M + i * (bw + 10), 166, bw, 52, label, OnDaily, (void*)(intptr_t)choices[i]);
        if (b != NULL && S.daily == choices[i]) {
            Styled(b, FONT_UI, MOS_ALIGN_CENTER, true);
        }
    }

    LabelAt(M, 250, g_w - 2 * M, 30, "Fetching", FONT_UI);
    char auto_label[40];
    ru_copy(auto_label, (int)sizeof(auto_label), "Auto-fetch: ");
    ru_append(auto_label, (int)sizeof(auto_label), ru_len(auto_label), S.auto_fetch ? "On" : "Off");
    ButtonAt(M, 286, g_w - 2 * M, 52, auto_label, OnToggleAuto, NULL);
    LabelAt(M, 352, g_w - 2 * M, 24, "Tries once when you first open the app each day.", FONT_SMALL);
    LabelAt(M, 380, g_w - 2 * M, 24, "Without Wi-Fi it falls back to saved items, never a retry loop.", FONT_SMALL);

    LabelAt(M, 430, g_w - 2 * M, 30, "Reading", FONT_UI);
    LabelAt(M, 466, g_w - 2 * M, 26, "Tap the right side of an article to turn the page.", FONT_SMALL);
    LabelAt(M, 494, g_w - 2 * M, 26, "Done removes an item, Keep saves it,", FONT_SMALL);
    LabelAt(M, 522, g_w - 2 * M, 26, "Skip returns it tomorrow.", FONT_SMALL);

    ButtonAt(M, g_h - 76, 180, 52, "Back", OnSettingsBack, NULL);
    Refresh(MOS_REFRESH_FULL);
}

/* --------------------------------------------------------------- the flow */

static void ShowHome(void) {
    int32_t now = Now();
    S.now = now;
    int32_t today = ru_day(now);
    if (S.queue_day != -1 && S.queue_day != today) {
        S.queue_count = 0;
    }
    bool rebuilt = BuildQueue(now);
    if (rebuilt) {
        rs_save_queue(&S, A, H);
    }
    if (S.queue_day == today && S.queue_count == 0) {
        ShowEnd();
    } else if (S.queue_count > 0) {
        ShowDigest();
    } else {
        ShowEmpty();
    }
}

static void OpenQueueItem(int index) {
    if (index < 0 || index >= S.queue_count) {
        ShowDigest();
        return;
    }
    RssQueueItem* q = &S.queue[index];
    g_view_archive = 0;
    g_view_index = index;
    ru_copy(g_view_key, (int)sizeof(g_view_key), q->key);
    ru_copy(g_view_feed, (int)sizeof(g_view_feed), q->feed);
    ru_copy(g_view_title, (int)sizeof(g_view_title), q->title);
    ru_copy(g_view_link, (int)sizeof(g_view_link), q->link);
    ru_copy(g_view_summary, (int)sizeof(g_view_summary), q->summary);
    g_view_pub = q->pub;
    g_turns = 0;
    g_turns_saved = 0;
    LoadArticleText();
    ShowReader();
}

static void OpenKeptItem(int index) {
    if (index < 0 || index >= S.kept_count) {
        ShowArchive();
        return;
    }
    RssKept* k = &S.kept[index];
    g_view_archive = 1;
    g_view_index = index;
    ru_copy(g_view_key, (int)sizeof(g_view_key), k->key);
    ru_copy(g_view_feed, (int)sizeof(g_view_feed), k->feed);
    ru_copy(g_view_title, (int)sizeof(g_view_title), k->title);
    ru_copy(g_view_link, (int)sizeof(g_view_link), k->link);
    g_view_summary[0] = '\0';
    g_view_pub = k->pub;
    g_turns = 0;
    g_turns_saved = 0;
    LoadArticleText();
    ShowReader();
}

static void RemoveQueueIndex(int index) {
    if (index < 0 || index >= S.queue_count) {
        return;
    }
    for (int i = index + 1; i < S.queue_count; ++i) {
        S.queue[i - 1] = S.queue[i];
    }
    --S.queue_count;
}

static void AddKept(const RssQueueItem* q) {
    int at = -1;
    for (int i = 0; i < S.kept_count; ++i) {
        if (ru_eq(S.kept[i].key, q->key)) {
            at = i;
            break;
        }
    }
    if (at < 0) {
        if (S.kept_count >= RSS_MAX_KEPT) {
            /* the archive is newest-first, so drop the oldest at the end */
            --S.kept_count;
        }
        for (int i = S.kept_count; i > 0; --i) {
            S.kept[i] = S.kept[i - 1];
        }
        at = 0;
        ++S.kept_count;
    }
    RssKept* k = &S.kept[at];
    memset(k, 0, sizeof(*k));
    ru_copy(k->key, (int)sizeof(k->key), q->key);
    ru_copy(k->feed, (int)sizeof(k->feed), q->feed);
    ru_copy(k->title, (int)sizeof(k->title), q->title);
    ru_copy(k->link, (int)sizeof(k->link), q->link);
    k->pub = q->pub;
    k->saved = Now();
    rs_save_kept(&S, A, H);
}

static void TurnReader(int delta) {
    int target = g_page + delta;
    if (target < 0) {
        Toast("First page");
        return;
    }
    if (target >= g_pages) {
        Toast("Last page");
        return;
    }
    g_page = target;
    int line = g_page * g_lpp;
    g_art_off = line < g_line_count ? g_line_off[line] : 0;
    ++g_turns;
    uint32_t mode = (g_turns % 8 == 0) ? MOS_REFRESH_CLEAN : MOS_REFRESH_FAST;
    DrawReader(mode);
    if (g_turns - g_turns_saved >= 4) {
        SaveReaderPos();
    }
}

/* ---------------------------------------------------------------- actions */

static void ReaderAction(int action) {
    if (action == ACT_BACK) {
        SaveReaderPos();
        if (g_view_archive) {
            ShowArchive();
        } else {
            ShowDigest();
        }
        return;
    }
    if (action == ACT_PREV) {
        TurnReader(-1);
        return;
    }
    if (action == ACT_NEXT) {
        TurnReader(1);
        return;
    }
    if (g_view_archive) {
        return;
    }
    if (g_view_index < 0 || g_view_index >= S.queue_count) {
        ShowDigest();
        return;
    }
    RssQueueItem q;
    q = S.queue[g_view_index];
    SaveReaderPos();
    if (action == ACT_DONE) {
        SeenMark(q.key, RSS_SEEN_DONE);
        RemoveQueueIndex(g_view_index);
        rs_save_seen(&S, A, H);
        rs_save_queue(&S, A, H);
        if (S.queue_count == 0) {
            ShowEnd();
        } else {
            ShowDigest();
        }
        return;
    }
    if (action == ACT_KEEP) {
        SeenMark(q.key, RSS_SEEN_KEPT);
        if (!rs_article_exists(A, H, q.key) && g_text_len > 0) {
            (void)rs_article_write(A, H, q.key, g_text, g_text_len);
        }
        AddKept(&q);
        RemoveQueueIndex(g_view_index);
        rs_save_seen(&S, A, H);
        rs_save_queue(&S, A, H);
        Toast("Kept in the archive");
        if (S.queue_count == 0) {
            ShowEnd();
        } else {
            ShowDigest();
        }
        return;
    }
    if (action == ACT_SKIP) {
        SeenMark(q.key, RSS_SEEN_SKIPPED);
        RemoveQueueIndex(g_view_index);
        rs_save_seen(&S, A, H);
        rs_save_queue(&S, A, H);
        if (S.queue_count == 0) {
            ShowEnd();
        } else {
            int next = g_view_index;
            if (next >= S.queue_count) {
                next = S.queue_count - 1;
            }
            OpenQueueItem(next);
        }
        return;
    }
}

static void SuggestAction(int action) {
    if (action == ACT_BACK) {
        ShowFeeds();
        return;
    }
    if (action >= ACT_SUGGEST && action < ACT_SUGGEST + RSS_SUGGESTED_COUNT) {
        int i = action - ACT_SUGGEST;
        if (FindFeedByUrl(kRssSuggested[i].url) >= 0) {
            Toast("Already added");
            return;
        }
        if (AddFeedUrl(kRssSuggested[i].url)) {
            char msg[64];
            ru_copy(msg, (int)sizeof(msg), "Added ");
            ru_append(msg, (int)sizeof(msg), ru_len(msg), kRssSuggested[i].name);
            Toast(msg);
            ShowSuggest();
        }
    }
}

static void HomeAction(int action) {
    if (action >= ACT_OPEN && action < ACT_OPEN + RSS_MAX_QUEUE) {
        OpenQueueItem(action - ACT_OPEN);
        return;
    }
    if (action >= ACT_KEPT && action < ACT_KEPT + RSS_MAX_KEPT) {
        OpenKeptItem(action - ACT_KEPT);
        return;
    }
    switch (action) {
        case ACT_FEEDS:
        case ACT_ADDFEEDS:
            g_feed_sel = -1;
            ShowFeeds();
            break;
        case ACT_SUGGESTED:
            ShowSuggest();
            break;
        case ACT_ARCHIVE:
            g_digest_page = 0;
            ShowArchive();
            break;
        case ACT_SETTINGS:
            ShowSettings();
            break;
        case ACT_GET:
            if (S.feed_count == 0) {
                g_feed_sel = -1;
                ShowFeeds();
            } else {
                FetchAll(true);
                g_digest_page = 0;
                ShowHome();
            }
            break;
        case ACT_BACK:
            ShowHome();
            break;
        case ACT_DIGEST_PREV: {
            if (g_digest_page > 0) {
                --g_digest_page;
                if (g_screen == SCR_ARCHIVE) {
                    ShowArchive();
                } else {
                    ShowDigest();
                }
            }
            break;
        }
        case ACT_DIGEST_NEXT: {
            int rows = RowsPerPage();
            int pages = (S.queue_count + rows - 1) / rows;
            if (g_screen == SCR_ARCHIVE) {
                rows = (g_h - 150 - 130) / 92;
                if (rows < 1) {
                    rows = 1;
                }
                pages = (S.kept_count + rows - 1) / rows;
            }
            if (g_digest_page + 1 < pages) {
                ++g_digest_page;
                if (g_screen == SCR_ARCHIVE) {
                    ShowArchive();
                } else {
                    ShowDigest();
                }
            }
            break;
        }
        default:
            break;
    }
}

/* --------------------------------------------------------------- callbacks */

static void OnCanvasEvent(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if (event == MOS_EVENT_TOUCH) {
        const mos_touch_event_t* t = (const mos_touch_event_t*)data;
        if (t == NULL || t->phase != MOS_TOUCH_UP) {
            return;
        }
        int action = HitAt(t->x, t->y);
        if (action == ACT_NONE) {
            return;
        }
        if (g_screen == SCR_DIGEST || g_screen == SCR_EMPTY || g_screen == SCR_END ||
            g_screen == SCR_ARCHIVE) {
            HomeAction(action);
        } else if (g_screen == SCR_READ) {
            ReaderAction(action);
        } else if (g_screen == SCR_SUGGEST) {
            SuggestAction(action);
        }
        return;
    }
    if (event == MOS_EVENT_KEY) {
        const mos_key_event_t* k = (const mos_key_event_t*)data;
        if (k == NULL) {
            return;
        }
        if (g_screen == SCR_READ) {
            switch (k->key) {
                case MOS_KEY_LEFT:
                case MOS_KEY_UP:
                case MOS_KEY_PAGEUP:
                    TurnReader(-1);
                    break;
                case MOS_KEY_RIGHT:
                case MOS_KEY_DOWN:
                case MOS_KEY_PAGEDOWN:
                case MOS_KEY_ENTER:
                    TurnReader(1);
                    break;
                case MOS_KEY_ESC:
                case MOS_KEY_HOME:
                    ReaderAction(ACT_BACK);
                    break;
                case MOS_KEY_CHAR:
                    if (k->text != NULL) {
                        if (ru_eq_ci(k->text, "d")) {
                            ReaderAction(ACT_DONE);
                        } else if (ru_eq_ci(k->text, "k")) {
                            ReaderAction(ACT_KEEP);
                        } else if (ru_eq_ci(k->text, "s")) {
                            ReaderAction(ACT_SKIP);
                        } else if (ru_eq_ci(k->text, "b")) {
                            ReaderAction(ACT_BACK);
                        } else if (ru_eq_ci(k->text, " ")) {
                            TurnReader(1);
                        }
                    }
                    break;
                default:
                    break;
            }
            return;
        }
        if (g_screen == SCR_DIGEST || g_screen == SCR_ARCHIVE) {
            if (k->key == MOS_KEY_LEFT || k->key == MOS_KEY_UP || k->key == MOS_KEY_PAGEUP) {
                HomeAction(ACT_DIGEST_PREV);
            } else if (k->key == MOS_KEY_RIGHT || k->key == MOS_KEY_DOWN || k->key == MOS_KEY_PAGEDOWN) {
                HomeAction(ACT_DIGEST_NEXT);
            }
        }
    }
}

/* ------------------------------------------------------------------ entry */

static void LoadFonts(void) {
    g_f_big = A->font_load != NULL ? A->font_load(H, "serif", FONT_BIG) : NULL;
    g_f_title = A->font_load != NULL ? A->font_load(H, "serif", FONT_TITLE) : NULL;
    g_f_body = A->font_load != NULL ? A->font_load(H, "serif", FONT_BODY) : NULL;
    g_f_ui = A->font_load != NULL ? A->font_load(H, "sans", FONT_UI) : NULL;
    g_f_small = A->font_load != NULL ? A->font_load(H, "sans", FONT_SMALL) : NULL;
    if (g_f_body == NULL && A->font_load != NULL) {
        g_f_body = A->font_load(H, NULL, FONT_BODY);
    }
    if (g_f_title == NULL && A->font_load != NULL) {
        g_f_title = A->font_load(H, NULL, FONT_TITLE);
    }
    if (g_f_ui == NULL && A->font_load != NULL) {
        g_f_ui = A->font_load(H, NULL, FONT_UI);
    }
    if (g_f_small == NULL && A->font_load != NULL) {
        g_f_small = A->font_load(H, NULL, FONT_SMALL);
    }
    if (g_f_big == NULL && A->font_load != NULL) {
        g_f_big = A->font_load(H, NULL, FONT_BIG);
    }
}

static void Start(void) {
    S.now = Now();
    if (S.feed_count > 0 && S.auto_fetch && S.queue_day != ru_day(S.now)) {
        FetchAll(true);
        (void)BuildQueue(Now());
        rs_save_queue(&S, A, H);
        ShowHome();
        return;
    }
    ShowHome();
}

void mos_app_pause(void* host) {
    (void)host;
    if (g_screen == SCR_READ) {
        SaveReaderPos();
    }
}

void mos_app_resume(void* host) {
    (void)host;
}

int mos_app_main(int argc, char** argv) {
    if (argc != 1 || argv == NULL || argv[0] == NULL) {
        return 1;
    }
    A = (const struct mos_api*)argv[0];
    if (A->abi_version != MOS_ABI_VERSION) {
        return 2;
    }
    if (!MOS_HAS_FIELD(A, text_wrap) || !MOS_HAS_FIELD(A, canvas_commit) || !MOS_HAS_FIELD(A, list) ||
        !MOS_HAS_FIELD(A, file_open) || !MOS_HAS_FIELD(A, setting_get)) {
        return 3;
    }
    if ((A->caps & (MOS_CAP_UI | MOS_CAP_FONTS | MOS_CAP_STORAGE)) !=
        (MOS_CAP_UI | MOS_CAP_FONTS | MOS_CAP_STORAGE)) {
        return 4;
    }
    if (A->root == NULL || A->label == NULL || A->button == NULL || A->text_area == NULL ||
        A->list == NULL || A->list_row_add == NULL || A->set_text == NULL || A->get_text == NULL ||
        A->destroy == NULL || A->text_measure == NULL || A->text_wrap == NULL || A->canvas == NULL ||
        A->canvas_clear == NULL || A->canvas_text == NULL || A->canvas_rect == NULL ||
        A->canvas_commit == NULL || A->file_open == NULL || A->file_read == NULL ||
        A->file_write == NULL || A->file_close == NULL || A->setting_get == NULL ||
        A->setting_set == NULL || A->time_epoch == NULL) {
        return 5;
    }
    H = A->host_context;
    ROOT = A->root(H);
    if (ROOT == NULL) {
        return 6;
    }
    g_w = A->width;
    g_h = A->height;
    if (g_w < 320 || g_h < 320) {
        return 7;
    }
    g_screen = SCR_DIGEST;
    g_notice[0] = '\0';
    g_net_down = false;
    g_feed_sel = -1;
    g_digest_page = 0;
    g_text_len = 0;
    g_view_key[0] = '\0';
    g_view_archive = 0;
    g_view_index = 0;
    LoadFonts();
    rs_load(&S, A, H);
    Start();
    return 0;
}
