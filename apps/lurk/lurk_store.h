#pragma once
/* Bounded line-based storage with write+rename saves. */

typedef enum {
    LURK_LOAD_OK = 0,
    LURK_LOAD_MISSING,
    LURK_LOAD_CORRUPT,
    LURK_LOAD_IO,
} lurk_load_status_t;

static bool lurk_storage_ready(const struct mos_api *api) {
    if (api == NULL) return false;
    if ((api->caps & MOS_CAP_STORAGE) == 0) return false;
    return api->file_open != NULL && api->file_read != NULL && api->file_write != NULL &&
           api->file_close != NULL && api->file_size != NULL && api->file_rename != NULL &&
           api->file_remove != NULL;
}

static int32_t lurk_parse_i32(const char *s, int32_t *out) {
    int64_t v;
    if (!lurk_parse_i64(s, &v)) return 0;
    if (v < -2147483648LL || v > 2147483647LL) return 0;
    *out = (int32_t)v;
    return 1;
}

static int lurk_split_tabs(char *line, char **fields, int max_fields) {
    int n = 0;
    char *p = line;
    for (;;) {
        if (n >= max_fields) return -1;
        fields[n++] = p;
        while (*p != '\0' && *p != '\t') ++p;
        if (*p == '\0') break;
        *p++ = '\0';
    }
    return n;
}

static bool lurk_write_all(const struct mos_api *api, void *file, const char *data, size_t len) {
    size_t at = 0;
    while (at < len) {
        int32_t w = api->file_write(api->host_context, file, data + at, (uint32_t)(len - at));
        if (w <= 0) return false;
        at += (size_t)w;
    }
    return true;
}

static char lurk_line_buf[LURK_LINE_MAX];
static char lurk_read_buf[LURK_LINE_MAX];

/* Emit a built line plus newline. Returns false on overflow or write error. */
static bool lurk_emit(const struct mos_api *api, void *file, lr_builder_t *b) {
    if (b->overflow) return false;
    lr_b_putc(b, '\n');
    if (b->overflow) return false;
    return lurk_write_all(api, file, b->buf, b->len);
}

typedef bool (*lurk_line_fn)(void *ctx, char *line, int lineno);

static lurk_load_status_t lurk_read_lines(const struct mos_api *api, const char *path,
                                          lurk_line_fn fn, void *ctx) {
    if (!lurk_storage_ready(api)) return LURK_LOAD_IO;
    void *f = api->file_open(api->host_context, path, MOS_FILE_READ);
    if (f == NULL) return LURK_LOAD_MISSING;
    int64_t fsize = api->file_size(api->host_context, f);
    if (fsize < 0 || fsize > 2 * 1024 * 1024) {
        api->file_close(api->host_context, f);
        return LURK_LOAD_CORRUPT;
    }
    char chunk[256];
    size_t len = 0;
    int lineno = 0;
    lurk_load_status_t result = LURK_LOAD_OK;
    for (;;) {
        int32_t n = api->file_read(api->host_context, f, chunk, sizeof(chunk));
        if (n < 0) {
            result = LURK_LOAD_IO;
            break;
        }
        if (n == 0) break;
        for (int32_t i = 0; i < n; ++i) {
            char c = chunk[i];
            if (c == '\n') {
                if (len > 0 && lurk_read_buf[len - 1] == '\r') --len;
                lurk_read_buf[len] = '\0';
                ++lineno;
                if (len > 0 && !fn(ctx, lurk_read_buf, lineno)) {
                    result = LURK_LOAD_CORRUPT;
                    break;
                }
                len = 0;
            } else {
                if (len + 1 >= sizeof(lurk_read_buf)) {
                    result = LURK_LOAD_CORRUPT;
                    break;
                }
                lurk_read_buf[len++] = c;
            }
        }
        if (result != LURK_LOAD_OK) break;
    }
    if (result == LURK_LOAD_OK && len > 0) {
        if (lurk_read_buf[len - 1] == '\r') --len;
        lurk_read_buf[len] = '\0';
        ++lineno;
        if (len > 0 && !fn(ctx, lurk_read_buf, lineno)) result = LURK_LOAD_CORRUPT;
    }
    api->file_close(api->host_context, f);
    return result;
}

