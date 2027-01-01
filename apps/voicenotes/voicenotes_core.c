/* Bounded pure helpers for Voice Notes: names, listing JSON, sidecars. */

#include "voicenotes_core.h"

#include <string.h>

/* ------------------------------------------------------------- builder */

typedef struct {
    char* buf;
    size_t cap;
    size_t len;
    bool ok;
} vsb_t;

static void sb_init(vsb_t* sb, char* buf, size_t cap) {
    sb->buf = buf;
    sb->cap = cap;
    sb->len = 0;
    sb->ok = (cap > 0);
    if (cap > 0) {
        buf[0] = '\0';
    }
}

static void sb_char(vsb_t* sb, char c) {
    if (!sb->ok) {
        return;
    }
    if (sb->len + 1 >= sb->cap) {
        sb->ok = false;
        return;
    }
    sb->buf[sb->len++] = c;
    sb->buf[sb->len] = '\0';
}

static void sb_str(vsb_t* sb, const char* text) {
    if (text == NULL) {
        return;
    }
    while (*text != '\0') {
        sb_char(sb, *text++);
    }
}

static void sb_uint(vsb_t* sb, uint32_t value) {
    char digits[10];
    int count = 0;
    do {
        digits[count++] = (char)('0' + (value % 10u));
        value /= 10u;
    } while (value != 0 && count < (int)sizeof(digits));
    while (count > 0) {
        sb_char(sb, digits[--count]);
    }
}

static void sb_pad2(vsb_t* sb, int32_t value) {
    if (value < 0) {
        value = 0;
    }
    if (value > 99) {
        value %= 100;
    }
    sb_char(sb, (char)('0' + value / 10));
    sb_char(sb, (char)('0' + value % 10));
}

static void sb_pad4(vsb_t* sb, int32_t value) {
    if (value < 0) {
        value = 0;
    }
    if (value > 9999) {
        value %= 10000;
    }
    sb_char(sb, (char)('0' + (value / 1000) % 10));
    sb_char(sb, (char)('0' + (value / 100) % 10));
    sb_char(sb, (char)('0' + (value / 10) % 10));
    sb_char(sb, (char)('0' + value % 10));
}

/* ------------------------------------------------------------- strings */

void voicenotes_copy_utf8(char* out, size_t cap, const char* in) {
    if (cap == 0) {
        return;
    }
    if (in == NULL) {
        in = "";
    }
    size_t full = strlen(in);
    size_t n = full;
    if (n >= cap) {
        n = cap - 1;
        while (n > 0 && (((unsigned char)in[n]) & 0xC0u) == 0x80u) {
            --n;
        }
    }
    if (n > 0) {
        memcpy(out, in, n);
    }
    out[n] = '\0';
}

void voicenotes_copy_line(char* out, size_t cap, const char* in) {
    if (cap == 0) {
        return;
    }
    if (in == NULL) {
        in = "";
    }
    size_t full = strlen(in);
    size_t n = full;
    if (n >= cap) {
        n = cap - 1;
        while (n > 0 && (((unsigned char)in[n]) & 0xC0u) == 0x80u) {
            --n;
        }
    }
    for (size_t i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)in[i];
        if (c < 0x20u || c == 0x7Fu) {
            c = ' ';
        }
        out[i] = (char)c;
    }
    out[n] = '\0';
}

static bool ends_with(const char* text, const char* suffix) {
    size_t text_len = strlen(text);
    size_t suffix_len = strlen(suffix);
    if (suffix_len > text_len) {
        return false;
    }
    return strcmp(text + text_len - suffix_len, suffix) == 0;
}

static bool starts_with(const char* text, const char* prefix) {
    return strncmp(text, prefix, strlen(prefix)) == 0;
}

static bool all_digits(const char* text, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        if (text[i] < '0' || text[i] > '9') {
            return false;
        }
    }
    return true;
}

static int32_t digits_value(const char* text, size_t count) {
    int32_t value = 0;
    for (size_t i = 0; i < count; ++i) {
        value = value * 10 + (text[i] - '0');
    }
    return value;
}

/* -------------------------------------------------------------- dates */

static bool leap_year(int32_t year) {
    return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
}

static int32_t days_in_month(int32_t year, int32_t month) {
    static const int32_t days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12) {
        return 0;
    }
    if (month == 2 && leap_year(year)) {
        return 29;
    }
    return days[month - 1];
}

static bool date_parts_valid(int32_t year, int32_t month, int32_t day) {
    if (year < 1970 || year > 2099 || month < 1 || month > 12 || day < 1) {
        return false;
    }
    return day <= days_in_month(year, month);
}

bool voicenotes_datetime_valid(const voicenotes_datetime_t* dt) {
    if (dt == NULL) {
        return false;
    }
    return date_parts_valid(dt->year, dt->month, dt->day) && dt->hour >= 0 &&
           dt->hour <= 23 && dt->minute >= 0 && dt->minute <= 59 && dt->second >= 0 &&
           dt->second <= 59;
}

