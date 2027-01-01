/*
 * Converter — Measurement bench.
 *
 * Length, mass, temperature, data size and time. A vertical category rail, a
 * large source/target readout, bench presets and a ruled table of every unit
 * in the current category. The value comes from the editable readout or the
 * -/+ steppers; units cycle through the From/To controls and Swap exchanges
 * the two units. The last category and both units per category are saved in
 * settings, so the app reopens where it was left. Conversion is decimal
 * integer arithmetic (dec.c) — no printf, no floating point.
 */
#include "mos_api.h"
#include "dec.h"
#include "units.h"

enum {
    CONV_PRESET_COUNT = 3,
};

typedef struct {
    int32_t from;
    int32_t to;
    const char* value;
} conv_preset_t;

/* Bench presets per category: common conversions worth one tap. */
static const conv_preset_t k_presets[CONV_CATEGORY_COUNT][CONV_PRESET_COUNT] = {
    /* Length: m, km, cm, mm, in, ft, yd, mi */
    {{0, 5, "1"}, {1, 7, "1"}, {4, 2, "1"}},
    /* Mass: g, kg, mg, lb, oz, t */
    {{1, 3, "1"}, {3, 0, "1"}, {4, 0, "1"}},
    /* Temperature: C, F, K */
    {{0, 1, "0"}, {0, 1, "100"}, {1, 0, "98.6"}},
    /* Data: B, KB, MB, GB, KiB, MiB, GiB */
    {{3, 5, "1"}, {5, 4, "1"}, {4, 0, "1"}},
    /* Time: s, min, h, day, week */
    {{2, 1, "1"}, {3, 2, "1"}, {4, 3, "1"}},
};

static const struct mos_api* api;

static int32_t s_w;
static int32_t s_h;
static int32_t s_cat_font = 20;

static int32_t s_cat;
static int32_t s_from[CONV_CATEGORY_COUNT];
static int32_t s_to[CONV_CATEGORY_COUNT];
static dec_t s_value;
static bool s_value_ok;
static bool s_syncing;

/* Readout geometry kept for the dynamic result font. */
static int32_t s_result_w = 200;
static int32_t s_result_base_font = 40;

static void* s_title;
static void* s_cat_btn[CONV_CATEGORY_COUNT];
static void* s_minus;
static void* s_value_box;
static void* s_plus;
static void* s_from_btn;
static void* s_swap_btn;
static void* s_to_btn;
static void* s_result;
static void* s_result_unit;
static void* s_preset_btn[CONV_PRESET_COUNT];
static void* s_table;
static void* s_table_caption;

/* ---------------------------------------------------------------- helpers */

static const char* Tr(const char* en, const char* zh) {
    if (api->language != NULL && api->language[0] == 'z' && api->language[1] == 'h') {
        return zh;
    }
    return en;
}

static int32_t Append(char* out, int32_t at, int32_t cap, const char* text) {
    while (text != NULL && *text != '\0' && at < cap - 1) {
        out[at++] = *text++;
    }
    out[at] = '\0';
    return at;
}

static int32_t ParseInt(const char* text, int32_t fallback) {
    int32_t value = 0;
    bool any = false;
    bool negative = false;
    if (text == NULL) {
        return fallback;
    }
    if (*text == '-') {
        negative = true;
        ++text;
    }
    while (*text >= '0' && *text <= '9') {
        any = true;
        value = value * 10 + (*text - '0');
        ++text;
    }
    if (!any) {
        return fallback;
    }
    return negative ? -value : value;
}

