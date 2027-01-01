/* Notes — pure format, path, search and quote/link helpers. */
#include "notes_core.h"

#include <string.h>

/* ------------------------------------------------------- string builder */

void notes_sb_init(notes_sb_t* sb, char* buf, size_t cap) {
    sb->buf = buf;
    sb->cap = cap;
    sb->len = 0;
    sb->ok = buf != NULL && cap > 0;
    if (sb->ok) {
        buf[0] = '\0';
    }
}

void notes_sb_putc(notes_sb_t* sb, char c) {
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

void notes_sb_putn(notes_sb_t* sb, const char* text, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        notes_sb_putc(sb, text[i]);
    }
}

void notes_sb_puts(notes_sb_t* sb, const char* text) {
    if (text == NULL) {
        return;
    }
    notes_sb_putn(sb, text, strlen(text));
}

void notes_sb_putu(notes_sb_t* sb, uint32_t value) {
    char tmp[12];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (value % 10u));
        value /= 10u;
    } while (value != 0u && n < (int)sizeof(tmp));
    while (n > 0) {
        notes_sb_putc(sb, tmp[--n]);
    }
}

void notes_sb_pad2(notes_sb_t* sb, int value) {
    if (value < 0) {
        value = 0;
    }
    notes_sb_putc(sb, (char)('0' + (value / 10) % 10));
    notes_sb_putc(sb, (char)('0' + value % 10));
}

void notes_sb_pad4(notes_sb_t* sb, int value) {
    if (value < 0) {
        value = 0;
    }
    notes_sb_putc(sb, (char)('0' + (value / 1000) % 10));
    notes_sb_putc(sb, (char)('0' + (value / 100) % 10));
    notes_sb_putc(sb, (char)('0' + (value / 10) % 10));
    notes_sb_putc(sb, (char)('0' + value % 10));
}

/* ------------------------------------------------------------- copying */

bool notes_copy(char* dst, size_t cap, const char* src) {
    if (dst == NULL || cap == 0) {
        return false;
    }
    if (src == NULL) {
        src = "";
    }
    size_t n = strlen(src);
    if (n + 1 > cap) {
        dst[0] = '\0';
        return false;
    }
    memcpy(dst, src, n + 1);
    return true;
}

void notes_copy_trunc(char* dst, size_t cap, const char* src) {
    if (dst == NULL || cap == 0) {
        return;
    }
    if (src == NULL) {
        src = "";
    }
    size_t n = strlen(src);
    if (n >= cap) {
        n = cap - 1;
        /* Do not cut a multi-byte UTF-8 character in half. */
        while (n > 0 && ((unsigned char)src[n] & 0xC0u) == 0x80u) {
            --n;
        }
    }
    if (n > 0) {
        memcpy(dst, src, n);
    }
    dst[n] = '\0';
}

static int lower_ascii(int c) {
    if (c >= 'A' && c <= 'Z') {
        return c + ('a' - 'A');
    }
    return c;
}

static bool char_eq_i(char a, char b) {
    return lower_ascii((unsigned char)a) == lower_ascii((unsigned char)b);
}

static bool starts_with(const char* s, const char* prefix) {
    size_t n = strlen(prefix);
    return strncmp(s, prefix, n) == 0;
}

/* ----------------------------------------------------------- names/paths */

bool notes_name_hidden(const char* name) {
    return name != NULL && name[0] == '.';
}

bool notes_name_has_ext(const char* name, const char* ext) {
    if (name == NULL || ext == NULL) {
        return false;
    }
    size_t n = strlen(name);
    size_t e = strlen(ext);
    if (n <= e + 1 || name[n - e - 1] != '.') {
        return false;
    }
    for (size_t i = 0; i < e; ++i) {
        if (!char_eq_i(name[n - e + i], ext[i])) {
            return false;
        }
    }
    return true;
}

bool notes_name_same(const char* a, const char* b) {
    if (a == NULL || b == NULL) {
        return false;
    }
    for (;; ++a, ++b) {
        unsigned char ca = (unsigned char)*a;
        unsigned char cb = (unsigned char)*b;
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb - 'A' + 'a');
        if (ca != cb) {
            return false;
        }
        if (ca == 0) {
            return true;
        }
    }
}

bool notes_name_is_note(const char* name) {
    return name != NULL && !notes_name_hidden(name) && notes_name_has_ext(name, "md");
}

bool notes_name_is_editable(const char* name) {
    return name != NULL && !notes_name_hidden(name) &&
           (notes_name_has_ext(name, "md") || notes_name_has_ext(name, "txt"));
}

static bool path_segments_ok(const char* path, bool reject_hidden) {
    if (path == NULL || !starts_with(path, "user/")) {
        return false;
    }
    size_t len = strlen(path);
    if (len <= 5 || len > 200 || path[len - 1] == '/') {
        return false;
    }
    size_t start = 0;
    int segments = 0;
    for (size_t i = 0; i <= len; ++i) {
        if (i == len || path[i] == '/') {
            size_t seg_len = i - start;
            if (seg_len == 0) {
                return false;
            }
            const char* seg = path + start;
            if ((seg_len == 1 && seg[0] == '.') ||
                (seg_len == 2 && seg[0] == '.' && seg[1] == '.')) {
                return false;
            }
            for (size_t k = 0; k < seg_len; ++k) {
                unsigned char c = (unsigned char)seg[k];
                if (c < 0x20u || c == 0x7Fu || c == '\\' || c == ':' || c == '*' ||
                    c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
                    return false;
                }
            }
            if (reject_hidden && seg[0] == '.') {
                return false;
            }
            ++segments;
            start = i + 1;
        }
    }
    return segments >= 2;
}

