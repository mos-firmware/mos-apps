/* Lurk — a finite, text-only reader for public Reddit threads.
 *
 * Independent first-party catalog app (ABI 2). Public JSON read only, no login,
 * no media, no writing back. See README.md.
 */
#include "mos_api.h"
#include "lurk_types.h"
#include "lurk_json.h"
#include "lurk_store.h"
#include "lurk_model.h"

#if !__STDC_HOSTED__
/* RV32 emits memcpy for large structure assignments. App ELFs have no libc. */
void *memcpy(void *dst, const void *src, size_t bytes) {
    unsigned char *to = dst;
    const unsigned char *from = src;
    for (size_t i = 0; i < bytes; ++i) to[i] = from[i];
    return dst;
}
#endif

#define LURK_CONTENT_ROWS 14
#define LURK_BOTTOM_SLOTS 6
#define LURK_ROW_H 60
#define LURK_ROW_STEP 68
#define LURK_BOTTOM_H 56

enum {
    VIEW_FEED = 0,
    VIEW_KEPT,
    VIEW_THREAD,
    VIEW_SETTINGS,
    VIEW_SUB_EDIT,
    VIEW_ADD_SUB,
    VIEW_SOURCE,
    VIEW_CONFIRM_READ,
};

enum {
    ACT_NONE = 0,
    ACT_PAGE_PREV,
    ACT_PAGE_NEXT,
    ACT_FEED_POST,
    ACT_KEPT_POST,
    ACT_BACK,
    ACT_CLOSE,
    ACT_FEED_UPDATE,
    ACT_OPEN_KEPT,
    ACT_OPEN_SETTINGS,
    ACT_THREAD_PREV,
    ACT_THREAD_NEXT,
    ACT_THREAD_UPDATE,
    ACT_THREAD_MARK,
    ACT_SET_MODE,
    ACT_SET_AFTER,
    ACT_SET_AGE,
    ACT_SET_CAP,
    ACT_SET_INTERVAL,
    ACT_OPEN_SOURCE,
    ACT_OPEN_ADD_SUB,
    ACT_OPEN_SUB,
    ACT_SUB_AGE,
    ACT_SUB_CAP,
    ACT_SUB_REMOVE,
    ACT_ADD_CONFIRM,
    ACT_SOURCE_SAVE,
    ACT_SOURCE_RESET,
    ACT_MARK_DELETE,
    ACT_MARK_KEEP,
};

typedef struct {
    int type;
    int arg;
    char id[LURK_ID_LEN];
} LurkAction;

typedef struct {
    int slot;
} LurkSlotRef;

static const struct mos_api *g_api;
static void *g_host;

static void *g_header;
static void *g_status_label;
static void *g_canvas;
static void *g_input;
static void *g_content_buttons[LURK_CONTENT_ROWS];
static void *g_bottom_buttons[LURK_BOTTOM_SLOTS];
static LurkSlotRef g_content_refs[LURK_CONTENT_ROWS];
static LurkSlotRef g_bottom_refs[LURK_BOTTOM_SLOTS];
static LurkAction g_content_actions[LURK_CONTENT_ROWS];
static LurkAction g_bottom_actions[LURK_BOTTOM_SLOTS];

static const void *g_font_body;
static const void *g_font_heading;
static bool g_font_body_owned;
static bool g_font_heading_owned;

static int32_t g_w;
static int32_t g_h;
static int32_t g_content_top;
static int32_t g_content_h;
static int32_t g_bottom_y;
static int32_t g_rows_per_page;

static int g_view;
static bool g_thread_from_kept;
static int g_feed_page;
static int g_kept_page;
static int g_settings_page;
static int g_thread_page;
static int g_thread_scroll;
static int g_selected_sub;
static char g_status[192];
static bool g_keyboard_shown;
static bool g_exiting;

static int32_t lurk_wrap_offsets[LURK_WRAP_LINES_MAX];

static void ui_render(uint32_t refresh_mode);
static void ui_handle_action(const LurkAction *a);
static void ui_open_thread(const char *id, bool from_kept);
static void ui_thread_flush_position(void);

/* ---- small UI helpers ---- */
static void ui_set_visible(void *w, bool v) {
    if (w != NULL && g_api->set_visible != NULL) g_api->set_visible(g_host, w, v);
}
static void ui_set_enabled(void *w, bool e) {
    if (w != NULL && g_api->set_enabled != NULL) g_api->set_enabled(g_host, w, e);
}
static void ui_set_text(void *w, const char *text) {
    if (w != NULL && g_api->set_text != NULL) g_api->set_text(g_host, w, text != NULL ? text : "");
}
static void ui_set_rect(void *w, mos_rect_t r) {
    if (w != NULL && g_api->set_rect != NULL) g_api->set_rect(g_host, w, r);
}
static void ui_set_style(void *w, int32_t font_size, mos_align_t align, bool filled) {
    if (w == NULL || g_api->set_style == NULL) return;
    mos_style_t st;
    st.font_size = font_size;
    st.align = align;
    st.radius = 8;
    st.border = 2;
    st.filled = filled;
    g_api->set_style(g_host, w, &st);
}
static void ui_show_keyboard(bool show) {
    if (g_input == NULL || g_api->show_keyboard == NULL) return;
    if (show == g_keyboard_shown) return;
    g_api->show_keyboard(g_host, g_input, show);
    g_keyboard_shown = show;
}

static const char *ui_input_text(void) {
    if (g_input == NULL || g_api->get_text == NULL) return "";
    const char *t = g_api->get_text(g_host, g_input);
    return t != NULL ? t : "";
}

static void ui_enter_view(int view) {
    if (g_view == VIEW_THREAD || g_view == VIEW_CONFIRM_READ) ui_thread_flush_position();
    ui_show_keyboard(false);
    g_view = view;
    g_status[0] = '\0';
}

static void ui_sanitize_title(char *dst, size_t cap, const char *src) {
    if (cap == 0) return;
    size_t n = 0;
    bool last_space = false;
    for (size_t i = 0; src != NULL && src[i] != '\0' && n + 1 < cap; ++i) {
        char c = src[i];
        if (c == '\n' || c == '\r' || c == '\t' || c == ' ' || c < 0x20) {
            if (last_space) continue;
            c = ' ';
            last_space = true;
        } else {
            last_space = false;
        }
        dst[n++] = c;
    }
    while (n > 0 && dst[n - 1] == ' ') --n;
    dst[n] = '\0';
}

/* Build a one-line row label that fits roughly within the button width. */
static void ui_row_label(char *out, size_t cap, const char *title, const char *suffix) {
    size_t limit = (size_t)((g_w - 96) / 11);
    if (limit < 18) limit = 18;
    char clean[LURK_TITLE_LEN];
    ui_sanitize_title(clean, sizeof(clean), title != NULL ? title : "");
    size_t slen = lr_strlen(suffix != NULL ? suffix : "");
    size_t tmax = limit > slen + 4 ? limit - slen : 4;
    lr_builder_t b;
    lr_b_init(&b, out, cap);
    size_t clen = lr_strlen(clean);
    if (clen > tmax) {
        lr_b_putc_n(&b, clean, tmax - 2);
        lr_b_puts(&b, "..");
    } else {
        lr_b_puts(&b, clean);
    }
    if (suffix != NULL) lr_b_puts(&b, suffix);
}

static void ui_compute_layout(void) {
    g_w = g_api->width > 0 ? g_api->width : 684;
    g_h = g_api->height > 0 ? g_api->height : 1172;
    g_content_top = 72;
    g_bottom_y = g_h - 8 - LURK_BOTTOM_H;
    if (g_bottom_y < g_content_top + 80) g_bottom_y = g_h - LURK_BOTTOM_H;
    g_content_h = g_bottom_y - 8 - g_content_top;
    if (g_content_h < 80) g_content_h = 80;
    int32_t rows = g_content_h / LURK_ROW_STEP;
    if (rows < 1) rows = 1;
    if (rows > LURK_CONTENT_ROWS) rows = LURK_CONTENT_ROWS;
    g_rows_per_page = rows;
}

