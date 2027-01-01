/*
 * Wikipedia for Mos - search and read Wikipedia on an e-ink panel.
 *
 * v1: Search (10 results, HTML-stripped snippets), article reading with
 * text_wrap pagination (section headings kept), tap zones + keys, edition
 * picker (en/de/fr/es/it/ja/zh), last 8 articles + 4 searches cached for
 * offline reading, and an explicit rate limiter for the Wikimedia API.
 *
 * Wikimedia needs no auth but asks for a descriptive User-Agent and limits
 * anonymous reads (~200 req/min per IP, 429 on abuse). This app sends
 * WIKI_UA, never polls or prefetches, counts at most 3 requests per
 * wall-clock second, and on HTTP 429 backs off 30 s, then 60, 120, 240, 300 s
 * until a success resets it. Every request is one user action (search; open =
 * summary + extract), so normal use stays far under the limit.
 *
 * E-ink: the reader is one canvas, cleared once and committed once per page
 * turn; display_refresh(FAST) on turns, CLEAN every 8, FULL on a new view.
 * No animation, no timers, no per-second repaint.
 */
#include "mos_api.h"

#include <string.h>

#include "masthead.h"
#include "wiki_cache.h"
#include "wiki_json.h"
#include "wiki_links.h"
#include "wiki_net.h"
#include "wiki_offline.h"
#include "wiki_page.h"
#include "wiki_text.h"
#include "wiki_types.h"

#define MARGIN 28
#define HEAD_Y (g_height < 700 ? 8 : 76)
#define DESC_Y (HEAD_Y + 56)
#define RULE_Y (DESC_Y + 30)
#define BODY_TOP (RULE_Y + 16)
#define BODY_BOTTOM (g_height - 66)
#define FOOT_Y (g_height - 46)
#define FOOT_RULE (g_height - 62)

#define FONT_BODY 30
#define FONT_HEAD 36
#define FONT_UI 22
#define FONT_SMALL 18

enum { SCR_SEARCH = 0, SCR_ARTICLE, SCR_MENU, SCR_ERROR };

/* status kinds are kept for wording, not colour (1-bit panel) */
enum { ST_NONE = 0, ST_INFO, ST_WARN, ST_ERROR };

typedef enum { LIST_HITS = 0, LIST_RECENTS = 1, LIST_HOME = 2 } wiki_list_t;

/* Home suggestion card: one article plus a few links to other articles. */
typedef struct {
    char title[WIKI_TITLE_MAX];
    char desc[WIKI_DESC_MAX];
    char links[WIKI_SUGGEST_LINKS][WIKI_TITLE_MAX];
    int link_count;
    bool valid;
} WikiSuggestion;

typedef struct {
    char title[WIKI_TITLE_MAX];
    char lang[WIKI_LANG_MAX];
} WikiHistEntry;

static const struct mos_api* A;
static void* H;
static void* ROOT;
static int g_width;
static int g_height;

static int g_screen;

static char g_lang[WIKI_LANG_MAX];
static int g_lang_idx;

static WikiCache g_cache;
static WikiRate g_rate;

static char g_query[WIKI_QUERY_MAX];
static WikiSearch g_search;
static wiki_list_t g_list_mode;
static int g_row_map[WIKI_CACHE_ARTICLES + WIKI_MAX_HITS];
static int g_row_count;

static WikiArticle g_art;
static char g_text[WIKI_TEXT_MAX];
static int32_t g_text_len;
static WikiLayout g_layout;
static WikiPage g_view;
static int32_t g_page_off[WIKI_MAX_PAGES];
static int32_t g_pages;
static int32_t g_page;
static int32_t g_art_offset;
static bool g_art_offline;
static bool g_art_pack;
static char g_art_status[180];
static int g_turns;
static int g_turns_since_save;

static char g_status[200];

static char g_err_title[WIKI_TITLE_MAX];
static char g_err_msg[220];
static int g_err_retry; /* 0 = article, 1 = search */

static char g_rx[WIKI_RX_MAX];
static char g_url[WIKI_URL_MAX];

static WikiLinkSet g_links;
static WikiLinkTitles g_online_titles;
static WikiHistEntry g_hist[WIKI_HISTORY_MAX];
static int g_hist_n;

static WikiSuggestion g_sugg;
static uint32_t g_sugg_seed;
static uint32_t g_sugg_seq;
static bool g_sugg_loaded;
static char g_sugg_msg[180];

static void* g_home_canvas;
static int g_home_w;
static int g_home_h;
static mos_rect_t g_home_card_rect;
static mos_rect_t g_home_next_rect;
static mos_rect_t g_home_link_rect[WIKI_SUGGEST_LINKS];
static int g_home_link_count;

/* Line positions from the last page draw, for link hit-testing. */
static int32_t g_line_y[WIKI_MAX_LINES];
static int32_t g_line_h[WIKI_MAX_LINES];
static int32_t g_line_off[WIKI_MAX_LINES];
static int32_t g_line_len[WIKI_MAX_LINES];
static uint8_t g_line_kind[WIKI_MAX_LINES];
static int g_line_count;

static const void* g_title_font;
static const void* g_body_font;
static const void* g_head_font;
static const void* g_card_font;
static const void* g_ui_font;
static const void* g_small_font;
static const void* g_tiny_font;

static void* g_widgets[WIKI_MAX_WIDGETS];
static int g_widget_count;
static void* g_canvas;
static void* w_query;

/* ------------------------------------------------------------------ basics */

static void Track(void* widget) {
    if (widget != NULL && g_widget_count < WIKI_MAX_WIDGETS) {
        g_widgets[g_widget_count++] = widget;
    }
}

static void DestroyWidgets(void) {
    if (A != NULL && A->destroy != NULL) {
        for (int i = g_widget_count - 1; i >= 0; --i) {
            A->destroy(H, g_widgets[i]);
        }
    }
    g_widget_count = 0;
    g_canvas = NULL;
    w_query = NULL;
}

static void Refresh(uint32_t mode) {
    if (A != NULL && MOS_HAS_FIELD(A, display_refresh) && A->display_refresh != NULL) {
        A->display_refresh(H, mode);
    }
}

/* Full-screen clean repaint: clears keyboard ghosts and old screen content.
 * display_refresh applies to the next commit; invalidate(NULL) marks the whole
 * screen dirty and asks the shell for a full refresh as well. */
static void ForceFullRepaint(void) {
    if (A == NULL) {
        return;
    }
    Refresh(MOS_REFRESH_FULL);
    if (A->invalidate != NULL) {
        A->invalidate(H, NULL);
    }
}

static void HideKeyboard(void) {
    if (A != NULL && w_query != NULL && A->show_keyboard != NULL) {
        A->show_keyboard(H, w_query, false);
    }
}

static void Toast(const char* text) {
    if (A != NULL && A->toast != NULL && text != NULL) {
        A->toast(H, text);
    }
}

static void SetStatus(int kind, const char* text) {
    (void)kind;
    wt_copy(g_status, (int)sizeof(g_status), text != NULL ? text : "");
}