bool notes_public_path_valid(const char* path) {
    return path_segments_ok(path, false);
}

bool notes_openable_path(const char* path) {
    if (!path_segments_ok(path, true)) {
        return false;
    }
    char base[NOTES_NAME_MAX];
    notes_basename(path, base, sizeof(base));
    return notes_name_is_editable(base);
}

bool notes_notebook_path(const char* path) {
    static const char kPrefix[] = "user/notes/";
    if (path == NULL || !path_segments_ok(path, true) ||
        strncmp(path, kPrefix, sizeof(kPrefix) - 1) != 0) {
        return false;
    }
    const char* leaf = path;
    for (const char* p = path; *p != '\0'; ++p) {
        if (*p == '/') {
            leaf = p + 1;
        }
    }
    size_t leaf_len = strlen(leaf);
    return leaf_len > 3 && strcmp(leaf + leaf_len - 3, ".md") == 0;
}

void notes_dirname(const char* path, char* out, size_t cap) {
    if (out == NULL || cap == 0) {
        return;
    }
    out[0] = '\0';
    if (path == NULL) {
        return;
    }
    const char* slash = NULL;
    for (const char* p = path; *p; ++p) {
        if (*p == '/') {
            slash = p;
        }
    }
    if (slash == NULL) {
        return;
    }
    size_t n = (size_t)(slash - path);
    if (n >= cap) {
        n = cap - 1;
        while (n > 0 && ((unsigned char)path[n] & 0xC0u) == 0x80u) {
            --n;
        }
    }
    memcpy(out, path, n);
    out[n] = '\0';
}

void notes_basename(const char* path, char* out, size_t cap) {
    if (out == NULL || cap == 0) {
        return;
    }
    out[0] = '\0';
    if (path == NULL) {
        return;
    }
    const char* base = path;
    for (const char* p = path; *p; ++p) {
        if (*p == '/') {
            base = p + 1;
        }
    }
    notes_copy_trunc(out, cap, base);
}

bool notes_join(char* out, size_t cap, const char* dir, const char* name) {
    notes_sb_t sb;
    notes_sb_init(&sb, out, cap);
    notes_sb_puts(&sb, dir);
    size_t n = strlen(dir);
    if (n > 0 && dir[n - 1] != '/') {
        notes_sb_putc(&sb, '/');
    }
    notes_sb_puts(&sb, name);
    return sb.ok;
}

/* ------------------------------------------------------------- dates */

static bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

static int digit_value(char c) {
    return c - '0';
}

static int days_in_month(int year, int month) {
    static const int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12) {
        return 0;
    }
    if (month == 2) {
        bool leap = (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
        return leap ? 29 : 28;
    }
    return kDays[month - 1];
}

bool notes_date_valid(const char* date) {
    if (date == NULL || strlen(date) != 10 || date[4] != '-' || date[7] != '-') {
        return false;
    }
    for (int i = 0; i < 10; ++i) {
        if (i == 4 || i == 7) {
            continue;
        }
        if (!is_digit(date[i])) {
            return false;
        }
    }
    int year = digit_value(date[0]) * 1000 + digit_value(date[1]) * 100 +
               digit_value(date[2]) * 10 + digit_value(date[3]);
    int month = digit_value(date[5]) * 10 + digit_value(date[6]);
    int day = digit_value(date[8]) * 10 + digit_value(date[9]);
    if (year < 1 || month < 1 || month > 12) {
        return false;
    }
    return day >= 1 && day <= days_in_month(year, month);
}

bool notes_daily_path(const char* date, char* out, size_t cap) {
    if (!notes_date_valid(date)) {
        return false;
    }
    notes_sb_t sb;
    notes_sb_init(&sb, out, cap);
    notes_sb_puts(&sb, "user/notes/");
    notes_sb_puts(&sb, date);
    notes_sb_puts(&sb, ".md");
    return sb.ok;
}

bool notes_quick_name(const notes_datetime_t* when, unsigned seq, char* out, size_t cap) {
    if (when == NULL || !when->valid || seq > 99u) {
        return false;
    }
    if (when->year < 1 || when->year > 9999 || when->month < 1 || when->month > 12 ||
        when->day < 1 || when->day > days_in_month(when->year, when->month) ||
        when->hour < 0 || when->hour > 23 || when->minute < 0 || when->minute > 59 ||
        when->second < 0 || when->second > 59) {
        return false;
    }
    notes_sb_t sb;
    notes_sb_init(&sb, out, cap);
    notes_sb_puts(&sb, "note-");
    notes_sb_pad4(&sb, when->year);
    notes_sb_pad2(&sb, when->month);
    notes_sb_pad2(&sb, when->day);
    notes_sb_putc(&sb, '-');
    notes_sb_pad2(&sb, when->hour);
    notes_sb_pad2(&sb, when->minute);
    notes_sb_pad2(&sb, when->second);
    if (seq >= 2u) {
        notes_sb_putc(&sb, '-');
        notes_sb_putu(&sb, seq);
    }
    notes_sb_puts(&sb, ".md");
    return sb.ok;
}