static void ui_hide_all_content(void) {
    for (int i = 0; i < LURK_CONTENT_ROWS; ++i) {
        ui_set_visible(g_content_buttons[i], false);
        ui_set_enabled(g_content_buttons[i], false);
        g_content_actions[i].type = ACT_NONE;
        g_content_actions[i].arg = 0;
        g_content_actions[i].id[0] = '\0';
    }
    for (int i = 0; i < LURK_BOTTOM_SLOTS; ++i) {
        ui_set_visible(g_bottom_buttons[i], false);
        ui_set_enabled(g_bottom_buttons[i], false);
        g_bottom_actions[i].type = ACT_NONE;
        g_bottom_actions[i].arg = 0;
        g_bottom_actions[i].id[0] = '\0';
    }
    ui_set_visible(g_canvas, false);
    ui_set_visible(g_input, false);
}

static void ui_show_content_at(int slot, int32_t y, const char *text,
                               int action_type, int arg, const char *id) {
    if (slot < 0 || slot >= LURK_CONTENT_ROWS) return;
    void *w = g_content_buttons[slot];
    if (w == NULL) return;
    ui_set_rect(w, (mos_rect_t){12, y, g_w - 24, LURK_ROW_H});
    ui_set_text(w, text);
    ui_set_visible(w, true);
    ui_set_enabled(w, true);
    g_content_actions[slot].type = action_type;
    g_content_actions[slot].arg = arg;
    g_content_actions[slot].id[0] = '\0';
    if (id != NULL) lr_copy(g_content_actions[slot].id, sizeof(g_content_actions[slot].id), id);
}
static void ui_show_content(int slot, const char *text, int action_type, int arg, const char *id) {
    int32_t y = g_content_top + slot * LURK_ROW_STEP;
    ui_show_content_at(slot, y, text, action_type, arg, id);
}

static void ui_show_bottom(int n, const char *const *labels, const int *types, const bool *enabled) {
    if (n <= 0) return;
    if (n > LURK_BOTTOM_SLOTS) n = LURK_BOTTOM_SLOTS;
    int32_t avail = g_w - 24 - (n - 1) * 8;
    int32_t bw = avail / n;
    if (bw < 40) bw = 40;
    for (int i = 0; i < n; ++i) {
        void *w = g_bottom_buttons[i];
        if (w == NULL) continue;
        int32_t x = 12 + i * (bw + 8);
        ui_set_rect(w, (mos_rect_t){x, g_bottom_y, bw, LURK_BOTTOM_H});
        ui_set_text(w, labels[i]);
        ui_set_visible(w, true);
        bool en = enabled != NULL ? enabled[i] : true;
        ui_set_enabled(w, en);
        g_bottom_actions[i].type = en ? types[i] : ACT_NONE;
        g_bottom_actions[i].arg = 0;
        g_bottom_actions[i].id[0] = '\0';
    }
}

static void ui_show_input(const char *initial_if_null) {
    if (g_input == NULL) return;
    ui_set_rect(g_input, (mos_rect_t){12, g_content_top, g_w - 24, 56});
    if (initial_if_null != NULL) ui_set_text(g_input, initial_if_null);
    ui_set_visible(g_input, true);
    ui_set_enabled(g_input, true);
    if (g_api->focus != NULL) g_api->focus(g_host, g_input);
    ui_show_keyboard(true);
}

static void ui_set_header_status(const char *header, const char *status) {
    ui_set_text(g_header, header);
    ui_set_text(g_status_label, status != NULL ? status : "");
}

/* ---- canvas drawing helpers ---- */
static void ui_canvas_line(const void *font, int32_t x, int32_t y, const char *text) {
    if (g_canvas == NULL || g_api->canvas_text == NULL) return;
    if (text == NULL || text[0] == '\0') return;
    g_api->canvas_text(g_host, g_canvas, font, x, y, text, 0);
}

static void ui_canvas_clear(void) {
    if (g_canvas != NULL && g_api->canvas_clear != NULL) g_api->canvas_clear(g_host, g_canvas, 255);
}

static void ui_canvas_commit(void) {
    if (g_canvas != NULL && g_api->canvas_commit != NULL) g_api->canvas_commit(g_host, g_canvas);
}

/* Draw text wrapped inside a clip range (used for the short error view). */
static int32_t ui_draw_wrapped(const char *text, const void *font, int32_t x, int32_t y,
                               int32_t width, int32_t line_h, int32_t min_y, int32_t max_y) {
    if (text == NULL || text[0] == '\0' || y >= max_y) return y;
    int32_t lines = 0;
    if (g_api->text_wrap != NULL && width > 0) {
        lurk_wrap_offsets[0] = 0;
        lines = g_api->text_wrap(g_host, font, text, width, lurk_wrap_offsets, LURK_WRAP_LINES_MAX);
    }
    if (lines <= 0) {
        lurk_wrap_offsets[0] = 0;
        lines = 1;
    }
    size_t len = lr_strlen(text);
    for (int32_t i = 0; i < lines && y < max_y; ++i) {
        size_t start = (i == 0) ? 0 : (size_t)lurk_wrap_offsets[i];
        if (start > len) start = len;
        size_t end = (i + 1 < lines) ? (size_t)lurk_wrap_offsets[i + 1] : len;
        if (end > len || end <= start) end = len;
        while (end > start && (text[end - 1] == '\n' || text[end - 1] == '\r')) --end;
        if (end - start < LURK_DRAW_LINE_MAX) {
            char line[LURK_DRAW_LINE_MAX];
            lr_copy_n(line, sizeof(line), text + start, end - start);
            if (y + line_h > min_y) ui_canvas_line(font, x, y - min_y, line);
        }
        y += line_h;
    }
    return y;
}

/* ---- thread layout walker ---- */
typedef void (*LurkLineFn)(void *ctx, const char *text, const void *font, int32_t x,
                           int32_t y, int32_t line_h, int comment_index, bool comment_meta);

typedef struct {
    const lurk_thread_t *th;
    int64_t now;
    LurkLineFn fn;
    void *fnctx;
    int32_t width;
    int32_t y;
} LurkWalk;

static void lurk_walk_block(LurkWalk *w, const char *text, const void *font, int32_t indent,
                            int32_t line_h, int32_t gap, int comment_index, bool meta) {
    w->y += gap;
    if (text == NULL || text[0] == '\0') return;
    int32_t avail = w->width - 24 - indent;
    if (avail < 80) avail = 80;
    int32_t lines = 0;
    if (g_api->text_wrap != NULL) {
        lurk_wrap_offsets[0] = 0;
        lines = g_api->text_wrap(g_host, font, text, avail, lurk_wrap_offsets, LURK_WRAP_LINES_MAX);
    }
    if (lines <= 0) {
        lurk_wrap_offsets[0] = 0;
        lines = 1;
    }
    size_t len = lr_strlen(text);
    for (int32_t i = 0; i < lines; ++i) {
        size_t start = (i == 0) ? 0 : (size_t)lurk_wrap_offsets[i];
        if (start > len) start = len;
        size_t end = (i + 1 < lines) ? (size_t)lurk_wrap_offsets[i + 1] : len;
        if (end > len || end <= start) end = len;
        while (end > start && (text[end - 1] == '\n' || text[end - 1] == '\r')) --end;
        char line[LURK_DRAW_LINE_MAX];
        lr_copy_n(line, sizeof(line), text + start, end - start);
        /* Pages keep every glyph row whole; Scroll retains continuous offsets.
         * Leave the canvas's four-pixel top inset inside the page budget. */
        if (g_state.reading_mode == 0 && g_content_h >= line_h + 4) {
            int32_t in_page = w->y % g_content_h;
            if (in_page + line_h + 4 > g_content_h) {
                w->y += g_content_h - in_page;
            }
        }
        if (w->fn != NULL) {
            w->fn(w->fnctx, line, font, 12 + indent, w->y, line_h, comment_index,
                  meta && i == 0);
        }
        w->y += line_h;
    }
}

