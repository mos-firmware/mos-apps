/*
 * Calculator — Mos utility app.
 *
 * Precision-instrument redesign (v0.2.0): a custom canvas draws the readout
 * bezel, header strip and graduated ruler while native labels/buttons layer
 * the live expression, hierarchical result and square keypad on top. Input
 * stays in host widgets so it remains testable; the decimal engine in
 * calc_engine.c is unchanged (no printf, no libc, no floating point).
 *
 * Layout is derived from api->width/api->height: an instrument column plus
 * square keypad in landscape (800x480 / 800x436), and a centred square 4x6
 * keypad under the readout in portrait (684x1216 / 684x1172). If the optional
 * canvas service is unavailable or allocation fails, the app falls back to
 * the same widget layout without decorations.
 */
#include "mos_api.h"
#include "calc_engine.h"

#define KEY_COUNT 24
#define HIST_MAX 12

typedef enum {
    ACT_DIGIT,
    ACT_DOT,
    ACT_OP,
    ACT_PERCENT,
    ACT_NEG,
    ACT_EQ,
    ACT_CLEAR,
    ACT_BACK,
    ACT_MC,
    ACT_MR,
    ACT_MPLUS,
    ACT_MMINUS,
} CalcAction;

typedef struct {
    const char* label;
    CalcAction act;
    char arg;
    bool filled;
} KeyDef;

static const KeyDef k_keys[KEY_COUNT] = {
    {"MC", ACT_MC, 0, false},
    {"MR", ACT_MR, 0, false},
    {"M+", ACT_MPLUS, 0, false},
    {"M-", ACT_MMINUS, 0, false},
    {"C", ACT_CLEAR, 0, false},
    {"DEL", ACT_BACK, 0, false},
    {"%", ACT_PERCENT, 0, false},
    {"/", ACT_OP, '/', true},
    {"7", ACT_DIGIT, '7', false},
    {"8", ACT_DIGIT, '8', false},
    {"9", ACT_DIGIT, '9', false},
    {"*", ACT_OP, '*', true},
    {"4", ACT_DIGIT, '4', false},
    {"5", ACT_DIGIT, '5', false},
    {"6", ACT_DIGIT, '6', false},
    {"-", ACT_OP, '-', true},
    {"1", ACT_DIGIT, '1', false},
    {"2", ACT_DIGIT, '2', false},
    {"3", ACT_DIGIT, '3', false},
    {"+", ACT_OP, '+', true},
    {"+/-", ACT_NEG, 0, false},
    {"0", ACT_DIGIT, '0', false},
    {".", ACT_DOT, 0, false},
    {"=", ACT_EQ, 0, true},
};

/* Keypad order by layout: portrait 4 columns, landscape 6 columns. */
static const uint8_t k_order_portrait[KEY_COUNT] = {
    0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11,
    12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23,
};
static const uint8_t k_order_landscape[KEY_COUNT] = {
    0, 1, 2, 3, 4, 5,    /* MC MR M+ M- C DEL */
    8, 9, 10, 11, 7, 6,  /* 7  8  9  *  /  %  */
    12, 13, 14, 15, 19, 20, /* 4 5 6 - + +/- */
    16, 17, 18, 21, 22, 23, /* 1 2 3 0 . =   */
};

static const struct mos_api* api;

static int32_t s_w;
static int32_t s_h;
static bool s_landscape;

static void* s_canvas;
static bool s_canvas_ok;
static bool s_canvas_dirty;
static int32_t s_panel_x;
static int32_t s_panel_y;
static int32_t s_panel_w;
static int32_t s_panel_h;
static int32_t s_expr_sep_y;

static void* s_topnote;
static void* s_brand;
static void* s_hist_btn;
static void* s_expr;
static void* s_result;
static int32_t s_result_font_limit;
static int32_t s_result_font;
static void* s_mem;
static void* s_keys[KEY_COUNT];

static void* s_hist_title;
static void* s_hist_list;
static void* s_hist_back;
static void* s_hist_clear;
static bool s_hist_open;

static calc_num_t s_cur;
static calc_num_t s_acc;
static char s_op;
static bool s_has_acc;
static bool s_entering;
static bool s_after_eq;
static bool s_error;
static const char* s_err_msg;
static char s_entry[24];
static int32_t s_entry_len;
static char s_last_expr[80];

static calc_num_t s_mem_value;
static bool s_mem_set;

static char s_hist_text[HIST_MAX][72];
static calc_num_t s_hist_num[HIST_MAX];
static int32_t s_hist_count;

/* ---------------------------------------------------------------- helpers */

