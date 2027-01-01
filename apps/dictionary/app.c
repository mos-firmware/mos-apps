/*
 * Dictionary ("Lexicon") — word lookup for the Mos Metalio, online and offline.
 *
 * Identity: a printed Lexicon entry. Large headword, an inverted pronunciation
 * strip, numbered senses in a scrollable list, and a numbered history index.
 * The search field is a native editable text area (text_area_ex when the host
 * provides it, text_area otherwise).
 *
 * Modes (persisted in the "dictionary.mode" setting):
 *   Auto     offline dictionary first, the web API only for misses
 *   Online   web API only
 *   Offline  the .mosdict file only (with the saved online cache as a fallback)
 *
 * Offline data: a blocked, streamable `.mosdict` (see README.md and
 * mos/tools/dict/build_mosdict.py) built from Princeton WordNet 3.1. A ~5k-word
 * seed ships in the package (assets/seed.mosdict); the full file is read from
 * SD `metalio/e-ink/shared/dictionary/` and picked up on start or Reload.
 *
 * Online data: https://api.dictionaryapi.dev/api/v2/entries/en/<word>, no key,
 * ~1000 requests/hour/IP. The online data is Wiktionary-derived (CC BY-SA 3.0);
 * the attribution is on the entry footer and About screen.
 *
 * UI: e-ink, one rebuild per view change, display_refresh(FULL); status text
 * uses PARTIAL. Networking is synchronous because the ABI has no UI-post call.
 * Layout adapts to the 684x1216 portrait and 800x524 landscape panels.
 */
#include "mos_api.h"

#include "dict_json.h"
#include "dict_license.h"
#include "dict_mosdict.h"
#include "dict_net.h"
#include "dict_parse.h"
#include "dict_store.h"
#include "dict_types.h"
#include "dict_util.h"

#define MARGIN 24
#define COMPACT_HEIGHT 700

typedef enum {
    SCR_HOME = 0,
    SCR_ENTRY,
    SCR_HISTORY,
    SCR_ABOUT,
    SCR_LICENSE,
} dict_screen_t;

typedef enum {
    MODE_AUTO = 0,
    MODE_ONLINE,
    MODE_OFFLINE,
} dict_mode_t;

typedef enum {
    RESULT_NONE = 0,
    RESULT_ONLINE,
    RESULT_ONLINE_CACHE,
    RESULT_OFFLINE,
} dict_result_source_t;

typedef struct {
    const char* word;
    const char* pos;
    const char* gloss;
} dict_wotd_t;

/* Bundled word-of-the-day list (compiled-in app data; no API). The pick is
 * (UTC epoch / 86400) % count, so it is stable for a whole day. */
static const dict_wotd_t kWotd[] = {
    {"serendipity", "noun", "The occurrence of happy accidents."},
    {"petrichor", "noun", "The smell of earth after rain."},
    {"ephemeral", "adjective", "Lasting for a very short time."},
    {"lucid", "adjective", "Clear and easy to understand."},
    {"resilient", "adjective", "Able to recover quickly."},
    {"sonder", "noun", "Every stranger has a vivid inner life."},
    {"meticulous", "adjective", "Showing great attention to detail."},
    {"eloquent", "adjective", "Fluent and persuasive in speaking or writing."},
    {"wanderlust", "noun", "A strong desire to travel."},
    {"quixotic", "adjective", "Idealistic and impractical."},
    {"sonorous", "adjective", "Deep and full in sound."},
    {"liminal", "adjective", "Occupying a threshold or in-between state."},
    {"halcyon", "adjective", "Idyllically calm and peaceful."},
    {"nuance", "noun", "A subtle difference in meaning."},
    {"tenacity", "noun", "The quality of holding firmly on."},
    {"kindle", "verb", "To set alight; to arouse an idea or feeling."},
    {"solitude", "noun", "The state of being alone, often calmly."},
    {"verdant", "adjective", "Green with growing plants."},
};

static const struct mos_api* g_api;
static void* g_host;
static void* g_root;
static int g_width;
static int g_height;

static dict_screen_t g_screen;
static dict_mode_t g_mode;
static dict_result_source_t g_source;
static dict_result_t g_result;
static dict_history_t g_history;
static dict_offline_t g_offline_dict;
static int g_wotd_index;

static char g_search_text[64];
static char g_status[192];
static char g_http_buf[65536];

static void* g_search_area;
static void* g_status_label;
static void* g_list;
static const void* g_font_body;

#define DICT_MAX_WIDGETS 64
static void* g_widgets[DICT_MAX_WIDGETS];
static int g_widget_count;

static int g_row_budget;

static void ShowHome(void);
static void ShowEntry(void);
static void ShowHistory(void);
static void ShowAbout(void);
static void ShowLicense(void);
static void DoLookup(const char* raw);
static void ShowHomeError(const char* message);
static void OnSearchEvent(void* widget, mos_event_t event, void* data, void* context);

/* ---------------------------------------------------------------- plumbing */

static bool IsCompact(void) {
    return g_height < COMPACT_HEIGHT;
}

static int InnerWidth(void) {
    return g_width - 2 * MARGIN;
}

static int BottomButtonH(void) {
    return IsCompact() ? 52 : 60;
}

static int BottomButtonY(void) {
    return g_height - BottomButtonH() - (IsCompact() ? 12 : 24);
}

static void Refresh(uint32_t mode) {
    if (g_api != NULL && MOS_HAS_FIELD(g_api, display_refresh) && g_api->display_refresh != NULL) {
        g_api->display_refresh(g_host, mode);
    }
}

