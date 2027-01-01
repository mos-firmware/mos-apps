#pragma once
/* Lurk shared types, limits and small freestanding helpers. */

#include "mos_api.h"

/* ---- fixed limits (all data is bounded; no dynamic allocation) ---- */
#define LURK_MAX_SUBS        8
#define LURK_MAX_FEED_POSTS  64
#define LURK_MAX_COMMENTS    200
#define LURK_MAX_REPLY_DEPTH 8
#define LURK_VISUAL_DEPTH    4
#define LURK_MAX_DISMISSED   256
#define LURK_MAX_KEPT        16
#define LURK_MAX_POSITIONS   16

#define LURK_SUB_LEN         40
#define LURK_ID_LEN          24
#define LURK_AUTHOR_LEN      48
#define LURK_TITLE_LEN       160
#define LURK_FEED_BODY_LEN   768
#define LURK_POST_BODY_LEN   2560
#define LURK_COMMENT_LEN     640
#define LURK_SOURCE_LEN      128
#define LURK_LINE_MAX        8192
#define LURK_RESPONSE_MAX    294912 /* 288 KiB */
#define LURK_WRAP_LINES_MAX  512
#define LURK_DRAW_LINE_MAX   256

#define LURK_AGE_DEFAULT     86400
#define LURK_DISMISS_RETENTION (45LL * 86400LL)

/* ---- state ---- */
typedef struct {
    char name[LURK_SUB_LEN];
    int32_t age_override; /* 0 = use global default */
    int32_t cap_override; /* 0 = use global default */
} lurk_sub_t;

typedef struct {
    char id[LURK_ID_LEN];
    int64_t dismissed_at;
} lurk_dismissed_t;

typedef struct {
    char id[LURK_ID_LEN];
    char subreddit[LURK_SUB_LEN];
    char title[LURK_TITLE_LEN];
    int64_t created_utc;
    int32_t score;
    int32_t num_comments;
    int64_t updated_utc;
} lurk_kept_t;

typedef struct {
    char post_id[LURK_ID_LEN];
    char anchor_id[LURK_ID_LEN];
    int32_t page;
    int32_t offset;
    int64_t updated_utc;
} lurk_position_t;

typedef struct {
    int32_t reading_mode;      /* 0 = Pages (default), 1 = Scroll */
    int32_t after_read_default;/* 0 = Delete and move on, 1 = Keep following */
    int32_t default_age;
    int32_t default_cap;
    int32_t feed_interval;     /* seconds; 0 = manual */
    char source[LURK_SOURCE_LEN];

    int32_t sub_count;
    lurk_sub_t subs[LURK_MAX_SUBS];

    int32_t kept_count;
    lurk_kept_t kept[LURK_MAX_KEPT];

    int32_t dismissed_count;
    lurk_dismissed_t dismissed[LURK_MAX_DISMISSED];

    int32_t pos_count;
    lurk_position_t positions[LURK_MAX_POSITIONS];
} lurk_state_t;

/* ---- feed and thread snapshots ---- */
typedef struct {
    char id[LURK_ID_LEN];
    char subreddit[LURK_SUB_LEN];
    char author[LURK_AUTHOR_LEN];
    char title[LURK_TITLE_LEN];
    char body[LURK_FEED_BODY_LEN];
    int64_t created_utc;
    int32_t score;
    int32_t num_comments;
} lurk_feed_post_t;

typedef struct {
    int32_t count;
    int64_t updated_utc;
    lurk_feed_post_t posts[LURK_MAX_FEED_POSTS];
} lurk_feed_t;

typedef struct {
    char id[LURK_ID_LEN];
    char subreddit[LURK_SUB_LEN];
    char author[LURK_AUTHOR_LEN];
    char title[LURK_TITLE_LEN];
    char body[LURK_POST_BODY_LEN];
    int64_t created_utc;
    int32_t score;
    int32_t num_comments;
} lurk_post_t;

#define LURK_COMMENT_NEW 1u
typedef struct {
    char id[LURK_ID_LEN];
    char parent_id[LURK_ID_LEN];
    char author[LURK_AUTHOR_LEN];
    char body[LURK_COMMENT_LEN];
    int64_t created_utc;
    int32_t score;
    uint8_t depth;
    uint8_t flags;
} lurk_comment_t;