/* Atomic save: write temp, then rename over final without removing the old save. */
typedef bool (*lurk_save_fn)(const struct mos_api *api, void *file, void *ctx);

static bool lurk_atomic_save(const struct mos_api *api, const char *final_path,
                             const char *temp_path, lurk_save_fn save, void *ctx) {
    if (!lurk_storage_ready(api)) return false;
    void *f = api->file_open(api->host_context, temp_path,
                             MOS_FILE_WRITE | MOS_FILE_CREATE | MOS_FILE_TRUNCATE);
    if (f == NULL) return false;
    bool ok = save(api, f, ctx);
    api->file_close(api->host_context, f);
    if (!ok) {
        api->file_remove(api->host_context, temp_path);
        return false;
    }
    mos_result_t rr = api->file_rename(api->host_context, temp_path, final_path);
    if (rr != MOS_OK) {
        api->file_remove(api->host_context, temp_path);
        return false;
    }
    return true;
}

/* ---- state ---- */
typedef struct {
    lurk_state_t *st;
    bool saw_header;
    bool saw_end;
    int lineno;
} lurk_state_load_t;

static bool lurk_state_line(void *vctx, char *line, int lineno) {
    lurk_state_load_t *c = (lurk_state_load_t *)vctx;
    lurk_state_t *st = c->st;
    c->lineno = lineno;
    if (c->saw_end) return false;
    char *f[16];
    int n = lurk_split_tabs(line, f, 16);
    if (n <= 0) return false;
    if (lineno == 1) {
        if (n != 2 || !lr_streq(f[0], "LURKSTATE") || !lr_streq(f[1], "1")) return false;
        c->saw_header = true;
        return true;
    }
    if (!c->saw_header) return false;
    if (lr_streq(f[0], "END")) {
        if (n != 1) return false;
        c->saw_end = true;
        return true;
    }
    if (lr_streq(f[0], "mode")) {
        int32_t v;
        if (n != 2 || !lurk_parse_i32(f[1], &v) || (v != 0 && v != 1)) return false;
        st->reading_mode = v;
    } else if (lr_streq(f[0], "after")) {
        int32_t v;
        if (n != 2 || !lurk_parse_i32(f[1], &v) || (v != 0 && v != 1)) return false;
        st->after_read_default = v;
    } else if (lr_streq(f[0], "age")) {
        int32_t v;
        if (n != 2 || !lurk_parse_i32(f[1], &v)) return false;
        if (!(v == 86400 || v == 259200 || v == 604800 || v == 2592000)) return false;
        st->default_age = v;
    } else if (lr_streq(f[0], "cap")) {
        int32_t v;
        if (n != 2 || !lurk_parse_i32(f[1], &v)) return false;
        if (!(v == 10 || v == 25 || v == 50)) return false;
        st->default_cap = v;
    } else if (lr_streq(f[0], "interval")) {
        int32_t v;
        if (n != 2 || !lurk_parse_i32(f[1], &v) || !lr_valid_interval(v)) return false;
        st->feed_interval = v;
    } else if (lr_streq(f[0], "source")) {
        char tmp[LURK_SOURCE_LEN * 2];
        if (n != 2 || !lr_unescape(f[1], tmp, sizeof(tmp)) || !lr_valid_source(tmp)) return false;
        lr_copy(st->source, sizeof(st->source), tmp);
    } else if (lr_streq(f[0], "sub")) {
        if (n != 4 || st->sub_count >= LURK_MAX_SUBS) return false;
        char name[LURK_SUB_LEN * 2];
        int32_t age, cap;
        if (!lr_unescape(f[1], name, sizeof(name)) || !lr_valid_sub_name(name)) return false;
        if (!lurk_parse_i32(f[2], &age) || !lr_valid_age(age)) return false;
        if (!lurk_parse_i32(f[3], &cap) || !lr_valid_cap(cap)) return false;
        for (int32_t i = 0; i < st->sub_count; ++i) {
            if (lr_streq(st->subs[i].name, name)) return false;
        }
        lurk_sub_t *sub = &st->subs[st->sub_count++];
        lr_zero(sub, sizeof(*sub));
        lr_copy(sub->name, sizeof(sub->name), name);
        sub->age_override = age;
        sub->cap_override = cap;
    } else if (lr_streq(f[0], "kept")) {
        if (n != 8 || st->kept_count >= LURK_MAX_KEPT) return false;
        if (!lr_valid_id(f[1])) return false;
        char sub[LURK_SUB_LEN * 2], title[LURK_TITLE_LEN * 2];
        int64_t created, updated;
        int32_t score, num_comments;
        if (!lr_unescape(f[2], sub, sizeof(sub)) || !lr_valid_sub_name(sub)) return false;
        if (!lurk_parse_i64(f[3], &created) || !lurk_parse_i32(f[4], &score) ||
            !lurk_parse_i32(f[5], &num_comments) || !lurk_parse_i64(f[6], &updated) ||
            !lr_unescape(f[7], title, sizeof(title))) return false;
        if (score < 0) score = 0;
        if (num_comments < 0) num_comments = 0;
        lurk_kept_t *k = &st->kept[st->kept_count++];
        lr_zero(k, sizeof(*k));
        lr_copy(k->id, sizeof(k->id), f[1]);
        lr_copy(k->subreddit, sizeof(k->subreddit), sub);
        lr_copy(k->title, sizeof(k->title), title);
        k->created_utc = created;
        k->score = score;
        k->num_comments = num_comments;
        k->updated_utc = updated;
    } else if (lr_streq(f[0], "dismissed")) {
        if (n != 3 || st->dismissed_count >= LURK_MAX_DISMISSED || !lr_valid_id(f[1])) return false;
        int64_t when;
        if (!lurk_parse_i64(f[2], &when)) return false;
        lurk_dismissed_t *d = &st->dismissed[st->dismissed_count++];
        lr_zero(d, sizeof(*d));
        lr_copy(d->id, sizeof(d->id), f[1]);
        d->dismissed_at = when;
    } else if (lr_streq(f[0], "pos")) {
        if (n != 6 || st->pos_count >= LURK_MAX_POSITIONS) return false;
        if (!lr_valid_id(f[1])) return false;
        char anchor[LURK_ID_LEN * 2];
        if (!lr_unescape(f[2], anchor, sizeof(anchor))) return false;
        if (anchor[0] != '\0' && !lr_valid_id(anchor)) return false;
        int32_t page, offset;
        int64_t updated;
        if (!lurk_parse_i32(f[3], &page) || !lurk_parse_i32(f[4], &offset) ||
            !lurk_parse_i64(f[5], &updated) || page < 0 || offset < 0) return false;
        lurk_position_t *p = &st->positions[st->pos_count++];
        lr_zero(p, sizeof(*p));
        lr_copy(p->post_id, sizeof(p->post_id), f[1]);
        lr_copy(p->anchor_id, sizeof(p->anchor_id), anchor);
        p->page = page;
        p->offset = offset;
        p->updated_utc = updated;
    } else {
        return false;
    }
    return true;
}

