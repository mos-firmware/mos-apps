/*
 * Flashcards — Mos spaced repetition app (ABI 2.x).
 *
 * A calm daily queue: due cards first, then new cards up to a per-day cap.
 * Front -> reveal -> Again / Hard / Good / Easy. The deck lives in one
 * JSON-lines file in app storage; TSV is the way in and out.
 *
 * English UI. Offline only. No timers, no animation: every repaint is a
 * deliberate display_refresh (PARTIAL for a reveal/grade, FULL for a screen).
 */
#include "mos_api.h"

#include "fc_sched.h"
#include "fc_store.h"
#include "fc_text.h"
#include "fc_types.h"

typedef enum {
    SC_HOME,
    SC_REVIEW,
    SC_EDIT,
    SC_LIST,
    SC_STATS,
    SC_CAPTURE_NOTICE,
} Screen;

typedef enum {
    CAP_NONE = 0,
    CAP_EDIT,
    CAP_DUP,
    CAP_ERROR,
} CaptureMode;

#define FC_DECK_CHIPS 4

static const struct mos_api* api;
static int32_t s_w;
static int32_t s_h;
static int32_t s_title_h;
static bool s_landscape;
static bool s_compact;
static bool s_multiline_back;
static bool s_canvas;
static bool s_storage_ok;

static int32_t s_home_plate_w;
static int32_t s_home_plate_h;
static int32_t s_rev_plate_w;
static int32_t s_rev_plate_h;
static int32_t s_rev_divider_local_y;
static int32_t s_front_x;
static int32_t s_front_w;
static int32_t s_back_x;
static int32_t s_back_w;
static int32_t s_rev_content_top;
static int32_t s_rev_content_bottom;
static int32_t s_rev_split_front_h;
static int32_t s_rev_back_top;
static int32_t s_rev_back_h;
static int32_t s_front_slot_y;
static int32_t s_front_slot_h;
static int32_t s_home_stat_x;
static int32_t s_home_stat_y;
static int32_t s_home_stat_w;
static int32_t s_home_stat_left_w;
static int32_t s_home_stat_gap;
static int32_t s_home_stat_h;
static bool s_home_drawn;
static bool s_rev_drawn;
static uint32_t s_home_sig;
static uint32_t s_rev_sig;

static FcCard s_cards[FC_MAX_CARDS];
static int32_t s_count;
static int32_t s_today;
static int32_t s_corrupt;
static bool s_overflow; /* cards.jsonl holds cards past FC_MAX_CARDS */
static bool s_load_error;

static int32_t s_new_cap;
static int32_t s_new_done;
static int32_t s_reviews_today;
static int32_t s_streak;
static int32_t s_last_day;

static Screen s_screen;

static int32_t s_queue[FC_MAX_CARDS];
static int32_t s_queue_len;
static int32_t s_queue_pos;
static bool s_revealed;
static int32_t s_session_done;

static int32_t s_edit_index; /* -1 = new card */
static Screen s_edit_return;
static int32_t s_list_map[FC_MAX_CARDS];

/* Reader capture: one bounded pending create-flashcard-draft request. Only
 * scalar state and owned copies are kept; no host/caller pointers survive. */
static bool s_capture_active;
static CaptureMode s_capture_mode;
static uint32_t s_capture_request_id;
static int32_t s_capture_dup_index;
static bool s_capture_prefill;
static char s_capture_front[FC_FRONT_MAX];
static char s_capture_back[FC_BACK_MAX];
static char s_capture_deck[FC_DECK_MAX];
static char s_notice_text[256];

/* ------------------------------------------------------------------ ui */

static void* s_home_plate;
static void* s_home_title;
static void* s_cap_btn;
static void* s_status;
static void* s_new_stat;
static void* s_sub;
static void* s_hint;
static void* s_home_btn[6]; /* Review, Add, Cards, Import, Export, Statistics */

static void* s_rev_plate;
static void* s_rev_title;
static void* s_rev_exit;
static void* s_rev_meta;
static void* s_rev_state;
static void* s_rev_front;
static void* s_rev_back;
static void* s_rev_show;
static void* s_rev_grade[4];
static void* s_rev_done_btn;

static void* s_edit_title;
static void* s_edit_lbl_front;
static void* s_edit_front;
static void* s_edit_lbl_back;
static void* s_edit_hint;
static void* s_edit_back;
static void* s_edit_lbl_deck;
static void* s_edit_deck;
static void* s_edit_save;
static void* s_edit_cancel;
static void* s_edit_delete;
static void* s_edit_chip[FC_DECK_CHIPS];
static char s_chip_deck[FC_DECK_CHIPS][FC_DECK_MAX];

static void* s_list_title;
static void* s_list;
static void* s_list_back;

static void* s_stats_title;
static void* s_stats_line[6];
static void* s_stats_back;

static void* s_notice_title;
static void* s_notice_msg;
static void* s_notice_primary;
static void* s_notice_cancel;
static int32_t s_notice_y;
static int32_t s_notice_h;
static int32_t s_notice_pad;
static int32_t s_notice_inner_w;
static int32_t s_notice_gap;

/* -------------------------------------------------------------- helpers */

static void ShowScreen(Screen target);
static void CaptureSave(void);
static mos_result_t FinishCapture(uint32_t outcome);
static void ShowCaptureError(const char* message);
static void ShowCaptureDuplicate(int32_t index);
static void HandlePendingIntent(void);

static void* Host(void) {
    return api->host_context;
}

static int32_t Clamp(int32_t value, int32_t lo, int32_t hi) {
    if (value < lo) {
        return lo;
    }
    if (value > hi) {
        return hi;
    }
    return value;
}

static mos_rect_t R(int32_t x, int32_t y, int32_t w, int32_t h) {
    mos_rect_t r;
    r.x = x;
    r.y = y;
    r.w = w;
    r.h = h;
    return r;
}

static void StyleEx(void* widget, int32_t size, bool filled, mos_align_t align, int32_t border) {
    mos_style_t style;
    if (widget == NULL) {
        return;
    }
    style.font_size = size;
    style.align = align;
    style.radius = 6;
    style.border = border;
    style.filled = filled;
    api->set_style(Host(), widget, &style);
}

/* Labels are bare text: no box, no border. */
static void Style(void* widget, int32_t size, bool filled, mos_align_t align) {
    StyleEx(widget, size, filled, align, 0);
}

/* Buttons keep a 1 px hairline (the host's default is usually thicker). */
static void StyleButton(void* widget, int32_t size, bool filled, mos_align_t align) {
    StyleEx(widget, size, filled, align, 1);
}

static void Show(void* widget, bool visible) {
    if (widget != NULL) {
        api->set_visible(Host(), widget, visible);
    }
}

static void SetText(void* widget, const char* text) {
    if (widget != NULL) {
        api->set_text(Host(), widget, text != NULL ? text : "");
    }
}

static bool SetChanged(void* widget, const char* text) {
    const char* old;
    if (widget == NULL) {
        return false;
    }
    old = api->get_text(Host(), widget);
    if (old != NULL && fc_same(old, text)) {
        return false;
    }
    api->set_text(Host(), widget, text != NULL ? text : "");
    return true;
}

static void Refresh(uint32_t mode) {
    if (MOS_HAS_FIELD(api, display_refresh) && api->display_refresh != NULL) {
        api->display_refresh(Host(), mode);
    }
}

static void Toast(const char* text) {
    if (api->toast != NULL) {
        api->toast(Host(), text);
    }
}

/* --------------------------------------------------------- deck visuals */

static int32_t TitleFont(void) {
    return Clamp(s_title_h * 3 / 4, 28, 48);
}

static int32_t DueFont(void) {
    return s_compact ? 36 : (s_landscape ? 40 : 48);
}

static int32_t EmptyFont(void) {
    return s_compact ? 26 : (s_landscape ? 32 : 40);
}

static int32_t NewFont(void) {
    return s_compact ? 26 : (s_landscape ? 30 : 34);
}

static int32_t SubFont(void) {
    return s_compact ? 18 : (s_landscape ? 20 : 24);
}

static int32_t FrontFont(int32_t len) {
    int32_t size = s_front_w / 12;
    if (len > 60) {
        size = s_front_w / 18;
    }
    if (len > 110) {
        size = s_front_w / 24;
    }
    return Clamp(size, 22, 50);
}

static int32_t BackFont(void) {
    return s_compact ? 22 : (s_landscape ? 26 : 30);
}

static int32_t ChipFont(void) {
    return s_compact ? 18 : (s_landscape ? 20 : 22);
}

static int32_t StackOff(void) {
    return s_compact ? 8 : 14;
}

static int32_t CardInset(void) {
    return s_compact ? 12 : 20;
}

static bool HasCanvas(void) {
    if (api == NULL || (api->caps & MOS_CAP_CANVAS) == 0) {
        return false;
    }
    if (!MOS_HAS_FIELD(api, canvas) || !MOS_HAS_FIELD(api, canvas_clear) ||
        !MOS_HAS_FIELD(api, canvas_rect) || !MOS_HAS_FIELD(api, canvas_line) ||
        !MOS_HAS_FIELD(api, canvas_commit)) {
        return false;
    }
    return api->canvas != NULL && api->canvas_clear != NULL && api->canvas_rect != NULL &&
           api->canvas_line != NULL && api->canvas_commit != NULL;
}

static void CanvasRect(void* cv, int32_t x, int32_t y, int32_t w, int32_t h, uint8_t level,
                       int32_t thickness, bool fill) {
    mos_rect_t r;
    if (api == NULL || cv == NULL || w <= 0 || h <= 0) {
        return;
    }
    r = R(x, y, w, h);
    api->canvas_rect(Host(), cv, r, level, thickness, fill);
}

static void CanvasLine(void* cv, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint8_t level) {
    if (api == NULL || cv == NULL) {
        return;
    }
    api->canvas_line(Host(), cv, x0, y0, x1, y1, level);
}

static void DrawRail(void* cv, int32_t x, int32_t y, int32_t w, int32_t h, int32_t filled) {
    int32_t seg_gap = s_compact ? 3 : 4;
    int32_t seg_w;
    int32_t i;
    if (cv == NULL || w <= 0 || h <= 0) {
        return;
    }
    seg_w = (w - seg_gap * 9) / 10;
    if (seg_w <= 0) {
        return;
    }
    if (filled < 0) {
        filled = 0;
    }
    if (filled > 10) {
        filled = 10;
    }
    for (i = 0; i < 10; ++i) {
        int32_t sx = x + i * (seg_w + seg_gap);
        if (i < filled) {
            CanvasRect(cv, sx, y, seg_w, h, 0, 1, true);
        } else {
            CanvasRect(cv, sx, y, seg_w, h, 0, 1, false);
        }
    }
}

static void DrawCardStack(void* cv, int32_t cw, int32_t ch) {
    int32_t off = StackOff();
    int32_t main_w = cw - 2 * off;
    int32_t main_h = ch - 2 * off;
    if (cv == NULL || main_w <= 0 || main_h <= 0) {
        return;
    }
    api->canvas_clear(Host(), cv, 255);
    CanvasRect(cv, 2 * off, 2 * off, main_w, main_h, 0, 1, false);
    CanvasRect(cv, off, off, main_w, main_h, 0, 1, false);
    CanvasRect(cv, 0, 0, main_w, main_h, 255, 1, true);
    CanvasRect(cv, 0, 0, main_w, main_h, 0, 2, false);
}

