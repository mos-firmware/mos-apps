/* Bounded string, path, time and natural-order helpers (no libc beyond the
 * exported mem/str symbols). */
#include <string.h>

#include "ab_util.h"

size_t ab_len(const char* text) {
    return text != NULL ? strlen(text) : 0;
}

bool ab_copy(char* dst, size_t cap, const char* src) {
    if (dst == NULL || cap == 0) {
        return src == NULL || src[0] == '\0';
    }
    if (src == NULL) {
        dst[0] = '\0';
        return true;
    }
    size_t n = strlen(src);
    if (n >= cap) {
        n = cap - 1;
        while (n > 0 && ((unsigned char)src[n] & 0xC0u) == 0x80u) {
            --n;
        }
        memcpy(dst, src, n);
        dst[n] = '\0';
        return false;
    }
    memcpy(dst, src, n + 1);
    return true;
}

bool ab_cat(char* dst, size_t cap, const char* suffix) {
    if (dst == NULL || cap == 0) {
        return false;
    }
    size_t have = strlen(dst);
    if (suffix == NULL) {
        return true;
    }
    size_t add = strlen(suffix);
    if (have + add >= cap) {
        return false;
    }
    memcpy(dst + have, suffix, add + 1);
    return true;
}

bool ab_eq(const char* a, const char* b) {
    if (a == NULL || b == NULL) {
        return a == b;
    }
    return strcmp(a, b) == 0;
}

static unsigned char ab_lower(unsigned char c) {
    return (c >= 'A' && c <= 'Z') ? (unsigned char)(c + 32) : c;
}