static lurk_load_status_t lurk_state_load(const struct mos_api *api, lurk_state_t *st) {
    if (!lurk_storage_ready(api)) return LURK_LOAD_IO;
    lurk_state_load_t c;
    c.st = st;
    c.saw_header = false;
    c.saw_end = false;
    c.lineno = 0;
    lurk_load_status_t res = lurk_read_lines(api, "lurk_state.dat", lurk_state_line, &c);
    if (res != LURK_LOAD_OK) return res;
    if (!c.saw_header || !c.saw_end) return LURK_LOAD_CORRUPT;
    return LURK_LOAD_OK;
}

static bool lurk_state_save_lines(const struct mos_api *api, void *file, void *vctx) {
    lurk_state_t *st = (lurk_state_t *)vctx;
    lr_builder_t b;
    lr_b_init(&b, lurk_line_buf, sizeof(lurk_line_buf));
    lr_b_puts(&b, "LURKSTATE\t1");
    if (!lurk_emit(api, file, &b)) return false;
#define LURK_STATE_KV(key, val) do { \
        lr_b_init(&b, lurk_line_buf, sizeof(lurk_line_buf)); \
        lr_b_puts(&b, key); lr_b_putc(&b, '\t'); lr_b_int(&b, (int64_t)(val)); \
        if (!lurk_emit(api, file, &b)) return false; \
    } while (0)
    LURK_STATE_KV("mode", st->reading_mode);
    LURK_STATE_KV("after", st->after_read_default);
    LURK_STATE_KV("age", st->default_age);
    LURK_STATE_KV("cap", st->default_cap);
    LURK_STATE_KV("interval", st->feed_interval);
