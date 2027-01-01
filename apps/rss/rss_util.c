/* rss_util.c - string, hash and calendar helpers (no libc). */
#include "rss_util.h"

#include <string.h>

#include "rss_types.h"

void ru_copy(char* dst, int cap, const char* src) {
    if (dst == NULL || cap <= 0) {
        return;
    }
    int i = 0;
    if (src != NULL) {
        for (; src[i] != '\0' && i + 1 < cap; ++i) {
            dst[i] = src[i];
        }
    }
    dst[i] = '\0';
}

int ru_len(const char* s) {
    return s == NULL ? 0 : (int)strlen(s);
}

int ru_append(char* dst, int cap, int n, const char* src) {
    if (dst == NULL || cap <= 0 || src == NULL) {
        return n < 0 ? 0 : n;
    }
    if (n < 0) {
        n = 0;
    }
    for (int i = 0; src[i] != '\0' && n + 1 < cap; ++i) {
        dst[n++] = src[i];
    }
    dst[n] = '\0';
    return n;
}

int ru_append_char(char* dst, int cap, int n, char c) {
    if (dst == NULL || cap <= 0) {
        return n < 0 ? 0 : n;
    }
    if (n < 0) {
        n = 0;
    }
    if (n + 1 < cap) {
        dst[n++] = c;
        dst[n] = '\0';
    }
    return n;
}

int ru_append_int(char* dst, int cap, int n, int32_t v) {
    char tmp[16];
    int k = 0;
    uint32_t u;
    if (v < 0) {
        u = (uint32_t)(-(int64_t)v);
    } else {
        u = (uint32_t)v;
    }
    do {
        tmp[k++] = (char)('0' + (u % 10u));
        u /= 10u;
    } while (u != 0 && k < (int)sizeof(tmp));
    if (v < 0) {
        tmp[k++] = '-';
    }
    while (k > 0) {
        n = ru_append_char(dst, cap, n, tmp[--k]);
    }
    return n;
}

void ru_trim(char* s) {
    if (s == NULL) {
        return;
    }
    int len = ru_len(s);
    int start = 0;
    while (start < len && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    int end = len;
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' ||
                           s[end - 1] == '\n')) {
        --end;
    }
    if (start > 0) {
        int i = 0;
        for (; start + i < end; ++i) {
            s[i] = s[start + i];
        }
        s[i] = '\0';
    } else if (end < len) {
        s[end] = '\0';
    }
}

void ru_sanitize(char* s) {
    if (s == NULL) {
        return;
    }
    for (int i = 0; s[i] != '\0'; ++i) {
        if (s[i] == '\t' || s[i] == '\r' || s[i] == '\n') {
            s[i] = ' ';
        }
    }
}

static char Lower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

bool ru_eq(const char* a, const char* b) {
    if (a == NULL || b == NULL) {
        return a == b;
    }
    return strcmp(a, b) == 0;
}

bool ru_eq_ci(const char* a, const char* b) {
    if (a == NULL || b == NULL) {
        return a == b;
    }
    while (*a != '\0' && *b != '\0') {
        if (Lower(*a) != Lower(*b)) {
            return false;
        }
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

bool ru_starts_ci(const char* s, const char* prefix) {
    if (s == NULL || prefix == NULL) {
        return false;
    }
    while (*prefix != '\0') {
        if (Lower(*s) != Lower(*prefix)) {
            return false;
        }
        if (*s == '\0') {
            return false;
        }
        ++s;
        ++prefix;
    }
    return true;
}

bool ru_has_ci(const char* s, const char* needle) {
    if (s == NULL || needle == NULL || *needle == '\0') {
        return false;
    }
    for (int i = 0; s[i] != '\0'; ++i) {
        int j = 0;
        while (needle[j] != '\0' && s[i + j] != '\0' && Lower(s[i + j]) == Lower(needle[j])) {
            ++j;
        }
        if (needle[j] == '\0') {
            return true;
        }
    }
    return false;
}

int32_t ru_parse_int(const char* s, int32_t fallback) {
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
    } else if (*s == '+') {
        ++s;
    }
    if (*s < '0' || *s > '9') {
        return fallback;
    }
    int64_t v = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        if (v > 2000000000LL) {
            v = 2000000000LL;
        }
        ++s;
    }
    return (int32_t)(neg ? -v : v);
}

const char* ru_strstr(const char* hay, const char* needle) {
    if (hay == NULL || needle == NULL || needle[0] == '\0') {
        return NULL;
    }
    for (int i = 0; hay[i] != '\0'; ++i) {
        int j = 0;
        while (needle[j] != '\0' && hay[i + j] == needle[j]) {
            ++j;
        }
        if (needle[j] == '\0') {
            return hay + i;
        }
    }
    return NULL;
}

uint32_t ru_hash_fnv(const char* s) {    uint32_t h = 2166136261u;
    if (s != NULL) {
        for (; *s != '\0'; ++s) {
            h ^= (uint8_t)*s;
            h *= 16777619u;
        }
    }
    return h;
}

uint32_t ru_hash_djb(const char* s) {
    uint32_t h = 5381u;
    if (s != NULL) {
        for (; *s != '\0'; ++s) {
            h = ((h << 5) + h) ^ (uint8_t)*s;
        }
    }
    return h;
}