int64_t notes_recent_key(const char* name) {
    if (name == NULL) {
        return 0;
    }
    const char* digits = NULL;
    if (strlen(name) == 13 && name[4] == '-' && name[7] == '-' && name[10] == '.' &&
        name[11] == 'm' && name[12] == 'd') {
        /* YYYY-MM-DD.md */
        static const int kPos[] = {0, 1, 2, 3, 5, 6, 8, 9};
        int v[8];
        for (int i = 0; i < 8; ++i) {
            if (!is_digit(name[kPos[i]])) {
                return 0;
            }
            v[i] = digit_value(name[kPos[i]]);
        }
        int64_t key = (int64_t)(v[0] * 1000 + v[1] * 100 + v[2] * 10 + v[3]);
        key = key * 100 + (v[4] * 10 + v[5]);
        key = key * 100 + (v[6] * 10 + v[7]);
        return key * 1000000;
    }
    if (strncmp(name, "note-", 5) != 0 || strlen(name) < 23) {
        return 0;
    }
    for (int i = 5; i < 20; ++i) {
        if (i == 13) {
            continue;
        }
        if (!is_digit(name[i])) {
            return 0;
        }
    }
    if (name[13] != '-') {
        return 0;
    }
    const char* tail = name + 20;
    if (strcmp(tail, ".md") != 0) {
        if (tail[0] != '-' || !is_digit(tail[1])) {
            return 0;
        }
        const char* p = tail + 1;
        while (is_digit(*p)) {
            ++p;
        }
        if (strcmp(p, ".md") != 0) {
            return 0;
        }
    }
    digits = name + 5;
    int64_t key = 0;
    for (int i = 0; i < 8; ++i) {
        key = key * 10 + digit_value(digits[i]);
    }
    for (int i = 9; i < 15; ++i) {
        key = key * 10 + digit_value(digits[i]);
    }
    return key;
}

void notes_sort_entries(notes_entry_t* entries, int count) {
    if (entries == NULL || count < 2) {
        return;
    }
    for (int i = 1; i < count; ++i) {
        notes_entry_t item = entries[i];
        int64_t key = notes_recent_key(item.name);
        int j = i - 1;
        while (j >= 0) {
            int64_t other = notes_recent_key(entries[j].name);
            bool after = key > other || (key == other && strcmp(item.name, entries[j].name) > 0);
            if (!after) {
                break;
            }
            entries[j + 1] = entries[j];
            --j;
        }
        entries[j + 1] = item;
    }
}

/* ------------------------------------------------------ directory JSON */

typedef struct {
    const char* p;
    const char* end;
} jp_t;

static void jp_ws(jp_t* p) {
    while (p->p < p->end) {
        char c = *p->p;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            ++p->p;
        } else {
            break;
        }
    }
}