static void IntToText(int32_t value, char* out, size_t cap) {
    char digits[12];
    int32_t n = 0;
    int32_t v = value;
    if (v < 0) {
        v = -v;
    }
    do {
        digits[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v > 0 && n < (int32_t)sizeof(digits));
    size_t at = 0;
    if (value < 0 && cap > 1) {
        out[at++] = '-';
    }
    while (n > 0 && at + 1 < cap) {
        out[at++] = digits[--n];
    }
    out[at] = '\0';
}

static int32_t ClampInt(int32_t value, int32_t low, int32_t high) {
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

static void FormatValue(dec_t value, char* out, size_t cap) {
    dec_to_text(value, out, cap);
}

/* A filled label is a 1-bit rule: no canvas needed, works on a bare UI host. */
static void Rule(void* root, int32_t x, int32_t y, int32_t w, int32_t h) {
    void* host = api->host_context;
    void* line = api->label(host, root, (mos_rect_t){x, y, w, h}, "");
    if (line == NULL) {
        return;
    }
    mos_style_t style = {0, MOS_ALIGN_LEFT, 0, 0, true};
    api->set_style(host, line, &style);
}

/* Conservative width fit for a numeric readout (no font metrics needed). */
static int32_t FitFont(const char* text, int32_t width, int32_t max_font, int32_t min_font) {
    int32_t chars = 0;
    while (text != NULL && text[chars] != '\0') {
        ++chars;
    }
    if (chars <= 0) {
        return max_font;
    }
    int32_t fit = (width * 10) / (chars * 6);
    if (fit > max_font) {
        fit = max_font;
    }
    if (fit < min_font) {
        fit = min_font;
    }
    return fit;
}

static void PresetLabel(int32_t category, int32_t index, char* out, size_t cap) {
    out[0] = '\0';
    if (category < 0 || category >= CONV_CATEGORY_COUNT || index < 0 ||
        index >= CONV_PRESET_COUNT) {
        return;
    }
    const conv_preset_t* preset = &k_presets[category][index];
    const conv_unit_t* from = conv_unit(category, preset->from);
    const conv_unit_t* to = conv_unit(category, preset->to);
    int32_t at = 0;
    at = Append(out, at, (int32_t)cap, preset->value);
    at = Append(out, at, (int32_t)cap, " ");
    at = Append(out, at, (int32_t)cap, from != NULL ? from->name : "?");
    at = Append(out, at, (int32_t)cap, " > ");
    (void)Append(out, at, (int32_t)cap, to != NULL ? to->name : "?");
}

/* -------------------------------------------------------------- settings */

static void SetKey(int32_t category, bool from, int32_t unit) {
    char key[32];
    int32_t at = 0;
    at = Append(key, at, sizeof(key), "converter.");
    at = Append(key, at, sizeof(key), from ? "from." : "to.");
    char index[4];
    IntToText(category, index, sizeof(index));
    (void)Append(key, at, sizeof(key), index);
    char value[4];
    IntToText(unit, value, sizeof(value));
    api->setting_set(api->host_context, key, value);
}

static void SaveCategory(void) {
    char value[4];
    IntToText(s_cat, value, sizeof(value));
    api->setting_set(api->host_context, "converter.category", value);
}

static void LoadSettings(void) {
    static const int32_t k_default_from[CONV_CATEGORY_COUNT] = {0, 1, 0, 2, 1};
    static const int32_t k_default_to[CONV_CATEGORY_COUNT] = {1, 3, 1, 6, 2};
    char buffer[24];
    for (int32_t i = 0; i < CONV_CATEGORY_COUNT; ++i) {
        s_from[i] = k_default_from[i];
        s_to[i] = k_default_to[i];
        char key[32];
        int32_t at = 0;
        at = Append(key, at, sizeof(key), "converter.from.");
        char index[4];
        IntToText(i, index, sizeof(index));
        (void)Append(key, at, sizeof(key), index);
        int32_t count = conv_unit_count(i);
        if (api->setting_get(api->host_context, key, buffer, sizeof(buffer))) {
            s_from[i] = ClampInt(ParseInt(buffer, s_from[i]), 0, count - 1);
        }
        at = 0;
        at = Append(key, at, sizeof(key), "converter.to.");
        (void)Append(key, at, sizeof(key), index);
        if (api->setting_get(api->host_context, key, buffer, sizeof(buffer))) {
            s_to[i] = ClampInt(ParseInt(buffer, s_to[i]), 0, count - 1);
        }
    }
    s_cat = 0;
    if (api->setting_get(api->host_context, "converter.category", buffer, sizeof(buffer))) {
        s_cat = ClampInt(ParseInt(buffer, 0), 0, CONV_CATEGORY_COUNT - 1);
    }
}

/* ---------------------------------------------------------------- update */

static void RebuildTable(void) {
    if (s_table == NULL) {
        return;
    }
    void* host = api->host_context;
    api->clear(host, s_table);
    const conv_category_t* cat = &conv_categories()[s_cat];
    for (int32_t i = 0; i < cat->count; ++i) {
        char line[64];
        char value[32];
        dec_t converted = conv_convert(s_cat, s_from[s_cat], i, s_value);
        FormatValue(converted, value, sizeof(value));
        int32_t at = 0;
        at = Append(line, at, sizeof(line), cat->units[i].name);
        at = Append(line, at, sizeof(line), "   ");
        (void)Append(line, at, sizeof(line), s_value_ok ? value : "?");
        api->list_row_add(host, s_table, line);
    }
}

static void Refresh(void) {
    void* host = api->host_context;
    const conv_unit_t* from = conv_unit(s_cat, s_from[s_cat]);
    const conv_unit_t* to = conv_unit(s_cat, s_to[s_cat]);

    /* Category rail: the active category is inverted. */
    for (int32_t i = 0; i < CONV_CATEGORY_COUNT; ++i) {
        mos_style_t style = {s_cat_font, MOS_ALIGN_CENTER, 2, 1, i == s_cat};
        api->set_style(host, s_cat_btn[i], &style);
        api->set_text(host, s_cat_btn[i],
                      (api->language != NULL && api->language[0] == 'z')
                          ? conv_categories()[i].nameZh
                          : conv_categories()[i].name);
    }

    /* Preset row follows the current category. */
    for (int32_t i = 0; i < CONV_PRESET_COUNT; ++i) {
        char label[64];
        PresetLabel(s_cat, i, label, sizeof(label));
        api->set_text(host, s_preset_btn[i], label);
    }

    char text[80];
    int32_t at = 0;
    text[0] = '\0';
    at = Append(text, at, sizeof(text), Tr("From: ", "从: "));
    (void)Append(text, at, sizeof(text), from != NULL ? from->name : "");
    api->set_text(host, s_from_btn, text);

    at = 0;
    text[0] = '\0';
    at = Append(text, at, sizeof(text), Tr("To: ", "到: "));
    (void)Append(text, at, sizeof(text), to != NULL ? to->name : "");
    api->set_text(host, s_to_btn, text);

    if (s_value_ok) {
        dec_t converted = conv_convert(s_cat, s_from[s_cat], s_to[s_cat], s_value);
        char result[40];
        FormatValue(converted, result, sizeof(result));
        api->set_text(host, s_result, result);
        int32_t font = FitFont(result, s_result_w, s_result_base_font, 20);
        mos_style_t style = {font, MOS_ALIGN_RIGHT, 0, 0, false};
        api->set_style(host, s_result, &style);
    } else {
        api->set_text(host, s_result, "-");
        mos_style_t style = {s_result_base_font, MOS_ALIGN_RIGHT, 0, 0, false};
        api->set_style(host, s_result, &style);
    }
    api->set_text(host, s_result_unit, to != NULL ? to->name : "");
    RebuildTable();
    if (MOS_HAS_FIELD(api, display_refresh) && api->display_refresh != NULL) {
        api->display_refresh(host, MOS_REFRESH_PARTIAL);
    }
}

/* ----------------------------------------------------------------- input */

static void OnValueChanged(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CHANGED && event != MOS_EVENT_SUBMIT) {
        return;
    }
    /* A host may report CHANGED when our own set_text() writes the field; the
     * action that wrote it refreshes once, so ignore that echo. */
    if (s_syncing) {
        return;
    }
    const char* text = api->get_text(api->host_context, s_value_box);
    dec_t parsed;
    s_value_ok = dec_from_text(text, &parsed);
    if (s_value_ok) {
        s_value = parsed;
    }
    Refresh();
}

/* Write the editable readout without letting a host's CHANGED echo refresh twice. */
static void SetValueText(const char* text) {
    s_syncing = true;
    api->set_text(api->host_context, s_value_box, text);
    s_syncing = false;
}

static void Nudge(int64_t delta) {
    dec_t next = delta > 0 ? dec_add(s_value, dec_from_int(delta))
                           : dec_sub(s_value, dec_from_int(-delta));
    s_value = next;
    s_value_ok = true;
    char text[32];
    FormatValue(s_value, text, sizeof(text));
    SetValueText(text);
    Refresh();
}

static void OnMinus(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        Nudge(-1);
    }
}

