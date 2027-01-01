/*
 * mp3player — pure helpers: strings, sizes, clock text and the dir_list JSON
 * parser. No allocation, no file access and no host calls, which keeps the
 * app identical on the device and in the host test.
 */
#include "mp3_util.h"

/* ------------------------------------------------------------- strings */

static bool AsciiLower(char c) { return c >= 'A' && c <= 'Z'; }

static char Lower(char c) { return AsciiLower(c) ? (char)(c + 32) : c; }

int32_t mp3_strlen(const char* s) {
    int32_t n = 0;
    if (s == NULL) {
        return 0;
    }
    while (s[n] != '\0') {
        ++n;
    }
    return n;
}

void mp3_copy(char* dst, int32_t cap, const char* src) {
    int32_t i = 0;
    if (dst == NULL || cap <= 0) {
        return;
    }
    if (src != NULL) {
        while (src[i] != '\0' && i < cap - 1) {
            dst[i] = src[i];
            ++i;
        }
    }
    dst[i] = '\0';
}

void mp3_append(char* dst, int32_t cap, const char* src) {
    int32_t at;
    if (dst == NULL || cap <= 0 || src == NULL) {
        return;
    }
    at = mp3_strlen(dst);
    while (*src != '\0' && at < cap - 1) {
        dst[at++] = *src++;
    }
    dst[at] = '\0';
}

void mp3_append_ch(char* dst, int32_t cap, char c) {
    int32_t at;
    if (dst == NULL || cap <= 0) {
        return;
    }
    at = mp3_strlen(dst);
    if (at >= cap - 1) {
        return;
    }
    dst[at] = c;
    dst[at + 1] = '\0';
}

void mp3_append_int(char* dst, int32_t cap, int32_t value) {
    char digits[16];
    int32_t n = 0;
    bool negative = value < 0;
    uint32_t v = negative ? (uint32_t)(-(value + 1)) + 1u : (uint32_t)value;
    if (dst == NULL || cap <= 0) {
        return;
    }
    do {
        digits[n++] = (char)('0' + (int32_t)(v % 10u));
        v /= 10u;
    } while (v > 0u && n < (int32_t)sizeof(digits));
    if (negative) {
        mp3_append_ch(dst, cap, '-');
    }
    while (n > 0) {
        mp3_append_ch(dst, cap, digits[--n]);
    }
}

bool mp3_eq(const char* a, const char* b) {
    int32_t i = 0;
    if (a == NULL || b == NULL) {
        return a == b;
    }
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) {
            return false;
        }
        ++i;
    }
    return a[i] == b[i];
}

bool mp3_starts_with(const char* s, const char* prefix) {
    if (s == NULL || prefix == NULL) {
        return false;
    }
    while (*prefix != '\0') {
        if (*s != *prefix) {
            return false;
        }
        ++s;
        ++prefix;
    }
    return true;
}

bool mp3_ends_with_ci(const char* s, const char* suffix) {
    int32_t ls;
    int32_t lf;
    if (s == NULL || suffix == NULL) {
        return false;
    }
    ls = mp3_strlen(s);
    lf = mp3_strlen(suffix);
    if (lf > ls) {
        return false;
    }
    for (int32_t i = 0; i < lf; ++i) {
        if (Lower(s[ls - lf + i]) != Lower(suffix[i])) {
            return false;
        }
    }
    return true;
}

const char* mp3_basename(const char* path) {
    const char* base = path;
    if (path == NULL) {
        return "";
    }
    for (const char* p = path; *p != '\0'; ++p) {
        if (*p == '/' || *p == '\\') {
            base = p + 1;
        }
    }
    return base;
}

bool mp3_is_hidden(const char* name) {
    return name == NULL || name[0] == '\0' || name[0] == '.' || name[0] == '~';
}

bool mp3_is_mp3(const char* name) {
    const char* base = mp3_basename(name);
    if (mp3_is_hidden(base)) {
        return false;
    }
    return mp3_ends_with_ci(base, ".mp3");
}

void mp3_stem(const char* name, char* out, int32_t cap) {
    int32_t n;
    if (out == NULL || cap <= 0) {
        return;
    }
    mp3_copy(out, cap, mp3_basename(name));
    n = mp3_strlen(out);
    if (n > 4 && mp3_ends_with_ci(out, ".mp3")) {
        out[n - 4] = '\0';
    }
    for (int32_t i = 0; out[i] != '\0'; ++i) {
        if (out[i] == '_') {
            out[i] = ' ';
        }
    }
    mp3_utf8_trim(out);
}

static int32_t U8Len(unsigned char c) {
    if (c < 0x80) {
        return 1;
    }
    if ((c & 0xE0) == 0xC0) {
        return 2;
    }
    if ((c & 0xF0) == 0xE0) {
        return 3;
    }
    if ((c & 0xF8) == 0xF0) {
        return 4;
    }
    return 1;
}

