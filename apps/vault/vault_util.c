#include "vault_util.h"

#include <stddef.h>

#include "vault.h"

int32_t v_len(const char* s) {
    int32_t n = 0;
    if (s == NULL) {
        return 0;
    }
    while (s[n] != '\0') {
        ++n;
    }
    return n;
}

void v_copy(char* dst, int32_t cap, const char* src) {
    int32_t i = 0;
    if (dst == NULL || cap <= 0) {
        return;
    }
    if (src != NULL) {
        for (; src[i] != '\0' && i < cap - 1; ++i) {
            dst[i] = src[i];
        }
    }
    dst[i] = '\0';
}

void v_append(char* dst, int32_t cap, const char* src) {
    int32_t at = v_len(dst);
    if (dst == NULL || cap <= 0 || src == NULL || at >= cap - 1) {
        return;
    }
    for (int32_t i = 0; src[i] != '\0' && at < cap - 1; ++i) {
        dst[at++] = src[i];
    }
    dst[at] = '\0';
}

void v_append_ch(char* dst, int32_t cap, char c) {
    int32_t at = v_len(dst);
    if (dst == NULL || cap <= 0 || at >= cap - 1) {
        return;
    }
    dst[at++] = c;
    dst[at] = '\0';
}

void v_append_uint(char* dst, int32_t cap, uint32_t value) {
    char digits[12];
    int32_t n = 0;
    if (value == 0) {
        v_append_ch(dst, cap, '0');
        return;
    }
    while (value > 0 && n < (int32_t)sizeof(digits)) {
        digits[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0) {
        v_append_ch(dst, cap, digits[--n]);
    }
}

void v_append_int(char* dst, int32_t cap, int32_t value) {
    if (value < 0) {
        v_append_ch(dst, cap, '-');
        /* -(-2147483648) overflows int32; use uint32 arithmetic. */
        v_append_uint(dst, cap, (uint32_t)(-(int64_t)value));
    } else {
        v_append_uint(dst, cap, (uint32_t)value);
    }
}

char v_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

bool v_is_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

bool v_eq(const char* a, const char* b) {
    if (a == NULL || b == NULL) {
        return a == b;
    }
    while (*a != '\0' && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

int32_t v_cmp(const char* a, const char* b) {
    while (*a != '\0' && *a == *b) {
        ++a;
        ++b;
    }
    return (int32_t)(unsigned char)*a - (int32_t)(unsigned char)*b;
}

int32_t v_ci_cmp(const char* a, const char* b) {
    while (*a != '\0' && v_lower(*a) == v_lower(*b)) {
        ++a;
        ++b;
    }
    return (int32_t)(unsigned char)v_lower(*a) - (int32_t)(unsigned char)v_lower(*b);
}

bool v_has_prefix(const char* s, const char* prefix) {
    if (s == NULL || prefix == NULL) {
        return false;
    }
    while (*prefix != '\0') {
        if (*s++ != *prefix++) {
            return false;
        }
    }
    return true;
}

bool v_ci_has_prefix(const char* s, const char* prefix) {
    if (s == NULL || prefix == NULL) {
        return false;
    }
    while (*prefix != '\0') {
        if (v_lower(*s++) != v_lower(*prefix++)) {
            return false;
        }
    }
    return true;
}

bool v_has_suffix(const char* s, const char* suffix) {
    int32_t n = v_len(s);
    int32_t m = v_len(suffix);
    if (m > n) {
        return false;
    }
    return v_eq(s + n - m, suffix);
}

bool v_ci_has_suffix(const char* s, const char* suffix) {
    int32_t n = v_len(s);
    int32_t m = v_len(suffix);
    if (m > n) {
        return false;
    }
    for (int32_t i = 0; i < m; ++i) {
        if (v_lower(s[n - m + i]) != v_lower(suffix[i])) {
            return false;
        }
    }
    return true;
}

bool v_ci_contains(const char* haystack, const char* needle) {
    if (haystack == NULL || needle == NULL || needle[0] == '\0') {
        return false;
    }
    for (const char* h = haystack; *h != '\0'; ++h) {
        const char* a = h;
        const char* b = needle;
        while (*a != '\0' && *b != '\0' && v_lower(*a) == v_lower(*b)) {
            ++a;
            ++b;
        }
        if (*b == '\0') {
            return true;
        }
    }
    return false;
}

void v_lower_copy(char* dst, int32_t cap, const char* src) {
    int32_t i = 0;
    if (dst == NULL || cap <= 0) {
        return;
    }
    if (src != NULL) {
        for (; src[i] != '\0' && i < cap - 1; ++i) {
            dst[i] = v_lower(src[i]);
        }
    }
    dst[i] = '\0';
}

const char* v_basename(const char* path) {
    const char* last = path;
    if (path == NULL) {
        return "";
    }
    for (const char* p = path; *p != '\0'; ++p) {
        if (*p == '/' || *p == '\\') {
            last = p + 1;
        }
    }
    return last;
}

void v_dirname(const char* path, char* out, int32_t cap) {
    const char* last = NULL;
    int32_t i = 0;
    if (out == NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    if (path == NULL) {
        return;
    }
    for (const char* p = path; *p != '\0'; ++p) {
        if (*p == '/' || *p == '\\') {
            last = p;
        }
    }
    if (last == NULL) {
        return;
    }
    for (; path + i < last && i < cap - 1; ++i) {
        out[i] = path[i];
    }
    out[i] = '\0';
}

void v_stem(const char* name, char* out, int32_t cap) {
    int32_t n = 0;
    int32_t cut = 0;
    if (out == NULL || cap <= 0) {
        return;
    }
    if (name != NULL) {
        for (; name[n] != '\0' && n < cap - 1; ++n) {
            out[n] = name[n];
        }
        cut = n;
        if (cut >= 3 && name[cut - 3] == '.' && v_lower(name[cut - 2]) == 'm' &&
            v_lower(name[cut - 1]) == 'd') {
            cut -= 3;
        }
    }
    if (cut < 0) {
        cut = 0;
    }
    if (cut > cap - 1) {
        cut = cap - 1;
    }
    out[cut] = '\0';
}

bool v_is_md_name(const char* name) {
    return name != NULL && name[0] != '\0' && v_ci_has_suffix(name, ".md");
}

bool v_is_hidden(const char* name) {
    return name == NULL || name[0] == '\0' || name[0] == '.';
}

void v_clean_name(const char* in, char* out, int32_t cap) {
    int32_t w = 0;
    bool space = false;
    if (out == NULL || cap <= 0) {
        return;
    }
    if (in != NULL) {
        while (v_is_space(*in)) {
            ++in;
        }
        for (; *in != '\0' && w < cap - 1; ++in) {
            char c = *in;
            if (c == '\n' || c == '\r' || c == '\t') {
                c = ' ';
            }
            if (c == ' ') {
                if (space) {
                    continue;
                }
                space = true;
            } else {
                space = false;
            }
            out[w++] = c;
        }
        while (w > 0 && out[w - 1] == ' ') {
            --w;
        }
    }
    out[w] = '\0';
}

bool v_path_join(const char* base_dir, const char* target, char* out, int32_t cap) {
    int32_t starts[V_MAX_DIR_DEPTH + 2];
    int32_t depth = 0;
    int32_t w = 0;
    const char* p = target != NULL ? target : "";

    if (out == NULL || cap <= 1) {
        return false;
    }
    out[0] = '\0';

    /* Absolute link targets in Obsidian mean "from the vault root". */
    if (p[0] == '/') {
        base_dir = "";
    }
    if (base_dir != NULL && base_dir[0] != '\0') {
        starts[depth++] = 0;
        for (const char* b = base_dir; *b != '\0'; ++b) {
            if (*b == '/') {
                if (depth < (int32_t)(sizeof(starts) / sizeof(starts[0]))) {
                    starts[depth++] = w + 1;
                }
                out[w++] = '/';
                if (w >= cap - 1) {
                    return false;
                }
            } else {
                out[w++] = *b;
                if (w >= cap - 1) {
                    return false;
                }
            }
        }
        /* Drop a trailing slash from the base. */
        while (w > 0 && out[w - 1] == '/') {
            --w;
        }
        /* Segment starts may now be stale if the base ended in '/'. */
        depth = 0;
        starts[depth++] = 0;
        for (int32_t i = 0; i < w; ++i) {
            if (out[i] == '/' && depth < (int32_t)(sizeof(starts) / sizeof(starts[0]))) {
                starts[depth++] = i + 1;
            }
        }
    }
    out[w] = '\0';

    while (*p != '\0') {
        const char* seg = p;
        int32_t n = 0;
        while (p[n] != '\0' && p[n] != '/' && p[n] != '\\') {
            ++n;
        }
        if (n == 0 || (n == 1 && seg[0] == '.')) {
            /* "." or repeated separator. */
        } else if (n == 2 && seg[0] == '.' && seg[1] == '.') {
            if (depth > 0) {
                --depth;
                w = starts[depth];
            } else {
                return false;   /* escaped the vault root */
            }
        } else {
            if (depth == 0 && w > 0) {
                out[w++] = '/';
            } else if (depth > 0 && w > starts[depth - 1]) {
                out[w++] = '/';
            }
            if (depth >= (int32_t)(sizeof(starts) / sizeof(starts[0]))) {
                return false;
            }
            starts[depth++] = w;
            for (int32_t i = 0; i < n; ++i) {
                if (seg[i] == '\\') {
                    out[w++] = '/';
                } else {
                    out[w++] = seg[i];
                }
                if (w >= cap - 1) {
                    return false;
                }
            }
        }
        p += n;
        while (*p == '/' || *p == '\\') {
            ++p;
        }
    }
    out[w] = '\0';
    return true;
}

int32_t v_utf8_trim(char* s) {
    int32_t n = v_len(s);
    if (n == 0) {
        return 0;
    }
    int32_t i = n - 1;
    int32_t back = 0;
    while (i >= 0 && back < 4 && ((unsigned char)s[i] & 0xC0) == 0x80) {
        --i;
        ++back;
    }
    if (i < 0) {
        s[0] = '\0';
        return 0;
    }
    unsigned char lead = (unsigned char)s[i];
    int32_t need = 1;
    if ((lead & 0x80) == 0) {
        need = 1;
    } else if ((lead & 0xE0) == 0xC0) {
        need = 2;
    } else if ((lead & 0xF0) == 0xE0) {
        need = 3;
    } else if ((lead & 0xF8) == 0xF0) {
        need = 4;
    } else {
        /* Stray continuation/lead byte; drop it. */
        s[i] = '\0';
        return i;
    }
    if (i + need > n) {
        s[i] = '\0';
        return i;
    }
    return n;
}

int32_t v_utf8_chars(const char* s) {
    int32_t n = 0;
    if (s == NULL) {
        return 0;
    }
    for (const char* p = s; *p != '\0'; ++p) {
        if (((unsigned char)*p & 0xC0) != 0x80) {
            ++n;
        }
    }
    return n;
}

int32_t v_clip(const char* src, char* dst, int32_t cap, int32_t max_chars) {
    int32_t bytes = 0;
    int32_t chars = 0;
    bool clipped;
    if (dst == NULL || cap <= 0) {
        return 0;
    }
    dst[0] = '\0';
    if (src == NULL) {
        return 0;
    }
    while (src[bytes] != '\0' && chars < max_chars) {
        unsigned char c = (unsigned char)src[bytes];
        int32_t step = 1;
        if ((c & 0x80) == 0) {
            step = 1;
        } else if ((c & 0xE0) == 0xC0) {
            step = 2;
        } else if ((c & 0xF0) == 0xE0) {
            step = 3;
        } else if ((c & 0xF8) == 0xF0) {
            step = 4;
        }
        if (bytes + step > cap - 1) {
            break;
        }
        bytes += step;
        ++chars;
    }
    clipped = src[bytes] != '\0';
    if (clipped) {
        int32_t limit = cap - 4;   /* room for "..." plus the terminator */
        if (limit < 0) {
            limit = 0;
        }
        if (bytes > limit) {
            bytes = limit;
            while (bytes > 0 && ((unsigned char)src[bytes] & 0xC0) == 0x80) {
                --bytes;
            }
        }
    }
    for (int32_t i = 0; i < bytes; ++i) {
        dst[i] = src[i];
    }
    dst[bytes] = '\0';
    if (clipped) {
        v_append(dst, cap, "...");
    }
    return v_len(dst);
}

int32_t v_find(const char* s, int32_t len, const char* needle) {
    int32_t m = v_len(needle);
    if (s == NULL || needle == NULL || m == 0 || len < m) {
        return -1;
    }
    for (int32_t i = 0; i + m <= len; ++i) {
        int32_t k = 0;
        while (k < m && s[i + k] == needle[k]) {
            ++k;
        }
        if (k == m) {
            return i;
        }
    }
    return -1;
}

void v_format_size(int64_t bytes, char* out, int32_t cap) {
    if (out == NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    if (bytes < 0) {
        bytes = 0;
    }
    if (bytes < 1024) {
        v_append_uint(out, cap, (uint32_t)bytes);
        v_append(out, cap, " B");
    } else if (bytes < 1024 * 1024) {
        uint32_t tenths = (uint32_t)((bytes * 10 + 512) / 1024);
        v_append_uint(out, cap, tenths / 10);
        v_append_ch(out, cap, '.');
        v_append_uint(out, cap, tenths % 10);
        v_append(out, cap, " KB");
    } else {
        uint32_t tenths = (uint32_t)((bytes * 10 + 524288) / (1024 * 1024));
        v_append_uint(out, cap, tenths / 10);
        v_append_ch(out, cap, '.');
        v_append_uint(out, cap, tenths % 10);
        v_append(out, cap, " MB");
    }
}

/* Howard Hinnant's civil_from_days, restricted to the Unix era. */
static void CivilFromDays(int64_t z, int32_t* year, int32_t* month, int32_t* day) {
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    uint32_t doe = (uint32_t)(z - era * 146097);
    uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = (int64_t)yoe + era * 400;
    uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    uint32_t mp = (5 * doy + 2) / 153;
    uint32_t d = doy - (153 * mp + 2) / 5 + 1;
    uint32_t m = mp < 10 ? mp + 3 : mp - 9;
    *year = (int32_t)(y + (m <= 2));
    *month = (int32_t)m;
    *day = (int32_t)d;
}

void v_format_date(int64_t epoch, char* out, int32_t cap) {
    int32_t year = 1970;
    int32_t month = 1;
    int32_t day = 1;
    if (out == NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    if (epoch <= 0) {
        return;
    }
    CivilFromDays(epoch / 86400, &year, &month, &day);
    if (year < 0) {
        year = 0;
    }
    if (year > 9999) {
        year = 9999;
    }
    v_append_ch(out, cap, (char)('0' + (year / 1000) % 10));
    v_append_ch(out, cap, (char)('0' + (year / 100) % 10));
    v_append_ch(out, cap, (char)('0' + (year / 10) % 10));
    v_append_ch(out, cap, (char)('0' + year % 10));
    v_append_ch(out, cap, '-');
    v_append_ch(out, cap, (char)('0' + (month / 10) % 10));
    v_append_ch(out, cap, (char)('0' + month % 10));
    v_append_ch(out, cap, '-');
    v_append_ch(out, cap, (char)('0' + (day / 10) % 10));
    v_append_ch(out, cap, (char)('0' + day % 10));
}

uint64_t v_hash64(const char* s) {
    uint64_t h = 1469598103934665603ull;   /* FNV-1a 64 */
    if (s == NULL) {
        return h;
    }
    for (const unsigned char* p = (const unsigned char*)s; *p != 0; ++p) {
        h ^= (uint64_t)*p;
        h *= 1099511628211ull;
    }
    return h;
}

uint64_t v_hash_mix(uint64_t h, uint64_t value) {
    /* splitmix64 finalizer; keeps the additive listing hash well spread */
    value += 0x9e3779b97f4a7c15ull;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ull;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebull;
    value ^= value >> 31;
    return h + value;
}