static void Track(void* widget) {
    if (widget != NULL && g_widget_count < DICT_MAX_WIDGETS) {
        g_widgets[g_widget_count++] = widget;
    }
}

static void DestroyScreen(void) {
    int i;
    if (g_api != NULL && g_api->destroy != NULL) {
        for (i = g_widget_count - 1; i >= 0; --i) {
            g_api->destroy(g_host, g_widgets[i]);
        }
    }
    g_widget_count = 0;
    g_search_area = NULL;
    g_status_label = NULL;
    g_list = NULL;
}

static void Styled(void* widget, int size, mos_align_t align, bool filled) {
    mos_style_t style;
    if (widget == NULL || g_api->set_style == NULL) {
        return;
    }
    style.font_size = size;
    style.align = align;
    style.radius = -1;
    style.border = -1;
    style.filled = filled;
    g_api->set_style(g_host, widget, &style);
}

static void* LabelAt(int x, int y, int w, int h, const char* text, int size) {
    mos_rect_t rect = {x, y, w, h};
    void* label = g_api->label(g_host, g_root, rect, text);
    Track(label);
    Styled(label, size, MOS_ALIGN_LEFT, false);
    return label;
}

static void* LabelExAt(int x, int y, int w, int h, const char* text, int size,
                       mos_align_t align, bool filled) {
    mos_rect_t rect = {x, y, w, h};
    void* label = g_api->label(g_host, g_root, rect, text);
    Track(label);
    Styled(label, size, align, filled);
    return label;
}

/* A thin filled label: the printed rule line between sections. */
static void RuleAt(int x, int y, int w) {
    mos_rect_t rect = {x, y, w, 2};
    mos_style_t style;
    void* rule;
    if (g_api->label == NULL || w <= 0) {
        return;
    }
    rule = g_api->label(g_host, g_root, rect, " ");
    Track(rule);
    if (rule == NULL || g_api->set_style == NULL) {
        return;
    }
    style.font_size = 14;
    style.align = MOS_ALIGN_LEFT;
    style.radius = 0;
    style.border = -1;
    style.filled = true;
    g_api->set_style(g_host, rule, &style);
}

static void* ButtonAt(int x, int y, int w, int h, const char* text, mos_event_cb cb) {
    mos_rect_t rect = {x, y, w, h};
    void* button = g_api->button(g_host, g_root, rect, text, cb, NULL);
    Track(button);
    return button;
}

static void* ListAt(int x, int y, int w, int h, mos_event_cb cb) {
    mos_rect_t rect = {x, y, w, h};
    void* list = g_api->list(g_host, g_root, rect, cb, NULL);
    Track(list);
    return list;
}

static void* SearchAreaAt(int x, int y, int w, int h) {
    mos_rect_t rect = {x, y, w, h};
    void* area;
    if (MOS_HAS_FIELD(g_api, text_area_ex) && g_api->text_area_ex != NULL) {
        area = g_api->text_area_ex(g_host, g_root, rect, g_search_text, 63, 0, OnSearchEvent, NULL);
    } else {
        area = g_api->text_area(g_host, g_root, rect, g_search_text, 63, OnSearchEvent, NULL);
    }
    Track(area);
    Styled(area, IsCompact() ? 24 : 28, MOS_ALIGN_LEFT, false);
    return area;
}

static void SectionBar(int x, int y, int w, int h, const char* text, int size) {
    LabelExAt(x, y, w, h, text, size, MOS_ALIGN_CENTER, true);
}

static void SetStatus(const char* text) {
    dict_copy(g_status, (int)sizeof(g_status), text);
    if (g_status_label != NULL && g_api->set_text != NULL) {
        g_api->set_text(g_host, g_status_label, text);
        if (g_api->invalidate != NULL) {
            g_api->invalidate(g_host, g_status_label);
        }
        Refresh(MOS_REFRESH_PARTIAL);
    }
}

static void ShowHomeError(const char* message) {
    dict_copy(g_status, (int)sizeof(g_status), message);
    if (g_screen == SCR_HOME && g_status_label != NULL) {
        SetStatus(message);
        return;
    }
    ShowHome();
}

static void AddRow(const char* text) {
    char clean[DICT_DEF_CAP + 160];
    int i = 0;

    if (g_list == NULL || g_api->list_row_add == NULL || g_row_budget <= 0) {
        return;
    }
    if (text != NULL) {
        while (text[i] != '\0' && i < (int)sizeof(clean) - 1) {
            char c = text[i];
            if (c == '\n' || c == '\r' || c == '\t') {
                c = ' ';
            }
            clean[i] = c;
            ++i;
        }
    }
    clean[i] = '\0';
    g_api->list_row_add(g_host, g_list, clean);
    --g_row_budget;
}

static void AddWrapped(const char* prefix, const char* text, int indent_px) {
    char line[DICT_DEF_CAP + 96];
    int32_t offsets[48];
    int count = 1;
    int total;
    int i;
    int width;

    if (text == NULL || text[0] == '\0') {
        return;
    }
    dict_copy(line, (int)sizeof(line), prefix != NULL ? prefix : "");
    dict_append(line, (int)sizeof(line), text);
    total = dict_len(line);
    width = g_width - 2 * MARGIN - indent_px;
    if (width < 120) {
        width = 120;
    }
    for (i = 0; i < (int)(sizeof(offsets) / sizeof(offsets[0])); ++i) {
        offsets[i] = 0;
    }
    if (g_font_body != NULL && g_api->text_wrap != NULL) {
        count = g_api->text_wrap(g_host, g_font_body, line, width, offsets,
                                 (int)(sizeof(offsets) / sizeof(offsets[0])));
        if (count < 1) {
            count = 1;
        }
    }
    for (i = 0; i < count && g_row_budget > 0; ++i) {
        int start = (i == 0) ? 0 : offsets[i];
        int end = (i + 1 < count) ? offsets[i + 1] : total;
        int len;
        int at = 0;
        char row[DICT_DEF_CAP + 128];
        int k;
        if (i > 0 && start <= 0) {
            break;
        }
        if (end > total || end <= start) {
            if (i + 1 == count) {
                end = total;
            } else {
                continue;
            }
        }
        if (end <= start) {
            break;
        }
        len = end - start;
        if (len > DICT_DEF_CAP) {
            len = DICT_DEF_CAP;
        }
        if (i > 0) {
            row[at++] = ' ';
            row[at++] = ' ';
        }
        for (k = 0; k < len && at < (int)sizeof(row) - 1; ++k) {
            row[at++] = line[start + k];
        }
        row[at] = '\0';
        AddRow(row);
    }
}

