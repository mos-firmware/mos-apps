/*
 * Read later — text helpers. See rl_text.h for the file format.
 *
 * Everything here is pure: buffers in, buffers out, no allocation and no
 * calls outside the compiler-emitted memcpy/memset (which the runtime
 * exports). That keeps it identical on the device, the simulator and the
 * host test.
 */
#include "rl_text.h"

/* ------------------------------------------------------------- strings */

static bool IsSpace(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

static bool IsUpper(unsigned char c) { return c >= 'A' && c <= 'Z'; }

static unsigned char Lower(unsigned char c) {
    return IsUpper(c) ? (unsigned char)(c + 32) : c;
}

int32_t rl_strlen(const char* s) {
    int32_t n = 0;
    if (s == NULL) {
        return 0;
    }
    while (s[n] != '\0') {
        ++n;
    }
    return n;
}

void rl_copy(char* dst, int32_t cap, const char* src) {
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

void rl_append(char* dst, int32_t cap, const char* src) {
    int32_t at = rl_strlen(dst);
    if (dst == NULL || cap <= 0 || src == NULL) {
        return;
    }
    while (*src != '\0' && at < cap - 1) {
        dst[at++] = *src++;
    }
    dst[at] = '\0';
}

void rl_append_ch(char* dst, int32_t cap, char c) {
    int32_t at = rl_strlen(dst);
    if (dst == NULL || cap <= 0 || at >= cap - 1) {
        return;
    }
    dst[at] = c;
    dst[at + 1] = '\0';
}

void rl_append_i64(char* dst, int32_t cap, int64_t value) {
    char digits[24];
    int32_t n = 0;
    bool negative = value < 0;
    uint64_t v = negative ? (uint64_t)(-(value + 1)) + 1u : (uint64_t)value;
    if (dst == NULL || cap <= 0) {
        return;
    }
    do {
        digits[n++] = (char)('0' + (int32_t)(v % 10u));
        v /= 10u;
    } while (v > 0u && n < (int32_t)sizeof(digits));
    if (negative) {
        rl_append_ch(dst, cap, '-');
    }
    while (n > 0) {
        rl_append_ch(dst, cap, digits[--n]);
    }
}

void rl_append_int(char* dst, int32_t cap, int32_t value) {
    rl_append_i64(dst, cap, (int64_t)value);
}

bool rl_starts_with(const char* s, const char* prefix) {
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

bool rl_starts_with_ci(const char* s, const char* prefix) {
    if (s == NULL || prefix == NULL) {
        return false;
    }
    while (*prefix != '\0') {
        if (Lower((unsigned char)*s) != Lower((unsigned char)*prefix)) {
            return false;
        }
        ++s;
        ++prefix;
    }
    return true;
}

bool rl_ends_with(const char* s, const char* suffix) {
    int32_t ls;
    int32_t lf;
    if (s == NULL || suffix == NULL) {
        return false;
    }
    ls = rl_strlen(s);
    lf = rl_strlen(suffix);
    if (lf > ls) {
        return false;
    }
    return rl_starts_with(s + (ls - lf), suffix);
}

const char* rl_basename(const char* path) {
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

bool rl_is_article_name(const char* name) {
    const char* base;
    if (name == NULL) {
        return false;
    }
    base = rl_basename(name);
    if (base[0] == '\0' || base[0] == '.') {
        return false;
    }
    return rl_ends_with(base, ".txt") || rl_ends_with(base, ".md");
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

/* Number of bytes the UTF-8 sequence starting at s occupies, clamped to len. */
static int32_t U8Step(const char* s, int32_t at, int32_t len) {
    int32_t n = U8Len((unsigned char)s[at]);
    if (at + n > len) {
        return len - at;
    }
    return n;
}

int32_t rl_utf8_trim(char* s) {
    int32_t len = rl_strlen(s);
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
            break; /* complete sequence at the end */
        }
        len -= back; /* drop the incomplete tail */
    }
    s[len] = '\0';
    return len;
}

int32_t rl_clip(const char* src, char* dst, int32_t cap, int32_t max_chars) {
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
    len = rl_strlen(src);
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
    clipped = clipped || at < len;
    dst[at] = '\0';
    if (clipped) {
        /* Prefer a word boundary, as long as most of the line survives. */
        int32_t last_space = -1;
        for (int32_t i = 0; dst[i] != '\0'; ++i) {
            if (dst[i] == ' ') {
                last_space = i;
            }
        }
        if (last_space > max_chars / 2) {
            dst[last_space] = '\0';
            at = last_space;
        }
        /* ASCII dots, not U+2026: the device font pack is not guaranteed to
         * carry typographic punctuation. */
        if (at + 3 > cap - 1) {
            at = rl_utf8_trim(dst);
            if (at > 0 && at + 3 > cap - 1) {
                at = 0;
            }
        }
        if (at + 3 <= cap - 1) {
            dst[at++] = '.';
            dst[at++] = '.';
            dst[at++] = '.';
            dst[at] = '\0';
        }
    }
    return at;
}

void rl_stem(const char* name, char* out, int32_t cap) {
    const char* base = rl_basename(name);
    int32_t len = rl_strlen(base);
    int32_t cut = len;
    if (len > 4 && (rl_ends_with(base, ".txt") || rl_ends_with(base, ".md") ||
                    rl_ends_with(base, ".TXT") || rl_ends_with(base, ".MD"))) {
        cut = len - 4;
    }
    if (cap <= 0) {
        return;
    }
    if (cut > cap - 1) {
        cut = cap - 1;
    }
    for (int32_t i = 0; i < cut; ++i) {
        out[i] = base[i];
    }
    out[cut] = '\0';
    rl_utf8_trim(out);
}

/* ------------------------------------------------------------- entities */

typedef struct {
    const char* name;
    const char* utf8;
} Entity;

static const Entity k_entities[] = {
    {"amp", "&"},      {"lt", "<"},       {"gt", ">"},       {"quot", "\""},
    {"apos", "'"},     {"nbsp", " "},     {"hellip", "\xE2\x80\xA6"},
    {"mdash", "\xE2\x80\x94"},            {"ndash", "\xE2\x80\x93"},
    {"lsquo", "\xE2\x80\x98"},            {"rsquo", "\xE2\x80\x99"},
    {"ldquo", "\xE2\x80\x9C"},            {"rdquo", "\xE2\x80\x9D"},
    {"bull", "\xE2\x80\xA2"}, {"copy", "\xC2\xA9"}, {"reg", "\xC2\xAE"},
    {"deg", "\xC2\xB0"},      {"middot", "\xC2\xB7"},
    {"times", "\xC3\x97"},    {"laquo", "\xC2\xAB"}, {"raquo", "\xC2\xBB"},
    {"eacute", "\xC3\xA9"},   {"egrave", "\xC3\xA8"}, {"agrave", "\xC3\xA0"},
    {"uuml", "\xC3\xBC"},     {"ouml", "\xC3\xB6"},   {"auml", "\xC3\xA4"},
    {"szlig", "\xC3\x9F"},    {"ccedil", "\xC3\xA7"},
};

static int32_t EncodeUtf8(uint32_t cp, char* out, int32_t cap) {
    if ((cp >= 0xD800u && cp <= 0xDFFFu) || cp == 0u || cp > 0x10FFFFu) {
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

/* at points at '&'. Returns bytes written and sets consumed, or -1. */
static int32_t DecodeEntity(const char* in, int32_t at, int32_t len, char* out, int32_t cap,
                            int32_t* consumed) {
    int32_t i = at + 1;
    int32_t end = -1;
    int32_t limit = at + 12;
    if (limit > len) {
        limit = len;
    }
    for (; i < limit; ++i) {
        if (in[i] == ';') {
            end = i;
            break;
        }
        if (!((in[i] >= 'a' && in[i] <= 'z') || (in[i] >= 'A' && in[i] <= 'Z') ||
              (in[i] >= '0' && in[i] <= '9') || in[i] == '#' || in[i] == 'x' || in[i] == 'X')) {
            return -1;
        }
    }
    if (end < 0 || end == at + 1) {
        return -1;
    }
    if (in[at + 1] == '#') {
        uint32_t cp = 0;
        int32_t p = at + 2;
        bool hex = false;
        if (p < end && (in[p] == 'x' || in[p] == 'X')) {
            hex = true;
            ++p;
        }
        if (p >= end) {
            return -1;
        }
        for (; p < end; ++p) {
            int32_t digit;
            char c = in[p];
            if (c >= '0' && c <= '9') {
                digit = c - '0';
            } else if (hex && c >= 'a' && c <= 'f') {
                digit = c - 'a' + 10;
            } else if (hex && c >= 'A' && c <= 'F') {
                digit = c - 'A' + 10;
            } else {
                return -1;
            }
            cp = cp * (hex ? 16u : 10u) + (uint32_t)digit;
            if (cp > 0x10FFFFu) {
                return -1;
            }
        }
        int32_t n = EncodeUtf8(cp, out, cap);
        if (n < 0) {
            return -1;
        }
        *consumed = end - at + 1;
        return n;
    }
    {
        int32_t name_len = end - (at + 1);
        for (int32_t e = 0; e < (int32_t)(sizeof(k_entities) / sizeof(k_entities[0])); ++e) {
            const char* name = k_entities[e].name;
            const char* value = k_entities[e].utf8;
            int32_t nl = rl_strlen(name);
            int32_t vl = rl_strlen(value);
            if (nl != name_len || vl > cap) {
                continue;
            }
            bool same = true;
            for (int32_t k = 0; k < nl; ++k) {
                if (Lower((unsigned char)in[at + 1 + k]) != (unsigned char)name[k]) {
                    same = false;
                    break;
                }
            }
            if (!same) {
                continue;
            }
            for (int32_t k = 0; k < vl; ++k) {
                out[k] = value[k];
            }
            *consumed = end - at + 1;
            return vl;
        }
    }
    return -1;
}

void rl_entity_decode(const char* in, char* out, int32_t cap) {
    int32_t at = 0;
    int32_t w = 0;
    int32_t len = rl_strlen(in);
    if (in == NULL || out == NULL || cap <= 0) {
        return;
    }
    while (at < len && w < cap - 1) {
        if (in[at] == '&') {
            char tmp[8];
            int32_t consumed = 0;
            int32_t n = DecodeEntity(in, at, len, tmp, (int32_t)sizeof(tmp), &consumed);
            if (n > 0 && w + n <= cap - 1) {
                for (int32_t i = 0; i < n; ++i) {
                    out[w++] = tmp[i];
                }
                at += consumed;
                continue;
            }
        }
        out[w++] = in[at++];
    }
    out[w] = '\0';
}

/* --------------------------------------------------------------- body */

static bool TagIs(const char* in, int32_t at, int32_t len, const char* name, bool closing) {
    int32_t p = at + 1;
    if (closing) {
        if (p >= len || in[p] != '/') {
            return false;
        }
        ++p;
    }
    int32_t n = rl_strlen(name);
    if (p + n > len) {
        return false;
    }
    for (int32_t i = 0; i < n; ++i) {
        if (Lower((unsigned char)in[p + i]) != (unsigned char)name[i]) {
            return false;
        }
    }
    p += n;
    return p < len && (in[p] == '>' || in[p] == ' ' || in[p] == '/' || in[p] == '\t');
}

int32_t rl_prepare_body(const char* in, int32_t len, char* out, int32_t cap) {
    int32_t r = 0;
    int32_t w = 0;
    int32_t newlines = 0;

    if (out == NULL || cap <= 0) {
        return 0;
    }
    if (in == NULL || len < 0) {
        len = 0;
    }

    while (r < len && w < cap - 1) {
        unsigned char c = (unsigned char)in[r];

        if (c == '\r') {
            c = '\n'; /* a following LF is a second break, collapsed below */
        }

        if (c == '\n') {
            while (w > 0 && out[w - 1] == ' ') {
                --w;
            }
            if (w > 0 && newlines < 2) {
                out[w++] = '\n';
                ++newlines;
            }
            ++r;
            continue;
        }

        if (c == ' ' || c == '\t' || c == '\f' || c == '\v') {
            if (w > 0 && out[w - 1] != ' ' && out[w - 1] != '\n') {
                out[w++] = ' ';
            }
            ++r;
            continue;
        }

        if (c == '<') {
            /* Paragraph/line markup only: <br>, <p>, </p>. Everything else is
             * left alone; the uploader already stripped real HTML. */
            if (TagIs(in, r, len, "br", false)) {
                while (r < len && in[r] != '>') {
                    ++r;
                }
                if (r < len) {
                    ++r;
                }
                while (w > 0 && out[w - 1] == ' ') {
                    --w;
                }
                if (w > 0 && newlines < 2) {
                    out[w++] = '\n';
                    ++newlines;
                }
                continue;
            }
            if (TagIs(in, r, len, "p", false) || TagIs(in, r, len, "p", true)) {
                while (r < len && in[r] != '>') {
                    ++r;
                }
                if (r < len) {
                    ++r;
                }
                while (w > 0 && out[w - 1] == ' ') {
                    --w;
                }
                while (newlines < 2) {
                    if (w == 0) {
                        break;
                    }
                    out[w++] = '\n';
                    ++newlines;
                }
                continue;
            }
            out[w++] = (char)c;
            ++r;
            newlines = 0;
            continue;
        }

        if (c == '&') {
            char tmp[8];
            int32_t consumed = 0;
            int32_t n = DecodeEntity(in, r, len, tmp, (int32_t)sizeof(tmp), &consumed);
            if (n > 0 && w + n <= cap - 1) {
                for (int32_t i = 0; i < n; ++i) {
                    out[w++] = tmp[i];
                }
                r += consumed;
                newlines = 0;
                continue;
            }
        }

        out[w++] = (char)c;
        ++r;
        newlines = 0;
    }

    while (w > 0 && (out[w - 1] == ' ' || out[w - 1] == '\n')) {
        --w;
    }
    out[w] = '\0';
    return w;
}

static bool CodepointIsWord(uint32_t cp) {
    if (cp < 0x80u) {
        return (cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') ||
               (cp >= 'a' && cp <= 'z') || cp == '_';
    }
    if (cp >= 0xC0u && cp <= 0xFFu) {
        return cp != 0xD7u && cp != 0xF7u;         /* Latin-1 letters, not x/÷ */
    }
    if (cp >= 0x100u && cp <= 0x24Fu) return true; /* Latin Extended */
    if (cp >= 0x370u && cp <= 0x3FFu) return true; /* Greek */
    if (cp >= 0x400u && cp <= 0x4FFu) return true; /* Cyrillic */
    if (cp >= 0x531u && cp <= 0x58Fu) return true; /* Armenian */
    if (cp >= 0x5D0u && cp <= 0x5EAu) return true; /* Hebrew */
    if (cp >= 0x600u && cp <= 0x6FFu) return true; /* Arabic */
    if (cp >= 0x900u && cp <= 0x97Fu) return true; /* Devanagari */
    if (cp >= 0x3040u && cp <= 0x30FFu) return true; /* kana */
    if (cp >= 0x4E00u && cp <= 0x9FFFu) return true; /* CJK */
    if (cp >= 0xAC00u && cp <= 0xD7AFu) return true; /* Hangul */
    if (cp >= 0xFF10u && cp <= 0xFF19u) return true; /* fullwidth digits */
    if (cp >= 0xFF21u && cp <= 0xFF3Au) return true; /* fullwidth caps */
    if (cp >= 0xFF41u && cp <= 0xFF5Au) return true; /* fullwidth lower */
    return false;
}

/* Decide whether one whitespace-delimited token is a word. Only its first
 * eight bytes are examined: enough for two UTF-8 characters, and enough to
 * reject a lone dash or bullet. */
static bool TokenIsWord(const char* text, int32_t start, int32_t end) {
    int32_t limit = end - start;
    int32_t prefix_end = start + (limit < 8 ? limit : 8);
    for (int32_t i = start; i < prefix_end; ++i) {
        unsigned char c = (unsigned char)text[i];
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_') {
            return true;
        }
    }
    int32_t at = start;
    while (at < prefix_end) {
        unsigned char c = (unsigned char)text[at];
        int32_t step = U8Len(c);
        if (at + step > prefix_end) {
            break;
        }
        uint32_t cp = 0;
        if (step == 1) {
            cp = c;
        } else if (step == 2) {
            cp = ((uint32_t)(c & 0x1Fu) << 6) | (text[at + 1] & 0x3Fu);
        } else if (step == 3) {
            cp = ((uint32_t)(c & 0x0Fu) << 12) | ((uint32_t)(text[at + 1] & 0x3Fu) << 6) |
                 (text[at + 2] & 0x3Fu);
        } else {
            cp = ((uint32_t)(c & 0x07u) << 18) | ((uint32_t)(text[at + 1] & 0x3Fu) << 12) |
                 ((uint32_t)(text[at + 2] & 0x3Fu) << 6) | (text[at + 3] & 0x3Fu);
        }
        if (CodepointIsWord(cp)) {
            return true;
        }
        at += step;
    }
    return false;
}

int32_t rl_count_words(const char* text, int32_t len) {
    int32_t i = 0;
    int32_t words = 0;
    if (text == NULL || len <= 0) {
        return 0;
    }
    while (i < len) {
        int32_t start;
        while (i < len && IsSpace((unsigned char)text[i])) {
            ++i;
        }
        start = i;
        while (i < len && !IsSpace((unsigned char)text[i])) {
            ++i;
        }
        if (i > start && TokenIsWord(text, start, i)) {
            ++words;
        }
    }
    return words;
}

int32_t rl_reading_minutes(int32_t words) {
    if (words <= 0) {
        return 0;
    }
    return (words + 219) / 220;
}

/* ---------------------------------------------------------- formatting */

void rl_format_size(int64_t bytes, char* out, int32_t cap) {
    if (out == NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    if (bytes < 0) {
        bytes = 0;
    }
    if (bytes < 1024) {
        rl_append_i64(out, cap, bytes);
        rl_append(out, cap, " B");
    } else if (bytes < 1024 * 1024) {
        int64_t tenths = (bytes * 10 + 512) / 1024;
        rl_append_i64(out, cap, tenths / 10);
        rl_append_ch(out, cap, '.');
        rl_append_int(out, cap, (int32_t)(tenths % 10));
        rl_append(out, cap, " KB");
    } else {
        int64_t tenths = (bytes * 10 + 512 * 1024) / (1024 * 1024);
        rl_append_i64(out, cap, tenths / 10);
        rl_append_ch(out, cap, '.');
        rl_append_int(out, cap, (int32_t)(tenths % 10));
        rl_append(out, cap, " MB");
    }
}

static void CivilFromDays(int64_t z, int32_t* year, int32_t* month, int32_t* day) {
    /* Howard Hinnant's civil_from_days, valid for the whole int64 range. */
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    uint32_t doe = (uint32_t)(z - era * 146097);
    uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = (int64_t)yoe + era * 400;
    uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    uint32_t mp = (5 * doy + 2) / 153;
    uint32_t d = doy - (153 * mp + 2) / 5 + 1;
    uint32_t m = mp + (mp < 10 ? 3 : -9);
    *year = (int32_t)(y + (m <= 2 ? 1 : 0));
    *month = (int32_t)m;
    *day = (int32_t)d;
}

void rl_format_date(int64_t epoch, char* out, int32_t cap) {
    int64_t days;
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
    days = epoch / 86400;
    CivilFromDays(days, &year, &month, &day);
    if (year > 9999) {
        year = 9999;
    }
    rl_append_int(out, cap, year);
    rl_append_ch(out, cap, '-');
    if (month < 10) {
        rl_append_ch(out, cap, '0');
    }
    rl_append_int(out, cap, month);
    rl_append_ch(out, cap, '-');
    if (day < 10) {
        rl_append_ch(out, cap, '0');
    }
    rl_append_int(out, cap, day);
}

void rl_url_host(const char* url, char* out, int32_t cap) {
    int32_t at = 0;
    int32_t w = 0;
    if (out == NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    if (url == NULL) {
        return;
    }
    if (rl_starts_with_ci(url, "http://")) {
        at = 7;
    } else if (rl_starts_with_ci(url, "https://")) {
        at = 8;
    } else {
        /* file:, data:, mailto: and friends have no host worth showing. */
        for (int32_t i = 0; url[i] != '\0'; ++i) {
            if (url[i] == ':' && url[i + 1] == '/' && url[i + 2] == '/') {
                return;
            }
        }
    }
    if (rl_starts_with(url + at, "www.")) {
        at += 4;
    }
    while (url[at] != '\0' && url[at] != '/' && url[at] != '?' && url[at] != '#' &&
           url[at] != ':' && url[at] != ' ' && w < cap - 1) {
        out[w++] = url[at++];
    }
    out[w] = '\0';
}

/* ------------------------------------------------------- header parse */

static int32_t FindLineEnd(const char* data, int32_t at, int32_t len) {
    while (at < len && data[at] != '\n') {
        ++at;
    }
    return at;
}

/* Copies [start, end) with trailing spaces and CR removed. */
static void CopyField(const char* data, int32_t start, int32_t end, char* out, int32_t cap) {
    while (end > start && (data[end - 1] == ' ' || data[end - 1] == '\t' || data[end - 1] == '\r')) {
        --end;
    }
    while (start < end && (data[start] == ' ' || data[start] == '\t')) {
        ++start;
    }
    if (end - start > cap - 1) {
        end = start + cap - 1;
    }
    for (int32_t i = 0; i < end - start; ++i) {
        out[i] = data[start + i];
    }
    out[end - start] = '\0';
    rl_utf8_trim(out);
}

static bool KeyIs(const char* data, int32_t start, int32_t end, const char* key, int32_t* value_at) {
    int32_t klen = rl_strlen(key);
    if (start + klen >= end) {
        return false;
    }
    for (int32_t i = 0; i < klen; ++i) {
        if (Lower((unsigned char)data[start + i]) != (unsigned char)key[i]) {
            return false;
        }
    }
    if (data[start + klen] != ':') {
        return false;
    }
    *value_at = start + klen + 1;
    return true;
}

static int64_t ParseI64(const char* data, int32_t start, int32_t end) {
    int64_t v = 0;
    bool negative = false;
    bool any = false;
    while (start < end && (data[start] == ' ' || data[start] == '\t')) {
        ++start;
    }
    if (start < end && data[start] == '-') {
        negative = true;
        ++start;
    }
    for (; start < end; ++start) {
        char c = data[start];
        if (c < '0' || c > '9') {
            break;
        }
        v = v * 10 + (c - '0');
        any = true;
    }
    if (!any) {
        return 0;
    }
    return negative ? -v : v;
}

int32_t rl_parse_header(const char* data, int32_t len, rl_meta_t* out) {
    int32_t at = 0;
    int32_t line_end;
    int32_t value_at = 0;
    char raw[RL_SOURCE_MAX];

    if (out == NULL) {
        return 0;
    }
    out->title[0] = '\0';
    out->source[0] = '\0';
    out->saved = 0;
    out->body_at = 0;
    if (data == NULL || len <= 0) {
        return 0;
    }

    if (len >= 3 && (unsigned char)data[0] == 0xEF && (unsigned char)data[1] == 0xBB &&
        (unsigned char)data[2] == 0xBF) {
        at = 3;
    }

    /* Line 1 is the title, unless it is a `title:` key. */
    line_end = FindLineEnd(data, at, len);
    if (KeyIs(data, at, line_end, "title", &value_at)) {
        CopyField(data, value_at, line_end, raw, (int32_t)sizeof(raw));
        rl_entity_decode(raw, out->title, (int32_t)sizeof(out->title));
    } else {
        CopyField(data, at, line_end, raw, (int32_t)sizeof(raw));
        rl_entity_decode(raw, out->title, (int32_t)sizeof(out->title));
    }
    at = line_end < len ? line_end + 1 : len;

    /* Optional header lines, then one blank line. */
    for (int32_t guard = 0; guard < 12 && at < len; ++guard) {
        line_end = FindLineEnd(data, at, len);
        if (line_end == at || (line_end == at + 1 && data[at] == '\r')) {
            at = line_end < len ? line_end + 1 : len;
            break; /* blank line ends the header */
        }
        if (KeyIs(data, at, line_end, "source", &value_at) ||
            KeyIs(data, at, line_end, "src", &value_at) ||
            KeyIs(data, at, line_end, "url", &value_at)) {
            CopyField(data, value_at, line_end, raw, (int32_t)sizeof(raw));
            rl_entity_decode(raw, out->source, (int32_t)sizeof(out->source));
        } else if (KeyIs(data, at, line_end, "saved", &value_at) ||
                   KeyIs(data, at, line_end, "saved_at", &value_at)) {
            out->saved = ParseI64(data, value_at, line_end);
        } else if (KeyIs(data, at, line_end, "title", &value_at)) {
            if (out->title[0] == '\0') {
                CopyField(data, value_at, line_end, raw, (int32_t)sizeof(raw));
                rl_entity_decode(raw, out->title, (int32_t)sizeof(out->title));
            }
        } else if (KeyIs(data, at, line_end, "date", &value_at) ||
                   KeyIs(data, at, line_end, "published", &value_at) ||
                   KeyIs(data, at, line_end, "author", &value_at) ||
                   KeyIs(data, at, line_end, "words", &value_at)) {
            /* Known metadata the reader does not need to show. */
        } else {
            break; /* the first ordinary line is the body */
        }
        at = line_end < len ? line_end + 1 : len;
    }

    out->body_at = at;
    return at;
}