static void DrawHomePlate(void) {
    int32_t filled;
    uint32_t sig;
    int32_t cw;
    int32_t ch;
    int32_t off;
    int32_t main_w;
    int32_t main_h;
    int32_t inset;
    int32_t rail_h;
    if (!s_canvas || s_home_plate == NULL) {
        return;
    }
    filled = s_new_cap > 0 ? (s_new_done * 10) / s_new_cap : 0;
    if (filled < 0) {
        filled = 0;
    }
    if (filled > 10) {
        filled = 10;
    }
    sig = (uint32_t)filled | (((uint32_t)(s_new_done & 0xff)) << 8) |
          (((uint32_t)(s_new_cap & 0xff)) << 16);
    if (s_home_drawn && sig == s_home_sig) {
        return;
    }
    s_home_drawn = true;
    s_home_sig = sig;
    cw = s_home_plate_w;
    ch = s_home_plate_h;
    off = StackOff();
    main_w = cw - 2 * off;
    main_h = ch - 2 * off;
    inset = CardInset();
    if (main_w <= 0 || main_h <= 0) {
        return;
    }
    DrawCardStack(s_home_plate, cw, ch);
    if (main_w - 2 * inset > 0) {
        int32_t x0 = inset;
        int32_t x1 = main_w - inset;
        int32_t y1 = main_h * 58 / 100;
        int32_t y2 = main_h * 74 / 100;
        CanvasLine(s_home_plate, x0, y1, x1, y1, 0);
        CanvasLine(s_home_plate, x0, y2, x1, y2, 0);
    }
    rail_h = s_compact ? 12 : 16;
    DrawRail(s_home_plate, inset, main_h - inset - rail_h, main_w - 2 * inset, rail_h, filled);
    api->canvas_commit(Host(), s_home_plate);
}

static void DrawReviewPlate(void) {
    int32_t complete;
    int32_t split;
    int32_t filled;
    uint32_t sig;
    int32_t cw;
    int32_t ch;
    int32_t off;
    int32_t main_w;
    int32_t main_h;
    int32_t inset;
    int32_t rail_h;
    if (!s_canvas || s_rev_plate == NULL) {
        return;
    }
    complete = s_queue_pos >= s_queue_len;
    split = s_revealed || complete;
    filled = complete ? 10 : (s_queue_len > 0 ? (s_queue_pos * 10) / s_queue_len : 0);
    if (filled < 0) {
        filled = 0;
    }
    if (filled > 10) {
        filled = 10;
    }
    sig = (uint32_t)filled | ((uint32_t)(split ? 1 : 0) << 8) |
          ((uint32_t)(complete ? 1 : 0) << 9) | (((uint32_t)(s_queue_len & 0xff)) << 10) |
          ((uint32_t)(s_revealed ? 1 : 0) << 20);
    if (s_rev_drawn && sig == s_rev_sig) {
        return;
    }
    s_rev_drawn = true;
    s_rev_sig = sig;
    cw = s_rev_plate_w;
    ch = s_rev_plate_h;
    off = StackOff();
    main_w = cw - 2 * off;
    main_h = ch - 2 * off;
    inset = CardInset();
    if (main_w <= 0 || main_h <= 0) {
        return;
    }
    DrawCardStack(s_rev_plate, cw, ch);
    if (split && main_w - 2 * inset > 0 && s_rev_divider_local_y > 0 &&
        s_rev_divider_local_y < main_h) {
        CanvasLine(s_rev_plate, inset, s_rev_divider_local_y, main_w - inset,
                   s_rev_divider_local_y, 0);
    }
    rail_h = s_compact ? 10 : 14;
    DrawRail(s_rev_plate, inset, main_h - inset - rail_h, main_w - 2 * inset, rail_h, filled);
    api->canvas_commit(Host(), s_rev_plate);
}

/* ------------------------------------------------------------- settings */

static int32_t SettingInt(const char* key, int32_t fallback) {
    char buf[32];
    int32_t value = 0;
    if (api->setting_get == NULL) {
        return fallback;
    }
    if (!api->setting_get(Host(), key, buf, (uint32_t)sizeof(buf))) {
        return fallback;
    }
    if (!fc_parse_int(buf, &value)) {
        return fallback;
    }
    return value;
}

static void SetSettingInt(const char* key, int32_t value) {
    char buf[24];
    if (api->setting_set == NULL) {
        return;
    }
    buf[0] = '\0';
    (void)fc_append_int(buf, 0, (int32_t)sizeof(buf), value);
    (void)api->setting_set(Host(), key, buf);
}

static void LoadDayState(void) {
    s_new_cap = SettingInt("fc.newcap", 20);
    if (s_new_cap != 10 && s_new_cap != 20 && s_new_cap != 30) {
        s_new_cap = 20;
    }
    s_today = fc_day_of(api->time_epoch(Host()));
    if (SettingInt("fc.newday", -100000) == s_today) {
        s_new_done = SettingInt("fc.newdone", 0);
    } else {
        s_new_done = 0;
    }
    if (SettingInt("fc.rvday", -100000) == s_today) {
        s_reviews_today = SettingInt("fc.rvcount", 0);
    } else {
        s_reviews_today = 0;
    }
    s_last_day = SettingInt("fc.lastday", -100000);
    s_streak = SettingInt("fc.streak", 0);
}

/* Roll the daily counters when the clock crosses midnight while open. */
static void SyncDay(void) {
    int32_t day = fc_day_of(api->time_epoch(Host()));
    if (day == s_today) {
        return;
    }
    s_today = day;
    s_new_done = 0;
    s_reviews_today = 0;
    SetSettingInt("fc.newday", s_today);
    SetSettingInt("fc.newdone", 0);
    SetSettingInt("fc.rvday", s_today);
    SetSettingInt("fc.rvcount", 0);
}

static void RecordReview(void) {
    ++s_reviews_today;
    SetSettingInt("fc.rvday", s_today);
    SetSettingInt("fc.rvcount", s_reviews_today);
    if (s_last_day != s_today) {
        s_streak = (s_last_day == s_today - 1) ? s_streak + 1 : 1;
        s_last_day = s_today;
        SetSettingInt("fc.lastday", s_last_day);
        SetSettingInt("fc.streak", s_streak);
    }
}

static void RecordNewPulled(int32_t pulled) {
    if (pulled <= 0) {
        return;
    }
    s_new_done += pulled;
    SetSettingInt("fc.newday", s_today);
    SetSettingInt("fc.newdone", s_new_done);
}

/* ---------------------------------------------------------------- deck */

static bool IsNew(const FcCard* card) {
    return card->interval_days == 0 && card->reps == 0 && card->lapses == 0;
}

static int32_t CountDue(void) {
    int32_t i;
    int32_t n = 0;
    for (i = 0; i < s_count; ++i) {
        if (!IsNew(&s_cards[i]) && s_cards[i].due_day <= s_today) {
            ++n;
        }
    }
    return n;
}

static int32_t CountNewCards(void) {
    int32_t i;
    int32_t n = 0;
    for (i = 0; i < s_count; ++i) {
        if (IsNew(&s_cards[i])) {
            ++n;
        }
    }
    return n;
}

static int32_t NewRemaining(void) {
    int32_t left = s_new_cap - s_new_done;
    return left > 0 ? left : 0;
}

static int32_t CountNewAvailable(void) {
    int32_t left = NewRemaining();
    int32_t fresh = CountNewCards();
    return fresh < left ? fresh : left;
}

static int32_t CountDueTomorrow(void) {
    int32_t i;
    int32_t n = 0;
    for (i = 0; i < s_count; ++i) {
        if (s_cards[i].due_day == s_today + 1) {
            ++n;
        }
    }
    return n;
}

static int32_t CountState(int32_t kind) {
    int32_t i;
    int32_t n = 0;
    for (i = 0; i < s_count; ++i) {
        const FcCard* card = &s_cards[i];
        if (kind == 0 && IsNew(card)) {
            ++n;
        } else if (kind == 1 && !IsNew(card) && card->interval_days < 21) {
            ++n;
        } else if (kind == 2 && !IsNew(card) && card->interval_days >= 21) {
            ++n;
        }
    }
    return n;
}

/* A save rewrites the whole file from the model. Dropping damaged lines is
 * the intended repair, but cards past FC_MAX_CARDS are valid user data the
 * model never loaded: never save over them. */
static bool DeckWritable(void) {
    if (s_overflow) {
        Toast("Deck has more than 400 cards; changes not saved");
        return false;
    }
    return true;
}

static bool SaveDeck(void) {
    if (!s_storage_ok) {
        Toast("Storage unavailable");
        return false;
    }
    if (!DeckWritable()) {
        return false;
    }
    if (!fc_save(api, s_cards, s_count)) {
        Toast("Could not save cards");
        return false;
    }
    return true;
}

/* ------------------------------------------------------- reader capture */

static void ZeroMem(void* p, int32_t n) {
    char* c = (char*)p;
    int32_t i;
    for (i = 0; i < n; ++i) {
        c[i] = '\0';
    }
}

static bool IntentsUsable(void) {
    if (api == NULL || api->abi_version != MOS_ABI_VERSION) {
        return false;
    }
    if ((api->caps & MOS_CAP_INTENTS) == 0) {
        return false;
    }
    if (!MOS_HAS_FIELD(api, intent_submit) || !MOS_HAS_FIELD(api, intent_status) ||
        !MOS_HAS_FIELD(api, intent_take) || !MOS_HAS_FIELD(api, intent_finish)) {
        return false;
    }
    return api->intent_submit != NULL && api->intent_status != NULL && api->intent_take != NULL &&
           api->intent_finish != NULL;
}

static bool Utf8Valid(const unsigned char* s, int32_t len) {
    int32_t i = 0;
    while (i < len) {
        unsigned char c = s[i];
        if (c < 0x80) {
            ++i;
        } else if ((c & 0xE0) == 0xC0) {
            uint32_t cp;
            if (i + 1 >= len || (s[i + 1] & 0xC0) != 0x80) {
                return false;
            }
            cp = ((uint32_t)(c & 0x1F) << 6) | (uint32_t)(s[i + 1] & 0x3F);
            if (cp < 0x80) {
                return false;
            }
            i += 2;
        } else if ((c & 0xF0) == 0xE0) {
            uint32_t cp;
            if (i + 2 >= len || (s[i + 1] & 0xC0) != 0x80 || (s[i + 2] & 0xC0) != 0x80) {
                return false;
            }
            cp = ((uint32_t)(c & 0x0F) << 12) | ((uint32_t)(s[i + 1] & 0x3F) << 6) |
                 (uint32_t)(s[i + 2] & 0x3F);
            if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) {
                return false;
            }
            i += 3;
        } else if ((c & 0xF8) == 0xF0) {
            uint32_t cp;
            if (i + 3 >= len || (s[i + 1] & 0xC0) != 0x80 || (s[i + 2] & 0xC0) != 0x80 ||
                (s[i + 3] & 0xC0) != 0x80) {
                return false;
            }
            cp = ((uint32_t)(c & 0x07) << 18) | ((uint32_t)(s[i + 1] & 0x3F) << 12) |
                 ((uint32_t)(s[i + 2] & 0x3F) << 6) | (uint32_t)(s[i + 3] & 0x3F);
            if (cp < 0x10000 || cp > 0x10FFFF) {
                return false;
            }
            i += 4;
        } else {
            return false;
        }
    }
    return true;
}

static bool BoundedString(const char* s, int32_t cap, int32_t* len_out) {
    int32_t n = 0;
    if (s == NULL || cap <= 0) {
        return false;
    }
    while (n < cap && s[n] != '\0') {
        ++n;
    }
    if (n >= cap) {
        return false;
    }
    if (!Utf8Valid((const unsigned char*)s, n)) {
        return false;
    }
    if (len_out != NULL) {
        *len_out = n;
    }
    return true;
}

static bool HasNonSpace(const char* s) {
    int32_t i;
    if (s == NULL) {
        return false;
    }
    for (i = 0; s[i] != '\0'; ++i) {
        if (s[i] != ' ' && s[i] != '\t' && s[i] != '\r' && s[i] != '\n') {
            return true;
        }
    }
    return false;
}

typedef enum {
    DRAFT_OK = 0,
    DRAFT_INVALID,
    DRAFT_TOO_LONG,
} DraftResult;