static void AddBlank(void) {
    AddRow(" ");
}

static void AddPhonetic(const char* phonetic) {
    char line[DICT_PHONETIC_CAP + 8];
    if (phonetic == NULL || phonetic[0] == '\0') {
        return;
    }
    if (phonetic[0] == '/') {
        AddRow(phonetic);
        return;
    }
    dict_copy(line, (int)sizeof(line), "/");
    dict_append(line, (int)sizeof(line), phonetic);
    dict_append(line, (int)sizeof(line), "/");
    AddRow(line);
}

static const dict_wotd_t* WordOfDay(void) {
    int count = (int)(sizeof(kWotd) / sizeof(kWotd[0]));
    int64_t now = (g_api->time_epoch != NULL) ? g_api->time_epoch(g_host) : 0;
    if (now <= 0 || count <= 0) {
        g_wotd_index = 0;
        return &kWotd[0];
    }
    g_wotd_index = (int)((now / 86400) % count);
    return &kWotd[g_wotd_index];
}

static const char* ModeButtonText(dict_mode_t mode) {
    if (mode == MODE_ONLINE) {
        return "Mode: Online";
    }
    if (mode == MODE_OFFLINE) {
        return "Mode: Offline";
    }
    return "Mode: Auto";
}

static const char* ModeKey(dict_mode_t mode) {
    if (mode == MODE_ONLINE) {
        return "online";
    }
    if (mode == MODE_OFFLINE) {
        return "offline";
    }
    return "auto";
}

static void LoadMode(void) {
    char value[16];
    g_mode = MODE_AUTO;
    if (g_api->setting_get == NULL) {
        return;
    }
    value[0] = '\0';
    if (!g_api->setting_get(g_host, "dictionary.mode", value, (uint32_t)sizeof(value))) {
        return;
    }
    if (dict_eq(value, "online")) {
        g_mode = MODE_ONLINE;
    } else if (dict_eq(value, "offline")) {
        g_mode = MODE_OFFLINE;
    }
}

static void SaveMode(void) {
    if (g_api->setting_set != NULL) {
        g_api->setting_set(g_host, "dictionary.mode", ModeKey(g_mode));
    }
}

static void OfflineStatus(char* out, int cap) {
    if (g_offline_dict.open) {
        char num[12];
        dict_copy(out, cap, "Offline: ");
        dict_append(out, cap, dict_mosdict_source_label(&g_offline_dict));
        dict_append(out, cap, " | ");
        dict_itoa(g_offline_dict.count, num);
        dict_append(out, cap, num);
        dict_append(out, cap, " words");
    } else if (g_offline_dict.sd_invalid) {
        dict_copy(out, cap, "Offline: SD file unreadable");
    } else if (g_offline_dict.seed_invalid) {
        dict_copy(out, cap, "Offline: seed unreadable");
    } else {
        dict_copy(out, cap, "Offline: not installed");
    }
}

/* ---------------------------------------------------------------- callbacks */

static void OnSearchEvent(void* widget, mos_event_t event, void* data, void* context) {
    (void)context;
    if (event == MOS_EVENT_CHANGED) {
        if (g_api->get_text != NULL) {
            dict_copy(g_search_text, (int)sizeof(g_search_text), g_api->get_text(g_host, widget));
        }
    } else if (event == MOS_EVENT_SUBMIT) {
        if (g_api->get_text != NULL) {
            dict_copy(g_search_text, (int)sizeof(g_search_text), g_api->get_text(g_host, widget));
        }
        DoLookup(g_search_text);
    } else if (event == MOS_EVENT_KEY && data != NULL) {
        const mos_key_event_t* key = (const mos_key_event_t*)data;
        if (key->key == MOS_KEY_ENTER) {
            if (g_api->get_text != NULL) {
                dict_copy(g_search_text, (int)sizeof(g_search_text),
                          g_api->get_text(g_host, widget));
            }
            DoLookup(g_search_text);
        }
    } else if (event == MOS_EVENT_CLICK) {
        if (g_api->focus != NULL) {
            g_api->focus(g_host, widget);
        }
        if (g_api->show_keyboard != NULL) {
            g_api->show_keyboard(g_host, widget, true);
        }
    }
}

static void OnLookUp(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (g_search_area != NULL && g_api->get_text != NULL) {
        dict_copy(g_search_text, (int)sizeof(g_search_text),
                  g_api->get_text(g_host, g_search_area));
    }
    DoLookup(g_search_text);
}

static void OnTryWotd(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    (void)data;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    dict_copy(g_search_text, (int)sizeof(g_search_text), kWotd[g_wotd_index].word);
    DoLookup(g_search_text);
}