bool voicenotes_date_valid(const char* date) {
    if (date == NULL || strlen(date) != 10 || date[4] != '-' || date[7] != '-') {
        return false;
    }
    if (!all_digits(date, 4) || !all_digits(date + 5, 2) || !all_digits(date + 8, 2)) {
        return false;
    }
    return date_parts_valid(digits_value(date, 4), digits_value(date + 5, 2),
                            digits_value(date + 8, 2));
}

void voicenotes_format_name(const voicenotes_datetime_t* dt, int suffix, char* out,
                            size_t cap) {
    vsb_t sb;
    sb_init(&sb, out, cap);
    if (dt == NULL || !voicenotes_datetime_valid(dt) || suffix < 0 || suffix > 99) {
        return;
    }
    sb_pad4(&sb, dt->year);
    sb_pad2(&sb, dt->month);
    sb_pad2(&sb, dt->day);
    sb_char(&sb, '-');
    sb_pad2(&sb, dt->hour);
    sb_pad2(&sb, dt->minute);
    sb_pad2(&sb, dt->second);
    if (suffix > 0) {
        sb_char(&sb, '-');
        sb_uint(&sb, (uint32_t)suffix);
    }
    sb_str(&sb, ".wav");
}

void voicenotes_format_fallback_name(int index, char* out, size_t cap) {
    vsb_t sb;
    sb_init(&sb, out, cap);
    if (index < 1 || index > 9999) {
        return;
    }
    sb_str(&sb, "untimed-");
    sb_pad4(&sb, index);
    sb_str(&sb, ".wav");
}

bool voicenotes_parse_name(const char* name, voicenotes_datetime_t* dt, bool* has_time,
                           int* suffix) {
    voicenotes_datetime_t parsed;
    memset(&parsed, 0, sizeof(parsed));
    if (has_time != NULL) {
        *has_time = false;
    }
    if (suffix != NULL) {
        *suffix = 0;
    }
    if (dt != NULL) {
        memset(dt, 0, sizeof(*dt));
    }
    if (name == NULL) {
        return false;
    }
    size_t len = strlen(name);
    if (len < 5 || !ends_with(name, ".wav")) {
        return false;
    }
    if (len >= 19 && name[8] == '-' && all_digits(name, 8) && all_digits(name + 9, 6)) {
        parsed.year = digits_value(name, 4);
        parsed.month = digits_value(name + 4, 2);
        parsed.day = digits_value(name + 6, 2);
        parsed.hour = digits_value(name + 9, 2);
        parsed.minute = digits_value(name + 11, 2);
        parsed.second = digits_value(name + 13, 2);
        if (!voicenotes_datetime_valid(&parsed)) {
            return false;
        }
        int tail = 0;
        if (name[15] == '.') {
            if (len != 19 || strcmp(name + 16, "wav") != 0) {
                return false;
            }
        } else if (name[15] == '-') {
            size_t pos = 16;
            int32_t value = 0;
            int digits = 0;
            while (pos < len && name[pos] >= '0' && name[pos] <= '9') {
                if (digits >= 2) {
                    return false;
                }
                value = value * 10 + (name[pos] - '0');
                ++digits;
                ++pos;
            }
            if (digits == 0 || value < 1 || value > 99 || pos + 4 != len ||
                name[pos] != '.' || strcmp(name + pos + 1, "wav") != 0) {
                return false;
            }
            tail = value;
        } else {
            return false;
        }
        if (dt != NULL) {
            *dt = parsed;
        }
        if (has_time != NULL) {
            *has_time = true;
        }
        if (suffix != NULL) {
            *suffix = tail;
        }
        return true;
    }
    if (starts_with(name, "untimed-")) {
        size_t pos = 8;
        int32_t value = 0;
        int digits = 0;
        while (pos < len && name[pos] >= '0' && name[pos] <= '9') {
            if (digits >= 4) {
                return false;
            }
            value = value * 10 + (name[pos] - '0');
            ++digits;
            ++pos;
        }
        if (digits == 0 || value < 1 || value > 9999 || pos + 4 != len ||
            name[pos] != '.' || strcmp(name + pos + 1, "wav") != 0) {
            return false;
        }
        if (suffix != NULL) {
            *suffix = value;
        }
        return true;
    }
    return false;
}

/* -------------------------------------------------------------- paths */

bool voicenotes_public_path_ok(const char* path) {
    if (path == NULL || !starts_with(path, "user/")) {
        return false;
    }
    size_t len = strlen(path);
    if (len < 6 || len >= VOICENOTES_PATH_MAX) {
        return false;
    }
    const char* p = path + 5;
    while (*p != '\0') {
        const char* start = p;
        while (*p != '\0' && *p != '/') {
            unsigned char c = (unsigned char)*p;
            if (c < 0x20u || c == 0x7Fu || c == '\\' || c == ':') {
                return false;
            }
            ++p;
        }
        size_t seg_len = (size_t)(p - start);
        if (seg_len == 0) {
            return false;
        }
        if (seg_len == 1 && start[0] == '.') {
            return false;
        }
        if (seg_len == 2 && start[0] == '.' && start[1] == '.') {
            return false;
        }
        if (*p == '/') {
            ++p;
            if (*p == '\0') {
                return false;
            }
        }
    }
    return true;
}

