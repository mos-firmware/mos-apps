/* wiki_text.c - see wiki_text.h. No libc beyond strlen/memcpy/memset. */
#include "wiki_text.h"

#include <stddef.h>
#include <string.h>

#include "wiki_types.h"

const WikiLang kWikiLangs[WIKI_LANG_COUNT] = {
    {"en", "English"}, {"de", "Deutsch"}, {"fr", "Francais"}, {"es", "Espanol"},
    {"it", "Italiano"}, {"ja", "Japanese"}, {"zh", "Chinese"},
};

int wt_len(const char* s) {
    return (s == NULL) ? 0 : (int)strlen(s);
}

void wt_copy(char* dst, int cap, const char* src) {
    if (dst == NULL || cap <= 0) {
        return;
    }
    int n = 0;
    if (src != NULL) {
        while (src[n] != '\0' && n < cap - 1) {
            dst[n] = src[n];
            ++n;
        }
    }
    dst[n] = '\0';
}

int wt_append(char* dst, int cap, int n, const char* src) {
    if (dst == NULL || cap <= 0) {
        return 0;
    }
    if (n < 0) {
        n = 0;
    }
    if (n > cap - 1) {
        n = cap - 1;
    }
    if (src != NULL) {
        while (*src != '\0' && n < cap - 1) {
            dst[n++] = *src++;
        }
    }
    dst[n] = '\0';
    return n;
}

int wt_append_char(char* dst, int cap, int n, char c) {
    if (dst == NULL || cap <= 0) {
        return 0;
    }
    if (n < 0) {
        n = 0;
    }
    if (n < cap - 1) {
        dst[n++] = c;
    }
    dst[n] = '\0';
    return n;
}

