/* Calendar — offline Gregorian month calendar with a selected-day sheet.
 *
 * Composition: a canvas-led spatial month grid (Monday-first, 7 columns,
 * up to 6 weeks) with month/year heading, an inverted selected-day stamp and
 * selected-day detail. Selecting a day opens a bounded day sheet (date,
 * public day-note/voice-note markers, day-note and voice-note intents).
 * Prev/Today/Next are native controls. If the canvas is unavailable or
 * allocation fails, a native list/label fallback stays usable.
 * Day identity uses the public local-time snapshot when the host provides one
 * and time_epoch is present; otherwise the legacy UTC time_epoch date; else
 * the deterministic 2000-01-01 clock-unavailable fallback. The pure date math
 * stays in calendar_core.c.
 */
#include "mos_api.h"
#include "calendar_core.h"

#define API_HAS(field) (g_api != 0 && MOS_HAS_FIELD(g_api, field) && g_api->field != 0)

#define CAL_MARKER_MAX 128
#define CAL_SHEET_LABELS 6
#define CAL_SHEET_BUTTONS 4

enum {
    BTN_PREV = 0,
    BTN_TODAY = 1,
    BTN_NEXT = 2,
    BTN_SHEET_BACK = 3,
    BTN_SHEET_NOTE = 4,
    BTN_SHEET_VOICE = 5,
    BTN_SHEET_TODAY = 6
};

enum { SB_BACK = 0, SB_NOTE = 1, SB_VOICE = 2, SB_TODAY = 3 };
enum { SL_DATE = 0, SL_ISO = 1, SL_MARKER = 2, SL_READING = 3, SL_TIME = 4, SL_INTENT = 5 };

typedef struct {
    const void* handle;
    int32_t size;
} CalFont;

typedef struct {
    bool compact;
    int32_t pad;
    int32_t header_h;
    int32_t weekday_y;
    int32_t weekday_h;
    int32_t grid_top;
    int32_t detail_y;
    int32_t detail_h;
    int32_t gap;
} CalFrame;

typedef struct {
    bool valid;
    bool compact;
    mos_rect_t panel;
    mos_rect_t label[CAL_SHEET_LABELS];
    mos_rect_t button[CAL_SHEET_BUTTONS];
} CalSheet;

typedef struct {
    cal_date_t date;
    uint8_t has_note;
    uint16_t voices;
} CalMarker;

static const struct mos_api* g_api;
static void* g_root;
static void* g_canvas;
static void* g_buttons[3];
static void* g_fb_heading;
static void* g_fb_detail;
static void* g_fb_list;
static void* g_fb_weeks[CAL_GRID_ROWS_MAX];
static int32_t g_btn_ids[3];
static void* g_sheet_buttons[CAL_SHEET_BUTTONS];
static void* g_sheet_labels[CAL_SHEET_LABELS];
static int32_t g_sheet_ids[CAL_SHEET_BUTTONS];
static bool g_sheet_open;
static bool g_sheet_available;
static CalFont g_font_month, g_font_year, g_font_weekday, g_font_day, g_font_detail, g_font_small,
    g_font_stamp;
static cal_date_t g_today;
static bool g_clock_ok;
static bool g_local_used;
static int32_t g_local_offset_min;
static cal_date_t g_selected;
static int32_t g_view_year, g_view_month;
static mos_rect_t g_canvas_rect;
static mos_rect_t g_btn_rects[3];
static int32_t g_canvas_w, g_canvas_h;
static bool g_fallback;
static bool g_fonts_loaded;
static bool g_fallback_list;

/* Public marker scan (read-only user/notes and user/voicenotes). */
static CalMarker g_markers[CAL_MARKER_MAX];
static int32_t g_marker_count;
static bool g_markers_available;
static bool g_markers_partial;
static cal_dir_list_t g_marker_listing;
static char g_marker_dir_buf[10240];
static char g_marker_sidecar_buf[1024];

/* Last/current bounded typed-intent request submitted from the day sheet. */
static uint32_t g_intent_request;
static uint32_t g_intent_action;
static bool g_intent_pending;
static char g_intent_date[16];
static char g_intent_text[136];

static void OnCanvasTouch(void* widget, mos_event_t event, void* data, void* context);
static void OnListClick(void* widget, mos_event_t event, void* data, void* context);
static void OnButton(void* widget, mos_event_t event, void* data, void* context);
static void Refresh(void);
static void ScanMarkers(void);
static void PollIntentStatus(void);
static void UpdateSheetUi(void);
static void FormatDateISO(const cal_date_t* d, char* out, int32_t cap);

static const char* const k_months[12] = {
    "January", "February", "March",     "April",   "May",      "June",
    "July",    "August",   "September", "October", "November", "December",
};
static const char* const k_weekdays[7] = {
    "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday",
};
static const char* const k_weekdays_short[7] = {
    "MON", "TUE", "WED", "THU", "FRI", "SAT", "SUN",
};
static const char* const k_weekdays_min[7] = {
    "Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun",
};

/* ------------------------------------------------------------- strings */

static int32_t StrLen(const char* s) {
    int32_t n = 0;
    if (s != 0) {
        while (s[n] != '\0') {
            ++n;
        }
    }
    return n;
}

static void BufInit(char* buf, int32_t cap) {
    if (buf != 0 && cap > 0) {
        buf[0] = '\0';
    }
}

static void BufAppendChar(char* buf, int32_t cap, int32_t* at, char c) {
    if (buf == 0 || cap <= 0 || at == 0) {
        return;
    }
    if (*at < cap - 1) {
        buf[(*at)++] = c;
        buf[*at] = '\0';
    }
}

static void BufAppend(char* buf, int32_t cap, int32_t* at, const char* s) {
    if (s == 0) {
        return;
    }
    while (*s != '\0') {
        BufAppendChar(buf, cap, at, *s++);
    }
}

