#pragma once
/* Minimal strict JSON scanner and Reddit feed/thread extractors.
 * No DOM: fields are captured directly into bounded structures. */

typedef struct {
    const char *s;
    size_t len;
    size_t pos;
} lj_t;

typedef struct {
    char *buf;
    size_t cap;
    size_t len;
    bool trunc;
} lj_str_t;

static inline bool lj_eof(const lj_t *j) { return j->pos >= j->len; }
static inline int lj_peek(const lj_t *j) {
    return j->pos < j->len ? (unsigned char)j->s[j->pos] : -1;
}
static inline void lj_ws(lj_t *j) {
    while (j->pos < j->len) {
        char c = j->s[j->pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') ++j->pos;
        else break;
    }
}
static inline bool lj_take(lj_t *j, char c) {
    lj_ws(j);
    if (j->pos < j->len && j->s[j->pos] == c) {
        ++j->pos;
        return true;
    }
    return false;
}
static inline void lj_str_init(lj_str_t *st, char *buf, size_t cap) {
    st->buf = buf;
    st->cap = cap;
    st->len = 0;
    st->trunc = false;
    if (buf != NULL && cap > 0) buf[0] = '\0';
}
static inline void lj_str_putc(lj_str_t *st, char c) {
    if (st->buf == NULL || st->cap == 0) return;
    if (st->len + 1 >= st->cap) {
        st->trunc = true;
        return;
    }
    st->buf[st->len++] = c;
    st->buf[st->len] = '\0';
}
static inline void lj_str_put_bytes(lj_str_t *st, const char *bytes, size_t n) {
    if (st->buf == NULL || st->cap == 0) return;
    if (st->len + n + 1 > st->cap) {
        st->trunc = true;
        return;
    }
    for (size_t i = 0; i < n; ++i) st->buf[st->len++] = bytes[i];
    st->buf[st->len] = '\0';
}
static inline void lj_str_finish(lj_str_t *st) {
    if (st->buf == NULL || st->cap == 0) return;
    /* Trim an incomplete UTF-8 tail left by byte-by-byte truncation. */
    size_t i = st->len;
    while (i > 0 && (((uint8_t)st->buf[i - 1]) & 0xC0u) == 0x80u) --i;
    if (i > 0) {
        uint8_t lead = (uint8_t)st->buf[i - 1];
        size_t need = 1;
        if ((lead & 0xE0u) == 0xC0u) need = 2;
        else if ((lead & 0xF0u) == 0xE0u) need = 3;
        else if ((lead & 0xF8u) == 0xF0u) need = 4;
        if (st->len - (i - 1) < need) {
            st->len = i - 1;
            st->buf[st->len] = '\0';
        }
    }
}
static inline void lj_str_utf8(lj_str_t *st, uint32_t cp) {
    char b[4];
    size_t n = 0;
    if (cp <= 0x7Fu) {
        b[0] = (char)cp;
        n = 1;
    } else if (cp <= 0x7FFu) {
        b[0] = (char)(0xC0u | (cp >> 6));
        b[1] = (char)(0x80u | (cp & 0x3Fu));
        n = 2;
    } else if (cp <= 0xFFFFu) {
        b[0] = (char)(0xE0u | (cp >> 12));
        b[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        b[2] = (char)(0x80u | (cp & 0x3Fu));
        n = 3;
    } else if (cp <= 0x10FFFFu) {
        b[0] = (char)(0xF0u | (cp >> 18));
        b[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        b[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        b[3] = (char)(0x80u | (cp & 0x3Fu));
        n = 4;
    } else {
        b[0] = (char)0xEF; b[1] = (char)0xBF; b[2] = (char)0xBD;
        n = 3;
    }
    lj_str_put_bytes(st, b, n);
}
static inline int lj_hex(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static bool lj_parse_string(lj_t *j, lj_str_t *out) {
    lj_ws(j);
    if (!lj_take(j, '"')) return false;
    while (j->pos < j->len) {
        unsigned char c = (unsigned char)j->s[j->pos++];
        if (c == '"') {
            if (out != NULL) lj_str_finish(out);
            return true;
        }
        if (c < 0x20u) return false;
        if (c != '\\') {
            if (out != NULL) lj_str_putc(out, (char)c);
            continue;
        }
        if (j->pos >= j->len) return false;
        char e = j->s[j->pos++];
        char plain = 0;
        switch (e) {
            case '"': plain = '"'; break;
            case '\\': plain = '\\'; break;
            case '/': plain = '/'; break;
            case 'b': plain = '\b'; break;
            case 'f': plain = '\f'; break;
            case 'n': plain = '\n'; break;
            case 'r': plain = '\r'; break;
            case 't': plain = '\t'; break;
            case 'u': {
                if (j->pos + 4 > j->len) return false;
                uint32_t cp = 0;
                for (int k = 0; k < 4; ++k) {
                    int h = lj_hex((unsigned char)j->s[j->pos++]);
                    if (h < 0) return false;
                    cp = (cp << 4) | (uint32_t)h;
                }
                if (cp >= 0xD800u && cp <= 0xDBFFu) {
                    if (j->pos + 6 <= j->len && j->s[j->pos] == '\\' && j->s[j->pos + 1] == 'u') {
                        size_t save = j->pos;
                        j->pos += 2;
                        uint32_t lo = 0;
                        bool ok = true;
                        for (int k = 0; k < 4; ++k) {
                            int h = lj_hex((unsigned char)j->s[j->pos++]);
                            if (h < 0) { ok = false; break; }
                            lo = (lo << 4) | (uint32_t)h;
                        }
                        if (ok && lo >= 0xDC00u && lo <= 0xDFFFu) {
                            cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                        } else {
                            j->pos = save;
                            cp = 0xFFFDu;
                        }
                    } else {
                        cp = 0xFFFDu;
                    }
                } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                    cp = 0xFFFDu;
                }
                if (out != NULL) lj_str_utf8(out, cp);
                continue;
            }
            default: return false;
        }
        if (out != NULL) lj_str_putc(out, plain);
    }
    return false;
}
static bool lj_skip_value(lj_t *j, int depth) {
    if (depth > 64) return false;
    lj_ws(j);
    int c = lj_peek(j);
    if (c == '"') {
        return lj_parse_string(j, NULL);
    }
    if (c == '{') {
        ++j->pos;
        lj_ws(j);
        if (lj_take(j, '}')) return true;
        for (;;) {
            if (!lj_parse_string(j, NULL)) return false;
            if (!lj_take(j, ':')) return false;
            if (!lj_skip_value(j, depth + 1)) return false;
            lj_ws(j);
            if (lj_take(j, '}')) return true;
            if (!lj_take(j, ',')) return false;
        }
    }
    if (c == '[') {
        ++j->pos;
        lj_ws(j);
        if (lj_take(j, ']')) return true;
        for (;;) {
            if (!lj_skip_value(j, depth + 1)) return false;
            lj_ws(j);
            if (lj_take(j, ']')) return true;
            if (!lj_take(j, ',')) return false;
        }
    }
    if (c == 't') {
        if (j->pos + 4 <= j->len && lr_strncmp(j->s + j->pos, "true", 4) == 0) {
            j->pos += 4;
            return true;
        }
        return false;
    }
    if (c == 'f') {
        if (j->pos + 5 <= j->len && lr_strncmp(j->s + j->pos, "false", 5) == 0) {
            j->pos += 5;
            return true;
        }
        return false;
    }
    if (c == 'n') {
        if (j->pos + 4 <= j->len && lr_strncmp(j->s + j->pos, "null", 4) == 0) {
            j->pos += 4;
            return true;
        }
        return false;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        size_t p = j->pos;
        if (j->s[p] == '-') ++p;
        if (p >= j->len) return false;
        if (j->s[p] == '0') {
            ++p;
        } else if (j->s[p] >= '1' && j->s[p] <= '9') {
            while (p < j->len && j->s[p] >= '0' && j->s[p] <= '9') ++p;
        } else {
            return false;
        }
        if (p < j->len && j->s[p] == '.') {
            ++p;
            if (p >= j->len || j->s[p] < '0' || j->s[p] > '9') return false;
            while (p < j->len && j->s[p] >= '0' && j->s[p] <= '9') ++p;
        }
        if (p < j->len && (j->s[p] == 'e' || j->s[p] == 'E')) {
            ++p;
            if (p < j->len && (j->s[p] == '+' || j->s[p] == '-')) ++p;
            if (p >= j->len || j->s[p] < '0' || j->s[p] > '9') return false;
            while (p < j->len && j->s[p] >= '0' && j->s[p] <= '9') ++p;
        }
        j->pos = p;
        return true;
    }
    return false;
}
static bool lj_parse_int64(lj_t *j, int64_t *out) {
    lj_ws(j);
    size_t p = j->pos;
    bool neg = false;
    if (p < j->len && j->s[p] == '-') { neg = true; ++p; }
    if (p >= j->len || j->s[p] < '0' || j->s[p] > '9') return false;
    if (j->s[p] == '0') {
        ++p;
    } else {
        while (p < j->len && j->s[p] >= '0' && j->s[p] <= '9') ++p;
    }
    size_t int_end = p;
    if (p < j->len && j->s[p] == '.') {
        ++p;
        if (p >= j->len || j->s[p] < '0' || j->s[p] > '9') return false;
        while (p < j->len && j->s[p] >= '0' && j->s[p] <= '9') ++p;
    }
    if (p < j->len && (j->s[p] == 'e' || j->s[p] == 'E')) {
        ++p;
        if (p < j->len && (j->s[p] == '+' || j->s[p] == '-')) ++p;
        if (p >= j->len || j->s[p] < '0' || j->s[p] > '9') return false;
        while (p < j->len && j->s[p] >= '0' && j->s[p] <= '9') ++p;
    }
    size_t d = j->pos + (neg ? 1 : 0);
    uint64_t v = 0;
    bool clamped = false;
    while (d < int_end) {
        unsigned digit = (unsigned)(j->s[d] - '0');
        if (v > 922337203685477580ULL || (v == 922337203685477580ULL && digit > 7)) {
            clamped = true;
            break;
        }
        v = v * 10ULL + digit;
        ++d;
    }
    if (clamped) v = 9223372036854775807ULL;
    if (out != NULL) {
        if (neg) *out = clamped ? (-9223372036854775807LL - 1) : -(int64_t)v;
        else *out = (int64_t)v;
    }
    j->pos = p;
    return true;
}
static bool lj_parse_bool(lj_t *j, bool *out) {
    lj_ws(j);
    if (j->pos + 4 <= j->len && lr_strncmp(j->s + j->pos, "true", 4) == 0) {
        j->pos += 4;
        if (out != NULL) *out = true;
        return true;
    }
    if (j->pos + 5 <= j->len && lr_strncmp(j->s + j->pos, "false", 5) == 0) {
        j->pos += 5;
        if (out != NULL) *out = false;
        return true;
    }
    return false;
}
static bool lj_parse_null(lj_t *j) {
    lj_ws(j);
    if (j->pos + 4 <= j->len && lr_strncmp(j->s + j->pos, "null", 4) == 0) {
        j->pos += 4;
        return true;
    }
    return false;
}
static bool lj_read_key(lj_t *j, char *key, size_t cap) {
    lj_str_t st;
    lj_str_init(&st, key, cap);
    if (!lj_parse_string(j, &st)) return false;
    return lj_take(j, ':');
}
static bool lj_read_string_or_null(lj_t *j, char *out, size_t cap) {
    lj_ws(j);
    if (lj_peek(j) == 'n') {
        if (!lj_parse_null(j)) return false;
        if (out != NULL && cap > 0) out[0] = '\0';
        return true;
    }
    lj_str_t st;
    lj_str_init(&st, out, cap);
    return lj_parse_string(j, &st);
}
static bool lj_skip_or_capture_bool(lj_t *j, bool *out, bool *is_null) {
    lj_ws(j);
    if (lj_peek(j) == 'n') {
        if (!lj_parse_null(j)) return false;
        if (is_null != NULL) *is_null = true;
        if (out != NULL) *out = false;
        return true;
    }
    if (is_null != NULL) *is_null = false;
    return lj_parse_bool(j, out);
}
static bool lj_skip_or_capture_num_null(lj_t *j, int64_t *out, bool *is_null) {
    lj_ws(j);
    if (lj_peek(j) == 'n') {
        if (!lj_parse_null(j)) return false;
        if (is_null != NULL) *is_null = true;
        if (out != NULL) *out = 0;
        return true;
    }
    if (is_null != NULL) *is_null = false;
    return lj_parse_int64(j, out);
}

/* ---- Reddit post data ---- */
typedef struct {
    char *body;
    size_t body_cap;
    char id[LURK_ID_LEN];
    char subreddit[LURK_SUB_LEN];
    char author[LURK_AUTHOR_LEN];
    char title[LURK_TITLE_LEN];
    int64_t created_utc;
    int32_t score;
    int32_t num_comments;
    bool is_self;
    bool has_poll;
    bool saw_is_self;
    bool saw_id;
} lj_post_fields_t;

static bool lj_parse_post_data(lj_t *j, lj_post_fields_t *pf) {
    if (!lj_take(j, '{')) return false;
    lr_zero(pf->id, sizeof(pf->id));
    lr_zero(pf->subreddit, sizeof(pf->subreddit));
    lr_zero(pf->author, sizeof(pf->author));
    lr_zero(pf->title, sizeof(pf->title));
    if (pf->body != NULL && pf->body_cap > 0) pf->body[0] = '\0';
    pf->created_utc = 0;
    pf->score = 0;
    pf->num_comments = 0;
    pf->is_self = false;
    pf->has_poll = false;
    pf->saw_is_self = false;
    pf->saw_id = false;
    lj_ws(j);
    if (lj_take(j, '}')) return true;
    for (;;) {
        char key[48];
        if (!lj_read_key(j, key, sizeof(key))) return false;
        lj_ws(j);
        if (lr_streq(key, "id")) {
            if (!lj_read_string_or_null(j, pf->id, sizeof(pf->id))) return false;
            pf->saw_id = true;
        } else if (lr_streq(key, "subreddit")) {
            if (!lj_read_string_or_null(j, pf->subreddit, sizeof(pf->subreddit))) return false;
        } else if (lr_streq(key, "author")) {
            if (!lj_read_string_or_null(j, pf->author, sizeof(pf->author))) return false;
        } else if (lr_streq(key, "title")) {
            if (!lj_read_string_or_null(j, pf->title, sizeof(pf->title))) return false;
        } else if (lr_streq(key, "selftext")) {
            if (pf->body != NULL && pf->body_cap > 0) {
                if (!lj_read_string_or_null(j, pf->body, pf->body_cap)) return false;
            } else {
                if (lj_peek(j) == 'n') {
                    if (!lj_parse_null(j)) return false;
                } else if (!lj_parse_string(j, NULL)) return false;
            }
        } else if (lr_streq(key, "created_utc")) {
            int64_t v;
            if (!lj_skip_or_capture_num_null(j, &v, NULL)) return false;
            pf->created_utc = v;
        } else if (lr_streq(key, "score")) {
            int64_t v;
            if (!lj_skip_or_capture_num_null(j, &v, NULL)) return false;
            if (v > 2147483647LL) v = 2147483647LL;
            if (v < -2147483648LL) v = -2147483648LL;
            pf->score = (int32_t)v;
        } else if (lr_streq(key, "num_comments")) {
            int64_t v;
            if (!lj_skip_or_capture_num_null(j, &v, NULL)) return false;
            if (v > 2147483647LL) v = 2147483647LL;
            if (v < 0) v = 0;
            pf->num_comments = (int32_t)v;
        } else if (lr_streq(key, "is_self")) {
            bool v;
            if (!lj_skip_or_capture_bool(j, &v, NULL)) return false;
            pf->is_self = v;
            pf->saw_is_self = true;
        } else if (lr_streq(key, "poll_data")) {
            lj_ws(j);
            if (lj_peek(j) != 'n') pf->has_poll = true;
            if (!lj_skip_value(j, 1)) return false;
        } else {
            if (!lj_skip_value(j, 1)) return false;
        }
        lj_ws(j);
        if (lj_take(j, '}')) return true;
        if (!lj_take(j, ',')) return false;
    }
}

static bool lj_parse_feed_item(lj_t *j, lj_post_fields_t *pf, bool seen_kind, bool is_t3,
                               lurk_feed_t *out, bool *truncated) {
    if (!lj_take(j, '{')) return false;
    lj_ws(j);
    if (lj_take(j, '}')) return true;
    bool have_kind = false;
    bool kind_t3 = false;
    for (;;) {
        char key[48];
        if (!lj_read_key(j, key, sizeof(key))) return false;
        if (lr_streq(key, "kind")) {
            char kind[16];
            if (!lj_read_string_or_null(j, kind, sizeof(kind))) return false;
            have_kind = true;
            kind_t3 = lr_streq(kind, "t3");
        } else if (lr_streq(key, "data")) {
            if (!lj_parse_post_data(j, pf)) return false;
        } else {
            if (!lj_skip_value(j, 1)) return false;
        }
        lj_ws(j);
        if (lj_take(j, '}')) break;
        if (!lj_take(j, ',')) return false;
    }
    (void)seen_kind; (void)is_t3;
    if (have_kind && !kind_t3) return true;
    if (!pf->saw_id || !lr_valid_id(pf->id)) return true;
    if (!pf->saw_is_self || !pf->is_self) return true;
    if (pf->has_poll) return true;
    if (out == NULL) return true;
    if (out->count >= LURK_MAX_FEED_POSTS) {
        if (truncated != NULL) *truncated = true;
        return true;
    }
    lurk_feed_post_t *p = &out->posts[out->count++];
    lr_zero(p, sizeof(*p));
    lr_copy(p->id, sizeof(p->id), pf->id);
    lr_copy(p->subreddit, sizeof(p->subreddit), pf->subreddit);
    lr_copy(p->author, sizeof(p->author), pf->author);
    lr_copy(p->title, sizeof(p->title), pf->title);
    lr_copy_utf8(p->body, sizeof(p->body), pf->body);
    p->created_utc = pf->created_utc;
    p->score = pf->score;
    p->num_comments = pf->num_comments;
    return true;
}

static bool lj_parse_feed_listing_data(lj_t *j, lj_post_fields_t *pf, lurk_feed_t *out, bool *truncated) {
    if (!lj_take(j, '{')) return false;
    lj_ws(j);
    if (lj_take(j, '}')) return true;
    for (;;) {
        char key[48];
        if (!lj_read_key(j, key, sizeof(key))) return false;
        if (lr_streq(key, "children")) {
            if (!lj_take(j, '[')) return false;
            lj_ws(j);
            if (!lj_take(j, ']')) {
                for (;;) {
                    if (!lj_parse_feed_item(j, pf, false, false, out, truncated)) return false;
                    lj_ws(j);
                    if (lj_take(j, ']')) break;
                    if (!lj_take(j, ',')) return false;
                }
            }
        } else {
            if (!lj_skip_value(j, 1)) return false;
        }
        lj_ws(j);
        if (lj_take(j, '}')) return true;
        if (!lj_take(j, ',')) return false;
    }
}

static bool lj_parse_feed_root(lj_t *j, lj_post_fields_t *pf, lurk_feed_t *out, bool *truncated) {
    if (!lj_take(j, '{')) return false;
    lj_ws(j);
    if (lj_take(j, '}')) return false;
    for (;;) {
        char key[48];
        if (!lj_read_key(j, key, sizeof(key))) return false;
        if (lr_streq(key, "data")) {
            if (!lj_parse_feed_listing_data(j, pf, out, truncated)) return false;
        } else {
            if (!lj_skip_value(j, 1)) return false;
        }
        lj_ws(j);
        if (lj_take(j, '}')) return true;
        if (!lj_take(j, ',')) return false;
    }
}

static char lj_feed_body_scratch[LURK_FEED_BODY_LEN];

static bool lurk_parse_feed_json(const char *json, size_t len, lurk_feed_t *out, bool *truncated) {
    if (json == NULL || out == NULL) return false;
    if (truncated != NULL) *truncated = false;
    lj_post_fields_t pf;
    lr_zero(&pf, sizeof(pf));
    pf.body = lj_feed_body_scratch;
    pf.body_cap = sizeof(lj_feed_body_scratch);
    lj_t j;
    j.s = json;
    j.len = len;
    j.pos = 0;
    if (!lj_parse_feed_root(&j, &pf, out, truncated)) return false;
    lj_ws(&j);
    return lj_eof(&j);
}

/* ---- Reddit thread ---- */
typedef struct {
    lurk_thread_t *out;
    const char *const *prev_ids;
    int32_t prev_count;
    bool have_prev;
    uint8_t trunc_flags;
    int32_t count;
} lj_thread_ctx_t;

static lurk_comment_t lj_comment_scratch[LURK_MAX_REPLY_DEPTH + 3];
static lurk_post_t lj_post_scratch;
static lj_post_fields_t lj_post_fields_scratch;
static char lj_post_body_scratch[LURK_POST_BODY_LEN];

static bool lj_parse_comment_data(lj_t *j, lurk_comment_t *c, size_t *replies_at, bool *replies_object) {
    if (!lj_take(j, '{')) return false;
    lr_zero(c, sizeof(*c));
    *replies_at = 0;
    *replies_object = false;
    lj_ws(j);
    if (lj_take(j, '}')) return true;
    for (;;) {
        char key[48];
        if (!lj_read_key(j, key, sizeof(key))) return false;
        if (lr_streq(key, "id")) {
            char raw[LURK_ID_LEN + 4];
            if (!lj_read_string_or_null(j, raw, sizeof(raw))) return false;
            const char *id = raw;
            if (lr_startswith(raw, "t1_")) id = raw + 3;
            lr_copy(c->id, sizeof(c->id), id);
        } else if (lr_streq(key, "parent_id")) {
            if (!lj_read_string_or_null(j, c->parent_id, sizeof(c->parent_id))) return false;
        } else if (lr_streq(key, "author")) {
            if (!lj_read_string_or_null(j, c->author, sizeof(c->author))) return false;
        } else if (lr_streq(key, "body")) {
            if (!lj_read_string_or_null(j, c->body, sizeof(c->body))) return false;
        } else if (lr_streq(key, "created_utc")) {
            int64_t v;
            if (!lj_skip_or_capture_num_null(j, &v, NULL)) return false;
            c->created_utc = v;
        } else if (lr_streq(key, "score")) {
            int64_t v;
            if (!lj_skip_or_capture_num_null(j, &v, NULL)) return false;
            if (v > 2147483647LL) v = 2147483647LL;
            if (v < -2147483648LL) v = -2147483648LL;
            c->score = (int32_t)v;
        } else if (lr_streq(key, "replies")) {
            lj_ws(j);
            size_t at = j->pos;
            int pc = lj_peek(j);
            if (pc == '{') {
                *replies_at = at;
                *replies_object = true;
            }
            if (!lj_skip_value(j, 1)) return false;
        } else {
            if (!lj_skip_value(j, 1)) return false;
        }
        lj_ws(j);
        if (lj_take(j, '}')) return true;
        if (!lj_take(j, ',')) return false;
    }
}

static bool lj_parse_comments_listing(lj_t *j, int depth, lj_thread_ctx_t *ctx);

static bool lj_parse_comment_item(lj_t *j, int depth, lj_thread_ctx_t *ctx) {
    if (!lj_take(j, '{')) return false;
    lj_ws(j);
    char kind[16];
    kind[0] = '\0';
    size_t replies_at = 0;
    bool replies_object = false;
    bool have_data = false;
    int slot = depth;
    if (slot < 1) slot = 1;
    if (slot >= (int)(sizeof(lj_comment_scratch) / sizeof(lj_comment_scratch[0]))) {
        slot = (int)(sizeof(lj_comment_scratch) / sizeof(lj_comment_scratch[0])) - 1;
    }
    lurk_comment_t *c = &lj_comment_scratch[slot];
    lr_zero(c, sizeof(*c));
    if (lj_take(j, '}')) return true;
    for (;;) {
        char key[48];
        if (!lj_read_key(j, key, sizeof(key))) return false;
        if (lr_streq(key, "kind")) {
            if (!lj_read_string_or_null(j, kind, sizeof(kind))) return false;
        } else if (lr_streq(key, "data")) {
            if (!lj_parse_comment_data(j, c, &replies_at, &replies_object)) return false;
            have_data = true;
        } else {
            if (!lj_skip_value(j, 1)) return false;
        }
        lj_ws(j);
        if (lj_take(j, '}')) break;
        if (!lj_take(j, ',')) return false;
    }
    if (!have_data) return true;
    if (lr_streq(kind, "more")) {
        ctx->trunc_flags |= LURK_TRUNC_MORE;
        return true;
    }
    if (!lr_streq(kind, "t1")) return true;
    if (c->id[0] == '\0' || !lr_valid_id(c->id)) return true;
    bool room = true;
    if (depth > LURK_MAX_REPLY_DEPTH) {
        ctx->trunc_flags |= LURK_TRUNC_DEPTH;
        room = false;
    }
    if (ctx->count >= LURK_MAX_COMMENTS) {
        ctx->trunc_flags |= LURK_TRUNC_COUNT;
        room = false;
    }
    if (room) {
        if (ctx->out != NULL) {
            lurk_comment_t *dst = &ctx->out->comments[ctx->count];
            *dst = *c;
            dst->depth = (uint8_t)(depth < 1 ? 1 : depth);
            dst->flags = 0;
            if (ctx->have_prev) {
                bool found = false;
                for (int32_t i = 0; i < ctx->prev_count; ++i) {
                    if (ctx->prev_ids != NULL && lr_streq(ctx->prev_ids[i], c->id)) {
                        found = true;
                        break;
                    }
                }
                if (!found) dst->flags |= LURK_COMMENT_NEW;
            }
        }
        ctx->count++;
    }
    if (replies_object) {
        if (room || depth <= LURK_MAX_REPLY_DEPTH) {
            lj_t rj = *j;
            rj.pos = replies_at;
            lj_ws(&rj);
            if (lj_take(&rj, '{')) {
                rj.pos -= 1;
                if (!lj_parse_comments_listing(&rj, depth + 1, ctx)) return false;
            } else {
                return false;
            }
        } else {
            /* Replies exist below a capped/too-deep comment. */
            if (ctx->count >= LURK_MAX_COMMENTS) ctx->trunc_flags |= LURK_TRUNC_COUNT;
            else ctx->trunc_flags |= LURK_TRUNC_DEPTH;
        }
    }
    return true;
}

static bool lj_parse_comments_listing_data(lj_t *j, int depth, lj_thread_ctx_t *ctx) {
    if (!lj_take(j, '{')) return false;
    lj_ws(j);
    if (lj_take(j, '}')) return true;
    for (;;) {
        char key[48];
        if (!lj_read_key(j, key, sizeof(key))) return false;
        if (lr_streq(key, "children")) {
            if (!lj_take(j, '[')) return false;
            lj_ws(j);
            if (!lj_take(j, ']')) {
                for (;;) {
                    if (!lj_parse_comment_item(j, depth, ctx)) return false;
                    lj_ws(j);
                    if (lj_take(j, ']')) break;
                    if (!lj_take(j, ',')) return false;
                }
            }
        } else {
            if (!lj_skip_value(j, 1)) return false;
        }
        lj_ws(j);
        if (lj_take(j, '}')) return true;
        if (!lj_take(j, ',')) return false;
    }
}

static bool lj_parse_comments_listing(lj_t *j, int depth, lj_thread_ctx_t *ctx) {
    if (!lj_take(j, '{')) return false;
    lj_ws(j);
    if (lj_take(j, '}')) return false;
    for (;;) {
        char key[48];
        if (!lj_read_key(j, key, sizeof(key))) return false;
        if (lr_streq(key, "data")) {
            if (!lj_parse_comments_listing_data(j, depth, ctx)) return false;
        } else {
            if (!lj_skip_value(j, 1)) return false;
        }
        lj_ws(j);
        if (lj_take(j, '}')) return true;
        if (!lj_take(j, ',')) return false;
    }
}

static bool lj_parse_thread_post_listing(lj_t *j) {
    if (!lj_take(j, '{')) return false;
    lj_ws(j);
    bool got = false;
    if (lj_take(j, '}')) return false;
    for (;;) {
        char key[48];
        if (!lj_read_key(j, key, sizeof(key))) return false;
        if (lr_streq(key, "data")) {
            if (!lj_take(j, '{')) return false;
            lj_ws(j);
            if (!lj_take(j, '}')) {
                for (;;) {
                    char k2[48];
                    if (!lj_read_key(j, k2, sizeof(k2))) return false;
                    if (lr_streq(k2, "children")) {
                        if (!lj_take(j, '[')) return false;
                        lj_ws(j);
                        if (!lj_take(j, ']')) {
                            for (;;) {
                                if (!lj_take(j, '{')) return false;
                                lj_ws(j);
                                char kind[16];
                                kind[0] = '\0';
                                bool have_data = false;
                                if (!lj_take(j, '}')) {
                                    for (;;) {
                                        char ik[48];
                                        if (!lj_read_key(j, ik, sizeof(ik))) return false;
                                        if (lr_streq(ik, "kind")) {
                                            if (!lj_read_string_or_null(j, kind, sizeof(kind))) return false;
                                        } else if (lr_streq(ik, "data")) {
                                            lj_post_fields_scratch.body = lj_post_body_scratch;
                                            lj_post_fields_scratch.body_cap = sizeof(lj_post_body_scratch);
                                            if (!lj_parse_post_data(j, &lj_post_fields_scratch)) return false;
                                            have_data = true;
                                        } else {
                                            if (!lj_skip_value(j, 1)) return false;
                                        }
                                        lj_ws(j);
                                        if (lj_take(j, '}')) break;
                                        if (!lj_take(j, ',')) return false;
                                    }
                                }
                                if (!got && have_data && lr_streq(kind, "t3") &&
                                    lj_post_fields_scratch.saw_id &&
                                    lr_valid_id(lj_post_fields_scratch.id)) {
                                    lr_zero(&lj_post_scratch, sizeof(lj_post_scratch));
                                    lr_copy(lj_post_scratch.id, sizeof(lj_post_scratch.id), lj_post_fields_scratch.id);
                                    lr_copy(lj_post_scratch.subreddit, sizeof(lj_post_scratch.subreddit),
                                            lj_post_fields_scratch.subreddit);
                                    lr_copy(lj_post_scratch.author, sizeof(lj_post_scratch.author),
                                            lj_post_fields_scratch.author);
                                    lr_copy(lj_post_scratch.title, sizeof(lj_post_scratch.title),
                                            lj_post_fields_scratch.title);
                                    lr_copy_utf8(lj_post_scratch.body, sizeof(lj_post_scratch.body),
                                                 lj_post_body_scratch);
                                    lj_post_scratch.created_utc = lj_post_fields_scratch.created_utc;
                                    lj_post_scratch.score = lj_post_fields_scratch.score;
                                    lj_post_scratch.num_comments = lj_post_fields_scratch.num_comments;
                                    got = true;
                                }
                                lj_ws(j);
                                if (lj_take(j, ']')) break;
                                if (!lj_take(j, ',')) return false;
                            }
                        }
                    } else {
                        if (!lj_skip_value(j, 1)) return false;
                    }
                    lj_ws(j);
                    if (lj_take(j, '}')) break;
                    if (!lj_take(j, ',')) return false;
                }
            }
        } else {
            if (!lj_skip_value(j, 1)) return false;
        }
        lj_ws(j);
        if (lj_take(j, '}')) break;
        if (!lj_take(j, ',')) return false;
    }
    return got;
}

static bool lurk_parse_thread_json(const char *json, size_t len, const char *want_id,
                                   const char *const *prev_ids, int32_t prev_count,
                                   bool have_prev, lurk_thread_t *out) {
    if (json == NULL) return false;
    lj_t j;
    j.s = json;
    j.len = len;
    j.pos = 0;
    bool store = out != NULL;
    if (!lj_take(&j, '[')) return false;
    if (!lj_parse_thread_post_listing(&j)) return false;
    if (want_id != NULL && want_id[0] != '\0' &&
        !lr_streq(lj_post_scratch.id, want_id)) {
        return false;
    }
    if (!lj_take(&j, ',')) return false;
    lj_thread_ctx_t ctx;
    lr_zero(&ctx, sizeof(ctx));
    ctx.out = out;
    ctx.prev_ids = prev_ids;
    ctx.prev_count = prev_count;
    ctx.have_prev = have_prev;
    if (!lj_parse_comments_listing(&j, 1, &ctx)) return false;
    /* optional trailing elements */
    lj_ws(&j);
    while (lj_take(&j, ',')) {
        if (!lj_skip_value(&j, 1)) return false;
        lj_ws(&j);
    }
    if (!lj_take(&j, ']')) return false;
    lj_ws(&j);
    if (!lj_eof(&j)) return false;
    if (store && out != NULL) {
        out->post = lj_post_scratch;
        out->trunc_flags = ctx.trunc_flags;
        out->comment_count = ctx.count;
        out->updated_utc = 0;
    }
    return true;
}