bool voicenotes_user_relative_path(const char* path, char* out, size_t cap) {
    if (cap == 0 || !voicenotes_public_path_ok(path)) {
        return false;
    }
    const char* rel = path + 5;
    if (rel[0] == '\0') {
        return false;
    }
    size_t need = strlen(rel) + 1;
    if (need > cap) {
        return false;
    }
    memcpy(out, rel, need);
    return true;
}

bool voicenotes_path_is_note(const char* path) {
    if (!voicenotes_public_path_ok(path)) {
        return false;
    }
    if (strncmp(path, "user/voicenotes/", 16) != 0) {
        return false;
    }
    const char* name = path + 16;
    if (name[0] == '\0' || name[0] == '.') {
        return false;
    }
    size_t len = strlen(name);
    if (len < 5 || len > VOICENOTES_NAME_MAX || !ends_with(name, ".wav")) {
        return false;
    }
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)name[i];
        if (c < 0x20u || c == 0x7Fu || c == '/' || c == '\\' || c == ':') {
            return false;
        }
    }
    return true;
}

static bool note_stem_path(const char* wav_path, char* out, size_t cap, const char* head,
                           const char* tail) {
    if (!voicenotes_path_is_note(wav_path)) {
        return false;
    }
    const char* name = wav_path + 16;
    size_t base_len = strlen(name) - 4; /* without ".wav" */
    vsb_t sb;
    sb_init(&sb, out, cap);
    sb_str(&sb, "user/voicenotes/");
    sb_str(&sb, head);
    size_t i;
    for (i = 0; i < base_len; ++i) {
        sb_char(&sb, name[i]);
    }
    sb_str(&sb, tail);
    return sb.ok;
}

bool voicenotes_wav_to_sidecar_path(const char* wav_path, char* out, size_t cap) {
    return note_stem_path(wav_path, out, cap, "", ".json");
}

bool voicenotes_sidecar_temp_path(const char* wav_path, char* out, size_t cap) {
    return note_stem_path(wav_path, out, cap, ".", ".json.tmp");
}

bool voicenotes_part_path(const char* wav_path, char* out, size_t cap) {
    if (!voicenotes_path_is_note(wav_path)) {
        return false;
    }
    const char* name = wav_path + 16;
    vsb_t sb;
    sb_init(&sb, out, cap);
    sb_str(&sb, "user/voicenotes/.");
    sb_str(&sb, name);
    sb_str(&sb, ".part");
    return sb.ok;
}

/* ----------------------------------------------------------- formatting */

void voicenotes_format_duration(uint32_t ms, char* out, size_t cap) {
    vsb_t sb;
    sb_init(&sb, out, cap);
    uint32_t total = ms / 1000u;
    uint32_t hours = total / 3600u;
    uint32_t minutes = (total / 60u) % 60u;
    uint32_t seconds = total % 60u;
    if (hours > 0) {
        sb_uint(&sb, hours);
        sb_char(&sb, ':');
        sb_pad2(&sb, (int32_t)minutes);
    } else {
        sb_uint(&sb, minutes);
    }
    sb_char(&sb, ':');
    sb_pad2(&sb, (int32_t)seconds);
}

void voicenotes_format_elapsed(uint32_t elapsed_ms, uint32_t max_ms, char* out,
                               size_t cap) {
    char first[24];
    char second[24];
    voicenotes_format_duration(elapsed_ms, first, sizeof(first));
    voicenotes_format_duration(max_ms != 0 ? max_ms : VOICENOTES_MAX_MS, second,
                               sizeof(second));
    vsb_t sb;
    sb_init(&sb, out, cap);
    sb_str(&sb, first);
    sb_str(&sb, " / ");
    sb_str(&sb, second);
}

void voicenotes_format_level(uint32_t level, char* out, size_t cap) {
    if (level > 32768u) {
        level = 32768u;
    }
    uint32_t percent = (level * 100u + 16384u) / 32768u;
    if (percent > 100u) {
        percent = 100u;
    }
    uint32_t blocks = (percent * 20u + 50u) / 100u;
    if (blocks > 20u) {
        blocks = 20u;
    }
    vsb_t sb;
    sb_init(&sb, out, cap);
    sb_str(&sb, "Level [");
    for (uint32_t i = 0; i < 20u; ++i) {
        sb_char(&sb, i < blocks ? '#' : '-');
    }
    sb_str(&sb, "] ");
    sb_uint(&sb, percent);
    sb_char(&sb, '%');
}