static int32_t U8Step(const char* s, int32_t at, int32_t len) {
    int32_t n = U8Len((unsigned char)s[at]);
    if (at + n > len) {
        return len - at;
    }
    return n;
}

int32_t mp3_utf8_trim(char* s) {
    int32_t len = mp3_strlen(s);
    while (len > 0) {
        int32_t back = 1;
        while (back <= 4 && back <= len && ((unsigned char)s[len - back] & 0xC0) == 0x80) {
            ++back;
        }
        if (back > 4 || back > len) {
            len -= 1;
            continue;
        }
        int32_t need = U8Len((unsigned char)s[len - back]);
        if (need == back) {
            break;
        }
        len -= back;
    }
    s[len] = '\0';
    return len;
}

int32_t mp3_clip(const char* src, char* dst, int32_t cap, int32_t max_chars) {
    int32_t at = 0;
    int32_t chars = 0;
    int32_t len;
    bool clipped = false;
    if (dst == NULL || cap <= 0) {
        return 0;
    }
    if (src == NULL) {
        src = "";
    }
    len = mp3_strlen(src);
    while (at < len && chars < max_chars && at < cap - 1) {
        int32_t step = U8Step(src, at, len);
        if (at + step > cap - 1) {
            clipped = true;
            break;
        }
        for (int32_t i = 0; i < step; ++i) {
            dst[at + i] = src[at + i];
        }
        at += step;
        ++chars;
    }
    if (at < len) {
        clipped = true;
    }
    if (clipped && at + 3 <= cap - 1) {
        dst[at++] = '.';
        dst[at++] = '.';
        dst[at++] = '.';
    }
    dst[at] = '\0';
    return at;
}