static int32_t NowS(void) {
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

/* " Retry in N s." for a 429, appended to a status/reason buffer. */
static int AppendRetry(int rc, char* s, int cap, int n) {
    if (rc != 429 || g_rate.block_until_s <= 0) {
        return n;
    }
    int32_t wait = g_rate.block_until_s - NowS();
    if (wait < 0) {
        wait = 0;
    }
    n = wt_append(s, cap, n, " Retry in ");
    n = wt_append_int(s, cap, n, wait);
    return wt_append(s, cap, n, " s.");
}

static void Styled(void* widget, int size, mos_align_t align, bool filled) {
    if (widget == NULL || A->set_style == NULL) {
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
    void* label = A->label(H, ROOT, r, text != NULL ? text : "");
    Track(label);
    Styled(label, size, MOS_ALIGN_LEFT, false);
    return label;
}

static void* ButtonAt(int x, int y, int w, int h, const char* text, mos_event_cb cb) {
    mos_rect_t r = {x, y, w, h};
    void* button = A->button(H, ROOT, r, text, cb, NULL);
    Track(button);
    return button;
}

static void* AreaAt(int x, int y, int w, int h, const char* text, uint32_t max, mos_event_cb cb) {
    mos_rect_t r = {x, y, w, h};
    void* area = A->text_area(H, ROOT, r, text != NULL ? text : "", max, cb, NULL);
    Track(area);
    return area;
}

static void* ListAt(int x, int y, int w, int h, mos_event_cb cb) {
    mos_rect_t r = {x, y, w, h};
    void* list = A->list(H, ROOT, r, cb, NULL);
    Track(list);
    if (list && A->set_style) {
        mos_style_t st = {.font_size = 20, .align = MOS_ALIGN_LEFT, .radius = 0, .border = 1};
        A->set_style(H, list, &st);
    }
    return list;
}

static int32_t TextW(const void* font, const char* text) {
    int32_t w = 0;
    int32_t h = 0;
    if (A->text_measure != NULL) {
        A->text_measure(H, font, text, 0, &w, &h);
    }
    return w;
}

static void Ellipsize(char* s, int cap, const void* font, int32_t maxw) {
    if (s == NULL || cap <= 0 || maxw <= 0) {
        return;
    }
    if (TextW(font, s) <= maxw) {
        return;
    }
    maxw -= TextW(font, "...");
    int n = wt_len(s);
    while (n > 0) {
        --n;
        while (n > 0 && (((unsigned char)s[n]) & 0xC0) == 0x80) {
            --n; /* never cut a UTF-8 sequence in half */
        }
        s[n] = '\0';
        if (TextW(font, s) <= maxw) {
            break;
        }
    }
    int k = wt_len(s);
    if (k + 3 < cap) {
        s[k] = '.';
        s[k + 1] = '.';
        s[k + 2] = '.';
        s[k + 3] = '\0';
    }
}

/* ------------------------------------------------------------------ fonts */

static const void* WantFont(const char* family, int size) {
    if (A->font_load == NULL) {
        return NULL;
    }
    const void* f = A->font_load(H, family, size);
    if (f == NULL) {
        f = A->font_load(H, NULL, size);
    }
    return f;
}

static void LoadFonts(void) {
    g_title_font = WantFont("serif", 44);
    g_body_font = WantFont("sans", FONT_BODY);
    g_head_font = WantFont("serif", FONT_HEAD);
    g_card_font = WantFont("serif", 30);
    g_ui_font = WantFont("sans", FONT_UI);
    g_small_font = WantFont("sans", FONT_SMALL);
    g_tiny_font = WantFont("sans", 16);
}

/* --------------------------------------------------------------- settings */

static void LoadLang(void) {
    char code[WIKI_LANG_MAX];
    if (A->setting_get != NULL && A->setting_get(H, "wikipedia.lang", code, (uint32_t)sizeof(code))) {
        for (int i = 0; i < WIKI_LANG_COUNT; ++i) {
            if (wt_eq_ci(code, kWikiLangs[i].code)) {
                g_lang_idx = i;
                wt_copy(g_lang, (int)sizeof(g_lang), kWikiLangs[i].code);
                return;
            }
        }
    }
    g_lang_idx = 0;
    wt_copy(g_lang, (int)sizeof(g_lang), kWikiLangs[0].code);
}

static void SaveLang(void) {
    if (A->setting_set != NULL) {
        A->setting_set(H, "wikipedia.lang", g_lang);
    }
}

static void CycleLang(void) {
    g_lang_idx = (g_lang_idx + 1) % WIKI_LANG_COUNT;
    wt_copy(g_lang, (int)sizeof(g_lang), kWikiLangs[g_lang_idx].code);
    SaveLang();
}

static void PosKey(char* out, int cap) {
    int n = 0;
    n = wt_append(out, cap, n, "wikipedia.pos.");
    n = wt_append(out, cap, n, g_art.lang);
    n = wt_append_char(out, cap, n, '_');
    (void)wt_append_hex8(out, cap, n, wt_hash32(g_art.title));
}

static void LoadPosition(void) {
    g_art_offset = 0;
    char key[64];
    char val[16];
    PosKey(key, (int)sizeof(key));
    if (A->setting_get != NULL && A->setting_get(H, key, val, (uint32_t)sizeof(val))) {
        g_art_offset = wt_parse_int(val, 0);
        if (g_art_offset < 0) {
            g_art_offset = 0;
        }
        if (g_art_offset > g_text_len) {
            g_art_offset = g_text_len;
        }
    }
}

static void SavePosition(void) {
    if (g_art.title[0] == '\0' || A->setting_set == NULL) {
        return;
    }
    char key[64];
    char val[16];
    wt_itoa(g_art_offset, val);
    PosKey(key, (int)sizeof(key));
    A->setting_set(H, key, val);
    g_turns_since_save = 0;
}

/* ------------------------------------------------------------- pagination */

static void Paginate(void) {
    wp_layout(&g_layout, A, H, g_body_font, g_head_font, g_width - MARGIN * 2, BODY_TOP, BODY_BOTTOM);
    g_pages = wp_index(&g_layout, g_text, g_text_len, g_page_off, WIKI_MAX_PAGES);
    if (g_pages <= 0) {
        g_pages = 1;
        g_page_off[0] = 0;
    }
    g_page = wp_page_at(g_page_off, g_pages, g_art_offset);
    if (g_page >= g_pages) {
        g_page = g_pages - 1;
    }
    wp_build(&g_layout, g_text, g_text_len, g_page_off[g_page], &g_view);
}

static void DrawPage(uint32_t mode);

static void ShowArticle(uint32_t mode);

static void ShowMenu(void);

static void ShowSearch(void);

static void ShowError(void);

static void OpenArticle(const char* title, const char* lang);
static void OpenArticleEx(const char* title, const char* lang, bool keep_history);
static void OpenLink(const char* title);
static void GoBackArticle(void);
static void DrawHome(uint32_t mode);
static void OnHomeEvent(void* widget, mos_event_t event, void* data, void* context);
static void NextSuggestion(int delta);
static void InvalidateSuggestion(void);
static void EnsureSuggestion(void);

static void SavePositionIfReading(void) {
    if (g_screen == SCR_ARTICLE || g_screen == SCR_MENU) {
        SavePosition();
    }
}

static void TurnPage(int32_t delta) {
    int32_t target = g_page + delta;
    if (target < 0) {
        Toast("First page");
        return;
    }
    if (target >= g_pages) {
        Toast("Last page");
        return;
    }
    g_page = target;
    g_art_offset = g_page_off[g_page];
    wp_build(&g_layout, g_text, g_text_len, g_page_off[g_page], &g_view);
    ++g_turns;
    uint32_t mode = (g_turns % 4 == 0) ? MOS_REFRESH_CLEAN : MOS_REFRESH_FAST;
    DrawPage(mode);
    if (++g_turns_since_save >= 5) {
        SavePosition();
    }
}

/* -------------------------------------------------------------- the reader */

static void PaperText(const void* font, int32_t x, int32_t y, const char* text) {
    if (g_canvas != NULL && A->canvas_text != NULL && text != NULL) {
        A->canvas_text(H, g_canvas, font, x, y, text, 0);
    }
}

static void Rule(int32_t y) {
    if (g_canvas == NULL || A->canvas_rect == NULL) {
        return;
    }
    mos_rect_t r;
    r.x = MARGIN;
    r.y = y;
    r.w = g_width - MARGIN * 2;
    r.h = 1;
    A->canvas_rect(H, g_canvas, r, 0, 0, true);
}

static int32_t PagePercent(void) {
    if (g_text_len <= 0) {
        return 0;
    }
    int32_t off = (g_page < g_pages) ? g_page_off[g_page] : 0;
    int32_t pct = (int32_t)(((int64_t)off * 100) / g_text_len);
    if (pct < 0) {
        pct = 0;
    }
    if (pct > 100) {
        pct = 100;
    }
    return pct;
}

static void DrawPage(uint32_t mode) {
    if (g_canvas == NULL) {
        return;
    }
    A->canvas_clear(H, g_canvas, 255);
    int x = MARGIN;
    int w = g_width - MARGIN * 2;

    char page[32];
    int pn = 0;
    pn = wt_append_int(page, (int)sizeof(page), pn, g_page + 1);
    pn = wt_append(page, (int)sizeof(page), pn, " / ");
    (void)wt_append_int(page, (int)sizeof(page), pn, g_pages);
    int32_t pw = TextW(g_ui_font, page);

    if (g_height >= 700) {
        if (A->canvas_blit != NULL) {
            A->canvas_blit(H, g_canvas, &masthead, x, 9, 128);
        } else {
            PaperText(g_ui_font, x, 16, "Wikipedia");
        }
        PaperText(g_ui_font, g_width - x - TextW(g_ui_font, g_art.lang), 22, g_art.lang);
        Rule(64);
    }
    char title[WIKI_TITLE_MAX];
    wt_copy(title, (int)sizeof(title), g_art.title);
    Ellipsize(title, (int)sizeof(title), g_title_font, w - pw - 16);
    PaperText(g_title_font, x, HEAD_Y, title);
    PaperText(g_ui_font, g_width - MARGIN - pw, HEAD_Y + 14, page);

    char sub[WIKI_DESC_MAX + 64];
    /* Keep offline and truncation notices visible even with a long description.
     * The menu carries the full save date and network status. */
    int sn = wt_append(sub, sizeof(sub), 0,
                       g_art_pack ? "Offline pack" : (g_art_offline ? "Saved copy" : ""));
    if (g_art.truncated) {
        sn = wt_append(sub, sizeof(sub), sn, sn ? "  /  Article truncated" : "Article truncated");
    }
    const char* detail = g_art.desc[0] ? g_art.desc : ((g_art_offline || g_art_pack) ? "" : g_art_status);
    if (detail[0]) {
        if (sn) {
            sn = wt_append(sub, sizeof(sub), sn, "  /  ");
        }
        sn = wt_append(sub, sizeof(sub), sn, detail);
    }
    if (g_art.has_image) {
        wt_append(sub, sizeof(sub), sn, sn ? "  /  image on Wikipedia" : "Image on Wikipedia");
    }
    if (sub[0] != '\0') {
        Ellipsize(sub, (int)sizeof(sub), g_small_font, w);
        PaperText(g_small_font, x, DESC_Y, sub);
    }
    Rule(RULE_Y);

    g_line_count = 0;
    int32_t y = BODY_TOP;
    int32_t bottom = BODY_BOTTOM;
    for (int i = 0; i < g_view.count; ++i) {
        WikiLine* l = &g_view.lines[i];
        if (l->kind == 2) {
            y += l->gap;
            continue;
        }
        int32_t lh = (l->kind == 1) ? g_layout.head_h : g_layout.line_h;
        if (y + lh > bottom) {
            break;
        }
        if (g_line_count < WIKI_MAX_LINES) {
            g_line_y[g_line_count] = y;
            g_line_h[g_line_count] = lh;
            g_line_off[g_line_count] = l->off;
            g_line_len[g_line_count] = l->len;
            g_line_kind[g_line_count] = l->kind;
            ++g_line_count;
        }
        if (l->off >= 0 && l->len >= 0 && l->off + l->len <= g_text_len) {
            char saved = g_text[l->off + l->len];
            g_text[l->off + l->len] = '\0';
            const void* font = l->kind == 1 ? g_head_font : g_body_font;
            PaperText(font, x, y, g_text + l->off);
            if (A->canvas_rect != NULL && g_links.count > 0) {
                int32_t line_end = l->off + l->len;
                for (int k = 0; k < g_links.count; ++k) {
                    const WikiLinkSpan* sp = &g_links.spans[k];
                    int32_t s0 = sp->start > l->off ? sp->start : l->off;
                    int32_t e0 = (sp->start + sp->len) < line_end ? (sp->start + sp->len) : line_end;
                    if (s0 >= e0) {
                        continue;
                    }
                    int32_t r0 = s0 - l->off;
                    int32_t r1 = e0 - l->off;
                    char c0 = g_text[l->off + r0];
                    g_text[l->off + r0] = '\0';
                    int32_t w0 = TextW(font, g_text + l->off);
                    g_text[l->off + r0] = c0;
                    char c1 = g_text[l->off + r1];
                    g_text[l->off + r1] = '\0';
                    int32_t w1 = TextW(font, g_text + l->off);
                    g_text[l->off + r1] = c1;
                    if (w1 > w0) {
                        mos_rect_t ur;
                        ur.x = x + w0;
                        ur.y = y + lh - 3;
                        ur.w = w1 - w0;
                        ur.h = 1;
                        A->canvas_rect(H, g_canvas, ur, 0, 0, true);
                    }
                }
            }
            g_text[l->off + l->len] = saved;
        }
        y += lh;
    }
    if (g_view.count == 0) {
        PaperText(g_body_font, x, BODY_TOP, "No text for this page.");
    }

    Rule(FOOT_RULE);
    char pct[16];
    int cn = wt_append_int(pct, (int)sizeof(pct), 0, PagePercent());
    (void)wt_append_char(pct, (int)sizeof(pct), cn, '%');
    PaperText(g_small_font, x, FOOT_Y, pct);
    const char* hint = "Tap a link or side to turn   /   Center for menu";
    int32_t hw = TextW(g_small_font, hint);
    PaperText(g_small_font, g_width - MARGIN - hw, FOOT_Y, hint);

    if (A->canvas_rect != NULL) {
        mos_rect_t bar;
        bar.x = MARGIN;
        bar.y = FOOT_RULE + 4;
        bar.w = (w * PagePercent()) / 100;
        bar.h = 3;
        if (bar.w > 0) {
            A->canvas_rect(H, g_canvas, bar, 0, 0, true);
        }
    }

    Refresh(mode);
    if (A->canvas_commit != NULL) {
        A->canvas_commit(H, g_canvas);
    }
}

/* ---------------------------------------------------------------- screens */

static void OnQueryEvent(void* widget, mos_event_t event, void* data, void* context);
static void OnSearch(void* widget, mos_event_t event, void* data, void* context);
static void OnClear(void* widget, mos_event_t event, void* data, void* context);
static void OnEdition(void* widget, mos_event_t event, void* data, void* context);
static void OnRecent(void* widget, mos_event_t event, void* data, void* context);
static void OnRefreshSearch(void* widget, mos_event_t event, void* data, void* context);
static void OnHitRow(void* widget, mos_event_t event, void* data, void* context);
static void OnArticleEvent(void* widget, mos_event_t event, void* data, void* context);
static void OnResume(void* widget, mos_event_t event, void* data, void* context);
static void OnMenuNext(void* widget, mos_event_t event, void* data, void* context);
static void OnMenuPrev(void* widget, mos_event_t event, void* data, void* context);
static void OnMenuRefresh(void* widget, mos_event_t event, void* data, void* context);
static void OnMenuEdition(void* widget, mos_event_t event, void* data, void* context);
static void OnBackToSearch(void* widget, mos_event_t event, void* data, void* context);
static void OnRetry(void* widget, mos_event_t event, void* data, void* context);
static void OnErrorBack(void* widget, mos_event_t event, void* data, void* context);
static void OnMenuBack(void* widget, mos_event_t event, void* data, void* context);
static void OnMenuHome(void* widget, mos_event_t event, void* data, void* context);
static void OnHome(void* widget, mos_event_t event, void* data, void* context);

static const char* LangName(void) {
    for (int i = 0; i < WIKI_LANG_COUNT; ++i) {
        if (wt_eq(kWikiLangs[i].code, g_lang)) {
            return kWikiLangs[i].name;
        }
    }
    return "English";
}

static void SyncQuery(void) {
    if (w_query != NULL && A->get_text != NULL) {
        wt_copy(g_query, (int)sizeof(g_query), A->get_text(H, w_query));
        wt_trim(g_query);
    }
}

static int AppendCount(char* out, int cap, int n, uint32_t v) {
    char digits[16];
    int d = 0;
    if (v == 0) {
        digits[d++] = '0';
    }
    while (v > 0 && d < 15) {
        digits[d++] = (char)('0' + (v % 10));
        v /= 10;
    }
    for (int i = 0; i < d; ++i) {
        if (i > 0 && ((d - i) % 3) == 0) {
            n = wt_append_char(out, cap, n, ',');
        }
        n = wt_append_char(out, cap, n, digits[d - 1 - i]);
    }
    return n;
}

static void BuildPackHint(char* out, int cap, bool include_network) {
    if (out == NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    if (g_status[0]) {
        wt_copy(out, cap, g_status);
        return;
    }
    const WikiPack* pack = wo_pack_for_lang(g_lang);
    if (pack == NULL) {
        return;
    }
    int n = wt_append(out, cap, 0, "Offline pack: ");
    n = wt_append(out, cap, n, pack->name);
    n = wt_append(out, cap, n, "  /  ");
    n = AppendCount(out, cap, n, pack->articles);
    n = wt_append(out, cap, n, " articles");
    if (include_network) {
        (void)wt_append(out, cap, n, "  /  no network");
    }
}

static int g_list_top = 288;

static void* ResultList(int count) {
    int h = (count ? count : 1) * 72 + 16;
    int avail = g_height - g_list_top - 16;
    if (h > avail) {
        h = avail;
    }
    if (h < 72) {
        h = 72;
    }
    return ListAt(MARGIN, g_list_top, g_width - MARGIN * 2, h, OnHitRow);
}

static void BuildRecents(void) {
    int order[WIKI_CACHE_ARTICLES];
    int n = g_cache.art_count;
    for (int i = 0; i < n; ++i) {
        order[i] = i;
    }
    for (int i = 0; i < n; ++i) {
        for (int j = i + 1; j < n; ++j) {
            if (g_cache.art[order[j]].seq > g_cache.art[order[i]].seq) {
                int t = order[i];
                order[i] = order[j];
                order[j] = t;
            }
        }
    }
    g_row_count = 0;
    void* list = ResultList(n);
    if (list == NULL) {
        return;
    }
    for (int i = 0; i < n; ++i) {
        const WikiCacheEntry* e = &g_cache.art[order[i]];
        char row[200];
        char date[16];
        wt_date(e->saved, date, (int)sizeof(date));
        wt_copy(row, sizeof(row), e->title);
        Ellipsize(row, sizeof(row), g_ui_font, g_width - 2 * MARGIN - 40);
        int rn = wt_len(row);
        rn = wt_append(row, (int)sizeof(row), rn, "\n");
        rn = wt_append(row, (int)sizeof(row), rn, e->lang);
        rn = wt_append(row, (int)sizeof(row), rn, "   /   saved ");
        (void)wt_append(row, (int)sizeof(row), rn, date);
        A->list_row_add(H, list, row);
        g_row_map[g_row_count++] = order[i];
    }
    if (n == 0) {
        A->list_row_add(H, list, "No saved articles yet.\nOpen an article to read it offline.");
    }
}

static void BuildHits(void) {
    g_row_count = 0;
    void* list = ResultList(g_search.count);
    if (list == NULL) {
        return;
    }
    for (int i = 0; i < g_search.count && i < WIKI_MAX_HITS; ++i) {
        char row[WIKI_TITLE_MAX + WIKI_SNIP_MAX + 8];
        int width = g_width - 2 * MARGIN - 40;
        wt_copy(row, sizeof(row), g_search.hits[i].title);
        Ellipsize(row, sizeof(row), g_ui_font, width);
        int rn = wt_len(row);
        if (g_search.hits[i].snippet[0] != '\0') {
            rn = wt_append_char(row, (int)sizeof(row), rn, '\n');
            wt_append(row, sizeof(row), rn, g_search.hits[i].snippet);
            Ellipsize(row + rn, sizeof(row) - rn, g_ui_font, width);
        }
        A->list_row_add(H, list, row);
        g_row_map[g_row_count++] = i;
    }
    if (g_search.count == 0) {
        A->list_row_add(H, list, "No results.\nTry different words or another edition.");
    }
}

static void Masthead(int x, int y) {
    mos_rect_t logo = {x, y, masthead.width, masthead.height};
    void* mark = MOS_HAS_FIELD(A, image) && A->image ? A->image(H, ROOT, logo, &masthead) : NULL;
    if (mark != NULL) {
        Track(mark);
    } else {
        LabelAt(x, y, 290, 46, "Wikipedia", 36);
    }
}

static void BuildSearch(void) {
    DestroyWidgets();
    g_screen = SCR_SEARCH;
    bool shortp = g_height < 700;
    int x = MARGIN;
    int w = g_width - MARGIN * 2;

    Masthead(x, shortp ? 2 : 14);
    if (!shortp) {
        LabelAt(x, 60, w - 200, 26, "The Free Encyclopedia", 17);
    }
    char ed[40];
    int n = wt_append(ed, sizeof(ed), 0, LangName());
    n = wt_append(ed, sizeof(ed), n, " / ");
    wt_append(ed, sizeof(ed), n, g_lang);
    ButtonAt(x + w - 190, shortp ? 2 : 18, 190, shortp ? 46 : 52, ed, OnEdition);

    int qy = shortp ? 54 : 96;
    int qh = shortp ? 48 : 54;
    w_query = AreaAt(x, qy, w - 216, qh, g_query, WIKI_QUERY_MAX - 1, OnQueryEvent);
    if (w_query != NULL && A->focus != NULL) {
        A->focus(H, w_query);
    }
    ButtonAt(x + w - 208, qy, 84, qh, "Clear", OnClear);
    Styled(ButtonAt(x + w - 116, qy, 116, qh, "Search", OnSearch), 22, MOS_ALIGN_CENTER, true);

    int sy = shortp ? 106 : 156;
    char hint[200];
    BuildPackHint(hint, (int)sizeof(hint), false);
    int hint_w = w - 124;
    if (g_list_mode == LIST_HOME) {
        if (hint[0] != '\0') {
            Ellipsize(hint, (int)sizeof(hint), g_tiny_font, hint_w);
            LabelAt(x, sy + 4, hint_w, 28, hint, 16);
        }
        ButtonAt(x + w - 116, sy, 116, shortp ? 36 : 40, "History", OnRecent);
        EnsureSuggestion();
        int cy = shortp ? 148 : 200;
        int ch = g_height - cy - 6;
        if (ch < 120) {
            ch = 120;
        }
        mos_rect_t hr = {MARGIN, cy, w, ch};
        g_home_canvas = A->canvas(H, ROOT, hr, OnHomeEvent, NULL);
        Track(g_home_canvas);
        g_home_w = w;
        g_home_h = ch;
        g_home_link_count = 0;
        if (g_home_canvas != NULL) {
            DrawHome(MOS_REFRESH_FULL);
        }
        ForceFullRepaint();
        return;
    }

    bool recent = g_list_mode == LIST_RECENTS;
    int label_y = shortp ? 148 : 192;
    int btn_y = label_y - 6;
    int btn_h = shortp ? 40 : 44;
    int btn_w = 104;
    int bx = x + w;
    if (g_query[0]) {
        bx -= btn_w;
        ButtonAt(bx, btn_y, btn_w, btn_h, "Refresh", OnRefreshSearch);
        bx -= 8;
    }
    if (!recent) {
        bx -= btn_w;
        ButtonAt(bx, btn_y, btn_w, btn_h, "History", OnRecent);
        bx -= 8;
    }
    bx -= 92;
    ButtonAt(bx, btn_y, 92, btn_h, "Home", OnHome);
    int label_w = bx - x - 10;
    if (label_w < 120) {
        label_w = 120;
    }
    LabelAt(x, label_y, label_w, 42, recent ? "Recently read" : "Search results", 30);

    int status_y = shortp ? 194 : 240;
    char line[220];
    BuildPackHint(line, (int)sizeof(line), true);
    if (line[0] == '\0') {
        wt_copy(line, (int)sizeof(line), "Available offline");
    }
    Ellipsize(line, (int)sizeof(line), g_small_font, w);
    LabelAt(x, status_y, w, 40, line, 18);

    g_list_top = shortp ? 238 : 288;
    if (recent) {
        BuildRecents();
    } else {
        BuildHits();
    }
    ForceFullRepaint();
}

static void ShowSearch(void) {
    SavePositionIfReading();
    BuildSearch();
}

static void ShowArticle(uint32_t mode) {
    DestroyWidgets();
    g_screen = SCR_ARTICLE;
    if ((A->caps & MOS_CAP_CANVAS) == 0 || A->canvas == NULL || A->canvas_commit == NULL ||
        A->canvas_text == NULL || A->canvas_clear == NULL) {
        g_err_retry = 0;
        wt_copy(g_err_title, (int)sizeof(g_err_title), "No canvas");
        wt_copy(g_err_msg, (int)sizeof(g_err_msg),
                "This host cannot lay out article text (no canvas capability).");
        ShowError();
        return;
    }
    mos_rect_t r = {0, 0, g_width, g_height};
    g_canvas = A->canvas(H, ROOT, r, OnArticleEvent, NULL);
    Track(g_canvas);
    if (g_canvas == NULL) {
        g_err_retry = 0;
        wt_copy(g_err_title, (int)sizeof(g_err_title), "No canvas");
        wt_copy(g_err_msg, (int)sizeof(g_err_msg), "The host refused to create the reading canvas.");
        ShowError();
        return;
    }
    if (A->focus != NULL) {
        A->focus(H, g_canvas);
    }
    DrawPage(mode);
}

static void BuildMenu(void) {
    DestroyWidgets();
    g_screen = SCR_MENU;
    int x = MARGIN;
    int w = g_width - MARGIN * 2;

    Masthead(x, 14);

    char title[WIKI_TITLE_MAX];
    wt_copy(title, (int)sizeof(title), g_art.title);
    Ellipsize(title, (int)sizeof(title), g_body_font, w);
    LabelAt(x, 72, w, 50, title, 30);

    char meta[220];
    int n = wt_append(meta, (int)sizeof(meta), 0, g_art.lang);
    n = wt_append(meta, (int)sizeof(meta), n, " edition  |  page ");
    n = wt_append_int(meta, (int)sizeof(meta), n, g_page + 1);
    n = wt_append(meta, (int)sizeof(meta), n, " of ");
    n = wt_append_int(meta, (int)sizeof(meta), n, g_pages);
    n = wt_append(meta, (int)sizeof(meta), n, "  |  ");
    n = wt_append_int(meta, (int)sizeof(meta), n, PagePercent());
    (void)wt_append_char(meta, (int)sizeof(meta), n, '%');
    LabelAt(x, 126, w, 26, meta, 16);

    char saved[80];
    saved[0] = '\0';
    if (g_art_pack) {
        wt_append(saved, (int)sizeof(saved), 0, "Offline pack copy  |  no network needed");
    } else if (g_art_offline) {
        int sn = wt_append(saved, (int)sizeof(saved), 0, "Offline copy  |  ");
        if (g_art.saved > 0) {
            char date[16];
            wt_date(g_art.saved, date, (int)sizeof(date));
            sn = wt_append(saved, (int)sizeof(saved), sn, "from ");
            (void)wt_append(saved, (int)sizeof(saved), sn, date);
        }
    } else {
        (void)wt_append(saved, (int)sizeof(saved), 0, "Live copy; saved for offline reading.");
    }
    LabelAt(x, 160, w, 24, saved, 15);
    LabelAt(x, 186, w, 48, g_art_status, 14);

    char ed[48];
    int en = wt_append(ed, (int)sizeof(ed), 0, "Edition: ");
    en = wt_append(ed, (int)sizeof(ed), en, LangName());
    en = wt_append(ed, (int)sizeof(ed), en, " (");
    en = wt_append(ed, (int)sizeof(ed), en, g_lang);
    (void)wt_append_char(ed, (int)sizeof(ed), en, ')');

    /* Eight actions in a 2x4 grid so every button (including Back/Home)
     * stays on the 800x480 landscape panel. */
    bool compact = g_height < 700;
    const char* labels[8] = {"Resume reading", "Next page", "Previous page", "Refresh article", ed,
                             "Previous article", "Home", "Back to search"};
    mos_event_cb cbs[8] = {OnResume, OnMenuNext, OnMenuPrev, OnMenuRefresh, OnMenuEdition,
                           OnMenuBack, OnMenuHome, OnBackToSearch};
    int h = compact ? 42 : 52;
    int gap = compact ? 6 : 10;
    int colw = (w - gap) / 2;
    int y0 = compact ? 236 : 248;
    for (int i = 0; i < 8; ++i) {
        int bx = x + (i % 2) * (colw + gap);
        int by = y0 + (i / 2) * (h + gap);
        void* b = ButtonAt(bx, by, colw, h, labels[i], cbs[i]);
        if (i == 0) {
            Styled(b, 22, MOS_ALIGN_CENTER, true);
        }
        if (i == 5 && g_hist_n == 0 && b != NULL && A->set_enabled != NULL) {
            A->set_enabled(H, b, false);
        }
        if (i == 0 && b != NULL && A->focus != NULL) {
            A->focus(H, b);
        }
    }

    LabelAt(x, g_height - 44, w, 24, "Esc resumes reading.", 14);
    ForceFullRepaint();
}

static void ShowMenu(void) {
    if (g_screen == SCR_ARTICLE) {
        SavePosition();
    }
    BuildMenu();
}

static void ShowError(void) {
    DestroyWidgets();
    g_screen = SCR_ERROR;
    int x = MARGIN;
    int w = g_width - MARGIN * 2;
    Masthead(x, 14);
    LabelAt(x, 84, w, 40, g_err_title, 26);
    LabelAt(x, 132, w, 170, g_err_msg, 18);
    Styled(ButtonAt(x, 330, (w - 12) / 2, 58, "Retry", OnRetry), 22, MOS_ALIGN_CENTER, true);
    ButtonAt(x + (w - 12) / 2 + 12, 330, (w - 12) / 2, 58, "Back to search", OnErrorBack);
    ForceFullRepaint();
}

/* ------------------------------------------------------------- home card */

static int32_t LineHeightOf(const void* font) {
    int32_t w = 0;
    int32_t h = 0;
    if (A->text_measure != NULL) {
        A->text_measure(H, font, "Ag", 0, &w, &h);
    }
    return h > 0 ? h : 28;
}

static void SuggestionDescFromExtract(const char* extract, char* out, int cap) {
    if (out == NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    if (extract == NULL) {
        return;
    }
    while (*extract == '\n' || *extract == '\r' || *extract == ' ') {
        ++extract;
    }
    int n = 0;
    for (const char* p = extract; *p != '\0' && n < cap - 4; ++p) {
        if (*p == '\n' || *p == '\r') {
            if (n > 0) {
                break;
            }
            continue;
        }
        out[n++] = *p;
    }
    out[n] = '\0';
    wt_trim(out);
    /* Prefer a sentence boundary when one is near the start. */
    if (n > 180) {
        int cut = -1;
        for (int i = 40; i < 180 && out[i] != '\0'; ++i) {
            if (out[i] == '.' || out[i] == '!' || out[i] == '?') {
                cut = i + 1;
            }
        }
        if (cut > 0) {
            out[cut] = '\0';
        }
    }
    if (wt_len(out) > cap - 4) {
        Ellipsize(out, cap, g_small_font, g_width - 2 * MARGIN);
    }
}

static int LinkPriority(const char* title) {
    if (title == NULL) {
        return 0;
    }
    int n = wt_len(title);
    if (n <= 0) {
        return 0;
    }
    bool multi = false;
    for (int i = 0; i < n; ++i) {
        if (title[i] == ' ') {
            multi = true;
            break;
        }
    }
    int score = multi ? 100 : 0;
    if (n >= 12) {
        score += 6;
    } else if (n >= 8) {
        score += 4;
    } else if (n >= 5) {
        score += 2;
    } else {
        score += 1;
    }
    return score;
}

typedef struct {
    char title[WIKI_TITLE_MAX];
    int score;
    int order;
} LinkCand;

#define LINK_CAND_MAX 64

static void AddCandidate(LinkCand* cand, int* count, int* order, const char* title) {
    if (title == NULL || title[0] == '\0' || wt_eq_ci(title, g_sugg.title)) {
        return;
    }
    for (int i = 0; i < *count; ++i) {
        if (wt_eq_ci(cand[i].title, title)) {
            return;
        }
    }
    if (*count >= LINK_CAND_MAX) {
        return;
    }
    LinkCand* c = &cand[*count];
    wt_copy(c->title, (int)sizeof(c->title), title);
    c->score = LinkPriority(title);
    c->order = (*order)++;
    ++(*count);
}

static void SortCandidates(LinkCand* cand, int n) {
    for (int i = 1; i < n; ++i) {
        LinkCand v = cand[i];
        int j = i - 1;
        while (j >= 0 && (cand[j].score < v.score ||
                          (cand[j].score == v.score && cand[j].order > v.order))) {
            cand[j + 1] = cand[j];
            --j;
        }
        cand[j + 1] = v;
    }
}

static bool SuggestionHasLink(const WikiSuggestion* s, const char* title) {
    for (int i = 0; i < s->link_count; ++i) {
        if (wt_eq_ci(s->links[i], title)) {
            return true;
        }
    }
    return false;
}

static void AddSuggestionLink(WikiSuggestion* s, const char* title) {
    if (title == NULL || title[0] == '\0' || s->link_count >= WIKI_SUGGEST_LINKS ||
        wt_eq_ci(title, s->title) || SuggestionHasLink(s, title)) {
        return;
    }
    wt_copy(s->links[s->link_count], (int)sizeof(s->links[0]), title);
    ++s->link_count;
}

/* Scratch kept off the stack: on_start runs on the 16 KB mos_ui task and these two
 * together need about 20 KB (a stack protection fault on open). */
static LinkCand g_sugg_cand[LINK_CAND_MAX];
static WikiLinkSet g_sugg_links;

static bool LoadSuggestionAt(uint32_t seq) {
    memset(&g_sugg, 0, sizeof(g_sugg));
    g_sugg_msg[0] = '\0';
    if (wo_available(g_lang)) {
        char title[WIKI_TITLE_MAX];
        char desc[WIKI_DESC_MAX];
        bool found = false;
        for (uint32_t k = 0; k < 6 && !found; ++k) {
            found = wo_suggest(g_lang, g_sugg_seed + seq + k, title, (int)sizeof(title), desc,
                               (int)sizeof(desc));
        }
        if (!found) {
            wt_copy(g_sugg_msg, (int)sizeof(g_sugg_msg),
                    "No suggested article in this offline pack.");
            return false;
        }
        wt_copy(g_sugg.title, (int)sizeof(g_sugg.title), title);
        wt_copy(g_sugg.desc, (int)sizeof(g_sugg.desc), desc);
        LinkCand* cand = g_sugg_cand;
        int cn = 0;
        int ord = 0;
        WikiLinkSet* lk = &g_sugg_links;
        if (wo_article_links(g_lang, g_sugg.title, lk) > 0) {
            for (int i = 0; i < lk->count; ++i) {
                AddCandidate(cand, &cn, &ord, wl_title(lk, &lk->spans[i]));
            }
            SortCandidates(cand, cn);
            for (int i = 0; i < cn && g_sugg.link_count < WIKI_SUGGEST_LINKS; ++i) {
                AddSuggestionLink(&g_sugg, cand[i].title);
            }
        }
        if (g_sugg.link_count < WIKI_SUGGEST_LINKS) {
            cn = 0;
            ord = 0;
            for (uint32_t k = 1; k < 24 && cn < WIKI_SUGGEST_LINKS; ++k) {
                char t[WIKI_TITLE_MAX];
                char d[WIKI_DESC_MAX];
                if (wo_suggest(g_lang, g_sugg_seed + seq + k, t, (int)sizeof(t), d,
                               (int)sizeof(d))) {
                    AddCandidate(cand, &cn, &ord, t);
                }
            }
            for (int i = 0; i < cn && g_sugg.link_count < WIKI_SUGGEST_LINKS; ++i) {
                AddSuggestionLink(&g_sugg, cand[i].title);
            }
        }
        g_sugg.valid = true;
        return true;
    }

    /* Online: one random-intro request (title, intro and links). */
    if ((A->caps & MOS_CAP_NET) == 0) {
        wt_copy(g_sugg_msg, (int)sizeof(g_sugg_msg), "No network in this build.");
        return false;
    }
    int32_t now = NowS();
    int32_t wait = 0;
    if (!wr_allow(&g_rate, now, 1, &wait)) {
        int n = wt_append(g_sugg_msg, (int)sizeof(g_sugg_msg), 0, "Too many requests. Wait ");
        n = wt_append_int(g_sugg_msg, (int)sizeof(g_sugg_msg), n, wait > 0 ? wait : 1);
        (void)wt_append(g_sugg_msg, (int)sizeof(g_sugg_msg), n, " s.");
        return false;
    }
    wn_build_random_url(g_url, (int)sizeof(g_url), g_lang);
    WikiSink sink;
    wn_sink_init(&sink, g_rx, (int)sizeof(g_rx));
    int rc = wn_request(A, H, g_url, &sink);
    wr_note(&g_rate, rc, now);
    char extract[WIKI_DESC_MAX * 2];
    if (rc >= 200 && rc < 300 &&
        wn_parse_random(g_rx, g_sugg.title, (int)sizeof(g_sugg.title), extract,
                        (int)sizeof(extract), &g_online_titles)) {
        SuggestionDescFromExtract(extract, g_sugg.desc, (int)sizeof(g_sugg.desc));
        LinkCand* cand = g_sugg_cand;
        int cn = 0;
        int ord = 0;
        for (int i = 0; i < g_online_titles.count; ++i) {
            AddCandidate(cand, &cn, &ord, g_online_titles.title[i]);
        }
        SortCandidates(cand, cn);
        for (int i = 0; i < cn && g_sugg.link_count < WIKI_SUGGEST_LINKS; ++i) {
            AddSuggestionLink(&g_sugg, cand[i].title);
        }
        g_sugg.valid = true;
        return true;
    }
    char reason[120];
    if (rc >= 200 && rc < 300) {
        wt_copy(reason, (int)sizeof(reason), "Unreadable reply from Wikipedia.");
    } else {
        wn_status_text(rc, sink.overflow, reason, (int)sizeof(reason));
    }
    wt_copy(g_sugg_msg, (int)sizeof(g_sugg_msg), reason);
    return false;
}

static void InvalidateSuggestion(void) { g_sugg_loaded = false; }

static void EnsureSuggestion(void) {
    if (g_sugg_loaded) {
        return;
    }
    g_sugg_loaded = LoadSuggestionAt(g_sugg_seq);
}

static void NextSuggestion(int delta) {
    if (g_list_mode != LIST_HOME) {
        return;
    }
    HideKeyboard();
    if (delta < 0 && g_sugg_seq == 0) {
        Toast("First suggestion");
        return;
    }
    uint32_t next = (uint32_t)((int32_t)g_sugg_seq + delta);
    uint32_t saved = g_sugg_seq;
    g_sugg_seq = next;
    g_sugg_loaded = false;
    EnsureSuggestion();
    if (!g_sugg_loaded) {
        /* Keep the previous card if the next one could not be loaded. */
        g_sugg_seq = saved;
        g_sugg_loaded = false;
        EnsureSuggestion();
        if (g_sugg_msg[0] != '\0') {
            SetStatus(ST_WARN, g_sugg_msg);
        }
        BuildSearch();
        return;
    }
    SetStatus(ST_NONE, "");
    BuildSearch();
}

static int32_t WrapLines(const void* font, const char* text, int32_t maxw, int max_lines,
                         int32_t* offs) {
    if (text == NULL || text[0] == '\0' || max_lines <= 0 || maxw <= 0) {
        return 0;
    }
    int32_t n = 0;
    if (A->text_wrap != NULL) {
        n = A->text_wrap(H, font, text, maxw, offs, max_lines);
    }
    if (n <= 0) {
        offs[0] = 0;
        n = 1;
    }
    if (n > max_lines) {
        n = max_lines;
    }
    return n;
}

static void DrawWrappedLines(const void* font, int32_t x, int32_t y, int32_t maxw, int32_t line_h,
                             char* text, const int32_t* offs, int n) {
    if (text == NULL || n <= 0) {
        return;
    }
    int len = wt_len(text);
    for (int i = 0; i < n; ++i) {
        int32_t lo = offs[i];
        int32_t hi = (i + 1 < n) ? offs[i + 1] : len;
        if (lo < 0) lo = 0;
        if (hi > len) hi = len;
        if (hi < lo) hi = lo;
        char saved = text[hi];
        text[hi] = '\0';
        if (i == n - 1) {
            Ellipsize(text + lo, hi - lo + 1, font, maxw);
        }
        if (g_home_canvas != NULL && A->canvas_text != NULL) {
            A->canvas_text(H, g_home_canvas, font, x, y, text + lo, 0);
        }
        text[hi] = saved;
        y += line_h;
    }
}

static void HomeText(const void* font, int32_t x, int32_t y, const char* text) {
    if (g_home_canvas != NULL && A->canvas_text != NULL && text != NULL) {
        A->canvas_text(H, g_home_canvas, font, x, y, text, 0);
    }
}

static void DrawHome(uint32_t mode) {
    if (g_home_canvas == NULL || A->canvas_clear == NULL || A->canvas_commit == NULL) {
        return;
    }
    A->canvas_clear(H, g_home_canvas, 255);
    int w = g_home_w;
    int h = g_home_h;
    g_home_link_count = 0;
    bool shortp = g_height < 700;

    /* Section header with a small outlined Next control. */
    HomeText(g_tiny_font, 0, 6, "SUGGESTED ARTICLE");
    const char* next_label = "Next  >";
    int32_t nw = TextW(g_ui_font, next_label);
    int nbw = (int)nw + 24;
    int nbh = shortp ? 32 : 36;
    g_home_next_rect.x = w - nbw;
    g_home_next_rect.y = 0;
    g_home_next_rect.w = nbw;
    g_home_next_rect.h = nbh;
    if (A->canvas_rect != NULL) {
        A->canvas_rect(H, g_home_canvas, g_home_next_rect, 0, 1, false);
    }
    int32_t nh = LineHeightOf(g_ui_font);
    HomeText(g_ui_font, g_home_next_rect.x + 12, g_home_next_rect.y + (nbh - nh) / 2, next_label);

    int pad = shortp ? 10 : 16;
    int card_x = 0;
    int card_y = nbh + 8;
    const void* title_font = shortp ? g_card_font : g_head_font;
    const void* desc_font = shortp ? g_small_font : g_ui_font;
    int32_t th = LineHeightOf(title_font);
    int32_t dh = LineHeightOf(desc_font);
    int32_t hint_h = LineHeightOf(g_tiny_font);
    int title_max = shortp ? 1 : 3;
    int desc_max = shortp ? 2 : 4;
    int32_t toffs[4];
    int32_t doffs[4];
    int tn = 0;
    int dn = 0;
    char title[WIKI_TITLE_MAX];
    char desc[WIKI_DESC_MAX];
    title[0] = '\0';
    desc[0] = '\0';
    if (g_sugg.valid) {
        wt_copy(title, (int)sizeof(title), g_sugg.title);
        wt_copy(desc, (int)sizeof(desc), g_sugg.desc);
        tn = WrapLines(title_font, title, w - pad * 2, title_max, toffs);
        if (desc[0] != '\0') {
            dn = WrapLines(desc_font, desc, w - pad * 2, desc_max, doffs);
        }
    } else {
        const char* msg = g_sugg_msg[0] ? g_sugg_msg : "No suggestion available.";
        wt_copy(desc, (int)sizeof(desc), msg);
        dn = WrapLines(desc_font, desc, w - pad * 2, shortp ? 2 : 3, doffs);
    }
    int gap = shortp ? 4 : 8;
    int hint_gap = shortp ? 4 : 10;
    int card_h = pad + tn * th + ((tn > 0 && dn > 0) ? gap : 0) + dn * dh + hint_gap + hint_h + pad;
    int card_max = h - card_y - (shortp ? 60 : 120);
    if (card_h > card_max) {
        card_h = card_max;
    }
    if (card_h < pad * 2 + hint_h) {
        card_h = pad * 2 + hint_h;
    }
    g_home_card_rect.x = card_x;
    g_home_card_rect.y = card_y;
    g_home_card_rect.w = w;
    g_home_card_rect.h = card_h;
    if (A->canvas_rect != NULL) {
        A->canvas_rect(H, g_home_canvas, g_home_card_rect, 0, 1, false);
    }

    int32_t ty = card_y + pad;
    if (tn > 0) {
        DrawWrappedLines(title_font, card_x + pad, ty, w - pad * 2, th, title, toffs, tn);
        ty += tn * th + gap;
    }
    if (dn > 0) {
        DrawWrappedLines(desc_font, card_x + pad, ty, w - pad * 2, dh, desc, doffs, dn);
    }
    const char* hint = g_sugg.valid ? "Tap card to read  >" : "Tap Next to try again";
    HomeText(g_tiny_font, card_x + pad, card_y + card_h - pad - hint_h, hint);

    int ly = card_y + card_h + (shortp ? 8 : 14);
    int footer_h = shortp ? 0 : 24;
    int rows_y = ly + 24;
    int avail = h - footer_h - rows_y;
    if (g_sugg.valid && g_sugg.link_count > 0 && avail > 24) {
        HomeText(g_tiny_font, 0, ly + 2, "LINKS TO OTHER ARTICLES");
        int row_h = shortp ? 32 : 46;
        int max_rows = avail / row_h;
        if (max_rows > g_sugg.link_count) {
            max_rows = g_sugg.link_count;
        }
        if (max_rows > WIKI_SUGGEST_LINKS) {
            max_rows = WIKI_SUGGEST_LINKS;
        }
        int32_t ui_h = LineHeightOf(g_ui_font);
        for (int i = 0; i < max_rows; ++i) {
            int ry = rows_y + i * row_h;
            g_home_link_rect[i].x = 0;
            g_home_link_rect[i].y = ry;
            g_home_link_rect[i].w = w;
            g_home_link_rect[i].h = row_h;
            if (A->canvas_rect != NULL) {
                mos_rect_t rule;
                rule.x = 0;
                rule.y = ry;
                rule.w = w;
                rule.h = 1;
                A->canvas_rect(H, g_home_canvas, rule, 0, 0, true);
            }
            char t[WIKI_TITLE_MAX];
            wt_copy(t, (int)sizeof(t), g_sugg.links[i]);
            Ellipsize(t, (int)sizeof(t), g_ui_font, w - 34);
            int32_t tyy = ry + (row_h - ui_h) / 2;
            HomeText(g_ui_font, 2, tyy, t);
            HomeText(g_ui_font, w - 14, tyy, ">");
            ++g_home_link_count;
        }
    } else if (g_sugg.valid) {
        HomeText(g_tiny_font, 0, ly + 2, "LINKS TO OTHER ARTICLES");
        HomeText(g_small_font, 0, ly + 26, "No links in this article.");
    }
    if (footer_h > 0 && h > footer_h + 10) {
        HomeText(g_tiny_font, 0, h - footer_h + 2,
                 "Swipe right or tap Next for another suggestion");
    }
    Refresh(mode);
    A->canvas_commit(H, g_home_canvas);
}

static void OnHomeEvent(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if (event == MOS_EVENT_TOUCH && data != NULL) {
        const mos_touch_event_t* ev = (const mos_touch_event_t*)data;
        if (ev->phase != MOS_TOUCH_UP) {
            return;
        }
        int32_t dx = ev->x - ev->start_x;
        int32_t dy = ev->y - ev->start_y;
        if (dx >= 60 && dx > (dy < 0 ? -dy : dy) * 2) {
            NextSuggestion(1);
            return;
        }
        if (dx <= -60 && -dx > (dy < 0 ? -dy : dy) * 2) {
            NextSuggestion(-1);
            return;
        }
        int32_t x = ev->x;
        int32_t y = ev->y;
        if (x < -8 || x > g_home_w + 8 || y < -8 || y > g_home_h + 8) {
            return;
        }
        for (int i = 0; i < g_home_link_count; ++i) {
            mos_rect_t r = g_home_link_rect[i];
            if (x >= r.x && x <= r.x + r.w && y >= r.y && y <= r.y + r.h) {
                char title[WIKI_TITLE_MAX];
                wt_copy(title, (int)sizeof(title), g_sugg.links[i]);
                g_hist_n = 0;
                OpenArticle(title, g_lang);
                return;
            }
        }
        if (x >= g_home_next_rect.x && x <= g_home_next_rect.x + g_home_next_rect.w &&
            y >= g_home_next_rect.y && y <= g_home_next_rect.y + g_home_next_rect.h) {
            NextSuggestion(1);
            return;
        }
        if (g_sugg.valid && x >= g_home_card_rect.x && x <= g_home_card_rect.x + g_home_card_rect.w &&
            y >= g_home_card_rect.y && y <= g_home_card_rect.y + g_home_card_rect.h) {
            char title[WIKI_TITLE_MAX];
            wt_copy(title, (int)sizeof(title), g_sugg.title);
            g_hist_n = 0;
            OpenArticle(title, g_lang);
            return;
        }
        return;
    }
    if (event == MOS_EVENT_KEY && data != NULL) {
        const mos_key_event_t* k = (const mos_key_event_t*)data;
        if (k == NULL) {
            return;
        }
        switch (k->key) {
            case MOS_KEY_RIGHT:
            case MOS_KEY_DOWN:
            case MOS_KEY_PAGEDOWN:
                NextSuggestion(1);
                break;
            case MOS_KEY_LEFT:
            case MOS_KEY_UP:
            case MOS_KEY_PAGEUP:
                NextSuggestion(-1);
                break;
            case MOS_KEY_ENTER:
                if (g_sugg.valid) {
                    char title[WIKI_TITLE_MAX];
                    wt_copy(title, (int)sizeof(title), g_sugg.title);
                    g_hist_n = 0;
                    OpenArticle(title, g_lang);
                }
                break;
            case MOS_KEY_ESC:
            case MOS_KEY_HOME:
                ShowSearch();
                break;
            case MOS_KEY_CHAR:
                if (k->text != NULL && (wt_eq_ci(k->text, "n") || wt_eq_ci(k->text, " "))) {
                    NextSuggestion(1);
                }
                break;
            default:
                break;
        }
    }
}

/* -------------------------------------------------------------- network UI */

static void DoSearch(bool refresh) {
    (void)refresh;
    SyncQuery();
    if (g_query[0] == '\0' && g_search.query[0] != '\0') {
        wt_copy(g_query, (int)sizeof(g_query), g_search.query);
    }
    if (g_query[0] == '\0') {
        SetStatus(ST_WARN, "Type a topic first, then tap Search.");
        BuildSearch();
        return;
    }
    if (wo_available(g_lang)) {
        if (!wo_search(g_lang, g_query, &g_search)) {
            g_list_mode = LIST_RECENTS;
            SetStatus(ST_ERROR, "The offline pack could not be read. Check the card.");
            BuildSearch();
            return;
        }
        g_list_mode = LIST_HITS;
        char line[160];
        int n = wt_append_int(line, (int)sizeof(line), 0, g_search.count);
        n = wt_append(line, (int)sizeof(line), n, g_search.count == 1 ? " result" : " results");
        n = wt_append(line, (int)sizeof(line), n, " from offline pack (no network)");
        SetStatus(ST_INFO, line);
        BuildSearch();
        return;
    }
    int32_t now = NowS();
    int32_t wait = 0;
    if (!wr_allow(&g_rate, now, 1, &wait)) {
        char line[120];
        int n = wt_append(line, (int)sizeof(line), 0, "Too many requests. Wait ");
        n = wt_append_int(line, (int)sizeof(line), n, wait > 0 ? wait : 1);
        (void)wt_append(line, (int)sizeof(line), n, " s.");
        SetStatus(ST_WARN, line);
        BuildSearch();
        return;
    }

    wn_build_search_url(g_url, (int)sizeof(g_url), g_lang, g_query);
    WikiSink sink;
    wn_sink_init(&sink, g_rx, (int)sizeof(g_rx));
    int rc = wn_request(A, H, g_url, &sink);
    wr_note(&g_rate, rc, now);

    if (rc >= 200 && rc < 300 && wn_parse_search(g_rx, &g_search)) {
        wt_copy(g_search.query, (int)sizeof(g_search.query), g_query);
        wt_copy(g_search.lang, (int)sizeof(g_search.lang), g_lang);
        g_list_mode = LIST_HITS;
        wc_put_search(&g_cache, &g_search, now);
        char line[140];
        int n = wt_append_int(line, (int)sizeof(line), 0, g_search.count);
        n = wt_append(line, (int)sizeof(line), n, g_search.count == 1 ? " result" : " results");
        n = wt_append(line, (int)sizeof(line), n, " from ");
        n = wt_append(line, (int)sizeof(line), n, g_lang);
        n = wt_append(line, (int)sizeof(line), n, ".wikipedia.org");
        if (sink.overflow) {
            n = wt_append(line, (int)sizeof(line), n, " (truncated)");
        }
        SetStatus(ST_INFO, line);
        BuildSearch();
        return;
    }

    char reason[180];
    if (rc >= 200 && rc < 300) {
        /* A 2xx that is not the search shape (bad JSON, an HTML error page,
         * a truncated body) is a failed read, not "OK". */
        wt_copy(reason, (int)sizeof(reason),
                sink.overflow ? "Reply too large (truncated)." : "Unreadable reply from Wikipedia.");
    } else {
        wn_status_text(rc, sink.overflow, reason, (int)sizeof(reason));
    }
    int cache_idx = wc_find_search(&g_cache, g_lang, g_query);
    WikiSearch cached;
    if (cache_idx >= 0 && wc_get_search(&g_cache, g_lang, g_query, &cached)) {
        g_search = cached;
        g_list_mode = LIST_HITS;
        char date[16];
        wt_date(g_cache.searches[cache_idx].saved, date, (int)sizeof(date));
        char line[220];
        int n = wt_append(line, (int)sizeof(line), 0, reason);
        n = AppendRetry(rc, line, (int)sizeof(line), n);
        n = wt_append(line, (int)sizeof(line), n, " Saved results");
        if (g_cache.searches[cache_idx].saved > 0) {
            n = wt_append(line, (int)sizeof(line), n, " from ");
            n = wt_append(line, (int)sizeof(line), n, date);
        }
        (void)wt_append_char(line, (int)sizeof(line), n, '.');
        SetStatus(ST_WARN, line);
    } else {
        g_list_mode = LIST_RECENTS;
        char line[220];
        int n = wt_append(line, (int)sizeof(line), 0, reason);
        n = AppendRetry(rc, line, (int)sizeof(line), n);
        (void)wt_append(line, (int)sizeof(line), n, " Recent lists saved articles.");
        SetStatus(ST_ERROR, line);
    }
    BuildSearch();
}

static void OpenArticle(const char* title, const char* lang) {
    OpenArticleEx(title, lang, false);
}

static void OpenArticleEx(const char* title, const char* lang, bool keep_history) {
    if (title == NULL || title[0] == '\0') {
        return;
    }
    if (lang == NULL || lang[0] == '\0') {
        lang = g_lang;
    }
    HideKeyboard();
    if (!keep_history) {
        g_hist_n = 0;
    }
    wl_reset(&g_links);
    wt_copy(g_art.title, (int)sizeof(g_art.title), title);
    wt_copy(g_art.lang, (int)sizeof(g_art.lang), lang);
    g_art.desc[0] = '\0';
    g_art.saved = 0;
    g_art.has_image = false;
    g_art.truncated = false;
    g_art_offline = false;
    g_art_pack = false;
    g_art_status[0] = '\0';
    g_turns = 0;
    g_turns_since_save = 0;
    g_text[0] = '\0';
    g_text_len = 0;

    char requested_title[WIKI_TITLE_MAX];
    wt_copy(requested_title, (int)sizeof(requested_title), g_art.title);

    /* An offline pack for this edition owns search and reading: never touch
     * the network, which may be blocked or unavailable. */
    const WikiPack* pack = wo_pack_for_lang(g_art.lang);
    if (pack != NULL) {
        WikiArticle pack_art;
        int pr = wo_open_article(g_art.lang, requested_title, &pack_art, g_text,
                                 (int)sizeof(g_text));
        if (pr == 0) {
            g_art = pack_art;
            g_text_len = wt_len(g_text);
            g_art_offline = true;
            g_art_pack = true;
            (void)wo_article_links(g_art.lang, g_art.title, &g_links);
            g_art_offset = 0;
            LoadPosition();
            Paginate();
            g_art_status[0] = '\0';
            ShowArticle(MOS_REFRESH_FULL);
            return;
        }
        if (pr > 0) {
            WikiArticle cached;
            if (wc_get_article(&g_cache, g_art.lang, g_art.title, &cached, g_text,
                               (int)sizeof(g_text))) {
                g_art = cached;
                g_text_len = wt_len(g_text);
                g_art_offline = true;
                g_art_pack = false;
                wt_copy(g_art_status, (int)sizeof(g_art_status),
                        "Not in the offline pack. Showing the saved copy.");
                g_art_offset = 0;
                LoadPosition();
                Paginate();
                ShowArticle(MOS_REFRESH_FULL);
                return;
            }
        }
        g_err_retry = 0;
        if (pr > 0) {
            wt_copy(g_err_title, (int)sizeof(g_err_title), "Not in this offline pack");
            char msg[220];
            int mn = wt_append(msg, (int)sizeof(msg), 0, "Not in the offline pack \"");
            mn = wt_append(msg, (int)sizeof(msg), mn, pack->name);
            mn = wt_append(msg, (int)sizeof(msg), mn, "\". Search the pack or switch Edition.");
            wt_copy(g_err_msg, (int)sizeof(g_err_msg), msg);
        } else {
            wt_copy(g_err_title, (int)sizeof(g_err_title), "Can't read the offline pack");
            wt_copy(g_err_msg, (int)sizeof(g_err_msg),
                    "The offline pack for this edition could not be read. Check /wikipedia on the card.");
        }
        ShowError();
        return;
    }

    int32_t now = NowS();
    int32_t wait = 0;
    bool net = (A->caps & MOS_CAP_NET) != 0;
    bool allowed = net && wr_allow(&g_rate, now, 2, &wait);
    bool got = false;
    int last_rc = MOS_ERR_IO;
    char reason[180];
    reason[0] = '\0';

    if (allowed) {
        WikiSink sink;
        wn_build_summary_url(g_url, (int)sizeof(g_url), g_art.lang, g_art.title);
        wn_sink_init(&sink, g_rx, (int)sizeof(g_rx));
        int rc = wn_request(A, H, g_url, &sink);
        bool stop = false;
        if (rc >= 200 && rc < 300) {
            wn_parse_summary(g_rx, &g_art);
        } else if (rc == 429 || rc < 0) {
            /* Rate limited or the network is down: do not add a second request. */
            last_rc = rc;
            stop = true;
            if (rc == 429) {
                wr_note(&g_rate, rc, now);
            }
            wn_status_text(rc, sink.overflow, reason, (int)sizeof(reason));
            (void)AppendRetry(rc, reason, (int)sizeof(reason), wt_len(reason));
        }
        if (!stop) {
            wn_build_article_url(g_url, (int)sizeof(g_url), g_art.lang, requested_title);
            wn_sink_init(&sink, g_rx, (int)sizeof(g_rx));
            rc = wn_request(A, H, g_url, &sink);
            last_rc = rc;
        }
        if (!stop && rc >= 200 && rc < 300) {
            int pr = wn_parse_article(g_rx, &g_art, g_text, (int)sizeof(g_text));
            if (pr == 0) {
                got = true;
                wr_note(&g_rate, rc, now);
            } else if (pr == 1) {
                wt_copy(reason, (int)sizeof(reason), "No article found with that title.");
                last_rc = 404;
            } else if (pr == 3) {
                wt_copy(reason, (int)sizeof(reason), "No article text for that title.");
                last_rc = 404;
            } else {
                wt_copy(reason, (int)sizeof(reason), "Unreadable reply from Wikipedia.");
                last_rc = MOS_ERR_IO;
            }
            if (sink.overflow && !got) {
                wt_copy(reason, (int)sizeof(reason), "Reply too large (truncated).");
            }
        } else if (!stop) {
            wr_note(&g_rate, rc, now);
            if (reason[0] == '\0') {
                wn_status_text(rc, sink.overflow, reason, (int)sizeof(reason));
                (void)AppendRetry(rc, reason, (int)sizeof(reason), wt_len(reason));
            }
        }
    } else if (!net) {
        last_rc = MOS_ERR_UNSUPPORTED;
        wt_copy(reason, (int)sizeof(reason), "No network in this build.");
    } else {
        last_rc = MOS_ERR_BUSY;
        char line[140];
        int n = wt_append(line, (int)sizeof(line), 0, "Too many requests. Wait ");
        n = wt_append_int(line, (int)sizeof(line), n, wait > 0 ? wait : 1);
        (void)wt_append(line, (int)sizeof(line), n, " s.");
        wt_copy(reason, (int)sizeof(reason), line);
    }

    if (got) {
        g_text_len = wt_len(g_text);
        g_art.saved = now;
        g_art_pack = false;
        if (wn_parse_links(g_rx, &g_online_titles) > 0) {
            const char* ptrs[WIKI_MAX_LINK_TITLES];
            int tn = g_online_titles.count;
            if (tn > WIKI_MAX_LINK_TITLES) {
                tn = WIKI_MAX_LINK_TITLES;
            }
            for (int i = 0; i < tn; ++i) {
                ptrs[i] = g_online_titles.title[i];
            }
            (void)wl_match_titles(&g_links, g_text, g_text_len, ptrs, tn, g_art.title);
        }
        wc_put_article(&g_cache, g_art.lang, g_art.title, g_art.desc, g_art.saved, g_text);
        g_art_offset = 0;
        LoadPosition();
        Paginate();
        g_art_status[0] = '\0';
        ShowArticle(MOS_REFRESH_FULL);
        return;
    }

    /* No live copy: fall back to the saved one, if any. */
    WikiArticle cached;
    if (wc_get_article(&g_cache, g_art.lang, g_art.title, &cached, g_text, (int)sizeof(g_text))) {
        g_art = cached;
        g_text_len = wt_len(g_text);
        g_art_offline = true;
        g_art_pack = false;
        if (reason[0] == '\0') {
            wn_status_text(last_rc, false, reason, (int)sizeof(reason));
            (void)AppendRetry(last_rc, reason, (int)sizeof(reason), wt_len(reason));
        }
        int n = wt_append(g_art_status, (int)sizeof(g_art_status), 0, reason);
        (void)wt_append(g_art_status, (int)sizeof(g_art_status), n, "  Showing the saved copy.");
        g_art_offset = 0;
        LoadPosition();
        Paginate();
        ShowArticle(MOS_REFRESH_FULL);
        return;
    }

    if (reason[0] == '\0') {
        wn_status_text(last_rc, false, reason, (int)sizeof(reason));
    }
    g_err_retry = 0;
    wt_copy(g_err_title, (int)sizeof(g_err_title), "Can't open this article");
    wt_copy(g_err_msg, (int)sizeof(g_err_msg), reason);
    ShowError();
}

/* --------------------------------------------------------------- handlers */

static void OpenLink(const char* title) {
    if (title == NULL || title[0] == '\0') {
        return;
    }
    if (g_art.title[0] != '\0') {
        SavePosition();
        if (g_hist_n >= WIKI_HISTORY_MAX) {
            for (int i = 1; i < WIKI_HISTORY_MAX; ++i) {
                g_hist[i - 1] = g_hist[i];
            }
            g_hist_n = WIKI_HISTORY_MAX - 1;
        }
        wt_copy(g_hist[g_hist_n].title, (int)sizeof(g_hist[0].title), g_art.title);
        wt_copy(g_hist[g_hist_n].lang, (int)sizeof(g_hist[0].lang), g_art.lang);
        ++g_hist_n;
    }
    OpenArticleEx(title, g_art.lang, true);
}

static void GoBackArticle(void) {
    if (g_hist_n <= 0) {
        ShowSearch();
        return;
    }
    WikiHistEntry e = g_hist[--g_hist_n];
    OpenArticleEx(e.title, e.lang, true);
}

/* True when (x,y) on the article canvas falls on an underlined link span. */
static bool LinkAtPoint(int32_t x, int32_t y, char* out, int cap) {
    if (out != NULL && cap > 0) {
        out[0] = '\0';
    }
    if (out == NULL || cap <= 0 || g_links.count == 0 || g_line_count <= 0) {
        return false;
    }
    int32_t xr = x - MARGIN;
    if (xr < -6) {
        return false;
    }
    for (int i = 0; i < g_line_count; ++i) {
        if (y < g_line_y[i] || y >= g_line_y[i] + g_line_h[i]) {
            continue;
        }
        int32_t off = g_line_off[i];
        int32_t len = g_line_len[i];
        if (len <= 0 || off < 0 || off + len > g_text_len) {
            return false;
        }
        const void* font = g_line_kind[i] == 1 ? g_head_font : g_body_font;
        for (int k = 0; k < g_links.count; ++k) {
            const WikiLinkSpan* sp = &g_links.spans[k];
            int32_t s0 = sp->start > off ? sp->start : off;
            int32_t e0 = (sp->start + sp->len) < (off + len) ? (sp->start + sp->len) : (off + len);
            if (s0 >= e0) {
                continue;
            }
            int32_t r0 = s0 - off;
            int32_t r1 = e0 - off;
            char c0 = g_text[off + r0];
            g_text[off + r0] = '\0';
            int32_t w0 = TextW(font, g_text + off);
            g_text[off + r0] = c0;
            char c1 = g_text[off + r1];
            g_text[off + r1] = '\0';
            int32_t w1 = TextW(font, g_text + off);
            g_text[off + r1] = c1;
            if (xr >= w0 - 6 && xr <= w1 + 6) {
                wt_copy(out, cap, wl_title(&g_links, sp));
                return true;
            }
        }
        return false;
    }
    return false;
}

static void OnQueryEvent(void* widget, mos_event_t event, void* data, void* context) {
    (void)data;
    (void)context;
    if (event == MOS_EVENT_SUBMIT) {
        HideKeyboard();
        DoSearch(false);
    } else if (event == MOS_EVENT_CHANGED) {
        if (A->get_text != NULL) {
            wt_copy(g_query, (int)sizeof(g_query), A->get_text(H, widget));
            wt_trim(g_query);
        }
    } else if (event == MOS_EVENT_BLUR) {
        HideKeyboard();
        ForceFullRepaint();
    } else if (event == MOS_EVENT_KEY) {
        const mos_key_event_t* k = (const mos_key_event_t*)data;
        if (k != NULL && k->key == MOS_KEY_ESC && A->exit != NULL) {
            SavePositionIfReading();
            A->exit(H, 0);
        }
    }
}

static void OnSearch(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    HideKeyboard();
    DoSearch(false);
}

static void OnClear(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    HideKeyboard();
    g_query[0] = '\0';
    g_search.count = 0;
    g_search.query[0] = '\0';
    g_search.lang[0] = '\0';
    g_list_mode = LIST_HOME;
    SetStatus(ST_NONE, "");
    BuildSearch();
}

static void OnEdition(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    HideKeyboard();
    CycleLang();
    g_search.count = 0;
    g_list_mode = LIST_HOME;
    g_sugg_seq = 0;
    InvalidateSuggestion();
    char line[100];
    int n = wt_append(line, (int)sizeof(line), 0, "Edition: ");
    n = wt_append(line, (int)sizeof(line), n, LangName());
    n = wt_append(line, (int)sizeof(line), n, " (");
    n = wt_append(line, (int)sizeof(line), n, g_lang);
    (void)wt_append_char(line, (int)sizeof(line), n, ')');
    SetStatus(ST_INFO, line);
    BuildSearch();
}

static void OnRecent(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    HideKeyboard();
    g_list_mode = LIST_RECENTS;
    SetStatus(ST_NONE, "");
    BuildSearch();
}

static void OnRefreshSearch(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    HideKeyboard();
    DoSearch(true);
}

static void OnHome(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    HideKeyboard();
    g_query[0] = '\0';
    g_search.count = 0;
    g_search.query[0] = '\0';
    g_search.lang[0] = '\0';
    g_list_mode = LIST_HOME;
    SetStatus(ST_NONE, "");
    BuildSearch();
}

static void OnHitRow(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if (event != MOS_EVENT_CLICK || data == NULL) {
        return;
    }
    int idx = *(const int32_t*)data;
    if (idx < 0 || idx >= g_row_count) {
        return;
    }
    int which = g_row_map[idx];
    if (g_list_mode == LIST_HITS) {
        if (which >= 0 && which < g_search.count) {
            OpenArticle(g_search.hits[which].title, g_search.lang);
        }
    } else if (which >= 0 && which < g_cache.art_count) {
        const WikiCacheEntry* e = &g_cache.art[which];
        OpenArticle(e->title, e->lang);
    }
}

static void OnArticleEvent(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if (event == MOS_EVENT_TOUCH) {
        const mos_touch_event_t* ev = (const mos_touch_event_t*)data;
        if (ev == NULL || ev->phase != MOS_TOUCH_UP) {
            return;
        }
        if (ev->x < -64 || ev->x > g_width + 64 || ev->y < -64 || ev->y > g_height + 64) {
            return;
        }
        int32_t dx = ev->x - ev->start_x;
        int32_t dy = ev->y - ev->start_y;
        int32_t adx = dx < 0 ? -dx : dx;
        int32_t ady = dy < 0 ? -dy : dy;
        if (adx >= 70 && adx > ady * 2) {
            if (dx > 0) {
                GoBackArticle(); /* swipe right: back in the link trail */
            } else {
                TurnPage(1);
            }
            return;
        }
        char link[WIKI_TITLE_MAX];
        if (LinkAtPoint(ev->x, ev->y, link, (int)sizeof(link))) {
            OpenLink(link);
            return;
        }
        if (ev->x < (g_width * 25) / 100) {
            TurnPage(-1);
        } else if (ev->x > (g_width * 75) / 100) {
            TurnPage(1);
        } else {
            ShowMenu();
        }
        return;
    }
    if (event == MOS_EVENT_KEY) {
        const mos_key_event_t* k = (const mos_key_event_t*)data;
        if (k == NULL) {
            return;
        }
        switch (k->key) {
            case MOS_KEY_LEFT:
            case MOS_KEY_UP:
            case MOS_KEY_PAGEUP:
                TurnPage(-1);
                break;
            case MOS_KEY_RIGHT:
            case MOS_KEY_DOWN:
            case MOS_KEY_PAGEDOWN:
                TurnPage(1);
                break;
            case MOS_KEY_ENTER:
                ShowMenu();
                break;
            case MOS_KEY_ESC:
            case MOS_KEY_HOME:
                ShowSearch();
                break;
            case MOS_KEY_CHAR:
                if (k->text != NULL) {
                    if (wt_eq_ci(k->text, "n") || wt_eq_ci(k->text, " ")) {
                        TurnPage(1);
                    } else if (wt_eq_ci(k->text, "p")) {
                        TurnPage(-1);
                    } else if (wt_eq_ci(k->text, "m")) {
                        ShowMenu();
                    }
                }
                break;
            default:
                break;
        }
    }
}

static void OnResume(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if (event == MOS_EVENT_KEY && data != NULL) {
        const mos_key_event_t* k = (const mos_key_event_t*)data;
        if (k->key == MOS_KEY_ESC || k->key == MOS_KEY_HOME) {
            ShowArticle(MOS_REFRESH_PARTIAL);
        }
        return;
    }
    if (event == MOS_EVENT_CLICK) {
        ShowArticle(MOS_REFRESH_FULL);
    }
}

static void MenuTurn(int32_t delta) {
    int32_t target = g_page + delta;
    if (target < 0) {
        Toast("First page");
        return;
    }
    if (target >= g_pages) {
        Toast("Last page");
        return;
    }
    g_page = target;
    g_art_offset = g_page_off[g_page];
    wp_build(&g_layout, g_text, g_text_len, g_page_off[g_page], &g_view);
    ++g_turns;
    SavePosition();
    ShowArticle((g_turns % 4 == 0) ? MOS_REFRESH_CLEAN : MOS_REFRESH_FAST);
}

static void OnMenuNext(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        MenuTurn(1);
    }
}

static void OnMenuPrev(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        MenuTurn(-1);
    }
}

static void OnMenuRefresh(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    SavePosition();
    char title[WIKI_TITLE_MAX];
    char lang[WIKI_LANG_MAX];
    wt_copy(title, (int)sizeof(title), g_art.title);
    wt_copy(lang, (int)sizeof(lang), g_art.lang);
    OpenArticleEx(title, lang, true);
}

static void OnMenuBack(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK || g_hist_n <= 0) {
        return;
    }
    SavePosition();
    GoBackArticle();
}

static void OnMenuHome(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    SavePositionIfReading();
    g_hist_n = 0;
    g_query[0] = '\0';
    g_list_mode = LIST_HOME;
    SetStatus(ST_NONE, "");
    BuildSearch();
}

static void OnMenuEdition(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    CycleLang();
    BuildMenu();
}

static void OnBackToSearch(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        ShowSearch();
    }
}