int wt_append_int(char* dst, int cap, int n, long long value) {
    char num[24];
    int at = 0;
    bool neg = value < 0;
    unsigned long long v = neg ? (unsigned long long)(-(value + 1)) + 1ull : (unsigned long long)value;
    if (v == 0) {
        num[at++] = '0';
    }
    while (v > 0 && at < (int)sizeof(num)) {
        num[at++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    }
    if (neg && at < (int)sizeof(num)) {
        num[at++] = '-';
    }
    while (at > 0) {
        n = wt_append_char(dst, cap, n, num[--at]);
    }
    return n;
}

int wt_append_hex8(char* dst, int cap, int n, uint32_t value) {
    static const char kHex[] = "0123456789abcdef";
    for (int shift = 28; shift >= 0; shift -= 4) {
        n = wt_append_char(dst, cap, n, kHex[(value >> shift) & 0xFu]);
    }
    return n;
}

bool wt_eq(const char* a, const char* b) {
    if (a == NULL || b == NULL) {
        return a == b;
    }
    return strcmp(a, b) == 0;
}

static char LowerAscii(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

bool wt_eq_ci(const char* a, const char* b) {
    if (a == NULL || b == NULL) {
        return a == b;
    }
    for (int i = 0;; ++i) {
        char ca = LowerAscii(a[i]);
        char cb = LowerAscii(b[i]);
        if (ca != cb) {
            return false;
        }
        if (ca == '\0') {
            return true;
        }
    }
}

bool wt_prefix(const char* s, const char* prefix) {
    if (s == NULL || prefix == NULL) {
        return false;
    }
    for (int i = 0; prefix[i] != '\0'; ++i) {
        if (s[i] != prefix[i]) {
            return false;
        }
    }
    return true;
}

bool wt_contains(const char* s, const char* needle) {
    if (s == NULL || needle == NULL || needle[0] == '\0') {
        return false;
    }
    int nl = wt_len(needle);
    for (const char* p = s; *p != '\0'; ++p) {
        if (strncmp(p, needle, (size_t)nl) == 0) {
            return true;
        }
    }
    return false;
}

bool wt_contains_ci(const char* s, const char* needle) {
    if (s == NULL || needle == NULL || needle[0] == '\0') {
        return false;
    }
    int nl = wt_len(needle);
    for (const char* p = s; *p != '\0'; ++p) {
        int i = 0;
        while (i < nl && p[i] != '\0' && LowerAscii(p[i]) == LowerAscii(needle[i])) {
            ++i;
        }
        if (i == nl) {
            return true;
        }
    }
    return false;
}

void wt_trim(char* s) {
    if (s == NULL) {
        return;
    }
    int n = wt_len(s);
    int start = 0;
    while (start < n && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    int end = n;
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' ||
                           s[end - 1] == '\n')) {
        --end;
    }
    if (start > 0) {
        int w = 0;
        for (int i = start; i < end; ++i) {
            s[w++] = s[i];
        }
        s[w] = '\0';
    } else {
        s[end] = '\0';
    }
}

void wt_itoa(long long value, char* out) {
    char num[24];
    int at = 0;
    bool neg = value < 0;
    unsigned long long v = neg ? (unsigned long long)(-(value + 1)) + 1ull : (unsigned long long)value;
    if (v == 0) {
        num[at++] = '0';
    }
    while (v > 0 && at < (int)sizeof(num) - 1) {
        num[at++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    }
    int w = 0;
    if (neg) {
        out[w++] = '-';
    }
    while (at > 0) {
        out[w++] = num[--at];
    }
    out[w] = '\0';
}

int wt_parse_int(const char* s, int fallback) {
    long long v = wt_parse_i64(s, (long long)fallback);
    if (v > 1000000000LL) {
        v = 1000000000LL;
    }
    if (v < -1000000000LL) {
        v = -1000000000LL;
    }
    return (int)v;
}

long long wt_parse_i64(const char* s, long long fallback) {
    if (s == NULL) {
        return fallback;
    }
    while (*s == ' ' || *s == '\t') {
        ++s;
    }
    bool neg = false;
    if (*s == '-') {
        neg = true;
        ++s;
    }
    if (*s < '0' || *s > '9') {
        return fallback;
    }
    long long v = 0;
    while (*s >= '0' && *s <= '9') {
        if (v > (9223372036854775807LL - (*s - '0')) / 10) {
            break; /* saturate, do not wrap */
        }
        v = v * 10 + (*s - '0');
        ++s;
    }
    return neg ? -v : v;
}

/* ------------------------------------------------------------ HTML decoding */

static int PutUtf8(unsigned cp, char* out, int cap, int at) {
    if (cp < 0x80u) {
        if (at + 1 < cap) {
            out[at++] = (char)cp;
        }
    } else if (cp < 0x800u) {
        if (at + 2 < cap) {
            out[at++] = (char)(0xC0u | (cp >> 6));
            out[at++] = (char)(0x80u | (cp & 0x3Fu));
        }
    } else if (cp < 0x10000u) {
        if (at + 3 < cap) {
            out[at++] = (char)(0xE0u | (cp >> 12));
            out[at++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
            out[at++] = (char)(0x80u | (cp & 0x3Fu));
        }
    } else if (at + 4 < cap) {
        out[at++] = (char)(0xF0u | (cp >> 18));
        out[at++] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        out[at++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[at++] = (char)(0x80u | (cp & 0x3Fu));
    }
    return at;
}

static int HexVal(char c) {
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

static bool NamedEntity(const char* name, char* piece, int* len) {
    struct Ent {
        const char* name;
        const char* utf8;
    };
    static const struct Ent kEnts[] = {
        {"amp", "&"},     {"lt", "<"},      {"gt", ">"},      {"quot", "\""},
        {"apos", "'"},    {"nbsp", " "},    {"ndash", "\xE2\x80\x93"},
        {"mdash", "\xE2\x80\x94"},          {"hellip", "\xE2\x80\xA6"},
        {"lsquo", "\xE2\x80\x98"},          {"rsquo", "\xE2\x80\x99"},
        {"ldquo", "\xE2\x80\x9C"},          {"rdquo", "\xE2\x80\x9D"},
        {"middot", "\xC2\xB7"},             {"bull", "\xE2\x80\xA2"},
        {"times", "\xC3\x97"},              {"copy", "\xC2\xA9"},
        {"deg", "\xC2\xB0"},
    };
    for (unsigned i = 0; i < sizeof(kEnts) / sizeof(kEnts[0]); ++i) {
        int n = wt_len(kEnts[i].name);
        if (strncmp(name, kEnts[i].name, (size_t)n) == 0) {
            int w = 0;
            for (const char* p = kEnts[i].utf8; *p != '\0' && w < 6; ++p) {
                piece[w++] = *p;
            }
            *len = w;
            return true;
        }
    }
    return false;
}

/* Decode one entity at p (p points at '&'). Returns bytes consumed (0 = not an
 * entity) and writes up to 4 UTF-8 bytes into piece. */
static int DecodeEntity(const char* p, char* piece, int* len) {
    *len = 0;
    if (p[0] != '&') {
        return 0;
    }
    if (p[1] == '#') {
        int i = 2;
        unsigned cp = 0;
        int digits = 0;
        if (p[i] == 'x' || p[i] == 'X') {
            ++i;
            while (p[i] != '\0' && HexVal(p[i]) >= 0 && digits < 7) {
                cp = cp * 16u + (unsigned)HexVal(p[i]);
                ++i;
                ++digits;
            }
        } else {
            while (p[i] >= '0' && p[i] <= '9' && digits < 8) {
                cp = cp * 10u + (unsigned)(p[i] - '0');
                ++i;
                ++digits;
            }
        }
        if (digits == 0 || p[i] != ';') {
            return 0;
        }
        if (cp == 0 || cp > 0x10FFFFu) {
            cp = '?';
        }
        int at = PutUtf8(cp, piece, 7, 0);
        *len = at;
        return i + 1;
    }
    int i = 1;
    while (p[i] != '\0' && p[i] != ';' && i < 12) {
        ++i;
    }
    if (p[i] != ';') {
        return 0;
    }
    char name[12];
    int n = i - 1;
    if (n <= 0 || n >= (int)sizeof(name)) {
        return 0;
    }
    for (int k = 0; k < n; ++k) {
        name[k] = p[1 + k];
    }
    name[n] = '\0';
    if (!NamedEntity(name, piece, len)) {
        return 0;
    }
    return i + 1;
}

int wt_html_strip(const char* in, char* out, int cap) {
    if (out == NULL || cap <= 0) {
        return 0;
    }
    out[0] = '\0';
    if (in == NULL) {
        return 0;
    }
    int at = 0;
    bool any = false;
    bool pending_space = false;
    char piece[8];
    for (const char* p = in; *p != '\0';) {
        if (*p == '<') {
            if (wt_prefix(p, "<br") || wt_prefix(p, "</p") || wt_prefix(p, "</div") ||
                wt_prefix(p, "</li")) {
                pending_space = true;
            }
            while (*p != '\0' && *p != '>') {
                ++p;
            }
            if (*p == '>') {
                ++p;
            }
            continue;
        }
        int used = 0;
        int plen = 0;
        if (*p == '&') {
            used = DecodeEntity(p, piece, &plen);
        }
        int n = (used > 0) ? plen : 1;
        if (used == 0) {
            piece[0] = *p;
        }
        for (int i = 0; i < n; ++i) {
            char c = piece[i];
            if (c == ' ' || c == '\n' || c == '\r' || c == '\t') {
                pending_space = true;
                continue;
            }
            if (pending_space && any) {
                at = wt_append_char(out, cap, at, ' ');
            }
            pending_space = false;
            at = wt_append_char(out, cap, at, c);
            any = true;
        }
        p += (used > 0) ? used : 1;
    }
    return at;
}

int wt_plain_text(const char* in, char* out, int cap) {
    if (out == NULL || cap <= 0) {
        return 0;
    }
    out[0] = '\0';
    if (in == NULL) {
        return 0;
    }
    int at = 0;
    char piece[8];
    for (const char* p = in; *p != '\0';) {
        if (*p == '<') {
            bool newline = wt_prefix(p, "<br") || wt_prefix(p, "</p") || wt_prefix(p, "</div");
            while (*p != '\0' && *p != '>') {
                ++p;
            }
            if (*p == '>') {
                ++p;
            }
            if (newline && at > 0) {
                at = wt_append_char(out, cap, at, '\n');
            }
            continue;
        }
        int used = 0;
        int plen = 0;
        if (*p == '&') {
            used = DecodeEntity(p, piece, &plen);
        }
        int n = (used > 0) ? plen : 1;
        if (used == 0) {
            piece[0] = *p;
        }
        for (int i = 0; i < n; ++i) {
            char c = piece[i];
            if (c == '\r') {
                continue;
            }
            if (c == '\t') {
                c = ' ';
            }
            if (c == '\n') {
                /* trim trailing space, then allow at most one blank line */
                while (at > 0 && out[at - 1] == ' ') {
                    --at;
                }
                int run = 0;
                for (int k = at - 1; k >= 0 && out[k] == '\n'; --k) {
                    ++run;
                }
                if (at > 0 && run < 2) {
                    at = wt_append_char(out, cap, at, '\n');
                }
                continue;
            }
            if (c == ' ') {
                if (at == 0 || out[at - 1] == ' ' || out[at - 1] == '\n') {
                    continue;
                }
                at = wt_append_char(out, cap, at, ' ');
                continue;
            }
            at = wt_append_char(out, cap, at, c);
        }
        p += (used > 0) ? used : 1;
    }
    while (at > 0 && (out[at - 1] == ' ' || out[at - 1] == '\n')) {
        --at;
    }
    out[at] = '\0';
    return at;
}

int wt_plain_inplace(char* s) {
    if (s == NULL) {
        return 0;
    }
    int r = 0; /* read index */
    int w = 0; /* write index */
    char piece[8];
    while (s[r] != '\0') {
        if (s[r] == '<') {
            bool newline = wt_prefix(s + r, "<br") || wt_prefix(s + r, "</p") || wt_prefix(s + r, "</div");
            while (s[r] != '\0' && s[r] != '>') {
                ++r;
            }
            if (s[r] == '>') {
                ++r;
            }
            if (newline && w > 0) {
                s[w++] = '\n';
            }
            continue;
        }
        int used = 0;
        int plen = 0;
        if (s[r] == '&') {
            used = DecodeEntity(s + r, piece, &plen);
        }
        int n = (used > 0) ? plen : 1;
        if (used == 0) {
            piece[0] = s[r];
        }
        for (int i = 0; i < n; ++i) {
            char c = piece[i];
            if (c == '\r') {
                continue;
            }
            if (c == '\t') {
                c = ' ';
            }
            if (c == '\n') {
                while (w > 0 && s[w - 1] == ' ') {
                    --w;
                }
                int run = 0;
                for (int k = w - 1; k >= 0 && s[k] == '\n'; --k) {
                    ++run;
                }
                if (w > 0 && run < 2) {
                    s[w++] = '\n';
                }
                continue;
            }
            if (c == ' ') {
                if (w == 0 || s[w - 1] == ' ' || s[w - 1] == '\n') {
                    continue;
                }
                s[w++] = ' ';
                continue;
            }
            s[w++] = c;
        }
        r += (used > 0) ? used : 1;
    }
    while (w > 0 && (s[w - 1] == ' ' || s[w - 1] == '\n')) {
        --w;
    }
    s[w] = '\0';
    return w;
}

int wt_url_encode(const char* in, char* out, int cap) {
    if (out == NULL || cap <= 0) {
        return 0;
    }
    out[0] = '\0';
    if (in == NULL) {
        return 0;
    }
    static const char kHex[] = "0123456789ABCDEF";
    int at = 0;
    for (const unsigned char* p = (const unsigned char*)in; *p != 0; ++p) {
        unsigned char c = *p;
        bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                     c == '-' || c == '_' || c == '.' || c == '~';
        if (plain) {
            at = wt_append_char(out, cap, at, (char)c);
        } else {
            at = wt_append_char(out, cap, at, '%');
            at = wt_append_char(out, cap, at, kHex[(c >> 4) & 0xF]);
            at = wt_append_char(out, cap, at, kHex[c & 0xF]);
        }
    }
    return at;
}

void wt_date(int32_t epoch, char* out, int cap) {
    if (out == NULL || cap <= 0) {
        return;
    }
    if (epoch <= 0) {
        wt_copy(out, cap, "unknown");
        return;
    }
    /* Howard Hinnant's civil-from-days, 1970-01-01 = day 0. */
    int64_t days = (int64_t)epoch / 86400;
    int64_t z = days + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    int64_t d = doy - (153 * mp + 2) / 5 + 1;
    int64_t m = mp + (mp < 10 ? 3 : -9);
    y += (m <= 2);
    int n = 0;
    n = wt_append_int(out, cap, n, y);
    n = wt_append_char(out, cap, n, '-');
    if (m < 10) {
        n = wt_append_char(out, cap, n, '0');
    }
    n = wt_append_int(out, cap, n, m);
    n = wt_append_char(out, cap, n, '-');
    if (d < 10) {
        n = wt_append_char(out, cap, n, '0');
    }
    n = wt_append_int(out, cap, n, d);
}

uint32_t wt_hash32(const char* s) {
    uint32_t h = 2166136261u;
    if (s == NULL) {
        return h;
    }
    for (const unsigned char* p = (const unsigned char*)s; *p != 0; ++p) {
        h ^= (uint32_t)(*p);
        h *= 16777619u;
    }
    return h;
}

void wt_sanitize_line(char* s) {
    if (s == NULL) {
        return;
    }
    for (int i = 0; s[i] != '\0'; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c == 0x7F || c == '|') {
            s[i] = ' ';
        }
    }
}