static void lurk_walk_thread(const lurk_thread_t *th, int32_t width, int64_t now,
                             LurkLineFn fn, void *fnctx, int32_t *total_h) {
    LurkWalk w;
    w.th = th;
    w.now = now;
    w.fn = fn;
    w.fnctx = fnctx;
    w.width = width;
    w.y = 0;
    if (th == NULL) {
        if (total_h != NULL) *total_h = 0;
        return;
    }
    const void *body_font = g_font_body;
    const void *head_font = g_font_heading;
    char meta[240];
    lr_builder_t b;
    char ago[24];
    char age_str[24];

    /* title */
    const char *title = th->post.title[0] != '\0' ? th->post.title : "(untitled)";
    lurk_walk_block(&w, title, head_font, 0, 30, 0, -1, false);

    /* metadata line */
    lr_b_init(&b, meta, sizeof(meta));
    lr_b_puts(&b, "r/");
    lr_b_puts(&b, th->post.subreddit);
    lr_b_puts(&b, " | u/");
    lr_b_puts(&b, th->post.author[0] != '\0' ? th->post.author : "unknown");
    lr_b_puts(&b, " | ");
    if (th->post.created_utc > 0) {
        int64_t d = now - th->post.created_utc;
        if (d < 0) d = 0;
        lr_format_age(age_str, sizeof(age_str), d);
        lr_b_puts(&b, age_str);
        lr_b_puts(&b, " ago");
    } else {
        lr_b_puts(&b, "age unknown");
    }
    lr_b_puts(&b, " | ");
    lr_b_int(&b, th->post.score);
    lr_b_puts(&b, " pts | ");
    lr_b_int(&b, th->post.num_comments);
    lr_b_puts(&b, " comments");
    lurk_walk_block(&w, meta, body_font, 0, 24, 4, -1, false);

    /* snapshot status line */
    lr_b_init(&b, meta, sizeof(meta));
    lr_b_puts(&b, "Snapshot ");
    lr_format_ago(ago, sizeof(ago), now, th->updated_utc);
    lr_b_puts(&b, ago);
    lr_b_puts(&b, " | ");
    if (g_state.reading_mode == 0) {
        lr_b_puts(&b, "Pages");
    } else {
        lr_b_puts(&b, "Scroll");
    }
    lr_b_puts(&b, " | explicit Update refreshes");
    lurk_walk_block(&w, meta, body_font, 0, 24, 0, -1, false);

    /* post body */
    if (th->post.body[0] != '\0') {
        lurk_walk_block(&w, th->post.body, body_font, 0, 24, 10, -1, false);
    } else {
        w.y += 10;
    }

    /* comments in API order */
    for (int32_t i = 0; i < th->comment_count && i < LURK_MAX_COMMENTS; ++i) {
        const lurk_comment_t *c = &th->comments[i];
        int32_t indent = (int32_t)c->depth;
        if (indent > LURK_VISUAL_DEPTH) indent = LURK_VISUAL_DEPTH;
        if (indent < 1) indent = 1;
        indent = (indent - 1) * 16;
        lr_b_init(&b, meta, sizeof(meta));
        lr_b_puts(&b, "u/");
        lr_b_puts(&b, c->author[0] != '\0' ? c->author : "unknown");
        lr_b_puts(&b, " | ");
        if (c->created_utc > 0) {
            int64_t d = now - c->created_utc;
            if (d < 0) d = 0;
            lr_format_age(age_str, sizeof(age_str), d);
            lr_b_puts(&b, age_str);
            lr_b_puts(&b, " ago");
        } else {
            lr_b_puts(&b, "age unknown");
        }
        lr_b_puts(&b, " | ");
        lr_b_int(&b, c->score);
        lr_b_puts(&b, " pts");
        if (c->flags & LURK_COMMENT_NEW) lr_b_puts(&b, " | NEW");
        lurk_walk_block(&w, meta, body_font, indent, 24, 12, i, true);
        if (c->body[0] != '\0') {
            lurk_walk_block(&w, c->body, body_font, indent, 24, 0, i, false);
        }
    }

    /* truncation note */
    if (th->trunc_flags != 0) {
        lr_b_init(&b, meta, sizeof(meta));
        lr_b_puts(&b, "Note: comments truncated");
        if (th->trunc_flags & LURK_TRUNC_COUNT) lr_b_puts(&b, " at 200");
        if (th->trunc_flags & LURK_TRUNC_DEPTH) lr_b_puts(&b, " / depth 8");
        if (th->trunc_flags & LURK_TRUNC_MORE) lr_b_puts(&b, " / more not expanded");
        lurk_walk_block(&w, meta, body_font, 0, 24, 14, -1, false);
    }
    if (total_h != NULL) *total_h = w.y;
}

typedef struct {
    const lurk_thread_t *th;
    int32_t view_top;
    int32_t view_h;
    int32_t total_h;
    int32_t page;
    int32_t page_count;
} LurkDrawCtx;

static void lurk_draw_line_cb(void *vctx, const char *text, const void *font, int32_t x,
                              int32_t y, int32_t line_h, int comment_index, bool comment_meta) {
    (void)comment_index; (void)comment_meta;
    LurkDrawCtx *c = (LurkDrawCtx *)vctx;
    if (y + line_h <= c->view_top || y >= c->view_top + c->view_h) return;
    int32_t yy = y - c->view_top + 4;
    ui_canvas_line(font, x, yy, text);
}

typedef struct {
    const lurk_thread_t *th;
    int32_t view_top;
    bool found;
    char id[LURK_ID_LEN];
} LurkAnchorCtx;

static void lurk_anchor_cb(void *vctx, const char *text, const void *font, int32_t x,
                           int32_t y, int32_t line_h, int comment_index, bool comment_meta) {
    (void)text; (void)font; (void)x; (void)comment_meta;
    LurkAnchorCtx *c = (LurkAnchorCtx *)vctx;
    if (c->found || comment_index < 0) return;
    if (y + line_h <= c->view_top) return;
    if (comment_index < c->th->comment_count) {
        lr_copy(c->id, sizeof(c->id), c->th->comments[comment_index].id);
        c->found = true;
    }
}

typedef struct {
    const lurk_thread_t *th;
    const char *want_id;
    int32_t found_y;
    bool found;
} LurkFindCtx;

static void lurk_find_cb(void *vctx, const char *text, const void *font, int32_t x,
                         int32_t y, int32_t line_h, int comment_index, bool comment_meta) {
    (void)text; (void)font; (void)x; (void)line_h;
    LurkFindCtx *c = (LurkFindCtx *)vctx;
    if (c->found || !comment_meta || comment_index < 0 ||
        comment_index >= c->th->comment_count) return;
    if (lr_streq(c->th->comments[comment_index].id, c->want_id)) {
        c->found_y = y;
        c->found = true;
    }
}

static int32_t ui_thread_total_height(void) {
    if (!g_thread_loaded) return 0;
    int32_t total = 0;
    lurk_walk_thread(&g_thread, g_w, lurk_now(), NULL, NULL, &total);
    return total;
}
static int32_t ui_thread_page_count(int32_t total) {
    if (total <= 0) return 1;
    int32_t pages = (total + g_content_h - 1) / g_content_h;
    if (pages < 1) pages = 1;
    return pages;
}
static int32_t ui_thread_view_top(int32_t total) {
    if (g_state.reading_mode == 0) {
        int32_t pages = ui_thread_page_count(total);
        if (g_thread_page < 0) g_thread_page = 0;
        if (g_thread_page >= pages) g_thread_page = pages - 1;
        return g_thread_page * g_content_h;
    }
    int32_t max_off = total > g_content_h ? total - g_content_h + 8 : 0;
    if (max_off < 0) max_off = 0;
    if (g_thread_scroll < 0) g_thread_scroll = 0;
    if (g_thread_scroll > max_off) g_thread_scroll = max_off;
    return g_thread_scroll;
}