static void OnRetry(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (g_err_retry == 0 && g_art.title[0] != '\0') {
        OpenArticleEx(g_art.title, g_art.lang, g_hist_n > 0);
    } else {
        DoSearch(true);
    }
}

static void OnErrorBack(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        ShowSearch();
    }
}

/* -------------------------------------------------------------------- entry */

void mos_app_pause(void* host) {
    (void)host;
    if (g_screen == SCR_ARTICLE || g_screen == SCR_MENU) {
        SavePosition();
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
    if (A->abi_version != MOS_ABI_VERSION || !MOS_HAS_FIELD(A, text_wrap) || !MOS_HAS_FIELD(A, list) ||
        !MOS_HAS_FIELD(A, setting_get) || !MOS_HAS_FIELD(A, canvas_commit) ||
        !MOS_HAS_FIELD(A, text_area) || !MOS_HAS_FIELD(A, get_text)) {
        return 2;
    }
    if ((A->caps & (MOS_CAP_UI | MOS_CAP_FONTS)) != (MOS_CAP_UI | MOS_CAP_FONTS)) {
        return 3;
    }
    if (A->root == NULL || A->label == NULL || A->button == NULL || A->text_area == NULL ||
        A->list == NULL || A->list_row_add == NULL || A->set_text == NULL || A->get_text == NULL ||
        A->destroy == NULL || A->text_measure == NULL || A->setting_get == NULL ||
        A->setting_set == NULL || A->time_epoch == NULL) {
        return 4;
    }
    H = A->host_context;
    ROOT = A->root(H);
    if (ROOT == NULL) {
        return 5;
    }
    g_width = A->width;
    g_height = A->height;
    if (g_width <= 0 || g_height <= 0) {
        return 6;
    }

    g_screen = SCR_SEARCH;
    g_list_mode = LIST_HOME;
    g_row_count = 0;
    g_text[0] = '\0';
    g_text_len = 0;
    g_art.title[0] = '\0';
    g_art.lang[0] = '\0';
    g_art.desc[0] = '\0';
    g_art.saved = 0;
    g_art_status[0] = '\0';
    g_status[0] = '\0';
    g_page = 0;
    g_pages = 1;
    g_page_off[0] = 0;
    g_art_offset = 0;
    g_art_pack = false;
    g_hist_n = 0;
    wl_reset(&g_links);
    memset(&g_sugg, 0, sizeof(g_sugg));
    g_sugg_seed = (uint32_t)NowS() ^ 0x51ed270bu;
    g_sugg_seq = 0;
    g_sugg_loaded = false;
    g_sugg_msg[0] = '\0';

    LoadLang();
    LoadFonts();
    wc_init(A, H);
    wc_load(&g_cache);
    wo_init(A, H);
    wr_init(&g_rate);
    BuildSearch();
    return 0;
}