void voicenotes_format_row(const voicenotes_entry_t* entry, bool selected, char* out,
                           size_t cap) {
    if (cap == 0) {
        return;
    }
    const char* date = "date unknown";
    if (entry != NULL && entry->has_date && entry->date_text[0] != '\0') {
        date = entry->date_text;
    }
    const char* title = "Voice note";
    if (entry != NULL && entry->title[0] != '\0') {
        title = entry->title;
    }
    char duration[24];
    if (entry != NULL && entry->has_duration) {
        voicenotes_format_duration(entry->duration_ms, duration, sizeof(duration));
    } else {
        vsb_t dsb;
        sb_init(&dsb, duration, sizeof(duration));
        sb_str(&dsb, "duration unknown");
    }
    const char* prefix = selected ? "> " : "";
    size_t fixed = 0;
    fixed += selected ? 2u : 0u;
    fixed += strlen(date) + 2u;
    fixed += 2u;
    fixed += strlen(duration);
    if (cap <= fixed + 6u) {
        voicenotes_copy_utf8(out, cap, date);
        return;
    }
    size_t avail = cap - 1u - fixed;
    char title_buf[VOICENOTES_TITLE_MAX + 1];
    size_t title_cap = sizeof(title_buf);
    if (title_cap > avail + 1u) {
        title_cap = avail + 1u;
    }
    voicenotes_copy_utf8(title_buf, title_cap, title);
    vsb_t sb;
    sb_init(&sb, out, cap);
    sb_str(&sb, prefix);
    sb_str(&sb, date);
    sb_str(&sb, "  ");
    sb_str(&sb, title_buf);
    sb_str(&sb, "  ");
    sb_str(&sb, duration);
}

/* ----------------------------------------------------------- JSON text */

typedef struct {
    const char* s;
    size_t len;
    size_t pos;
} jp_t;

static void jp_ws(jp_t* p) {
    while (p->pos < p->len) {
        char c = p->s[p->pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            ++p->pos;
        } else {
            break;
        }
    }
}

static bool jp_eat(jp_t* p, char c) {
    jp_ws(p);
    if (p->pos < p->len && p->s[p->pos] == c) {
        ++p->pos;
        return true;
    }
    return false;
}

static int hex_value(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static void jp_put_byte(char* out, size_t cap, size_t* len, bool* overflow,
                        unsigned char c) {
    if (out == NULL || cap == 0) {
        return;
    }
    if (*len + 1 >= cap) {
        if (overflow != NULL) {
            *overflow = true;
        }
        return;
    }
    out[(*len)++] = (char)c;
}

static void jp_put_utf8(char* out, size_t cap, size_t* len, bool* overflow, uint32_t cp) {
    if (cp < 0x80u) {
        jp_put_byte(out, cap, len, overflow, (unsigned char)cp);
    } else if (cp < 0x800u) {
        jp_put_byte(out, cap, len, overflow, (unsigned char)(0xC0u | (cp >> 6)));
        jp_put_byte(out, cap, len, overflow, (unsigned char)(0x80u | (cp & 0x3Fu)));
    } else if (cp < 0x10000u) {
        jp_put_byte(out, cap, len, overflow, (unsigned char)(0xE0u | (cp >> 12)));
        jp_put_byte(out, cap, len, overflow, (unsigned char)(0x80u | ((cp >> 6) & 0x3Fu)));
        jp_put_byte(out, cap, len, overflow, (unsigned char)(0x80u | (cp & 0x3Fu)));
    } else {
        jp_put_byte(out, cap, len, overflow, (unsigned char)(0xF0u | (cp >> 18)));
        jp_put_byte(out, cap, len, overflow, (unsigned char)(0x80u | ((cp >> 12) & 0x3Fu)));
        jp_put_byte(out, cap, len, overflow, (unsigned char)(0x80u | ((cp >> 6) & 0x3Fu)));
        jp_put_byte(out, cap, len, overflow, (unsigned char)(0x80u | (cp & 0x3Fu)));
    }
}

/* Parses one JSON string at p->pos. out may be NULL to skip. */
static bool jp_string(jp_t* p, char* out, size_t cap, bool* overflow) {
    if (overflow != NULL) {
        *overflow = false;
    }
    jp_ws(p);
    if (p->pos >= p->len || p->s[p->pos] != '"') {
        return false;
    }
    ++p->pos;
    size_t used = 0;
    while (p->pos < p->len) {
        unsigned char c = (unsigned char)p->s[p->pos++];
        if (c == '"') {
            if (out != NULL && cap > 0) {
                out[used < cap ? used : cap - 1] = '\0';
            }
            return true;
        }
        if (c < 0x20u) {
            return false;
        }
        if (c != '\\') {
            jp_put_byte(out, cap, &used, overflow, c);
            continue;
        }
        if (p->pos >= p->len) {
            return false;
        }
        char e = p->s[p->pos++];
        switch (e) {
            case '"':
            case '\\':
            case '/':
                jp_put_byte(out, cap, &used, overflow, (unsigned char)e);
                break;
            case 'b':
                jp_put_byte(out, cap, &used, overflow, '\b');
                break;
            case 'f':
                jp_put_byte(out, cap, &used, overflow, '\f');
                break;
            case 'n':
                jp_put_byte(out, cap, &used, overflow, '\n');
                break;
            case 'r':
                jp_put_byte(out, cap, &used, overflow, '\r');
                break;
            case 't':
                jp_put_byte(out, cap, &used, overflow, '\t');
                break;
            case 'u': {
                if (p->pos + 4 > p->len) {
                    return false;
                }
                uint32_t cp = 0;
                for (int i = 0; i < 4; ++i) {
                    int h = hex_value(p->s[p->pos + (size_t)i]);
                    if (h < 0) {
                        return false;
                    }
                    cp = (cp << 4) | (uint32_t)h;
                }
                p->pos += 4;
                if (cp >= 0xD800u && cp <= 0xDBFFu) {
                    if (p->pos + 6 > p->len || p->s[p->pos] != '\\' ||
                        p->s[p->pos + 1] != 'u') {
                        return false;
                    }
                    uint32_t low = 0;
                    for (int i = 0; i < 4; ++i) {
                        int h = hex_value(p->s[p->pos + 2 + (size_t)i]);
                        if (h < 0) {
                            return false;
                        }
                        low = (low << 4) | (uint32_t)h;
                    }
                    if (low < 0xDC00u || low > 0xDFFFu) {
                        return false;
                    }
                    p->pos += 6;
                    cp = 0x10000u + ((cp - 0xD800u) << 10) + (low - 0xDC00u);
                } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                    return false;
                }
                jp_put_utf8(out, cap, &used, overflow, cp);
                break;
            }
            default:
                return false;
        }
    }
    return false;
}