static void OnMode(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    g_mode = (dict_mode_t)(((int)g_mode + 1) % 3);
    SaveMode();
    if (g_mode != MODE_ONLINE && !g_offline_dict.open) {
        dict_mosdict_open(&g_offline_dict);
    }
    ShowHome();
}

static void OnOpenHistory(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        ShowHistory();
    }
}

static void OnAbout(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        ShowAbout();
    }
}

static void OnLicense(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        ShowLicense();
    }
}

static void OnReload(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    dict_mosdict_open(&g_offline_dict);
    ShowAbout();
}

static void OnBackHome(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        ShowHome();
    }
}

static void OnBackAbout(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        ShowAbout();
    }
}

static void OnEntryRow(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)event;
    (void)data;
    (void)context;
}

static void OnHistoryRow(void* widget, mos_event_t event, void* data, void* context) {
    int index;
    (void)widget;
    (void)context;
    if (event != MOS_EVENT_CLICK || data == NULL) {
        return;
    }
    index = *(const int32_t*)data;
    if (index < 0 || index >= g_history.count) {
        return;
    }
    dict_copy(g_search_text, (int)sizeof(g_search_text), g_history.words[index]);
    DoLookup(g_history.words[index]);
}

static void OnClearAnswer(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if (event != MOS_EVENT_SUBMIT) {
        return;
    }
    if (data != NULL && *(const int*)data == 0) {
        return;
    }
    dict_history_clear(&g_history);
    ShowHistory();
}

static void OnClearHistory(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (g_api->dialog_confirm != NULL) {
        g_api->dialog_confirm(g_host, "Clear history?",
                              "Remove every word from the history? This cannot be undone.",
                              OnClearAnswer, NULL);
    } else {
        dict_history_clear(&g_history);
        ShowHistory();
    }
}

/* -------------------------------------------------------------------- views */

static void ShowHome(void) {
    const dict_wotd_t* wotd;
    char gloss[192];
    char button_text[96];
    char history_text[64];
    char offline_text[96];
    const char* status;
    bool compact = IsCompact();
    int inner = InnerWidth();
    int area_w;
    int button_w = 150;
    int gap = 12;
    int search_y = compact ? 136 : 140;
    int search_h = compact ? 48 : 60;
    int bottom_y = BottomButtonY();
    int bh = BottomButtonH();
    int title_y, title_h, title_size;
    int sub_y, sub_h, sub_size;
    int search_label_y, search_label_size;
    int rule_y;
    int status_y, status_h, status_size;
    int bar_y, bar_h, bar_size;
    int word_y, word_h, word_size;
    int gloss_y, gloss_h, gloss_size;
    int try_y, try_h, try_w;
    int offline_y, offline_h, offline_size;

    DestroyScreen();
    g_screen = SCR_HOME;

    wotd = WordOfDay();
    area_w = inner - button_w - gap;

    if (compact) {
        title_y = 18;
        title_h = 36;
        title_size = 30;
        sub_y = 26;
        sub_h = 24;
        sub_size = 16;
        search_label_y = 110;
        search_label_size = 13;
        rule_y = 190;
        status_y = 196;
        status_h = 32;
        status_size = 17;
        bar_y = 234;
        bar_h = 24;
        bar_size = 13;
        word_y = 260;
        word_h = 36;
        word_size = 28;
        gloss_y = 296;
        gloss_h = 24;
        gloss_size = 15;
        try_y = 324;
        try_h = 48;
        try_w = 280;
        offline_y = 380;
        offline_h = 22;
        offline_size = 14;
    } else {
        title_y = 32;
        title_h = 52;
        title_size = 40;
        sub_y = 82;
        sub_h = 26;
        sub_size = 20;
        search_label_y = 114;
        search_label_size = 13;
        rule_y = 208;
        status_y = 218;
        status_h = 80;
        status_size = 24;
        bar_y = 330;
        bar_h = 32;
        bar_size = 18;
        word_y = 372;
        word_h = 58;
        word_size = 42;
        gloss_y = 438;
        gloss_h = 56;
        gloss_size = 21;
        try_y = 514;
        try_h = 60;
        try_w = 380;
        offline_y = bottom_y - 44;
        offline_h = 32;
        offline_size = 19;
    }

    LabelAt(MARGIN, compact ? 2 : 14, inner, compact ? 16 : 20,
            "THE MOS LEXICON | OFFLINE WORDNET", compact ? 13 : 15);
    LabelAt(MARGIN, title_y, inner, title_h, "Dictionary", title_size);
    LabelExAt(MARGIN, sub_y, inner, sub_h, "Look up a word", sub_size, MOS_ALIGN_RIGHT, false);
    LabelAt(MARGIN, search_label_y, inner, 18, "SEARCH", search_label_size);

    g_search_area = SearchAreaAt(MARGIN, search_y, area_w, search_h);
    ButtonAt(MARGIN + area_w + gap, search_y, button_w, search_h, "Look up", OnLookUp);

    RuleAt(MARGIN, rule_y, inner);

    status = (g_status[0] != '\0') ? g_status : "Type a word and press Look up.";
    g_status_label = LabelAt(MARGIN, status_y, inner, status_h, status, status_size);

    SectionBar(MARGIN, bar_y, inner, bar_h, "WORD OF THE DAY", bar_size);
    LabelAt(MARGIN, word_y, inner, word_h, wotd->word, word_size);

    dict_copy(gloss, (int)sizeof(gloss), wotd->pos);
    dict_append(gloss, (int)sizeof(gloss), "  |  ");
    dict_append(gloss, (int)sizeof(gloss), wotd->gloss);
    LabelAt(MARGIN, gloss_y, inner, gloss_h, gloss, gloss_size);

    dict_copy(button_text, (int)sizeof(button_text), "Try ");
    dict_append(button_text, (int)sizeof(button_text), wotd->word);
    ButtonAt(MARGIN, try_y, try_w, try_h, button_text, OnTryWotd);

    OfflineStatus(offline_text, (int)sizeof(offline_text));
    LabelAt(MARGIN, offline_y, inner, offline_h, offline_text, offline_size);

    ButtonAt(MARGIN, bottom_y, 200, bh, ModeButtonText(g_mode), OnMode);
    ButtonAt(MARGIN + 212, bottom_y, 128, bh, "About", OnAbout);

    dict_copy(history_text, (int)sizeof(history_text), "History");
    if (g_history.count > 0) {
        char num[8];
        dict_itoa(g_history.count, num);
        dict_append(history_text, (int)sizeof(history_text), " (");
        dict_append(history_text, (int)sizeof(history_text), num);
        dict_append(history_text, (int)sizeof(history_text), ")");
    }
    ButtonAt(g_width - MARGIN - 220, bottom_y, 220, bh, history_text, OnOpenHistory);

    if (g_search_area != NULL && g_api->focus != NULL) {
        g_api->focus(g_host, g_search_area);
    }
    Refresh(MOS_REFRESH_FULL);
}