#undef LURK_STATE_KV
    lr_b_init(&b, lurk_line_buf, sizeof(lurk_line_buf));
    lr_b_puts(&b, "source\t");
    lr_b_escaped(&b, st->source);
    if (!lurk_emit(api, file, &b)) return false;
    for (int32_t i = 0; i < st->sub_count && i < LURK_MAX_SUBS; ++i) {
        const lurk_sub_t *s = &st->subs[i];
        lr_b_init(&b, lurk_line_buf, sizeof(lurk_line_buf));
        lr_b_puts(&b, "sub\t");
        lr_b_escaped(&b, s->name);
        lr_b_putc(&b, '\t');
        lr_b_int(&b, s->age_override);
        lr_b_putc(&b, '\t');
        lr_b_int(&b, s->cap_override);
        if (!lurk_emit(api, file, &b)) return false;
    }
    for (int32_t i = 0; i < st->kept_count && i < LURK_MAX_KEPT; ++i) {
        const lurk_kept_t *k = &st->kept[i];
        lr_b_init(&b, lurk_line_buf, sizeof(lurk_line_buf));
        lr_b_puts(&b, "kept\t");
        lr_b_escaped(&b, k->id);
        lr_b_putc(&b, '\t');
        lr_b_escaped(&b, k->subreddit);
        lr_b_putc(&b, '\t');
        lr_b_int(&b, k->created_utc);
        lr_b_putc(&b, '\t');
        lr_b_int(&b, k->score);
        lr_b_putc(&b, '\t');
        lr_b_int(&b, k->num_comments);
        lr_b_putc(&b, '\t');
        lr_b_int(&b, k->updated_utc);
        lr_b_putc(&b, '\t');
        lr_b_escaped(&b, k->title);
        if (!lurk_emit(api, file, &b)) return false;
    }
    for (int32_t i = 0; i < st->dismissed_count && i < LURK_MAX_DISMISSED; ++i) {
        const lurk_dismissed_t *d = &st->dismissed[i];
        lr_b_init(&b, lurk_line_buf, sizeof(lurk_line_buf));
        lr_b_puts(&b, "dismissed\t");
        lr_b_escaped(&b, d->id);
        lr_b_putc(&b, '\t');
        lr_b_int(&b, d->dismissed_at);
        if (!lurk_emit(api, file, &b)) return false;
    }
    for (int32_t i = 0; i < st->pos_count && i < LURK_MAX_POSITIONS; ++i) {
        const lurk_position_t *p = &st->positions[i];
        lr_b_init(&b, lurk_line_buf, sizeof(lurk_line_buf));
        lr_b_puts(&b, "pos\t");
        lr_b_escaped(&b, p->post_id);
        lr_b_putc(&b, '\t');
        lr_b_escaped(&b, p->anchor_id);
        lr_b_putc(&b, '\t');
        lr_b_int(&b, p->page);
        lr_b_putc(&b, '\t');
        lr_b_int(&b, p->offset);
        lr_b_putc(&b, '\t');
        lr_b_int(&b, p->updated_utc);
        if (!lurk_emit(api, file, &b)) return false;
    }
    lr_b_init(&b, lurk_line_buf, sizeof(lurk_line_buf));
    lr_b_puts(&b, "END");
    return lurk_emit(api, file, &b);
}