#define LURK_TRUNC_COUNT 1u
#define LURK_TRUNC_DEPTH 2u
#define LURK_TRUNC_MORE  4u
typedef struct {
    lurk_post_t post;
    int64_t updated_utc;
    uint8_t trunc_flags;
    int32_t comment_count;
    lurk_comment_t comments[LURK_MAX_COMMENTS];
} lurk_thread_t;

/* ---- small freestanding helpers ---- */
static inline bool lr_is_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}
static inline size_t lr_strlen(const char *s) {
    size_t n = 0;
    if (s == NULL) return 0;
    while (s[n] != '\0') ++n;
    return n;
}
static inline void lr_zero(void *p, size_t n) {
    uint8_t *b = (uint8_t *)p;
    for (size_t i = 0; i < n; ++i) b[i] = 0;
}
static inline void lr_copy(char *dst, size_t cap, const char *src) {
    if (cap == 0) return;
    size_t i = 0;
    if (src != NULL) {
        while (i + 1 < cap && src[i] != '\0') {
            dst[i] = src[i];
            ++i;
        }
    }
    dst[i] = '\0';
}
static inline void lr_copy_n(char *dst, size_t cap, const char *src, size_t n) {
    if (cap == 0) return;
    size_t i = 0;
    if (src != NULL) {
        while (i + 1 < cap && i < n && src[i] != '\0') {
            dst[i] = src[i];
            ++i;
        }
    }
    dst[i] = '\0';
}
/* Copy at most cap-1 bytes without splitting a UTF-8 sequence. */
static inline void lr_copy_utf8(char *dst, size_t cap, const char *src) {
    if (cap == 0) return;
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    size_t n = lr_strlen(src);
    size_t take = n < cap - 1 ? n : cap - 1;
    if (take < n) {
        while (take > 0 && (((uint8_t)src[take]) & 0xC0u) == 0x80u) --take;
    }
    for (size_t i = 0; i < take; ++i) dst[i] = src[i];
    dst[take] = '\0';
}
static inline bool lr_streq(const char *a, const char *b) {
    if (a == NULL || b == NULL) return a == b;
    while (*a != '\0' && *b != '\0') {
        if (*a != *b) return false;
        ++a;
        ++b;
    }
    return *a == *b;
}
static inline bool lr_startswith(const char *s, const char *prefix) {
    if (s == NULL || prefix == NULL) return false;
    while (*prefix != '\0') {
        if (*s != *prefix) return false;
        ++s;
        ++prefix;
    }
    return true;
}
static inline int lr_strncmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];
        if (ca != cb) return ca < cb ? -1 : 1;
        if (ca == '\0') return 0;
    }
    return 0;
}
static inline bool lr_contains(const char *hay, const char *needle) {
    if (hay == NULL || needle == NULL) return false;
    size_t n = lr_strlen(needle);
    if (n == 0) return true;
    for (const char *p = hay; *p != '\0'; ++p) {
        if (lr_strncmp(p, needle, n) == 0) return true;
    }
    return false;
}
static inline char lr_lower(char c) {
    if (c >= 'A' && c <= 'Z') return (char)(c - 'A' + 'a');
    return c;
}
static inline int lr_cmp_id(const char *a, const char *b) {
    return lr_strncmp(a, b, LURK_ID_LEN);
}
static inline int32_t lr_clamp_i32(int32_t v, int32_t lo, int32_t hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}
static inline int64_t lr_abs64(int64_t v) { return v < 0 ? -v : v; }

typedef struct {
    char *buf;
    size_t cap;
    size_t len;
    bool overflow;
} lr_builder_t;