static void ui_thread_current_anchor(char *out, size_t cap) {
    if (out == NULL || cap == 0) return;
    out[0] = '\0';
    if (!g_thread_loaded) return;
    int32_t total = ui_thread_total_height();
    int32_t top = ui_thread_view_top(total);
    LurkAnchorCtx ac;
    ac.th = &g_thread;
    ac.view_top = top;
    ac.found = false;
    ac.id[0] = '\0';
    lurk_walk_thread(&g_thread, g_w, lurk_now(), lurk_anchor_cb, &ac, NULL);
    if (ac.found) lr_copy(out, cap, ac.id);
}

static void ui_thread_store_position(void) {
    if (!g_thread_loaded || !lr_valid_id(g_thread.post.id)) return;
    char anchor[LURK_ID_LEN];
    ui_thread_current_anchor(anchor, sizeof(anchor));
    lurk_model_set_position(g_thread.post.id, anchor, g_thread_page, g_thread_scroll);
}

static void ui_thread_flush_position(void) {
    if (g_view != VIEW_THREAD && g_view != VIEW_CONFIRM_READ) return;
    if (!g_thread_loaded || !lr_valid_id(g_thread.post.id)) return;
    ui_thread_store_position();
    lurk_model_save_state();
}

static void ui_apply_saved_position(const char *id) {
    int32_t page = 0, offset = 0;
    lurk_model_get_position(id, NULL, 0, &page, &offset);
    if (g_state.reading_mode == 0) {
        g_thread_page = page;
        g_thread_scroll = 0;
    } else {
        g_thread_scroll = offset;
        g_thread_page = 0;
    }
}

/* ---- render views ---- */
static void ui_render_feed(void) {
    int64_t now = lurk_now();
    static int indices[LURK_MAX_FEED_POSTS];
    int n = lurk_visible_feed(&g_state, &g_feed, now, indices, LURK_MAX_FEED_POSTS);
    int pages = n > 0 ? (n + g_rows_per_page - 1) / g_rows_per_page : 1;
    if (g_feed_page < 0) g_feed_page = 0;
    if (g_feed_page >= pages) g_feed_page = pages - 1;
    ui_set_header_status("Lurk", "");
    if (g_status[0] != '\0' && !lr_streq(g_status, "Ready")) {
        ui_set_text(g_status_label, g_status);
    } else if (g_state.sub_count == 0) {
        ui_set_text(g_status_label, "Add subreddits in Settings");
    } else if (n == 0) {
        ui_set_text(g_status_label, "No unread posts - tap Update");
    } else {
        char ago[24];
        lr_format_ago(ago, sizeof(ago), now, g_feed.updated_utc);
        lr_builder_t b;
        char tmp[160];
        lr_b_init(&b, tmp, sizeof(tmp));
        lr_b_int(&b, n);
        lr_b_puts(&b, " unread | ");
        lr_b_int(&b, g_state.kept_count);
        lr_b_puts(&b, " kept | feed ");
        lr_b_puts(&b, ago);
        ui_set_text(g_status_label, tmp);
    }
    int start = g_feed_page * g_rows_per_page;
    for (int r = 0; r < g_rows_per_page; ++r) {
        int pos = start + r;
        if (pos >= n) break;
        const lurk_feed_post_t *p = &g_feed.posts[indices[pos]];
        char ago[24], suffix[96], label[200];
        lr_format_ago(ago, sizeof(ago), now, p->created_utc);
        lr_builder_t b;
        lr_b_init(&b, suffix, sizeof(suffix));
        lr_b_puts(&b, " - r/");
        lr_b_puts(&b, p->subreddit);
        lr_b_puts(&b, " ");
        lr_b_puts(&b, ago);
        lr_b_puts(&b, " ");
        lr_b_int(&b, p->score);
        lr_b_puts(&b, "p ");
        lr_b_int(&b, p->num_comments);
        lr_b_puts(&b, "c");
        ui_row_label(label, sizeof(label), p->title, suffix);
        ui_show_content(r, label, ACT_FEED_POST, 0, p->id);
    }
    static const char *labels[6] = {"Prev", "Next", "Update", "Kept", "Settings", "Close"};
    int types[6] = {ACT_PAGE_PREV, ACT_PAGE_NEXT, ACT_FEED_UPDATE, ACT_OPEN_KEPT, ACT_OPEN_SETTINGS, ACT_CLOSE};
    bool en[6] = {g_feed_page > 0, g_feed_page + 1 < pages, true, true, true, true};
    ui_show_bottom(6, labels, types, en);
}

static void ui_render_kept(void) {
    static int order[LURK_MAX_KEPT];
    int n = g_state.kept_count;
    if (n > LURK_MAX_KEPT) n = LURK_MAX_KEPT;
    for (int i = 0; i < n; ++i) order[i] = i;
    for (int i = 1; i < n; ++i) {
        int cur = order[i];
        int j = i - 1;
        while (j >= 0 && g_state.kept[order[j]].updated_utc < g_state.kept[cur].updated_utc) {
            order[j + 1] = order[j];
            --j;
        }
        order[j + 1] = cur;
    }
    int pages = n > 0 ? (n + g_rows_per_page - 1) / g_rows_per_page : 1;
    if (g_kept_page < 0) g_kept_page = 0;
    if (g_kept_page >= pages) g_kept_page = pages - 1;
    ui_set_header_status("Kept", "");
    if (g_status[0] != '\0' && !lr_streq(g_status, "Ready")) {
        ui_set_text(g_status_label, g_status);
    } else if (n == 0) {
        ui_set_text(g_status_label, "No kept threads");
    } else {
        lr_builder_t b;
        char tmp[64];
        lr_b_init(&b, tmp, sizeof(tmp));
        lr_b_int(&b, n);
        lr_b_puts(&b, n == 1 ? " kept thread" : " kept threads");
        ui_set_text(g_status_label, tmp);
    }
    int start = g_kept_page * g_rows_per_page;
    for (int r = 0; r < g_rows_per_page; ++r) {
        int pos = start + r;
        if (pos >= n) break;
        const lurk_kept_t *k = &g_state.kept[order[pos]];
        char suffix[96], label[200];
        lr_builder_t b;
        lr_b_init(&b, suffix, sizeof(suffix));
        lr_b_puts(&b, " - r/");
        lr_b_puts(&b, k->subreddit);
        lr_b_puts(&b, " (kept)");
        ui_row_label(label, sizeof(label), k->title, suffix);
        ui_show_content(r, label, ACT_KEPT_POST, 0, k->id);
    }
    static const char *labels[5] = {"Prev", "Next", "Back", "Settings", "Close"};
    int types[5] = {ACT_PAGE_PREV, ACT_PAGE_NEXT, ACT_BACK, ACT_OPEN_SETTINGS, ACT_CLOSE};
    bool en[5] = {g_kept_page > 0, g_kept_page + 1 < pages, true, true, true};
    ui_show_bottom(5, labels, types, en);
}