static bool jp_skip_value(jp_t* p, int depth);

static bool jp_skip_string(jp_t* p) {
    return jp_string(p, NULL, 0, NULL);
}

static bool jp_skip_object(jp_t* p, int depth) {
    if (depth > 8 || !jp_eat(p, '{')) {
        return false;
    }
    jp_ws(p);
    if (p->pos < p->len && p->s[p->pos] == '}') {
        ++p->pos;
        return true;
    }
    while (true) {
        if (!jp_skip_string(p) || !jp_eat(p, ':') || !jp_skip_value(p, depth + 1)) {
            return false;
        }
        jp_ws(p);
        if (p->pos >= p->len) {
            return false;
        }
        if (p->s[p->pos] == ',') {
            ++p->pos;
            continue;
        }
        if (p->s[p->pos] == '}') {
            ++p->pos;
            return true;
        }
        return false;
    }
}

static bool jp_skip_array(jp_t* p, int depth) {
    if (depth > 8 || !jp_eat(p, '[')) {
        return false;
    }
    jp_ws(p);
    if (p->pos < p->len && p->s[p->pos] == ']') {
        ++p->pos;
        return true;
    }
    while (true) {
        if (!jp_skip_value(p, depth + 1)) {
            return false;
        }
        jp_ws(p);
        if (p->pos >= p->len) {
            return false;
        }
        if (p->s[p->pos] == ',') {
            ++p->pos;
            continue;
        }
        if (p->s[p->pos] == ']') {
            ++p->pos;
            return true;
        }
        return false;
    }
}

static bool jp_skip_literal(jp_t* p, const char* text) {
    size_t n = strlen(text);
    if (p->pos + n > p->len || strncmp(p->s + p->pos, text, n) != 0) {
        return false;
    }
    p->pos += n;
    return true;
}

static bool jp_skip_value(jp_t* p, int depth) {
    jp_ws(p);
    if (p->pos >= p->len) {
        return false;
    }
    char c = p->s[p->pos];
    if (c == '"') {
        return jp_skip_string(p);
    }
    if (c == '{') {
        return jp_skip_object(p, depth);
    }
    if (c == '[') {
        return jp_skip_array(p, depth);
    }
    if (c == 't') {
        return jp_skip_literal(p, "true");
    }
    if (c == 'f') {
        return jp_skip_literal(p, "false");
    }
    if (c == 'n') {
        return jp_skip_literal(p, "null");
    }
    size_t start = p->pos;
    if (c == '-') {
        ++p->pos;
    }
    while (p->pos < p->len) {
        char d = p->s[p->pos];
        if ((d >= '0' && d <= '9') || d == '.' || d == 'e' || d == 'E' || d == '+' ||
            d == '-') {
            ++p->pos;
        } else {
            break;
        }
    }
    return p->pos > start;
}

static bool jp_bool(jp_t* p, bool* out) {
    jp_ws(p);
    if (p->pos < p->len && p->s[p->pos] == 't') {
        if (!jp_skip_literal(p, "true")) {
            return false;
        }
        *out = true;
        return true;
    }
    if (p->pos < p->len && p->s[p->pos] == 'f') {
        if (!jp_skip_literal(p, "false")) {
            return false;
        }
        *out = false;
        return true;
    }
    return false;
}

static bool jp_integer(jp_t* p, int64_t* out) {
    jp_ws(p);
    bool negative = false;
    if (p->pos < p->len && p->s[p->pos] == '-') {
        negative = true;
        ++p->pos;
    }
    uint64_t value = 0;
    int digits = 0;
    while (p->pos < p->len && p->s[p->pos] >= '0' && p->s[p->pos] <= '9') {
        value = value * 10u + (uint64_t)(p->s[p->pos] - '0');
        if (value > 9000000000000000000ull) {
            return false;
        }
        ++digits;
        ++p->pos;
    }
    if (digits == 0) {
        return false;
    }
    *out = negative ? -(int64_t)value : (int64_t)value;
    return true;
}