static bool lurk_state_save(const struct mos_api *api, lurk_state_t *st) {
    return lurk_atomic_save(api, "lurk_state.dat", "lurk_state.tmp", lurk_state_save_lines, st);
}

/* ---- feed ---- */
typedef struct {
    lurk_feed_t *feed;
    bool saw_header;
    bool saw_end;
    bool saw_updated;
} lurk_feed_load_t;

static bool lurk_feed_line(void *vctx, char *line, int lineno) {
    lurk_feed_load_t *c = (lurk_feed_load_t *)vctx;
    lurk_feed_t *feed = c->feed;
    if (c->saw_end) return false;
    char *f[16];
    int n = lurk_split_tabs(line, f, 16);
    if (n <= 0) return false;
    if (lineno == 1) {
        if (n != 2 || !lr_streq(f[0], "LURKFEED") || !lr_streq(f[1], "1")) return false;
        c->saw_header = true;
        return true;
    }
    if (!c->saw_header) return false;
    if (lr_streq(f[0], "END")) {
        if (n != 1) return false;
        c->saw_end = true;
        return true;
    }
    if (lr_streq(f[0], "updated")) {
        if (n != 2 || !lurk_parse_i64(f[1], &feed->updated_utc)) return false;
        c->saw_updated = true;
    } else if (lr_streq(f[0], "post")) {
        if (n != 9 || feed->count >= LURK_MAX_FEED_POSTS || !lr_valid_id(f[1])) return false;
        lurk_feed_post_t *p = &feed->posts[feed->count];
        lr_zero(p, sizeof(*p));
        lr_copy(p->id, sizeof(p->id), f[1]);
        if (!lr_unescape(f[2], p->subreddit, sizeof(p->subreddit)) ||
            !lr_valid_sub_name(p->subreddit)) return false;
        if (!lr_unescape(f[3], p->author, sizeof(p->author)) ||
            !lr_unescape(f[4], p->title, sizeof(p->title)) ||
            !lr_unescape(f[5], p->body, sizeof(p->body))) return false;
        int64_t created;
        int32_t score, num_comments;
        if (!lurk_parse_i64(f[6], &created) || !lurk_parse_i32(f[7], &score) ||
            !lurk_parse_i32(f[8], &num_comments)) return false;
        if (score < 0) score = 0;
        if (num_comments < 0) num_comments = 0;
        p->created_utc = created;
        p->score = score;
        p->num_comments = num_comments;
        feed->count++;
    } else {
        return false;
    }
    return true;
}

static lurk_load_status_t lurk_feed_load(const struct mos_api *api, lurk_feed_t *feed) {
    if (!lurk_storage_ready(api)) return LURK_LOAD_IO;
    lurk_feed_load_t c;
    lr_zero(&c, sizeof(c));
    c.feed = feed;
    lurk_load_status_t res = lurk_read_lines(api, "lurk_feed.dat", lurk_feed_line, &c);
    if (res != LURK_LOAD_OK) return res;
    if (!c.saw_header || !c.saw_end) return LURK_LOAD_CORRUPT;
    return LURK_LOAD_OK;
}