static inline void lr_b_init(lr_builder_t *b, char *buf, size_t cap) {
    b->buf = buf;
    b->cap = cap;
    b->len = 0;
    b->overflow = cap == 0;
    if (cap > 0) buf[0] = '\0';
}
static inline void lr_b_putc(lr_builder_t *b, char c) {
    if (b->overflow) return;
    if (b->len + 1 >= b->cap) {
        b->overflow = true;
        return;
    }
    b->buf[b->len++] = c;
    b->buf[b->len] = '\0';
}
static inline void lr_b_puts(lr_builder_t *b, const char *s) {
    if (s == NULL) return;
    while (*s != '\0' && !b->overflow) lr_b_putc(b, *s++);
}
static inline void lr_b_putc_n(lr_builder_t *b, const char *s, size_t n) {
    if (s == NULL) return;
    for (size_t i = 0; i < n && !b->overflow; ++i) lr_b_putc(b, s[i]);
}
static inline int32_t lurk_parse_i64(const char *s, int64_t *out) {
    if (s == NULL || s[0] == '\0') return 0;
    bool neg = false;
    size_t i = 0;
    if (s[0] == '-') {
        neg = true;
        i = 1;
        if (s[i] == '\0') return 0;
    }
    uint64_t v = 0;
    for (; s[i] != '\0'; ++i) {
        if (s[i] < '0' || s[i] > '9') return 0;
        unsigned d = (unsigned)(s[i] - '0');
        if (v > 922337203685477580ULL || (v == 922337203685477580ULL && d > (neg ? 8u : 7u))) return 0;
        v = v * 10ULL + d;
    }
    if (neg) {
        if (v > 9223372036854775808ULL) return 0;
        *out = (v == 9223372036854775808ULL) ? (-9223372036854775807LL - 1) : -(int64_t)v;
    } else {
        *out = (int64_t)v;
    }
    return 1;
}

/* Freestanding RV32 has 32-bit divide but no libgcc 64-bit division.
 * All callers use positive divisors <= 86400. */