static void AddMeanings(const dict_entry_t* entry) {
    int m;
    for (m = 0; m < entry->meaning_count; ++m) {
        const dict_meaning_t* meaning = &entry->meanings[m];
        char pos[32];
        int d;

        AddBlank();
        dict_copy(pos, (int)sizeof(pos), meaning->pos);
        dict_upper(pos);
        AddRow(pos);
        for (d = 0; d < meaning->def_count; ++d) {
            char prefix[8];
            char number[8];
            const dict_definition_t* def = &meaning->defs[d];
            dict_itoa(d + 1, number);
            dict_copy(prefix, (int)sizeof(prefix), number);
            dict_append(prefix, (int)sizeof(prefix), ". ");
            AddWrapped(prefix, def->text, 0);
            if (def->example[0] != '\0') {
                AddWrapped("   e.g. ", def->example, 48);
            }
        }
    }
}

static void AddEntrySection(const dict_entry_t* entry, int index) {
    if (index > 0) {
        char header[32];
        AddBlank();
        dict_copy(header, (int)sizeof(header), "ENTRY ");
        {
            char num[8];
            dict_itoa(index + 1, num);
            dict_append(header, (int)sizeof(header), num);
        }
        AddRow(header);
        if (entry->word[0] != '\0') {
            AddRow(entry->word);
        }
        AddPhonetic(entry->phonetic);
        AddRow(entry->audio[0] != '\0' ? "Audio available; playback not supported."
                                      : "No pronunciation audio recorded.");
    }
    AddMeanings(entry);
}

static void ShowEntry(void) {
    const dict_entry_t* first;
    char masthead[64];
    char phonetic_line[DICT_PHONETIC_CAP + 16];
    char note[160];
    char footer[160];
    bool compact = IsCompact();
    int inner = InnerWidth();
    int head_y, head_h, head_size;
    int strip_y, strip_h, strip_size;
    int note_y, note_h, note_size;
    int list_y, list_h, footer_y, footer_h, footer_size;
    int e;

    DestroyScreen();
    g_screen = SCR_ENTRY;

    first = &g_result.entries[0];

    dict_copy(masthead, (int)sizeof(masthead), "THE MOS LEXICON | ENTRY");
    if (g_result.count > 1) {
        char num[8];
        dict_itoa(g_result.count, num);
        dict_append(masthead, (int)sizeof(masthead), " 1 OF ");
        dict_append(masthead, (int)sizeof(masthead), num);
    }

    if (first->phonetic[0] != '\0') {
        if (first->phonetic[0] == '/') {
            dict_copy(phonetic_line, (int)sizeof(phonetic_line), first->phonetic);
        } else {
            dict_copy(phonetic_line, (int)sizeof(phonetic_line), "/");
            dict_append(phonetic_line, (int)sizeof(phonetic_line), first->phonetic);
            dict_append(phonetic_line, (int)sizeof(phonetic_line), "/");
        }
    } else {
        dict_copy(phonetic_line, (int)sizeof(phonetic_line), "No phonetic available.");
    }

    if (g_source == RESULT_OFFLINE) {
        dict_copy(note, (int)sizeof(note),
                  "Offline entry; no phonetic. Audio playback is not supported.");
    } else if (g_source == RESULT_ONLINE_CACHE) {
        dict_copy(note, (int)sizeof(note),
                  "OFFLINE - saved copy. Audio playback is not supported.");
    } else if (first->audio[0] != '\0') {
        dict_copy(note, (int)sizeof(note),
                  "Audio available; playback is not supported yet.");
    } else {
        dict_copy(note, (int)sizeof(note), "No pronunciation audio recorded.");
    }

    if (g_source == RESULT_OFFLINE) {
        dict_copy(footer, (int)sizeof(footer), "Source: ");
        dict_append(footer, (int)sizeof(footer), dict_mosdict_attribution(&g_offline_dict));
        dict_append(footer, (int)sizeof(footer), " | ");
        dict_append(footer, (int)sizeof(footer), dict_mosdict_source_label(&g_offline_dict));
    } else if (g_source == RESULT_ONLINE_CACHE) {
        dict_copy(footer, (int)sizeof(footer), "Source: saved copy | dictionaryapi.dev");
    } else {
        dict_copy(footer, (int)sizeof(footer), "Source: dictionaryapi.dev | Wiktionary CC BY-SA");
    }

    if (compact) {
        head_y = 64;
        head_h = 38;
        head_size = 30;
        strip_y = 106;
        strip_h = 30;
        strip_size = 17;
        note_y = 140;
        note_h = 28;
        note_size = 14;
        list_y = 174;
        footer_h = 26;
        footer_size = 14;
    } else {
        head_y = 72;
        head_h = 68;
        head_size = 44;
        strip_y = 148;
        strip_h = 44;
        strip_size = 23;
        note_y = 198;
        note_h = 44;
        note_size = 18;
        list_y = 252;
        footer_h = 36;
        footer_size = 18;
    }
    footer_y = g_height - (compact ? 12 : 24) - footer_h;

    /* Top bar: Back and History share positions across both panel sizes. */
    ButtonAt(MARGIN, 10, 140, 48, "Back", OnBackHome);
    ButtonAt(MARGIN + 152, 10, 160, 48, "History", OnOpenHistory);
    LabelExAt(MARGIN + 328, 20, inner - 328, 24, masthead, 14, MOS_ALIGN_RIGHT, false);

    LabelAt(MARGIN, head_y, inner, head_h,
            first->word[0] != '\0' ? first->word : g_search_text, head_size);
    LabelExAt(MARGIN, strip_y, inner, strip_h, phonetic_line, strip_size,
              MOS_ALIGN_CENTER, true);
    LabelAt(MARGIN, note_y, inner, note_h, note, note_size);

    list_h = footer_y - 8 - list_y;
    if (list_h < 80) {
        list_h = 80;
    }
    g_list = ListAt(MARGIN, list_y, inner, list_h, OnEntryRow);
    g_row_budget = 240;
    for (e = 0; e < g_result.count; ++e) {
        AddEntrySection(&g_result.entries[e], e);
    }

    LabelAt(MARGIN, footer_y, inner, footer_h, footer, footer_size);
    Refresh(MOS_REFRESH_FULL);
}

