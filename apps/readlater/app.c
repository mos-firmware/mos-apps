/*
 * Read later — the Editorial queue for Mos.
 *
 * Save an article on your computer (mos/tools/send-to-mos), copy the .txt into the
 * device's inbox folder, and it waits here. Open it, read it, press Done: the
 * file moves to archive/. There is no feed, no recommendation and no network
 * dependency — the queue is just files on the SD card.
 *
 * Screens
 *   queue   Unread article cards, newest first: source / date / reading time,
 *           plus a quiet Done ledger of the archive. The file format, inbox
 *           semantics and paging/positions are unchanged.
 *   reader  paginated plain text, real font metrics, saved byte position
 *   how-to  the exact inbox path and the file format
 *
 * E-ink: one canvas clear/commit per page turn; FULL on a new view, FAST on a
 * turn, CLEAN every ten turns. No timers, no animation, no per-second redraw.
 */
#include "mos_api.h"

#include <string.h>

#include "rl_page.h"
#include "rl_queue.h"
#include "rl_state.h"
#include "rl_text.h"

#define MARGIN 28
#define TITLE_FONT 34
#define BODY_FONT 30
#define CARD_FONT_WIDE 30
#define CARD_FONT_TIGHT 26
#define UI_FONT 22
#define SMALL_FONT 15

#define QUEUE_TITLE_Y 8
#define QUEUE_SUBTITLE_Y 58
#define QUEUE_TABS_Y 86
#define QUEUE_LIST_Y 138
#define QUEUE_TITLE_Y_TIGHT 4
#define QUEUE_SUBTITLE_Y_TIGHT 50
#define QUEUE_TABS_Y_TIGHT 76
#define QUEUE_LIST_Y_TIGHT 126

#define FOOTER_BTN_H 52
#define FOOTER_BOTTOM 8
#define READER_TOP 92
#define FOOTER_H 76          /* reader button row + margin under the canvas */
#define LINE_LEADING 7
#define CLEAN_EVERY 10

/* The SD layout the How-to screen shows. The runtime maps app-relative paths
 * into this folder; W2 owns the final name, so it is a hint, not a contract. */
#define SD_INBOX_HINT "metalio/e-ink/apps/readlater/data/inbox/"

enum { SCR_QUEUE = 0, SCR_READER, SCR_HOWTO };
enum { TAB_UNREAD = 0, TAB_DONE };

static const struct mos_api* A;
static void* H;
static void* ROOT;
static int32_t W;
static int32_t HGT;

static const void* g_font_title;
static const void* g_font_body;
static const void* g_font_ui;
static const void* g_font_small;
static const void* g_font_card;

static void* g_widgets[160];
static int32_t g_widget_count;
static void* g_canvas;
static void* g_meta_label;

static int32_t g_screen;
static rl_queue_t g_queue;
static int32_t g_index = -1;

static char g_body[RL_TEXT_MAX];
static int32_t g_len;
static bool g_truncated;
static char g_title[RL_TITLE_MAX];
static char g_source[RL_SOURCE_MAX];
static int32_t g_minutes;
static int32_t g_bytes;

static rl_layout_t g_layout;
static int32_t g_line_off[RL_MAX_LINES];
static int32_t g_line_h = 40;
static int32_t g_page;
static int32_t g_turns_since_clean;
static mos_rect_t g_body_rect;

static char g_pending_delete[RL_NAME_MAX];

/* queue composition */
static int32_t g_tab = TAB_UNREAD;
static int32_t g_qpage;
static int32_t g_per_page;
static int32_t g_card_h;
static int32_t g_card_gap;
static int32_t g_pager_y;
static bool g_has_pager;
static int32_t g_card_ids[RL_MAX_ITEMS];

/* ------------------------------------------------------------- plumbing */

static bool Tight(void) { return HGT < 700; }

static void Track(void* widget) {
    if (widget != NULL && g_widget_count < (int32_t)(sizeof(g_widgets) / sizeof(g_widgets[0]))) {
        g_widgets[g_widget_count++] = widget;
    }
}