static void BufAppendInt(char* buf, int32_t cap, int32_t* at, int32_t value) {
    char digits[12];
    int32_t n = 0;
    uint32_t v = value < 0 ? (uint32_t)(-(value + 1)) + 1u : (uint32_t)value;
    if (value < 0) {
        BufAppendChar(buf, cap, at, '-');
    }
    do {
        digits[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v > 0u && n < (int32_t)sizeof(digits));
    while (n > 0) {
        BufAppendChar(buf, cap, at, digits[--n]);
    }
}

static void BufAppendInt2(char* buf, int32_t cap, int32_t* at, int32_t value) {
    if (value < 0) {
        value = 0;
    }
    if (value > 99) {
        value %= 100;
    }
    if (value < 10) {
        BufAppendChar(buf, cap, at, '0');
        BufAppendChar(buf, cap, at, (char)('0' + value));
        return;
    }
    BufAppendChar(buf, cap, at, (char)('0' + (value / 10)));
    BufAppendChar(buf, cap, at, (char)('0' + (value % 10)));
}

static void BufAppendInt4(char* buf, int32_t cap, int32_t* at, int32_t value) {
    if (value < 0) {
        value = 0;
    }
    if (value > 9999) {
        value %= 10000;
    }
    BufAppendChar(buf, cap, at, (char)('0' + ((value / 1000) % 10)));
    BufAppendChar(buf, cap, at, (char)('0' + ((value / 100) % 10)));
    BufAppendChar(buf, cap, at, (char)('0' + ((value / 10) % 10)));
    BufAppendChar(buf, cap, at, (char)('0' + (value % 10)));
}

static void ZeroBytes(void* ptr, uint32_t bytes) {
    unsigned char* p = (unsigned char*)ptr;
    while (bytes-- > 0) {
        *p++ = 0;
    }
}

static void CopyText(char* out, int32_t cap, const char* s) {
    int32_t at = 0;
    BufInit(out, cap);
    BufAppend(out, cap, &at, s);
}

static void CopyFixed(char* out, int32_t cap, const char* s) {
    int32_t n = 0;
    if (cap <= 0) {
        return;
    }
    if (s != 0) {
        while (s[n] != '\0' && n < cap - 1) {
            out[n] = s[n];
            ++n;
        }
    }
    out[n] = '\0';
}

static const char* MonthName(int32_t month) {
    if (month < 1 || month > 12) {
        return "?";
    }
    return k_months[month - 1];
}

static void BuildHeading(char* out, int32_t cap, int32_t year, int32_t month) {
    int32_t at = 0;
    BufInit(out, cap);
    BufAppend(out, cap, &at, MonthName(month));
    BufAppendChar(out, cap, &at, ' ');
    BufAppendInt(out, cap, &at, year);
}

static void BuildDetailDate(const cal_date_t* date, char* out, int32_t cap) {
    int32_t at = 0;
    int32_t wd = cal_weekday(date->year, date->month, date->day);
    BufInit(out, cap);
    if (wd >= 0 && wd < 7) {
        BufAppend(out, cap, &at, k_weekdays[wd]);
        BufAppend(out, cap, &at, ", ");
    }
    BufAppendInt(out, cap, &at, date->day);
    BufAppendChar(out, cap, &at, ' ');
    BufAppend(out, cap, &at, MonthName(date->month));
    BufAppendChar(out, cap, &at, ' ');
    BufAppendInt(out, cap, &at, date->year);
}

static void BuildStatusLine(char* out, int32_t cap) {
    int32_t at = 0;
    BufInit(out, cap);
    if (!g_clock_ok) {
        BufAppend(out, cap, &at, "UTC - Clock unavailable");
        return;
    }
    /* A valid local snapshot with a nonzero fixed offset is a local date; a
     * zero offset is truthful as UTC and keeps the established label. */
    if (g_local_used && g_local_offset_min != 0) {
        BufAppend(out, cap, &at, "Local - ");
    } else {
        BufAppend(out, cap, &at, "UTC - ");
    }
    if (cal_compare(&g_selected, &g_today) == 0) {
        BufAppend(out, cap, &at, "Today");
    } else {
        BufAppend(out, cap, &at, "Selected day");
    }
}

static CalMarker* MarkerFind(const cal_date_t* date, bool create) {
    if (date == 0) {
        return 0;
    }
    for (int32_t i = 0; i < g_marker_count; ++i) {
        if (cal_compare(&g_markers[i].date, date) == 0) {
            return &g_markers[i];
        }
    }
    if (!create || g_marker_count >= CAL_MARKER_MAX) {
        return 0;
    }
    CalMarker* m = &g_markers[g_marker_count++];
    ZeroBytes(m, (uint32_t)sizeof(*m));
    m->date = *date;
    return m;
}

static void BuildMarkerLine(const cal_date_t* date, char* out, int32_t cap) {
    int32_t at = 0;
    BufInit(out, cap);
    if (!g_markers_available) {
        BufAppend(out, cap, &at, "Markers unavailable");
        return;
    }
    CalMarker* m = MarkerFind(date, false);
    BufAppend(out, cap, &at, "Day note: ");
    BufAppend(out, cap, &at, (m != 0 && m->has_note != 0) ? "yes" : "no");
    BufAppend(out, cap, &at, "; Voice notes: ");
    BufAppendInt(out, cap, &at, m != 0 ? (int32_t)m->voices : 0);
    if (g_markers_partial || g_marker_count >= CAL_MARKER_MAX) {
        BufAppend(out, cap, &at, " (partial)");
    }
}

static void BuildReadingLine(char* out, int32_t cap) {
    CopyText(out, cap, "Reading/audiobook: no public history");
}

static void BuildSheetDate(const cal_date_t* date, char* out, int32_t cap) {
    BuildDetailDate(date, out, cap);
}

static void BuildSheetIso(const cal_date_t* date, char* out, int32_t cap) {
    FormatDateISO(date, out, cap);
}

static void BuildDayNotePath(const cal_date_t* date, char* out, int32_t cap) {
    char iso[16];
    int32_t at = 0;
    FormatDateISO(date, iso, (int32_t)sizeof(iso));
    BufInit(out, cap);
    BufAppend(out, cap, &at, "user/notes/");
    BufAppend(out, cap, &at, iso);
    BufAppend(out, cap, &at, ".md");
}

static void BuildDayRow(char* out, int32_t cap, int32_t year, int32_t month, int32_t day) {
    int32_t at = 0;
    int32_t wd = cal_weekday(year, month, day);
    BufInit(out, cap);
    if (wd >= 0 && wd < 7) {
        BufAppend(out, cap, &at, k_weekdays_min[wd]);
        BufAppendChar(out, cap, &at, ' ');
    }
    BufAppendInt(out, cap, &at, day);
    if (g_selected.year == year && g_selected.month == month && g_selected.day == day) {
        BufAppend(out, cap, &at, "  selected");
    }
    if (g_clock_ok && g_today.year == year && g_today.month == month && g_today.day == day) {
        BufAppend(out, cap, &at, "  today");
    }
}

static void BuildWeekLine(char* out, int32_t cap, int32_t year, int32_t month, int32_t row) {
    int32_t at = 0;
    BufInit(out, cap);
    for (int32_t col = 0; col < CAL_GRID_COLS; ++col) {
        int32_t day = cal_cell_to_day(year, month, row * CAL_GRID_COLS + col);
        BufAppendChar(out, cap, &at, ' ');
        if (day <= 0) {
            BufAppend(out, cap, &at, "  ");
        } else if (day < 10) {
            BufAppendChar(out, cap, &at, ' ');
            BufAppendInt(out, cap, &at, day);
        } else {
            BufAppendInt(out, cap, &at, day);
        }
    }
}

/* ----------------------------------------------------------- settings */

static bool ParseDateSetting(const char* s, cal_date_t* out) {
    if (s == 0 || out == 0 || StrLen(s) != 10) {
        return false;
    }
    if (s[4] != '-' || s[7] != '-') {
        return false;
    }
    for (int32_t i = 0; i < 10; ++i) {
        if (i == 4 || i == 7) {
            continue;
        }
        if (s[i] < '0' || s[i] > '9') {
            return false;
        }
    }
    cal_date_t d;
    d.year = (s[0] - '0') * 1000 + (s[1] - '0') * 100 + (s[2] - '0') * 10 + (s[3] - '0');
    d.month = (s[5] - '0') * 10 + (s[6] - '0');
    d.day = (s[8] - '0') * 10 + (s[9] - '0');
    if (!cal_date_supported(&d)) {
        return false;
    }
    *out = d;
    return true;
}

static bool ParseViewSetting(const char* s, int32_t* year, int32_t* month) {
    if (s == 0 || year == 0 || month == 0 || StrLen(s) != 7 || s[4] != '-') {
        return false;
    }
    for (int32_t i = 0; i < 7; ++i) {
        if (i == 4) {
            continue;
        }
        if (s[i] < '0' || s[i] > '9') {
            return false;
        }
    }
    int32_t y = (s[0] - '0') * 1000 + (s[1] - '0') * 100 + (s[2] - '0') * 10 + (s[3] - '0');
    int32_t m = (s[5] - '0') * 10 + (s[6] - '0');
    if (y < CAL_MIN_YEAR || y > CAL_MAX_YEAR || m < 1 || m > 12) {
        return false;
    }
    *year = y;
    *month = m;
    return true;
}

static void FormatDateISO(const cal_date_t* d, char* out, int32_t cap) {
    int32_t at = 0;
    BufInit(out, cap);
    BufAppendInt4(out, cap, &at, d->year);
    BufAppendChar(out, cap, &at, '-');
    BufAppendInt2(out, cap, &at, d->month);
    BufAppendChar(out, cap, &at, '-');
    BufAppendInt2(out, cap, &at, d->day);
}

static void FormatViewISO(char* out, int32_t cap) {
    int32_t at = 0;
    BufInit(out, cap);
    BufAppendInt4(out, cap, &at, g_view_year);
    BufAppendChar(out, cap, &at, '-');
    BufAppendInt2(out, cap, &at, g_view_month);
}

static void SaveSettings(void) {
    if (!API_HAS(setting_set)) {
        return;
    }
    char date_buf[16];
    char view_buf[12];
    FormatDateISO(&g_selected, date_buf, (int32_t)sizeof(date_buf));
    FormatViewISO(view_buf, (int32_t)sizeof(view_buf));
    g_api->setting_set(g_api->host_context, "cal.selected", date_buf);
    g_api->setting_set(g_api->host_context, "cal.view", view_buf);
}

static void LoadSettings(void) {
    if (!API_HAS(setting_get)) {
        return;
    }
    char buf[24];
    cal_date_t saved_date;
    int32_t saved_year = 0, saved_month = 0;
    bool have_date = false, have_view = false;
    buf[0] = '\0';
    if (g_api->setting_get(g_api->host_context, "cal.selected", buf, (uint32_t)sizeof(buf))) {
        buf[sizeof(buf) - 1] = '\0';
        have_date = ParseDateSetting(buf, &saved_date);
    }
    buf[0] = '\0';
    if (g_api->setting_get(g_api->host_context, "cal.view", buf, (uint32_t)sizeof(buf))) {
        buf[sizeof(buf) - 1] = '\0';
        have_view = ParseViewSetting(buf, &saved_year, &saved_month);
    }
    if (have_date) {
        g_selected = saved_date;
    }
    if (have_view) {
        g_view_year = saved_year;
        g_view_month = saved_month;
    } else if (have_date) {
        g_view_year = g_selected.year;
        g_view_month = g_selected.month;
    }
}

static cal_date_t DefaultDate(void) {
    cal_date_t d = {2000, 1, 1};
    return d;
}

static bool LocalToday(cal_date_t* out, int32_t* offset) {
    if ((g_api->caps & MOS_CAP_LOCAL_TIME) == 0 || !API_HAS(local_time_snapshot)) {
        return false;
    }
    mos_local_time_snapshot_t snap;
    ZeroBytes(&snap, (uint32_t)sizeof(snap));
    snap.struct_size = (uint32_t)sizeof(snap);
    snap.version = MOS_LOCAL_TIME_SNAPSHOT_VERSION;
    if (g_api->local_time_snapshot(g_api->host_context, &snap, (uint32_t)sizeof(snap)) != MOS_OK ||
        !snap.valid) {
        return false;
    }
    cal_date_t d = {snap.year, snap.month, snap.day};
    if (!cal_date_supported(&d)) {
        return false;
    }
    int32_t off = snap.offset_min;
    if (off < -840) {
        off = -840;
    }
    if (off > 840) {
        off = 840;
    }
    *out = d;
    *offset = off;
    return true;
}

static void InitDateState(void) {
    g_clock_ok = false;
    g_local_used = false;
    g_local_offset_min = 0;
    g_today = DefaultDate();
    g_selected = g_today;
    if (API_HAS(time_epoch)) {
        cal_date_t local;
        int32_t offset = 0;
        cal_date_t utc;
        bool have_utc = cal_epoch_to_supported_date(g_api->time_epoch(g_api->host_context), &utc);
        if (LocalToday(&local, &offset)) {
            g_today = local;
            g_selected = local;
            g_clock_ok = true;
            g_local_used = true;
            g_local_offset_min = offset;
        } else if (have_utc) {
            g_today = utc;
            g_selected = utc;
            g_clock_ok = true;
        }
    }
    g_view_year = g_selected.year;
    g_view_month = g_selected.month;
    LoadSettings();
}

/* --------------------------------------------------- public markers/intents */

static bool ReadPublicText(const char* path, char* out, int32_t cap) {
    if (path == 0 || out == 0 || cap <= 1 || !API_HAS(file_open) || !API_HAS(file_read) ||
        !API_HAS(file_close)) {
        return false;
    }
    void* file = g_api->file_open(g_api->host_context, path, MOS_FILE_READ);
    if (file == 0) {
        return false;
    }
    int32_t n = g_api->file_read(g_api->host_context, file, out, (uint32_t)(cap - 1));
    g_api->file_close(g_api->host_context, file);
    if (n < 0) {
        out[0] = '\0';
        return false;
    }
    if (n > cap - 1) {
        n = cap - 1;
    }
    out[n] = '\0';
    return true;
}

static void VoiceSidecarPath(const char* name, char* out, int32_t cap) {
    int32_t len = StrLen(name);
    int32_t stem = len > 4 ? len - 4 : len;
    int32_t at = 0;
    BufInit(out, cap);
    BufAppend(out, cap, &at, "user/voicenotes/");
    for (int32_t i = 0; i < stem; ++i) {
        BufAppendChar(out, cap, &at, name[i]);
    }
    BufAppend(out, cap, &at, ".json");
}

static void AddNoteMarker(const cal_date_t* date) {
    CalMarker* m = MarkerFind(date, true);
    if (m == 0) {
        g_markers_partial = true;
        return;
    }
    m->has_note = 1;
}

static void AddVoiceMarker(const cal_date_t* date) {
    CalMarker* m = MarkerFind(date, true);
    if (m == 0) {
        g_markers_partial = true;
        return;
    }
    if (m->voices < 65535) {
        ++m->voices;
    }
}

static bool ScanMarkerFolder(const char* dir, bool notes) {
    if (!API_HAS(dir_list)) {
        return false;
    }
    int32_t rc = g_api->dir_list(g_api->host_context, dir, g_marker_dir_buf,
                                 (uint32_t)sizeof(g_marker_dir_buf));
    if (rc < 0) {
        if (rc == MOS_ERR_NOMEM) {
            g_markers_partial = true;
            return false;
        }
        /* A missing app-created subfolder under a readable user root is empty;
         * a failed user root is a real storage/permission failure. */
        int32_t root = g_api->dir_list(g_api->host_context, "user", g_marker_dir_buf,
                                       (uint32_t)sizeof(g_marker_dir_buf));
        return root >= 0;
    }
    cal_parse_dir_list(g_marker_dir_buf, &g_marker_listing);
    if (g_marker_listing.malformed) {
        return false;
    }
    if (g_marker_listing.truncated || g_marker_listing.skipped) {
        g_markers_partial = true;
    }
    for (int32_t i = 0; i < g_marker_listing.count; ++i) {
        const cal_dir_entry_t* e = &g_marker_listing.entries[i];
        if (e->is_dir || e->name[0] == '.') {
            continue;
        }
        cal_date_t date;
        if (notes) {
            if (cal_day_note_name_date(e->name, &date)) {
                AddNoteMarker(&date);
            }
        } else if (cal_voice_note_name_date(e->name, &date)) {
            char sidecar[256];
            VoiceSidecarPath(e->name, sidecar, (int32_t)sizeof(sidecar));
            cal_date_t sidecar_date;
            if (ReadPublicText(sidecar, g_marker_sidecar_buf, (int32_t)sizeof(g_marker_sidecar_buf)) &&
                cal_sidecar_date(g_marker_sidecar_buf, &sidecar_date)) {
                date = sidecar_date;
            }
            AddVoiceMarker(&date);
        }
    }
    return true;
}

static void ScanMarkers(void) {
    g_marker_count = 0;
    g_markers_available = false;
    g_markers_partial = false;
    if ((g_api->caps & MOS_CAP_STORAGE) == 0 || !API_HAS(dir_list)) {
        return;
    }
    bool notes_ok = ScanMarkerFolder("user/notes", true);
    bool voices_ok = ScanMarkerFolder("user/voicenotes", false);
    g_markers_available = notes_ok || voices_ok;
    if (!notes_ok || !voices_ok) {
        g_markers_partial = true;
    }
}

static bool IntentApiReady(void) {
    return g_api != 0 && (g_api->caps & MOS_CAP_INTENTS) != 0 && API_HAS(intent_submit) &&
           API_HAS(intent_status);
}

static void BuildIntentOutcomeText(uint32_t action, uint32_t outcome, char* out, int32_t cap) {
    int32_t at = 0;
    BufInit(out, cap);
    bool note = action == (uint32_t)MOS_INTENT_OPEN_DAILY_NOTE;
    if (outcome == (uint32_t)MOS_INTENT_OUTCOME_OK) {
        if (note) {
            BufAppend(out, cap, &at, "Day note opened for ");
        } else {
            BufAppend(out, cap, &at, "Voice note request completed for ");
        }
        BufAppend(out, cap, &at, g_intent_date);
        BufAppendChar(out, cap, &at, '.');
        return;
    }
    if (outcome == (uint32_t)MOS_INTENT_OUTCOME_UNAVAILABLE) {
        BufAppend(out, cap, &at, note ? "Notes is unavailable (not installed or no handler)."
                                       : "Voice Notes is unavailable (not installed or no handler).");
        return;
    }
    if (outcome == (uint32_t)MOS_INTENT_OUTCOME_BUSY) {
        BufAppend(out, cap, &at, "Request busy - another request is in progress.");
        return;
    }
    if (outcome == (uint32_t)MOS_INTENT_OUTCOME_DENIED) {
        BufAppend(out, cap, &at, note ? "Permission denied for the day-note request."
                                       : "Permission denied for the voice-note request.");
        return;
    }
    if (outcome == (uint32_t)MOS_INTENT_OUTCOME_INVALID) {
        BufAppend(out, cap, &at, note ? "The day-note request was invalid."
                                       : "The voice-note request was invalid.");
        return;
    }
    if (outcome == (uint32_t)MOS_INTENT_OUTCOME_UNSUPPORTED) {
        BufAppend(out, cap, &at, note ? "Day note requests are not supported."
                                       : "Voice note requests are not supported.");
        return;
    }
    if (outcome == (uint32_t)MOS_INTENT_OUTCOME_CANCELLED) {
        BufAppend(out, cap, &at, note ? "The day-note request was cancelled."
                                       : "The voice-note request was cancelled.");
        return;
    }
    if (outcome == (uint32_t)MOS_INTENT_OUTCOME_FAILED) {
        BufAppend(out, cap, &at, note ? "The day-note request failed."
                                       : "The voice-note request failed.");
        return;
    }
    BufAppend(out, cap, &at, "Request finished.");
}

static void SetIntentText(const char* text) {
    CopyText(g_intent_text, (int32_t)sizeof(g_intent_text), text);
}

static void PollIntentStatus(void) {
    if (!g_intent_pending || g_intent_request == 0 || !IntentApiReady()) {
        return;
    }
    mos_intent_result_t result;
    ZeroBytes(&result, (uint32_t)sizeof(result));
    result.struct_size = (uint32_t)sizeof(result);
    result.version = MOS_INTENT_VERSION;
    if (g_api->intent_status(g_api->host_context, &result, (uint32_t)sizeof(result)) != MOS_OK) {
        return;
    }
    if (result.request_id != g_intent_request || result.action != g_intent_action ||
        result.state != (uint32_t)MOS_INTENT_STATE_DONE) {
        return;
    }
    char text[136];
    BuildIntentOutcomeText(g_intent_action, result.outcome, text, (int32_t)sizeof(text));
    SetIntentText(text);
    g_intent_pending = false;
    if (result.outcome == (uint32_t)MOS_INTENT_OUTCOME_OK) {
        ScanMarkers();
    }
}

static void SubmitIntent(uint32_t action) {
    if (!g_sheet_open) {
        return;
    }
    if (g_intent_pending) {
        PollIntentStatus();
        if (g_intent_pending) {
            SetIntentText("Request still pending - tap again to check.");
        }
        /* When it just finished, keep the outcome text visible; the next tap
         * can submit a new request. */
        return;
    }
    char iso[16];
    FormatDateISO(&g_selected, iso, (int32_t)sizeof(iso));
    if (!IntentApiReady()) {
        char text[136];
        int32_t at = 0;
        BufInit(text, (int32_t)sizeof(text));
        BufAppend(text, (int32_t)sizeof(text), &at,
                  action == (uint32_t)MOS_INTENT_OPEN_DAILY_NOTE
                      ? "Day notes unavailable: intent API/capability missing."
                      : "Voice notes unavailable: intent API/capability missing.");
        SetIntentText(text);
        return;
    }
    mos_intent_t intent;
    ZeroBytes(&intent, (uint32_t)sizeof(intent));
    intent.struct_size = (uint32_t)sizeof(intent);
    intent.version = MOS_INTENT_VERSION;
    intent.action = action;
    intent.flags = 0;
    intent.chapter_index = -1;
    intent.page = -1;
    intent.reserved0 = 0;
    bool note = action == (uint32_t)MOS_INTENT_OPEN_DAILY_NOTE;
    if (note) {
        CopyFixed(intent.date, (int32_t)sizeof(intent.date), iso);
    } else {
        char path[64];
        BuildDayNotePath(&g_selected, path, (int32_t)sizeof(path));
        CopyFixed(intent.path, (int32_t)sizeof(intent.path), path);
    }
    uint32_t request = 0;
    mos_result_t rc =
        g_api->intent_submit(g_api->host_context, &intent, (uint32_t)sizeof(intent), &request);
    char text[136];
    int32_t at = 0;
    BufInit(text, (int32_t)sizeof(text));
    if (rc == MOS_OK && request != 0) {
        g_intent_request = request;
        g_intent_action = action;
        g_intent_pending = true;
        CopyFixed(g_intent_date, (int32_t)sizeof(g_intent_date), iso);
        BufAppend(text, (int32_t)sizeof(text), &at,
                  note ? "Day note request sent for " : "Voice note request sent for ");
        BufAppend(text, (int32_t)sizeof(text), &at, iso);
        BufAppend(text, (int32_t)sizeof(text), &at, ". Tap the action again to check.");
        SetIntentText(text);
        return;
    }
    BufAppend(text, (int32_t)sizeof(text), &at, note ? "Day note: " : "Voice note: ");
    if (rc == MOS_ERR_BUSY) {
        BufAppend(text, (int32_t)sizeof(text), &at, "request busy - another request is in progress.");
    } else if (rc == MOS_ERR_DENIED) {
        BufAppend(text, (int32_t)sizeof(text), &at, "permission denied.");
    } else if (rc == MOS_ERR_UNSUPPORTED) {
        BufAppend(text, (int32_t)sizeof(text), &at, "requests are not supported.");
    } else if (rc == MOS_ERR_INVALID) {
        BufAppend(text, (int32_t)sizeof(text), &at, "the request was invalid.");
    } else {
        BufAppend(text, (int32_t)sizeof(text), &at, "the request failed.");
    }
    SetIntentText(text);
}

/* -------------------------------------------------------------- layout */

static void ComputeLayout(int32_t width, int32_t height) {
    bool landscape = width >= height;
    if (!landscape) {
        int32_t ctrl_h = 92;
        if (height - ctrl_h < 160) {
            ctrl_h = height / 2;
        }
        if (ctrl_h < 24) {
            ctrl_h = 24;
        }
        int32_t content_h = height - ctrl_h;
        if (content_h < 16) {
            content_h = height > 16 ? height - 16 : 1;
        }
        g_canvas_rect.x = 0;
        g_canvas_rect.y = 0;
        g_canvas_rect.w = width;
        g_canvas_rect.h = content_h;
        int32_t margin = 24;
        int32_t gap = 12;
        int32_t bw = (width - 2 * margin - 2 * gap) / 3;
        if (bw < 60) {
            margin = 8;
            gap = 6;
            bw = (width - 2 * margin - 2 * gap) / 3;
        }
        if (bw < 1) {
            bw = 1;
        }
        int32_t bh = 68;
        if (bh > ctrl_h - 8) {
            bh = ctrl_h - 8;
        }
        if (bh < 12) {
            bh = ctrl_h > 8 ? ctrl_h - 4 : 12;
        }
        int32_t by = content_h + (height - content_h - bh) / 2;
        if (by + bh > height) {
            by = height - bh;
        }
        if (by < 0) {
            by = 0;
        }
        for (int32_t i = 0; i < 3; ++i) {
            g_btn_rects[i].x = margin + i * (bw + gap);
            g_btn_rects[i].y = by;
            g_btn_rects[i].w = bw;
            g_btn_rects[i].h = bh;
        }
    } else {
        int32_t side = width / 4;
        if (side < 140) {
            side = 140;
        }
        if (side > width / 2) {
            side = width / 2;
        }
        if (width - side < 16) {
            side = width > 16 ? width - 16 : 0;
        }
        g_canvas_rect.x = 0;
        g_canvas_rect.y = 0;
        g_canvas_rect.w = width - side;
        g_canvas_rect.h = height;
        int32_t margin = 16;
        int32_t gap = 12;
        int32_t bw = side - 2 * margin;
        if (bw < 1) {
            bw = 1;
            margin = 0;
        }
        int32_t bh = (height - 2 * margin - 2 * gap) / 3;
        if (bh < 12) {
            bh = 12;
        }
        for (int32_t i = 0; i < 3; ++i) {
            int32_t y = margin + i * (bh + gap);
            if (y + bh > height) {
                y = height > bh ? height - bh : 0;
            }
            g_btn_rects[i].x = width - side + margin;
            g_btn_rects[i].y = y;
            g_btn_rects[i].w = bw;
            g_btn_rects[i].h = bh;
        }
    }
    g_canvas_w = g_canvas_rect.w;
    g_canvas_h = g_canvas_rect.h;
}

static CalFrame MakeFrame(int32_t cw, int32_t ch) {
    (void)cw;
    CalFrame f;
    f.compact = ch < 700;
    f.pad = f.compact ? 12 : 24;
    f.header_h = f.compact ? 76 : 164;
    f.gap = f.compact ? 6 : 12;
    f.weekday_y = f.pad + f.header_h + f.gap;
    f.weekday_h = f.compact ? 26 : 42;
    f.grid_top = f.weekday_y + f.weekday_h;
    f.detail_h = f.compact ? 48 : 96;
    f.detail_y = ch - f.pad - f.detail_h;
    return f;
}

static cal_grid_t BuildGrid(int32_t cw, int32_t ch, int32_t year, int32_t month) {
    CalFrame f = MakeFrame(cw, ch);
    int32_t avail = f.detail_y - f.gap - f.grid_top;
    if (avail < CAL_GRID_ROWS_MAX * 8) {
        avail = CAL_GRID_ROWS_MAX * 8;
    }
    int32_t cell_h = avail / CAL_GRID_ROWS_MAX;
    if (cell_h < 8) {
        cell_h = 8;
    }
    int32_t grid_w = cw - 2 * f.pad;
    if (grid_w < CAL_GRID_COLS * 8) {
        grid_w = CAL_GRID_COLS * 8;
    }
    int32_t cell_w = grid_w / CAL_GRID_COLS;
    int32_t gx = f.pad + (cw - 2 * f.pad - cell_w * CAL_GRID_COLS) / 2;
    cal_grid_t g;
    g.x = gx;
    g.y = f.grid_top;
    g.cell_w = cell_w;
    g.cell_h = cell_h;
    g.year = year;
    g.month = month;
    return g;
}

static CalSheet MakeSheet(void) {
    CalSheet s;
    ZeroBytes(&s, (uint32_t)sizeof(s));
    int32_t cw = g_canvas_w;
    int32_t ch = g_canvas_h;
    if (cw < 80 || ch < 80) {
        return s;
    }
    CalFrame f = MakeFrame(cw, ch);
    bool compact = ch < 700;
    int32_t pad = f.pad;
    int32_t panel_x = pad;
    int32_t panel_y = f.weekday_y;
    int32_t panel_w = cw - 2 * pad;
    int32_t panel_h = ch - panel_y - pad;
    if (panel_h < 132) {
        panel_h = 132;
        panel_y = ch - panel_h;
        if (panel_y < 0) {
            panel_y = 0;
        }
    }
    if (panel_w < 80) {
        panel_w = 80;
        panel_x = 0;
    }
    s.panel.x = panel_x;
    s.panel.y = panel_y;
    s.panel.w = panel_w;
    s.panel.h = panel_h;
    s.compact = compact;
    int32_t sp = compact ? 10 : 16;
    int32_t gap = compact ? 8 : 12;
    int32_t content_x = panel_x + sp;
    int32_t content_w = panel_w - 2 * sp;
    if (content_w < 40) {
        content_w = panel_w > 40 ? panel_w - 8 : panel_w;
        content_x = panel_x + (panel_w - content_w) / 2;
    }
    int32_t dh = compact ? 28 : 40;
    int32_t ih = compact ? 26 : 36;
    int32_t mh = compact ? 24 : 34;
    int32_t rh = compact ? 24 : 34;
    int32_t th = compact ? 24 : 34;
    int32_t y = panel_y + sp;
    if (y + dh > panel_y + panel_h) {
        dh = panel_y + panel_h - y;
        if (dh < 8) {
            dh = 8;
        }
    }
    s.label[SL_DATE].x = content_x;
    s.label[SL_DATE].y = y;
    s.label[SL_DATE].w = content_w;
    s.label[SL_DATE].h = dh;
    y += dh;
    s.label[SL_ISO].x = content_x;
    s.label[SL_ISO].y = y;
    s.label[SL_ISO].w = content_w;
    s.label[SL_ISO].h = ih;
    y += ih;
    s.label[SL_MARKER].x = content_x;
    s.label[SL_MARKER].y = y;
    s.label[SL_MARKER].w = content_w;
    s.label[SL_MARKER].h = mh;
    y += mh;
    s.label[SL_READING].x = content_x;
    s.label[SL_READING].y = y;
    s.label[SL_READING].w = content_w;
    s.label[SL_READING].h = rh;
    y += rh;
    s.label[SL_TIME].x = content_x;
    s.label[SL_TIME].y = y;
    s.label[SL_TIME].w = content_w;
    s.label[SL_TIME].h = th;

    int32_t bh = compact ? 44 : 64;
    int32_t bw = (content_w - gap) / 2;
    if (bw < 24) {
        bw = content_w > 24 ? content_w : 24;
    }
    if (bh < 20) {
        bh = 20;
    }
    int32_t total_h = 2 * bh + gap;
    int32_t by = panel_y + panel_h - sp - total_h;
    if (by < y + th + gap) {
        by = y + th + gap;
    }
    if (by + total_h > panel_y + panel_h) {
        by = panel_y + panel_h - total_h;
        if (by < 0) {
            by = 0;
        }
    }
    s.button[SB_BACK].x = content_x;
    s.button[SB_BACK].y = by;
    s.button[SB_BACK].w = bw;
    s.button[SB_BACK].h = bh;
    s.button[SB_TODAY].x = content_x + bw + gap;
    s.button[SB_TODAY].y = by;
    s.button[SB_TODAY].w = bw;
    s.button[SB_TODAY].h = bh;
    s.button[SB_NOTE].x = content_x;
    s.button[SB_NOTE].y = by + bh + gap;
    s.button[SB_NOTE].w = bw;
    s.button[SB_NOTE].h = bh;
    s.button[SB_VOICE].x = content_x + bw + gap;
    s.button[SB_VOICE].y = by + bh + gap;
    s.button[SB_VOICE].w = bw;
    s.button[SB_VOICE].h = bh;

    int32_t intent_h = compact ? 28 : 38;
    int32_t iy = by - gap - intent_h;
    if (iy < y + th + 2) {
        iy = y + th + 2;
    }
    if (iy + intent_h > by) {
        intent_h = by - iy;
        if (intent_h < 0) {
            intent_h = 0;
        }
    }
    s.label[SL_INTENT].x = content_x;
    s.label[SL_INTENT].y = iy;
    s.label[SL_INTENT].w = content_w;
    s.label[SL_INTENT].h = intent_h;

    /* Clamp every rectangle to the canvas as a final defensive step. */
    for (int32_t i = 0; i < CAL_SHEET_LABELS; ++i) {
        mos_rect_t r = s.label[i];
        if (r.x < 0) {
            r.x = 0;
        }
        if (r.y < 0) {
            r.y = 0;
        }
        if (r.x + r.w > cw) {
            r.w = cw - r.x;
        }
        if (r.y + r.h > ch) {
            r.h = ch - r.y;
        }
        if (r.w < 1) {
            r.w = 1;
        }
        if (r.h < 1) {
            r.h = 1;
        }
        s.label[i] = r;
    }
    for (int32_t i = 0; i < CAL_SHEET_BUTTONS; ++i) {
        mos_rect_t r = s.button[i];
        if (r.x < 0) {
            r.x = 0;
        }
        if (r.y < 0) {
            r.y = 0;
        }
        if (r.x + r.w > cw) {
            r.w = cw - r.x;
        }
        if (r.y + r.h > ch) {
            r.h = ch - r.y;
        }
        if (r.w < 1) {
            r.w = 1;
        }
        if (r.h < 1) {
            r.h = 1;
        }
        s.button[i] = r;
    }
    s.valid = true;
    return s;
}

/* --------------------------------------------------------------- fonts */

static CalFont LoadFont(int32_t size) {
    CalFont f;
    f.size = size;
    f.handle = 0;
    if (API_HAS(font_load)) {
        f.handle = g_api->font_load(g_api->host_context, NULL, size);
    }
    return f;
}

static void LoadFonts(void) {
    if (g_fonts_loaded) return;
    g_fonts_loaded = true;
    bool compact = g_canvas_h < 700;
    g_font_month = LoadFont(compact ? 42 : 56);
    g_font_year = LoadFont(compact ? 24 : 34);
    g_font_weekday = LoadFont(compact ? 16 : 20);
    g_font_day = LoadFont(compact ? 30 : 40);
    g_font_detail = LoadFont(compact ? 20 : 26);
    g_font_small = LoadFont(compact ? 15 : 18);
    g_font_stamp = LoadFont(compact ? 48 : 84);
}

static void FreeFonts(void) {
    if (!g_fonts_loaded) return;
    CalFont* fonts[] = {&g_font_month, &g_font_year, &g_font_weekday, &g_font_day,
                       &g_font_detail, &g_font_small, &g_font_stamp};
    for (uint32_t i = 0; i < sizeof(fonts) / sizeof(fonts[0]); ++i) {
        if (fonts[i]->handle && API_HAS(font_free))
            g_api->font_free(g_api->host_context, fonts[i]->handle);
        fonts[i]->handle = 0;
    }
    g_fonts_loaded = false;
}

static void MeasureText(const CalFont* font, const char* text, int32_t max_w, int32_t* w,
                        int32_t* h) {
    int32_t tw = 0, th = 0;
    /* CanvasSupported requires real host metrics; native fallback needs none. */
    g_api->text_measure(g_api->host_context, font->handle, text, max_w, &tw, &th);
    if (tw < 0) {
        tw = 0;
    }
    if (th < 0) {
        th = 0;
    }
    if (max_w > 0 && tw > max_w) {
        tw = max_w;
    }
    if (w != 0) {
        *w = tw;
    }
    if (h != 0) {
        *h = th;
    }
}

/* ---------------------------------------------------------- canvas draw */

static void DrawSheetText(void* host, mos_rect_t box, const CalFont* font, const char* text) {
    if (text == 0 || text[0] == '\0' || box.w <= 0 || box.h <= 0) {
        return;
    }
    int32_t tw = 0, th = 0;
    MeasureText(font, text, box.w, &tw, &th);
    int32_t x = box.x;
    int32_t y = box.y;
    if (y + th > box.y + box.h) {
        y = box.y + box.h - th;
        if (y < box.y) {
            y = box.y;
        }
    }
    g_api->canvas_text(host, g_canvas, font->handle, x, y, text, 0);
}

static void DrawSheet(void* host) {
    CalSheet s = MakeSheet();
    if (!s.valid) {
        return;
    }
    g_api->canvas_rect(host, g_canvas, s.panel, 255, 0, true);
    g_api->canvas_rect(host, g_canvas, s.panel, 0, s.compact ? 2 : 3, false);
    char date[64];
    char iso[16];
    char marker[96];
    char reading[64];
    char status[48];
    BuildSheetDate(&g_selected, date, (int32_t)sizeof(date));
    BuildSheetIso(&g_selected, iso, (int32_t)sizeof(iso));
    BuildMarkerLine(&g_selected, marker, (int32_t)sizeof(marker));
    BuildReadingLine(reading, (int32_t)sizeof(reading));
    BuildStatusLine(status, (int32_t)sizeof(status));
    DrawSheetText(host, s.label[SL_DATE], &g_font_detail, date);
    DrawSheetText(host, s.label[SL_ISO], &g_font_detail, iso);
    DrawSheetText(host, s.label[SL_MARKER], &g_font_small, marker);
    DrawSheetText(host, s.label[SL_READING], &g_font_small, reading);
    DrawSheetText(host, s.label[SL_TIME], &g_font_small, status);
    DrawSheetText(host, s.label[SL_INTENT], &g_font_small, g_intent_text);
}

static void DrawCanvas(void) {
    if (g_canvas == 0 || !API_HAS(canvas_clear)) {
        return;
    }
    void* host = g_api->host_context;
    int32_t cw = g_canvas_w;
    int32_t ch = g_canvas_h;
    if (cw <= 0 || ch <= 0) {
        return;
    }
    g_api->canvas_clear(host, g_canvas, 255);
    CalFrame f = MakeFrame(cw, ch);
    cal_grid_t grid = BuildGrid(cw, ch, g_view_year, g_view_month);
    char buf[64];
    char small[64];

    /* Heading: large month name, year, and an outlined selected-day stamp. */
    const char* month_name = MonthName(g_view_month);
    char year_buf[8];
    int32_t at = 0;
    BufInit(year_buf, (int32_t)sizeof(year_buf));
    BufAppendInt(year_buf, (int32_t)sizeof(year_buf), &at, g_view_year);

    int32_t stamp_w = f.compact ? 60 : 104;
    int32_t stamp_h = f.compact ? 60 : 116;
    int32_t stamp_x = cw - f.pad - stamp_w;
    int32_t stamp_y = f.pad + (f.header_h - stamp_h) / 2;
    if (stamp_y < f.pad) {
        stamp_y = f.pad;
    }
    int32_t text_limit = stamp_x - f.pad - 8;
    if (text_limit < 32) {
        text_limit = 32;
    }

    int32_t mw = 0, mh = 0;
    MeasureText(&g_font_month, month_name, text_limit, &mw, &mh);
    int32_t month_x = f.pad;
    int32_t month_y = f.pad + (f.compact ? 2 : 2);
    g_api->canvas_text(host, g_canvas, g_font_month.handle, month_x, month_y, month_name, 0);

    int32_t yw = 0, yh = 0;
    MeasureText(&g_font_year, year_buf, text_limit, &yw, &yh);
    int32_t year_x = month_x;
    int32_t year_y;
    if (f.compact) {
        year_x = month_x + mw + 10;
        if (year_x > stamp_x - yw - 4) {
            year_x = month_x;
        }
        year_y = month_y + (mh > yh ? mh - yh : 0);
    } else {
        year_y = month_y + mh + 6;
    }
    if (year_y + yh > f.pad + f.header_h) {
        year_y = f.pad + f.header_h - yh;
        if (year_y < f.pad) {
            year_y = f.pad;
        }
    }
    g_api->canvas_text(host, g_canvas, g_font_year.handle, year_x, year_y, year_buf, 0);

    mos_rect_t stamp_rect = {stamp_x, stamp_y, stamp_w, stamp_h};
    g_api->canvas_rect(host, g_canvas, stamp_rect, 0, f.compact ? 2 : 3, false);
    char day_num[8];
    at = 0;
    BufInit(day_num, (int32_t)sizeof(day_num));
    BufAppendInt(day_num, (int32_t)sizeof(day_num), &at, g_selected.day);
    int32_t dw = 0, dh = 0;
    MeasureText(&g_font_stamp, day_num, stamp_w - 6, &dw, &dh);
    int32_t dx = stamp_x + (stamp_w - dw) / 2;
    int32_t dy = stamp_y + (stamp_h - dh) / 2;
    if (dx < stamp_x + 2) {
        dx = stamp_x + 2;
    }
    if (dy < stamp_y + 2) {
        dy = stamp_y + 2;
    }
    if (dy + dh > stamp_y + stamp_h - 2) {
        dy = stamp_y + stamp_h - 2 - dh;
    }
    g_api->canvas_text(host, g_canvas, g_font_stamp.handle, dx, dy, day_num, 0);

    if (g_sheet_open) {
        DrawSheet(host);
        g_api->canvas_commit(host, g_canvas);
        return;
    }

    /* Weekday header and rule. */
    for (int32_t col = 0; col < CAL_GRID_COLS; ++col) {
        const char* label = k_weekdays_short[col];
        int32_t ww = 0, wh = 0;
        MeasureText(&g_font_weekday, label, grid.cell_w - 2, &ww, &wh);
        int32_t wx = grid.x + col * grid.cell_w + (grid.cell_w - ww) / 2;
        int32_t wy = f.weekday_y + (f.weekday_h - wh) / 2;
        if (wy < f.weekday_y) {
            wy = f.weekday_y;
        }
        g_api->canvas_text(host, g_canvas, g_font_weekday.handle, wx, wy, label, 0);
    }
    int32_t rule_y = f.weekday_y + f.weekday_h - 1;
    g_api->canvas_line(host, g_canvas, grid.x, rule_y, grid.x + grid.cell_w * CAL_GRID_COLS,
                       rule_y, 0);

    /* Month grid. */
    int32_t weeks = cal_weeks_in_month(g_view_year, g_view_month);
    if (weeks < 4) {
        weeks = 4;
    }
    if (weeks > CAL_GRID_ROWS_MAX) {
        weeks = CAL_GRID_ROWS_MAX;
    }
    int32_t gx = grid.x;
    int32_t gy = grid.y;
    int32_t gw = grid.cell_w * CAL_GRID_COLS;
    int32_t gh = grid.cell_h * weeks;
    mos_rect_t grid_rect = {gx, gy, gw, gh};
    g_api->canvas_rect(host, g_canvas, grid_rect, 0, 2, false);
    for (int32_t col = 1; col < CAL_GRID_COLS; ++col) {
        int32_t lx = gx + col * grid.cell_w;
        g_api->canvas_line(host, g_canvas, lx, gy, lx, gy + gh, 0);
    }
    for (int32_t row = 1; row < weeks; ++row) {
        int32_t ly = gy + row * grid.cell_h;
        g_api->canvas_line(host, g_canvas, gx, ly, gx + gw, ly, 0);
    }

    bool selected_in_view =
        g_selected.year == g_view_year && g_selected.month == g_view_month;
    bool today_in_view = g_clock_ok && g_today.year == g_view_year && g_today.month == g_view_month;
    for (int32_t row = 0; row < weeks; ++row) {
        for (int32_t col = 0; col < CAL_GRID_COLS; ++col) {
            int32_t day = cal_cell_to_day(g_view_year, g_view_month, row * CAL_GRID_COLS + col);
            if (day <= 0) {
                continue;
            }
            int32_t cx = gx + col * grid.cell_w;
            int32_t cy = gy + row * grid.cell_h;
            bool is_selected = selected_in_view && day == g_selected.day;
            bool is_today = today_in_view && day == g_today.day;
            uint8_t level = 0;
            if (is_selected) {
                mos_rect_t fill = {cx + 2, cy + 2, grid.cell_w - 4, grid.cell_h - 4};
                if (fill.w > 0 && fill.h > 0) {
                    g_api->canvas_rect(host, g_canvas, fill, 0, 1, true);
                }
                level = 255;
            } else if (is_today) {
                int32_t bar_w = grid.cell_w / 3;
                if (bar_w < 8) {
                    bar_w = 8;
                }
                int32_t bar_x = cx + (grid.cell_w - bar_w) / 2;
                int32_t bar_y = cy + grid.cell_h - (f.compact ? 7 : 10);
                mos_rect_t bar = {bar_x, bar_y, bar_w, 3};
                g_api->canvas_rect(host, g_canvas, bar, 0, 1, true);
            }
            cal_date_t cell_date = {g_view_year, g_view_month, day};
            if (MarkerFind(&cell_date, false) != 0) {
                int32_t dot = f.compact ? 4 : 6;
                int32_t mx = cx + grid.cell_w - dot - (f.compact ? 4 : 6);
                int32_t my = cy + (f.compact ? 4 : 6);
                mos_rect_t mark = {mx, my, dot, dot};
                if (mx > cx + 1 && my > cy + 1 && mx + dot < cx + grid.cell_w - 1 &&
                    my + dot < cy + grid.cell_h - 1) {
                    g_api->canvas_rect(host, g_canvas, mark, is_selected ? 255 : 0, 1, true);
                }
            }
            char num[8];
            at = 0;
            BufInit(num, (int32_t)sizeof(num));
            BufAppendInt(num, (int32_t)sizeof(num), &at, day);
            int32_t nw = 0, nh = 0;
            MeasureText(&g_font_day, num, grid.cell_w - 4, &nw, &nh);
            int32_t tx = cx + (grid.cell_w - nw) / 2;
            int32_t ty = cy + (grid.cell_h - nh) / 2;
            if (tx < cx + 1) {
                tx = cx + 1;
            }
            if (ty < cy + 2) {
                ty = cy + 2;
            }
            if (ty + nh > cy + grid.cell_h - 2) {
                ty = cy + grid.cell_h - 2 - nh;
                if (ty < cy + 1) {
                    ty = cy + 1;
                }
            }
            g_api->canvas_text(host, g_canvas, g_font_day.handle, tx, ty, num, level);
        }
    }

    /* Selected-day detail strip. */
    g_api->canvas_line(host, g_canvas, f.pad, f.detail_y, cw - f.pad, f.detail_y, 0);
    BuildDetailDate(&g_selected, buf, (int32_t)sizeof(buf));
    int32_t rw = 0, rh = 0;
    MeasureText(&g_font_detail, buf, cw - 2 * f.pad, &rw, &rh);
    int32_t detail_x = f.pad;
    int32_t detail_y = f.detail_y + (f.compact ? 4 : 8);
    if (detail_y + rh > f.detail_y + f.detail_h) {
        detail_y = f.detail_y + f.detail_h - rh;
        if (detail_y < f.detail_y) {
            detail_y = f.detail_y;
        }
    }
    g_api->canvas_text(host, g_canvas, g_font_detail.handle, detail_x, detail_y, buf, 0);

    BuildStatusLine(small, (int32_t)sizeof(small));
    int32_t sw = 0, sh = 0;
    MeasureText(&g_font_small, small, cw - 2 * f.pad, &sw, &sh);
    int32_t status_y = f.detail_y + f.detail_h - sh - 2;
    if (status_y < detail_y + rh + 2) {
        status_y = detail_y + rh + 2;
    }
    if (status_y + sh > f.detail_y + f.detail_h) {
        status_y = f.detail_y + f.detail_h - sh;
        if (status_y < f.detail_y) {
            status_y = f.detail_y;
        }
    }
    g_api->canvas_text(host, g_canvas, g_font_small.handle, detail_x, status_y, small, 0);

    g_api->canvas_commit(host, g_canvas);
}

/* ------------------------------------------------------- native fallback */

static void ApplyStyle(void* widget, int32_t font_size, mos_align_t align) {
    if (widget == 0 || !API_HAS(set_style)) {
        return;
    }
    mos_style_t style;
    style.font_size = font_size;
    style.align = align;
    style.radius = -1;
    style.border = 0;
    style.filled = false;
    g_api->set_style(g_api->host_context, widget, &style);
}

static void SetTextIf(void* widget, const char* text) {
    if (widget != 0 && API_HAS(set_text)) {
        g_api->set_text(g_api->host_context, widget, text);
    }
}

static void BuildFallbackDetail(char* out, int32_t cap) {
    char date_line[64];
    char status[40];
    BuildDetailDate(&g_selected, date_line, (int32_t)sizeof(date_line));
    BuildStatusLine(status, (int32_t)sizeof(status));
    int32_t at = 0;
    BufInit(out, cap);
    BufAppend(out, cap, &at, date_line);
    BufAppendChar(out, cap, &at, '\n');
    BufAppend(out, cap, &at, status);
}

static void CreateFallback(void) {
    int32_t cw = g_canvas_rect.w;
    int32_t ch = g_canvas_rect.h;
    bool compact = ch < 700;
    int32_t pad = compact ? 12 : 24;
    int32_t head_h = compact ? 48 : 72;
    int32_t detail_h = compact ? 56 : 88;
    int32_t gap = compact ? 8 : 12;
    int32_t list_y = pad + head_h + gap;
    int32_t detail_y = ch - pad - detail_h;
    int32_t list_h = detail_y - gap - list_y;
    if (list_h < 24) {
        list_h = 24;
    }
    char heading[32];
    char detail[112];
    BuildHeading(heading, (int32_t)sizeof(heading), g_view_year, g_view_month);
    BuildFallbackDetail(detail, (int32_t)sizeof(detail));

    if (API_HAS(label)) {
        mos_rect_t hr = {pad, pad, cw - 2 * pad, head_h};
        g_fb_heading = g_api->label(g_api->host_context, g_root, hr, heading);
        if (g_fb_heading != 0) {
            ApplyStyle(g_fb_heading, compact ? 30 : 42, MOS_ALIGN_LEFT);
        }
        mos_rect_t dr = {pad, detail_y, cw - 2 * pad, detail_h};
        g_fb_detail = g_api->label(g_api->host_context, g_root, dr, detail);
        if (g_fb_detail != 0) {
            ApplyStyle(g_fb_detail, compact ? 18 : 24, MOS_ALIGN_LEFT);
        }
    }

    g_fallback_list = false;
    if (API_HAS(list) && API_HAS(list_row_add) && API_HAS(clear)) {
        mos_rect_t lr = {pad, list_y, cw - 2 * pad, list_h};
        g_fb_list = g_api->list(g_api->host_context, g_root, lr, OnListClick, 0);
        if (g_fb_list != 0) {
            g_fallback_list = true;
            ApplyStyle(g_fb_list, compact ? 18 : 24, MOS_ALIGN_LEFT);
        }
    }
    if (!g_fallback_list && API_HAS(label)) {
        int32_t row_h = list_h / CAL_GRID_ROWS_MAX;
        if (row_h < 8) {
            row_h = 8;
        }
        for (int32_t row = 0; row < CAL_GRID_ROWS_MAX; ++row) {
            char line[48];
            BuildWeekLine(line, (int32_t)sizeof(line), g_view_year, g_view_month, row);
            mos_rect_t wr = {pad, list_y + row * row_h, cw - 2 * pad, row_h};
            g_fb_weeks[row] = g_api->label(g_api->host_context, g_root, wr, line);
            if (g_fb_weeks[row] != 0) {
                ApplyStyle(g_fb_weeks[row], compact ? 16 : 22, MOS_ALIGN_LEFT);
            }
        }
    }
}

static void RefreshFallback(void) {
    void* host = g_api->host_context;
    char heading[32];
    char detail[112];
    BuildHeading(heading, (int32_t)sizeof(heading), g_view_year, g_view_month);
    BuildFallbackDetail(detail, (int32_t)sizeof(detail));
    SetTextIf(g_fb_heading, heading);
    SetTextIf(g_fb_detail, detail);

    if (g_fb_list != 0 && g_fallback_list) {
        if (API_HAS(clear)) {
            g_api->clear(host, g_fb_list);
        }
        if (API_HAS(list_row_add)) {
            int32_t dim = cal_days_in_month(g_view_year, g_view_month);
            for (int32_t day = 1; day <= dim; ++day) {
                char row[64];
                BuildDayRow(row, (int32_t)sizeof(row), g_view_year, g_view_month, day);
                g_api->list_row_add(host, g_fb_list, row);
            }
        }
    } else {
        int32_t weeks = cal_weeks_in_month(g_view_year, g_view_month);
        for (int32_t row = 0; row < CAL_GRID_ROWS_MAX; ++row) {
            if (g_fb_weeks[row] == 0) {
                continue;
            }
            char line[48];
            if (row < weeks) {
                BuildWeekLine(line, (int32_t)sizeof(line), g_view_year, g_view_month, row);
            } else {
                line[0] = '\0';
            }
            SetTextIf(g_fb_weeks[row], line);
        }
    }
}

/* ------------------------------------------------------------- controls */

static void UpdateControls(void) {
    if (!API_HAS(set_enabled)) {
        return;
    }
    void* host = g_api->host_context;
    bool can_prev = !(g_view_year == CAL_MIN_YEAR && g_view_month == 1);
    bool can_next = !(g_view_year == CAL_MAX_YEAR && g_view_month == 12);
    if (g_buttons[BTN_PREV] != 0) {
        g_api->set_enabled(host, g_buttons[BTN_PREV], can_prev);
    }
    if (g_buttons[BTN_TODAY] != 0) {
        g_api->set_enabled(host, g_buttons[BTN_TODAY], true);
    }
    if (g_buttons[BTN_NEXT] != 0) {
        g_api->set_enabled(host, g_buttons[BTN_NEXT], can_next);
    }
}

static void Refresh(void) {
    PollIntentStatus();
    if (g_fallback) {
        RefreshFallback();
    } else {
        DrawCanvas();
    }
    UpdateControls();
    UpdateSheetUi();
    if (API_HAS(display_refresh)) {
        g_api->display_refresh(g_api->host_context, MOS_REFRESH_PARTIAL);
    }
}

static void CreateControls(void) {
    if (!API_HAS(button)) {
        return;
    }
    void* host = g_api->host_context;
    for (int32_t i = 0; i < 3; ++i) {
        g_btn_ids[i] = i;
        const char* label = i == BTN_PREV ? "Prev" : (i == BTN_TODAY ? "Today" : "Next");
        g_buttons[i] =
            g_api->button(host, g_root, g_btn_rects[i], label, OnButton, &g_btn_ids[i]);
        if (g_buttons[i] != 0) {
            ApplyStyle(g_buttons[i], 24, MOS_ALIGN_CENTER);
        }
    }
}

/* ------------------------------------------------------------- day sheet */

static void SetVisibleIf(void* widget, bool visible) {
    if (widget != 0 && API_HAS(set_visible)) {
        g_api->set_visible(g_api->host_context, widget, visible);
    }
}

static void UpdateSheetTexts(void) {
    if (!g_fallback) {
        return;
    }
    char date[64];
    char iso[16];
    char marker[96];
    char reading[64];
    char status[48];
    BuildSheetDate(&g_selected, date, (int32_t)sizeof(date));
    BuildSheetIso(&g_selected, iso, (int32_t)sizeof(iso));
    BuildMarkerLine(&g_selected, marker, (int32_t)sizeof(marker));
    BuildReadingLine(reading, (int32_t)sizeof(reading));
    BuildStatusLine(status, (int32_t)sizeof(status));
    SetTextIf(g_sheet_labels[SL_DATE], date);
    SetTextIf(g_sheet_labels[SL_ISO], iso);
    SetTextIf(g_sheet_labels[SL_MARKER], marker);
    SetTextIf(g_sheet_labels[SL_READING], reading);
    SetTextIf(g_sheet_labels[SL_TIME], status);
    SetTextIf(g_sheet_labels[SL_INTENT], g_intent_text);
}

static void UpdateSheetUi(void) {
    if (!g_sheet_available || !API_HAS(set_visible)) {
        return;
    }
    bool open = g_sheet_open;
    for (int32_t i = 0; i < CAL_SHEET_BUTTONS; ++i) {
        SetVisibleIf(g_sheet_buttons[i], open);
    }
    bool show_labels = open && g_fallback;
    for (int32_t i = 0; i < CAL_SHEET_LABELS; ++i) {
        SetVisibleIf(g_sheet_labels[i], show_labels);
    }
    if (g_fallback) {
        SetVisibleIf(g_fb_heading, !open);
        SetVisibleIf(g_fb_detail, !open);
        SetVisibleIf(g_fb_list, !open);
        for (int32_t i = 0; i < CAL_GRID_ROWS_MAX; ++i) {
            SetVisibleIf(g_fb_weeks[i], !open);
        }
    }
    if (open) {
        UpdateSheetTexts();
    }
}

static void CreateSheet(void) {
    g_sheet_available = false;
    if (!API_HAS(button) || !API_HAS(set_visible)) {
        return;
    }
    CalSheet s = MakeSheet();
    if (!s.valid) {
        return;
    }
    const int32_t ids[CAL_SHEET_BUTTONS] = {BTN_SHEET_BACK, BTN_SHEET_NOTE, BTN_SHEET_VOICE,
                                            BTN_SHEET_TODAY};
    const char* labels[CAL_SHEET_BUTTONS] = {"Back", "Open/Create day note", "Add voice note",
                                             "Today"};
    void* host = g_api->host_context;
    for (int32_t i = 0; i < CAL_SHEET_BUTTONS; ++i) {
        g_sheet_ids[i] = ids[i];
        g_sheet_buttons[i] =
            g_api->button(host, g_root, s.button[i], labels[i], OnButton, &g_sheet_ids[i]);
        if (g_sheet_buttons[i] != 0) {
            ApplyStyle(g_sheet_buttons[i], s.compact ? 18 : 22, MOS_ALIGN_CENTER);
        }
        SetVisibleIf(g_sheet_buttons[i], false);
    }
    bool buttons_ok = true;
    for (int32_t i = 0; i < CAL_SHEET_BUTTONS; ++i) {
        if (g_sheet_buttons[i] == 0) {
            buttons_ok = false;
        }
    }
    bool labels_ok = true;
    if (g_fallback) {
        if (!API_HAS(label)) {
            labels_ok = false;
        } else {
            for (int32_t i = 0; i < CAL_SHEET_LABELS; ++i) {
                g_sheet_labels[i] = g_api->label(host, g_root, s.label[i], "");
                if (g_sheet_labels[i] != 0) {
                    int32_t font = 18;
                    if (i == SL_DATE) {
                        font = s.compact ? 20 : 26;
                    } else if (i == SL_ISO) {
                        font = s.compact ? 18 : 24;
                    } else {
                        font = s.compact ? 16 : 20;
                    }
                    ApplyStyle(g_sheet_labels[i], font, MOS_ALIGN_LEFT);
                } else {
                    labels_ok = false;
                }
                SetVisibleIf(g_sheet_labels[i], false);
            }
        }
    }
    g_sheet_available = buttons_ok && labels_ok;
    if (!g_sheet_available) {
        for (int32_t i = 0; i < CAL_SHEET_BUTTONS; ++i) {
            SetVisibleIf(g_sheet_buttons[i], false);
        }
        for (int32_t i = 0; i < CAL_SHEET_LABELS; ++i) {
            SetVisibleIf(g_sheet_labels[i], false);
        }
    }
}

/* ----------------------------------------------------------- callbacks */

static void SelectDay(int32_t day) {
    int32_t dim = cal_days_in_month(g_view_year, g_view_month);
    if (day < 1 || day > dim) {
        return;
    }
    bool same = g_selected.year == g_view_year && g_selected.month == g_view_month &&
                g_selected.day == day;
    if (same) {
        if (g_sheet_available && !g_sheet_open) {
            g_sheet_open = true;
            ScanMarkers();
            Refresh();
        }
        return;
    }
    g_selected.year = g_view_year;
    g_selected.month = g_view_month;
    g_selected.day = day;
    SaveSettings();
    if (g_sheet_available) {
        g_sheet_open = true;
    }
    ScanMarkers();
    Refresh();
}

static void OnCanvasTouch(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if (event != MOS_EVENT_TOUCH || data == 0) {
        return;
    }
    const mos_touch_event_t* touch = (const mos_touch_event_t*)data;
    if (touch->phase != MOS_TOUCH_UP) {
        return;
    }
    if (g_sheet_open) {
        return;
    }
    cal_grid_t grid = BuildGrid(g_canvas_w, g_canvas_h, g_view_year, g_view_month);
    int32_t day = cal_grid_hit(&grid, touch->x, touch->y);
    if (day > 0) {
        SelectDay(day);
    }
}

static void OnListClick(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if (event != MOS_EVENT_CLICK || data == 0) {
        return;
    }
    int32_t row = *(const int32_t*)data;
    if (row < 0) {
        return;
    }
    SelectDay(row + 1);
}

static void OnButton(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    if (event != MOS_EVENT_CLICK || context == 0) {
        return;
    }
    int32_t id = *(const int32_t*)context;
    if (id == BTN_PREV) {
        if (cal_add_month(&g_view_year, &g_view_month, -1)) {
            SaveSettings();
            Refresh();
        }
    } else if (id == BTN_NEXT) {
        if (cal_add_month(&g_view_year, &g_view_month, 1)) {
            SaveSettings();
            Refresh();
        }
    } else if (id == BTN_TODAY) {
        cal_date_t target = g_clock_ok ? g_today : DefaultDate();
        if (cal_compare(&g_selected, &target) == 0 && g_view_year == target.year &&
            g_view_month == target.month) {
            return;
        }
        g_selected = target;
        g_view_year = target.year;
        g_view_month = target.month;
        SaveSettings();
        Refresh();
    } else if (id == BTN_SHEET_BACK) {
        if (g_sheet_open) {
            g_sheet_open = false;
            Refresh();
        }
    } else if (id == BTN_SHEET_NOTE) {
        if (g_sheet_open) {
            SubmitIntent((uint32_t)MOS_INTENT_OPEN_DAILY_NOTE);
            Refresh();
        }
    } else if (id == BTN_SHEET_VOICE) {
        if (g_sheet_open) {
            SubmitIntent((uint32_t)MOS_INTENT_ATTACH_VOICE_NOTE);
            Refresh();
        }
    } else if (id == BTN_SHEET_TODAY) {
        if (g_sheet_open) {
            cal_date_t target = g_clock_ok ? g_today : DefaultDate();
            g_selected = target;
            g_view_year = target.year;
            g_view_month = target.month;
            g_sheet_open = false;
            SaveSettings();
            Refresh();
        }
    }
}

/* --------------------------------------------------------------- entry */

static bool CanvasSupported(void) {
    if (g_api == 0) {
        return false;
    }
    if ((g_api->caps & (MOS_CAP_CANVAS | MOS_CAP_FONTS)) !=
        (MOS_CAP_CANVAS | MOS_CAP_FONTS)) {
        return false;
    }
    if (!API_HAS(canvas) || !API_HAS(canvas_clear) || !API_HAS(canvas_line) ||
        !API_HAS(canvas_rect) || !API_HAS(canvas_text) || !API_HAS(canvas_commit) ||
        !API_HAS(text_measure) || !API_HAS(font_load) || !API_HAS(font_free)) {
        return false;
    }
    return true;
}

void mos_app_pause(void* host) {
    (void)host;
    if (g_api != 0) {
        SaveSettings();
        FreeFonts();
    }
}

void mos_app_resume(void* host) {
    (void)host;
    if (g_api == 0 || g_root == 0) {
        return;
    }
    if (g_canvas != 0) LoadFonts();
    ScanMarkers();
    Refresh();
}

int mos_app_main(int argc, char** argv) {
    if (argc != 1 || argv == 0 || argv[0] == 0) {
        return 1;
    }
    const struct mos_api* api = (const struct mos_api*)argv[0];
    if (api->abi_version != MOS_ABI_VERSION) {
        return 2;
    }
    /* A short table cut inside the mandatory ABI 2.0 base is not a valid old
     * host: reject it cleanly. Appended 2.1/2.2 fields stay optional. */
    if (api->struct_size <
        (uint32_t)offsetof(struct mos_api, display_refresh)) {
        return 2;
    }
    if ((api->caps & MOS_CAP_UI) == 0 || api->width < 160 || api->height < 160) {
        return 2;
    }
    if (api->root == 0 || !MOS_HAS_FIELD(api, button) || api->button == 0) {
        return 3;
    }

    g_api = api;
    g_root = 0;
    g_canvas = 0;
    g_fb_heading = 0;
    g_fb_detail = 0;
    g_fb_list = 0;
    for (int32_t i = 0; i < 3; ++i) {
        g_buttons[i] = 0;
        g_btn_ids[i] = i;
    }
    for (int32_t i = 0; i < CAL_GRID_ROWS_MAX; ++i) {
        g_fb_weeks[i] = 0;
    }
    g_fallback = false;
    g_fallback_list = false;
    g_fonts_loaded = false;
    g_sheet_open = false;
    g_sheet_available = false;
    for (int32_t i = 0; i < CAL_SHEET_BUTTONS; ++i) {
        g_sheet_buttons[i] = 0;
        g_sheet_ids[i] = 0;
    }
    for (int32_t i = 0; i < CAL_SHEET_LABELS; ++i) {
        g_sheet_labels[i] = 0;
    }
    g_marker_count = 0;
    g_markers_available = false;
    g_markers_partial = false;
    g_intent_request = 0;
    g_intent_action = 0;
    g_intent_pending = false;
    g_intent_date[0] = '\0';
    g_intent_text[0] = '\0';

    void* host = g_api->host_context;
    g_root = g_api->root(host);
    if (g_root == 0) {
        return 4;
    }

    InitDateState();
    ComputeLayout(g_api->width, g_api->height);
    CreateControls();

    if (CanvasSupported()) {
        g_canvas = g_api->canvas(host, g_root, g_canvas_rect, OnCanvasTouch, 0);
    }
    if (g_canvas != 0) {
        g_fallback = false;
        LoadFonts();
    } else {
        g_fallback = true;
        CreateFallback();
    }
    ScanMarkers();
    CreateSheet();
    Refresh();
    return 0;
}