static DraftResult ValidateDraft(const mos_intent_t* draft) {
    int32_t wl = 0;
    int32_t dl = 0;
    int32_t kl = 0;
    if (draft == NULL) {
        return DRAFT_INVALID;
    }
    if (draft->struct_size != (uint32_t)sizeof(mos_intent_t) ||
        draft->version != MOS_INTENT_VERSION || draft->action != MOS_INTENT_CREATE_FLASHCARD) {
        return DRAFT_INVALID;
    }
    if ((draft->flags & ~(uint32_t)MOS_INTENT_FLAG_HAS_SOURCE) != 0) {
        return DRAFT_INVALID;
    }
    if ((draft->flags & MOS_INTENT_FLAG_HAS_SOURCE) != 0) {
        if (draft->source.struct_size != (uint32_t)sizeof(mos_reading_context_t) ||
            draft->source.version != MOS_READING_CONTEXT_VERSION) {
            return DRAFT_INVALID;
        }
    }
    if (!BoundedString(draft->word, (int32_t)sizeof(draft->word), &wl) ||
        !BoundedString(draft->definition, (int32_t)sizeof(draft->definition), &dl) ||
        !BoundedString(draft->deck, (int32_t)sizeof(draft->deck), &kl)) {
        return DRAFT_INVALID;
    }
    if (wl <= 0 || !HasNonSpace(draft->word) || dl <= 0 || !HasNonSpace(draft->definition)) {
        return DRAFT_INVALID;
    }
    if (wl > FC_FRONT_MAX - 1 || dl > FC_BACK_MAX - 1 || kl > FC_DECK_MAX - 1) {
        return DRAFT_TOO_LONG;
    }
    return DRAFT_OK;
}

static mos_result_t FinishCapture(uint32_t outcome) {
    uint32_t id = s_capture_request_id;
    bool had = s_capture_active && id != 0;
    mos_result_t r = MOS_OK;
    s_capture_active = false;
    s_capture_mode = CAP_NONE;
    s_capture_request_id = 0;
    s_capture_dup_index = -1;
    s_capture_prefill = false;
    if (!had) {
        return MOS_OK;
    }
    if (!IntentsUsable()) {
        return MOS_ERR_UNSUPPORTED;
    }
    r = api->intent_finish(Host(), id, outcome);
    return r;
}

static void ShowCaptureError(const char* message) {
    s_capture_mode = CAP_ERROR;
    fc_copy(s_notice_text, (int32_t)sizeof(s_notice_text), message != NULL ? message : "");
    ShowScreen(SC_CAPTURE_NOTICE);
}

static void ShowCaptureDuplicate(int32_t index) {
    int32_t at = 0;
    char text[192];
    if (!s_capture_active || index < 0 || index >= s_count) {
        ShowCaptureError("Card already exists.\nCancel to return.");
        return;
    }
    s_capture_mode = CAP_DUP;
    s_capture_dup_index = index;
    text[0] = '\0';
    at = fc_append(text, 0, (int32_t)sizeof(text), "Card already exists in deck \"");
    at = fc_append(text, at, (int32_t)sizeof(text), s_cards[index].deck);
    (void)fc_append(text, at, (int32_t)sizeof(text),
                    "\".\nTap Edit existing to change it, or Cancel.");
    fc_copy(s_notice_text, (int32_t)sizeof(s_notice_text), text);
    ShowScreen(SC_CAPTURE_NOTICE);
}

static void HandlePendingIntent(void) {
    mos_intent_result_t res;
    mos_intent_t draft;
    DraftResult check;
    if (!IntentsUsable()) {
        return;
    }
    ZeroMem(&res, (int32_t)sizeof(res));
    res.struct_size = (uint32_t)sizeof(res);
    res.version = MOS_INTENT_VERSION;
    if (api->intent_status(Host(), &res, (uint32_t)sizeof(res)) != MOS_OK) {
        return;
    }
    if (res.state != MOS_INTENT_STATE_PENDING || res.request_id == 0) {
        return;
    }
    s_capture_request_id = res.request_id;
    s_capture_active = true;
    s_capture_mode = CAP_ERROR;
    s_capture_dup_index = -1;
    if (res.action != MOS_INTENT_CREATE_FLASHCARD) {
        ShowCaptureError("Unsupported flashcard request.\nCancel to return.");
        return;
    }
    ZeroMem(&draft, (int32_t)sizeof(draft));
    draft.struct_size = (uint32_t)sizeof(draft);
    draft.version = MOS_INTENT_VERSION;
    if (api->intent_take(Host(), res.request_id, &draft, (uint32_t)sizeof(draft)) != MOS_OK) {
        ShowCaptureError("Could not read the flashcard draft.\nCancel to return.");
        return;
    }
    check = ValidateDraft(&draft);
    if (check == DRAFT_TOO_LONG) {
        ShowCaptureError("This word, definition or deck is too long for one card.\nCancel to return.");
        return;
    }
    if (check != DRAFT_OK) {
        ShowCaptureError("This flashcard draft is invalid.\nCancel to return.");
        return;
    }
    if (!s_storage_ok) {
        ShowCaptureError(s_load_error ? "Could not read cards.\nCancel to return."
                                      : "Storage unavailable.\nCancel to return.");
        return;
    }
    if (s_corrupt > 0) {
        ShowCaptureError("Card storage is damaged.\nCancel to return.");
        return;
    }
    if (s_count >= FC_MAX_CARDS) {
        ShowCaptureError("Deck is full (400 cards).\nCancel to return.");
        return;
    }
    fc_copy(s_capture_front, (int32_t)sizeof(s_capture_front), draft.word);
    fc_copy(s_capture_back, (int32_t)sizeof(s_capture_back), draft.definition);
    fc_copy(s_capture_deck, (int32_t)sizeof(s_capture_deck), draft.deck);
    s_capture_mode = CAP_EDIT;
    s_capture_prefill = true;
    s_edit_index = -1;
    s_edit_return = SC_HOME;
    ShowScreen(SC_EDIT);
}

static bool Earlier(const FcCard* a, const FcCard* b) {
    if (a->due_day != b->due_day) {
        return a->due_day < b->due_day;
    }
    return a->created_day < b->created_day;
}

static void BuildQueue(void) {
    int32_t i;
    int32_t pulled = 0;
    int32_t left;
    s_queue_len = 0;
    s_queue_pos = 0;

    for (i = 0; i < s_count; ++i) {
        FcCard* card = &s_cards[i];
        int32_t at;
        if (IsNew(card) || card->due_day > s_today) {
            continue;
        }
        at = s_queue_len;
        while (at > 0 && Earlier(card, &s_cards[s_queue[at - 1]])) {
            s_queue[at] = s_queue[at - 1];
            --at;
        }
        s_queue[at] = i;
        ++s_queue_len;
    }

    left = NewRemaining();
    for (i = 0; i < s_count && pulled < left && s_queue_len < FC_MAX_CARDS; ++i) {
        if (!IsNew(&s_cards[i])) {
            continue;
        }
        s_queue[s_queue_len++] = i;
        ++pulled;
    }
    RecordNewPulled(pulled);
}

/* --------------------------------------------------------------- render */

static void NextDueText(char* out, int32_t cap) {
    int32_t i;
    int32_t best = 0;
    bool any = false;
    char date[16];
    int32_t at = 0;
    for (i = 0; i < s_count; ++i) {
        if (s_cards[i].due_day > s_today && (!any || s_cards[i].due_day < best)) {
            best = s_cards[i].due_day;
            any = true;
        }
    }
    if (!any) {
        fc_copy(out, cap, "No cards scheduled.");
        return;
    }
    fc_format_date(best, date, (int32_t)sizeof(date));
    if (best - s_today == 1) {
        at = fc_append(out, at, cap, "Next card due tomorrow (");
    } else {
        at = fc_append(out, at, cap, "Next card due in ");
        at = fc_append_int(out, at, cap, best - s_today);
        at = fc_append(out, at, cap, " days (");
    }
    (void)fc_append(out, at, cap, date);
    (void)fc_append(out, fc_len(out), cap, ")");
}

static void RenderHome(void) {
    char cap_text[32];
    char status[96];
    char newtext[32];
    char sub[128];
    int32_t due;
    int32_t fresh;
    int32_t at;
    bool empty;

    SyncDay();
    due = CountDue();
    fresh = CountNewAvailable();
    empty = s_count == 0;

    cap_text[0] = '\0';
    at = fc_append(cap_text, 0, (int32_t)sizeof(cap_text), "New/day ");
    (void)fc_append_int(cap_text, at, (int32_t)sizeof(cap_text), s_new_cap);
    SetChanged(s_cap_btn, cap_text);

    if (empty) {
        if (api->set_rect != NULL) {
            api->set_rect(Host(), s_status,
                          R(s_home_stat_x, s_home_stat_y, s_home_stat_w, s_home_stat_h));
        }
        Style(s_status, EmptyFont(), false, MOS_ALIGN_LEFT);
        SetChanged(s_status, !s_storage_ok ? "Storage unavailable" : (s_load_error ? "Could not read cards" : "No cards yet"));
        Show(s_new_stat, false);
        SetChanged(s_sub, s_storage_ok ? "Import a TSV file to get started." : "Card storage is not available.");
        SetChanged(s_hint,
                   "Copy .tsv files into inbox/, one card per line:\n"
                   "front <tab> back <tab> deck (deck optional)\n"
                   "Use \\n in a field for a line break.\n"
                   "Then tap Import TSV.");
    } else {
        status[0] = '\0';
        at = 0;
        at = fc_append_int(status, at, (int32_t)sizeof(status), due);
        (void)fc_append(status, at, (int32_t)sizeof(status), " due");
        if (api->set_rect != NULL) {
            api->set_rect(Host(), s_status,
                          R(s_home_stat_x, s_home_stat_y, s_home_stat_left_w, s_home_stat_h));
            api->set_rect(Host(), s_new_stat,
                          R(s_home_stat_x + s_home_stat_left_w + s_home_stat_gap, s_home_stat_y,
                            s_home_stat_w - s_home_stat_left_w - s_home_stat_gap, s_home_stat_h));
        }
        Style(s_status, DueFont(), false, MOS_ALIGN_LEFT);
        SetChanged(s_status, status);
        Show(s_new_stat, true);
        Style(s_new_stat, NewFont(), false, MOS_ALIGN_RIGHT);
        newtext[0] = '\0';
        at = 0;
        at = fc_append_int(newtext, at, (int32_t)sizeof(newtext), fresh);
        (void)fc_append(newtext, at, (int32_t)sizeof(newtext), " new");
        SetChanged(s_new_stat, newtext);

        sub[0] = '\0';
        at = 0;
        at = fc_append(sub, at, (int32_t)sizeof(sub), "New today ");
        at = fc_append_int(sub, at, (int32_t)sizeof(sub), s_new_done);
        at = fc_append(sub, at, (int32_t)sizeof(sub), " of ");
        at = fc_append_int(sub, at, (int32_t)sizeof(sub), s_new_cap);
        at = fc_append(sub, at, (int32_t)sizeof(sub), " | ");
        at = fc_append_int(sub, at, (int32_t)sizeof(sub), CountDueTomorrow());
        (void)fc_append(sub, at, (int32_t)sizeof(sub), " due tomorrow");
        SetChanged(s_sub, sub);
        SetChanged(s_hint, "Due cards first, then new cards up to the cap.\nTap Cards to edit or delete.");
    }

    Show(s_home_btn[0], !empty);
    Show(s_home_btn[1], true);
    Show(s_home_btn[2], !empty);
    Show(s_home_btn[3], true);
    Show(s_home_btn[4], !empty);
    Show(s_home_btn[5], !empty);
    if (!empty) {
        bool ready = due + fresh > 0;
        SetChanged(s_home_btn[0], ready ? "Review" : "Nothing due");
        api->set_enabled(Host(), s_home_btn[0], ready);
    }
    DrawHomePlate();
}

/* Labels are top-aligned, so measure the prompt and centre its box in the
 * question area. Falls back to the whole slot when metrics are unavailable. */