static bool lurk_feed_save_lines(const struct mos_api *api, void *file, void *vctx) {
    lurk_feed_t *feed = (lurk_feed_t *)vctx;
    lr_builder_t b;
    lr_b_init(&b, lurk_line_buf, sizeof(lurk_line_buf));
    lr_b_puts(&b, "LURKFEED\t1");
    if (!lurk_emit(api, file, &b)) return false;
    lr_b_init(&b, lurk_line_buf, sizeof(lurk_line_buf));
    lr_b_puts(&b, "updated\t");
    lr_b_int(&b, feed->updated_utc);
    if (!lurk_emit(api, file, &b)) return false;
    for (int32_t i = 0; i < feed->count && i < LURK_MAX_FEED_POSTS; ++i) {
        const lurk_feed_post_t *p = &feed->posts[i];
        lr_b_init(&b, lurk_line_buf, sizeof(lurk_line_buf));
        lr_b_puts(&b, "post\t");
        lr_b_escaped(&b, p->id); lr_b_putc(&b, '\t');
        lr_b_escaped(&b, p->subreddit); lr_b_putc(&b, '\t');
        lr_b_escaped(&b, p->author); lr_b_putc(&b, '\t');
        lr_b_escaped(&b, p->title); lr_b_putc(&b, '\t');
        lr_b_escaped(&b, p->body); lr_b_putc(&b, '\t');
        lr_b_int(&b, p->created_utc); lr_b_putc(&b, '\t');
        lr_b_int(&b, p->score); lr_b_putc(&b, '\t');
        lr_b_int(&b, p->num_comments);
        if (!lurk_emit(api, file, &b)) return false;
    }
    lr_b_init(&b, lurk_line_buf, sizeof(lurk_line_buf));
    lr_b_puts(&b, "END");
    return lurk_emit(api, file, &b);
}

static bool lurk_feed_save(const struct mos_api *api, lurk_feed_t *feed) {
    return lurk_atomic_save(api, "lurk_feed.dat", "lurk_feed.tmp", lurk_feed_save_lines, feed);
}

/* ---- thread snapshots ---- */
static void lurk_thread_path(char *out, size_t cap, const char *id, bool temp) {
    lr_builder_t b;
    lr_b_init(&b, out, cap);
    lr_b_puts(&b, "lurk_t_");
    lr_b_puts(&b, id);
    lr_b_puts(&b, temp ? ".tmp" : ".dat");
}

typedef struct {
    lurk_thread_t *th;
    bool saw_header;
    bool saw_end;
    bool saw_updated;
    bool saw_post;
    bool saw_count;
    int32_t expected_count;
    int32_t lines;
} lurk_thread_load_t;