static void DestroyWidgets(void) {
    if (A != NULL && A->destroy != NULL) {
        for (int32_t i = g_widget_count - 1; i >= 0; --i) {
            A->destroy(H, g_widgets[i]);
        }
    }
    g_widget_count = 0;
    g_canvas = NULL;
    g_meta_label = NULL;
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

static void StyleText(void* widget, int32_t size, mos_align_t align, bool filled) {
    if (widget == NULL || A == NULL || A->set_style == NULL) {
        return;
    }
    mos_style_t style;
    style.font_size = size;
    style.align = align;
    style.radius = -1;
    style.border = 0;
    style.filled = filled;
    A->set_style(H, widget, &style);
}

/* an article card is a bordered tile; its labels sit on top as children */
static void StyleCard(void* widget) {
    if (widget == NULL || A == NULL || A->set_style == NULL) {
        return;
    }
    mos_style_t style;
    style.font_size = 0;
    style.align = MOS_ALIGN_LEFT;
    style.radius = 10;
    style.border = 1;
    style.filled = false;
    A->set_style(H, widget, &style);
}

static void* LabelIn(void* parent, int32_t x, int32_t y, int32_t w, int32_t h, const char* text,
                     int32_t font, mos_align_t align, bool filled) {
    mos_rect_t rect = {x, y, w, h};
    void* label = A->label != NULL ? A->label(H, parent, rect, text) : NULL;
    StyleText(label, font, align, filled);
    Track(label);
    return label;
}

static void* LabelAt(int32_t x, int32_t y, int32_t w, int32_t h, const char* text, int32_t font) {
    return LabelIn(ROOT, x, y, w, h, text, font, MOS_ALIGN_LEFT, false);
}

static void* ButtonAt(int32_t x, int32_t y, int32_t w, int32_t h, const char* text,
                      mos_event_cb cb, bool filled) {
    mos_rect_t rect = {x, y, w, h};
    void* button = A->button != NULL ? A->button(H, ROOT, rect, text, cb, NULL) : NULL;
    StyleText(button, UI_FONT, MOS_ALIGN_CENTER, filled);
    Track(button);
    return button;
}

static void TextAt(int32_t y, const char* text, int32_t font) {
    LabelAt(MARGIN, y, W - 2 * MARGIN, font + 6, text, font);
}

static int32_t QueueFooterY(void) { return HGT - FOOTER_BTN_H - FOOTER_BOTTOM; }
static int32_t QueueListBottom(void) { return QueueFooterY() - 8; }
static int32_t QueueTitleY(void) { return Tight() ? QUEUE_TITLE_Y_TIGHT : QUEUE_TITLE_Y; }
static int32_t QueueSubtitleY(void) { return Tight() ? QUEUE_SUBTITLE_Y_TIGHT : QUEUE_SUBTITLE_Y; }
static int32_t QueueTabsY(void) { return Tight() ? QUEUE_TABS_Y_TIGHT : QUEUE_TABS_Y; }
static int32_t QueueListY(void) { return Tight() ? QUEUE_LIST_Y_TIGHT : QUEUE_LIST_Y; }

/* Clip one line to a pixel width, appending "..." when it does not fit. */
static void FitLine(const void* font, const char* text, int32_t max_w, char* out, int32_t cap) {
    int32_t chars;
    if (out == NULL || cap <= 0) {
        return;
    }
    if (text == NULL) {
        text = "";
    }
    if (cap < 8 || A == NULL || A->text_measure == NULL) {
        rl_copy(out, cap, text);
        return;
    }
    chars = 64;
    for (;;) {
        rl_clip(text, out, cap, chars);
        int32_t w = 0;
        int32_t h = 0;
        A->text_measure(H, font, out, 0, &w, &h);
        if (w <= max_w || chars <= 6) {
            break;
        }
        chars -= 2;
    }
}

/* --------------------------------------------------------------- reader */

static rl_item_t* CurrentItem(void) {
    if (g_index < 0 || g_index >= g_queue.count) {
        return NULL;
    }
    return &g_queue.items[g_index];
}

static void SavePosition(void) {
    rl_item_t* item = CurrentItem();
    if (item == NULL || g_screen != SCR_READER || g_layout.line_count <= 0) {
        return;
    }
    (void)rl_pos_set(A, H, item->name, rl_page_offset(&g_layout, g_page));
}

static void UpdateMeta(void) {
    char line[240];
    char size[16];
    if (g_meta_label == NULL) {
        return;
    }
    line[0] = '\0';
    rl_url_host(g_source, line, (int32_t)sizeof(line));
    if (line[0] == '\0') {
        rl_copy(line, (int32_t)sizeof(line), "saved article");
    }
    if (g_minutes > 0) {
        rl_append(line, (int32_t)sizeof(line), " - ");
        rl_append_int(line, (int32_t)sizeof(line), g_minutes);
        rl_append(line, (int32_t)sizeof(line), " min");
    }
    rl_format_size(g_bytes, size, (int32_t)sizeof(size));
    rl_append(line, (int32_t)sizeof(line), " - ");
    rl_append(line, (int32_t)sizeof(line), size);
    rl_append(line, (int32_t)sizeof(line), " - ");
    rl_append_int(line, (int32_t)sizeof(line), g_page + 1);
    rl_append(line, (int32_t)sizeof(line), " / ");
    rl_append_int(line, (int32_t)sizeof(line), g_layout.page_count);
    A->set_text(H, g_meta_label, line);
}

static void DrawPage(uint32_t mode) {
    if (g_canvas == NULL || A->canvas_clear == NULL) {
        return;
    }
    A->canvas_clear(H, g_canvas, 255);

    int32_t body_w = g_body_rect.w;
    int32_t body_h = g_body_rect.h;
    int32_t y = 10;
    int32_t footer_y = body_h - 30;

    if (A->canvas_line != NULL) {
        A->canvas_line(H, g_canvas, 0, 0, body_w, 0, 0);
    }

    if (g_len <= 0) {
        const char* msg = "This file has no article text.";
        if (A->canvas_text != NULL) {
            A->canvas_text(H, g_canvas, g_font_ui, MARGIN, body_h / 3, msg, 0);
            A->canvas_text(H, g_canvas, g_font_small, MARGIN, body_h / 3 + 36,
                           "Done archives it; Delete removes it.", 0);
        }
    } else {
        int32_t first = g_layout.page_line[g_page];
        int32_t last = g_layout.page_line[g_page + 1];
        char line[RL_LINE_MAX];
        for (int32_t i = first; i < last && i < g_layout.line_count; ++i) {
            int32_t start = g_layout.line_off[i];
            int32_t end = (i + 1 < g_layout.line_count) ? g_layout.line_off[i + 1] : g_len;
            if (end < start) {
                end = start;
            }
            while (end > start && (g_body[end - 1] == '\n' || g_body[end - 1] == ' ' ||
                                   g_body[end - 1] == '\r')) {
                --end;
            }
            int32_t n = end - start;
            if (n > (int32_t)sizeof(line) - 1) {
                n = (int32_t)sizeof(line) - 1;
            }
            for (int32_t k = 0; k < n; ++k) {
                line[k] = g_body[start + k];
            }
            line[n] = '\0';
            rl_utf8_trim(line);
            if (y + g_line_h > footer_y) {
                break;
            }
            if (A->canvas_text != NULL && line[0] != '\0') {
                A->canvas_text(H, g_canvas, g_font_body, MARGIN, y, line, 0);
            }
            y += g_line_h;
        }

        if (g_page == g_layout.page_count - 1 && g_truncated && A->canvas_text != NULL) {
            int32_t note_y = y + 10;
            if (note_y + 20 <= footer_y) {
                A->canvas_text(H, g_canvas, g_font_small, MARGIN, note_y,
                               "Truncated at 128 KB. Read the rest on a computer.", 0);
            }
        }
    }

    if (A->canvas_line != NULL) {
        A->canvas_line(H, g_canvas, 0, footer_y + 2, body_w, footer_y + 2, 0);
    }
    if (A->canvas_text != NULL) {
        A->canvas_text(H, g_canvas, g_font_small, MARGIN, footer_y + 6,
                       g_page == g_layout.page_count - 1 ? "End of article"
                                                         : "tap sides or use keys to turn",
                       0);
        char page_text[32];
        page_text[0] = '\0';
        rl_append_int(page_text, (int32_t)sizeof(page_text), g_page + 1);
        rl_append(page_text, (int32_t)sizeof(page_text), " / ");
        rl_append_int(page_text, (int32_t)sizeof(page_text), g_layout.page_count);
        int32_t pw = 0;
        int32_t ph = 0;
        if (A->text_measure != NULL) {
            A->text_measure(H, g_font_small, page_text, 0, &pw, &ph);
        }
        A->canvas_text(H, g_canvas, g_font_small, body_w - MARGIN - pw, footer_y + 6, page_text, 0);
    }
    /* a 2 px progress rule at the very bottom */
    if (A->canvas_rect != NULL && g_layout.page_count > 0) {
        int32_t bar_w = (body_w * (g_page + 1)) / g_layout.page_count;
        if (bar_w > 0) {
            mos_rect_t bar = {0, body_h - 2, bar_w, 2};
            A->canvas_rect(H, g_canvas, bar, 0, 0, true);
        }
    }

    Refresh(mode);
    if (A->canvas_commit != NULL) {
        A->canvas_commit(H, g_canvas);
    }
    UpdateMeta();
}

static void TurnPage(int32_t delta) {
    int32_t target = g_page + delta;
    uint32_t mode = MOS_REFRESH_FAST;
    if (target < 0) {
        Toast("First page");
        return;
    }
    if (target >= g_layout.page_count) {
        Toast("End of article");
        return;
    }
    g_page = target;
    if (++g_turns_since_clean >= CLEAN_EVERY) {
        g_turns_since_clean = 0;
        mode = MOS_REFRESH_CLEAN;
    }
    SavePosition();
    DrawPage(mode);
}

static void ShowQueue(void);
static void ShowHowTo(void);

static void LeaveReader(void) {
    SavePosition();
    ShowQueue();
}

static void MarkDone(void) {
    rl_item_t* item = CurrentItem();
    if (item == NULL) {
        return;
    }
    char name[RL_NAME_MAX];
    rl_copy(name, (int32_t)sizeof(name), item->name);
    if (rl_queue_done(A, H, name) == MOS_OK) {
        (void)rl_pos_remove(A, H, name);
        g_index = -1;
        Toast("Moved to archive");
        ShowQueue();
    } else {
        Toast("Could not move the file");
    }
}

static void OnDeleteAnswer(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if (event != MOS_EVENT_SUBMIT || data == NULL) {
        return;
    }
    if (*(const int32_t*)data == 0) {
        return;
    }
    if (g_pending_delete[0] == '\0') {
        return;
    }
    rl_item_t* item = CurrentItem();
    bool deleted_current = item != NULL && rl_strlen(item->name) > 0 &&
                           strcmp(item->name, g_pending_delete) == 0;
    if (rl_queue_delete(A, H, g_pending_delete) == MOS_OK) {
        (void)rl_pos_remove(A, H, g_pending_delete);
        Toast("Deleted");
    } else {
        Toast("Could not delete the file");
    }
    g_pending_delete[0] = '\0';
    if (g_screen == SCR_READER && deleted_current) {
        g_index = -1;
        ShowQueue();
    } else if (g_screen == SCR_QUEUE) {
        ShowQueue();
    }
}

static void OnDelete(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    rl_item_t* item = CurrentItem();
    if (event != MOS_EVENT_CLICK || item == NULL || A->dialog_confirm == NULL) {
        return;
    }
    rl_copy(g_pending_delete, (int32_t)sizeof(g_pending_delete), item->name);
    A->dialog_confirm(H, "Delete article?",
                      "This removes the file from the device. It cannot be undone.", OnDeleteAnswer,
                      NULL);
}

static void OnBack(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        LeaveReader();
    }
}