static void ui_render_thread(void) {
    char header[128];
    lr_builder_t hb;
    lr_b_init(&hb, header, sizeof(header));
    lr_b_puts(&hb, "Thread");
    if (g_thread.post.subreddit[0] != '\0') {
        lr_b_puts(&hb, ": r/");
        lr_b_puts(&hb, g_thread.post.subreddit);
    }
    ui_set_header_status(header, g_status);
    ui_set_visible(g_canvas, true);
    ui_canvas_clear();
    int32_t total = 0;
    int32_t pages = 1;
    int32_t top = 0;
    if (g_thread_loaded) {
        total = ui_thread_total_height();
        pages = ui_thread_page_count(total);
        top = ui_thread_view_top(total);
        int32_t page_num = g_thread_page + 1;
        if (page_num > pages) page_num = pages;
        int32_t scroll_pct = 0;
        if (total > g_content_h) {
            int32_t denom = total - g_content_h + 8;
            int32_t pct = denom > 0 ? (top * 100) / denom : 0;
            if (pct < 0) pct = 0;
            if (pct > 100) pct = 100;
            scroll_pct = pct;
        }
        char statusbuf[192];
        lr_builder_t sb;
        lr_b_init(&sb, statusbuf, sizeof(statusbuf));
        if (g_status[0] != '\0') {
            lr_b_puts(&sb, g_status);
            lr_b_puts(&sb, " | ");
        }
        if (g_state.reading_mode == 0) {
            lr_b_puts(&sb, "Page ");
            lr_b_int(&sb, page_num);
            lr_b_puts(&sb, " of ");
            lr_b_int(&sb, pages);
        } else {
            lr_b_puts(&sb, "Scroll ");
            lr_b_int(&sb, scroll_pct);
            lr_b_puts(&sb, "% (finite)");
        }
        ui_set_text(g_status_label, statusbuf);
        LurkDrawCtx dc;
        dc.th = &g_thread;
        dc.view_top = top;
        dc.view_h = g_content_h;
        dc.total_h = total;
        dc.page = g_thread_page;
        dc.page_count = pages;
        lurk_walk_thread(&g_thread, g_w, lurk_now(), lurk_draw_line_cb, &dc, NULL);
        /* Append/update page indicator in the snapshot line is already drawn; keep finite page bound. */
        if (total > 0 && top > total) top = 0;
    } else {
        /* Error / offline view with the post stub metadata. */
        const char *title = g_thread.post.title[0] != '\0' ? g_thread.post.title : "(post)";
        int32_t y = 8;
        y = ui_draw_wrapped(title, g_font_heading, 12, y, g_w - 24, 30, 4, g_content_h);
        char meta[200];
        lr_builder_t mb;
        lr_b_init(&mb, meta, sizeof(meta));
        if (g_thread.post.subreddit[0] != '\0') {
            lr_b_puts(&mb, "r/");
            lr_b_puts(&mb, g_thread.post.subreddit);
            lr_b_puts(&mb, " | ");
        }
        lr_b_puts(&mb, "Not cached - tap Update to fetch");
        y = ui_draw_wrapped(meta, g_font_body, 12, y + 6, g_w - 24, 24, 4, g_content_h);
        if (g_status[0] != '\0') {
            y = ui_draw_wrapped(g_status, g_font_body, 12, y + 14, g_w - 24, 24, 4, g_content_h);
        }
    }
    ui_canvas_commit();
    bool prev_en = false, next_en = false;
    if (g_thread_loaded) {
        if (g_state.reading_mode == 0) {
            prev_en = g_thread_page > 0;
            next_en = g_thread_page + 1 < pages;
        } else {
            int32_t max_off = total > g_content_h ? total - g_content_h + 8 : 0;
            prev_en = g_thread_scroll > 0;
            next_en = g_thread_scroll < max_off;
        }
    }
    static const char *labels_pages[5] = {"Back", "Prev", "Next", "Update", "Mark read"};
    static const char *labels_scroll[5] = {"Back", "Up", "Down", "Update", "Mark read"};
    const char *const *labels = g_state.reading_mode == 0 ? labels_pages : labels_scroll;
    int types[5] = {ACT_BACK, ACT_THREAD_PREV, ACT_THREAD_NEXT, ACT_THREAD_UPDATE, ACT_THREAD_MARK};
    bool en[5] = {true, prev_en, next_en, true, g_thread_loaded};
    ui_show_bottom(5, labels, types, en);
}

static void ui_source_display(char *out, size_t cap) {
    const char *s = g_state.source;
    if (lr_startswith(s, "https://")) s += 8;
    size_t n = 0;
    while (*s != '\0' && *s != '/' && n + 1 < cap) out[n++] = *s++;
    out[n] = '\0';
}

static void ui_render_settings(void) {
    int sub_n = g_state.sub_count;
    int total_rows = 7 + sub_n;
    int pages = (total_rows + g_rows_per_page - 1) / g_rows_per_page;
    if (pages < 1) pages = 1;
    if (g_settings_page < 0) g_settings_page = 0;
    if (g_settings_page >= pages) g_settings_page = pages - 1;
    ui_set_header_status("Settings", "");
    ui_set_text(g_status_label, g_status[0] != '\0' && !lr_streq(g_status, "Ready")
                                   ? g_status : "Tap a row to change");
    int start = g_settings_page * g_rows_per_page;
    char fmt[170];
    for (int r = 0; r < g_rows_per_page; ++r) {
        int row = start + r;
        if (row >= total_rows) break;
        if (row == 0) {
            lr_copy(fmt, sizeof(fmt), g_state.reading_mode == 0 ? "Reading mode: Pages" : "Reading mode: Scroll");
            ui_show_content(r, fmt, ACT_SET_MODE, 0, NULL);
        } else if (row == 1) {
            lr_copy(fmt, sizeof(fmt), g_state.after_read_default == 0
                                           ? "After read default: Delete and move on"
                                           : "After read default: Keep following");
            ui_show_content(r, fmt, ACT_SET_AFTER, 0, NULL);
        } else if (row == 2) {
            char win[24];
            lr_format_window(win, sizeof(win), g_state.default_age);
            lr_builder_t b;
            lr_b_init(&b, fmt, sizeof(fmt));
            lr_b_puts(&b, "Default age window: ");
            lr_b_puts(&b, win);
            ui_show_content(r, fmt, ACT_SET_AGE, 0, NULL);
        } else if (row == 3) {
            lr_builder_t b;
            lr_b_init(&b, fmt, sizeof(fmt));
            lr_b_puts(&b, "Default post cap: ");
            lr_b_int(&b, g_state.default_cap);
            ui_show_content(r, fmt, ACT_SET_CAP, 0, NULL);
        } else if (row == 4) {
            char iv[24];
            lr_format_interval(iv, sizeof(iv), g_state.feed_interval);
            lr_builder_t b;
            lr_b_init(&b, fmt, sizeof(fmt));
            lr_b_puts(&b, "Feed refresh on open: ");
            lr_b_puts(&b, iv);
            ui_show_content(r, fmt, ACT_SET_INTERVAL, 0, NULL);
        } else if (row == 5) {
            char host[80];
            ui_source_display(host, sizeof(host));
            lr_builder_t b;
            lr_b_init(&b, fmt, sizeof(fmt));
            lr_b_puts(&b, "JSON source: ");
            lr_b_puts(&b, host);
            ui_show_content(r, fmt, ACT_OPEN_SOURCE, 0, NULL);
        } else if (row == 6) {
            ui_show_content(r, "Add subreddit", ACT_OPEN_ADD_SUB, 0, NULL);
        } else {
            int si = row - 7;
            if (si >= sub_n) break;
            const lurk_sub_t *sub = &g_state.subs[si];
            char age_buf[24];
            lr_format_window(age_buf, sizeof(age_buf), sub->age_override != 0 ? sub->age_override : 0);
            lr_builder_t b;
            lr_b_init(&b, fmt, sizeof(fmt));
            lr_b_puts(&b, "r/");
            lr_b_puts(&b, sub->name);
            lr_b_puts(&b, "  [");
            if (sub->age_override == 0) {
                char gw[24];
                lr_format_window(gw, sizeof(gw), g_state.default_age);
                lr_b_puts(&b, "default ");
                lr_b_puts(&b, gw);
            } else {
                lr_b_puts(&b, age_buf);
            }
            lr_b_puts(&b, ", ");
            if (sub->cap_override == 0) {
                lr_b_puts(&b, "default ");
                lr_b_int(&b, g_state.default_cap);
            } else {
                lr_b_int(&b, sub->cap_override);
            }
            lr_b_puts(&b, "]");
            ui_show_content(r, fmt, ACT_OPEN_SUB, si, NULL);
        }
    }
    static const char *labels[4] = {"Prev", "Next", "Back", "Close"};
    int types[4] = {ACT_PAGE_PREV, ACT_PAGE_NEXT, ACT_BACK, ACT_CLOSE};
    bool en[4] = {g_settings_page > 0, g_settings_page + 1 < pages, true, true};
    ui_show_bottom(4, labels, types, en);
}