static void PlaceFrontLabel(const char* text, int32_t size) {
    int32_t measured_h = 0;
    int32_t measured_w = 0;
    const void* font = NULL;
    if (api->font_load != NULL) {
        font = api->font_load(Host(), NULL, size);
    }
    if (font != NULL && api->text_measure != NULL) {
        api->text_measure(Host(), font, text, s_front_w, &measured_w, &measured_h);
    }
    (void)measured_w;
    if (font != NULL && api->font_free != NULL) {
        api->font_free(Host(), font);
    }
    if (api->set_rect == NULL) {
        return;
    }
    if (measured_h > 0 && measured_h + 16 <= s_front_slot_h) {
        int32_t y = s_front_slot_y + (s_front_slot_h - measured_h) / 2;
        api->set_rect(Host(), s_rev_front, R(s_front_x, y, s_front_w, measured_h + 8));
    } else {
        api->set_rect(Host(), s_rev_front, R(s_front_x, s_front_slot_y, s_front_w, s_front_slot_h));
    }
}

static void PlaceBackLabel(void) {
    if (api->set_rect == NULL) {
        return;
    }
    api->set_rect(Host(), s_rev_back, R(s_back_x, s_rev_back_top, s_back_w, s_rev_back_h));
}

static void RenderReview(void) {
    FcCard* card;
    char meta[128];
    char detail[256];
    int32_t at;
    int32_t len;
    int32_t size;
    bool complete = s_queue_pos >= s_queue_len;
    bool split = complete || s_revealed;

    s_front_slot_y = s_rev_content_top;
    s_front_slot_h = split ? s_rev_split_front_h : (s_rev_content_bottom - s_rev_content_top);
    if (s_front_slot_h < 1) {
        s_front_slot_h = 1;
    }

    if (complete) {
        char next[160];
        NextDueText(next, (int32_t)sizeof(next));
        SetChanged(s_rev_title, "Review");
        SetChanged(s_rev_meta, "Session complete");
        SetChanged(s_rev_state, "DONE");
        len = fc_len("Done for today");
        size = FrontFont(len);
        Style(s_rev_front, size, false, MOS_ALIGN_CENTER);
        SetChanged(s_rev_front, "Done for today");
        PlaceFrontLabel("Done for today", size);
        detail[0] = '\0';
        at = fc_append(detail, 0, (int32_t)sizeof(detail), "Reviewed ");
        at = fc_append_int(detail, at, (int32_t)sizeof(detail), s_session_done);
        at = fc_append(detail, at, (int32_t)sizeof(detail), " cards this session.\n");
        (void)fc_append(detail, at, (int32_t)sizeof(detail), next);
        SetChanged(s_rev_back, detail);
        PlaceBackLabel();
        Show(s_rev_back, true);
        Show(s_rev_show, false);
        for (int32_t i = 0; i < 4; ++i) {
            Show(s_rev_grade[i], false);
        }
        Show(s_rev_done_btn, true);
        Show(s_rev_exit, false);
        DrawReviewPlate();
        return;
    }

    card = &s_cards[s_queue[s_queue_pos]];
    SetChanged(s_rev_title, "Review");
    meta[0] = '\0';
    at = fc_append(meta, 0, (int32_t)sizeof(meta), card->deck);
    at = fc_append(meta, at, (int32_t)sizeof(meta), IsNew(card) ? " | new | " : " | review | ");
    at = fc_append_int(meta, at, (int32_t)sizeof(meta), s_queue_pos + 1);
    at = fc_append_char(meta, at, (int32_t)sizeof(meta), '/');
    (void)fc_append_int(meta, at, (int32_t)sizeof(meta), s_queue_len);
    SetChanged(s_rev_meta, meta);
    SetChanged(s_rev_state, s_revealed ? "ANSWER" : "FRONT");

    len = fc_len(card->front);
    size = FrontFont(len);
    Style(s_rev_front, size, false, MOS_ALIGN_CENTER);
    SetChanged(s_rev_front, card->front);
    PlaceFrontLabel(card->front, size);
    PlaceBackLabel();
    SetChanged(s_rev_back, card->back);
    Show(s_rev_back, s_revealed);
    Show(s_rev_show, !s_revealed);
    for (int32_t i = 0; i < 4; ++i) {
        Show(s_rev_grade[i], s_revealed);
    }
    Show(s_rev_done_btn, false);
    Show(s_rev_exit, true);
    DrawReviewPlate();
}

static void UpdateChipStyles(const char* active) {
    int32_t i;
    for (i = 0; i < FC_DECK_CHIPS; ++i) {
        bool on;
        if (s_edit_chip[i] == NULL) {
            continue;
        }
        on = active != NULL && active[0] != '\0' && s_chip_deck[i][0] != '\0' &&
             fc_same(active, s_chip_deck[i]);
        StyleButton(s_edit_chip[i], ChipFont(), on, MOS_ALIGN_CENTER);
    }
}

static void CollectDecks(const char* current) {
    int32_t n = 0;
    int32_t i;
    int32_t j;
    bool dup;
    for (i = 0; i < FC_DECK_CHIPS; ++i) {
        s_chip_deck[i][0] = '\0';
    }
    fc_copy(s_chip_deck[0], FC_DECK_MAX, "default");
    n = 1;
    if (current != NULL && current[0] != '\0' && !fc_same(current, "default") &&
        n < FC_DECK_CHIPS) {
        fc_copy(s_chip_deck[n], FC_DECK_MAX, current);
        ++n;
    }
    for (i = 0; i < s_count && n < FC_DECK_CHIPS; ++i) {
        if (s_cards[i].deck[0] == '\0') {
            continue;
        }
        dup = false;
        for (j = 0; j < n; ++j) {
            if (fc_same(s_cards[i].deck, s_chip_deck[j])) {
                dup = true;
                break;
            }
        }
        if (!dup) {
            fc_copy(s_chip_deck[n], FC_DECK_MAX, s_cards[i].deck);
            ++n;
        }
    }
    for (i = 0; i < FC_DECK_CHIPS; ++i) {
        if (s_edit_chip[i] == NULL) {
            continue;
        }
        if (i < n) {
            SetText(s_edit_chip[i], s_chip_deck[i]);
            Show(s_edit_chip[i], true);
        } else {
            SetText(s_edit_chip[i], "");
            Show(s_edit_chip[i], false);
        }
    }
}

static void RenderEditor(void) {
    char escaped[FC_BACK_MAX * 2];
    char active[FC_DECK_MAX];
    const char* current;
    bool editing = s_edit_index >= 0 && s_edit_index < s_count;

    if (editing) {
        FcCard* card = &s_cards[s_edit_index];
        SetChanged(s_edit_title, "Edit card");
        SetText(s_edit_front, card->front);
        if (s_multiline_back) {
            SetText(s_edit_back, card->back);
        } else {
            fc_escape_user(card->back, escaped, (int32_t)sizeof(escaped));
            SetText(s_edit_back, escaped);
        }
        SetText(s_edit_deck, card->deck);
        Show(s_edit_delete, !s_capture_active);
        current = card->deck;
    } else if (s_capture_active && s_capture_prefill) {
        SetChanged(s_edit_title, "New card");
        SetText(s_edit_front, s_capture_front);
        if (s_multiline_back) {
            SetText(s_edit_back, s_capture_back);
        } else {
            fc_escape_user(s_capture_back, escaped, (int32_t)sizeof(escaped));
            SetText(s_edit_back, escaped);
        }
        SetText(s_edit_deck, s_capture_deck);
        Show(s_edit_delete, false);
        current = s_capture_deck;
    } else {
        SetChanged(s_edit_title, "New card");
        SetText(s_edit_front, "");
        SetText(s_edit_back, "");
        SetText(s_edit_deck, "");
        Show(s_edit_delete, false);
        current = "";
    }
    SetChanged(s_edit_hint, s_multiline_back ? "Line breaks allowed" : "Use \\n for a line break");
    CollectDecks(current);
    fc_copy(active, (int32_t)sizeof(active), current != NULL && current[0] != '\0' ? current : "default");
    UpdateChipStyles(active);
}

static void RenderList(void) {
    char title[64];
    int32_t i;
    int32_t at;
    api->clear(Host(), s_list);
    title[0] = '\0';
    at = fc_append(title, 0, (int32_t)sizeof(title), "Cards (");
    at = fc_append_int(title, at, (int32_t)sizeof(title), s_count);
    (void)fc_append_char(title, at, (int32_t)sizeof(title), ')');
    SetChanged(s_list_title, title);

    if (s_count == 0) {
        api->list_row_add(Host(), s_list, "No cards yet");
        return;
    }
    for (i = 0; i < s_count && i < FC_MAX_CARDS; ++i) {
        char row[FC_FRONT_MAX + FC_DECK_MAX + 8];
        int32_t rat = 0;
        row[0] = '\0';
        rat = fc_append(row, rat, (int32_t)sizeof(row), s_cards[i].front);
        rat = fc_append(row, rat, (int32_t)sizeof(row), "  |  ");
        (void)fc_append(row, rat, (int32_t)sizeof(row), s_cards[i].deck);
        api->list_row_add(Host(), s_list, row);
        s_list_map[i] = i;
    }
}

static void RenderStats(void) {
    char line[128];
    int32_t i;
    static const char* k_labels[6] = {
        "Reviews today: ",
        "Day streak: ",
        "Due tomorrow: ",
        "Total cards: ",
        "New / learning / mature: ",
        "Lapses: ",
    };
    int32_t values[3];
    int32_t total_lapses = 0;
    SyncDay();
    for (i = 0; i < s_count; ++i) {
        total_lapses += s_cards[i].lapses;
    }
    values[0] = CountState(0);
    values[1] = CountState(1);
    values[2] = CountState(2);

    line[0] = '\0';
    (void)fc_append(line, 0, (int32_t)sizeof(line), k_labels[0]);
    (void)fc_append_int(line, fc_len(line), (int32_t)sizeof(line), s_reviews_today);
    SetChanged(s_stats_line[0], line);

    line[0] = '\0';
    (void)fc_append(line, 0, (int32_t)sizeof(line), k_labels[1]);
    (void)fc_append_int(line, fc_len(line), (int32_t)sizeof(line), s_streak);
    SetChanged(s_stats_line[1], line);

    line[0] = '\0';
    (void)fc_append(line, 0, (int32_t)sizeof(line), k_labels[2]);
    (void)fc_append_int(line, fc_len(line), (int32_t)sizeof(line), CountDueTomorrow());
    SetChanged(s_stats_line[2], line);

    line[0] = '\0';
    (void)fc_append(line, 0, (int32_t)sizeof(line), k_labels[3]);
    (void)fc_append_int(line, fc_len(line), (int32_t)sizeof(line), s_count);
    SetChanged(s_stats_line[3], line);

    line[0] = '\0';
    (void)fc_append(line, 0, (int32_t)sizeof(line), k_labels[4]);
    (void)fc_append_int(line, fc_len(line), (int32_t)sizeof(line), values[0]);
    (void)fc_append(line, fc_len(line), (int32_t)sizeof(line), " / ");
    (void)fc_append_int(line, fc_len(line), (int32_t)sizeof(line), values[1]);
    (void)fc_append(line, fc_len(line), (int32_t)sizeof(line), " / ");
    (void)fc_append_int(line, fc_len(line), (int32_t)sizeof(line), values[2]);
    SetChanged(s_stats_line[4], line);

    line[0] = '\0';
    (void)fc_append(line, 0, (int32_t)sizeof(line), k_labels[5]);
    (void)fc_append_int(line, fc_len(line), (int32_t)sizeof(line), total_lapses);
    SetChanged(s_stats_line[5], line);
}

static void RenderNotice(void) {
    bool dup = s_capture_mode == CAP_DUP;
    int32_t btn_w = (s_notice_inner_w - s_notice_gap) / 2;
    if (btn_w < 20) {
        btn_w = 20;
    }
    if (api->set_rect != NULL && s_notice_primary != NULL && s_notice_cancel != NULL) {
        mos_rect_t half = R(s_notice_pad, s_notice_y, btn_w, s_notice_h);
        mos_rect_t half2 = R(s_notice_pad + btn_w + s_notice_gap, s_notice_y,
                             s_notice_inner_w - btn_w - s_notice_gap, s_notice_h);
        mos_rect_t full = R(s_notice_pad, s_notice_y, s_notice_inner_w, s_notice_h);
        api->set_rect(Host(), s_notice_primary, half);
        api->set_rect(Host(), s_notice_cancel, dup ? half2 : full);
    }
    SetChanged(s_notice_title, dup ? "Card already exists" : "Cannot add card");
    SetChanged(s_notice_msg, s_notice_text);
    SetChanged(s_notice_primary, "Edit existing");
    Show(s_notice_primary, dup);
}