static void AddHistoryRow(const char* word, int index) {
    char row[DICT_WORD_CAP + 16];
    char num[8];
    if (g_list == NULL || g_api->list_row_add == NULL || word == NULL) {
        return;
    }
    dict_copy(row, (int)sizeof(row), "");
    if (index + 1 < 10) {
        dict_append(row, (int)sizeof(row), "0");
    }
    dict_itoa(index + 1, num);
    dict_append(row, (int)sizeof(row), num);
    dict_append(row, (int)sizeof(row), "  ");
    dict_append(row, (int)sizeof(row), word);
    g_api->list_row_add(g_host, g_list, row);
}

static void ShowHistory(void) {
    char caption[64];
    bool compact = IsCompact();
    int inner = InnerWidth();
    int bottom_y = BottomButtonY();
    int bh = BottomButtonH();
    int title_y, title_h, title_size;
    int cap_y, cap_h, cap_size;
    int rule_y;
    int list_y, list_h;
    int i;

    DestroyScreen();
    g_screen = SCR_HISTORY;
    g_status[0] = '\0';

    if (compact) {
        title_y = 64;
        title_h = 38;
        title_size = 30;
        cap_y = 106;
        cap_h = 22;
        cap_size = 15;
        rule_y = 138;
        list_y = 154;
    } else {
        title_y = 68;
        title_h = 50;
        title_size = 40;
        cap_y = 120;
        cap_h = 26;
        cap_size = 20;
        rule_y = 146;
        list_y = 154;
    }

    ButtonAt(MARGIN, 10, 140, 48, "Back", OnBackHome);
    LabelAt(MARGIN + 152, 20, inner - 152, 24, "THE MOS LEXICON | HISTORY INDEX", 14);
    LabelAt(MARGIN, title_y, inner, title_h, "History", title_size);

    dict_copy(caption, (int)sizeof(caption), "Newest first, up to ");
    {
        char num[8];
        dict_itoa(DICT_HISTORY_MAX, num);
        dict_append(caption, (int)sizeof(caption), num);
    }
    dict_append(caption, (int)sizeof(caption), " words");
    LabelAt(MARGIN, cap_y, inner, cap_h, caption, cap_size);
    RuleAt(MARGIN, rule_y, inner);

    list_h = bottom_y - 10 - list_y;
    if (g_history.count == 0) {
        LabelAt(MARGIN, compact ? 180 : 200, inner, compact ? 70 : 120,
                "No words yet. Look up a word to start a history.", compact ? 20 : 28);
    } else {
        g_list = ListAt(MARGIN, list_y, inner, list_h, OnHistoryRow);
        for (i = 0; i < g_history.count; ++i) {
            AddHistoryRow(g_history.words[i], i);
        }
    }

    if (g_history.count > 0) {
        int clear_w = compact ? 210 : 260;
        ButtonAt(g_width - MARGIN - clear_w, bottom_y, clear_w, bh,
                 "Clear history", OnClearHistory);
    }
    Refresh(MOS_REFRESH_FULL);
}