static void OnPlus(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        Nudge(1);
    }
}

static void OnCategory(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    int32_t index = (int32_t)(intptr_t)context;
    if (index < 0 || index >= CONV_CATEGORY_COUNT) {
        return;
    }
    s_cat = index;
    SaveCategory();
    Refresh();
}

static void OnPreset(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    int32_t index = (int32_t)(intptr_t)context;
    if (index < 0 || index >= CONV_PRESET_COUNT) {
        return;
    }
    const conv_preset_t* preset = &k_presets[s_cat][index];
    dec_t parsed;
    if (!dec_from_text(preset->value, &parsed)) {
        return;
    }
    s_from[s_cat] = preset->from;
    s_to[s_cat] = preset->to;
    s_value = parsed;
    s_value_ok = true;
    SetValueText(preset->value);
    SetKey(s_cat, true, s_from[s_cat]);
    SetKey(s_cat, false, s_to[s_cat]);
    Refresh();
}

static void OnCycleFrom(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    int32_t count = conv_unit_count(s_cat);
    if (count <= 0) {
        return;
    }
    s_from[s_cat] = (s_from[s_cat] + 1) % count;
    if (s_from[s_cat] == s_to[s_cat]) {
        s_from[s_cat] = (s_from[s_cat] + 1) % count;
    }
    SetKey(s_cat, true, s_from[s_cat]);
    Refresh();
}