static void OnDone(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        MarkDone();
    }
}

static void OnReaderKey(const mos_key_event_t* key) {
    if (key == NULL) {
        return;
    }
    switch (key->key) {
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
        case MOS_KEY_ESC:
            LeaveReader();
            break;
        case MOS_KEY_ENTER: {
            char text[48];
            text[0] = '\0';
            rl_append(text, (int32_t)sizeof(text), "Page ");
            rl_append_int(text, (int32_t)sizeof(text), g_page + 1);
            rl_append(text, (int32_t)sizeof(text), " of ");
            rl_append_int(text, (int32_t)sizeof(text), g_layout.page_count);
            Toast(text);
            break;
        }
        default:
            break;
    }
}

static void OnReaderTouch(const mos_touch_event_t* touch) {
    if (touch == NULL || touch->phase != MOS_TOUCH_UP) {
        return;
    }
    if (touch->x < 0 || touch->x > g_body_rect.w || touch->y < 0 || touch->y > g_body_rect.h) {
        return;
    }
    if (touch->x < (g_body_rect.w * 27) / 100) {
        TurnPage(-1);
    } else if (touch->x > (g_body_rect.w * 73) / 100) {
        TurnPage(1);
    } else {
        char text[48];
        text[0] = '\0';
        rl_append(text, (int32_t)sizeof(text), "Page ");
        rl_append_int(text, (int32_t)sizeof(text), g_page + 1);
        rl_append(text, (int32_t)sizeof(text), " of ");
        rl_append_int(text, (int32_t)sizeof(text), g_layout.page_count);
        Toast(text);
    }
}

