#include "fc_text.h"

#include <stddef.h>

int32_t fc_len(const char* s) {
    int32_t n = 0;
    if (s == NULL) {
        return 0;
    }
    while (s[n] != '\0') {
        ++n;
    }
    return n;
}

void fc_copy(char* out, int32_t cap, const char* in) {
    int32_t i = 0;
    if (out == NULL || cap <= 0) {
        return;
    }
    if (in != NULL) {
        while (in[i] != '\0' && i < cap - 1) {
            out[i] = in[i];
            ++i;
        }
    }
    out[i] = '\0';
}

int32_t fc_append(char* out, int32_t at, int32_t cap, const char* s) {
    if (out == NULL || s == NULL || cap <= 0) {
        return at;
    }
    if (at < 0) {
        at = 0;
    }
    while (*s != '\0' && at < cap - 1) {
        out[at++] = *s++;
    }
    out[at] = '\0';
    return at;
}

int32_t fc_append_char(char* out, int32_t at, int32_t cap, char c) {
    if (out == NULL || cap <= 0 || at < 0) {
        return at;
    }
    if (at < cap - 1) {
        out[at++] = c;
        out[at] = '\0';
    }
    return at;
}

int32_t fc_append_int(char* out, int32_t at, int32_t cap, int64_t value) {
    char tmp[24];
    int32_t n = 0;
    bool neg = value < 0;
    uint64_t u = neg ? (uint64_t)(-(value + 1)) + 1u : (uint64_t)value;
    if (out == NULL || cap <= 0) {
        return at;
    }
    do {
        tmp[n++] = (char)('0' + (int32_t)(u % 10u));
        u /= 10u;
    } while (u != 0u && n < (int32_t)sizeof(tmp));
    if (neg) {
        tmp[n++] = '-';
    }
    while (n > 0 && at < cap - 1) {
        out[at++] = tmp[--n];
    }
    out[at] = '\0';
    return at;
}

int32_t fc_append2(char* out, int32_t at, int32_t cap, int32_t value) {
    if (value < 0) {
        value = 0;
    }
    return fc_append_char(out, fc_append_char(out, at, cap, (char)('0' + (value / 10) % 10)), cap,
                          (char)('0' + value % 10));
}

bool fc_same(const char* a, const char* b) {
    if (a == NULL || b == NULL) {
        return a == b;
    }
    while (*a != '\0' && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

bool fc_parse_int(const char* s, int32_t* out) {
    int64_t value = 0;
    bool neg = false;
    bool digits = false;
    if (s == NULL || out == NULL) {
        return false;
    }
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') {
        ++s;
    }
    if (*s == '-') {
        neg = true;
        ++s;
    } else if (*s == '+') {
        ++s;
    }
    while (*s >= '0' && *s <= '9') {
        digits = true;
        value = value * 10 + (*s - '0');
        if (value > 2000000000) {
            return false;
        }
        ++s;
    }
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') {
        ++s;
    }
    if (!digits || *s != '\0') {
        return false;
    }
    *out = (int32_t)(neg ? -value : value);
    return true;
}

void fc_trim(char* s) {
    int32_t start = 0;
    int32_t end;
    int32_t i;
    if (s == NULL) {
        return;
    }
    while (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n') {
        ++start;
    }
    end = fc_len(s);
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' ||
                           s[end - 1] == '\n')) {
        --end;
    }
    if (start > 0) {
        for (i = 0; i < end - start; ++i) {
            s[i] = s[start + i];
        }
    }
    s[end - start] = '\0';
}

int32_t fc_day_of(int64_t epoch) {
    int64_t day = epoch / 86400;
    if (epoch < 0 && epoch % 86400 != 0) {
        --day;
    }
    return (int32_t)day;
}

int32_t fc_minute_of(int64_t epoch) {
    int64_t secs = epoch % 86400;
    if (secs < 0) {
        secs += 86400;
    }
    return (int32_t)(secs / 60);
}

/* Howard Hinnant's civil_from_days, 1970-01-01 = day 0. */
void fc_format_date(int32_t day, char* out, int32_t cap) {
    int64_t z = (int64_t)day + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    uint32_t doe = (uint32_t)(z - era * 146097);
    uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t year = (int64_t)yoe + era * 400;
    uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    uint32_t mp = (5 * doy + 2) / 153;
    uint32_t d = doy - (153 * mp + 2) / 5 + 1;
    uint32_t m = mp < 10 ? mp + 3 : mp - 9;
    int32_t at = 0;
    if (m <= 2) {
        ++year;
    }
    if (out == NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    at = fc_append_int(out, at, cap, year);
    at = fc_append_char(out, at, cap, '-');
    at = fc_append2(out, at, cap, (int32_t)m);
    at = fc_append_char(out, at, cap, '-');
    (void)fc_append2(out, at, cap, (int32_t)d);
}

int32_t fc_unescape_user(const char* in, char* out, int32_t cap) {
    int32_t i = 0;
    int32_t w = 0;
    if (out == NULL || cap <= 0) {
        return 0;
    }
    out[0] = '\0';
    if (in == NULL) {
        return 0;
    }
    while (in[i] != '\0' && w < cap - 1) {
        char c = in[i];
        if (c == '\\' && in[i + 1] != '\0') {
            char next = in[i + 1];
            if (next == 'n') {
                out[w++] = '\n';
                i += 2;
                continue;
            }
            if (next == 't') {
                out[w++] = '\t';
                i += 2;
                continue;
            }
            if (next == '\\') {
                out[w++] = '\\';
                i += 2;
                continue;
            }
        }
        out[w++] = c;
        ++i;
    }
    out[w] = '\0';
    return w;
}

int32_t fc_escape_user(const char* in, char* out, int32_t cap) {
    int32_t w = 0;
    if (out == NULL || cap <= 0) {
        return 0;
    }
    out[0] = '\0';
    if (in == NULL) {
        return 0;
    }
    while (*in != '\0' && w < cap - 1) {
        char c = *in++;
        if (c == '\\') {
            if (w + 2 > cap - 1) {
                break;
            }
            out[w++] = '\\';
            out[w++] = '\\';
        } else if (c == '\n') {
            if (w + 2 > cap - 1) {
                break;
            }
            out[w++] = '\\';
            out[w++] = 'n';
        } else if (c == '\t') {
            if (w + 2 > cap - 1) {
                break;
            }
            out[w++] = '\\';
            out[w++] = 't';
        } else if (c != '\r') {
            out[w++] = c;
        }
    }
    out[w] = '\0';
    return w;
}