static void OnCycleTo(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    int32_t count = conv_unit_count(s_cat);
    if (count <= 0) {
        return;
    }
    s_to[s_cat] = (s_to[s_cat] + 1) % count;
    if (s_to[s_cat] == s_from[s_cat]) {
        s_to[s_cat] = (s_to[s_cat] + 1) % count;
    }
    SetKey(s_cat, false, s_to[s_cat]);
    Refresh();
}

static void OnSwap(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    int32_t tmp = s_from[s_cat];
    s_from[s_cat] = s_to[s_cat];
    s_to[s_cat] = tmp;
    SetKey(s_cat, true, s_from[s_cat]);
    SetKey(s_cat, false, s_to[s_cat]);
    Refresh();
}

/* ---------------------------------------------------------------- layout */

static void BuildUi(void) {
    void* host = api->host_context;
    void* root = api->root(host);
    const bool landscape = s_w > s_h;
    const int32_t pad = ClampInt(s_w / 28, 12, 28);
    const int32_t gap = ClampInt(pad / 2, 8, 12);
    const int32_t tight = gap / 2 < 4 ? 4 : gap / 2;
    const int32_t title_h = ClampInt(s_h / 20, 36, 60);
    const int32_t rule_h = landscape ? 2 : 3;

    s_title = api->label(host, root, (mos_rect_t){pad, pad, s_w / 2 - pad, title_h},
                         Tr("Converter", "单位换算"));
    mos_style_t title_style = {ClampInt(title_h * 3 / 4, 28, 46), MOS_ALIGN_LEFT, 0, 0,
                               false};
    api->set_style(host, s_title, &title_style);

    void* subtitle = api->label(host, root,
                                (mos_rect_t){s_w / 2, pad, s_w / 2 - pad, title_h},
                                Tr("MEASUREMENT BENCH", "测量台"));
    mos_style_t subtitle_style = {ClampInt(title_h / 3, 13, 20), MOS_ALIGN_RIGHT, 0, 0, false};
    api->set_style(host, subtitle, &subtitle_style);

    int32_t y = pad + title_h + gap / 2;
    Rule(root, pad, y, s_w - 2 * pad, rule_h);
    y += rule_h + gap;

    const int32_t body_y = y;
    const int32_t body_bottom = s_h - pad;
    const int32_t body_h = body_bottom - body_y;

    /* Category rail. */
    const int32_t rail_w = ClampInt(s_w / 5, 104, 150);
    int32_t cat_h = (body_h - gap * (CONV_CATEGORY_COUNT - 1)) / CONV_CATEGORY_COUNT;
    if (cat_h < 40) {
        cat_h = 40;
    }
    s_cat_font = ClampInt(rail_w / 7, 15, 22);
    for (int32_t i = 0; i < CONV_CATEGORY_COUNT; ++i) {
        s_cat_btn[i] = api->button(host, root,
                                   (mos_rect_t){pad, body_y + i * (cat_h + gap), rail_w, cat_h},
                                   conv_categories()[i].name, OnCategory,
                                   (void*)(intptr_t)i);
        mos_style_t style = {s_cat_font, MOS_ALIGN_CENTER, 2, 1, i == s_cat};
        api->set_style(host, s_cat_btn[i], &style);
    }

    /* Right pane: source readout, target readout, presets, table. */
    const int32_t pane_x = pad + rail_w + gap;
    const int32_t pane_w = s_w - pad - pane_x;
    const int32_t unit_h = ClampInt(s_h / 24, 44, 56);
    const int32_t value_h = ClampInt(s_h / 12, 64, 104);
    const int32_t preset_h = ClampInt(s_h / 22, 44, 56);
    const int32_t value_font = ClampInt(value_h / 2, 30, 50);
    const int32_t unit_font = ClampInt(unit_h * 2 / 3, 20, 32);

    y = body_y;
    s_from_btn = api->button(host, root, (mos_rect_t){pane_x, y, pane_w, unit_h},
                             Tr("From: ", "从: "), OnCycleFrom, NULL);
    mos_style_t unit_style = {unit_font, MOS_ALIGN_CENTER, 2, 1, false};
    api->set_style(host, s_from_btn, &unit_style);
    y += unit_h;

    const int32_t step_w = ClampInt(value_h * 2 / 3, 48, 72);
    s_minus = api->button(host, root, (mos_rect_t){pane_x, y, step_w, value_h}, "-", OnMinus,
                          NULL);
    s_plus = api->button(host, root,
                         (mos_rect_t){pane_x + pane_w - step_w, y, step_w, value_h}, "+",
                         OnPlus, NULL);
    int32_t field_h = ClampInt(value_font + 18, 50, value_h);
    s_value_box = api->text_area(host, root,
                                 (mos_rect_t){pane_x + step_w + tight,
                                              y + (value_h - field_h) / 2,
                                              pane_w - 2 * step_w - 2 * tight, field_h},
                                 "1", 24, OnValueChanged, NULL);
    mos_style_t value_style = {value_font, MOS_ALIGN_CENTER, 2, 1, false};
    mos_style_t step_style = {value_font, MOS_ALIGN_CENTER, 2, 1, false};
    api->set_style(host, s_value_box, &value_style);
    api->set_style(host, s_minus, &step_style);
    api->set_style(host, s_plus, &step_style);
    y += value_h + gap;

    /* Target header carries Swap on its right. */
    const int32_t swap_w = ClampInt(pane_w / 4, 96, 140);
    const int32_t to_w = pane_w - swap_w - tight;
    s_to_btn = api->button(host, root, (mos_rect_t){pane_x, y, to_w, unit_h},
                           Tr("To: ", "到: "), OnCycleTo, NULL);
    s_swap_btn = api->button(host, root,
                             (mos_rect_t){pane_x + to_w + tight, y, swap_w, unit_h},
                             Tr("Swap", "换"), OnSwap, NULL);
    api->set_style(host, s_to_btn, &unit_style);
    api->set_style(host, s_swap_btn, &unit_style);
    y += unit_h;

    const int32_t result_unit_w = ClampInt(pane_w / 6, 60, 96);
    s_result_w = pane_w - result_unit_w - gap;
    s_result_base_font = value_font;
    const int32_t result_h = ClampInt(value_font + 8, 32, 60);
    s_result = api->label(host, root,
                          (mos_rect_t){pane_x, y + (value_h - result_h) / 2, s_result_w,
                                       result_h},
                          "0");
    mos_style_t result_style = {value_font, MOS_ALIGN_RIGHT, 0, 0, false};
    api->set_style(host, s_result, &result_style);
    const int32_t unit_text_h = ClampInt(unit_font + 8, 28, 44);
    s_result_unit = api->label(host, root,
                               (mos_rect_t){pane_x + pane_w - result_unit_w,
                                            y + (value_h - unit_text_h) / 2,
                                            result_unit_w, unit_text_h},
                               "");
    mos_style_t result_unit_style = {unit_font, MOS_ALIGN_LEFT, 0, 0, false};
    api->set_style(host, s_result_unit, &result_unit_style);
    y += value_h + gap;

    /* Bench presets: a caption in portrait, just the row when height is tight. */
    if (!landscape) {
        void* preset_caption = api->label(host, root,
                                          (mos_rect_t){pane_x, y, pane_w, 24},
                                          Tr("BENCH PRESETS", "常用换算"));
        mos_style_t caption_style = {ClampInt(24 * 3 / 4, 15, 20), MOS_ALIGN_LEFT, 0, 0,
                                     false};
        api->set_style(host, preset_caption, &caption_style);
        y += 24 + tight;
    }
    const int32_t preset_gap = tight;
    const int32_t preset_w = (pane_w - preset_gap * (CONV_PRESET_COUNT - 1)) /
                             CONV_PRESET_COUNT;
    const int32_t preset_font = ClampInt(preset_h * 2 / 5, 15, 24);
    for (int32_t i = 0; i < CONV_PRESET_COUNT; ++i) {
        char label[64];
        PresetLabel(s_cat, i, label, sizeof(label));
        s_preset_btn[i] = api->button(host, root,
                                      (mos_rect_t){pane_x + i * (preset_w + preset_gap), y,
                                                   preset_w, preset_h},
                                      label, OnPreset, (void*)(intptr_t)i);
        mos_style_t style = {preset_font, MOS_ALIGN_CENTER, 2, 1, false};
        api->set_style(host, s_preset_btn[i], &style);
    }
    y += preset_h + gap;

    /* Ruled conversion table: caption plus the host's ruled list rows. */
    s_table = NULL;
    s_table_caption = NULL;
    int32_t table_h = body_bottom - y;
    if (table_h >= 130) {
        s_table_caption = api->label(host, root,
                                     (mos_rect_t){pane_x, y, pane_w, 24},
                                     Tr("CONVERSION TABLE", "换算表"));
        mos_style_t caption_style = {ClampInt(24 * 3 / 4, 15, 20), MOS_ALIGN_LEFT, 0, 0,
                                     false};
        api->set_style(host, s_table_caption, &caption_style);
        y += 24 + tight;
        table_h -= 24 + tight;
    }
    if (table_h > 56) {
        s_table = api->list(host, root, (mos_rect_t){pane_x, y, pane_w, table_h}, NULL, NULL);
        if (s_table != NULL) {
            mos_style_t table_style = {20, MOS_ALIGN_LEFT, 0, 1, false};
            api->set_style(host, s_table, &table_style);
        }
    }
}