static void ShowAbout(void) {
    char offline_line[192];
    bool compact = IsCompact();
    int inner = InnerWidth();
    int bottom_y = BottomButtonY();
    int bh = BottomButtonH();
    int lw, rw, bw;

    DestroyScreen();
    g_screen = SCR_ABOUT;

    if (g_offline_dict.open) {
        char num[12];
        dict_copy(offline_line, (int)sizeof(offline_line), "Offline source: ");
        dict_append(offline_line, (int)sizeof(offline_line),
                    dict_mosdict_source_label(&g_offline_dict));
        dict_append(offline_line, (int)sizeof(offline_line), " (");
        dict_itoa(g_offline_dict.count, num);
        dict_append(offline_line, (int)sizeof(offline_line), num);
        dict_append(offline_line, (int)sizeof(offline_line), " words)");
        if (g_offline_dict.sd_invalid) {
            dict_append(offline_line, (int)sizeof(offline_line), "; SD file unreadable");
        }
    } else if (g_offline_dict.sd_invalid) {
        dict_copy(offline_line, (int)sizeof(offline_line), "Offline source: SD file unreadable");
    } else if (g_offline_dict.seed_invalid) {
        dict_copy(offline_line, (int)sizeof(offline_line), "Offline source: seed unreadable");
    } else {
        dict_copy(offline_line, (int)sizeof(offline_line), "Offline source: not installed");
    }

    if (compact) {
        LabelAt(MARGIN, 4, inner, 16, "THE MOS LEXICON | ABOUT", 13);
        LabelAt(MARGIN, 18, inner, 36, "About", 30);
        LabelAt(MARGIN, 54, inner, 22, "Dictionary 0.1.0", 16);
        LabelAt(MARGIN, 84, inner, 24, "Online: Free Dictionary API (dictionaryapi.dev)", 15);
        LabelAt(MARGIN, 112, inner, 24, "Online data: Wiktionary, CC BY-SA 3.0", 15);
        LabelAt(MARGIN, 140, inner, 24, "Offline: Princeton WordNet 3.1 (WordNet License)", 15);
        LabelAt(MARGIN, 168, inner, 24, offline_line, 15);
        LabelAt(MARGIN, 196, inner, 24, "Audio playback is not supported by ABI 2 yet.", 15);
        LabelAt(MARGIN, 224, inner, 24, "DEFLATE: puff/zlib (zlib license). Full texts on License.", 15);
        LabelAt(MARGIN, 252, inner, 24, "Offline data: package seed or SD dictionary.", 15);
        LabelAt(MARGIN, 280, inner, 24, "Online data: dictionaryapi.dev.", 15);
        lw = 120;
        rw = 180;
        bw = 140;
        ButtonAt(MARGIN, bottom_y, lw, bh, "License", OnLicense);
        ButtonAt(MARGIN + lw + 12, bottom_y, rw, bh, "Reload offline", OnReload);
        ButtonAt(g_width - MARGIN - bw, bottom_y, bw, bh, "Back", OnBackHome);
    } else {
        int y = 124;
        LabelAt(MARGIN, 14, inner, 20, "THE MOS LEXICON | ABOUT", 15);
        LabelAt(MARGIN, 32, inner, 52, "About", 40);
        LabelAt(MARGIN, 84, inner, 30, "Dictionary 0.1.0", 22);
        LabelAt(MARGIN, y, inner, 36, "Online: Free Dictionary API (dictionaryapi.dev)", 21);
        y += 38;
        LabelAt(MARGIN, y, inner, 36, "Online data: Wiktionary, CC BY-SA 3.0", 21);
        y += 38;
        LabelAt(MARGIN, y, inner, 36, "Offline: Princeton WordNet 3.1 (WordNet License)", 21);
        y += 38;
        LabelAt(MARGIN, y, inner, 36, offline_line, 21);
        y += 38;
        LabelAt(MARGIN, y, inner, 36, "Audio playback is not supported by ABI 2 yet.", 21);
        y += 38;
        LabelAt(MARGIN, y, inner, 36, "DEFLATE: puff/zlib (zlib license). Full texts on License.", 20);
        y += 38;
        LabelAt(MARGIN, y, inner, 36, "Offline data: package seed or SD dictionary.", 20);
        y += 38;
        LabelAt(MARGIN, y, inner, 36, "Online data: dictionaryapi.dev.", 20);
        lw = 170;
        rw = 230;
        bw = 188;
        ButtonAt(MARGIN, bottom_y, lw, bh, "License", OnLicense);
        ButtonAt(MARGIN + lw + 16, bottom_y, rw, bh, "Reload offline", OnReload);
        ButtonAt(g_width - MARGIN - bw, bottom_y, bw, bh, "Back", OnBackHome);
    }
    Refresh(MOS_REFRESH_FULL);
}

static void ShowLicense(void) {
    const char* text = dict_wordnet_license_text();
    char line[128];
    bool compact = IsCompact();
    int inner = InnerWidth();
    int bottom_y = BottomButtonY();
    int bh = BottomButtonH();
    int title_y, title_h, title_size;
    int list_y, list_h;
    int n = 0;
    int at = 0;

    DestroyScreen();
    g_screen = SCR_LICENSE;

    if (compact) {
        title_y = 18;
        title_h = 38;
        title_size = 30;
        list_y = 62;
    } else {
        title_y = 32;
        title_h = 52;
        title_size = 40;
        list_y = 96;
    }
    LabelAt(MARGIN, compact ? 4 : 14, inner, 16, "THE MOS LEXICON | LICENSE", 13);
    LabelAt(MARGIN, title_y, inner, title_h, "WordNet License", title_size);

    list_h = bottom_y - 8 - list_y;
    g_list = ListAt(MARGIN, list_y, inner, list_h, OnEntryRow);
    g_row_budget = 260;
    while (text[at] != '\0') {
        if (text[at] == '\n') {
            line[n] = '\0';
            if (n > 0) {
                AddWrapped("", line, 0);
            } else {
                AddRow(" ");
            }
            n = 0;
            ++at;
        } else if (n < (int)sizeof(line) - 1) {
            line[n++] = text[at++];
        } else {
            ++at;
        }
    }
    if (n > 0) {
        line[n] = '\0';
        AddWrapped("", line, 0);
    }

    ButtonAt(MARGIN, bottom_y, compact ? 150 : 220, bh, "Back", OnBackAbout);
    Refresh(MOS_REFRESH_FULL);
}