static void OnReaderEvent(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if (event == MOS_EVENT_KEY) {
        OnReaderKey((const mos_key_event_t*)data);
    } else if (event == MOS_EVENT_TOUCH) {
        OnReaderTouch((const mos_touch_event_t*)data);
    }
}

static bool LoadArticle(const rl_item_t* item) {
    char path[RL_PATH_MAX];
    rl_meta_t meta;
    g_len = 0;
    g_truncated = false;
    g_title[0] = '\0';
    g_source[0] = '\0';
    g_minutes = 0;
    g_bytes = 0;

    rl_queue_path(path, (int32_t)sizeof(path), RL_INBOX_DIR, item->name);
    void* file = A->file_open != NULL ? A->file_open(H, path, MOS_FILE_READ) : NULL;
    if (file == NULL) {
        return false;
    }
    int64_t size = A->file_size != NULL ? A->file_size(H, file) : 0;
    int32_t want = size > RL_TEXT_MAX - 1 ? RL_TEXT_MAX - 1 : (int32_t)(size > 0 ? size : 0);
    int32_t got = want > 0 && A->file_read != NULL ? A->file_read(H, file, g_body, (uint32_t)want) : 0;
    A->file_close(H, file);
    if (got < 0) {
        return false;
    }
    g_body[got] = '\0';
    g_truncated = size > RL_TEXT_MAX - 1;

    rl_parse_header(g_body, got, &meta);
    rl_copy(g_title, (int32_t)sizeof(g_title), meta.title[0] != '\0' ? meta.title : item->title);
    rl_copy(g_source, (int32_t)sizeof(g_source), meta.source[0] != '\0' ? meta.source : item->source);
    g_bytes = size > 0 && size < 0x7FFFFFFF ? (int32_t)size : item->bytes;
    if (g_bytes <= 0) {
        g_bytes = item->bytes;
    }

    int32_t body_at = meta.body_at;
    if (body_at < 0) {
        body_at = 0;
    }
    if (body_at > got) {
        body_at = got;
    }
    g_len = rl_prepare_body(g_body + body_at, got - body_at, g_body, RL_TEXT_MAX - 1);
    g_len = rl_utf8_trim(g_body);
    g_minutes = rl_reading_minutes(rl_count_words(g_body, g_len));
    return true;
}

static void LayoutArticle(void) {
    g_line_h = 40;
    if (A->text_measure != NULL) {
        int32_t w = 0;
        int32_t h = 0;
        A->text_measure(H, g_font_body, "Ag", g_body_rect.w, &w, &h);
        if (h > 0) {
            g_line_h = h + LINE_LEADING;
        }
    }
    rl_layout_build(A, H, g_font_body, g_body, g_len, g_body_rect.w, g_line_h, g_body_rect.h,
                    &g_layout, g_line_off, RL_MAX_LINES);
}