void mp3_join(char* out, int32_t cap, const char* folder, const char* name) {
    if (out == NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    if (folder != NULL && folder[0] != '\0') {
        mp3_copy(out, cap, folder);
        if (out[mp3_strlen(out) - 1] != '/') {
            mp3_append_ch(out, cap, '/');
        }
    }
    mp3_append(out, cap, name != NULL ? name : "");
}

bool mp3_split_root(const char* folder, char* base, int32_t cap) {
    int32_t user_len = mp3_strlen(MP3_USER_ROOT);
    int32_t app_len = mp3_strlen(MP3_APP_ROOT);
    if (folder == NULL || base == NULL || cap <= 0) {
        return false;
    }
    if (mp3_starts_with(folder, MP3_USER_ROOT) &&
        (folder[user_len] == '\0' || folder[user_len] == '/')) {
        mp3_copy(base, cap, MP3_USER_ROOT);
        return true;
    }
    if (mp3_starts_with(folder, MP3_APP_ROOT) &&
        (folder[app_len] == '\0' || folder[app_len] == '/')) {
        mp3_copy(base, cap, MP3_APP_ROOT);
        return true;
    }
    return false;
}

int32_t mp3_depth(const char* folder) {
    char base[MP3_FOLDER_MAX];
    int32_t depth = 0;
    int32_t n;
    if (!mp3_split_root(folder, base, (int32_t)sizeof(base))) {
        return 0;
    }
    n = mp3_strlen(base);
    for (const char* p = folder + n; *p != '\0'; ++p) {
        if (*p == '/' && p[1] != '\0') {
            ++depth;
        }
    }
    return depth;
}

/* ---------------------------------------------------------- formatting */

void mp3_format_size(int64_t bytes, char* out, int32_t cap) {
    char digits[24];
    if (out == NULL || cap <= 0) {
        return;
    }
    if (bytes < 0) {
        bytes = 0;
    }
    out[0] = '\0';
    if (bytes < 1024) {
        digits[0] = '\0';
        mp3_append_int(digits, (int32_t)sizeof(digits), (int32_t)bytes);
        mp3_copy(out, cap, digits);
        mp3_append(out, cap, " B");
        return;
    }
    {
        int64_t whole;
        int32_t tenths;
        if (bytes < 1024 * 1024) {
            whole = bytes / 1024;
            tenths = (int32_t)(((bytes % 1024) * 10) / 1024);
            digits[0] = '\0';
            mp3_append_int(digits, (int32_t)sizeof(digits), (int32_t)whole);
            mp3_copy(out, cap, digits);
            mp3_append_ch(out, cap, '.');
            mp3_append_int(out, cap, tenths);
            mp3_append(out, cap, " KB");
        } else {
            whole = bytes / (1024 * 1024);
            tenths = (int32_t)(((bytes % (1024 * 1024)) * 10) / (1024 * 1024));
            digits[0] = '\0';
            mp3_append_int(digits, (int32_t)sizeof(digits), (int32_t)whole);
            mp3_copy(out, cap, digits);
            mp3_append_ch(out, cap, '.');
            mp3_append_int(out, cap, tenths);
            mp3_append(out, cap, " MB");
        }
    }
}

void mp3_format_time(uint32_t ms, char* out, int32_t cap) {
    uint32_t total = ms / 1000u;
    uint32_t hours = total / 3600u;
    uint32_t minutes = (total / 60u) % 60u;
    uint32_t seconds = total % 60u;
    if (out == NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    if (hours > 0) {
        mp3_append_int(out, cap, (int32_t)hours);
        mp3_append_ch(out, cap, ':');
        if (minutes < 10) {
            mp3_append_ch(out, cap, '0');
        }
    }
    mp3_append_int(out, cap, (int32_t)minutes);
    mp3_append_ch(out, cap, ':');
    if (seconds < 10) {
        mp3_append_ch(out, cap, '0');
    }
    mp3_append_int(out, cap, (int32_t)seconds);
}

int32_t mp3_parse_int(const char* s, int32_t fallback) {
    int32_t v = 0;
    bool negative = false;
    bool any = false;
    if (s == NULL) {
        return fallback;
    }
    while (*s == ' ' || *s == '\t') {
        ++s;
    }
    if (*s == '-') {
        negative = true;
        ++s;
    } else if (*s == '+') {
        ++s;
    }
    while (*s >= '0' && *s <= '9') {
        if (v > 200000000) {
            return fallback;
        }
        v = v * 10 + (*s - '0');
        ++s;
        any = true;
    }
    if (!any) {
        return fallback;
    }
    return negative ? -v : v;
}

/* ----------------------------------------------------- dir_list parser */

static int32_t SkipWs(const char* s, int32_t len, int32_t at) {
    while (at < len) {
        char c = s[at];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ++at;
        } else {
            break;
        }
    }
    return at;
}

static int32_t Hex4(const char* s, int32_t at, int32_t len, uint32_t* out) {
    uint32_t v = 0;
    if (at + 4 > len) {
        return -1;
    }
    for (int32_t i = 0; i < 4; ++i) {
        char c = s[at + i];
        uint32_t d;
        if (c >= '0' && c <= '9') {
            d = (uint32_t)(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            d = (uint32_t)(c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            d = (uint32_t)(c - 'A' + 10);
        } else {
            return -1;
        }
        v = (v << 4) | d;
    }
    *out = v;
    return 4;
}

static int32_t Utf8Write(uint32_t cp, char* out, int32_t cap) {
    if (cp == 0u || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
        return -1;
    }
    if (cp < 0x80u) {
        if (cap < 1) {
            return -1;
        }
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800u) {
        if (cap < 2) {
            return -1;
        }
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3Fu));
        return 2;
    }
    if (cp < 0x10000u) {
        if (cap < 3) {
            return -1;
        }
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3Fu));
        out[2] = (char)(0x80 | (cp & 0x3Fu));
        return 3;
    }
    if (cap < 4) {
        return -1;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3Fu));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3Fu));
    out[3] = (char)(0x80 | (cp & 0x3Fu));
    return 4;
}

/* at points after the opening quote; returns the index after the closing quote. */
static int32_t ReadString(const char* s, int32_t len, int32_t at, char* out, int32_t cap) {
    int32_t w = 0;
    if (out == NULL || cap <= 0) {
        return -1;
    }
    out[0] = '\0';
    while (at < len) {
        unsigned char c = (unsigned char)s[at++];
        if (c == '"') {
            out[w] = '\0';
            return at;
        }
        if (c == '\\') {
            char esc;
            if (at >= len) {
                break;
            }
            esc = s[at++];
            if (esc == 'u') {
                uint32_t cp;
                int32_t used = Hex4(s, at, len, &cp);
                if (used < 0) {
                    break;
                }
                at += used;
                if (cp >= 0xD800u && cp <= 0xDBFFu) {
                    uint32_t low;
                    if (at + 6 <= len && s[at] == '\\' && s[at + 1] == 'u' &&
                        Hex4(s, at + 2, len, &low) == 4 && low >= 0xDC00u && low <= 0xDFFFu) {
                        cp = 0x10000u + ((cp - 0xD800u) << 10) + (low - 0xDC00u);
                        at += 6;
                    }
                }
                {
                    char tmp[4];
                    int32_t n = Utf8Write(cp, tmp, (int32_t)sizeof(tmp));
                    if (n > 0 && w + n < cap) {
                        for (int32_t i = 0; i < n; ++i) {
                            out[w++] = tmp[i];
                        }
                    }
                }
                continue;
            }
            if (esc == 'n') {
                c = '\n';
            } else if (esc == 'r') {
                c = '\r';
            } else if (esc == 't') {
                c = '\t';
            } else if (esc == 'b') {
                c = '\b';
            } else if (esc == 'f') {
                c = '\f';
            } else {
                c = (unsigned char)esc;
            }
        }
        if (w < cap - 1) {
            out[w++] = (char)c;
        }
    }
    out[w] = '\0';
    return -1;
}