static void ui_render_sub_edit(void) {
    if (g_selected_sub < 0 || g_selected_sub >= g_state.sub_count) {
        ui_enter_view(VIEW_SETTINGS);
        return;
    }
    const lurk_sub_t *sub = &g_state.subs[g_selected_sub];
    char header[80];
    lr_builder_t hb;
    lr_b_init(&hb, header, sizeof(header));
    lr_b_puts(&hb, "r/");
    lr_b_puts(&hb, sub->name);
    ui_set_header_status(header, g_status[0] != '\0' ? g_status : "Changes save immediately");
    char fmt[160], gw[24];
    lr_builder_t b;
    lr_b_init(&b, fmt, sizeof(fmt));
    lr_b_puts(&b, "Age window: ");
    if (sub->age_override == 0) {
        lr_format_window(gw, sizeof(gw), g_state.default_age);
        lr_b_puts(&b, "default (");
        lr_b_puts(&b, gw);
        lr_b_puts(&b, ")");
    } else {
        lr_format_window(gw, sizeof(gw), sub->age_override);
        lr_b_puts(&b, gw);
    }
    ui_show_content(0, fmt, ACT_SUB_AGE, g_selected_sub, NULL);
    lr_b_init(&b, fmt, sizeof(fmt));
    lr_b_puts(&b, "Post cap: ");
    if (sub->cap_override == 0) {
        lr_b_puts(&b, "default (");
        lr_b_int(&b, g_state.default_cap);
        lr_b_puts(&b, ")");
    } else {
        lr_b_int(&b, sub->cap_override);
    }
    ui_show_content(1, fmt, ACT_SUB_CAP, g_selected_sub, NULL);
    lr_b_init(&b, fmt, sizeof(fmt));
    lr_b_puts(&b, "Remove r/");
    lr_b_puts(&b, sub->name);
    ui_show_content(2, fmt, ACT_SUB_REMOVE, g_selected_sub, NULL);
    static const char *labels[2] = {"Back", "Close"};
    int types[2] = {ACT_BACK, ACT_CLOSE};
    bool en[2] = {true, true};
    ui_show_bottom(2, labels, types, en);
}

static void ui_render_add_sub(void) {
    ui_set_header_status("Add subreddit", g_status);
    ui_show_input(NULL);
    ui_show_content_at(0, g_content_top + LURK_ROW_STEP, "Add subreddit", ACT_ADD_CONFIRM, 0, NULL);
    static const char *labels[2] = {"Back", "Close"};
    int types[2] = {ACT_BACK, ACT_CLOSE};
    bool en[2] = {true, true};
    ui_show_bottom(2, labels, types, en);
}

static void ui_render_source(void) {
    ui_set_header_status("JSON source", g_status);
    ui_show_input(NULL);
    ui_show_content_at(0, g_content_top + LURK_ROW_STEP, "Save URL", ACT_SOURCE_SAVE, 0, NULL);
    ui_show_content_at(1, g_content_top + 2 * LURK_ROW_STEP, "Reset to reddit.com", ACT_SOURCE_RESET, 0, NULL);
    static const char *labels[2] = {"Back", "Close"};
    int types[2] = {ACT_BACK, ACT_CLOSE};
    bool en[2] = {true, true};
    ui_show_bottom(2, labels, types, en);
}

static void ui_render_confirm(void) {
    ui_set_header_status("Mark read", "");
    char tbuf[200];
    ui_sanitize_title(tbuf, sizeof(tbuf), g_thread.post.title);
    ui_set_text(g_status_label, g_status[0] != '\0' ? g_status : (tbuf[0] != '\0' ? tbuf : "What should happen?"));
    if (g_state.after_read_default == 0) {
        ui_show_content(0, "Delete and move on (default)", ACT_MARK_DELETE, 0, NULL);
        ui_show_content(1, "Keep following", ACT_MARK_KEEP, 0, NULL);
    } else {
        ui_show_content(0, "Delete and move on", ACT_MARK_DELETE, 0, NULL);
        ui_show_content(1, "Keep following (default)", ACT_MARK_KEEP, 0, NULL);
    }
    static const char *labels[2] = {"Back", "Close"};
    int types[2] = {ACT_BACK, ACT_CLOSE};
    bool en[2] = {true, true};
    ui_show_bottom(2, labels, types, en);
}

static void ui_render(uint32_t refresh_mode) {
    if (g_exiting) return;
    ui_hide_all_content();
    switch (g_view) {
        case VIEW_FEED: ui_render_feed(); break;
        case VIEW_KEPT: ui_render_kept(); break;
        case VIEW_THREAD: ui_render_thread(); break;
        case VIEW_SETTINGS: ui_render_settings(); break;
        case VIEW_SUB_EDIT: ui_render_sub_edit(); break;
        case VIEW_ADD_SUB: ui_render_add_sub(); break;
        case VIEW_SOURCE: ui_render_source(); break;
        case VIEW_CONFIRM_READ: ui_render_confirm(); break;
        default: ui_render_feed(); break;
    }
    if (g_view != VIEW_ADD_SUB && g_view != VIEW_SOURCE) ui_show_keyboard(false);
    if (MOS_HAS_FIELD(g_api, display_refresh) && g_api->display_refresh != NULL) {
        g_api->display_refresh(g_host, refresh_mode);
    }
}

/* ---- shutdown ---- */
static void ui_shutdown(int32_t code) {
    if (g_exiting) return;
    g_exiting = true;
    ui_show_keyboard(false);
    if (g_api->font_free != NULL && g_font_heading_owned && g_font_heading != NULL) {
        g_api->font_free(g_host, g_font_heading);
    }
    if (g_api->font_free != NULL && g_font_body_owned && g_font_body != NULL) {
        g_api->font_free(g_host, g_font_body);
    }
    g_font_body = NULL;
    g_font_heading = NULL;
    g_font_body_owned = false;
    g_font_heading_owned = false;
    if (g_api->exit != NULL) g_api->exit(g_host, code);
}

/* ---- actions ---- */
static void ui_go_feed(void) {
    ui_enter_view(VIEW_FEED);
    ui_render(MOS_REFRESH_FULL);
}
static void ui_go_kept(void) {
    ui_enter_view(VIEW_KEPT);
    ui_render(MOS_REFRESH_FULL);
}
static void ui_go_settings(void) {
    ui_enter_view(VIEW_SETTINGS);
    ui_render(MOS_REFRESH_FULL);
}

static void ui_open_thread(const char *id, bool from_kept) {
    if (!lr_valid_id(id)) return;
    char msg[128];
    msg[0] = '\0';
    bool ok = lurk_model_open_thread(id, msg, sizeof(msg));
    g_view = VIEW_THREAD;
    g_thread_from_kept = from_kept;
    g_thread_page = 0;
    g_thread_scroll = 0;
    lr_copy(g_status, sizeof(g_status), msg);
    if (ok) ui_apply_saved_position(id);
    ui_show_keyboard(false);
    ui_render(MOS_REFRESH_FULL);
}

static void ui_back(void) {
    if (g_view == VIEW_THREAD) {
        ui_thread_flush_position();
        int dest = g_thread_from_kept ? VIEW_KEPT : VIEW_FEED;
        ui_enter_view(dest);
        ui_render(MOS_REFRESH_FULL);
    } else if (g_view == VIEW_CONFIRM_READ) {
        g_view = VIEW_THREAD;
        g_status[0] = '\0';
        ui_render(MOS_REFRESH_FULL);
    } else if (g_view == VIEW_KEPT || g_view == VIEW_SETTINGS) {
        ui_go_feed();
    } else if (g_view == VIEW_SUB_EDIT || g_view == VIEW_ADD_SUB || g_view == VIEW_SOURCE) {
        ui_go_settings();
    } else {
        ui_shutdown(0);
    }
}