static void BuildReader(void) {
    char title[160];
    const char* source = g_title[0] != '\0' ? g_title : "Article";
    int32_t max_chars = 44;
    for (;;) {
        rl_clip(source, title, (int32_t)sizeof(title), max_chars);
        int32_t tw = 0;
        int32_t th = 0;
        if (A->text_measure != NULL) {
            A->text_measure(H, g_font_title, title, 0, &tw, &th);
        }
        if (tw <= W - 2 * MARGIN || max_chars <= 8) {
            break;
        }
        max_chars -= 2;
    }
    LabelAt(MARGIN, 10, W - 2 * MARGIN, 44, title, TITLE_FONT);

    mos_rect_t meta_rect = {MARGIN, 60, W - 2 * MARGIN, 24};
    g_meta_label = A->label != NULL ? A->label(H, ROOT, meta_rect, "") : NULL;
    StyleText(g_meta_label, SMALL_FONT, MOS_ALIGN_LEFT, false);
    Track(g_meta_label);

    g_body_rect.x = 0;
    g_body_rect.y = READER_TOP;
    g_body_rect.w = W;
    g_body_rect.h = HGT - READER_TOP - FOOTER_H;
    g_canvas = A->canvas != NULL ? A->canvas(H, ROOT, g_body_rect, OnReaderEvent, NULL) : NULL;
    Track(g_canvas);
    if (g_canvas != NULL && A->focus != NULL) {
        A->focus(H, g_canvas);
    }

    int32_t gap = 10;
    int32_t bw = (W - 2 * MARGIN - 2 * gap) / 3;
    int32_t by = HGT - FOOTER_H + 12;
    ButtonAt(MARGIN, by, bw, 52, "Back", OnBack, false);
    ButtonAt(MARGIN + bw + gap, by, bw, 52, "Done", OnDone, true);
    ButtonAt(MARGIN + (bw + gap) * 2, by, bw, 52, "Delete", OnDelete, false);
}

static void OpenItem(int32_t index) {
    if (index < 0 || index >= g_queue.count) {
        return;
    }
    if ((A->caps & MOS_CAP_CANVAS) == 0 || A->canvas == NULL || A->canvas_clear == NULL ||
        A->canvas_text == NULL) {
        Toast("This host cannot show the reader");
        return;
    }
    if (!LoadArticle(&g_queue.items[index])) {
        Toast("Could not open this file");
        return;
    }
    g_index = index;
    g_screen = SCR_READER;
    g_turns_since_clean = 0;
    DestroyWidgets();
    BuildReader();
    LayoutArticle();
    int32_t saved = rl_pos_get(A, H, g_queue.items[index].name);
    g_page = rl_page_of_offset(&g_layout, saved);
    if (g_page >= g_layout.page_count) {
        g_page = g_layout.page_count > 0 ? g_layout.page_count - 1 : 0;
    }
    DrawPage(MOS_REFRESH_FULL);
}

/* ---------------------------------------------------------------- queue */

static const char* QueueHost(const rl_item_t* item) {
    return item->host[0] != '\0' ? item->host : "saved article";
}

static void BuildStamps(const rl_item_t* item, char* out, int32_t cap) {
    char size[16];
    out[0] = '\0';
    if (item->minutes > 0) {
        rl_append(out, cap, "~");
        rl_append_int(out, cap, item->minutes);
        rl_append(out, cap, " min read");
    }
    if (item->bytes > 0) {
        if (out[0] != '\0') {
            rl_append(out, cap, " - ");
        }
        rl_format_size(item->bytes, size, (int32_t)sizeof(size));
        rl_append(out, cap, size);
    }
    if (out[0] == '\0') {
        rl_copy(out, cap, "plain text");
    }
}

static void BuildCardKicker(const rl_item_t* item, char* out, int32_t cap) {
    char date[16];
    out[0] = '\0';
    rl_copy(out, cap, QueueHost(item));
    rl_format_date(item->saved, date, (int32_t)sizeof(date));
    if (date[0] != '\0') {
        rl_append(out, cap, " - ");
        rl_append(out, cap, date);
    }
}

static void OnCardClick(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    if (event != MOS_EVENT_CLICK || context == NULL || g_tab != TAB_UNREAD) {
        return;
    }
    OpenItem(*(const int32_t*)context);
}

/* One calm article card: a bordered tile with a source/date kicker, a clipped
 * title, reading-time/size stamps and an inverted UNREAD state. */
static void BuildCard(const rl_item_t* item, int32_t item_index, int32_t slot) {
    int32_t x = MARGIN;
    int32_t y = QueueListY() + slot * (g_card_h + g_card_gap);
    int32_t w = W - 2 * MARGIN;
    int32_t h = g_card_h;
    bool tight = Tight();
    int32_t pad = tight ? 14 : 20;
    int32_t badge_w = tight ? 66 : 78;
    int32_t badge_h = tight ? 20 : 22;
    int32_t kicker_y = tight ? 8 : 12;
    int32_t title_y = tight ? 28 : 40;
    int32_t title_h = tight ? 36 : 42;
    int32_t stamp_y = tight ? 70 : 100;
    int32_t stamp_h = tight ? 20 : 22;
    int32_t kicker_w = w - 2 * pad - badge_w - 8;
    if (kicker_w < 20) {
        kicker_w = 20;
    }

    g_card_ids[slot] = item_index;
    mos_rect_t rect = {x, y, w, h};
    void* card = A->button != NULL ? A->button(H, ROOT, rect, "", OnCardClick, &g_card_ids[slot]) : NULL;
    if (card == NULL) {
        return;
    }
    StyleCard(card);
    Track(card);

    char kicker[160];
    char clipped[200];
    BuildCardKicker(item, kicker, (int32_t)sizeof(kicker));
    FitLine(g_font_small, kicker, kicker_w, clipped, (int32_t)sizeof(clipped));
    LabelIn(card, pad, kicker_y, kicker_w, badge_h, clipped, SMALL_FONT, MOS_ALIGN_LEFT, false);
    LabelIn(card, w - pad - badge_w, kicker_y, badge_w, badge_h, "UNREAD", SMALL_FONT,
            MOS_ALIGN_CENTER, true);

    char title[RL_TITLE_MAX];
    FitLine(g_font_card, item->title[0] != '\0' ? item->title : item->name, w - 2 * pad, title,
            (int32_t)sizeof(title));
    LabelIn(card, pad, title_y, w - 2 * pad, title_h, title, tight ? CARD_FONT_TIGHT : CARD_FONT_WIDE,
            MOS_ALIGN_LEFT, false);

    char stamps[96];
    BuildStamps(item, stamps, (int32_t)sizeof(stamps));
    FitLine(g_font_small, stamps, w - 2 * pad, clipped, (int32_t)sizeof(clipped));
    LabelIn(card, pad, stamp_y, w - 2 * pad, stamp_h, clipped, SMALL_FONT, MOS_ALIGN_LEFT, false);
}

