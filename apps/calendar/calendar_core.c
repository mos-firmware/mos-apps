#include "calendar_core.h"

static int64_t DivFloor(int64_t a, int64_t b) {
    /* b > 0 */
    int64_t q = a / b;
    int64_t r = a % b;
    if (r < 0) {
        q -= 1;
    }
    return q;
}

bool cal_is_leap(int32_t year) {
    return (year % 4 == 0) && ((year % 100 != 0) || (year % 400 == 0));
}

int32_t cal_days_in_month(int32_t year, int32_t month) {
    switch (month) {
        case 1: case 3: case 5: case 7: case 8: case 10: case 12:
            return 31;
        case 4: case 6: case 9: case 11:
            return 30;
        case 2:
            return cal_is_leap(year) ? 29 : 28;
        default:
            return 0;
    }
}

int32_t cal_days_in_year(int32_t year) {
    return cal_is_leap(year) ? 366 : 365;
}

int64_t cal_days_from_civil(int32_t year, int32_t month, int32_t day) {
    int64_t y = (int64_t)year;
    int64_t m = (int64_t)month;
    int64_t d = (int64_t)day;
    y -= (m <= 2) ? 1 : 0;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400; /* [0, 399] */
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

void cal_civil_from_days(int64_t z, int32_t* year, int32_t* month, int32_t* day) {
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    int64_t d = doy - (153 * mp + 2) / 5 + 1;
    int64_t m = mp + (mp < 10 ? 3 : -9);
    y += (m <= 2) ? 1 : 0;
    if (year != 0) {
        *year = (int32_t)y;
    }
    if (month != 0) {
        *month = (int32_t)m;
    }
    if (day != 0) {
        *day = (int32_t)d;
    }
}

bool cal_date_valid(const cal_date_t* date) {
    if (date == 0) {
        return false;
    }
    if (date->year < 1 || date->year > 9999) {
        return false;
    }
    int32_t dim = cal_days_in_month(date->year, date->month);
    return dim > 0 && date->day >= 1 && date->day <= dim;
}

bool cal_date_supported(const cal_date_t* date) {
    if (!cal_date_valid(date)) {
        return false;
    }
    return date->year >= CAL_MIN_YEAR && date->year <= CAL_MAX_YEAR;
}

int32_t cal_compare(const cal_date_t* a, const cal_date_t* b) {
    if (a->year != b->year) {
        return a->year < b->year ? -1 : 1;
    }
    if (a->month != b->month) {
        return a->month < b->month ? -1 : 1;
    }
    if (a->day != b->day) {
        return a->day < b->day ? -1 : 1;
    }
    return 0;
}

int32_t cal_weekday(int32_t year, int32_t month, int32_t day) {
    cal_date_t d = {year, month, day};
    if (!cal_date_valid(&d)) {
        return -1;
    }
    int64_t z = cal_days_from_civil(year, month, day);
    /* 1970-01-01 was a Thursday: Monday-first index 3. */
    int64_t wd = (z + 3) % 7;
    if (wd < 0) {
        wd += 7;
    }
    return (int32_t)wd;
}

int32_t cal_first_weekday(int32_t year, int32_t month) {
    cal_date_t d = {year, month, 1};
    if (!cal_date_valid(&d)) {
        return -1;
    }
    return cal_weekday(year, month, 1);
}

bool cal_epoch_to_civil(int64_t epoch_seconds, cal_date_t* out) {
    if (out == 0) {
        return false;
    }
    int64_t days = DivFloor(epoch_seconds, 86400);
    /* 0001-01-01 = -719162, 9999-12-31 = 2932896 days from 1970-01-01. */
    if (days < -719162 || days > 2932896) {
        return false;
    }
    int32_t y = 0, m = 0, d = 0;
    cal_civil_from_days(days, &y, &m, &d);
    if (y < 1 || y > 9999) {
        return false;
    }
    out->year = y;
    out->month = m;
    out->day = d;
    return true;
}

bool cal_epoch_to_supported_date(int64_t epoch_seconds, cal_date_t* out) {
    cal_date_t d = {0, 0, 0};
    if (!cal_epoch_to_civil(epoch_seconds, &d)) {
        return false;
    }
    if (!cal_date_supported(&d)) {
        return false;
    }
    if (out != 0) {
        *out = d;
    }
    return true;
}

bool cal_add_month(int32_t* year, int32_t* month, int32_t delta) {
    if (year == 0 || month == 0) {
        return false;
    }
    int64_t total = ((int64_t)*year - CAL_MIN_YEAR) * 12 + ((int64_t)*month - 1) + (int64_t)delta;
    const int64_t max_index = (int64_t)(CAL_MAX_YEAR - CAL_MIN_YEAR + 1) * 12 - 1;
    if (total < 0) {
        total = 0;
    }
    if (total > max_index) {
        total = max_index;
    }
    int32_t ny = CAL_MIN_YEAR + (int32_t)(total / 12);
    int32_t nm = (int32_t)(total % 12) + 1;
    bool changed = (ny != *year) || (nm != *month);
    *year = ny;
    *month = nm;
    return changed;
}

int32_t cal_weeks_in_month(int32_t year, int32_t month) {
    int32_t first = cal_first_weekday(year, month);
    int32_t dim = cal_days_in_month(year, month);
    if (first < 0 || dim <= 0) {
        return -1;
    }
    return (first + dim + 6) / 7;
}

int32_t cal_cell_to_day(int32_t year, int32_t month, int32_t cell) {
    int32_t first = cal_first_weekday(year, month);
    int32_t dim = cal_days_in_month(year, month);
    if (first < 0 || dim <= 0 || cell < 0 || cell >= CAL_GRID_COLS * CAL_GRID_ROWS_MAX) {
        return 0;
    }
    int32_t index = cell - first;
    if (index < 0 || index >= dim) {
        return 0;
    }
    return index + 1;
}

bool cal_day_to_cell(int32_t year, int32_t month, int32_t day, int32_t* cell) {
    int32_t dim = cal_days_in_month(year, month);
    int32_t first = cal_first_weekday(year, month);
    if (first < 0 || dim <= 0 || day < 1 || day > dim || cell == 0) {
        return false;
    }
    *cell = first + day - 1;
    return true;
}

int32_t cal_grid_hit(const cal_grid_t* grid, int32_t px, int32_t py) {
    if (grid == 0 || grid->cell_w <= 0 || grid->cell_h <= 0) {
        return 0;
    }
    int32_t dx = px - grid->x;
    int32_t dy = py - grid->y;
    if (dx < 0 || dy < 0) {
        return 0;
    }
    int32_t col = dx / grid->cell_w;
    int32_t row = dy / grid->cell_h;
    int32_t weeks = cal_weeks_in_month(grid->year, grid->month);
    if (col < 0 || col >= CAL_GRID_COLS || weeks <= 0 || row >= weeks) {
        return 0;
    }
    return cal_cell_to_day(grid->year, grid->month, row * CAL_GRID_COLS + col);
}

/* ------------------------------------------------------- public names/JSON */

static bool CalStrEq(const char* a, const char* b) {
    if (a == 0 || b == 0) {
        return false;
    }
    while (*a != '\0' && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

static int32_t CalStrLen(const char* s) {
    int32_t n = 0;
    if (s != 0) {
        while (s[n] != '\0') {
            ++n;
        }
    }
    return n;
}

static bool ParseDigits(const char* s, int32_t at, int32_t count, int32_t* out) {
    int32_t value = 0;
    for (int32_t i = 0; i < count; ++i) {
        char c = s[at + i];
        if (c < '0' || c > '9') {
            return false;
        }
        value = value * 10 + (c - '0');
    }
    *out = value;
    return true;
}

static bool ParseIso10(const char* s, cal_date_t* out) {
    if (s == 0 || out == 0 || s[4] != '-' || s[7] != '-') {
        return false;
    }
    int32_t y = 0, m = 0, d = 0;
    if (!ParseDigits(s, 0, 4, &y) || !ParseDigits(s, 5, 2, &m) || !ParseDigits(s, 8, 2, &d)) {
        return false;
    }
    cal_date_t date = {y, m, d};
    if (!cal_date_supported(&date)) {
        return false;
    }
    *out = date;
    return true;
}

bool cal_parse_iso_date(const char* s, cal_date_t* out) {
    if (s == 0 || out == 0 || CalStrLen(s) != 10) {
        return false;
    }
    return ParseIso10(s, out);
}

bool cal_day_note_name_date(const char* name, cal_date_t* out) {
    if (name == 0 || out == 0 || name[10] != '.' || name[11] != 'm' || name[12] != 'd' ||
        name[13] != '\0') {
        return false;
    }
    return ParseIso10(name, out);
}

bool cal_voice_note_name_date(const char* name, cal_date_t* out) {
    if (name == 0 || out == 0 || CalStrLen(name) < 19) {
        return false;
    }
    int32_t y = 0, m = 0, d = 0, hh = 0, mm = 0, ss = 0;
    if (!ParseDigits(name, 0, 4, &y) || !ParseDigits(name, 4, 2, &m) ||
        !ParseDigits(name, 6, 2, &d) || name[8] != '-' ||
        !ParseDigits(name, 9, 2, &hh) || !ParseDigits(name, 11, 2, &mm) ||
        !ParseDigits(name, 13, 2, &ss)) {
        return false;
    }
    cal_date_t date = {y, m, d};
    if (!cal_date_supported(&date) || hh > 23 || mm > 59 || ss > 59) {
        return false;
    }
    int32_t at = 15;
    if (name[at] == '-') {
        ++at;
        int32_t count = 0;
        int32_t value = 0;
        while (name[at] >= '0' && name[at] <= '9') {
            if (count >= 2) {
                return false;
            }
            value = value * 10 + (name[at] - '0');
            ++count;
            ++at;
        }
        if (count < 1 || value < 2 || value > 99) {
            return false;
        }
    }
    if (name[at] != '.' || name[at + 1] != 'w' || name[at + 2] != 'a' || name[at + 3] != 'v' ||
        name[at + 4] != '\0') {
        return false;
    }
    *out = date;
    return true;
}

/* Minimal bounded JSON cursor (no libc, no allocation). */
typedef struct {
    const char* p;
    const char* end;
} cal_jp_t;

static void JpWs(cal_jp_t* j) {
    while (j->p < j->end) {
        char c = *j->p;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            ++j->p;
        } else {
            break;
        }
    }
}

static bool JpEat(cal_jp_t* j, char c) {
    JpWs(j);
    if (j->p < j->end && *j->p == c) {
        ++j->p;
        return true;
    }
    return false;
}

static bool JpLiteral(cal_jp_t* j, const char* lit) {
    int32_t n = CalStrLen(lit);
    if (j->end - j->p < n) {
        return false;
    }
    for (int32_t i = 0; i < n; ++i) {
        if (j->p[i] != lit[i]) {
            return false;
        }
    }
    j->p += n;
    return true;
}

/* Decodes a JSON string. usable becomes false when the value overflows the
 * caller buffer or uses an unsupported escape; callers then skip it. */
static bool JpString(cal_jp_t* j, char* out, int32_t cap, bool* usable) {
    if (usable != 0) {
        *usable = true;
    }
    if (out != 0 && cap > 0) {
        out[0] = '\0';
    }
    JpWs(j);
    if (j->p >= j->end || *j->p != '"') {
        return false;
    }
    ++j->p;
    int32_t len = 0;
    while (j->p < j->end) {
        unsigned char c = (unsigned char)*j->p++;
        if (c == '"') {
            if (out != 0 && cap > 0) {
                out[len < cap ? len : cap - 1] = '\0';
            }
            return true;
        }
        if (c < 0x20u) {
            return false;
        }
        if (c == '\\') {
            if (j->p >= j->end) {
                return false;
            }
            char e = *j->p++;
            char d = 0;
            switch (e) {
                case '"': d = '"'; break;
                case '\\': d = '\\'; break;
                case '/': d = '/'; break;
                case 'b': d = '\b'; break;
                case 'f': d = '\f'; break;
                case 'n': d = '\n'; break;
                case 'r': d = '\r'; break;
                case 't': d = '\t'; break;
                case 'u':
                    if (usable != 0) {
                        *usable = false;
                    }
                    for (int32_t i = 0; i < 4; ++i) {
                        if (j->p >= j->end) {
                            return false;
                        }
                        char h = *j->p++;
                        if (!((h >= '0' && h <= '9') || (h >= 'a' && h <= 'f') ||
                              (h >= 'A' && h <= 'F'))) {
                            return false;
                        }
                    }
                    continue;
                default:
                    return false;
            }
            c = (unsigned char)d;
        }
        if (out != 0 && cap > 0) {
            if (len < cap - 1) {
                out[len++] = (char)c;
            } else if (usable != 0) {
                *usable = false;
            }
        }
    }
    return false;
}

static bool JpSkipValue(cal_jp_t* j) {
    JpWs(j);
    if (j->p >= j->end) {
        return false;
    }
    char c = *j->p;
    if (c == '"') {
        return JpString(j, 0, 0, 0);
    }
    if (c == '{') {
        ++j->p;
        if (JpEat(j, '}')) {
            return true;
        }
        for (;;) {
            if (!JpString(j, 0, 0, 0) || !JpEat(j, ':') || !JpSkipValue(j)) {
                return false;
            }
            if (JpEat(j, ',')) {
                continue;
            }
            return JpEat(j, '}');
        }
    }
    if (c == '[') {
        ++j->p;
        if (JpEat(j, ']')) {
            return true;
        }
        for (;;) {
            if (!JpSkipValue(j)) {
                return false;
            }
            if (JpEat(j, ',')) {
                continue;
            }
            return JpEat(j, ']');
        }
    }
    if (c == 't') {
        return JpLiteral(j, "true");
    }
    if (c == 'f') {
        return JpLiteral(j, "false");
    }
    if (c == 'n') {
        return JpLiteral(j, "null");
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        ++j->p;
        while (j->p < j->end) {
            char d = *j->p;
            if ((d >= '0' && d <= '9') || d == '.' || d == 'e' || d == 'E' || d == '+' ||
                d == '-') {
                ++j->p;
            } else {
                break;
            }
        }
        return true;
    }
    return false;
}

static bool JpInt(cal_jp_t* j, int32_t* out) {
    JpWs(j);
    bool neg = false;
    if (j->p < j->end && *j->p == '-') {
        neg = true;
        ++j->p;
    }
    if (j->p >= j->end || *j->p < '0' || *j->p > '9') {
        return false;
    }
    int64_t v = 0;
    while (j->p < j->end && *j->p >= '0' && *j->p <= '9') {
        if (v > 2147483647LL / 10) {
            return false;
        }
        v = v * 10 + (*j->p - '0');
        ++j->p;
    }
    if (neg) {
        v = -v;
    }
    if (v > 2147483647LL || v < -2147483647LL - 1) {
        return false;
    }
    *out = (int32_t)v;
    return true;
}

static bool JpBool(cal_jp_t* j, bool* out) {
    JpWs(j);
    if (j->p < j->end && *j->p == 't') {
        if (!JpLiteral(j, "true")) {
            return false;
        }
        *out = true;
        return true;
    }
    if (j->p < j->end && *j->p == 'f') {
        if (!JpLiteral(j, "false")) {
            return false;
        }
        *out = false;
        return true;
    }
    return false;
}

void cal_parse_dir_list(const char* json, cal_dir_list_t* out) {
    if (out == 0) {
        return;
    }
    out->count = 0;
    out->truncated = false;
    out->skipped = false;
    out->malformed = false;
    if (json == 0) {
        out->malformed = true;
        return;
    }
    cal_jp_t j;
    j.p = json;
    j.end = json + CalStrLen(json);
    JpWs(&j);
    if (!JpEat(&j, '[')) {
        out->malformed = true;
        return;
    }
    JpWs(&j);
    if (JpEat(&j, ']')) {
        JpWs(&j);
        out->malformed = j.p != j.end;
        return;
    }
    for (;;) {
        JpWs(&j);
        if (!JpEat(&j, '{')) {
            out->malformed = true;
            return;
        }
        char name[CAL_DIR_NAME_MAX + 1];
        name[0] = '\0';
        bool has_name = false;
        bool name_usable = true;
        bool is_dir = false;
        bool entry_unusable = false;
        bool closed = false;
        for (;;) {
            JpWs(&j);
            if (j.p < j.end && *j.p == '}') {
                ++j.p;
                closed = true;
                break;
            }
            char key[20];
            bool key_usable = false;
            if (!JpString(&j, key, (int32_t)sizeof(key), &key_usable) || !JpEat(&j, ':')) {
                out->malformed = true;
                return;
            }
            JpWs(&j);
            if (key_usable && CalStrEq(key, "name")) {
                if (j.p < j.end && *j.p == '"') {
                    bool usable = false;
                    if (!JpString(&j, name, (int32_t)sizeof(name), &usable)) {
                        out->malformed = true;
                        return;
                    }
                    has_name = true;
                    name_usable = usable && key_usable;
                } else {
                    if (!JpSkipValue(&j)) {
                        out->malformed = true;
                        return;
                    }
                    entry_unusable = true;
                }
            } else if (key_usable && CalStrEq(key, "type")) {
                if (j.p < j.end && *j.p == '"') {
                    char type[8];
                    bool usable = false;
                    if (!JpString(&j, type, (int32_t)sizeof(type), &usable)) {
                        out->malformed = true;
                        return;
                    }
                    if (!usable) {
                        entry_unusable = true;
                    } else if (CalStrEq(type, "dir")) {
                        is_dir = true;
                    } else if (CalStrEq(type, "file")) {
                        is_dir = false;
                    } else {
                        entry_unusable = true;
                    }
                } else {
                    if (!JpSkipValue(&j)) {
                        out->malformed = true;
                        return;
                    }
                    entry_unusable = true;
                }
            } else if (key_usable && CalStrEq(key, "dir")) {
                if (j.p < j.end && (*j.p == 't' || *j.p == 'f')) {
                    if (!JpBool(&j, &is_dir)) {
                        out->malformed = true;
                        return;
                    }
                } else if (!JpSkipValue(&j)) {
                    out->malformed = true;
                    return;
                }
            } else if (!JpSkipValue(&j)) {
                out->malformed = true;
                return;
            }
            if (JpEat(&j, ',')) {
                continue;
            }
            if (JpEat(&j, '}')) {
                closed = true;
                break;
            }
            out->malformed = true;
            return;
        }
        if (!closed) {
            out->malformed = true;
            return;
        }
        if (has_name && name_usable && !entry_unusable) {
            if (out->count < CAL_DIR_MAX) {
                cal_dir_entry_t* e = &out->entries[out->count++];
                int32_t at = 0;
                while (name[at] != '\0' && at < CAL_DIR_NAME_MAX) {
                    e->name[at] = name[at];
                    ++at;
                }
                e->name[at] = '\0';
                e->is_dir = is_dir;
            } else {
                out->truncated = true;
            }
        } else {
            out->skipped = true;
            if (has_name && !name_usable) {
                /* An oversized/escaped name is skipped, not treated as empty. */
            }
        }
        JpWs(&j);
        if (JpEat(&j, ',')) {
            continue;
        }
        if (JpEat(&j, ']')) {
            JpWs(&j);
            if (j.p != j.end) {
                out->malformed = true;
            }
            return;
        }
        out->malformed = true;
        return;
    }
}

bool cal_sidecar_date(const char* json, cal_date_t* out) {
    if (json == 0 || out == 0) {
        return false;
    }
    cal_jp_t j;
    j.p = json;
    j.end = json + CalStrLen(json);
    if (j.end - j.p >= 3 && (unsigned char)j.p[0] == 0xEFu &&
        (unsigned char)j.p[1] == 0xBBu && (unsigned char)j.p[2] == 0xBFu) {
        j.p += 3;
    }
    JpWs(&j);
    if (!JpEat(&j, '{')) {
        return false;
    }
    JpWs(&j);
    bool have_version = false;
    int32_t version = 1;
    bool have_date = false;
    cal_date_t date = {0, 0, 0};
    if (JpEat(&j, '}')) {
        return false;
    }
    for (;;) {
        char key[20];
        bool key_usable = false;
        if (!JpString(&j, key, (int32_t)sizeof(key), &key_usable) || !JpEat(&j, ':')) {
            return false;
        }
        JpWs(&j);
        if (key_usable && CalStrEq(key, "version")) {
            int32_t v = 0;
            if (!JpInt(&j, &v)) {
                return false;
            }
            have_version = true;
            version = v;
        } else if (key_usable && CalStrEq(key, "date")) {
            if (j.p < j.end && *j.p == '"') {
                char text[16];
                bool usable = false;
                if (!JpString(&j, text, (int32_t)sizeof(text), &usable)) {
                    return false;
                }
                have_date = usable && cal_parse_iso_date(text, &date);
            } else {
                if (!JpSkipValue(&j)) {
                    return false;
                }
                have_date = false;
            }
        } else if (!JpSkipValue(&j)) {
            return false;
        }
        if (JpEat(&j, ',')) {
            continue;
        }
        if (JpEat(&j, '}')) {
            break;
        }
        return false;
    }
    JpWs(&j);
    if (j.p != j.end) {
        return false;
    }
    if ((have_version && version != 1) || !have_date) {
        return false;
    }
    *out = date;
    return true;
}