/* ------------------------------------------------------- directory list */

typedef struct {
    char name[VOICENOTES_NAME_MAX + 1];
    char type[8];
    bool has_name;
    bool name_overflow;
    bool has_type;
    bool type_overflow;
    bool has_dir;
    bool dir_flag;
} dir_obj_t;

static bool parse_dir_object(jp_t* p, dir_obj_t* obj) {
    memset(obj, 0, sizeof(*obj));
    if (!jp_eat(p, '{')) {
        return false;
    }
    jp_ws(p);
    if (p->pos < p->len && p->s[p->pos] == '}') {
        ++p->pos;
        return true;
    }
    while (true) {
        char key[16];
        bool key_overflow = false;
        if (!jp_string(p, key, sizeof(key), &key_overflow) || !jp_eat(p, ':')) {
            return false;
        }
        if (!key_overflow && strcmp(key, "name") == 0) {
            bool overflow = false;
            if (!jp_string(p, obj->name, sizeof(obj->name), &overflow)) {
                return false;
            }
            obj->has_name = true;
            obj->name_overflow = overflow;
        } else if (!key_overflow && strcmp(key, "type") == 0) {
            bool overflow = false;
            if (!jp_string(p, obj->type, sizeof(obj->type), &overflow)) {
                return false;
            }
            obj->has_type = true;
            obj->type_overflow = overflow;
        } else if (!key_overflow && strcmp(key, "dir") == 0) {
            bool value = false;
            if (!jp_bool(p, &value)) {
                return false;
            }
            obj->has_dir = true;
            obj->dir_flag = value;
        } else if (!key_overflow && strcmp(key, "size") == 0) {
            int64_t size = 0;
            if (!jp_integer(p, &size)) {
                return false;
            }
        } else if (!jp_skip_value(p, 1)) {
            return false;
        }
        jp_ws(p);
        if (p->pos >= p->len) {
            return false;
        }
        if (p->s[p->pos] == ',') {
            ++p->pos;
            continue;
        }
        if (p->s[p->pos] == '}') {
            ++p->pos;
            return true;
        }
        return false;
    }
}

bool voicenotes_list_has_name(const char* json, const char* name) {
    if (json == NULL || name == NULL) {
        return false;
    }
    jp_t p = {json, strlen(json), 0};
    jp_ws(&p);
    if (!jp_eat(&p, '[')) {
        return false;
    }
    jp_ws(&p);
    if (p.pos < p.len && p.s[p.pos] == ']') {
        return false;
    }
    while (p.pos < p.len) {
        dir_obj_t obj;
        if (!parse_dir_object(&p, &obj)) {
            return false;
        }
        if (obj.has_name && !obj.name_overflow && strcmp(obj.name, name) == 0) {
            return true;
        }
        jp_ws(&p);
        if (p.pos >= p.len) {
            return false;
        }
        if (p.s[p.pos] == ',') {
            ++p.pos;
            continue;
        }
        if (p.s[p.pos] == ']') {
            ++p.pos;
            break;
        }
        return false;
    }
    return false;
}

static bool name_ok(const char* name, size_t len) {
    if (len < 5 || len > VOICENOTES_NAME_MAX || name[0] == '.') {
        return false;
    }
    if (strcmp(name + len - 4, ".wav") != 0) {
        return false;
    }
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)name[i];
        if (c < 0x20u || c == 0x7Fu || c == '/' || c == '\\' || c == ':') {
            return false;
        }
    }
    return true;
}