static void BuildDoneRow(const rl_item_t* item, char* out, int32_t cap) {
    char clipped[RL_TITLE_MAX];
    char date[16];
    rl_clip(item->title[0] != '\0' ? item->title : item->name, clipped, (int32_t)sizeof(clipped), 30);
    out[0] = '\0';
    rl_append(out, cap, clipped);
    rl_format_date(item->saved, date, (int32_t)sizeof(date));
    if (date[0] != '\0') {
        rl_append(out, cap, " - ");
        rl_append(out, cap, date);
    }
    rl_append(out, cap, " - done");
}

static void OnDoneListClick(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if (event != MOS_EVENT_CLICK || data == NULL) {
        return;
    }
    int32_t index = *(const int32_t*)data;
    if (index < 0 || index >= g_queue.count) {
        return;
    }
    Toast("Done article - the file is in archive/");
}

static void OnTabUnread(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    g_tab = TAB_UNREAD;
    g_qpage = 0;
    ShowQueue();
}

static void OnTabDone(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    g_tab = TAB_DONE;
    g_qpage = 0;
    ShowQueue();
}

static int32_t QueuePageCount(void) {
    if (g_per_page <= 0 || g_queue.count <= 0) {
        return 1;
    }
    int32_t pages = (g_queue.count + g_per_page - 1) / g_per_page;
    return pages < 1 ? 1 : pages;
}

static void OnQueuePrev(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (g_qpage > 0) {
        --g_qpage;
        ShowQueue();
    } else {
        Toast("First page");
    }
}

static void OnQueueNext(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (g_qpage + 1 < QueuePageCount()) {
        ++g_qpage;
        ShowQueue();
    } else {
        Toast("Last page");
    }
}

static void SetEnabled(void* widget, bool enabled) {
    if (widget != NULL && A != NULL && A->set_enabled != NULL) {
        A->set_enabled(H, widget, enabled);
    }
}

static void OnHowTo(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        ShowHowTo();
    }
}

static void OnRefresh(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        ShowQueue();
    }
}

static void BuildQueueHeader(bool done_tab) {
    char subtitle[160];
    subtitle[0] = '\0';
    if (done_tab) {
        rl_append(subtitle, (int32_t)sizeof(subtitle), "archive/ - ");
        rl_append_int(subtitle, (int32_t)sizeof(subtitle), g_queue.count);
        rl_append(subtitle, (int32_t)sizeof(subtitle), " done - newest first");
    } else {
        rl_append(subtitle, (int32_t)sizeof(subtitle), "inbox/ - ");
        rl_append_int(subtitle, (int32_t)sizeof(subtitle), g_queue.count);
        rl_append(subtitle, (int32_t)sizeof(subtitle),
                  g_queue.count == 1 ? " article - newest first" : " articles - newest first");
    }
    LabelAt(MARGIN, QueueSubtitleY(), W - 2 * MARGIN, 24, subtitle, SMALL_FONT);

    int32_t gap = 10;
    int32_t bw = (W - 2 * MARGIN - gap) / 2;
    ButtonAt(MARGIN, QueueTabsY(), bw, 44, "Unread", OnTabUnread, !done_tab);
    ButtonAt(MARGIN + bw + gap, QueueTabsY(), bw, 44, "Done", OnTabDone, done_tab);
}

static void BuildQueueError(int32_t error) {
    int32_t y = Tight() ? 52 : 58;
    LabelAt(MARGIN, y, W - 2 * MARGIN, UI_FONT + 6, "Inbox not found", UI_FONT);
    if (error == MOS_ERR_IO) {
        TextAt(y + 38, "The app could not open its inbox folder:", UI_FONT);
        TextAt(y + 68, "inbox/", UI_FONT);
        TextAt(y + 110, "Insert the SD card, or send an article from", UI_FONT);
        TextAt(y + 140, "a computer (see How to send), then try again.", UI_FONT);
    } else if (error == MOS_ERR_UNSUPPORTED) {
        TextAt(y + 38, "This device has no app storage, so there", UI_FONT);
        TextAt(y + 68, "is no inbox to read.", UI_FONT);
    } else {
        char detail[96];
        detail[0] = '\0';
        rl_append(detail, (int32_t)sizeof(detail), "The folder could not be read (error ");
        rl_append_int(detail, (int32_t)sizeof(detail), error);
        rl_append(detail, (int32_t)sizeof(detail), ").");
        TextAt(y + 38, detail, UI_FONT);
        TextAt(y + 68, "Try again in a moment.", UI_FONT);
    }
    int32_t gap = 10;
    int32_t bw = (W - 2 * MARGIN - gap) / 2;
    ButtonAt(MARGIN, QueueFooterY(), bw, FOOTER_BTN_H, "How to send", OnHowTo, false);
    ButtonAt(MARGIN + bw + gap, QueueFooterY(), bw, FOOTER_BTN_H, "Try again", OnRefresh, true);
    Refresh(MOS_REFRESH_FULL);
}