/* ------------------------------------------------------------ visibility */

static void HideAll(void) {
    Show(s_home_plate, false);
    Show(s_home_title, false);
    Show(s_cap_btn, false);
    Show(s_status, false);
    Show(s_new_stat, false);
    Show(s_sub, false);
    Show(s_hint, false);
    for (int32_t i = 0; i < 6; ++i) {
        Show(s_home_btn[i], false);
    }
    Show(s_rev_plate, false);
    Show(s_rev_title, false);
    Show(s_rev_exit, false);
    Show(s_rev_meta, false);
    Show(s_rev_state, false);
    Show(s_rev_front, false);
    Show(s_rev_back, false);
    Show(s_rev_show, false);
    for (int32_t i = 0; i < 4; ++i) {
        Show(s_rev_grade[i], false);
    }
    Show(s_rev_done_btn, false);
    Show(s_edit_title, false);
    Show(s_edit_lbl_front, false);
    Show(s_edit_front, false);
    Show(s_edit_lbl_back, false);
    Show(s_edit_hint, false);
    Show(s_edit_back, false);
    Show(s_edit_lbl_deck, false);
    Show(s_edit_deck, false);
    Show(s_edit_save, false);
    Show(s_edit_cancel, false);
    Show(s_edit_delete, false);
    for (int32_t i = 0; i < FC_DECK_CHIPS; ++i) {
        Show(s_edit_chip[i], false);
    }
    Show(s_list_title, false);
    Show(s_list, false);
    Show(s_list_back, false);
    Show(s_stats_title, false);
    for (int32_t i = 0; i < 6; ++i) {
        Show(s_stats_line[i], false);
    }
    Show(s_stats_back, false);
    Show(s_notice_title, false);
    Show(s_notice_msg, false);
    Show(s_notice_primary, false);
    Show(s_notice_cancel, false);
}

static void ShowScreen(Screen target) {
    s_screen = target;
    HideAll();
    switch (target) {
        case SC_HOME:
            Show(s_home_plate, true);
            Show(s_home_title, true);
            Show(s_cap_btn, true);
            Show(s_status, true);
            Show(s_sub, true);
            Show(s_hint, true);
            for (int32_t i = 0; i < 6; ++i) {
                Show(s_home_btn[i], true);
            }
            break;
        case SC_REVIEW:
            Show(s_rev_plate, true);
            Show(s_rev_title, true);
            Show(s_rev_exit, true);
            Show(s_rev_meta, true);
            Show(s_rev_state, true);
            Show(s_rev_front, true);
            Show(s_rev_back, true);
            Show(s_rev_show, true);
            for (int32_t i = 0; i < 4; ++i) {
                Show(s_rev_grade[i], true);
            }
            break;
        case SC_EDIT:
            Show(s_edit_title, true);
            Show(s_edit_lbl_front, true);
            Show(s_edit_front, true);
            Show(s_edit_lbl_back, true);
            Show(s_edit_hint, true);
            Show(s_edit_back, true);
            Show(s_edit_lbl_deck, true);
            Show(s_edit_deck, true);
            Show(s_edit_save, true);
            Show(s_edit_cancel, true);
            break;
        case SC_LIST:
            Show(s_list_title, true);
            Show(s_list, true);
            Show(s_list_back, true);
            break;
        case SC_STATS:
            Show(s_stats_title, true);
            for (int32_t i = 0; i < 6; ++i) {
                Show(s_stats_line[i], true);
            }
            Show(s_stats_back, true);
            break;
        case SC_CAPTURE_NOTICE:
            Show(s_notice_title, true);
            Show(s_notice_msg, true);
            Show(s_notice_primary, true);
            Show(s_notice_cancel, true);
            break;
    }
    Refresh(MOS_REFRESH_FULL);
    switch (target) {
        case SC_HOME:
            RenderHome();
            break;
        case SC_REVIEW:
            RenderReview();
            break;
        case SC_EDIT:
            RenderEditor();
            break;
        case SC_LIST:
            RenderList();
            break;
        case SC_STATS:
            RenderStats();
            break;
        case SC_CAPTURE_NOTICE:
            RenderNotice();
            break;
    }
}

/* ------------------------------------------------------------- actions */

static void OpenEditor(int32_t index, Screen from) {
    s_edit_index = index;
    s_edit_return = from;
    ShowScreen(SC_EDIT);
}

static void OnFieldClick(void* widget, mos_event_t event, void* data, void* context) {
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK && widget != NULL && api->focus != NULL) {
        api->focus(Host(), widget);
    }
}

static void OnDeckChip(void* widget, mos_event_t event, void* data, void* context) {
    int32_t idx = (int32_t)(intptr_t)context;
    (void)widget;
    (void)data;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (idx < 0 || idx >= FC_DECK_CHIPS) {
        return;
    }
    if (s_chip_deck[idx][0] == '\0') {
        return;
    }
    SetText(s_edit_deck, s_chip_deck[idx]);
    UpdateChipStyles(s_chip_deck[idx]);
    Refresh(MOS_REFRESH_PARTIAL);
}

static void OnCap(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    s_new_cap = s_new_cap == 10 ? 20 : (s_new_cap == 20 ? 30 : 10);
    SetSettingInt("fc.newcap", s_new_cap);
    Toast(s_new_cap == 10 ? "New cards per day: 10" : (s_new_cap == 20 ? "New cards per day: 20" : "New cards per day: 30"));
    Refresh(MOS_REFRESH_PARTIAL);
    RenderHome();
}

static void OnReview(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    SyncDay();
    BuildQueue();
    if (s_queue_len == 0) {
        Toast("Nothing due today");
        Refresh(MOS_REFRESH_PARTIAL);
        RenderHome();
        return;
    }
    s_revealed = false;
    s_session_done = 0;
    ShowScreen(SC_REVIEW);
}

static void OnShowAnswer(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK || s_screen != SC_REVIEW) {
        return;
    }
    s_revealed = true;
    Refresh(MOS_REFRESH_PARTIAL);
    RenderReview();
}

static void OnGrade(void* widget, mos_event_t event, void* data, void* context) {
    int32_t grade;
    (void)widget;
    (void)data;
    if (event != MOS_EVENT_CLICK || s_screen != SC_REVIEW) {
        return;
    }
    if (!s_revealed || s_queue_pos >= s_queue_len) {
        return;
    }
    grade = (int32_t)(intptr_t)context;
    if (grade < 0 || grade > 3) {
        return;
    }
    fc_grade(&s_cards[s_queue[s_queue_pos]], (FcGrade)grade, s_today);
    RecordReview();
    ++s_queue_pos;
    ++s_session_done;
    s_revealed = false;
    (void)SaveDeck();
    Refresh(MOS_REFRESH_PARTIAL);
    RenderReview();
}

static void OnExitReview(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    ShowScreen(SC_HOME);
}

static void OnAddCard(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    OpenEditor(-1, SC_HOME);
}

static void OnCards(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    ShowScreen(SC_LIST);
}

static void OnListRow(void* widget, mos_event_t event, void* data, void* context) {
    int32_t row = 0;
    (void)widget;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (data != NULL) {
        row = *(const int32_t*)data;
    }
    if (row < 0 || row >= s_count) {
        return;
    }
    OpenEditor(s_list_map[row], SC_LIST);
}

static void OnImport(void* widget, mos_event_t event, void* data, void* context) {
    FcImportResult result;
    char text[96];
    int32_t at;
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    SyncDay();
    if (!DeckWritable()) {
        return;
    }
    if (!fc_import(api, s_cards, FC_MAX_CARDS, &s_count, s_today, &result)) {
        Toast("Could not read inbox/");
        return;
    }
    if (result.added > 0) {
        (void)SaveDeck();
    }
    text[0] = '\0';
    if (result.files == 0) {
        Toast("No .tsv files in inbox/");
        return;
    }
    at = fc_append(text, 0, (int32_t)sizeof(text), "Imported ");
    at = fc_append_int(text, at, (int32_t)sizeof(text), result.added);
    at = fc_append(text, at, (int32_t)sizeof(text), " card");
    if (result.added != 1) {
        at = fc_append_char(text, at, (int32_t)sizeof(text), 's');
    }
    if (result.duplicates > 0) {
        at = fc_append(text, at, (int32_t)sizeof(text), ", ");
        at = fc_append_int(text, at, (int32_t)sizeof(text), result.duplicates);
        at = fc_append(text, at, (int32_t)sizeof(text), " duplicate");
        if (result.duplicates != 1) {
            at = fc_append_char(text, at, (int32_t)sizeof(text), 's');
        }
    }
    if (result.bad_lines > 0) {
        at = fc_append(text, at, (int32_t)sizeof(text), ", ");
        at = fc_append_int(text, at, (int32_t)sizeof(text), result.bad_lines);
        at = fc_append(text, at, (int32_t)sizeof(text), " skipped");
    }
    if (result.full) {
        (void)fc_append(text, at, (int32_t)sizeof(text), " (deck full)");
    }
    Toast(text);
    Refresh(MOS_REFRESH_FULL);
    if (s_screen == SC_HOME) {
        RenderHome();
    }
}

static void OnExport(void* widget, mos_event_t event, void* data, void* context) {
    char name[96];
    char text[96];
    int32_t written;
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (s_count == 0) {
        Toast("No cards to export");
        return;
    }
    written = fc_export(api, s_cards, s_count, name, (int32_t)sizeof(name));
    if (written < 0) {
        Toast("Export failed (storage)");
        return;
    }
    text[0] = '\0';
    (void)fc_append(text, 0, (int32_t)sizeof(text), "Exported ");
    (void)fc_append_int(text, fc_len(text), (int32_t)sizeof(text), written);
    (void)fc_append(text, fc_len(text), (int32_t)sizeof(text), " cards to export/");
    Toast(text);
}

static void OnStats(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    ShowScreen(SC_STATS);
}

static bool DecodeUserField(const char* in, char* out, int32_t cap, bool* too_long) {
    int32_t i = 0;
    int32_t w = 0;
    if (too_long != NULL) {
        *too_long = false;
    }
    if (out == NULL || cap <= 0) {
        return false;
    }
    out[0] = '\0';
    if (in == NULL) {
        return true;
    }
    while (in[i] != '\0') {
        char c = in[i];
        if (c == '\\' && in[i + 1] != '\0') {
            char next = in[i + 1];
            if (next == 'n') {
                c = '\n';
                i += 2;
            } else if (next == 't') {
                c = '\t';
                i += 2;
            } else if (next == '\\') {
                c = '\\';
                i += 2;
            } else {
                ++i;
            }
        } else {
            ++i;
        }
        if (w >= cap - 1) {
            if (too_long != NULL) {
                *too_long = true;
            }
            out[w] = '\0';
            return false;
        }
        out[w++] = c;
    }
    out[w] = '\0';
    return true;
}

static bool CopyRawField(const char* in, char* out, int32_t cap, bool* too_long) {
    int32_t i = 0;
    if (too_long != NULL) {
        *too_long = false;
    }
    if (out == NULL || cap <= 0) {
        return false;
    }
    out[0] = '\0';
    if (in == NULL) {
        return true;
    }
    while (in[i] != '\0') {
        if (i >= cap - 1) {
            if (too_long != NULL) {
                *too_long = true;
            }
            out[i < cap ? i : cap - 1] = '\0';
            return false;
        }
        out[i] = in[i];
        ++i;
    }
    out[i] = '\0';
    return true;
}