static bool lurk_thread_line(void *vctx, char *line, int lineno) {
    lurk_thread_load_t *c = (lurk_thread_load_t *)vctx;
    lurk_thread_t *th = c->th;
    if (c->saw_end) return false;
    char *f[16];
    int n = lurk_split_tabs(line, f, 16);
    if (n <= 0) return false;
    if (lineno == 1) {
        if (n != 2 || !lr_streq(f[0], "LURKTHREAD") || !lr_streq(f[1], "1")) return false;
        c->saw_header = true;
        return true;
    }
    if (!c->saw_header) return false;
    if (lr_streq(f[0], "END")) {
        if (n != 1) return false;
        if (c->saw_count && c->lines != c->expected_count) return false;
        c->saw_end = true;
        return true;
    }
    if (lr_streq(f[0], "updated")) {
        if (n != 2 || !lurk_parse_i64(f[1], &th->updated_utc)) return false;
        c->saw_updated = true;
    } else if (lr_streq(f[0], "trunc")) {
        int32_t v;
        if (n != 2 || !lurk_parse_i32(f[1], &v) || v < 0 || v > 7) return false;
        th->trunc_flags = (uint8_t)v;
    } else if (lr_streq(f[0], "post")) {
        if (n != 9 || !lr_valid_id(f[1])) return false;
        lr_zero(&th->post, sizeof(th->post));
        lr_copy(th->post.id, sizeof(th->post.id), f[1]);
        if (!lr_unescape(f[2], th->post.subreddit, sizeof(th->post.subreddit)) ||
            !lr_valid_sub_name(th->post.subreddit)) return false;
        if (!lr_unescape(f[3], th->post.author, sizeof(th->post.author)) ||
            !lr_unescape(f[4], th->post.title, sizeof(th->post.title)) ||
            !lr_unescape(f[5], th->post.body, sizeof(th->post.body))) return false;
        int64_t created;
        int32_t score, num_comments;
        if (!lurk_parse_i64(f[6], &created) || !lurk_parse_i32(f[7], &score) ||
            !lurk_parse_i32(f[8], &num_comments)) return false;
        if (score < 0) score = 0;
        if (num_comments < 0) num_comments = 0;
        th->post.created_utc = created;
        th->post.score = score;
        th->post.num_comments = num_comments;
        c->saw_post = true;
    } else if (lr_streq(f[0], "count")) {
        int32_t v;
        if (n != 2 || !lurk_parse_i32(f[1], &v) || v < 0 || v > LURK_MAX_COMMENTS) return false;
        c->expected_count = v;
        c->saw_count = true;
    } else if (lr_streq(f[0], "c")) {
        if (n != 9 || th->comment_count >= LURK_MAX_COMMENTS || !lr_valid_id(f[1])) return false;
        lurk_comment_t *cm = &th->comments[th->comment_count];
        lr_zero(cm, sizeof(*cm));
        lr_copy(cm->id, sizeof(cm->id), f[1]);
        if (!lr_unescape(f[2], cm->parent_id, sizeof(cm->parent_id)) ||
            (cm->parent_id[0] != '\0' && !lr_valid_id(cm->parent_id))) return false;
        if (!lr_unescape(f[3], cm->author, sizeof(cm->author)) ||
            !lr_unescape(f[8], cm->body, sizeof(cm->body))) return false;
        int64_t created;
        int32_t score, depth, flags;
        if (!lurk_parse_i64(f[4], &created) || !lurk_parse_i32(f[5], &score) ||
            !lurk_parse_i32(f[6], &depth) || !lurk_parse_i32(f[7], &flags)) return false;
        if (score < 0) score = 0;
        if (depth < 1 || depth > LURK_MAX_REPLY_DEPTH) return false;
        if (flags < 0 || (flags & ~1) != 0) return false;
        cm->created_utc = created;
        cm->score = score;
        cm->depth = (uint8_t)depth;
        cm->flags = (uint8_t)flags;
        th->comment_count++;
        c->lines++;
    } else {
        return false;
    }
    return true;
}

static lurk_load_status_t lurk_thread_load(const struct mos_api *api, const char *id, lurk_thread_t *th) {
    if (!lurk_storage_ready(api) || !lr_valid_id(id)) return LURK_LOAD_IO;
    char path[96];
    lurk_thread_path(path, sizeof(path), id, false);
    lurk_thread_load_t c;
    lr_zero(&c, sizeof(c));
    c.th = th;
    lurk_load_status_t res = lurk_read_lines(api, path, lurk_thread_line, &c);
    if (res != LURK_LOAD_OK) return res;
    if (!c.saw_header || !c.saw_end || !c.saw_post || !c.saw_updated || !c.saw_count) {
        return LURK_LOAD_CORRUPT;
    }
    return LURK_LOAD_OK;
}