static int32_t ClampI(int32_t v, int32_t lo, int32_t hi) {
    if (v < lo) {
        return lo;
    }
    if (v > hi) {
        return hi;
    }
    return v;
}

static const char* Tr(const char* en, const char* zh) {
    if (api->language != NULL && api->language[0] == 'z' && api->language[1] == 'h') {
        return zh;
    }
    return en;
}

static int32_t AppLen(const char* s) {
    int32_t n = 0;
    while (s != NULL && s[n] != '\0') {
        ++n;
    }
    return n;
}

static void CopyText(char* out, size_t cap, const char* text) {
    size_t i = 0;
    if (cap == 0) {
        return;
    }
    while (text[i] != '\0' && i + 1 < cap) {
        out[i] = text[i];
        ++i;
    }
    out[i] = '\0';
}

static int32_t Append(char* out, int32_t at, int32_t cap, const char* text) {
    if (out == NULL || text == NULL) {
        return at;
    }
    while (*text != '\0' && at < cap - 1) {
        out[at++] = *text++;
    }
    out[at] = '\0';
    return at;
}

static void Fmt(calc_num_t value, char* out, size_t cap) {
    calc_to_text(value, out, cap);
}

static void StyleLabel(void* widget, int32_t size, bool filled, mos_align_t align) {
    mos_style_t st = {size, align, 0, 0, filled};
    api->set_style(api->host_context, widget, &st);
}

static void StyleButton(void* widget, int32_t size, bool filled) {
    mos_style_t st = {size, MOS_ALIGN_CENTER, 0, 2, filled};
    api->set_style(api->host_context, widget, &st);
}

static void RequestRefresh(uint32_t mode) {
    if (MOS_HAS_FIELD(api, display_refresh) && api->display_refresh != NULL) {
        api->display_refresh(api->host_context, mode);
    }
}