static bool ReadCaptureFields(char* front, char* back, char* deck) {
    const char* text;
    bool too_long = false;
    int32_t i;
    text = api->get_text(Host(), s_edit_front);
    if (!DecodeUserField(text, front, FC_FRONT_MAX, &too_long)) {
        Toast(too_long ? "Front is too long for a card" : "Could not read front");
        return false;
    }
    for (i = 0; front[i] != '\0'; ++i) {
        if (front[i] == '\n' || front[i] == '\t') {
            front[i] = ' ';
        }
    }
    fc_trim(front);
    if (front[0] == '\0') {
        Toast("Front cannot be empty");
        return false;
    }
    text = api->get_text(Host(), s_edit_back);
    if (s_multiline_back) {
        if (!CopyRawField(text, back, FC_BACK_MAX, &too_long)) {
            Toast(too_long ? "Back is too long for a card" : "Could not read back");
            return false;
        }
    } else if (!DecodeUserField(text, back, FC_BACK_MAX, &too_long)) {
        Toast(too_long ? "Back is too long for a card" : "Could not read back");
        return false;
    }
    text = api->get_text(Host(), s_edit_deck);
    if (!DecodeUserField(text, deck, FC_DECK_MAX, &too_long)) {
        Toast(too_long ? "Deck is too long for a card" : "Could not read deck");
        return false;
    }
    fc_trim(deck);
    if (deck[0] == '\0') {
        fc_copy(deck, FC_DECK_MAX, "default");
    }
    return true;
}

static bool SameCardFields(const FcCard* card, const char* front, const char* back, const char* deck) {
    return fc_same(card->front, front) && fc_same(card->back, back) && fc_same(card->deck, deck);
}

static void CaptureSave(void) {
    char front[FC_FRONT_MAX];
    char back[FC_BACK_MAX];
    char deck[FC_DECK_MAX];
    int32_t idx = s_edit_index;
    int32_t i;
    mos_result_t finish_result;
    if (!s_capture_active || s_screen != SC_EDIT) {
        return;
    }
    if (!ReadCaptureFields(front, back, deck)) {
        return; /* keep the draft editor usable, no finish */
    }
    if (!DeckWritable()) {
        return;
    }
    if (idx < 0 || idx >= s_count) {
        if (s_count >= FC_MAX_CARDS) {
            Toast("Deck is full");
            return;
        }
        for (i = 0; i < s_count; ++i) {
            if (SameCardFields(&s_cards[i], front, back, deck)) {
                ShowCaptureDuplicate(i);
                return;
            }
        }
        fc_copy(s_cards[s_count].front, (int32_t)sizeof(s_cards[s_count].front), front);
        fc_copy(s_cards[s_count].back, (int32_t)sizeof(s_cards[s_count].back), back);
        fc_copy(s_cards[s_count].deck, (int32_t)sizeof(s_cards[s_count].deck), deck);
        fc_new_card(&s_cards[s_count], s_today);
        ++s_count;
        if (!fc_save(api, s_cards, s_count)) {
            --s_count;
            ZeroMem(&s_cards[s_count], (int32_t)sizeof(FcCard));
            Toast("Could not save cards");
            return;
        }
    } else {
        FcCard backup;
        for (i = 0; i < s_count; ++i) {
            if (i != idx && SameCardFields(&s_cards[i], front, back, deck)) {
                ShowCaptureDuplicate(i);
                return;
            }
        }
        backup = s_cards[idx];
        fc_copy(s_cards[idx].front, (int32_t)sizeof(s_cards[idx].front), front);
        fc_copy(s_cards[idx].back, (int32_t)sizeof(s_cards[idx].back), back);
        fc_copy(s_cards[idx].deck, (int32_t)sizeof(s_cards[idx].deck), deck);
        if (!fc_save(api, s_cards, s_count)) {
            s_cards[idx] = backup;
            Toast("Could not save cards");
            return;
        }
    }
    finish_result = FinishCapture(MOS_INTENT_OUTCOME_OK);
    if (finish_result == MOS_OK) {
        Toast("Card saved");
    } else {
        Toast("Card saved, but could not return to Reader");
    }
    ShowScreen(SC_HOME);
}

static void OnNoticePrimary(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK || !s_capture_active || s_capture_mode != CAP_DUP) {
        return;
    }
    if (s_capture_dup_index < 0 || s_capture_dup_index >= s_count) {
        ShowCaptureError("The existing card is no longer available.\nCancel to return.");
        return;
    }
    s_edit_index = s_capture_dup_index;
    s_capture_mode = CAP_EDIT;
    s_capture_prefill = false;
    ShowScreen(SC_EDIT);
}

static void OnNoticeCancel(void* widget, mos_event_t event, void* data, void* context) {
    mos_result_t finish_result = MOS_OK;
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (s_capture_active) {
        finish_result = FinishCapture(MOS_INTENT_OUTCOME_CANCELLED);
        if (finish_result != MOS_OK) {
            Toast("Could not return to Reader");
        }
    }
    ShowScreen(SC_HOME);
}

static void OnEditorCancel(void* widget, mos_event_t event, void* data, void* context) {
    mos_result_t finish_result = MOS_OK;
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (s_capture_active) {
        finish_result = FinishCapture(MOS_INTENT_OUTCOME_CANCELLED);
        if (finish_result != MOS_OK) {
            Toast("Could not return to Reader");
        }
        ShowScreen(SC_HOME);
        return;
    }
    ShowScreen(s_edit_return);
}

static void OnEditorSave(void* widget, mos_event_t event, void* data, void* context) {
    char front_raw[FC_FRONT_MAX * 2];
    char back_raw[FC_BACK_MAX * 2];
    char deck_raw[FC_DECK_MAX * 2];
    char front[FC_FRONT_MAX];
    char back[FC_BACK_MAX];
    char deck[FC_DECK_MAX];
    const char* text;
    int32_t i;
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (s_capture_active) {
        CaptureSave();
        return;
    }
    text = api->get_text(Host(), s_edit_front);
    fc_copy(front_raw, (int32_t)sizeof(front_raw), text);
    text = api->get_text(Host(), s_edit_back);
    fc_copy(back_raw, (int32_t)sizeof(back_raw), text);
    text = api->get_text(Host(), s_edit_deck);
    fc_copy(deck_raw, (int32_t)sizeof(deck_raw), text);

    (void)fc_unescape_user(front_raw, front, (int32_t)sizeof(front));
    for (i = 0; front[i] != '\0'; ++i) {
        if (front[i] == '\n' || front[i] == '\t') {
            front[i] = ' ';
        }
    }
    fc_trim(front);
    if (front[0] == '\0') {
        Toast("Front cannot be empty");
        return;
    }
    if (s_multiline_back) {
        fc_copy(back, (int32_t)sizeof(back), back_raw);
    } else {
        (void)fc_unescape_user(back_raw, back, (int32_t)sizeof(back));
    }
    (void)fc_unescape_user(deck_raw, deck, (int32_t)sizeof(deck));
    fc_trim(deck);
    if (deck[0] == '\0') {
        fc_copy(deck, (int32_t)sizeof(deck), "default");
    }

    if (s_edit_index >= 0 && s_edit_index < s_count) {
        FcCard* card = &s_cards[s_edit_index];
        fc_copy(card->front, (int32_t)sizeof(card->front), front);
        fc_copy(card->back, (int32_t)sizeof(card->back), back);
        fc_copy(card->deck, (int32_t)sizeof(card->deck), deck);
    } else {
        if (s_count >= FC_MAX_CARDS) {
            Toast("Deck is full");
            return;
        }
        fc_copy(s_cards[s_count].front, (int32_t)sizeof(s_cards[s_count].front), front);
        fc_copy(s_cards[s_count].back, (int32_t)sizeof(s_cards[s_count].back), back);
        fc_copy(s_cards[s_count].deck, (int32_t)sizeof(s_cards[s_count].deck), deck);
        fc_new_card(&s_cards[s_count], s_today);
        ++s_count;
    }
    if (SaveDeck()) {
        Toast("Card saved");
    }
    ShowScreen(s_edit_return);
}

static void OnDeleteAnswer(void* widget, mos_event_t event, void* data, void* context) {
    int32_t answer = 0;
    int32_t i;
    (void)widget;
    (void)context;
    if (event != MOS_EVENT_SUBMIT) {
        return;
    }
    if (data != NULL) {
        answer = *(const int32_t*)data;
    }
    if (!answer) {
        return;
    }
    if (s_edit_index >= 0 && s_edit_index < s_count) {
        for (i = s_edit_index; i < s_count - 1; ++i) {
            s_cards[i] = s_cards[i + 1];
        }
        --s_count;
        if (SaveDeck()) {
            Toast("Card deleted");
        }
    }
    ShowScreen(s_edit_return);
}

static void OnEditorDelete(void* widget, mos_event_t event, void* data, void* context) {
    char text[FC_FRONT_MAX + 48];
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (s_edit_index < 0 || s_edit_index >= s_count) {
        return;
    }
    text[0] = '\0';
    (void)fc_append(text, 0, (int32_t)sizeof(text), "Delete this card?\n");
    (void)fc_append(text, fc_len(text), (int32_t)sizeof(text), s_cards[s_edit_index].front);
    if (api->dialog_confirm != NULL) {
        api->dialog_confirm(Host(), "Delete card", text, OnDeleteAnswer, NULL);
    }
}

/* ---------------------------------------------------------------- layout */