static bool jp_eat(jp_t* p, char c) {
    jp_ws(p);
    if (p->p < p->end && *p->p == c) {
        ++p->p;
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

static void put_utf8(char* out, size_t cap, size_t* len, bool* overflow, uint32_t cp) {
    char bytes[4];
    size_t n;
    if (cp < 0x80u) {
        bytes[0] = (char)cp;
        n = 1;
    } else if (cp < 0x800u) {
        bytes[0] = (char)(0xC0u | (cp >> 6));
        bytes[1] = (char)(0x80u | (cp & 0x3Fu));
        n = 2;
    } else if (cp < 0x10000u) {
        bytes[0] = (char)(0xE0u | (cp >> 12));
        bytes[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        bytes[2] = (char)(0x80u | (cp & 0x3Fu));
        n = 3;
    } else {
        bytes[0] = (char)(0xF0u | (cp >> 18));
        bytes[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        bytes[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        bytes[3] = (char)(0x80u | (cp & 0x3Fu));
        n = 4;
    }
    for (size_t i = 0; i < n; ++i) {
        if (out != NULL) {
            if (*len + 1 >= cap) {
                *overflow = true;
            } else {
                out[(*len)++] = bytes[i];
            }
        }
    }
}

/* Parse a JSON string. out may be NULL to discard; overflow is set when the
 * decoded string did not fit. Returns false on malformed JSON. */
static bool jp_string(jp_t* p, char* out, size_t cap, bool* overflow) {
    if (overflow != NULL) {
        *overflow = false;
    }
    jp_ws(p);
    if (p->p >= p->end || *p->p != '"') {
        return false;
    }
    ++p->p;
    if (out != NULL && cap > 0) {
        out[0] = '\0';
    }
    size_t len = 0;
    while (p->p < p->end) {
        unsigned char c = (unsigned char)*p->p++;
        if (c == '"') {
            if (out != NULL && cap > 0) {
                out[len] = '\0';
            }
            return true;
        }
        if (c < 0x20u) {
            return false;
        }
        if (c == '\\') {
            if (p->p >= p->end) {
                return false;
            }
            char esc = *p->p++;
            char lit = 0;
            if (esc == '"' || esc == '\\' || esc == '/') {
                lit = esc;
            } else if (esc == 'b') {
                lit = '\b';
            } else if (esc == 'f') {
                lit = '\f';
            } else if (esc == 'n') {
                lit = '\n';
            } else if (esc == 'r') {
                lit = '\r';
            } else if (esc == 't') {
                lit = '\t';
            } else if (esc == 'u') {
                uint32_t cp = 0;
                for (int i = 0; i < 4; ++i) {
                    if (p->p >= p->end) {
                        return false;
                    }
                    int h = hex_value(*p->p++);
                    if (h < 0) {
                        return false;
                    }
                    cp = cp * 16u + (uint32_t)h;
                }
                if (cp == 0u) {
                    if (out != NULL && cap > 0) {
                        /* A NUL cannot live in our C strings; mark unusable. */
                        if (overflow != NULL) {
                            *overflow = true;
                        }
                    }
                } else {
                    put_utf8(out, cap, &len, overflow, cp);
                }
                continue;
            } else {
                return false;
            }
            if (out != NULL && cap > 0) {
                if (len + 1 >= cap) {
                    if (overflow != NULL) {
                        *overflow = true;
                    }
                } else {
                    out[len++] = lit;
                }
            }
            continue;
        }
        if (out != NULL && cap > 0) {
            if (len + 1 >= cap) {
                if (overflow != NULL) {
                    *overflow = true;
                }
            } else {
                out[len++] = (char)c;
            }
        }
    }
    return false; /* unterminated */
}

static bool jp_skip_value(jp_t* p);

static bool jp_skip_object(jp_t* p) {
    if (!jp_eat(p, '{')) {
        return false;
    }
    if (jp_eat(p, '}')) {
        return true;
    }
    for (;;) {
        if (!jp_string(p, NULL, 0, NULL)) {
            return false;
        }
        if (!jp_eat(p, ':')) {
            return false;
        }
        if (!jp_skip_value(p)) {
            return false;
        }
        if (jp_eat(p, ',')) {
            continue;
        }
        return jp_eat(p, '}');
    }
}

static bool jp_skip_array(jp_t* p) {
    if (!jp_eat(p, '[')) {
        return false;
    }
    if (jp_eat(p, ']')) {
        return true;
    }
    for (;;) {
        if (!jp_skip_value(p)) {
            return false;
        }
        if (jp_eat(p, ',')) {
            continue;
        }
        return jp_eat(p, ']');
    }
}

static bool jp_skip_value(jp_t* p) {
    jp_ws(p);
    if (p->p >= p->end) {
        return false;
    }
    char c = *p->p;
    if (c == '"') {
        return jp_string(p, NULL, 0, NULL);
    }
    if (c == '{') {
        return jp_skip_object(p);
    }
    if (c == '[') {
        return jp_skip_array(p);
    }
    if (c == 't' && p->end - p->p >= 4 && strncmp(p->p, "true", 4) == 0) {
        p->p += 4;
        return true;
    }
    if (c == 'f' && p->end - p->p >= 5 && strncmp(p->p, "false", 5) == 0) {
        p->p += 5;
        return true;
    }
    if (c == 'n' && p->end - p->p >= 4 && strncmp(p->p, "null", 4) == 0) {
        p->p += 4;
        return true;
    }
    if (c == '-' || is_digit(c)) {
        ++p->p;
        while (p->p < p->end) {
            char d = *p->p;
            if (is_digit(d) || d == '.' || d == 'e' || d == 'E' || d == '+' || d == '-') {
                ++p->p;
            } else {
                break;
            }
        }
        return true;
    }
    return false;
}

static bool jp_bool(jp_t* p, bool* out) {
    jp_ws(p);
    if (p->end - p->p >= 4 && strncmp(p->p, "true", 4) == 0) {
        *out = true;
        p->p += 4;
        return true;
    }
    if (p->end - p->p >= 5 && strncmp(p->p, "false", 5) == 0) {
        *out = false;
        p->p += 5;
        return true;
    }
    return false;
}

notes_list_parse_t notes_parse_dir_list(const char* json, notes_entry_t* out, int max) {
    notes_list_parse_t result;
    result.count = 0;
    result.skipped = false;
    result.malformed = false;
    if (json == NULL || out == NULL || max <= 0) {
        result.malformed = true;
        return result;
    }
    jp_t p;
    p.p = json;
    p.end = json + strlen(json);
    jp_ws(&p);
    if (!jp_eat(&p, '[')) {
        result.malformed = true;
        return result;
    }
    jp_ws(&p);
    if (jp_eat(&p, ']')) {
        jp_ws(&p);
        result.malformed = p.p != p.end;
        return result;
    }
    bool done = false;
    while (!done) {
        jp_ws(&p);
        if (!jp_eat(&p, '{')) {
            result.malformed = true;
            return result;
        }
        notes_entry_t entry;
        memset(&entry, 0, sizeof(entry));
        bool has_name = false;
        bool unusable = false;
        bool closed = false;
        for (;;) {
            jp_ws(&p);
            if (jp_eat(&p, '}')) {
                closed = true;
                break;
            }
            char key[16];
            bool key_overflow = false;
            if (!jp_string(&p, key, sizeof(key), &key_overflow)) {
                result.malformed = true;
                return result;
            }
            if (!jp_eat(&p, ':')) {
                result.malformed = true;
                return result;
            }
            jp_ws(&p);
            if (!key_overflow && strcmp(key, "name") == 0) {
                bool ov = false;
                if (p.p < p.end && *p.p == '"') {
                    if (!jp_string(&p, entry.name, sizeof(entry.name), &ov)) {
                        result.malformed = true;
                        return result;
                    }
                    has_name = true;
                    if (ov) {
                        unusable = true;
                    }
                } else if (!jp_skip_value(&p)) {
                    result.malformed = true;
                    return result;
                }
            } else if (!key_overflow && strcmp(key, "dir") == 0) {
                jp_ws(&p);
                if (p.p < p.end && (*p.p == 't' || *p.p == 'f')) {
                    if (!jp_bool(&p, &entry.is_dir)) {
                        result.malformed = true;
                        return result;
                    }
                } else if (!jp_skip_value(&p)) {
                    result.malformed = true;
                    return result;
                }
            } else if (!key_overflow && strcmp(key, "type") == 0) {
                char type[8];
                bool ov = false;
                jp_ws(&p);
                if (p.p < p.end && *p.p == '"') {
                    if (!jp_string(&p, type, sizeof(type), &ov)) {
                        result.malformed = true;
                        return result;
                    }
                    if (!ov) {
                        entry.is_dir = strcmp(type, "dir") == 0;
                    }
                } else if (!jp_skip_value(&p)) {
                    result.malformed = true;
                    return result;
                }
            } else if (!jp_skip_value(&p)) {
                result.malformed = true;
                return result;
            }
            jp_ws(&p);
            if (jp_eat(&p, ',')) {
                continue;
            }
            if (jp_eat(&p, '}')) {
                closed = true;
                break;
            }
            result.malformed = true;
            return result;
        }
        if (!closed) {
            result.malformed = true;
            return result;
        }
        if (has_name && !unusable) {
            if (result.count < max) {
                out[result.count++] = entry;
            } else {
                result.skipped = true;
            }
        } else {
            result.skipped = true;
        }
        jp_ws(&p);
        if (jp_eat(&p, ',')) {
            continue;
        }
        if (jp_eat(&p, ']')) {
            done = true;
            break;
        }
        result.malformed = true;
        return result;
    }
    jp_ws(&p);
    if (p.p != p.end) {
        result.malformed = true;
    }
    return result;
}

/* ------------------------------------------------------------ note text */

bool notes_normalize_text(char* text, size_t* len_inout) {
    if (text == NULL || len_inout == NULL) {
        return false;
    }
    size_t len = *len_inout;
    for (size_t i = 0; i < len; ++i) {
        if (text[i] == '\0') {
            return false;
        }
    }
    size_t start = 0;
    if (len >= 3 && (unsigned char)text[0] == 0xEFu &&
        (unsigned char)text[1] == 0xBBu && (unsigned char)text[2] == 0xBFu) {
        start = 3;
    }
    size_t out = 0;
    for (size_t i = start; i < len; ++i) {
        char c = text[i];
        if (c == '\r') {
            if (i + 1 < len && text[i + 1] == '\n') {
                ++i;
            }
            text[out++] = '\n';
        } else {
            text[out++] = c;
        }
    }
    text[out] = '\0';
    *len_inout = out;
    return true;
}

void notes_split_fields(char* text, char** title_out, char** body_out) {
    char* nl = strchr(text, '\n');
    if (nl != NULL) {
        *nl = '\0';
        *title_out = text;
        *body_out = nl + 1;
    } else {
        *title_out = text;
        *body_out = text + strlen(text);
    }
}

size_t notes_serialize_fields(const char* title, const char* body, char* out, size_t cap) {
    if (title == NULL) {
        title = "";
    }
    if (body == NULL) {
        body = "";
    }
    size_t title_len = strlen(title);
    size_t body_len = strlen(body);
    if (title_len > NOTES_TITLE_MAX || body_len > NOTES_BODY_MAX) {
        return 0;
    }
    size_t total = title_len + 1 + body_len;
    if (total > NOTES_MAX_BYTES || total + 1 > cap) {
        return 0;
    }
    memcpy(out, title, title_len);
    out[title_len] = '\n';
    memcpy(out + title_len + 1, body, body_len);
    out[total] = '\0';
    return total;
}

void notes_display_title(const char* first_line, const char* fallback, char* out, size_t cap) {
    if (out == NULL || cap == 0) {
        return;
    }
    if (first_line == NULL) {
        first_line = "";
    }
    if (first_line[0] == '#' && first_line[1] == ' ') {
        first_line += 2;
    }
    size_t n = strlen(first_line);
    while (n > 0 && (first_line[n - 1] == ' ' || first_line[n - 1] == '\t')) {
        --n;
    }
    if (n == 0) {
        notes_copy_trunc(out, cap, fallback != NULL ? fallback : "");
        return;
    }
    if (n >= cap) {
        n = cap - 1;
        while (n > 0 && ((unsigned char)first_line[n] & 0xC0u) == 0x80u) {
            --n;
        }
    }
    memcpy(out, first_line, n);
    out[n] = '\0';
}

bool notes_has_content(const char* text) {
    if (text == NULL) {
        return false;
    }
    for (const char* p = text; *p; ++p) {
        if (*p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') {
            return true;
        }
    }
    return false;
}

bool notes_has_frontmatter(const char* text) {
    if (text == NULL) {
        return false;
    }
    const char* eol = strchr(text, '\n');
    size_t n = eol != NULL ? (size_t)(eol - text) : strlen(text);
    while (n > 0 && (text[n - 1] == ' ' || text[n - 1] == '\t' || text[n - 1] == '\r')) {
        --n;
    }
    return n == 3 && (strncmp(text, "---", 3) == 0 || strncmp(text, "+++", 3) == 0);
}

bool notes_text_contains(const char* haystack, const char* needle) {
    if (needle == NULL || needle[0] == '\0') {
        return true;
    }
    if (haystack == NULL) {
        return false;
    }
    size_t nlen = strlen(needle);
    for (const char* start = haystack; *start; ++start) {
        size_t i = 0;
        while (i < nlen && start[i] != '\0' &&
               lower_ascii((unsigned char)start[i]) == lower_ascii((unsigned char)needle[i])) {
            ++i;
        }
        if (i == nlen) {
            return true;
        }
    }
    return false;
}

/* ------------------------------------------------------------- quotes */

bool notes_book_id_valid(const char* id) {
    if (id == NULL) {
        return false;
    }
    size_t n = strlen(id);
    if (n < 1 || n > 64) {
        return false;
    }
    char c = id[0];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) {
        return false;
    }
    for (size_t i = 1; i < n; ++i) {
        char d = id[i];
        if ((d >= 'a' && d <= 'z') || (d >= '0' && d <= '9') || d == '.' || d == '_' ||
            d == '-') {
            continue;
        }
        return false;
    }
    return true;
}

static void sb_put_sanitized(notes_sb_t* sb, const char* text) {
    for (const char* p = text; p != NULL && *p; ++p) {
        char c = *p;
        if (c == '\n' || c == '\r' || c == '\t') {
            c = ' ';
        }
        notes_sb_putc(sb, c);
    }
}

bool notes_build_blockquote(const notes_quote_source_t* src, char* out, size_t cap,
                            size_t* len_out) {
    if (src == NULL || out == NULL || cap == 0) {
        return false;
    }
    const char* quote = src->quote != NULL ? src->quote : "";
    const char* title = NULL;
    if (src->title != NULL && src->title[0] != '\0') {
        title = src->title;
    } else if (src->chapter_title != NULL && src->chapter_title[0] != '\0') {
        title = src->chapter_title;
    }
    bool use_chapter = src->has_chapter && src->chapter_index >= 0;
    bool use_page = src->has_page && src->page >= 1;
    bool use_book = src->has_book_id && src->book_id != NULL && notes_book_id_valid(src->book_id);
    bool has_title = title != NULL && title[0] != '\0';
    bool has_attr = has_title || use_chapter || use_page;

    /* Trim trailing line breaks from the quote for a compact block. */
    size_t qlen = strlen(quote);
    while (qlen > 0 && (quote[qlen - 1] == '\n' || quote[qlen - 1] == '\r')) {
        --qlen;
    }
    bool has_quote = qlen > 0;
    if (!has_quote && !has_attr) {
        return false;
    }

    notes_sb_t sb;
    notes_sb_init(&sb, out, cap);
    if (has_quote) {
        size_t pos = 0;
        while (pos <= qlen) {
            size_t end = pos;
            while (end < qlen && quote[end] != '\n') {
                ++end;
            }
            if (end > pos) {
                notes_sb_puts(&sb, "> ");
                notes_sb_putn(&sb, quote + pos, end - pos);
            } else {
                notes_sb_putc(&sb, '>');
            }
            notes_sb_putc(&sb, '\n');
            if (end >= qlen) {
                break;
            }
            pos = end + 1;
        }
    }
    if (has_attr) {
        if (has_quote) {
            notes_sb_puts(&sb, ">\n");
        }
        /* ASCII separators only: the bundled shell fonts have no U+2014 glyph. */
        notes_sb_puts(&sb, "> - ");
        bool wrote = false;
        if (has_title) {
            notes_sb_putc(&sb, '*');
            sb_put_sanitized(&sb, title);
            notes_sb_putc(&sb, '*');
            wrote = true;
        }
        if (use_chapter) {
            if (wrote) {
                notes_sb_puts(&sb, " - ");
            }
            notes_sb_puts(&sb, "ch. ");
            notes_sb_putu(&sb, (uint32_t)src->chapter_index);
            wrote = true;
        }
        if (use_page) {
            if (wrote) {
                notes_sb_puts(&sb, " - ");
            }
            notes_sb_puts(&sb, "p. ");
            notes_sb_putu(&sb, (uint32_t)src->page);
        }
        notes_sb_putc(&sb, '\n');
    }
    bool has_meta = use_book || use_chapter || use_page;
    if (has_meta) {
        if (has_quote || has_attr) {
            notes_sb_putc(&sb, '\n');
        }
        notes_sb_puts(&sb, "<!-- mos-quote");
        if (use_book) {
            notes_sb_puts(&sb, " book_id=");
            notes_sb_puts(&sb, src->book_id);
        }
        if (use_chapter) {
            notes_sb_puts(&sb, " chapter=");
            notes_sb_putu(&sb, (uint32_t)src->chapter_index);
        }
        if (use_page) {
            notes_sb_puts(&sb, " page=");
            notes_sb_putu(&sb, (uint32_t)src->page);
        }
        notes_sb_puts(&sb, " -->\n");
    }
    if (!sb.ok) {
        out[0] = '\0';
        return false;
    }
    if (len_out != NULL) {
        *len_out = sb.len;
    }
    return true;
}

bool notes_append_block(char* body, size_t cap, const char* block, size_t* len_out) {
    if (body == NULL || block == NULL || cap == 0) {
        return false;
    }
    size_t body_len = strlen(body);
    size_t block_len = strlen(block);
    size_t extra = 0;
    if (body_len > 0) {
        if (body[body_len - 1] != '\n') {
            extra += 1;
        }
        bool double_nl = body_len >= 2 && body[body_len - 1] == '\n' &&
                         body[body_len - 2] == '\n';
        if (!double_nl) {
            extra += 1;
        }
    }
    if (body_len + extra + block_len + 1 > cap) {
        return false;
    }
    if (body_len > 0) {
        if (body[body_len - 1] != '\n') {
            body[body_len++] = '\n';
        }
        bool double_nl = body_len >= 2 && body[body_len - 1] == '\n' &&
                         body[body_len - 2] == '\n';
        if (!double_nl) {
            body[body_len++] = '\n';
        }
    }
    memcpy(body + body_len, block, block_len);
    body_len += block_len;
    body[body_len] = '\0';
    if (len_out != NULL) {
        *len_out = body_len;
    }
    return true;
}

static bool line_is_blank(const char* start, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        if (start[i] != ' ' && start[i] != '\t' && start[i] != '\r') {
            return false;
        }
    }
    return true;
}

static const char* skip_spaces(const char* p, const char* end) {
    while (p < end && (*p == ' ' || *p == '\t')) {
        ++p;
    }
    return p;
}

/* Find the end of the line starting at p. Returns pointer to '\n' or NUL. */
static const char* line_end(const char* p) {
    while (*p != '\0' && *p != '\n') {
        ++p;
    }
    return p;
}

int notes_parse_quotes(const char* text, notes_quote_view_t* out, int max, bool* truncated_out) {
    if (truncated_out != NULL) {
        *truncated_out = false;
    }
    if (text == NULL || out == NULL || max <= 0) {
        return 0;
    }
    int count = 0;
    const char* cursor = text;
    while (*cursor != '\0') {
        const char* eol = line_end(cursor);
        const char* p = skip_spaces(cursor, eol);
        if (p < eol && *p == '>') {
            if (count >= max) {
                if (truncated_out != NULL) {
                    *truncated_out = true;
                }
                break;
            }
            notes_quote_view_t* view = &out[count];
            memset(view, 0, sizeof(*view));
            notes_sb_t sb;
            notes_sb_init(&sb, view->text, sizeof(view->text));
            const char* line = cursor;
            bool overflow = false;
            bool first = true;
            while (*line != '\0') {
                const char* le = line_end(line);
                const char* q = skip_spaces(line, le);
                if (!(q < le && *q == '>')) {
                    break;
                }
                ++q;
                if (q < le && *q == ' ') {
                    ++q;
                }
                if (!first) {
                    notes_sb_putc(&sb, '\n');
                }
                first = false;
                if (q < le) {
                    notes_sb_putn(&sb, q, (size_t)(le - q));
                }
                if (!sb.ok) {
                    overflow = true;
                }
                line = (*le == '\n') ? le + 1 : le;
            }
            if (overflow && truncated_out != NULL) {
                *truncated_out = true;
            }
            /* Remove the line separator we added before an empty final line. */
            if (sb.ok && sb.len > 0 && sb.buf[sb.len - 1] == '\n') {
                sb.buf[--sb.len] = '\0';
            }
            const char* after = line;
            /* Skip blank lines before an optional machine-readable comment. */
            const char* scan = after;
            while (*scan != '\0') {
                const char* se = line_end(scan);
                if (!line_is_blank(scan, (size_t)(se - scan))) {
                    break;
                }
                scan = (*se == '\n') ? se + 1 : se;
            }
            if (*scan != '\0') {
                const char* se = line_end(scan);
                const char* s = skip_spaces(scan, se);
                if (se - s >= 4 && strncmp(s, "<!--", 4) == 0) {
                    const char* inner = s + 4;
                    const char* inner_end = se;
                    while (inner_end > inner &&
                           (inner_end[-1] == ' ' || inner_end[-1] == '\t')) {
                        --inner_end;
                    }
                    if (inner_end - inner >= 3 &&
                        strncmp(inner_end - 3, "-->", 3) == 0) {
                        inner_end -= 3;
                        if (inner_end > inner) {
                            size_t n = (size_t)(inner_end - inner);
                            if (n >= sizeof(view->meta)) {
                                n = sizeof(view->meta) - 1;
                            }
                            while (n > 0 && ((unsigned char)inner[n] & 0xC0u) == 0x80u) {
                                --n;
                            }
                            memcpy(view->meta, inner, n);
                            view->meta[n] = '\0';
                            /* trim surrounding spaces */
                            char* m = view->meta;
                            while (*m == ' ' || *m == '\t') {
                                ++m;
                            }
                            if (m != view->meta) {
                                memmove(view->meta, m, strlen(m) + 1);
                            }
                            size_t ml = strlen(view->meta);
                            while (ml > 0 &&
                                   (view->meta[ml - 1] == ' ' || view->meta[ml - 1] == '\t')) {
                                view->meta[--ml] = '\0';
                            }
                            /* Only the documented machine metadata comment is kept. */
                            if (strncmp(view->meta, "mos-quote", 9) != 0) {
                                view->meta[0] = '\0';
                            }
                        }
                        after = (*se == '\n') ? se + 1 : se;
                    }
                }
            }
            if (view->text[0] == '\0' && view->meta[0] == '\0') {
                cursor = (*eol == '\n') ? eol + 1 : eol;
                continue;
            }
            ++count;
            cursor = after;
            continue;
        }
        cursor = (*eol == '\n') ? eol + 1 : eol;
    }
    return count;
}

/* -------------------------------------------------------------- links */

bool notes_resolve_link(const char* note_path, const char* target, char* resolved, size_t cap) {
    if (note_path == NULL || target == NULL || target[0] == '\0' || resolved == NULL ||
        cap == 0) {
        return false;
    }
    if (!notes_public_path_valid(note_path)) {
        return false;
    }
    if (target[0] == '/' || target[0] == '\\') {
        return false;
    }
    size_t tlen = strlen(target);
    if (target[tlen - 1] == '/') {
        return false;
    }
    for (size_t i = 0; i < tlen; ++i) {
        unsigned char c = (unsigned char)target[i];
        if (c < 0x20u || c == 0x7Fu || c == '\\' || c == ':') {
            return false;
        }
    }
    const char* seg_ptr[24];
    size_t seg_len[24];
    int nseg = 0;
    char base[NOTES_PATH_MAX];
    notes_dirname(note_path, base, sizeof(base));
    if (base[0] == '\0') {
        return false;
    }
    const char* p = base;
    while (*p != '\0') {
        const char* slash = strchr(p, '/');
        size_t n = slash != NULL ? (size_t)(slash - p) : strlen(p);
        if (n == 0 || nseg >= 24) {
            return false;
        }
        seg_ptr[nseg] = p;
        seg_len[nseg] = n;
        ++nseg;
        if (slash == NULL) {
            break;
        }
        p = slash + 1;
    }
    if (nseg < 1 || seg_len[0] != 4 || strncmp(seg_ptr[0], "user", 4) != 0) {
        return false;
    }
    p = target;
    while (*p != '\0') {
        const char* slash = strchr(p, '/');
        size_t n = slash != NULL ? (size_t)(slash - p) : strlen(p);
        if (n == 0) {
            return false;
        }
        if (n == 1 && p[0] == '.') {
            /* skip */
        } else if (n == 2 && p[0] == '.' && p[1] == '.') {
            if (nseg <= 1) {
                return false;
            }
            --nseg;
        } else {
            if (nseg >= 24) {
                return false;
            }
            seg_ptr[nseg] = p;
            seg_len[nseg] = n;
            ++nseg;
        }
        if (slash == NULL) {
            break;
        }
        p = slash + 1;
    }
    if (nseg < 2) {
        return false;
    }
    notes_sb_t sb;
    notes_sb_init(&sb, resolved, cap);
    for (int i = 0; i < nseg; ++i) {
        if (i > 0) {
            notes_sb_putc(&sb, '/');
        }
        notes_sb_putn(&sb, seg_ptr[i], seg_len[i]);
    }
    if (!sb.ok) {
        resolved[0] = '\0';
        return false;
    }
    return notes_public_path_valid(resolved);
}

static int hex_digit_val(char c) {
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

int notes_parse_links(const char* note_path, const char* text, notes_link_t* out, int max,
                      bool* truncated_out) {
    if (truncated_out != NULL) {
        *truncated_out = false;
    }
    if (note_path == NULL || text == NULL || out == NULL || max <= 0) {
        return 0;
    }
    int count = 0;
    size_t i = 0;
    while (text[i] != '\0') {
        if (text[i] == '[' && !(i > 0 && text[i - 1] == '!')) {
            size_t j = i + 1;
            while (text[j] != '\0' && text[j] != ']' && text[j] != '\n') {
                ++j;
            }
            if (text[j] == ']' && text[j + 1] == '(') {
                size_t k = j + 2;
                while (text[k] != '\0' && text[k] != ')' && text[k] != '\n') {
                    ++k;
                }
                if (text[k] == ')') {
                    if (count >= max) {
                        if (truncated_out != NULL) {
                            *truncated_out = true;
                        }
                        break;
                    }
                    notes_link_t* link = &out[count];
                    memset(link, 0, sizeof(*link));
                    size_t ts = i + 1;
                    size_t te = j;
                    while (ts < te && (text[ts] == ' ' || text[ts] == '\t')) {
                        ++ts;
                    }
                    while (te > ts && (text[te - 1] == ' ' || text[te - 1] == '\t')) {
                        --te;
                    }
                    size_t tn = te - ts;
                    if (tn >= sizeof(link->text)) {
                        tn = sizeof(link->text) - 1;
                        while (tn > 0 && ((unsigned char)text[ts + tn] & 0xC0u) == 0x80u) {
                            --tn;
                        }
                    }
                    memcpy(link->text, text + ts, tn);
                    link->text[tn] = '\0';

                    size_t as = j + 2;
                    size_t ae = k;
                    while (as < ae && (text[as] == ' ' || text[as] == '\t')) {
                        ++as;
                    }
                    while (ae > as && (text[ae - 1] == ' ' || text[ae - 1] == '\t')) {
                        --ae;
                    }
                    if (ae - as >= 2 && text[as] == '<' && text[ae - 1] == '>') {
                        ++as;
                        --ae;
                    }
                    char decoded[NOTES_LINK_TARGET_MAX];
                    size_t dlen = 0;
                    bool decode_ok = true;
                    bool target_overflow = false;
                    for (size_t q = as; q < ae; ++q) {
                        char c = text[q];
                        if (c == '%' && q + 2 < ae) {
                            int hi = hex_digit_val(text[q + 1]);
                            int lo = hex_digit_val(text[q + 2]);
                            if (hi < 0 || lo < 0) {
                                decode_ok = false;
                                break;
                            }
                            c = (char)((hi << 4) | lo);
                            q += 2;
                        } else if (c == '%') {
                            decode_ok = false;
                            break;
                        }
                        if (dlen + 1 >= sizeof(decoded)) {
                            target_overflow = true;
                            break;
                        }
                        decoded[dlen++] = c;
                    }
                    if (decode_ok && !target_overflow) {
                        decoded[dlen] = '\0';
                        notes_copy_trunc(link->target, sizeof(link->target), decoded);
                        if (strlen(decoded) >= sizeof(link->target)) {
                            link->valid = false;
                        } else if (dlen > 0) {
                            link->valid = notes_resolve_link(note_path, decoded, link->resolved,
                                                             sizeof(link->resolved));
                        }
                    } else {
                        /* Keep the raw target for the "invalid" display. */
                        size_t raw_n = ae - as;
                        if (raw_n >= sizeof(link->target)) {
                            raw_n = sizeof(link->target) - 1;
                        }
                        memcpy(link->target, text + as, raw_n);
                        link->target[raw_n] = '\0';
                        link->valid = false;
                    }
                    ++count;
                    i = k + 1;
                    continue;
                }
            }
        }
        ++i;
    }
    return count;
}