static void ui_thread_turn(int dir) {
    if (!g_thread_loaded) return;
    int32_t total = ui_thread_total_height();
    if (g_state.reading_mode == 0) {
        int32_t pages = ui_thread_page_count(total);
        int32_t next = g_thread_page + dir;
        if (next < 0) next = 0;
        if (next >= pages) next = pages - 1;
        if (next != g_thread_page) {
            g_thread_page = next;
            ui_thread_store_position();
            g_status[0] = '\0';
            ui_render(MOS_REFRESH_PARTIAL);
        }
    } else {
        int32_t max_off = total > g_content_h ? total - g_content_h + 8 : 0;
        int32_t step = g_content_h > 80 ? g_content_h - 32 : g_content_h;
        int32_t next = g_thread_scroll + dir * step;
        if (next < 0) next = 0;
        if (next > max_off) next = max_off;
        if (next != g_thread_scroll) {
            g_thread_scroll = next;
            ui_thread_store_position();
            g_status[0] = '\0';
            ui_render(MOS_REFRESH_PARTIAL);
        }
    }
}

static void ui_thread_update(void) {
    if (!lr_valid_id(g_thread.post.id)) return;
    char anchor[LURK_ID_LEN];
    if (g_thread_loaded) {
        ui_thread_current_anchor(anchor, sizeof(anchor));
    } else {
        anchor[0] = '\0';
    }
    char msg[160];
    msg[0] = '\0';
    bool ok = lurk_model_update_thread(msg, sizeof(msg));
    lr_copy(g_status, sizeof(g_status), msg);
    if (ok && g_thread_loaded) {
        if (anchor[0] != '\0') {
            LurkFindCtx fc;
            fc.th = &g_thread;
            fc.want_id = anchor;
            fc.found_y = 0;
            fc.found = false;
            lurk_walk_thread(&g_thread, g_w, lurk_now(), lurk_find_cb, &fc, NULL);
            if (fc.found) {
                if (g_state.reading_mode == 0) {
                    g_thread_page = fc.found_y / g_content_h;
                    g_thread_scroll = 0;
                } else {
                    g_thread_scroll = fc.found_y > 8 ? fc.found_y - 8 : 0;
                    g_thread_page = 0;
                }
            }
        }
        ui_thread_store_position();
        lurk_model_save_state();
        ui_render(MOS_REFRESH_FULL);
    } else {
        ui_render(MOS_REFRESH_PARTIAL);
    }
}

static void ui_do_mark_read(bool keep) {
    char msg[160];
    msg[0] = '\0';
    bool from_kept = g_thread_from_kept;
    const char *id = g_thread.post.id;
    if (!lr_valid_id(id)) return;
    lurk_model_mark_read(id, keep, msg, sizeof(msg));
    lr_copy(g_status, sizeof(g_status), msg);
    if (!keep) ui_thread_flush_position(); /* position was already removed if saved */
    g_view = from_kept ? VIEW_KEPT : VIEW_FEED;
    ui_show_keyboard(false);
    ui_render(MOS_REFRESH_FULL);
}

static void ui_handle_action(const LurkAction *a) {
    if (a == NULL || a->type == ACT_NONE) return;
    char msg[160];
    msg[0] = '\0';
    switch (a->type) {
        case ACT_PAGE_PREV:
        case ACT_PAGE_NEXT: {
            int dir = a->type == ACT_PAGE_NEXT ? 1 : -1;
            if (g_view == VIEW_FEED) {
                g_feed_page += dir;
                if (g_feed_page < 0) g_feed_page = 0;
                ui_render(MOS_REFRESH_PARTIAL);
            } else if (g_view == VIEW_KEPT) {
                g_kept_page += dir;
                if (g_kept_page < 0) g_kept_page = 0;
                ui_render(MOS_REFRESH_PARTIAL);
            } else if (g_view == VIEW_SETTINGS) {
                g_settings_page += dir;
                if (g_settings_page < 0) g_settings_page = 0;
                ui_render(MOS_REFRESH_PARTIAL);
            }
            break;
        }
        case ACT_FEED_POST:
            ui_open_thread(a->id, false);
            break;
        case ACT_KEPT_POST:
            ui_open_thread(a->id, true);
            break;
        case ACT_OPEN_KEPT:
            ui_go_kept();
            break;
        case ACT_OPEN_SETTINGS:
            ui_go_settings();
            break;
        case ACT_BACK:
            ui_back();
            break;
        case ACT_CLOSE:
            ui_thread_flush_position();
            if (g_storage_ok && !lurk_model_save_state()) {
                if (g_api->toast != NULL) g_api->toast(g_host, "State save failed");
            }
            ui_shutdown(0);
            break;
        case ACT_FEED_UPDATE:
            lurk_refresh_feed(msg, sizeof(msg));
            lr_copy(g_status, sizeof(g_status), msg);
            g_feed_page = 0;
            ui_render(MOS_REFRESH_FULL);
            break;
        case ACT_THREAD_PREV:
            ui_thread_turn(-1);
            break;
        case ACT_THREAD_NEXT:
            ui_thread_turn(1);
            break;
        case ACT_THREAD_UPDATE:
            ui_thread_update();
            break;
        case ACT_THREAD_MARK:
            if (g_thread_loaded) {
                g_view = VIEW_CONFIRM_READ;
                g_status[0] = '\0';
                ui_show_keyboard(false);
                ui_render(MOS_REFRESH_FULL);
            }
            break;
        case ACT_MARK_DELETE:
            ui_do_mark_read(false);
            break;
        case ACT_MARK_KEEP:
            ui_do_mark_read(true);
            break;
        case ACT_SET_MODE:
            lurk_model_cycle_mode();
            g_status[0] = '\0';
            ui_render(MOS_REFRESH_FULL);
            break;
        case ACT_SET_AFTER:
            lurk_model_cycle_after();
            g_status[0] = '\0';
            ui_render(MOS_REFRESH_FULL);
            break;
        case ACT_SET_AGE:
            lurk_model_cycle_default_age();
            g_status[0] = '\0';
            ui_render(MOS_REFRESH_FULL);
            break;
        case ACT_SET_CAP:
            lurk_model_cycle_default_cap();
            g_status[0] = '\0';
            ui_render(MOS_REFRESH_FULL);
            break;
        case ACT_SET_INTERVAL:
            lurk_model_cycle_interval();
            g_status[0] = '\0';
            ui_render(MOS_REFRESH_FULL);
            break;
        case ACT_OPEN_SOURCE:
            ui_enter_view(VIEW_SOURCE);
            if (g_input != NULL) ui_set_text(g_input, g_state.source);
            ui_render(MOS_REFRESH_FULL);
            break;
        case ACT_OPEN_ADD_SUB:
            ui_enter_view(VIEW_ADD_SUB);
            if (g_input != NULL) ui_set_text(g_input, "");
            ui_render(MOS_REFRESH_FULL);
            break;
        case ACT_OPEN_SUB:
            g_selected_sub = a->arg;
            ui_enter_view(VIEW_SUB_EDIT);
            ui_render(MOS_REFRESH_FULL);
            break;
        case ACT_SUB_AGE:
            lurk_model_cycle_sub_age(a->arg);
            g_status[0] = '\0';
            ui_render(MOS_REFRESH_FULL);
            break;
        case ACT_SUB_CAP:
            lurk_model_cycle_sub_cap(a->arg);
            g_status[0] = '\0';
            ui_render(MOS_REFRESH_FULL);
            break;
        case ACT_SUB_REMOVE:
            lurk_model_remove_sub(a->arg);
            lr_copy(g_status, sizeof(g_status), "Subreddit removed");
            ui_enter_view(VIEW_SETTINGS);
            lr_copy(g_status, sizeof(g_status), "Subreddit removed");
            ui_render(MOS_REFRESH_FULL);
            break;
        case ACT_ADD_CONFIRM: {
            const char *text = ui_input_text();
            lurk_model_add_sub(text, msg, sizeof(msg));
            lr_copy(g_status, sizeof(g_status), msg);
            if (lr_startswith(msg, "Added ")) {
                ui_enter_view(VIEW_SETTINGS);
                lr_copy(g_status, sizeof(g_status), msg);
                ui_render(MOS_REFRESH_FULL);
            } else {
                ui_render(MOS_REFRESH_PARTIAL);
            }
            break;
        }
        case ACT_SOURCE_SAVE: {
            const char *text = ui_input_text();
            lurk_model_set_source(text, msg, sizeof(msg));
            lr_copy(g_status, sizeof(g_status), msg);
            if (lr_startswith(msg, "JSON source saved") || lr_startswith(msg, "JSON source set (session")) {
                ui_enter_view(VIEW_SETTINGS);
                lr_copy(g_status, sizeof(g_status), msg);
                ui_render(MOS_REFRESH_FULL);
            } else {
                ui_render(MOS_REFRESH_PARTIAL);
            }
            break;
        }
        case ACT_SOURCE_RESET:
            lurk_model_set_source("", msg, sizeof(msg));
            lr_copy(g_status, sizeof(g_status), msg);
            if (lr_startswith(msg, "JSON source saved") || lr_startswith(msg, "JSON source set (session")) {
                ui_enter_view(VIEW_SETTINGS);
                lr_copy(g_status, sizeof(g_status), msg);
                ui_render(MOS_REFRESH_FULL);
            } else {
                if (g_input != NULL) ui_set_text(g_input, "https://www.reddit.com");
                ui_render(MOS_REFRESH_PARTIAL);
            }
            break;
        default:
            break;
    }
}