static bool lurk_thread_save_lines(const struct mos_api *api, void *file, void *vctx) {
    lurk_thread_t *th = (lurk_thread_t *)vctx;
    lr_builder_t b;
    lr_b_init(&b, lurk_line_buf, sizeof(lurk_line_buf));
    lr_b_puts(&b, "LURKTHREAD\t1");
    if (!lurk_emit(api, file, &b)) return false;
    lr_b_init(&b, lurk_line_buf, sizeof(lurk_line_buf));
    lr_b_puts(&b, "updated\t");
    lr_b_int(&b, th->updated_utc);
    if (!lurk_emit(api, file, &b)) return false;
    lr_b_init(&b, lurk_line_buf, sizeof(lurk_line_buf));
    lr_b_puts(&b, "post\t");
    lr_b_escaped(&b, th->post.id); lr_b_putc(&b, '\t');
    lr_b_escaped(&b, th->post.subreddit); lr_b_putc(&b, '\t');
    lr_b_escaped(&b, th->post.author); lr_b_putc(&b, '\t');
    lr_b_escaped(&b, th->post.title); lr_b_putc(&b, '\t');
    lr_b_escaped(&b, th->post.body); lr_b_putc(&b, '\t');
    lr_b_int(&b, th->post.created_utc); lr_b_putc(&b, '\t');
    lr_b_int(&b, th->post.score); lr_b_putc(&b, '\t');
    lr_b_int(&b, th->post.num_comments);
    if (!lurk_emit(api, file, &b)) return false;
    lr_b_init(&b, lurk_line_buf, sizeof(lurk_line_buf));
    lr_b_puts(&b, "trunc\t");
    lr_b_int(&b, th->trunc_flags);
    if (!lurk_emit(api, file, &b)) return false;
    lr_b_init(&b, lurk_line_buf, sizeof(lurk_line_buf));
    lr_b_puts(&b, "count\t");
    lr_b_int(&b, th->comment_count);
    if (!lurk_emit(api, file, &b)) return false;
    for (int32_t i = 0; i < th->comment_count && i < LURK_MAX_COMMENTS; ++i) {
        const lurk_comment_t *cm = &th->comments[i];
        lr_b_init(&b, lurk_line_buf, sizeof(lurk_line_buf));
        lr_b_puts(&b, "c\t");
        lr_b_escaped(&b, cm->id); lr_b_putc(&b, '\t');
        lr_b_escaped(&b, cm->parent_id); lr_b_putc(&b, '\t');
        lr_b_escaped(&b, cm->author); lr_b_putc(&b, '\t');
        lr_b_int(&b, cm->created_utc); lr_b_putc(&b, '\t');
        lr_b_int(&b, cm->score); lr_b_putc(&b, '\t');
        lr_b_int(&b, cm->depth); lr_b_putc(&b, '\t');
        lr_b_int(&b, cm->flags); lr_b_putc(&b, '\t');
        lr_b_escaped(&b, cm->body);
        if (!lurk_emit(api, file, &b)) return false;
    }
    lr_b_init(&b, lurk_line_buf, sizeof(lurk_line_buf));
    lr_b_puts(&b, "END");
    return lurk_emit(api, file, &b);
}

static bool lurk_thread_save(const struct mos_api *api, lurk_thread_t *th) {
    if (!lr_valid_id(th->post.id)) return false;
    char final_path[96], temp_path[96];
    lurk_thread_path(final_path, sizeof(final_path), th->post.id, false);
    lurk_thread_path(temp_path, sizeof(temp_path), th->post.id, true);
    return lurk_atomic_save(api, final_path, temp_path, lurk_thread_save_lines, th);
}

static bool lurk_thread_remove(const struct mos_api *api, const char *id) {
    if (!lurk_storage_ready(api) || !lr_valid_id(id)) return false;
    char path[96];
    lurk_thread_path(path, sizeof(path), id, false);
    return api->file_remove(api->host_context, path) == MOS_OK;
}

/* Reject a saved thread whose post id does not match the requested item. */
static bool lurk_thread_id_matches(const lurk_thread_t *th, const char *id) {
    return th != NULL && id != NULL && lr_streq(th->post.id, id);
}