bool ab_eq_ci(const char* a, const char* b) {
    if (a == NULL || b == NULL) {
        return a == b;
    }
    while (*a != '\0' && *b != '\0') {
        if (ab_lower((unsigned char)*a) != ab_lower((unsigned char)*b)) {
            return false;
        }
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

bool ab_ends_with_ci(const char* text, const char* suffix) {
    if (text == NULL || suffix == NULL) {
        return false;
    }
    size_t t = strlen(text);
    size_t s = strlen(suffix);
    if (s > t) {
        return false;
    }
    return ab_eq_ci(text + t - s, suffix);
}

bool ab_starts_with(const char* text, const char* prefix) {
    if (text == NULL || prefix == NULL) {
        return false;
    }
    size_t p = strlen(prefix);
    return strncmp(text, prefix, p) == 0;
}

static bool ab_digit(char c) {
    return c >= '0' && c <= '9';
}

int32_t ab_natural_cmp(const char* a, const char* b) {
    if (a == NULL) {
        a = "";
    }
    if (b == NULL) {
        b = "";
    }
    size_t i = 0;
    size_t j = 0;
    while (a[i] != '\0' && b[j] != '\0') {
        if (ab_digit(a[i]) && ab_digit(b[j])) {
            size_t i0 = i;
            size_t j0 = j;
            while (a[i] == '0') {
                ++i;
            }
            while (b[j] == '0') {
                ++j;
            }
            size_t ia = i;
            size_t jb = j;
            while (ab_digit(a[i])) {
                ++i;
            }
            while (ab_digit(b[j])) {
                ++j;
            }
            size_t la = i - ia;
            size_t lb = j - jb;
            if (la != lb) {
                return la < lb ? -1 : 1;
            }
            for (size_t k = 0; k < la; ++k) {
                if (a[ia + k] != b[jb + k]) {
                    return a[ia + k] < b[jb + k] ? -1 : 1;
                }
            }
            size_t ra = i - i0;
            size_t rb = j - j0;
            if (ra != rb) {
                return ra < rb ? -1 : 1;
            }
            continue;
        }
        unsigned char ca = ab_lower((unsigned char)a[i]);
        unsigned char cb = ab_lower((unsigned char)b[j]);
        if (ca != cb) {
            return ca < cb ? -1 : 1;
        }
        ++i;
        ++j;
    }
    if (a[i] == '\0' && b[j] == '\0') {
        return 0;
    }
    return a[i] == '\0' ? -1 : 1;
}

uint32_t ab_hash(const char* text) {
    uint32_t h = 2166136261u;
    if (text != NULL) {
        while (*text != '\0') {
            h ^= (unsigned char)*text++;
            h *= 16777619u;
        }
    }
    return h;
}

static char* ab_put_uint(char* p, uint32_t value) {
    char tmp[10];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value != 0 && n < 10);
    while (n > 0) {
        *p++ = tmp[--n];
    }
    return p;
}

void ab_u32_buf(uint32_t value, char* out, size_t cap) {
    if (out == NULL || cap == 0) {
        return;
    }
    char tmp[12];
    char* p = ab_put_uint(tmp, value);
    *p = '\0';
    ab_copy(out, cap, tmp);
}

void ab_i32_buf(int32_t value, char* out, size_t cap) {
    if (out == NULL || cap == 0) {
        return;
    }
    if (value < 0) {
        char tmp[12];
        size_t n = 0;
        tmp[n++] = '-';
        uint32_t mag = (uint32_t)(-(int64_t)value);
        char* p = ab_put_uint(tmp + n, mag);
        *p = '\0';
        ab_copy(out, cap, tmp);
        return;
    }
    ab_u32_buf((uint32_t)value, out, cap);
}

void ab_fmt_time(char* out, size_t cap, uint32_t ms) {
    if (out == NULL || cap == 0) {
        return;
    }
    uint32_t total = ms / 1000u;
    uint32_t hours = total / 3600u;
    uint32_t minutes = (total % 3600u) / 60u;
    uint32_t seconds = total % 60u;
    char tmp[20];
    char* p = tmp;
    if (hours > 0) {
        p = ab_put_uint(p, hours);
        *p++ = ':';
        *p++ = (char)('0' + (minutes / 10u));
        *p++ = (char)('0' + (minutes % 10u));
    } else {
        p = ab_put_uint(p, minutes);
    }
    *p++ = ':';
    *p++ = (char)('0' + (seconds / 10u));
    *p++ = (char)('0' + (seconds % 10u));
    *p = '\0';
    ab_copy(out, cap, tmp);
}

bool ab_valid_id(const char* text) {
    if (text == NULL || text[0] == '\0') {
        return false;
    }
    size_t n = 0;
    for (const char* p = text; *p != '\0'; ++p, ++n) {
        if (n >= AB_BOOK_ID_MAX) {
            return false;
        }
        char c = *p;
        bool alnum = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (n == 0) {
            if (!alnum) {
                return false;
            }
        } else if (!(alnum || c == '.' || c == '_' || c == '-')) {
            return false;
        }
    }
    return n > 0;
}

bool ab_valid_rel_path(const char* path, bool require_mp3) {
    if (path == NULL || path[0] == '\0') {
        return false;
    }
    size_t len = strlen(path);
    if (len > AB_PATH_MAX || path[0] == '/' || path[len - 1] == '/') {
        return false;
    }
    if (require_mp3 && !ab_ends_with_ci(path, ".mp3")) {
        return false;
    }
    size_t seg_start = 0;
    for (size_t i = 0; i <= len; ++i) {
        char c = path[i];
        if (c == '/' || c == '\0') {
            size_t seg = i - seg_start;
            if (seg == 0) {
                return false;
            }
            if (seg == 1 && path[seg_start] == '.') {
                return false;
            }
            if (seg == 2 && path[seg_start] == '.' && path[seg_start + 1] == '.') {
                return false;
            }
            seg_start = i + 1;
            continue;
        }
        unsigned char u = (unsigned char)c;
        if (u < 0x20 || u == 0x7f || c == '\\' || c == ':' || c == '*' || c == '?' ||
            c == '"' || c == '<' || c == '>' || c == '|') {
            return false;
        }
    }
    return true;
}

const char* ab_base_name(const char* path) {
    if (path == NULL) {
        return "";
    }
    const char* base = path;
    for (const char* p = path; *p != '\0'; ++p) {
        if (*p == '/') {
            base = p + 1;
        }
    }
    return base;
}

void ab_warn_add(char* buf, size_t cap, const char* message) {
    if (buf == NULL || cap == 0 || message == NULL || message[0] == '\0') {
        return;
    }
    size_t have = strlen(buf);
    if (have > 0) {
        if (have + 2 >= cap) {
            return;
        }
        buf[have++] = ';';
        buf[have++] = ' ';
        buf[have] = '\0';
    }
    if (have < cap) {
        ab_copy(buf + have, cap - have, message);
    }
}

void ab_base_stem(const char* path, char* out, size_t cap) {
    if (out == NULL || cap == 0) {
        return;
    }
    ab_copy(out, cap, ab_base_name(path));
    char* dot = NULL;
    for (char* p = out; *p != '\0'; ++p) {
        if (*p == '.') {
            dot = p;
        }
    }
    if (dot != NULL && dot != out) {
        *dot = '\0';
    }
}