static void ui_on_content_click(void *widget, mos_event_t event, void *data, void *context) {
    (void)widget; (void)data;
    if (event != MOS_EVENT_CLICK || context == NULL) return;
    LurkSlotRef *ref = (LurkSlotRef *)context;
    int slot = ref->slot;
    if (slot < 0 || slot >= LURK_CONTENT_ROWS) return;
    LurkAction a = g_content_actions[slot];
    ui_handle_action(&a);
}

static void ui_on_bottom_click(void *widget, mos_event_t event, void *data, void *context) {
    (void)widget; (void)data;
    if (event != MOS_EVENT_CLICK || context == NULL) return;
    LurkSlotRef *ref = (LurkSlotRef *)context;
    int slot = ref->slot;
    if (slot < 0 || slot >= LURK_BOTTOM_SLOTS) return;
    LurkAction a = g_bottom_actions[slot];
    ui_handle_action(&a);
}

static void ui_on_input_event(void *widget, mos_event_t event, void *data, void *context) {
    (void)widget; (void)data; (void)context;
    if (event != MOS_EVENT_SUBMIT) return;
    LurkAction a;
    lr_zero(&a, sizeof(a));
    if (g_view == VIEW_ADD_SUB) a.type = ACT_ADD_CONFIRM;
    else if (g_view == VIEW_SOURCE) a.type = ACT_SOURCE_SAVE;
    ui_handle_action(&a);
}

static void ui_create_widgets(void) {
    ui_compute_layout();
    void *root = g_api->root != NULL ? g_api->root(g_host) : NULL;
    g_header = g_api->label(g_host, root, (mos_rect_t){16, 8, g_w - 32, 32}, "");
    ui_set_style(g_header, 28, MOS_ALIGN_LEFT, false);
    g_status_label = g_api->label(g_host, root, (mos_rect_t){16, 42, g_w - 32, 26}, "");
    ui_set_style(g_status_label, 16, MOS_ALIGN_LEFT, false);
    g_canvas = g_api->canvas(g_host, root,
                             (mos_rect_t){0, g_content_top, g_w, g_content_h}, NULL, NULL);
    for (int i = 0; i < LURK_CONTENT_ROWS; ++i) {
        g_content_refs[i].slot = i;
        g_content_buttons[i] = g_api->button(g_host, root, (mos_rect_t){12, g_content_top, g_w - 24, LURK_ROW_H},
                                             "", ui_on_content_click, &g_content_refs[i]);
        ui_set_style(g_content_buttons[i], 18, MOS_ALIGN_LEFT, false);
    }
    if (g_api->text_area != NULL) {
        g_input = g_api->text_area(g_host, root, (mos_rect_t){12, g_content_top, g_w - 24, 56},
                                   "", LURK_SOURCE_LEN, ui_on_input_event, NULL);
        ui_set_style(g_input, 18, MOS_ALIGN_LEFT, false);
    }
    for (int i = 0; i < LURK_BOTTOM_SLOTS; ++i) {
        g_bottom_refs[i].slot = i;
        g_bottom_buttons[i] = g_api->button(g_host, root,
                                            (mos_rect_t){12, g_bottom_y, 100, LURK_BOTTOM_H},
                                            "", ui_on_bottom_click, &g_bottom_refs[i]);
        ui_set_style(g_bottom_buttons[i], 18, MOS_ALIGN_CENTER, false);
    }
}

static void ui_load_fonts(void) {
    g_font_body = NULL;
    g_font_heading = NULL;
    g_font_body_owned = false;
    g_font_heading_owned = false;
    if (g_api->font_load == NULL || (g_api->caps & MOS_CAP_FONTS) == 0) return;
    g_font_body = g_api->font_load(g_host, NULL, 18);
    g_font_heading = g_api->font_load(g_host, NULL, 22);
    if (g_api->font_free != NULL) {
        if (g_font_body != NULL) g_font_body_owned = true;
        if (g_font_heading != NULL && g_font_heading != g_font_body) g_font_heading_owned = true;
    }
}

void mos_app_pause(void *host) {
    (void)host;
    if (g_exiting) return;
    if (g_view == VIEW_THREAD || g_view == VIEW_CONFIRM_READ) ui_thread_flush_position();
    if (g_storage_ok) lurk_model_save_state();
}

void mos_app_resume(void *host) {
    (void)host;
    if (g_exiting || g_api == NULL) return;
    ui_render(MOS_REFRESH_FULL);
}

int mos_app_main(int argc, char **argv) {
    if (argc != 1 || argv == NULL || argv[0] == NULL) return 1;
    const struct mos_api *api = (const struct mos_api *)argv[0];
    if (api->abi_version != 2) return 2;
    if ((api->caps & (MOS_CAP_UI | MOS_CAP_FONTS | MOS_CAP_CANVAS)) !=
        (MOS_CAP_UI | MOS_CAP_FONTS | MOS_CAP_CANVAS)) return 3;
    if (api->root == NULL || api->label == NULL || api->button == NULL ||
        api->canvas == NULL || api->set_text == NULL || api->set_visible == NULL ||
        api->set_rect == NULL) return 3;
    g_api = api;
    g_host = api->host_context;
    g_view = VIEW_FEED;
    g_thread_from_kept = false;
    g_feed_page = 0;
    g_kept_page = 0;
    g_settings_page = 0;
    g_thread_page = 0;
    g_thread_scroll = 0;
    g_selected_sub = 0;
    g_status[0] = '\0';
    g_keyboard_shown = false;
    g_exiting = false;
    g_header = NULL;
    g_status_label = NULL;
    g_canvas = NULL;
    g_input = NULL;
    for (int i = 0; i < LURK_CONTENT_ROWS; ++i) g_content_buttons[i] = NULL;
    for (int i = 0; i < LURK_BOTTOM_SLOTS; ++i) g_bottom_buttons[i] = NULL;

    lurk_model_init(api);
    if (g_boot_msg[0] != '\0' && !lr_streq(g_boot_msg, "Ready")) {
        lr_copy(g_status, sizeof(g_status), g_boot_msg);
    }
    ui_load_fonts();
    ui_create_widgets();
    ui_render(MOS_REFRESH_FULL);
    return 0;
}