void ru_hex8(uint32_t v, char* out) {
    static const char kHex[] = "0123456789abcdef";
    for (int i = 7; i >= 0; --i) {
        out[i] = kHex[v & 0xFu];
        v >>= 4;
    }
    out[8] = '\0';
}

void ru_key(char out[20], const char* link, const char* title, const char* feed) {
    char buf[RSS_KEY_MAX * 4];
    if (link != NULL && link[0] != '\0') {
        ru_copy(buf, (int)sizeof(buf), link);
    } else {
        int n = ru_append(buf, (int)sizeof(buf), 0, feed != NULL ? feed : "");
        n = ru_append_char(buf, (int)sizeof(buf), n, '|');
        (void)ru_append(buf, (int)sizeof(buf), n, title != NULL ? title : "");
    }
    ru_hex8(ru_hash_fnv(buf), out);
    ru_hex8(ru_hash_djb(buf), out + 8);
}

int32_t ru_day(int32_t epoch) {
    if (epoch <= 0) {
        return 0;
    }
    return epoch / 86400;
}

int32_t ru_days_from_civil(int y, unsigned m, unsigned d) {
    y -= (m <= 2u) ? 1 : 0;
    int32_t era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153u * (m + (m > 2u ? (unsigned)-3 : 9u)) + 2u) / 5u + d - 1u;
    unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097 + (int32_t)doe - 719468;
}

void ru_civil_from_days(int32_t z, int* y, int* m, int* d) {
    z += 719468;
    int32_t era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    int yy = (int)yoe + (int)era * 400;
    unsigned doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    unsigned mp = (5u * doy + 2u) / 153u;
    unsigned dd = doy - (153u * mp + 2u) / 5u + 1u;
    unsigned mm = mp + (mp < 10u ? 3u : (unsigned)-9);
    yy += (mm <= 2u) ? 1 : 0;
    if (y != NULL) {
        *y = yy;
    }
    if (m != NULL) {
        *m = (int)mm;
    }
    if (d != NULL) {
        *d = (int)dd;
    }
}

static const char* const kMonths[12] = {"January", "February", "March",     "April",   "May",      "June",
                                        "July",    "August",   "September", "October", "November", "December"};
static const char* const kDays[7] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};

void ru_age(int32_t pub, int32_t now, char* out, int cap) {
    if (out == NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    if (pub <= 0 || now <= 0) {
        return;
    }
    int32_t d = now - pub;
    if (d < 0) {
        d = 0;
    }
    int n = 0;
    if (d < 90) {
        ru_copy(out, cap, "now");
    } else if (d < 3600) {
        n = ru_append_int(out, cap, 0, d / 60);
        (void)ru_append(out, cap, n, "m");
    } else if (d < 86400) {
        n = ru_append_int(out, cap, 0, d / 3600);
        (void)ru_append(out, cap, n, "h");
    } else if (d < 86400 * 7) {
        n = ru_append_int(out, cap, 0, d / 86400);
        (void)ru_append(out, cap, n, "d");
    } else if (d < 86400 * 70) {
        n = ru_append_int(out, cap, 0, d / (86400 * 7));
        (void)ru_append(out, cap, n, "w");
    } else {
        ru_date_short(pub, out, cap);
    }
}

void ru_date_short(int32_t epoch, char* out, int cap) {
    if (out == NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    if (epoch <= 0) {
        return;
    }
    int y, m, d;
    ru_civil_from_days(ru_day(epoch), &y, &m, &d);
    int n = ru_append_int(out, cap, 0, d);
    n = ru_append_char(out, cap, n, ' ');
    if (m >= 1 && m <= 12) {
        char mon[5];
        ru_copy(mon, (int)sizeof(mon), kMonths[m - 1]);
        mon[3] = '\0';
        n = ru_append(out, cap, n, mon);
    }
    (void)n;
}

void ru_date_long(int32_t epoch, char* out, int cap) {
    if (out == NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    if (epoch <= 0) {
        return;
    }
    int y, m, d;
    int32_t days = ru_day(epoch);
    ru_civil_from_days(days, &y, &m, &d);
    int n = ru_append(out, cap, 0, kDays[(int)(((days % 7) + 11) % 7)]);
    n = ru_append_char(out, cap, n, ' ');
    n = ru_append_int(out, cap, n, d);
    n = ru_append_char(out, cap, n, ' ');
    if (m >= 1 && m <= 12) {
        n = ru_append(out, cap, n, kMonths[m - 1]);
    }
    (void)n;
}

void ru_clock(int32_t epoch, char* out, int cap) {
    if (out == NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    if (epoch < 0) {
        epoch = 0;
    }
    int32_t sod = epoch % 86400;
    int hh = (int)(sod / 3600);
    int mm = (int)((sod % 3600) / 60);
    int n = 0;
    if (hh < 10) {
        n = ru_append_char(out, cap, n, '0');
    }
    n = ru_append_int(out, cap, n, hh);
    n = ru_append_char(out, cap, n, ':');
    if (mm < 10) {
        n = ru_append_char(out, cap, n, '0');
    }
    (void)ru_append_int(out, cap, n, mm);
}

void ru_weekday(int32_t epoch, char* out, int cap) {
    if (out == NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    if (epoch <= 0) {
        return;
    }
    int32_t days = ru_day(epoch);
    ru_copy(out, cap, kDays[(int)(((days % 7) + 11) % 7)]);
}