static void BuildEmptyUnread(void) {
    int32_t y = QueueListY();
    TextAt(y + 36, "No saved articles", UI_FONT);
    TextAt(y + 84, "Send a link from a computer with send-to-mos,", SMALL_FONT);
    TextAt(y + 108, "then copy the .txt file into the inbox folder.", SMALL_FONT);
    TextAt(y + 160, "Articles wait here until you read them. Done", SMALL_FONT);
    TextAt(y + 184, "moves one to archive/. Nothing is downloaded", SMALL_FONT);
    TextAt(y + 208, "here: the queue is just files on the SD card.", SMALL_FONT);
}

static void BuildEmptyDone(void) {
    int32_t y = QueueListY();
    TextAt(y + 36, "No done articles yet", UI_FONT);
    TextAt(y + 84, "Press Done in an article to move its file here.", SMALL_FONT);
    TextAt(y + 108, "Archived files stay in archive/ on the card.", SMALL_FONT);
    TextAt(y + 160, "Nothing is deleted. The queue needs no network.", SMALL_FONT);
}

static void BuildArchive(void) {
    int32_t top = QueueListY();
    int32_t bottom = QueueListBottom();
    mos_rect_t list_rect = {MARGIN, top, W - 2 * MARGIN, bottom - top};
    void* list = A->list != NULL ? A->list(H, ROOT, list_rect, OnDoneListClick, NULL) : NULL;
    Track(list);
    char row[RL_TITLE_MAX + 80];
    for (int32_t i = 0; i < g_queue.count; ++i) {
        BuildDoneRow(&g_queue.items[i], row, (int32_t)sizeof(row));
        if (A->list_row_add != NULL) {
            A->list_row_add(H, list, row);
        }
    }
    if (g_queue.truncated) {
        LabelAt(MARGIN, bottom - 26, W - 2 * MARGIN, 22, "Showing the first 64 files.",
                SMALL_FONT);
    }
}

static void BuildUnread(void) {
    int32_t top = QueueListY();
    int32_t bottom = QueueListBottom();
    int32_t gap = Tight() ? 8 : 14;
    int32_t card_h = Tight() ? 104 : 148;
    int32_t available = bottom - top;
    int32_t per_page = (available + gap) / (card_h + gap);
    if (per_page < 1) {
        per_page = 1;
    }

    g_has_pager = g_queue.count > per_page;
    if (g_has_pager) {
        int32_t pager_area = available - 50;
        per_page = (pager_area + gap) / (card_h + gap);
        if (per_page < 1) {
            per_page = 1;
        }
    }
    g_per_page = per_page;
    g_card_h = card_h;
    g_card_gap = gap;
    g_pager_y = g_has_pager ? bottom - 44 : 0;

    int32_t pages = QueuePageCount();
    if (g_qpage < 0) {
        g_qpage = 0;
    }
    if (g_qpage >= pages) {
        g_qpage = pages - 1;
    }

    int32_t first = g_qpage * per_page;
    int32_t last = first + per_page;
    if (last > g_queue.count) {
        last = g_queue.count;
    }
    for (int32_t i = first; i < last; ++i) {
        BuildCard(&g_queue.items[i], i, i - first);
    }

    if (g_has_pager) {
        void* newer = ButtonAt(MARGIN, g_pager_y, 120, 44, "Newer", OnQueuePrev, false);
        void* older = ButtonAt(W - MARGIN - 120, g_pager_y, 120, 44, "Older", OnQueueNext, false);
        SetEnabled(newer, g_qpage > 0);
        SetEnabled(older, g_qpage + 1 < pages);
        char page_text[48];
        page_text[0] = '\0';
        rl_append(page_text, (int32_t)sizeof(page_text), "Page ");
        rl_append_int(page_text, (int32_t)sizeof(page_text), g_qpage + 1);
        rl_append(page_text, (int32_t)sizeof(page_text), " of ");
        rl_append_int(page_text, (int32_t)sizeof(page_text), pages);
        int32_t lx = MARGIN + 128;
        int32_t lw = W - MARGIN - 128 - lx;
        if (lw > 40) {
            LabelIn(ROOT, lx, g_pager_y + 11, lw, 24, page_text, SMALL_FONT, MOS_ALIGN_CENTER,
                    false);
        }
    }
}

static void BuildQueueFooter(void) {
    int32_t gap = 10;
    int32_t bw = (W - 2 * MARGIN - gap) / 2;
    ButtonAt(MARGIN, QueueFooterY(), bw, FOOTER_BTN_H, "How to send", OnHowTo, false);
    ButtonAt(MARGIN + bw + gap, QueueFooterY(), bw, FOOTER_BTN_H, "Refresh", OnRefresh, false);
}