/* ------------------------------------------------------------------ app */

static bool AbiUsable(void) {
    if (api == NULL) {
        return false;
    }
    if (api->abi_version != MOS_ABI_VERSION || api->width <= 0 || api->height <= 0) {
        return false;
    }
    if (!MOS_HAS_FIELD(api, text_area) || !MOS_HAS_FIELD(api, list) ||
        !MOS_HAS_FIELD(api, setting_get) || !MOS_HAS_FIELD(api, setting_set) ||
        !MOS_HAS_FIELD(api, list_row_add)) {
        return false;
    }
    if (api->root == NULL || api->label == NULL || api->button == NULL ||
        api->text_area == NULL || api->list == NULL || api->list_row_add == NULL ||
        api->get_text == NULL || api->set_text == NULL || api->set_style == NULL ||
        api->clear == NULL || api->setting_get == NULL || api->setting_set == NULL) {
        return false;
    }
    if ((api->caps & MOS_CAP_UI) == 0) {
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
    s_w = api->width;
    s_h = api->height;
    s_cat = 0;
    for (int32_t i = 0; i < CONV_CATEGORY_COUNT; ++i) {
        s_from[i] = 0;
        s_to[i] = 1;
    }
    s_value = dec_from_int(1);
    s_value_ok = true;
    s_syncing = false;
    s_table = NULL;
    s_table_caption = NULL;
    LoadSettings();
    BuildUi();
    Refresh();
    return 0;
}