static void BuildUi(void) {
    void* host = Host();
    void* root;
    int32_t min_dim = s_w < s_h ? s_w : s_h;
    int32_t pad = Clamp(min_dim / 28, 16, 32);
    int32_t gap = Clamp(s_h / 90, 6, 14);
    int32_t title_h = Clamp(s_h / 18, 36, 68);
    int32_t inner_w = s_w - 2 * pad;
    int32_t cap_w = Clamp(s_w / 4, 140, 180);
    int32_t cap_h = Clamp(title_h, 44, 52);
    int32_t header_h = title_h > cap_h ? title_h : cap_h;
    int32_t title_y = pad + (header_h - title_h) / 2;
    int32_t cap_y = pad + (header_h - cap_h) / 2;
    int32_t content_top = pad + header_h + gap;
    int32_t i;

    s_title_h = title_h;
    s_landscape = s_w > s_h;
    s_compact = s_h < 600;

    /* home geometry */
    int32_t hint_h;
    int32_t hint_y;
    int32_t hint_font;
    int32_t hero_x;
    int32_t hero_y;
    int32_t hero_w;
    int32_t hero_h;
    int32_t home_x[6];
    int32_t home_y[6];
    int32_t home_w[6];
    int32_t home_h[6];
    int32_t primary_h;
    int32_t row_h;

    /* review geometry */
    int32_t rev_btn_h = Clamp(s_h / 14, 52, 84);
    int32_t rev_bottom_y = s_h - pad - rev_btn_h;
    int32_t meta_y = pad + header_h + 2;
    int32_t meta_h = s_compact ? 24 : 28;
    int32_t card_top = meta_y + meta_h + gap;
    int32_t card_bottom = rev_bottom_y - gap;
    int32_t card_h = card_bottom - card_top;
    int32_t card_w;
    int32_t card_x;
    int32_t rev_title_w = inner_w - 130 - gap;
    int32_t state_w = s_compact ? 120 : (s_landscape ? 160 : 140);

    /* editor geometry */
    int32_t edit_btn_h = Clamp(s_h / 15, 50, 76);
    int32_t edit_bottom_y = s_h - pad - edit_btn_h;
    int32_t label_h = s_compact ? 22 : (s_landscape ? 26 : 30);
    int32_t field_h = s_compact ? 44 : (s_landscape ? 52 : 64);
    int32_t chips_h = s_compact ? 40 : (s_landscape ? 46 : 52);
    int32_t field_gap = s_compact ? 6 : (s_landscape ? 8 : 12);
    int32_t content_top_e = pad + header_h + gap;
    int32_t content_bottom_e = edit_bottom_y - gap;
    int32_t available_e = content_bottom_e - content_top_e;
    int32_t other_e = label_h + field_h + field_gap + label_h + field_gap + label_h + field_h +
                      field_gap + chips_h;
    int32_t back_h = available_e - other_e;
    int32_t back_min = s_compact ? 44 : field_h;
    int32_t back_max = s_compact ? 96 : (s_landscape ? 200 : 460);
    int32_t edit_label_font = s_compact ? 20 : (s_landscape ? 22 : 26);
    int32_t edit_hint_font = s_compact ? 16 : (s_landscape ? 18 : 20);
    int32_t y;
    int32_t front_lbl_y;
    int32_t front_field_y;
    int32_t back_lbl_y;
    int32_t back_field_y;
    int32_t deck_lbl_y;
    int32_t deck_field_y;
    int32_t chips_y;
    int32_t chip_gap;
    int32_t chip_w;

    /* list/stats geometry */
    int32_t list_btn_h = Clamp(s_h / 16, 48, 72);
    int32_t list_bottom_y = s_h - pad - list_btn_h;
    int32_t list_y = pad + header_h + gap;
    int32_t list_h = list_bottom_y - gap - list_y;
    int32_t stats_btn_h = Clamp(s_h / 16, 48, 72);
    int32_t stats_bottom_y = s_h - pad - stats_btn_h;
    int32_t stats_top = pad + header_h + gap;
    int32_t stats_bottom = stats_bottom_y - gap;
    int32_t stats_line_h = Clamp((stats_bottom - stats_top) / 6, 40, 92);
    int32_t stats_font = s_compact ? 22 : (s_landscape ? 26 : 30);
    int32_t meta_font = s_compact ? 18 : (s_landscape ? 20 : 22);

    s_canvas = HasCanvas();

    if (!s_landscape) {
        int32_t action_top_area;
        int32_t action_bottom_area;
        int32_t action_avail;
        int32_t total;
        int32_t action_y;
        int32_t grid_top;
        int32_t bw;
        hint_h = Clamp(s_h / 9, 96, 136);
        hint_y = s_h - pad - hint_h;
        hint_font = 24;
        hero_x = pad;
        hero_y = content_top;
        hero_w = inner_w;
        hero_h = Clamp(inner_w * 2 / 3, 180, 440);
        action_top_area = hero_y + hero_h + gap;
        action_bottom_area = hint_y - gap;
        action_avail = action_bottom_area - action_top_area;
        if (action_avail < 160) {
            action_avail = 160;
        }
        primary_h = Clamp(s_h / 15, 56, 84);
        row_h = Clamp((action_avail - primary_h - gap * 3) / 3, 56, 96);
        total = primary_h + gap + row_h * 3 + gap * 2;
        action_y = action_top_area;
        if (total < action_avail) {
            action_y += (action_avail - total) / 2;
        }
        home_x[0] = pad;
        home_y[0] = action_y;
        home_w[0] = inner_w;
        home_h[0] = primary_h;
        grid_top = action_y + primary_h + gap;
        bw = (inner_w - gap) / 2;
        home_x[1] = pad;
        home_y[1] = grid_top;
        home_w[1] = bw;
        home_h[1] = row_h;
        home_x[3] = pad + bw + gap;
        home_y[3] = grid_top;
        home_w[3] = bw;
        home_h[3] = row_h;
        home_x[2] = pad;
        home_y[2] = grid_top + row_h + gap;
        home_w[2] = bw;
        home_h[2] = row_h;
        home_x[4] = pad + bw + gap;
        home_y[4] = grid_top + row_h + gap;
        home_w[4] = bw;
        home_h[4] = row_h;
        home_x[5] = pad;
        home_y[5] = grid_top + 2 * (row_h + gap);
        home_w[5] = inner_w;
        home_h[5] = row_h;
    } else {
        int32_t content_bottom;
        int32_t content_h;
        int32_t left_w;
        int32_t right_x;
        int32_t right_w;
        int32_t total;
        int32_t action_y;
        int32_t grid_top;
        int32_t bw;
        hint_h = Clamp(s_h / 6, 78, 104);
        hint_y = s_h - pad - hint_h;
        hint_font = s_compact ? 17 : 20;
        content_bottom = hint_y - gap;
        content_h = content_bottom - content_top;
        left_w = Clamp((inner_w - gap) * 55 / 100, 240, 720);
        if (left_w > inner_w - gap - 180) {
            left_w = inner_w - gap - 180;
        }
        if (left_w < 160) {
            left_w = inner_w - gap;
        }
        hero_x = pad;
        hero_y = content_top;
        hero_w = left_w;
        hero_h = content_h;
        right_x = pad + left_w + gap;
        right_w = inner_w - left_w - gap;
        primary_h = Clamp(content_h / 7, 50, 68);
        row_h = Clamp((content_h - primary_h - gap * 3) / 3, 44, 88);
        total = primary_h + gap + row_h * 3 + gap * 2;
        action_y = content_top;
        if (total < content_h) {
            action_y += (content_h - total) / 2;
        }
        home_x[0] = right_x;
        home_y[0] = action_y;
        home_w[0] = right_w;
        home_h[0] = primary_h;
        grid_top = action_y + primary_h + gap;
        bw = (right_w - gap) / 2;
        home_x[1] = right_x;
        home_y[1] = grid_top;
        home_w[1] = bw;
        home_h[1] = row_h;
        home_x[3] = right_x + bw + gap;
        home_y[3] = grid_top;
        home_w[3] = bw;
        home_h[3] = row_h;
        home_x[2] = right_x;
        home_y[2] = grid_top + row_h + gap;
        home_w[2] = bw;
        home_h[2] = row_h;
        home_x[4] = right_x + bw + gap;
        home_y[4] = grid_top + row_h + gap;
        home_w[4] = bw;
        home_h[4] = row_h;
        home_x[5] = right_x;
        home_y[5] = grid_top + 2 * (row_h + gap);
        home_w[5] = right_w;
        home_h[5] = row_h;
    }

    if (card_h < 80) {
        card_h = 80;
    }
    if (s_landscape) {
        int32_t max_w = (card_h * 3) / 2;
        card_w = inner_w < max_w ? inner_w : max_w;
    } else {
        card_w = inner_w;
    }
    if (card_w < 80) {
        card_w = 80;
    }
    card_x = pad + (inner_w - card_w) / 2;
    if (rev_title_w < 80) {
        rev_title_w = 80;
    }

    {
        int32_t off = StackOff();
        int32_t main_w = card_w - 2 * off;
        int32_t main_h = card_h - 2 * off;
        int32_t inset = CardInset();
        int32_t rail_h = s_compact ? 10 : 14;
        int32_t bottom_pad = s_compact ? 6 : 10;
        int32_t content_h;
        int32_t split_gap = s_compact ? 8 : gap;
        s_front_x = card_x + inset;
        s_front_w = main_w - 2 * inset;
        s_back_x = s_front_x;
        s_back_w = s_front_w;
        s_rev_content_top = card_top + inset;
        s_rev_content_bottom = card_top + (main_h - inset - rail_h - bottom_pad);
        content_h = s_rev_content_bottom - s_rev_content_top;
        if (content_h < 20) {
            content_h = 20;
        }
        s_rev_split_front_h = content_h * 42 / 100;
        if (s_rev_split_front_h < 10) {
            s_rev_split_front_h = 10;
        }
        s_rev_back_top = s_rev_content_top + s_rev_split_front_h + split_gap;
        s_rev_back_h = s_rev_content_bottom - s_rev_back_top;
        if (s_rev_back_h < 20) {
            s_rev_back_h = 20;
        }
        s_rev_divider_local_y = (s_rev_content_top + s_rev_split_front_h + split_gap / 2) - card_top;
        s_front_slot_y = s_rev_content_top;
        s_front_slot_h = content_h;
        s_rev_plate_w = card_w;
        s_rev_plate_h = card_h;
    }

    s_home_plate_w = hero_w;
    s_home_plate_h = hero_h;
    s_home_stat_x = hero_x + CardInset();
    s_home_stat_y = hero_y + CardInset();
    s_home_stat_w = (hero_w - 2 * StackOff()) - 2 * CardInset();
    s_home_stat_gap = s_compact ? 8 : 12;
    s_home_stat_left_w = (s_home_stat_w - s_home_stat_gap) * 60 / 100;
    s_home_stat_h = Clamp((hero_h - 2 * StackOff()) / 4, 44, 64);

    root = api->root(host);
    if (s_canvas) {
        s_home_plate = api->canvas(host, root, R(hero_x, hero_y, hero_w, hero_h), NULL, NULL);
        s_rev_plate = api->canvas(host, root, R(card_x, card_top, card_w, card_h), NULL, NULL);
    } else {
        s_home_plate = NULL;
        s_rev_plate = NULL;
    }

    /* -------- home widgets */
    s_home_title = api->label(host, root, R(pad, title_y, inner_w - cap_w - gap, title_h), "Flashcards");
    Style(s_home_title, TitleFont(), false, MOS_ALIGN_LEFT);
    s_cap_btn = api->button(host, root, R(s_w - pad - cap_w, cap_y, cap_w, cap_h), "New/day 20",
                            OnCap, NULL);
    StyleButton(s_cap_btn, Clamp(cap_h / 2, 20, 26), false, MOS_ALIGN_CENTER);

    s_status = api->label(host, root,
                          R(s_home_stat_x, s_home_stat_y, s_home_stat_left_w, s_home_stat_h), "");
    Style(s_status, DueFont(), false, MOS_ALIGN_LEFT);
    s_new_stat = api->label(host, root,
                            R(s_home_stat_x + s_home_stat_left_w + s_home_stat_gap, s_home_stat_y,
                              s_home_stat_w - s_home_stat_left_w - s_home_stat_gap,
                              s_home_stat_h),
                            "");
    Style(s_new_stat, NewFont(), false, MOS_ALIGN_RIGHT);
    s_sub = api->label(host, root,
                       R(s_home_stat_x, s_home_stat_y + s_home_stat_h + 2, s_home_stat_w,
                         s_compact ? 24 : 30),
                       "");
    Style(s_sub, SubFont(), false, MOS_ALIGN_LEFT);
    s_hint = api->label(host, root, R(pad, hint_y, inner_w, hint_h), "");
    Style(s_hint, hint_font, false, MOS_ALIGN_LEFT);

    {
        static const char* k_home_text[6] = {"Review", "Add card", "Cards", "Import TSV",
                                             "Export TSV", "Statistics"};
        for (i = 0; i < 6; ++i) {
            s_home_btn[i] = api->button(
                host, root, R(home_x[i], home_y[i], home_w[i], home_h[i]), k_home_text[i],
                i == 0 ? OnReview : (i == 1 ? OnAddCard : (i == 2 ? OnCards : (i == 3 ? OnImport : (i == 4 ? OnExport : OnStats)))),
                NULL);
            StyleButton(s_home_btn[i],
                        i == 0 ? Clamp(home_h[0] / 2, 22, 28) : Clamp(row_h / 3, 20, 26),
                        i == 0, MOS_ALIGN_CENTER);
        }
    }

    /* -------- review widgets */
    s_rev_title = api->label(host, root, R(pad, title_y, rev_title_w, title_h), "Review");
    Style(s_rev_title, TitleFont(), false, MOS_ALIGN_LEFT);
    s_rev_exit = api->button(host, root, R(s_w - pad - 130, cap_y, 130, cap_h), "Exit",
                             OnExitReview, NULL);
    StyleButton(s_rev_exit, Clamp(cap_h / 2, 20, 24), false, MOS_ALIGN_CENTER);
    s_rev_meta = api->label(host, root, R(pad, meta_y, inner_w - state_w - gap, meta_h), "");
    Style(s_rev_meta, meta_font, false, MOS_ALIGN_LEFT);
    s_rev_state = api->label(host, root, R(pad + inner_w - state_w, meta_y, state_w, meta_h), "");
    Style(s_rev_state, meta_font, false, MOS_ALIGN_RIGHT);
    s_rev_front = api->label(host, root,
                             R(s_front_x, s_rev_content_top, s_front_w,
                               s_rev_content_bottom - s_rev_content_top),
                             "");
    Style(s_rev_front, FrontFont(0), false, MOS_ALIGN_CENTER);
    s_rev_back = api->label(host, root, R(s_back_x, s_rev_back_top, s_back_w, s_rev_back_h), "");
    Style(s_rev_back, BackFont(), false, MOS_ALIGN_LEFT);

    s_rev_show = api->button(host, root, R(pad, rev_bottom_y, inner_w, rev_btn_h), "Show answer",
                             OnShowAnswer, NULL);
    StyleButton(s_rev_show, Clamp(rev_btn_h / 2, 22, 28), true, MOS_ALIGN_CENTER);
    {
        static const char* k_grade[4] = {"Again", "Hard", "Good", "Easy"};
        int32_t gw = (inner_w - gap * 3) / 4;
        for (i = 0; i < 4; ++i) {
            s_rev_grade[i] = api->button(host, root,
                                         R(pad + i * (gw + gap), rev_bottom_y, gw, rev_btn_h),
                                         k_grade[i], OnGrade, (void*)(intptr_t)i);
            StyleButton(s_rev_grade[i], Clamp(rev_btn_h / 3, 20, 24), i == 2, MOS_ALIGN_CENTER);
        }
    }
    s_rev_done_btn = api->button(host, root,
                                 R(pad + inner_w / 4, rev_bottom_y, inner_w / 2, rev_btn_h),
                                 "Back", OnExitReview, NULL);
    StyleButton(s_rev_done_btn, Clamp(rev_btn_h / 2, 22, 28), true, MOS_ALIGN_CENTER);

    /* -------- editor widgets */
    if (back_h < back_min) {
        back_h = back_min;
    }
    if (back_h > back_max) {
        back_h = back_max;
    }
    y = content_top_e;
    front_lbl_y = y;
    y += label_h;
    front_field_y = y;
    y += field_h + field_gap;
    back_lbl_y = y;
    y += label_h;
    back_field_y = y;
    y += back_h + field_gap;
    deck_lbl_y = y;
    y += label_h;
    deck_field_y = y;
    y += field_h + field_gap;
    chips_y = y;

    s_edit_title = api->label(host, root, R(pad, title_y, inner_w, title_h), "New card");
    Style(s_edit_title, TitleFont(), false, MOS_ALIGN_LEFT);
    s_edit_lbl_front = api->label(host, root, R(pad, front_lbl_y, inner_w, label_h), "Front");
    Style(s_edit_lbl_front, edit_label_font, false, MOS_ALIGN_LEFT);
    s_edit_front = api->text_area(host, root, R(pad, front_field_y, inner_w, field_h), "",
                                  FC_FRONT_MAX, OnFieldClick, NULL);
    s_edit_lbl_back = api->label(host, root, R(pad, back_lbl_y, inner_w / 3, label_h), "Back");
    Style(s_edit_lbl_back, edit_label_font, false, MOS_ALIGN_LEFT);
    s_edit_hint = api->label(host, root,
                             R(pad + inner_w / 3, back_lbl_y, inner_w - inner_w / 3, label_h),
                             "Use \\n for a line break");
    Style(s_edit_hint, edit_hint_font, false, MOS_ALIGN_RIGHT);
    s_multiline_back = false;
    s_edit_back = NULL;
    if (MOS_HAS_FIELD(api, text_area_ex) && api->text_area_ex != NULL) {
        s_edit_back = api->text_area_ex(host, root, R(pad, back_field_y, inner_w, back_h), "",
                                        FC_BACK_MAX * 2, MOS_TEXT_MULTILINE | MOS_TEXT_WRAP,
                                        OnFieldClick, NULL);
        if (s_edit_back != NULL) {
            s_multiline_back = true;
        }
    }
    if (s_edit_back == NULL) {
        s_edit_back = api->text_area(host, root, R(pad, back_field_y, inner_w, back_h), "",
                                     FC_BACK_MAX * 2, OnFieldClick, NULL);
    }
    s_edit_lbl_deck = api->label(host, root, R(pad, deck_lbl_y, inner_w, label_h), "Deck");
    Style(s_edit_lbl_deck, edit_label_font, false, MOS_ALIGN_LEFT);
    s_edit_deck = api->text_area(host, root, R(pad, deck_field_y, inner_w, field_h), "",
                                 FC_DECK_MAX, OnFieldClick, NULL);

    chip_gap = s_compact ? 6 : 10;
    chip_w = (inner_w - chip_gap * (FC_DECK_CHIPS - 1)) / FC_DECK_CHIPS;
    if (chip_w < 20) {
        chip_w = 20;
    }
    for (i = 0; i < FC_DECK_CHIPS; ++i) {
        s_edit_chip[i] = api->button(host, root,
                                     R(pad + i * (chip_w + chip_gap), chips_y, chip_w, chips_h),
                                     "", OnDeckChip, (void*)(intptr_t)i);
        StyleButton(s_edit_chip[i], ChipFont(), false, MOS_ALIGN_CENTER);
        s_chip_deck[i][0] = '\0';
    }

    {
        int32_t save_w = inner_w * 4 / 10;
        int32_t cancel_w = inner_w * 3 / 10;
        int32_t delete_w = inner_w * 25 / 100;
        int32_t edit_btn_font = Clamp(edit_btn_h / 2, 22, 28);
        s_edit_save = api->button(host, root, R(pad, edit_bottom_y, save_w, edit_btn_h), "Save",
                                  OnEditorSave, NULL);
        StyleButton(s_edit_save, edit_btn_font, true, MOS_ALIGN_CENTER);
        s_edit_cancel = api->button(host, root,
                                    R(pad + save_w + gap, edit_bottom_y, cancel_w, edit_btn_h),
                                    "Cancel", OnEditorCancel, NULL);
        StyleButton(s_edit_cancel, edit_btn_font, false, MOS_ALIGN_CENTER);
        s_edit_delete = api->button(host, root,
                                    R(s_w - pad - delete_w, edit_bottom_y, delete_w, edit_btn_h),
                                    "Delete", OnEditorDelete, NULL);
        StyleButton(s_edit_delete, edit_btn_font, false, MOS_ALIGN_CENTER);
    }

    /* -------- reader capture notice widgets */
    {
        int32_t notice_msg_y = content_top_e;
        int32_t notice_msg_h = edit_bottom_y - gap - notice_msg_y;
        int32_t notice_btn_w = (inner_w - gap) / 2;
        int32_t notice_font = Clamp(edit_btn_h / 2, 22, 28);
        if (notice_msg_h < 20) {
            notice_msg_h = 20;
        }
        if (notice_btn_w < 20) {
            notice_btn_w = 20;
        }
        s_notice_y = edit_bottom_y;
        s_notice_h = edit_btn_h;
        s_notice_pad = pad;
        s_notice_inner_w = inner_w;
        s_notice_gap = gap;
        s_notice_title = api->label(host, root, R(pad, title_y, inner_w, title_h), "Cannot add card");
        Style(s_notice_title, TitleFont(), false, MOS_ALIGN_LEFT);
        s_notice_msg = api->label(host, root, R(pad, notice_msg_y, inner_w, notice_msg_h), "");
        Style(s_notice_msg, edit_label_font, false, MOS_ALIGN_LEFT);
        s_notice_primary = api->button(host, root,
                                       R(pad, edit_bottom_y, notice_btn_w, edit_btn_h),
                                       "Edit existing", OnNoticePrimary, NULL);
        StyleButton(s_notice_primary, notice_font, true, MOS_ALIGN_CENTER);
        s_notice_cancel = api->button(host, root,
                                      R(pad + notice_btn_w + gap, edit_bottom_y,
                                        inner_w - notice_btn_w - gap, edit_btn_h),
                                      "Cancel", OnNoticeCancel, NULL);
        StyleButton(s_notice_cancel, notice_font, false, MOS_ALIGN_CENTER);
    }

    /* -------- list widgets */
    if (list_h < 40) {
        list_h = 40;
    }
    s_list_title = api->label(host, root, R(pad, title_y, inner_w, title_h), "Cards");
    Style(s_list_title, TitleFont(), false, MOS_ALIGN_LEFT);
    s_list = api->list(host, root, R(pad, list_y, inner_w, list_h), OnListRow, NULL);
    s_list_back = api->button(host, root, R(pad, list_bottom_y, inner_w, list_btn_h), "Back",
                              OnExitReview, NULL);
    StyleButton(s_list_back, Clamp(list_btn_h / 2, 22, 28), false, MOS_ALIGN_CENTER);

    /* -------- stats widgets */
    s_stats_title = api->label(host, root, R(pad, title_y, inner_w, title_h), "Statistics");
    Style(s_stats_title, TitleFont(), false, MOS_ALIGN_LEFT);
    for (i = 0; i < 6; ++i) {
        s_stats_line[i] = api->label(host, root,
                                     R(pad, stats_top + i * stats_line_h, inner_w,
                                       stats_line_h - 4),
                                     "");
        Style(s_stats_line[i], stats_font, false, MOS_ALIGN_LEFT);
    }
    s_stats_back = api->button(host, root, R(pad, stats_bottom_y, inner_w, stats_btn_h), "Back",
                               OnExitReview, NULL);
    StyleButton(s_stats_back, Clamp(stats_btn_h / 2, 22, 28), false, MOS_ALIGN_CENTER);
}