/* ------------------------------------------------------------------- lookup */

static bool CacheLookup(const char* word) {
    if (dict_cache_load(word, g_http_buf, (int)sizeof(g_http_buf)) > 0 &&
        dict_parse(g_http_buf, &g_result) > 0) {
        g_source = RESULT_ONLINE_CACHE;
        ShowEntry();
        return true;
    }
    return false;
}

static void DoLookup(const char* raw) {
    char word[DICT_WORD_CAP];
    char err[96];
    char message[192];
    dict_sink_t sink;
    int rc;

    if (!dict_normalize_word(raw, word, (int)sizeof(word), err, (int)sizeof(err))) {
        ShowHomeError(err);
        return;
    }
    dict_copy(g_search_text, (int)sizeof(g_search_text), word);
    if (g_search_area != NULL && g_api->show_keyboard != NULL) {
        g_api->show_keyboard(g_host, g_search_area, false);
    }

    /* Offline-first in Auto and Offline modes. */
    if (g_mode != MODE_ONLINE) {
        if (g_offline_dict.open) {
            if (dict_mosdict_lookup(&g_offline_dict, word, &g_result)) {
                g_source = RESULT_OFFLINE;
                g_status[0] = '\0';
                dict_history_add(&g_history, word);
                dict_history_save(&g_history);
                ShowEntry();
                return;
            }
            if (g_mode == MODE_OFFLINE) {
                if (CacheLookup(word)) {
                    return;
                }
                ShowHomeError("Not in the offline dictionary. Try Auto or Online mode.");
                return;
            }
        } else if (g_mode == MODE_OFFLINE) {
            if (g_offline_dict.sd_invalid) {
                ShowHomeError("The SD dictionary is unreadable. Replace it or use Auto/Online.");
            } else if (g_offline_dict.seed_invalid) {
                ShowHomeError("The offline dictionary is unreadable. Reinstall the app.");
            } else {
                ShowHomeError("No offline dictionary installed. Copy the full file to SD.");
            }
            return;
        }
    }

    SetStatus("Looking up ...");
    sink.buf = g_http_buf;
    sink.cap = (int)sizeof(g_http_buf);
    sink.len = 0;
    sink.overflow = false;
    rc = dict_http_lookup(g_api, word, &sink);

    if (rc >= 200 && rc < 300) {
        int parsed = dict_parse(g_http_buf, &g_result);
        if (parsed > 0) {
            g_source = RESULT_ONLINE;
            g_status[0] = '\0';
            dict_history_add(&g_history, word);
            dict_history_save(&g_history);
            if (!sink.overflow) {
                dict_cache_save(word, g_http_buf, sink.len);
            }
            ShowEntry();
            return;
        }
        ShowHomeError("Unexpected response from the dictionary service.");
        return;
    }

    if (rc == 404) {
        dict_copy(message, (int)sizeof(message), "No such word: \"");
        dict_append(message, (int)sizeof(message), word);
        dict_append(message, (int)sizeof(message), "\". Check the spelling.");
        ShowHomeError(message);
        return;
    }
    if (rc == 429) {
        ShowHomeError("Rate limited by the dictionary service. Try again in a few minutes.");
        return;
    }
    if (rc > 0) {
        char num[8];
        dict_copy(message, (int)sizeof(message), "Dictionary service error (HTTP ");
        dict_itoa(rc, num);
        dict_append(message, (int)sizeof(message), num);
        dict_append(message, (int)sizeof(message), "). Try again later.");
        ShowHomeError(message);
        return;
    }

    if (CacheLookup(word)) {
        return;
    }
    if (rc == MOS_ERR_UNSUPPORTED) {
        ShowHomeError("No network support in this build. Connect Wi-Fi to look up new words.");
    } else if (rc == MOS_ERR_TIMEOUT) {
        ShowHomeError("No connection (timed out). Check Wi-Fi and try again.");
    } else {
        ShowHomeError("No connection. Check Wi-Fi and try again.");
    }
}

/* --------------------------------------------------------------------- main */

int mos_app_main(int argc, char** argv) {
    const struct mos_api* api;

    if (argc != 1 || argv == NULL || argv[0] == NULL) {
        return 1;
    }
    api = (const struct mos_api*)argv[0];
    if (api->abi_version != MOS_ABI_VERSION || !MOS_HAS_FIELD(api, button) ||
        (api->caps & MOS_CAP_UI) == 0 || api->root == NULL || api->label == NULL ||
        api->button == NULL || api->text_area == NULL || api->list == NULL ||
        api->list_row_add == NULL || api->set_text == NULL || api->get_text == NULL) {
        return 2;
    }

    g_api = api;
    g_host = api->host_context;
    g_width = api->width;
    g_height = api->height;
    g_root = api->root(g_host);
    if (g_root == NULL) {
        return 2;
    }

    g_font_body = (api->font_load != NULL) ? api->font_load(g_host, NULL, 30) : NULL;
    if (MOS_HAS_FIELD(api, dir_create) && api->dir_create != NULL) {
        api->dir_create(g_host, "cache");
    }
    dict_store_init(api, g_host);
    dict_history_load(&g_history);
    LoadMode();
    dict_mosdict_init(api, g_host);
    dict_mosdict_open(&g_offline_dict);

    g_search_text[0] = '\0';
    g_status[0] = '\0';
    g_widget_count = 0;
    g_screen = SCR_HOME;
    g_source = RESULT_NONE;
    ShowHome();
    return 0;
}