/* Finds `"key"` in [at,end); returns the index after the closing quote or -1. */
static int32_t FindKey(const char* s, int32_t at, int32_t end, const char* key) {
    int32_t kl = mp3_strlen(key);
    for (int32_t i = at; i + kl + 2 <= end; ++i) {
        if (s[i] != '"') {
            continue;
        }
        int32_t k = 0;
        while (k < kl && s[i + 1 + k] == key[k]) {
            ++k;
        }
        if (k == kl && s[i + 1 + kl] == '"') {
            return i + kl + 2;
        }
    }
    return -1;
}

/* Index of the '}' closing the object opened at `at`, honouring strings. */
static int32_t ObjectEnd(const char* s, int32_t len, int32_t at) {
    bool in_string = false;
    bool escape = false;
    for (int32_t i = at; i < len; ++i) {
        char c = s[i];
        if (in_string) {
            if (escape) {
                escape = false;
            } else if (c == '\\') {
                escape = true;
            } else if (c == '"') {
                in_string = false;
            }
            continue;
        }
        if (c == '"') {
            in_string = true;
        } else if (c == '}') {
            return i;
        }
    }
    return -1;
}

static bool ParseObject(const char* s, int32_t at, int32_t end, mp3_dirent_t* out) {
    int32_t p = FindKey(s, at, end, "name");
    if (p < 0) {
        return false;
    }
    p = SkipWs(s, end, p);
    if (p >= end || s[p] != ':') {
        return false;
    }
    p = SkipWs(s, end, p + 1);
    if (p >= end || s[p] != '"') {
        return false;
    }
    if (ReadString(s, end, p + 1, out->name, (int32_t)sizeof(out->name)) < 0) {
        return false;
    }
    out->is_dir = false;
    out->size = 0;

    p = FindKey(s, at, end, "type");
    if (p >= 0) {
        char value[16];
        p = SkipWs(s, end, p);
        if (p < end && s[p] == ':') {
            p = SkipWs(s, end, p + 1);
            if (p < end && s[p] == '"' &&
                ReadString(s, end, p + 1, value, (int32_t)sizeof(value)) > 0) {
                out->is_dir = mp3_eq(value, "dir") || mp3_eq(value, "directory");
            }
        }
    } else {
        p = FindKey(s, at, end, "dir");
        if (p >= 0) {
            p = SkipWs(s, end, p);
            if (p < end && s[p] == ':' && SkipWs(s, end, p + 1) + 4 <= end) {
                p = SkipWs(s, end, p + 1);
                out->is_dir = s[p] == 't' && s[p + 1] == 'r' && s[p + 2] == 'u' &&
                              s[p + 3] == 'e';
            }
        }
    }

    p = FindKey(s, at, end, "size");
    if (p >= 0) {
        int64_t size = 0;
        bool any = false;
        p = SkipWs(s, end, p);
        if (p < end && s[p] == ':') {
            p = SkipWs(s, end, p + 1);
            while (p < end && s[p] >= '0' && s[p] <= '9') {
                if (size < 1000000000000LL) {
                    size = size * 10 + (s[p] - '0');
                }
                ++p;
                any = true;
            }
            if (any) {
                out->size = size;
            }
        }
    }
    return out->name[0] != '\0';
}

int32_t mp3_dir_parse(const char* json, int32_t len, mp3_dirent_t* out, int32_t max,
                      bool* truncated) {
    int32_t at = 0;
    int32_t count = 0;
    bool more = false;
    if (truncated != NULL) {
        *truncated = false;
    }
    if (json == NULL || len <= 0 || out == NULL || max <= 0) {
        return 0;
    }
    while (at < len && json[at] != '[') {
        ++at;
    }
    if (at >= len) {
        return -1;
    }
    ++at;
    for (;;) {
        at = SkipWs(json, len, at);
        if (at >= len) {
            break;
        }
        if (json[at] == ']') {
            break;
        }
        if (json[at] != '{') {
            ++at;
            continue;
        }
        {
            int32_t end = ObjectEnd(json, len, at);
            if (end < 0) {
                break;
            }
            mp3_dirent_t parsed;
            if (ParseObject(json, at, end, &parsed)) {
                if (count < max) {
                    out[count] = parsed;
                } else {
                    more = true;
                }
                ++count;
            }
            at = end + 1;
        }
    }
    if (count > max) {
        count = max;
    }
    if (truncated != NULL) {
        *truncated = more;
    }
    return count;
}