/* ------------------------------------------------------------------ app */

static bool AbiUsable(void) {
    if (api == NULL || api->abi_version != MOS_ABI_VERSION) {
        return false;
    }
    if (api->width <= 0 || api->height <= 0) {
        return false;
    }
    if (!MOS_HAS_FIELD(api, list_row_add) || !MOS_HAS_FIELD(api, set_visible) ||
        !MOS_HAS_FIELD(api, set_style) || !MOS_HAS_FIELD(api, toast) ||
        !MOS_HAS_FIELD(api, setting_get) || !MOS_HAS_FIELD(api, setting_set)) {
        return false;
    }
    if ((api->caps & MOS_CAP_UI) == 0) {
        return false;
    }
    return true;
}

int mos_app_main(int argc, char** argv) {
    FcLoadResult load;
    api = NULL;
    if (argc != 1 || argv == NULL || argv[0] == NULL) {
        return 1;
    }
    api = (const struct mos_api*)argv[0];
    if (!AbiUsable()) {
        return 2;
    }
    s_w = api->width;
    s_h = api->height;
    s_storage_ok = (api->caps & MOS_CAP_STORAGE) != 0 && api->file_open != NULL;
    s_edit_index = -1;
    s_edit_return = SC_HOME;
    s_screen = SC_HOME;
    s_count = 0;
    s_corrupt = 0;
    s_overflow = false;
    s_load_error = false;
    s_revealed = false;
    s_queue_len = 0;
    s_queue_pos = 0;
    s_session_done = 0;
    s_home_drawn = false;
    s_rev_drawn = false;
    s_home_sig = 0;
    s_rev_sig = 0;
    s_multiline_back = false;
    s_capture_active = false;
    s_capture_mode = CAP_NONE;
    s_capture_request_id = 0;
    s_capture_dup_index = -1;
    s_capture_prefill = false;
    s_capture_front[0] = '\0';
    s_capture_back[0] = '\0';
    s_capture_deck[0] = '\0';
    s_notice_text[0] = '\0';

    LoadDayState();
    if (s_storage_ok) {
        fc_ensure_dirs(api);
        load.corrupt_lines = 0;
        load.io_error = false;
        load.truncated = false;
        load.overflow = false;
        if (!fc_load(api, s_cards, FC_MAX_CARDS, &s_count, &load)) {
            s_storage_ok = false;
            s_load_error = true;
        }
        s_corrupt = load.corrupt_lines;
        s_overflow = load.overflow;
    }

    BuildUi();
    ShowScreen(SC_HOME);
    if (s_corrupt > 0) {
        Toast("Skipped damaged card lines");
    }
    HandlePendingIntent();
    return 0;
}