voicenotes_list_parse_t voicenotes_parse_dir_list(const char* json,
                                                  voicenotes_entry_t* out, int max) {
    voicenotes_list_parse_t result;
    result.count = 0;
    result.skipped = false;
    result.valid = false;
    if (json == NULL || out == NULL || max < 1) {
        return result;
    }
    jp_t p = {json, strlen(json), 0};
    jp_ws(&p);
    if (!jp_eat(&p, '[')) {
        return result;
    }
    jp_ws(&p);
    if (p.pos < p.len && p.s[p.pos] == ']') {
        ++p.pos;
        result.valid = true;
        return result;
    }
    while (p.pos < p.len) {
        dir_obj_t obj;
        if (!parse_dir_object(&p, &obj)) {
            result.valid = false;
            return result;
        }
        bool is_dir = false;
        if (obj.has_type) {
            if (obj.type_overflow) {
                is_dir = true;
            } else if (strcmp(obj.type, "dir") == 0) {
                is_dir = true;
            } else if (strcmp(obj.type, "file") == 0) {
                is_dir = false;
            } else {
                is_dir = true;
            }
        } else if (obj.has_dir) {
            is_dir = obj.dir_flag;
        }
        if (!is_dir) {
            size_t name_len = obj.has_name ? strlen(obj.name) : 0;
            if (!obj.has_name || obj.name_overflow) {
                result.skipped = true;
            } else if (name_ok(obj.name, name_len)) {
                if (result.count < max) {
                    voicenotes_entry_t* e = &out[result.count];
                    memset(e, 0, sizeof(*e));
                    memcpy(e->name, obj.name, name_len + 1);
                    vsb_t sb;
                    sb_init(&sb, e->path, sizeof(e->path));
                    sb_str(&sb, "user/voicenotes/");
                    sb_str(&sb, obj.name);
                    voicenotes_copy_line(e->title, sizeof(e->title), obj.name);
                    size_t title_len = strlen(e->title);
                    if (title_len > 4) {
                        e->title[title_len - 4] = '\0';
                    }
                    voicenotes_datetime_t dt;
                    bool has_time = false;
                    int suffix = 0;
                    if (voicenotes_parse_name(obj.name, &dt, &has_time, &suffix)) {
                        e->sort_suffix = suffix;
                        if (has_time) {
                            e->has_name_time = true;
                            e->sort_key = (((((int64_t)dt.year * 100 + dt.month) * 100 +
                                             dt.day) *
                                                100 +
                                            dt.hour) *
                                               100 +
                                           dt.minute) *
                                              100 +
                                          dt.second;
                            vsb_t dsb;
                            sb_init(&dsb, e->date_text, sizeof(e->date_text));
                            sb_pad4(&dsb, dt.year);
                            sb_char(&dsb, '-');
                            sb_pad2(&dsb, dt.month);
                            sb_char(&dsb, '-');
                            sb_pad2(&dsb, dt.day);
                            sb_char(&dsb, ' ');
                            sb_pad2(&dsb, dt.hour);
                            sb_char(&dsb, ':');
                            sb_pad2(&dsb, dt.minute);
                            e->has_date = true;
                        }
                    }
                    if (!sb.ok) {
                        memset(e, 0, sizeof(*e));
                        result.skipped = true;
                    } else {
                        ++result.count;
                    }
                } else {
                    result.skipped = true;
                }
            }
        }
        jp_ws(&p);
        if (p.pos >= p.len) {
            result.valid = false;
            return result;
        }
        if (p.s[p.pos] == ',') {
            ++p.pos;
            continue;
        }
        if (p.s[p.pos] == ']') {
            ++p.pos;
            result.valid = true;
            jp_ws(&p);
            if (p.pos != p.len) {
                result.valid = false;
            }
            return result;
        }
        result.valid = false;
        return result;
    }
    return result;
}

static int entry_cmp(const voicenotes_entry_t* a, const voicenotes_entry_t* b) {
    if (a->sort_key != b->sort_key) {
        return a->sort_key > b->sort_key ? 1 : -1;
    }
    if (a->sort_suffix != b->sort_suffix) {
        return a->sort_suffix > b->sort_suffix ? 1 : -1;
    }
    int c = strcmp(a->name, b->name);
    if (c > 0) {
        return 1;
    }
    if (c < 0) {
        return -1;
    }
    return 0;
}

void voicenotes_sort_entries(voicenotes_entry_t* entries, int count) {
    if (entries == NULL || count < 2) {
        return;
    }
    for (int i = 1; i < count; ++i) {
        voicenotes_entry_t key = entries[i];
        int j = i;
        while (j > 0 && entry_cmp(&entries[j - 1], &key) < 0) {
            entries[j] = entries[j - 1];
            --j;
        }
        entries[j] = key;
    }
}

/* -------------------------------------------------------------- sidecar */

static void sa_str(vsb_t* sb, const char* text) {
    sb_char(sb, '"');
    while (*text != '\0') {
        unsigned char c = (unsigned char)*text++;
        if (c == '"' || c == '\\') {
            sb_char(sb, '\\');
            sb_char(sb, (char)c);
        } else if (c < 0x20u || c == 0x7Fu) {
            static const char hex[] = "0123456789abcdef";
            sb_str(sb, "\\u00");
            sb_char(sb, hex[(c >> 4) & 0xF]);
            sb_char(sb, hex[c & 0xF]);
        } else {
            sb_char(sb, (char)c);
        }
    }
    sb_char(sb, '"');
}

void voicenotes_sidecar_init(voicenotes_sidecar_t* sidecar) {
    if (sidecar == NULL) {
        return;
    }
    memset(sidecar, 0, sizeof(*sidecar));
    sidecar->version = 1;
    sidecar->chapter = -1;
}