static inline uint64_t lr_div_small(uint64_t value, uint32_t divisor, uint32_t *rem) {
    uint32_t high = (uint32_t)(value >> 32);
    uint32_t low = (uint32_t)value;
    uint32_t r = high % divisor;
    uint32_t q = 0;
    if (high == 0) {
        q = low / divisor;
        r = low % divisor;
    } else {
        for (int i = 31; i >= 0; --i) {
            r = 2u * r + ((low >> i) & 1u);
            if (r >= divisor) {
                r -= divisor;
                q |= 1u << i;
            }
        }
    }
    if (rem) *rem = r;
    return ((uint64_t)(high / divisor) << 32) | q;
}
static inline void lr_b_int(lr_builder_t *b, int64_t v) {
    char tmp[24];
    int n = 0;
    uint64_t u;
    if (v < 0) {
        lr_b_putc(b, '-');
        u = (uint64_t)(-(v + 1)) + 1u;
    } else {
        u = (uint64_t)v;
    }
    do {
        uint32_t digit;
        u = lr_div_small(u, 10, &digit);
        tmp[n++] = (char)('0' + digit);
    } while (u != 0 && n < (int)sizeof(tmp));
    while (n > 0) lr_b_putc(b, tmp[--n]);
}
static inline void lr_b_escaped(lr_builder_t *b, const char *s) {
    if (s == NULL) return;
    for (const char *p = s; *p != '\0' && !b->overflow; ++p) {
        switch (*p) {
            case '\\': lr_b_puts(b, "\\\\"); break;
            case '\t': lr_b_puts(b, "\\t"); break;
            case '\n': lr_b_puts(b, "\\n"); break;
            case '\r': lr_b_puts(b, "\\r"); break;
            default: lr_b_putc(b, *p); break;
        }
    }
}
/* Returns false on malformed escape or overflow. */
static inline bool lr_unescape(const char *src, char *dst, size_t cap) {
    if (cap == 0) return false;
    size_t out = 0;
    for (size_t i = 0; src != NULL && src[i] != '\0'; ++i) {
        char c = src[i];
        if (c == '\\') {
            ++i;
            char e = src[i];
            if (e == '\\') c = '\\';
            else if (e == 't') c = '\t';
            else if (e == 'n') c = '\n';
            else if (e == 'r') c = '\r';
            else return false;
        }
        if (out + 1 >= cap) return false;
        dst[out++] = c;
    }
    dst[out] = '\0';
    return true;
}
static inline void lr_format_age(char *out, size_t cap, int64_t seconds) {
    lr_builder_t b;
    lr_b_init(&b, out, cap);
    if (seconds < 0) seconds = 0;
    if (seconds < 60) {
        lr_b_int(&b, seconds);
        lr_b_puts(&b, "s");
    } else if (seconds < 3600) {
        lr_b_int(&b, (uint32_t)seconds / 60);
        lr_b_puts(&b, "m");
    } else if (seconds < 86400) {
        lr_b_int(&b, (uint32_t)seconds / 3600);
        lr_b_puts(&b, "h");
    } else {
        lr_b_int(&b, lr_div_small(seconds, 86400, NULL));
        lr_b_puts(&b, "d");
    }
}
static inline void lr_format_ago(char *out, size_t cap, int64_t now, int64_t then) {
    if (then <= 0) {
        lr_copy(out, cap, "unknown");
        return;
    }
    int64_t d = now - then;
    if (d < 0) d = 0;
    lr_builder_t b;
    lr_b_init(&b, out, cap);
    if (d < 60) {
        lr_b_puts(&b, "just now");
    } else if (d < 3600) {
        lr_b_int(&b, (uint32_t)d / 60);
        lr_b_puts(&b, "m ago");
    } else if (d < 86400) {
        lr_b_int(&b, (uint32_t)d / 3600);
        lr_b_puts(&b, "h ago");
    } else {
        lr_b_int(&b, lr_div_small(d, 86400, NULL));
        lr_b_puts(&b, "d ago");
    }
}
static inline void lr_format_window(char *out, size_t cap, int32_t seconds) {
    lr_builder_t b;
    lr_b_init(&b, out, cap);
    if (seconds <= 0) {
        lr_b_puts(&b, "default");
    } else if (seconds < 86400) {
        lr_b_int(&b, seconds / 3600);
        lr_b_puts(&b, "h");
    } else if (seconds % 86400 == 0) {
        lr_b_int(&b, seconds / 86400);
        lr_b_puts(&b, "d");
    } else {
        lr_b_int(&b, seconds / 3600);
        lr_b_puts(&b, "h");
    }
}
static inline void lr_format_interval(char *out, size_t cap, int32_t seconds) {
    if (seconds <= 0) {
        lr_copy(out, cap, "Manual");
    } else if (seconds < 3600) {
        lr_builder_t b;
        lr_b_init(&b, out, cap);
        lr_b_int(&b, seconds / 60);
        lr_b_puts(&b, " min");
    } else {
        lr_builder_t b;
        lr_b_init(&b, out, cap);
        lr_b_int(&b, seconds / 3600);
        lr_b_puts(&b, seconds == 3600 ? " hour" : " hours");
    }
}
static inline bool lr_valid_age(int32_t v) {
    return v == 0 || v == 86400 || v == 259200 || v == 604800 || v == 2592000;
}
static inline bool lr_valid_cap(int32_t v) {
    return v == 0 || v == 10 || v == 25 || v == 50;
}
static inline bool lr_valid_interval(int32_t v) {
    return v == 0 || v == 900 || v == 3600;
}
static inline bool lr_valid_sub_name(const char *s) {
    if (s == NULL) return false;
    size_t n = lr_strlen(s);
    if (n == 0 || n >= LURK_SUB_LEN) return false;
    for (size_t i = 0; i < n; ++i) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    }
    return true;
}
static inline bool lr_valid_id(const char *s) {
    if (s == NULL) return false;
    size_t n = lr_strlen(s);
    if (n == 0 || n >= LURK_ID_LEN) return false;
    for (size_t i = 0; i < n; ++i) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    }
    return true;
}
static inline bool lr_valid_source(const char *s) {
    if (!lr_startswith(s, "https://")) return false;
    size_t n = lr_strlen(s);
    if (n <= 8 || n >= LURK_SOURCE_LEN) return false;
    for (size_t i = 8; i < n; ++i) {
        char c = s[i];
        if (c <= ' ' || c == '@' || c == '?' || c == '#') return false;
    }
    return true;
}