static bool SameText(const char* a, const char* b) {
    while (*a != '\0' && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

/* set_text only when it changes; returns true if the widget was updated. */
static bool SetTextChanged(void* widget, const char* text) {
    const char* old = api->get_text(api->host_context, widget);
    if (old != NULL && SameText(old, text)) {
        return false;
    }
    api->set_text(api->host_context, widget, text);
    return true;
}

static void Show(void* widget, bool visible) {
    if (widget == NULL) {
        return;
    }
    api->set_visible(api->host_context, widget, visible);
}

/* ------------------------------------------------------------ canvas panel */

static bool CanvasAvailable(void) {
    if (api == NULL || (api->caps & MOS_CAP_CANVAS) == 0) {
        return false;
    }
    if (!MOS_HAS_FIELD(api, canvas) || !MOS_HAS_FIELD(api, canvas_commit)) {
        return false;
    }
    if (!MOS_HAS_FIELD(api, canvas_clear) || !MOS_HAS_FIELD(api, canvas_rect) ||
        !MOS_HAS_FIELD(api, canvas_line) || !MOS_HAS_FIELD(api, canvas_pixel)) {
        return false;
    }
    return api->canvas != NULL && api->canvas_clear != NULL && api->canvas_rect != NULL &&
           api->canvas_line != NULL && api->canvas_pixel != NULL &&
           api->canvas_commit != NULL;
}

/* One static instrument-panel composition; redrawn only when dirtied. */
static void CanvasDraw(void) {
    if (!s_canvas_ok || s_canvas == NULL) {
        return;
    }
    void* host = api->host_context;
    void* cv = s_canvas;
    const int32_t pw = s_panel_w;
    const int32_t ph = s_panel_h;

    api->canvas_clear(host, cv, 255);

    /* Double-rule bezel. */
    api->canvas_rect(host, cv, (mos_rect_t){0, 0, pw, ph}, 0, 3, false);
    api->canvas_rect(host, cv, (mos_rect_t){6, 6, pw - 12, ph - 12}, 0, 1, false);

    /* Inverted instrument header strip. */
    api->canvas_rect(host, cv, (mos_rect_t){10, 8, pw - 20, 34}, 0, 1, true);

    /* Divider between expression and result hierarchy. */
    if (s_expr_sep_y > 12 && s_expr_sep_y < ph - 8) {
        api->canvas_line(host, cv, 14, s_expr_sep_y, pw - 14, s_expr_sep_y, 0);
        api->canvas_line(host, cv, 14, s_expr_sep_y + 2, pw - 14, s_expr_sep_y + 2, 0);
    }

    /* Registration fiducials in the lower corners. */
    api->canvas_rect(host, cv, (mos_rect_t){14, ph - 32, 7, 7}, 0, 1, true);
    api->canvas_rect(host, cv, (mos_rect_t){pw - 21, ph - 32, 7, 7}, 0, 1, true);

    /* Graduated scale ruler along the bottom of the panel. */
    const int32_t base = ph - 18;
    if (base > 20) {
        api->canvas_line(host, cv, 16, base, pw - 16, base, 0);
        int32_t tick = 0;
        for (int32_t x = 24; x <= pw - 24; x += 12, ++tick) {
            int32_t len = (tick % 5 == 0) ? 13 : 6;
            api->canvas_line(host, cv, x, base, x, base - len, 0);
            api->canvas_pixel(host, cv, x, base - len - 2, 0);
        }
    }

    api->canvas_commit(host, cv);
}

static void CanvasRedrawIfDirty(void) {
    if (s_canvas_ok && s_canvas != NULL && s_canvas_dirty && !s_hist_open) {
        s_canvas_dirty = false;
        CanvasDraw();
    }
}

/* ----------------------------------------------------------------- state */

static void ResetCalc(void) {
    s_cur = calc_zero();
    s_acc = calc_zero();
    s_op = 0;
    s_has_acc = false;
    s_entering = false;
    s_after_eq = false;
    s_error = false;
    s_err_msg = NULL;
    s_entry[0] = '\0';
    s_entry_len = 0;
    s_last_expr[0] = '\0';
}

static void ResetState(void) {
    ResetCalc();
    s_mem_value = calc_zero();
    s_mem_set = false;
    s_hist_count = 0;
    s_hist_open = false;
    s_canvas = NULL;
    s_canvas_ok = false;
    s_canvas_dirty = false;
    s_topnote = NULL;
    s_brand = NULL;
}

static bool Fail(calc_num_t value) {
    if (value.err == CALC_OK) {
        return false;
    }
    s_error = true;
    s_err_msg = value.err == CALC_ERR_DIVZERO
                    ? Tr("Cannot divide by zero", "不能除以零")
                    : value.err == CALC_ERR_OVERFLOW
                          ? Tr("Number is too large", "数字过大")
                          : Tr("Error", "错误");
    return true;
}

static calc_num_t Compute(calc_num_t a, calc_num_t b, char op) {
    switch (op) {
        case '+':
            return calc_add(a, b);
        case '-':
            return calc_sub(a, b);
        case '*':
            return calc_mul(a, b);
        case '/':
            return calc_div(a, b);
        default:
            return b;
    }
}

static void SetEntryFromText(void) {
    if (!calc_from_text(s_entry, &s_cur)) {
        s_cur = calc_zero();
    }
}

static void SetEntryFromValue(void) {
    Fmt(s_cur, s_entry, sizeof(s_entry));
    s_entry_len = AppLen(s_entry);
}

static int32_t EntryDigits(void) {
    int32_t n = 0;
    for (int32_t i = 0; i < s_entry_len; ++i) {
        if (s_entry[i] >= '0' && s_entry[i] <= '9') {
            ++n;
        }
    }
    return n;
}

static bool EntryHasDot(void) {
    for (int32_t i = 0; i < s_entry_len; ++i) {
        if (s_entry[i] == '.') {
            return true;
        }
    }
    return false;
}

static int32_t EntryDecimals(void) {
    for (int32_t i = 0; i < s_entry_len; ++i) {
        if (s_entry[i] == '.') {
            return s_entry_len - i - 1;
        }
    }
    return 0;
}

/* -------------------------------------------------------------- history */

static void HistPush(calc_num_t a, char op, calc_num_t b, calc_num_t r) {
    char line[72];
    char left[32];
    char right[32];
    char value[32];
    Fmt(a, left, sizeof(left));
    Fmt(b, right, sizeof(right));
    Fmt(r, value, sizeof(value));
    int32_t at = 0;
    line[0] = '\0';
    at = Append(line, at, sizeof(line), left);
    at = Append(line, at, sizeof(line), " ");
    char opText[2] = {op, '\0'};
    at = Append(line, at, sizeof(line), opText);
    at = Append(line, at, sizeof(line), " ");
    at = Append(line, at, sizeof(line), right);
    at = Append(line, at, sizeof(line), " = ");
    (void)Append(line, at, sizeof(line), value);

    for (int32_t i = HIST_MAX - 1; i > 0; --i) {
        CopyText(s_hist_text[i], sizeof(s_hist_text[i]), s_hist_text[i - 1]);
        s_hist_num[i] = s_hist_num[i - 1];
    }
    CopyText(s_hist_text[0], sizeof(s_hist_text[0]), line);
    s_hist_num[0] = r;
    if (s_hist_count < HIST_MAX) {
        ++s_hist_count;
    }
}

static void HistRebuild(void) {
    void* host = api->host_context;
    if (s_hist_list == NULL) {
        return;
    }
    api->clear(host, s_hist_list);
    if (s_hist_count == 0) {
        api->list_row_add(host, s_hist_list, Tr("No calculations yet", "暂无记录"));
        return;
    }
    for (int32_t i = 0; i < s_hist_count; ++i) {
        api->list_row_add(host, s_hist_list, s_hist_text[i]);
    }
}

/* ---------------------------------------------------------------- input */

static void Refresh(void);

static void InputDigit(char c) {
    if (!s_entering) {
        s_entry_len = 0;
        s_entry[0] = '\0';
        s_entering = true;
        s_after_eq = false;
    } else if (s_entry_len == 1 && s_entry[0] == '0') {
        s_entry_len = 0;
        s_entry[0] = '\0';
    } else if (s_entry_len == 2 && s_entry[0] == '-' && s_entry[1] == '0') {
        s_entry_len = 1;
        s_entry[1] = '\0';
    }
    if (EntryDigits() >= 15) {
        return;
    }
    if (s_entry_len + 1 < (int32_t)sizeof(s_entry)) {
        s_entry[s_entry_len++] = c;
        s_entry[s_entry_len] = '\0';
    }
    SetEntryFromText();
}

static void InputDot(void) {
    if (!s_entering) {
        CopyText(s_entry, sizeof(s_entry), "0");
        s_entry_len = 1;
        s_entering = true;
        s_after_eq = false;
    }
    if (EntryHasDot() || EntryDecimals() >= 9 || EntryDigits() >= 15) {
        return;
    }
    if (s_entry_len + 1 < (int32_t)sizeof(s_entry)) {
        s_entry[s_entry_len++] = '.';
        s_entry[s_entry_len] = '\0';
    }
    SetEntryFromText();
}

static void InputBackspace(void) {
    s_after_eq = false;
    if (!s_entering) {
        s_cur = calc_zero();
        return;
    }
    if (s_entry_len > 0) {
        --s_entry_len;
        s_entry[s_entry_len] = '\0';
    }
    if (s_entry_len == 0) {
        s_entering = false;
        s_cur = calc_zero();
    } else {
        SetEntryFromText();
    }
}

static void ApplyOperator(char op) {
    if (s_has_acc && s_op != 0) {
        calc_num_t r = Compute(s_acc, s_cur, s_op);
        if (Fail(r)) {
            return;
        }
        s_acc = r;
    } else {
        s_acc = s_cur;
        s_has_acc = true;
    }
    s_op = op;
    s_entering = false;
    s_after_eq = false;
    s_last_expr[0] = '\0';
}

static void ApplyEquals(void) {
    if (!s_has_acc || s_op == 0) {
        return;
    }
    calc_num_t a = s_acc;
    calc_num_t b = s_cur;
    const char op = s_op;
    calc_num_t r = Compute(a, b, op);
    if (Fail(r)) {
        return;
    }
    HistPush(a, op, b, r);

    /* Freeze the expression line on what was just calculated. */
    char left[32];
    char right[32];
    char value[32];
    Fmt(a, left, sizeof(left));
    Fmt(b, right, sizeof(right));
    Fmt(r, value, sizeof(value));
    int32_t at = 0;
    s_last_expr[0] = '\0';
    at = Append(s_last_expr, at, sizeof(s_last_expr), left);
    at = Append(s_last_expr, at, sizeof(s_last_expr), " ");
    char opText[2] = {op, '\0'};
    at = Append(s_last_expr, at, sizeof(s_last_expr), opText);
    at = Append(s_last_expr, at, sizeof(s_last_expr), " ");
    at = Append(s_last_expr, at, sizeof(s_last_expr), right);
    (void)Append(s_last_expr, at, sizeof(s_last_expr), " =");

    s_cur = r;
    s_acc = calc_zero();
    s_has_acc = false;
    s_op = 0;
    s_entering = false;
    s_after_eq = true;
}

static void ApplyPercent(void) {
    if (s_has_acc && (s_op == '+' || s_op == '-')) {
        /* 200 + 10% => 200 + 20 */
        calc_num_t pct = calc_div(calc_mul(s_acc, s_cur), calc_from_int(100));
        if (Fail(pct)) {
            return;
        }
        s_cur = pct;
    } else {
        s_cur = calc_scale_pow10(s_cur, -2);
    }
    if (s_entering) {
        SetEntryFromValue();
    }
}

static void OnKey(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    int32_t index = (int32_t)(intptr_t)context;
    if (index < 0 || index >= KEY_COUNT) {
        return;
    }
    const KeyDef* key = &k_keys[index];

    if (s_error) {
        if (key->act == ACT_CLEAR || key->act == ACT_BACK) {
            ResetCalc();
            Refresh();
        }
        return;
    }

    switch (key->act) {
        case ACT_DIGIT:
            InputDigit(key->arg);
            break;
        case ACT_DOT:
            InputDot();
            break;
        case ACT_OP:
            ApplyOperator(key->arg);
            break;
        case ACT_PERCENT:
            ApplyPercent();
            break;
        case ACT_NEG:
            s_cur = calc_neg(s_cur);
            if (s_entering) {
                SetEntryFromValue();
            }
            break;
        case ACT_EQ:
            ApplyEquals();
            break;
        case ACT_CLEAR:
            ResetCalc();
            break;
        case ACT_BACK:
            InputBackspace();
            break;
        case ACT_MC:
            s_mem_value = calc_zero();
            s_mem_set = false;
            break;
        case ACT_MR:
            if (s_mem_set) {
                s_cur = s_mem_value;
                s_entering = false;
                s_after_eq = false;
            }
            break;
        case ACT_MPLUS:
            s_mem_value = calc_add(s_mem_value, s_cur);
            s_mem_set = !calc_is_zero(s_mem_value);
            break;
        case ACT_MMINUS:
            s_mem_value = calc_sub(s_mem_value, s_cur);
            s_mem_set = !calc_is_zero(s_mem_value);
            break;
    }
    Refresh();
}

static void OnHistory(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    s_hist_open = true;
    HistRebuild();
    Show(s_canvas, false);
    Show(s_brand, false);
    Show(s_topnote, false);
    Show(s_expr, false);
    Show(s_result, false);
    Show(s_mem, false);
    for (int32_t i = 0; i < KEY_COUNT; ++i) {
        Show(s_keys[i], false);
    }
    Show(s_hist_list, true);
    Show(s_hist_back, true);
    Show(s_hist_clear, true);
    Show(s_hist_title, true);
    api->set_text(api->host_context, s_hist_btn, Tr("Back", "返回"));
    RequestRefresh(MOS_REFRESH_FULL);
}

static void OnHistoryBack(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    s_hist_open = false;
    s_canvas_dirty = true;
    Show(s_hist_list, false);
    Show(s_hist_back, false);
    Show(s_hist_clear, false);
    Show(s_hist_title, false);
    Show(s_canvas, true);
    Show(s_brand, true);
    Show(s_topnote, true);
    Show(s_expr, true);
    Show(s_result, true);
    Show(s_mem, true);
    for (int32_t i = 0; i < KEY_COUNT; ++i) {
        Show(s_keys[i], true);
    }
    api->set_text(api->host_context, s_hist_btn, Tr("History", "历史"));
    Refresh();
    RequestRefresh(MOS_REFRESH_FULL);
}

static void OnHistoryClear(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    s_hist_count = 0;
    HistRebuild();
}

static void OnHistoryRow(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    /* ABI 2.1: list clicks carry a pointer to the row index. */
    int32_t index = 0;
    if (data != NULL) {
        index = *(const int32_t*)data;
    }
    if (index < 0 || index >= s_hist_count) {
        return;
    }
    s_cur = s_hist_num[index];
    s_entering = false;
    s_after_eq = false;
    s_error = false;
    s_err_msg = NULL;
    OnHistoryBack(widget, MOS_EVENT_CLICK, NULL, NULL);
}

static void OnHistButton(void* widget, mos_event_t event, void* data, void* context) {
    if (s_hist_open) {
        OnHistoryBack(widget, event, data, context);
    } else {
        OnHistory(widget, event, data, context);
    }
}

/* --------------------------------------------------------------- drawing */

static void BuildExpression(char* out, size_t cap) {
    out[0] = '\0';
    int32_t at = 0;
    if (s_has_acc) {
        char text[32];
        Fmt(s_acc, text, sizeof(text));
        at = Append(out, at, (int32_t)cap, text);
        at = Append(out, at, (int32_t)cap, " ");
        char opText[2] = {s_op != 0 ? s_op : '?', '\0'};
        at = Append(out, at, (int32_t)cap, opText);
        if (s_entering) {
            at = Append(out, at, (int32_t)cap, " ");
            at = Append(out, at, (int32_t)cap, s_entry);
        }
    } else if (s_entering) {
        at = Append(out, at, (int32_t)cap, s_entry);
    } else if (s_after_eq) {
        at = Append(out, at, (int32_t)cap, s_last_expr);
    }
    (void)at;
}

/* Keep the entire number on one line, using actual host font metrics. */
static bool FitResult(const char* text) {
    if (s_result == NULL) return false;
    int32_t chosen = 14;
    if ((api->caps & MOS_CAP_FONTS) && MOS_HAS_FIELD(api, text_measure) &&
        api->font_load && api->font_free && api->text_measure) {
        const int32_t sizes[] = {s_result_font_limit, 48, 36, 30, 25, 20, 18, 14};
        for (uint32_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
            if (sizes[i] > s_result_font_limit) continue;
            const void* font = api->font_load(api->host_context, NULL, sizes[i]);
            if (font == NULL) continue;
            int32_t width = 0, height = 0;
            api->text_measure(api->host_context, font, text, 0, &width, &height);
            api->font_free(api->host_context, font);
            if (width > 0 && width <= s_panel_w - 36) {
                chosen = sizes[i];
                break;
            }
        }
    }
    if (chosen == s_result_font) return false;
    StyleLabel(s_result, chosen, false, MOS_ALIGN_RIGHT);
    s_result_font = chosen;
    return true;
}

static void Refresh(void) {
    if (!s_hist_open) {
        CanvasRedrawIfDirty();
    }
    char expr[96];
    char result[40];

    if (s_error) {
        CopyText(expr, sizeof(expr), s_err_msg != NULL ? s_err_msg : "Error");
        CopyText(result, sizeof(result), "Error");
    } else {
        BuildExpression(expr, sizeof(expr));
        if (s_entering) {
            CopyText(result, sizeof(result), s_entry);
        } else {
            Fmt(s_cur, result, sizeof(result));
        }
    }
    bool changed = false;
    changed |= SetTextChanged(s_expr, expr);
    changed |= SetTextChanged(s_result, result);
    changed |= FitResult(result);
    changed |= SetTextChanged(s_mem, s_mem_set ? "M" : "");
    if (changed) {
        /* E-ink: one deliberate partial update per completed key press. */
        RequestRefresh(MOS_REFRESH_PARTIAL);
    }
}

/* ---------------------------------------------------------------- layout */

static void BuildUi(void) {
    void* host = api->host_context;
    void* root = api->root(host);
    const int32_t pad = s_landscape ? 14 : ClampI(s_w / 38, 12, 24);
    const int32_t top_h = 40;
    const int32_t top_y = s_landscape ? 14 : pad;

    int32_t panel_h = 0;
    int32_t hist_btn_w = 118;
    int32_t hist_btn_x = 0;
    int32_t hist_btn_y = top_y;
    int32_t topnote_x = pad;
    int32_t topnote_w = 300;
    int32_t key_size = 0;
    int32_t grid_x = 0;
    int32_t grid_y = 0;
    int32_t gap = 10;
    int32_t big_gap = 22;
    int32_t cols = 4;
    int32_t rows = 6;

    if (s_landscape) {
        const int32_t left_w = ClampI(s_w * 34 / 100, 230, 310);
        hist_btn_w = 118;
        hist_btn_x = pad + left_w - hist_btn_w;
        hist_btn_y = top_y;
        topnote_x = pad;
        topnote_w = left_w - hist_btn_w - 8;
        s_panel_x = pad;
        s_panel_y = top_y + top_h + 10;
        s_panel_w = left_w;
        panel_h = s_h - pad - s_panel_y;
        if (panel_h < 180) {
            panel_h = 180;
        }
        s_panel_h = panel_h;

        gap = 8;
        big_gap = 18;
        cols = 6;
        rows = 4;
        const int32_t col_base = pad + left_w + 14;
        const int32_t avail_w = s_w - pad - col_base;
        key_size = (avail_w - gap * (cols - 1)) / cols;
        if (key_size < 32) {
            key_size = 32;
        }
        const int32_t grid_w = cols * key_size + gap * (cols - 1);
        grid_x = col_base + (avail_w - grid_w) / 2;
        if (grid_x < col_base) {
            grid_x = col_base;
        }
        const int32_t grid_h = rows * key_size + big_gap + gap * (rows - 2);
        const int32_t avail_h = s_h - 2 * pad;
        grid_y = pad + (avail_h - grid_h) / 2;
        if (grid_y < pad) {
            grid_y = pad;
        }
    } else {
        hist_btn_w = 132;
        hist_btn_x = s_w - pad - hist_btn_w;
        hist_btn_y = top_y;
        topnote_x = pad;
        topnote_w = s_w - 2 * pad - hist_btn_w - 10;
        s_panel_x = pad;
        s_panel_y = top_y + top_h + 10;
        s_panel_w = s_w - 2 * pad;
        panel_h = ClampI(s_h * 26 / 100, 240, 310);
        s_panel_h = panel_h;

        gap = 10;
        big_gap = 22;
        cols = 4;
        rows = 6;
        const int32_t keypad_base = s_panel_y + s_panel_h + 14;
        int32_t avail_h = s_h - keypad_base - pad;
        if (avail_h < 200) {
            avail_h = 200;
        }
        key_size = (avail_h - big_gap - gap * (rows - 2)) / rows;
        if (key_size < 32) {
            key_size = 32;
        }
        const int32_t grid_w = cols * key_size + gap * (cols - 1);
        const int32_t grid_h = rows * key_size + big_gap + gap * (rows - 2);
        grid_x = (s_w - grid_w) / 2;
        if (grid_x < pad) {
            grid_x = pad;
        }
        grid_y = keypad_base + (avail_h - grid_h) / 2;
        if (grid_y < keypad_base) {
            grid_y = keypad_base;
        }
    }

    /* Panel metrics shared by native text, widgets and the canvas. */
    const int32_t brand_font = ClampI(s_panel_w / 26, 13, 18);
    const int32_t expr_local_y = 50;
    const int32_t expr_local_h = ClampI(s_panel_h / 9, 34, 44);
    const int32_t res_local_y = expr_local_y + expr_local_h + 8;
    const int32_t res_local_h = s_panel_h - 40 - res_local_y;
    int32_t expr_font = ClampI(s_panel_h / 12, 15, 26);
    const int32_t expr_cap = s_panel_w / 13;
    if (expr_cap < expr_font) {
        expr_font = ClampI(expr_cap, 14, 26);
    }
    int32_t res_font = res_local_h * 55 / 100;
    const int32_t res_cap = s_panel_w * 10 / 46;
    if (res_cap < res_font) {
        res_font = res_cap;
    }
    if (res_local_h > 150) {
        res_font = ClampI(res_font, 24, 94);
    } else {
        res_font = ClampI(res_font, 22, 94);
    }
    s_expr_sep_y = expr_local_y + expr_local_h + 4;
    s_result_font_limit = res_font;
    s_result_font = res_font;

    /* Custom canvas sits behind the panel labels. Optional: may be absent. */
    s_canvas_ok = CanvasAvailable();
    s_canvas = NULL;
    if (s_canvas_ok) {
        s_canvas = api->canvas(host, root,
                               (mos_rect_t){s_panel_x, s_panel_y, s_panel_w, s_panel_h},
                               NULL, NULL);
        if (s_canvas == NULL) {
            s_canvas_ok = false;
        }
    }
    s_canvas_dirty = s_canvas_ok;

    s_topnote = api->label(host, root, (mos_rect_t){topnote_x, top_y, topnote_w, top_h},
                           Tr("CALCULATOR", "计算器"));
    if (s_topnote != NULL) {
        StyleLabel(s_topnote, s_landscape ? 16 : 20, false, MOS_ALIGN_LEFT);
    }

    s_hist_btn = api->button(host, root,
                             (mos_rect_t){hist_btn_x, hist_btn_y, hist_btn_w, top_h},
                             Tr("History", "历史"), OnHistButton, NULL);
    if (s_hist_btn != NULL) {
        StyleButton(s_hist_btn, s_landscape ? 16 : 18, false);
    }

    s_brand = api->label(host, root,
                         (mos_rect_t){s_panel_x + 16, s_panel_y + 12, s_panel_w - 32, 26},
                         Tr("STANDARD", "标准计算"));
    if (s_brand != NULL) {
        StyleLabel(s_brand, brand_font, true, MOS_ALIGN_LEFT);
    }

    s_expr = api->label(host, root,
                        (mos_rect_t){s_panel_x + 56, s_panel_y + expr_local_y,
                                     s_panel_w - 68, expr_local_h},
                        "");
    if (s_expr != NULL) {
        StyleLabel(s_expr, expr_font, false, MOS_ALIGN_RIGHT);
    }

    s_result = api->label(host, root,
                          (mos_rect_t){s_panel_x + 14, s_panel_y + res_local_y,
                                       s_panel_w - 28, res_local_h},
                          "0");
    if (s_result != NULL) {
        StyleLabel(s_result, res_font, false, MOS_ALIGN_RIGHT);
    }

    s_mem = api->label(host, root,
                       (mos_rect_t){s_panel_x + 18, s_panel_y + expr_local_y + 1, 30,
                                    expr_local_h - 2},
                       "");
    if (s_mem != NULL) {
        StyleLabel(s_mem, ClampI(expr_font, 16, 24), false, MOS_ALIGN_LEFT);
    }

    const uint8_t* order = s_landscape ? k_order_landscape : k_order_portrait;
    int32_t row_y[6] = {0, 0, 0, 0, 0, 0};
    {
        int32_t y = grid_y;
        for (int32_t r = 0; r < rows; ++r) {
            row_y[r] = y;
            if (r + 1 < rows) {
                y += key_size + (r == 0 ? big_gap : gap);
            }
        }
    }
    for (int32_t i = 0; i < KEY_COUNT; ++i) {
        int32_t key = order[i];
        int32_t col = i % cols;
        int32_t row = i / cols;
        mos_rect_t r = {grid_x + col * (key_size + gap), row_y[row], key_size, key_size};
        s_keys[key] = api->button(host, root, r, k_keys[key].label, OnKey,
                                  (void*)(intptr_t)key);
        if (s_keys[key] != NULL) {
            const int32_t len = AppLen(k_keys[key].label);
            int32_t kf = len >= 3 ? key_size * 32 / 100
                                  : (len == 2 ? key_size * 36 / 100 : key_size * 42 / 100);
            kf = ClampI(kf, 16, 46);
            StyleButton(s_keys[key], kf, k_keys[key].filled);
        }
    }

    /* History screen: same area, hidden until asked for. */
    const int32_t hist_title_y = s_panel_y;
    const int32_t hist_btn_h = 44;
    const int32_t hist_bottom = s_h - pad - hist_btn_h;
    const int32_t hist_list_y = hist_title_y + 44 + 8;
    int32_t hist_list_h = hist_bottom - 8 - hist_list_y;
    if (hist_list_h < 80) {
        hist_list_h = 80;
    }

    s_hist_title = api->label(host, root, (mos_rect_t){pad, hist_title_y, s_w - 2 * pad, 44},
                              Tr("Last results", "最近结果"));
    if (s_hist_title != NULL) {
        StyleLabel(s_hist_title, 28, false, MOS_ALIGN_LEFT);
    }

    s_hist_list = api->list(host, root,
                            (mos_rect_t){pad, hist_list_y, s_w - 2 * pad, hist_list_h},
                            OnHistoryRow, NULL);
    const int32_t hb_w = s_w / 3 < 150 ? s_w / 3 : 150;
    s_hist_back = api->button(host, root, (mos_rect_t){pad, hist_bottom, hb_w, hist_btn_h},
                              Tr("Back", "返回"), OnHistoryBack, NULL);
    if (s_hist_back != NULL) {
        StyleButton(s_hist_back, 20, false);
    }
    s_hist_clear = api->button(host, root,
                               (mos_rect_t){s_w - pad - hb_w, hist_bottom, hb_w, hist_btn_h},
                               Tr("Clear", "清空"), OnHistoryClear, NULL);
    if (s_hist_clear != NULL) {
        StyleButton(s_hist_clear, 20, false);
    }

    Show(s_hist_list, false);
    Show(s_hist_back, false);
    Show(s_hist_clear, false);
    Show(s_hist_title, false);
}

/* ------------------------------------------------------------------ app */

static bool AbiUsable(void) {
    if (api == NULL) {
        return false;
    }
    if (api->abi_version != MOS_ABI_VERSION || api->width <= 0 || api->height <= 0) {
        return false;
    }
    if (!MOS_HAS_FIELD(api, list_row_add) || !MOS_HAS_FIELD(api, set_visible) ||
        !MOS_HAS_FIELD(api, set_style) || !MOS_HAS_FIELD(api, toast)) {
        return false;
    }
    if ((api->caps & MOS_CAP_UI) == 0) {
        return false;
    }
    /* canvas is optional (CanvasAvailable handles it); these widgets are required. */
    if (api->root == NULL || api->label == NULL || api->button == NULL || api->list == NULL ||
        api->clear == NULL || api->set_text == NULL || api->get_text == NULL ||
        api->set_style == NULL || api->set_visible == NULL || api->list_row_add == NULL) {
        return false;
    }
    return true;
}

int mos_app_main(int argc, char** argv) {
    if (argc != 1 || argv == NULL || argv[0] == NULL) {
        return 1;
    }
    api = (const struct mos_api*)argv[0];
    if (!AbiUsable()) {
        return 2;
    }
    ResetState();
    s_w = api->width;
    s_h = api->height;
    s_landscape = s_w > s_h;
    BuildUi();
    Refresh();
    return 0;
}