bool voicenotes_sidecar_json(const voicenotes_sidecar_t* sidecar, char* out, size_t cap) {
    if (sidecar == NULL || out == NULL || cap == 0) {
        return false;
    }
    vsb_t sb;
    sb_init(&sb, out, cap);
    sb_str(&sb, "{\"version\":");
    sb_uint(&sb, sidecar->version > 0 ? (uint32_t)sidecar->version : 1u);
    if (sidecar->has_title && sidecar->title[0] != '\0') {
        sb_str(&sb, ",\"title\":");
        sa_str(&sb, sidecar->title);
    }
    if (sidecar->has_duration) {
        sb_str(&sb, ",\"duration_ms\":");
        sb_uint(&sb, sidecar->duration_ms);
    }
    if (sidecar->has_date && voicenotes_date_valid(sidecar->date)) {
        sb_str(&sb, ",\"date\":");
        sa_str(&sb, sidecar->date);
    }
    if (sidecar->note[0] != '\0') {
        sb_str(&sb, ",\"note\":");
        sa_str(&sb, sidecar->note);
    }
    if (sidecar->book_id[0] != '\0') {
        sb_str(&sb, ",\"book_id\":");
        sa_str(&sb, sidecar->book_id);
    }
    if (sidecar->has_chapter && sidecar->chapter >= 0) {
        sb_str(&sb, ",\"chapter\":");
        sb_uint(&sb, (uint32_t)sidecar->chapter);
    }
    if (sidecar->quote[0] != '\0') {
        sb_str(&sb, ",\"quote\":");
        sa_str(&sb, sidecar->quote);
    }
    sb_char(&sb, '}');
    return sb.ok;
}

static bool sidecar_field_string(jp_t* p, char* out, size_t cap) {
    bool overflow = false;
    if (!jp_string(p, out, cap, &overflow)) {
        return false;
    }
    return !overflow;
}

bool voicenotes_parse_sidecar(const char* json, size_t len, voicenotes_sidecar_t* out) {
    if (json == NULL || out == NULL) {
        return false;
    }
    voicenotes_sidecar_init(out);
    if (len >= 3 && (unsigned char)json[0] == 0xEFu && (unsigned char)json[1] == 0xBBu &&
        (unsigned char)json[2] == 0xBFu) {
        json += 3;
        len -= 3;
    }
    jp_t p = {json, len, 0};
    if (!jp_eat(&p, '{')) {
        return false;
    }
    jp_ws(&p);
    if (p.pos < p.len && p.s[p.pos] == '}') {
        ++p.pos;
        jp_ws(&p);
        return p.pos == p.len;
    }
    while (true) {
        char key[24];
        bool key_overflow = false;
        if (!jp_string(&p, key, sizeof(key), &key_overflow) || !jp_eat(&p, ':')) {
            return false;
        }
        if (!key_overflow && strcmp(key, "version") == 0) {
            int64_t value = 0;
            if (!jp_integer(&p, &value) || value != 1) {
                return false;
            }
            out->version = 1;
        } else if (!key_overflow && strcmp(key, "title") == 0) {
            if (!sidecar_field_string(&p, out->title, sizeof(out->title))) {
                return false;
            }
            out->has_title = true;
        } else if (!key_overflow && strcmp(key, "duration_ms") == 0) {
            int64_t value = 0;
            if (!jp_integer(&p, &value) || value < 0 ||
                (uint64_t)value > 0xFFFFFFFFull) {
                return false;
            }
            out->has_duration = true;
            out->duration_ms = (uint32_t)value;
        } else if (!key_overflow && strcmp(key, "date") == 0) {
            if (!sidecar_field_string(&p, out->date, sizeof(out->date))) {
                return false;
            }
            out->has_date = voicenotes_date_valid(out->date);
        } else if (!key_overflow && strcmp(key, "note") == 0) {
            if (!sidecar_field_string(&p, out->note, sizeof(out->note))) {
                return false;
            }
        } else if (!key_overflow && strcmp(key, "book_id") == 0) {
            if (!sidecar_field_string(&p, out->book_id, sizeof(out->book_id))) {
                return false;
            }
        } else if (!key_overflow && strcmp(key, "chapter") == 0) {
            int64_t value = 0;
            if (!jp_integer(&p, &value)) {
                return false;
            }
            if (value >= 0 && value <= 2147483647ll) {
                out->has_chapter = true;
                out->chapter = (int32_t)value;
            }
        } else if (!key_overflow && strcmp(key, "quote") == 0) {
            if (!sidecar_field_string(&p, out->quote, sizeof(out->quote))) {
                return false;
            }
        } else if (!jp_skip_value(&p, 1)) {
            return false;
        }
        jp_ws(&p);
        if (p.pos >= p.len) {
            return false;
        }
        if (p.s[p.pos] == ',') {
            ++p.pos;
            continue;
        }
        if (p.s[p.pos] == '}') {
            ++p.pos;
            jp_ws(&p);
            return p.pos == p.len;
        }
        return false;
    }
}

void voicenotes_apply_sidecar(voicenotes_entry_t* entry, const voicenotes_sidecar_t* sidecar) {
    if (entry == NULL || sidecar == NULL) {
        return;
    }
    if (sidecar->has_title && sidecar->title[0] != '\0') {
        voicenotes_copy_line(entry->title, sizeof(entry->title), sidecar->title);
    }
    if (sidecar->has_duration) {
        entry->has_duration = true;
        entry->duration_ms = sidecar->duration_ms;
    }
    if (sidecar->has_date && voicenotes_date_valid(sidecar->date)) {
        /* The sidecar date overrides the filename date as the effective date. */
        voicenotes_copy_utf8(entry->date_text, sizeof(entry->date_text), sidecar->date);
        entry->has_date = true;
    }
}
