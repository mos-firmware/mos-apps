/* Bounded JSON reader. Every function validates before consuming; malformed
 * input returns false and callers fall back to folder MP3s. */
#include <string.h>

#include "ab_json.h"
#include "ab_util.h"

void ab_json_init(AbJson* j, const char* text, size_t len) {
    j->p = text;
    j->end = text + len;
    j->depth = 0;
}

bool ab_json_ws(AbJson* j) {
    while (j->p < j->end) {
        char c = *j->p;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            ++j->p;
            continue;
        }
        break;
    }
    return true;
}

bool ab_json_expect(AbJson* j, char c) {
    ab_json_ws(j);
    if (j->p >= j->end || *j->p != c) {
        return false;
    }
    ++j->p;
    return true;
}

static int ab_hex(char c) {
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

static bool ab_read_hex4(AbJson* j, uint32_t* out) {
    if (j->end - j->p < 4) {
        return false;
    }
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
        int h = ab_hex(j->p[i]);
        if (h < 0) {
            return false;
        }
        v = (v << 4) | (uint32_t)h;
    }
    j->p += 4;
    *out = v;
    return true;
}

/* Appends one UTF-8 code point to a bounded buffer, never splitting a code
 * point. Returns false when the caller must treat the output as truncated. */
static bool ab_put_cp(char* out, size_t cap, size_t* used, uint32_t cp) {
    char enc[4];
    size_t n;
    if (cp < 0x80u) {
        enc[0] = (char)cp;
        n = 1;
    } else if (cp < 0x800u) {
        enc[0] = (char)(0xC0u | (cp >> 6));
        enc[1] = (char)(0x80u | (cp & 0x3Fu));
        n = 2;
    } else if (cp < 0x10000u) {
        enc[0] = (char)(0xE0u | (cp >> 12));
        enc[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        enc[2] = (char)(0x80u | (cp & 0x3Fu));
        n = 3;
    } else {
        enc[0] = (char)(0xF0u | (cp >> 18));
        enc[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        enc[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        enc[3] = (char)(0x80u | (cp & 0x3Fu));
        n = 4;
    }
    if (out == NULL || *used + n + 1 > cap) {
        return false;
    }
    memcpy(out + *used, enc, n);
    *used += n;
    return true;
}

/* Parses a JSON string value. When out is NULL the string is validated and
 * skipped without decoding. */
static bool ab_parse_string(AbJson* j, char* out, size_t cap, bool* overflow) {
    if (overflow != NULL) {
        *overflow = false;
    }
    ab_json_ws(j);
    if (j->p >= j->end || *j->p != '"') {
        return false;
    }
    ++j->p;
    size_t used = 0;
    if (out != NULL && cap > 0) {
        out[0] = '\0';
    }
    while (true) {
        if (j->p >= j->end) {
            return false;
        }
        unsigned char c = (unsigned char)*j->p++;
        if (c == '"') {
            break;
        }
        if (c < 0x20u) {
            return false;
        }
        if (c == '\\') {
            if (j->p >= j->end) {
                return false;
            }
            char esc = *j->p++;
            char direct = 0;
            uint32_t cp = 0;
            bool is_cp = false;
            switch (esc) {
                case '"': direct = '"'; break;
                case '\\': direct = '\\'; break;
                case '/': direct = '/'; break;
                case 'b': direct = '\b'; break;
                case 'f': direct = '\f'; break;
                case 'n': direct = '\n'; break;
                case 'r': direct = '\r'; break;
                case 't': direct = '\t'; break;
                case 'u': {
                    uint32_t hi = 0;
                    if (!ab_read_hex4(j, &hi)) {
                        return false;
                    }
                    cp = hi;
                    if (hi >= 0xD800u && hi <= 0xDBFFu) {
                        if (j->end - j->p < 2 || j->p[0] != '\\' || j->p[1] != 'u') {
                            return false;
                        }
                        j->p += 2;
                        uint32_t lo = 0;
                        if (!ab_read_hex4(j, &lo) || lo < 0xDC00u || lo > 0xDFFFu) {
                            return false;
                        }
                        cp = 0x10000u + ((hi - 0xD800u) << 10) + (lo - 0xDC00u);
                    } else if (hi >= 0xDC00u && hi <= 0xDFFFu) {
                        return false;
                    }
                    is_cp = true;
                    break;
                }
                default:
                    return false;
            }
            if (out != NULL) {
                if (is_cp) {
                    if (!ab_put_cp(out, cap, &used, cp) && overflow != NULL) {
                        *overflow = true;
                    }
                } else {
                    if (used + 1 >= cap) {
                        if (overflow != NULL) {
                            *overflow = true;
                        }
                    } else {
                        out[used++] = direct;
                    }
                }
            }
            continue;
        }
        if (out != NULL) {
            if (used + 1 >= cap) {
                if (overflow != NULL) {
                    *overflow = true;
                }
            } else {
                out[used++] = (char)c;
            }
        }
    }
    if (out != NULL && cap > 0) {
        if (used >= cap) {
            used = cap - 1;
        }
        out[used] = '\0';
    }
    return true;
}

bool ab_json_string(AbJson* j, char* out, size_t cap, bool* overflow) {
    return ab_parse_string(j, out, cap, overflow);
}

bool ab_json_integer(AbJson* j, int64_t* out, bool* is_int) {
    ab_json_ws(j);
    if (out != NULL) {
        *out = 0;
    }
    if (is_int != NULL) {
        *is_int = true;
    }
    if (j->p >= j->end) {
        return false;
    }
    const char* start = j->p;
    bool neg = false;
    if (*j->p == '-') {
        neg = true;
        ++j->p;
    }
    if (j->p >= j->end || *j->p < '0' || *j->p > '9') {
        j->p = start;
        return false;
    }
    if (*j->p == '0') {
        ++j->p;
        if (j->p < j->end && *j->p >= '0' && *j->p <= '9') {
            j->p = start;
            return false; /* leading zero is not valid JSON */
        }
    } else {
        while (j->p < j->end && *j->p >= '0' && *j->p <= '9') {
            ++j->p;
        }
    }
    bool fraction = false;
    if (j->p < j->end && (*j->p == '.' || *j->p == 'e' || *j->p == 'E')) {
        fraction = true;
        if (*j->p == '.') {
            ++j->p;
            if (j->p >= j->end || *j->p < '0' || *j->p > '9') {
                j->p = start;
                return false;
            }
            while (j->p < j->end && *j->p >= '0' && *j->p <= '9') {
                ++j->p;
            }
        }
        if (j->p < j->end && (*j->p == 'e' || *j->p == 'E')) {
            ++j->p;
            if (j->p < j->end && (*j->p == '+' || *j->p == '-')) {
                ++j->p;
            }
            if (j->p >= j->end || *j->p < '0' || *j->p > '9') {
                j->p = start;
                return false;
            }
            while (j->p < j->end && *j->p >= '0' && *j->p <= '9') {
                ++j->p;
            }
        }
    }
    if (fraction) {
        if (is_int != NULL) {
            *is_int = false;
        }
        if (out != NULL) {
            *out = 0;
        }
        return true;
    }
    const char* digits = start + (neg ? 1 : 0);
    const char* stop = j->p;
    int64_t value = 0;
    bool over = false;
    for (const char* d = digits; d < stop; ++d) {
        int digit = *d - '0';
        if (value > (INT64_MAX - digit) / 10) {
            over = true;
            break;
        }
        value = value * 10 + digit;
    }
    if (over) {
        if (is_int != NULL) {
            *is_int = false;
        }
        if (out != NULL) {
            *out = neg ? INT64_MIN : INT64_MAX;
        }
        return true;
    }
    if (out != NULL) {
        *out = neg ? -value : value;
    }
    return true;
}

bool ab_json_bool(AbJson* j, bool* out) {
    ab_json_ws(j);
    size_t left = (size_t)(j->end - j->p);
    if (left >= 4 && memcmp(j->p, "true", 4) == 0) {
        j->p += 4;
        if (out != NULL) {
            *out = true;
        }
        return true;
    }
    if (left >= 5 && memcmp(j->p, "false", 5) == 0) {
        j->p += 5;
        if (out != NULL) {
            *out = false;
        }
        return true;
    }
    return false;
}

static bool ab_skip_number(AbJson* j) {
    const char* start = j->p;
    if (j->p < j->end && *j->p == '-') {
        ++j->p;
    }
    if (j->p >= j->end || *j->p < '0' || *j->p > '9') {
        j->p = start;
        return false;
    }
    if (*j->p == '0') {
        ++j->p;
    } else {
        while (j->p < j->end && *j->p >= '0' && *j->p <= '9') {
            ++j->p;
        }
    }
    if (j->p < j->end && *j->p == '.') {
        ++j->p;
        if (j->p >= j->end || *j->p < '0' || *j->p > '9') {
            j->p = start;
            return false;
        }
        while (j->p < j->end && *j->p >= '0' && *j->p <= '9') {
            ++j->p;
        }
    }
    if (j->p < j->end && (*j->p == 'e' || *j->p == 'E')) {
        ++j->p;
        if (j->p < j->end && (*j->p == '+' || *j->p == '-')) {
            ++j->p;
        }
        if (j->p >= j->end || *j->p < '0' || *j->p > '9') {
            j->p = start;
            return false;
        }
        while (j->p < j->end && *j->p >= '0' && *j->p <= '9') {
            ++j->p;
        }
    }
    return true;
}

bool ab_json_skip_value(AbJson* j) {
    ab_json_ws(j);
    if (j->p >= j->end) {
        return false;
    }
    char c = *j->p;
    if (c == '{' || c == '[') {
        if (j->depth >= AB_JSON_MAX_DEPTH) {
            return false;
        }
        char close = c == '{' ? '}' : ']';
        ++j->p;
        ++j->depth;
        ab_json_ws(j);
        if (j->p < j->end && *j->p == close) {
            ++j->p;
            --j->depth;
            return true;
        }
        while (true) {
            if (c == '{') {
                if (!ab_parse_string(j, NULL, 0, NULL)) {
                    return false;
                }
                if (!ab_json_expect(j, ':')) {
                    return false;
                }
            }
            if (!ab_json_skip_value(j)) {
                return false;
            }
            ab_json_ws(j);
            if (j->p < j->end && *j->p == ',') {
                ++j->p;
                continue;
            }
            if (j->p < j->end && *j->p == close) {
                ++j->p;
                break;
            }
            return false;
        }
        --j->depth;
        return true;
    }
    if (c == '"') {
        return ab_parse_string(j, NULL, 0, NULL);
    }
    if (c == 't' || c == 'f') {
        bool v = false;
        return ab_json_bool(j, &v);
    }
    if (c == 'n') {
        if (j->end - j->p >= 4 && memcmp(j->p, "null", 4) == 0) {
            j->p += 4;
            return true;
        }
        return false;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        return ab_skip_number(j);
    }
    return false;
}

bool ab_json_done(AbJson* j) {
    ab_json_ws(j);
    return j->p == j->end;
}