static void ShowQueue(void) {
    SavePosition();
    DestroyWidgets();
    g_screen = SCR_QUEUE;
    g_index = -1;

    bool done_tab = g_tab == TAB_DONE;
    if (done_tab) {
        (void)rl_queue_load_dir(A, H, &g_queue, RL_ARCHIVE_DIR);
        if (g_queue.error != MOS_OK) {
            /* archive/ is created by the first Done; missing is simply empty */
            g_queue.count = 0;
            g_queue.truncated = false;
            g_queue.error = MOS_OK;
        }
    } else {
        (void)rl_queue_load(A, H, &g_queue);
    }

    LabelAt(MARGIN, QueueTitleY(), W - 2 * MARGIN, 44, "Read later", TITLE_FONT);

    if (!done_tab && g_queue.error != MOS_OK) {
        BuildQueueError(g_queue.error);
        return;
    }

    BuildQueueHeader(done_tab);
    if (done_tab) {
        if (g_queue.count == 0) {
            BuildEmptyDone();
        } else {
            BuildArchive();
        }
    } else if (g_queue.count == 0) {
        BuildEmptyUnread();
    } else {
        BuildUnread();
    }
    BuildQueueFooter();
    Refresh(MOS_REFRESH_FULL);
}

/* --------------------------------------------------------------- how-to */

static void ShowHowTo(void) {
    SavePosition();
    DestroyWidgets();
    g_screen = SCR_HOWTO;
    g_index = -1;

    if (Tight()) {
        LabelAt(MARGIN, 4, W - 2 * MARGIN, 44, "How to send", TITLE_FONT);
        int32_t y = 52;
        TextAt(y, "1  On a computer: python send.py <url>", UI_FONT);
        TextAt(y + 30, "2  It writes one .txt article file.", UI_FONT);
        TextAt(y + 60, "3  Copy it into the inbox folder: inbox/", UI_FONT);
        TextAt(y + 90, "   On the SD card:", SMALL_FONT);
        TextAt(y + 114, "   " SD_INBOX_HINT, SMALL_FONT);
        TextAt(y + 148, "4  Open Read later. Newest is first.", UI_FONT);
        TextAt(y + 182, "File format: title, then optional source: and saved:, then the article.",
                SMALL_FONT);
        TextAt(y + 206, "Done moves it to archive/. Delete asks first. No network needed.",
                SMALL_FONT);
    } else {
        LabelAt(MARGIN, 14, W - 2 * MARGIN, 44, "How to send", TITLE_FONT);
        int32_t y = 68;
        TextAt(y, "1  On a computer, run:", UI_FONT);
        TextAt(y + 30, "   python send.py <url>", UI_FONT);
        y += 84;
        TextAt(y, "2  It writes one .txt article file.", UI_FONT);
        y += 50;
        TextAt(y, "3  Copy that file into the app inbox:", UI_FONT);
        TextAt(y + 30, "   inbox/", UI_FONT);
        TextAt(y + 58, "   On the SD card:", SMALL_FONT);
        TextAt(y + 82, "   " SD_INBOX_HINT, SMALL_FONT);
        y += 150;
        TextAt(y, "4  Open Read later. Newest is first.", UI_FONT);
        y += 50;
        TextAt(y, "File format: line 1 is the title, then optional", SMALL_FONT);
        TextAt(y + 24, "source: and saved: lines, then the article text.", SMALL_FONT);
        TextAt(y + 60, "Done moves a file to archive/. Delete asks first.", SMALL_FONT);
        TextAt(y + 96, "The queue needs no network on this device.", SMALL_FONT);
    }

    ButtonAt(MARGIN, QueueFooterY(), W - 2 * MARGIN, FOOTER_BTN_H, "Back", OnBack, true);
    Refresh(MOS_REFRESH_FULL);
}

/* ------------------------------------------------------------------ app */

int mos_app_main(int argc, char** argv) {
    if (argc != 1 || argv == NULL || argv[0] == NULL) {
        return 1;
    }
    A = (const struct mos_api*)argv[0];
    if (A->abi_version != MOS_ABI_VERSION || !MOS_HAS_FIELD(A, text_wrap) ||
        (A->caps & (MOS_CAP_UI | MOS_CAP_FONTS)) != (MOS_CAP_UI | MOS_CAP_FONTS)) {
        return 2;
    }
    H = A->host_context;
    ROOT = A->root(H);
    W = A->width;
    HGT = A->height;

    g_screen = SCR_QUEUE;
    g_tab = TAB_UNREAD;
    g_qpage = 0;
    g_index = -1;
    g_widget_count = 0;
    g_canvas = NULL;
    g_meta_label = NULL;

    g_font_title = A->font_load != NULL ? A->font_load(H, NULL, TITLE_FONT) : NULL;
    g_font_body = A->font_load != NULL ? A->font_load(H, NULL, BODY_FONT) : NULL;
    g_font_ui = A->font_load != NULL ? A->font_load(H, NULL, UI_FONT) : NULL;
    g_font_small = A->font_load != NULL ? A->font_load(H, NULL, SMALL_FONT) : NULL;
    g_font_card = A->font_load != NULL ? A->font_load(H, NULL, Tight() ? CARD_FONT_TIGHT : CARD_FONT_WIDE)
                                       : g_font_body;
    if (g_font_card == NULL) {
        g_font_card = g_font_body;
    }

    ShowQueue();
    return 0;
}

void mos_app_pause(void* host) {
    (void)host;
    SavePosition();
}

void mos_app_resume(void* host) {
    (void)host;
}
