#pragma once
/* Lurk model: replaceable public JSON fetch, bounded cache and reading state. */

typedef enum {
    LURK_FETCH_OK = 0,
    LURK_FETCH_OFFLINE,
    LURK_FETCH_NET_ERROR,
    LURK_FETCH_RATE_LIMIT,
    LURK_FETCH_HTTP_ERROR,
    LURK_FETCH_TOO_LARGE,
    LURK_FETCH_BAD_RESPONSE,
} lurk_fetch_status_t;

typedef lurk_fetch_status_t (*lurk_fetch_fn)(void *ctx, const char *url, char *out,
                                             uint32_t cap, uint32_t *out_len,
                                             int32_t *http_status);
typedef struct {
    lurk_fetch_fn get;
    void *ctx;
} lurk_fetcher_t;

static const struct mos_api *g_api;
static lurk_state_t g_state;
static lurk_feed_t g_feed;
static lurk_feed_t g_parse_feed;
static lurk_thread_t g_thread;
static bool g_thread_loaded;
static bool g_storage_ok;
static bool g_fetcher_override;
static lurk_fetcher_t g_fetcher;
static char g_response[LURK_RESPONSE_MAX];
static char g_prev_ids[LURK_MAX_COMMENTS][LURK_ID_LEN];
static int32_t g_prev_count;
static char g_boot_msg[160];

static int64_t lurk_now(void) {
    if (g_api == NULL || g_api->time_epoch == NULL) return 0;
    int64_t t = g_api->time_epoch(g_api->host_context);
    return t > 0 ? t : 0;
}

static void lurk_set_msg(char *msg, size_t cap, const char *text) {
    if (msg != NULL && cap > 0) lr_copy(msg, cap, text);
}

static const char *lurk_fetch_err_text(lurk_fetch_status_t st) {
    switch (st) {
        case LURK_FETCH_OFFLINE: return "offline - network unavailable";
        case LURK_FETCH_RATE_LIMIT: return "rate limited - try later";
        case LURK_FETCH_HTTP_ERROR: return "server refused or missing";
        case LURK_FETCH_TOO_LARGE: return "response too large";
        case LURK_FETCH_BAD_RESPONSE: return "unexpected response";
        case LURK_FETCH_NET_ERROR: return "network error - try later";
        default: return "request failed";
    }
}

/* ---- replaceable fetch layer ---- */
static void lurk_fetch_set(const lurk_fetcher_t *fetcher) {
    if (fetcher != NULL && fetcher->get != NULL) {
        g_fetcher = *fetcher;
        g_fetcher_override = true;
    } else {
        lr_zero(&g_fetcher, sizeof(g_fetcher));
        g_fetcher_override = false;
    }
}

typedef struct {
    char *out;
    uint32_t cap;
    uint32_t len;
    bool overflow;
} lurk_chunk_sink_t;

static void lurk_chunk_cb(void *ctx, const uint8_t *data, uint32_t len) {
    lurk_chunk_sink_t *s = (lurk_chunk_sink_t *)ctx;
    if (s == NULL || data == NULL) return;
    if (s->len + len > s->cap) {
        s->overflow = true;
        return;
    }
    for (uint32_t i = 0; i < len; ++i) s->out[s->len + i] = (char)data[i];
    s->len += len;
}

static lurk_fetch_status_t lurk_fetch_default(const char *url, char *out, uint32_t cap,
                                              uint32_t *out_len, int32_t *http_status) {
    if (out_len != NULL) *out_len = 0;
    if (http_status != NULL) *http_status = 0;
    if (g_api == NULL || (g_api->caps & MOS_CAP_NET) == 0) return LURK_FETCH_OFFLINE;
    const char *headers =
        "User-Agent: lurk/0.1 (mOS read-only reader)\r\nAccept: application/json\r\n";
    lurk_chunk_sink_t sink;
    sink.out = out;
    sink.cap = cap;
    sink.len = 0;
    sink.overflow = false;
    bool used_ex = false;
    int32_t ret = MOS_ERR_UNSUPPORTED;
    int32_t status = 0;
    if (MOS_HAS_FIELD(g_api, http_request_ex) && g_api->http_request_ex != NULL) {
        used_ex = true;
        ret = g_api->http_request_ex(g_api->host_context, "GET", url, headers, NULL, 0,
                                    15000u, &status, lurk_chunk_cb, &sink);
        if (http_status != NULL) *http_status = status;
    } else if (g_api->http_request != NULL) {
        ret = g_api->http_request(g_api->host_context, "GET", url, headers, NULL, 0,
                                  lurk_chunk_cb, &sink);
    }
    if (ret == MOS_ERR_UNSUPPORTED) return LURK_FETCH_OFFLINE;
    if (sink.overflow) return LURK_FETCH_TOO_LARGE;
    if (used_ex) {
        if (status == 429) return LURK_FETCH_RATE_LIMIT;
        if (status >= 400) return LURK_FETCH_HTTP_ERROR;
        if (ret != MOS_OK) return LURK_FETCH_NET_ERROR;
        if (status != 0 && (status < 200 || status >= 300)) return LURK_FETCH_HTTP_ERROR;
    } else {
        if (ret != MOS_OK) return LURK_FETCH_NET_ERROR;
    }
    if (out != NULL && cap > 0) {
        if (sink.len < cap) out[sink.len] = '\0';
        else out[cap - 1] = '\0';
    }
    if (out_len != NULL) *out_len = sink.len;
    return LURK_FETCH_OK;
}

static lurk_fetch_status_t lurk_fetch(const char *url, char *out, uint32_t cap,
                                      uint32_t *out_len, int32_t *http_status) {
    if (out_len != NULL) *out_len = 0;
    if (http_status != NULL) *http_status = 0;
    lurk_fetch_status_t st;
    if (g_fetcher_override && g_fetcher.get != NULL) {
        st = g_fetcher.get(g_fetcher.ctx, url, out, cap, out_len, http_status);
        if (st == LURK_FETCH_OK && out != NULL && cap > 0 && out_len != NULL) {
            if (*out_len < cap) out[*out_len] = '\0';
            else out[cap - 1] = '\0';
        }
        return st;
    }
    return lurk_fetch_default(url, out, cap, out_len, http_status);
}

static void lurk_url_feed(char *url, size_t cap, const char *sub, int32_t limit) {
    lr_builder_t b;
    lr_b_init(&b, url, cap);
    lr_b_puts(&b, g_state.source);
    lr_b_puts(&b, "/r/");
    lr_b_puts(&b, sub);
    lr_b_puts(&b, "/new.json?limit=");
    lr_b_int(&b, limit);
    lr_b_puts(&b, "&raw_json=1");
}
static void lurk_url_thread(char *url, size_t cap, const char *id) {
    lr_builder_t b;
    lr_b_init(&b, url, cap);
    lr_b_puts(&b, g_state.source);
    lr_b_puts(&b, "/comments/");
    lr_b_puts(&b, id);
    lr_b_puts(&b, ".json?limit=200&depth=8&raw_json=1");
}

/* ---- state helpers ---- */
static void lurk_sanitize_source(char *src) {
    size_t n = lr_strlen(src);
    while (n > 0 && src[n - 1] == '/') src[--n] = '\0';
}

static void lurk_defaults(lurk_state_t *st) {
    lr_zero(st, sizeof(*st));
    st->reading_mode = 0;
    st->after_read_default = 0;
    st->default_age = LURK_AGE_DEFAULT;
    st->default_cap = 25;
    st->feed_interval = 0;
    lr_copy(st->source, sizeof(st->source), "https://www.reddit.com");
}

static int lurk_sub_index(const lurk_state_t *st, const char *name) {
    for (int32_t i = 0; i < st->sub_count; ++i) {
        if (lr_streq(st->subs[i].name, name)) return i;
    }
    return -1;
}
static int32_t lurk_sub_age(const lurk_state_t *st, const lurk_sub_t *sub) {
    return sub->age_override != 0 ? sub->age_override : st->default_age;
}
static int32_t lurk_sub_cap(const lurk_state_t *st, const lurk_sub_t *sub) {
    return sub->cap_override != 0 ? sub->cap_override : st->default_cap;
}
static int lurk_kept_index(const lurk_state_t *st, const char *id) {
    for (int32_t i = 0; i < st->kept_count; ++i) {
        if (lr_streq(st->kept[i].id, id)) return i;
    }
    return -1;
}
static bool lurk_is_dismissed(const lurk_state_t *st, const char *id) {
    for (int32_t i = 0; i < st->dismissed_count; ++i) {
        if (lr_streq(st->dismissed[i].id, id)) return true;
    }
    return false;
}
static int lurk_pos_index(const lurk_state_t *st, const char *id) {
    for (int32_t i = 0; i < st->pos_count; ++i) {
        if (lr_streq(st->positions[i].post_id, id)) return i;
    }
    return -1;
}
static void lurk_prune_dismissed(lurk_state_t *st, int64_t now) {
    int32_t out = 0;
    for (int32_t i = 0; i < st->dismissed_count; ++i) {
        lurk_dismissed_t d = st->dismissed[i];
        if (d.dismissed_at > 0 && now > d.dismissed_at &&
            now - d.dismissed_at > LURK_DISMISS_RETENTION) {
            continue;
        }
        if (out != i) st->dismissed[out] = d;
        ++out;
    }
    st->dismissed_count = out;
}

static bool lurk_save_state_now(char *msg, size_t msgcap) {
    if (!g_storage_ok) return false;
    lurk_prune_dismissed(&g_state, lurk_now());
    bool ok = lurk_state_save(g_api, &g_state);
    if (!ok && msg != NULL && msgcap > 0) lurk_set_msg(msg, msgcap, "state save failed");
    return ok;
}

static bool lurk_feed_post_by_id(const char *id, lurk_feed_post_t *out) {
    for (int32_t i = 0; i < g_feed.count; ++i) {
        if (lr_streq(g_feed.posts[i].id, id)) {
            if (out != NULL) *out = g_feed.posts[i];
            return true;
        }
    }
    return false;
}

static void lurk_thread_stub(const char *id) {
    lurk_feed_post_t fp;
    lr_zero(&g_thread, sizeof(g_thread));
    if (lurk_feed_post_by_id(id, &fp)) {
        lr_copy(g_thread.post.id, sizeof(g_thread.post.id), fp.id);
        lr_copy(g_thread.post.subreddit, sizeof(g_thread.post.subreddit), fp.subreddit);
        lr_copy(g_thread.post.author, sizeof(g_thread.post.author), fp.author);
        lr_copy(g_thread.post.title, sizeof(g_thread.post.title), fp.title);
        lr_copy_utf8(g_thread.post.body, sizeof(g_thread.post.body), fp.body);
        g_thread.post.created_utc = fp.created_utc;
        g_thread.post.score = fp.score;
        g_thread.post.num_comments = fp.num_comments;
        return;
    }
    int ki = lurk_kept_index(&g_state, id);
    if (ki >= 0) {
        const lurk_kept_t *k = &g_state.kept[ki];
        lr_copy(g_thread.post.id, sizeof(g_thread.post.id), k->id);
        lr_copy(g_thread.post.subreddit, sizeof(g_thread.post.subreddit), k->subreddit);
        lr_copy(g_thread.post.title, sizeof(g_thread.post.title), k->title);
        g_thread.post.created_utc = k->created_utc;
        g_thread.post.score = k->score;
        g_thread.post.num_comments = k->num_comments;
        return;
    }
    lr_copy(g_thread.post.id, sizeof(g_thread.post.id), id);
}

/* Visible unread feed: sorted newest first and filtered to subscriptions/age. */
static int lurk_visible_feed(const lurk_state_t *st, const lurk_feed_t *feed,
                             int64_t now, int *indices, int max_indices) {
    int n = 0;
    for (int32_t i = 0; i < feed->count && n < max_indices; ++i) {
        const lurk_feed_post_t *p = &feed->posts[i];
        if (lurk_is_dismissed(st, p->id)) continue;
        if (lurk_kept_index(st, p->id) >= 0) continue;
        int si = lurk_sub_index(st, p->subreddit);
        if (si < 0) continue;
        int32_t age = lurk_sub_age(st, &st->subs[si]);
        if (p->created_utc > 0 && now > p->created_utc && now - p->created_utc > age) continue;
        indices[n++] = i;
    }
    for (int i = 1; i < n; ++i) {
        int cur = indices[i];
        int j = i - 1;
        while (j >= 0) {
            const lurk_feed_post_t *a = &feed->posts[indices[j]];
            const lurk_feed_post_t *b = &feed->posts[cur];
            bool after = a->created_utc < b->created_utc;
            if (!after && a->created_utc == b->created_utc) {
                after = lr_strncmp(a->id, b->id, LURK_ID_LEN) > 0;
            }
            if (!after) break;
            indices[j + 1] = indices[j];
            --j;
        }
        indices[j + 1] = cur;
    }
    return n;
}

static void lurk_feed_trim(lurk_feed_t *feed) {
    /* Sort newest first and trim to LURK_MAX_FEED_POSTS. */
    for (int32_t i = 1; i < feed->count; ++i) {
        lurk_feed_post_t cur = feed->posts[i];
        int32_t j = i - 1;
        while (j >= 0) {
            const lurk_feed_post_t *a = &feed->posts[j];
            bool after = a->created_utc < cur.created_utc;
            if (!after && a->created_utc == cur.created_utc) {
                after = lr_strncmp(a->id, cur.id, LURK_ID_LEN) > 0;
            }
            if (!after) break;
            feed->posts[j + 1] = feed->posts[j];
            --j;
        }
        feed->posts[j + 1] = cur;
    }
    if (feed->count > LURK_MAX_FEED_POSTS) feed->count = LURK_MAX_FEED_POSTS;
}

static void lurk_normalize_sub_field(char *sub) {
    if (sub == NULL) return;
    for (size_t i = 0; sub[i] != '\0'; ++i) sub[i] = lr_lower(sub[i]);
}

/* Normalize user text: trim, optional r/ prefix, lowercase. */
static bool lurk_normalize_sub_input(const char *in, char *out, size_t cap) {
    if (in == NULL || out == NULL || cap == 0) return false;
    while (*in != '\0' && lr_is_space(*in)) ++in;
    if (lr_startswith(in, "/r/")) in += 3;
    else if (lr_startswith(in, "r/")) in += 2;
    char tmp[LURK_SUB_LEN * 2];
    size_t n = 0;
    while (*in != '\0' && !lr_is_space(*in) && n + 1 < sizeof(tmp)) {
        tmp[n++] = lr_lower(*in++);
    }
    while (*in != '\0' && lr_is_space(*in)) ++in;
    if (*in != '\0') return false;
    tmp[n] = '\0';
    if (!lr_valid_sub_name(tmp)) return false;
    lr_copy(out, cap, tmp);
    return true;
}

static bool lurk_model_add_sub(const char *input, char *msg, size_t msgcap) {
    char name[LURK_SUB_LEN];
    if (!lurk_normalize_sub_input(input, name, sizeof(name))) {
        lurk_set_msg(msg, msgcap, "Invalid subreddit name");
        return false;
    }
    if (lurk_sub_index(&g_state, name) >= 0) {
        lurk_set_msg(msg, msgcap, "Subreddit already added");
        return false;
    }
    if (g_state.sub_count >= LURK_MAX_SUBS) {
        lurk_set_msg(msg, msgcap, "Subreddit list is full");
        return false;
    }
    lurk_sub_t *sub = &g_state.subs[g_state.sub_count++];
    lr_zero(sub, sizeof(*sub));
    lr_copy(sub->name, sizeof(sub->name), name);
    bool saved = lurk_save_state_now(NULL, 0);
    if (msg != NULL && msgcap > 0) {
        lr_builder_t b;
        lr_b_init(&b, msg, msgcap);
        lr_b_puts(&b, "Added r/");
        lr_b_puts(&b, name);
        if (!saved && g_storage_ok) lr_b_puts(&b, " (save failed)");
    }
    return true;
}

static void lurk_model_remove_sub(int index) {
    if (index < 0 || index >= g_state.sub_count) return;
    for (int32_t i = index; i + 1 < g_state.sub_count; ++i) g_state.subs[i] = g_state.subs[i + 1];
    --g_state.sub_count;
    lurk_save_state_now(NULL, 0);
}

static const int32_t lurk_age_options[] = {86400, 259200, 604800, 2592000};
static const int32_t lurk_cap_options[] = {10, 25, 50};
static const int32_t lurk_interval_options[] = {0, 900, 3600};

static int lurk_next_option(const int32_t *opts, int count, int32_t cur) {
    for (int i = 0; i < count; ++i) {
        if (opts[i] == cur) return opts[(i + 1) % count];
    }
    return opts[0];
}

static void lurk_model_cycle_mode(void) {
    g_state.reading_mode = g_state.reading_mode ? 0 : 1;
    lurk_save_state_now(NULL, 0);
}
static void lurk_model_cycle_after(void) {
    g_state.after_read_default = g_state.after_read_default ? 0 : 1;
    lurk_save_state_now(NULL, 0);
}
static void lurk_model_cycle_default_age(void) {
    g_state.default_age = lurk_next_option(lurk_age_options, 4, g_state.default_age);
    lurk_save_state_now(NULL, 0);
}
static void lurk_model_cycle_default_cap(void) {
    g_state.default_cap = lurk_next_option(lurk_cap_options, 3, g_state.default_cap);
    lurk_save_state_now(NULL, 0);
}
static void lurk_model_cycle_interval(void) {
    g_state.feed_interval = lurk_next_option(lurk_interval_options, 3, g_state.feed_interval);
    lurk_save_state_now(NULL, 0);
}
static void lurk_model_cycle_sub_age(int index) {
    if (index < 0 || index >= g_state.sub_count) return;
    int32_t cur = g_state.subs[index].age_override;
    if (cur == 0) g_state.subs[index].age_override = 86400;
    else if (cur == 86400) g_state.subs[index].age_override = 259200;
    else if (cur == 259200) g_state.subs[index].age_override = 604800;
    else if (cur == 604800) g_state.subs[index].age_override = 2592000;
    else g_state.subs[index].age_override = 0;
    lurk_save_state_now(NULL, 0);
}
static void lurk_model_cycle_sub_cap(int index) {
    if (index < 0 || index >= g_state.sub_count) return;
    int32_t cur = g_state.subs[index].cap_override;
    if (cur == 0) g_state.subs[index].cap_override = 10;
    else if (cur == 10) g_state.subs[index].cap_override = 25;
    else if (cur == 25) g_state.subs[index].cap_override = 50;
    else g_state.subs[index].cap_override = 0;
    lurk_save_state_now(NULL, 0);
}

static bool lurk_model_set_source(const char *input, char *msg, size_t msgcap) {
    char tmp[LURK_SOURCE_LEN];
    lr_zero(tmp, sizeof(tmp));
    if (input == NULL) input = "";
    while (*input != '\0' && lr_is_space(*input)) ++input;
    size_t n = lr_strlen(input);
    while (n > 0 && lr_is_space(input[n - 1])) --n;
    if (n == 0) {
        lr_copy(tmp, sizeof(tmp), "https://www.reddit.com");
    } else {
        if (n >= sizeof(tmp)) {
            lurk_set_msg(msg, msgcap, "URL too long");
            return false;
        }
        for (size_t i = 0; i < n; ++i) tmp[i] = input[i];
        tmp[n] = '\0';
        lurk_sanitize_source(tmp);
        if (!lr_valid_source(tmp)) {
            lurk_set_msg(msg, msgcap, "Source must be an https:// URL");
            return false;
        }
    }
    lr_copy(g_state.source, sizeof(g_state.source), tmp);
    bool saved = lurk_save_state_now(NULL, 0);
    if (msg != NULL && msgcap > 0) {
        if (!g_storage_ok) lurk_set_msg(msg, msgcap, "JSON source set (session only)");
        else lurk_set_msg(msg, msgcap, saved ? "JSON source saved" : "JSON source set; save failed");
    }
    return true;
}

/* ---- feed refresh ---- */
static bool lurk_refresh_feed(char *msg, size_t msgcap) {
    int64_t now = lurk_now();
    if (g_state.sub_count <= 0) {
        lurk_set_msg(msg, msgcap, "Add subreddits in Settings");
        return false;
    }
    if (g_api == NULL || (g_api->caps & MOS_CAP_NET) == 0) {
        lurk_set_msg(msg, msgcap, "Offline - cached feed kept");
        return false;
    }
    if (!g_fetcher_override &&
        (g_api->http_request == NULL && (!MOS_HAS_FIELD(g_api, http_request_ex) || g_api->http_request_ex == NULL))) {
        lurk_set_msg(msg, msgcap, "Offline - cached feed kept");
        return false;
    }
    int ok_count = 0;
    int fail_count = 0;
    lurk_fetch_status_t first_fail = LURK_FETCH_OK;
    char fail_sub[LURK_SUB_LEN];
    fail_sub[0] = '\0';
    for (int32_t si = 0; si < g_state.sub_count; ++si) {
        const lurk_sub_t *sub = &g_state.subs[si];
        int32_t cap = lurk_sub_cap(&g_state, sub);
        if (cap > LURK_MAX_FEED_POSTS) cap = LURK_MAX_FEED_POSTS;
        int32_t window = lurk_sub_age(&g_state, sub);
        char url[320];
        lurk_url_feed(url, sizeof(url), sub->name, cap);
        uint32_t len = 0;
        int32_t status = 0;
        lurk_fetch_status_t fs = lurk_fetch(url, g_response, sizeof(g_response) - 1, &len, &status);
        if (fs == LURK_FETCH_OK) {
            lr_zero(&g_parse_feed, sizeof(g_parse_feed));
            bool truncated = false;
            if (!lurk_parse_feed_json(g_response, len, &g_parse_feed, &truncated)) {
                fs = LURK_FETCH_BAD_RESPONSE;
            }
        }
        if (fs != LURK_FETCH_OK) {
            ++fail_count;
            if (first_fail == LURK_FETCH_OK) {
                first_fail = fs;
                lr_copy(fail_sub, sizeof(fail_sub), sub->name);
            }
            continue;
        }
        /* Normalize subreddit names on parsed posts. */
        for (int32_t i = 0; i < g_parse_feed.count; ++i) {
            lurk_feed_post_t *p = &g_parse_feed.posts[i];
            lurk_normalize_sub_field(p->subreddit);
            if (p->subreddit[0] == '\0') lr_copy(p->subreddit, sizeof(p->subreddit), sub->name);
        }
        /* Sort parsed list newest first. */
        for (int32_t i = 1; i < g_parse_feed.count; ++i) {
            lurk_feed_post_t cur = g_parse_feed.posts[i];
            int32_t j = i - 1;
            while (j >= 0) {
                const lurk_feed_post_t *a = &g_parse_feed.posts[j];
                bool after = a->created_utc < cur.created_utc;
                if (!after && a->created_utc == cur.created_utc) {
                    after = lr_strncmp(a->id, cur.id, LURK_ID_LEN) > 0;
                }
                if (!after) break;
                g_parse_feed.posts[j + 1] = g_parse_feed.posts[j];
                --j;
            }
            g_parse_feed.posts[j + 1] = cur;
        }
        int32_t accepted = 0;
        for (int32_t i = 0; i < g_parse_feed.count && accepted < cap; ++i) {
            lurk_feed_post_t *p = &g_parse_feed.posts[i];
            if (lurk_is_dismissed(&g_state, p->id)) continue;
            if (lurk_kept_index(&g_state, p->id) >= 0) continue;
            if (p->created_utc > 0 && now > p->created_utc && now - p->created_utc > window) continue;
            if (accepted != i) g_parse_feed.posts[accepted] = *p;
            lr_copy(g_parse_feed.posts[accepted].subreddit,
                    sizeof(g_parse_feed.posts[accepted].subreddit), sub->name);
            ++accepted;
        }
        /* Replace cached posts for this subreddit. */
        int32_t write = 0;
        for (int32_t i = 0; i < g_feed.count; ++i) {
            if (lr_streq(g_feed.posts[i].subreddit, sub->name)) continue;
            if (write != i) g_feed.posts[write] = g_feed.posts[i];
            ++write;
        }
        g_feed.count = write;
        for (int32_t i = 0; i < accepted; ++i) {
            if (g_feed.count < LURK_MAX_FEED_POSTS) {
                g_feed.posts[g_feed.count++] = g_parse_feed.posts[i];
            }
        }
        lurk_feed_trim(&g_feed);
        ++ok_count;
    }
    if (ok_count == 0) {
        lr_builder_t b;
        lr_b_init(&b, msg, msgcap);
        if (fail_sub[0] != '\0' && msgcap > 0) {
            lr_b_puts(&b, "r/");
            lr_b_puts(&b, fail_sub);
            lr_b_puts(&b, ": ");
        }
        lr_b_puts(&b, lurk_fetch_err_text(first_fail));
        lr_b_puts(&b, " - cache kept");
        return false;
    }
    g_feed.updated_utc = now;
    bool feed_saved = g_storage_ok ? lurk_feed_save(g_api, &g_feed) : false;
    lurk_prune_dismissed(&g_state, now);
    bool state_ok = g_storage_ok ? lurk_state_save(g_api, &g_state) : false;
    if (fail_count == 0) {
        if (msg != NULL && msgcap > 0) {
            if (g_storage_ok && (!feed_saved || !state_ok)) lurk_set_msg(msg, msgcap, "Feed updated (save failed)");
            else lurk_set_msg(msg, msgcap, "Feed updated");
        }
    } else {
        lr_builder_t b;
        lr_b_init(&b, msg, msgcap);
        lr_b_puts(&b, "Updated ");
        lr_b_int(&b, ok_count);
        lr_b_puts(&b, "/");
        lr_b_int(&b, ok_count + fail_count);
        lr_b_puts(&b, " (r/");
        lr_b_puts(&b, fail_sub);
        lr_b_puts(&b, ": ");
        lr_b_puts(&b, lurk_fetch_err_text(first_fail));
        lr_b_puts(&b, ")");
    }
    return true;
}

/* ---- thread snapshots ---- */
static const char *const *lurk_prev_id_ptrs(void) {
    /* Returns pointers through g_prev_ids; build a small static pointer table. */
    static const char *ptrs[LURK_MAX_COMMENTS];
    for (int32_t i = 0; i < g_prev_count; ++i) ptrs[i] = g_prev_ids[i];
    return ptrs;
}

static void lurk_capture_prev_ids(void) {
    g_prev_count = 0;
    if (!g_thread_loaded) return;
    for (int32_t i = 0; i < g_thread.comment_count && i < LURK_MAX_COMMENTS; ++i) {
        lr_copy(g_prev_ids[g_prev_count], LURK_ID_LEN, g_thread.comments[i].id);
        if (lr_valid_id(g_prev_ids[g_prev_count])) ++g_prev_count;
    }
}

static bool lurk_fetch_thread(const char *id, bool have_prev, char *msg, size_t msgcap) {
    if (g_api == NULL || (g_api->caps & MOS_CAP_NET) == 0) {
        lurk_set_msg(msg, msgcap, "Offline - thread not loaded");
        return false;
    }
    if (!g_fetcher_override &&
        (g_api->http_request == NULL && (!MOS_HAS_FIELD(g_api, http_request_ex) || g_api->http_request_ex == NULL))) {
        lurk_set_msg(msg, msgcap, "Offline - thread not loaded");
        return false;
    }
    if (!have_prev) g_prev_count = 0;
    char old_sub[LURK_SUB_LEN], old_title[LURK_TITLE_LEN], old_author[LURK_AUTHOR_LEN];
    lr_copy(old_sub, sizeof(old_sub), g_thread.post.subreddit);
    lr_copy(old_title, sizeof(old_title), g_thread.post.title);
    lr_copy(old_author, sizeof(old_author), g_thread.post.author);
    int64_t old_created = g_thread.post.created_utc;
    int32_t old_score = g_thread.post.score;
    int32_t old_comments = g_thread.post.num_comments;
    char url[320];
    lurk_url_thread(url, sizeof(url), id);
    uint32_t len = 0;
    int32_t status = 0;
    lurk_fetch_status_t fs = lurk_fetch(url, g_response, sizeof(g_response) - 1, &len, &status);
    if (fs != LURK_FETCH_OK) {
        lr_builder_t b;
        lr_b_init(&b, msg, msgcap);
        lr_b_puts(&b, lurk_fetch_err_text(fs));
        return false;
    }
    const char *const *prev_ptr = have_prev ? lurk_prev_id_ptrs() : NULL;
    int32_t prev_count = have_prev ? g_prev_count : 0;
    /* Validate before touching the cached snapshot. */
    if (!lurk_parse_thread_json(g_response, len, id, prev_ptr, prev_count, have_prev, NULL)) {
        lurk_set_msg(msg, msgcap, lurk_fetch_err_text(LURK_FETCH_BAD_RESPONSE));
        return false;
    }
    lr_zero(&g_thread, sizeof(g_thread));
    if (!lurk_parse_thread_json(g_response, len, id, prev_ptr, prev_count, have_prev, &g_thread)) {
        lurk_set_msg(msg, msgcap, lurk_fetch_err_text(LURK_FETCH_BAD_RESPONSE));
        return false;
    }
    lurk_normalize_sub_field(g_thread.post.subreddit);
    if (!lr_valid_sub_name(g_thread.post.subreddit)) {
        lr_copy(g_thread.post.subreddit, sizeof(g_thread.post.subreddit),
                lr_valid_sub_name(old_sub) ? old_sub : "unknown");
    }
    if (g_thread.post.title[0] == '\0') lr_copy(g_thread.post.title, sizeof(g_thread.post.title), old_title);
    if (g_thread.post.author[0] == '\0') lr_copy(g_thread.post.author, sizeof(g_thread.post.author), old_author);
    if (g_thread.post.created_utc <= 0) g_thread.post.created_utc = old_created;
    if (g_thread.post.score == 0 && old_score != 0) g_thread.post.score = old_score;
    if (g_thread.post.num_comments <= 0 && old_comments > 0) g_thread.post.num_comments = old_comments;
    g_thread.updated_utc = lurk_now();
    g_thread_loaded = true;
    int32_t new_count = 0;
    if (have_prev) {
        for (int32_t i = 0; i < g_thread.comment_count; ++i) {
            if (g_thread.comments[i].flags & LURK_COMMENT_NEW) ++new_count;
        }
    }
    bool saved = true;
    if (g_storage_ok) saved = lurk_thread_save(g_api, &g_thread);
    if (msg != NULL && msgcap > 0) {
        lr_builder_t b;
        lr_b_init(&b, msg, msgcap);
        if (!have_prev) {
            lr_b_puts(&b, "Thread loaded");
        } else if (new_count > 0) {
            lr_b_puts(&b, "Updated - ");
            lr_b_int(&b, new_count);
            lr_b_puts(&b, new_count == 1 ? " new comment" : " new comments");
        } else {
            lr_b_puts(&b, "Updated - no new comments");
        }
        if (g_storage_ok && !saved) lr_b_puts(&b, " (not saved)");
    }
    return true;
}

static bool lurk_model_open_thread(const char *id, char *msg, size_t msgcap) {
    if (!lr_valid_id(id)) {
        lurk_set_msg(msg, msgcap, "Invalid post");
        return false;
    }
    g_thread_loaded = false;
    lurk_thread_stub(id);
    bool corrupted = false;
    if (g_storage_ok) {
        lurk_load_status_t ls = lurk_thread_load(g_api, id, &g_thread);
        if (ls == LURK_LOAD_OK && lurk_thread_id_matches(&g_thread, id)) {
            lurk_normalize_sub_field(g_thread.post.subreddit);
            g_thread_loaded = true;
            if (msg != NULL && msgcap > 0) {
                lr_builder_t b;
                lr_b_init(&b, msg, msgcap);
                lr_b_puts(&b, "Cached snapshot - ");
                char ago[24];
                lr_format_ago(ago, sizeof(ago), lurk_now(), g_thread.updated_utc);
                lr_b_puts(&b, ago);
                lr_b_puts(&b, " - Update to refresh");
            }
            return true;
        }
        if (ls == LURK_LOAD_CORRUPT || ls == LURK_LOAD_IO) corrupted = true;
        /* Restore stub metadata if a partial load touched the post. */
        lurk_thread_stub(id);
    }
    if (lurk_fetch_thread(id, false, msg, msgcap)) return true;
    if (corrupted) {
        if (msg != NULL && msgcap > 0) {
            /* Keep the fetch failure reason but note the unreadable cache. */
            size_t n = lr_strlen(msg);
            if (n + 20 < msgcap) {
                char tmp[160];
                lr_copy(tmp, sizeof(tmp), msg);
                lr_builder_t b;
                lr_b_init(&b, msg, msgcap);
                lr_b_puts(&b, tmp);
                lr_b_puts(&b, " (snapshot unreadable)");
            }
        }
    }
    return false;
}

static bool lurk_model_update_thread(char *msg, size_t msgcap) {
    const char *id = g_thread.post.id;
    if (!lr_valid_id(id)) {
        lurk_set_msg(msg, msgcap, "No thread open");
        return false;
    }
    if (g_api == NULL || (g_api->caps & MOS_CAP_NET) == 0) {
        lurk_set_msg(msg, msgcap, "Offline - cached snapshot kept");
        return false;
    }
    if (!g_fetcher_override &&
        (g_api->http_request == NULL && (!MOS_HAS_FIELD(g_api, http_request_ex) || g_api->http_request_ex == NULL))) {
        lurk_set_msg(msg, msgcap, "Offline - cached snapshot kept");
        return false;
    }
    bool have_prev = g_thread_loaded;
    if (have_prev) lurk_capture_prev_ids();
    char err[128];
    /* Save old flags/state is not needed: parse failure returns before overwrite. */
    bool ok = lurk_fetch_thread(id, have_prev, err, sizeof(err));
    if (!ok) {
        lr_builder_t b;
        lr_b_init(&b, msg, msgcap);
        lr_b_puts(&b, err);
        if (msgcap > 0) lr_b_puts(&b, have_prev ? " - cached snapshot kept" : "");
        return false;
    }
    lurk_set_msg(msg, msgcap, err);
    return true;
}

static int lurk_model_get_position(const char *post_id, char *anchor, size_t anchor_cap,
                                   int32_t *page, int32_t *offset) {
    int idx = lurk_pos_index(&g_state, post_id);
    if (idx < 0) {
        if (anchor != NULL && anchor_cap > 0) anchor[0] = '\0';
        if (page != NULL) *page = 0;
        if (offset != NULL) *offset = 0;
        return 0;
    }
    const lurk_position_t *p = &g_state.positions[idx];
    if (anchor != NULL && anchor_cap > 0) lr_copy(anchor, anchor_cap, p->anchor_id);
    if (page != NULL) *page = p->page;
    if (offset != NULL) *offset = p->offset;
    return 1;
}

static void lurk_model_set_position(const char *post_id, const char *anchor,
                                    int32_t page, int32_t offset) {
    if (!lr_valid_id(post_id)) return;
    int idx = lurk_pos_index(&g_state, post_id);
    if (idx < 0) {
        if (g_state.pos_count < LURK_MAX_POSITIONS) {
            idx = g_state.pos_count++;
        } else {
            int oldest = 0;
            for (int32_t i = 1; i < g_state.pos_count; ++i) {
                if (g_state.positions[i].updated_utc < g_state.positions[oldest].updated_utc) oldest = i;
            }
            idx = oldest;
        }
    }
    lurk_position_t *p = &g_state.positions[idx];
    lr_zero(p, sizeof(*p));
    lr_copy(p->post_id, sizeof(p->post_id), post_id);
    if (anchor != NULL) lr_copy(p->anchor_id, sizeof(p->anchor_id), anchor);
    p->page = page < 0 ? 0 : page;
    p->offset = offset < 0 ? 0 : offset;
    p->updated_utc = lurk_now();
}

static void lurk_model_remove_position(const char *post_id) {
    int idx = lurk_pos_index(&g_state, post_id);
    if (idx < 0) return;
    for (int32_t i = idx; i + 1 < g_state.pos_count; ++i) g_state.positions[i] = g_state.positions[i + 1];
    --g_state.pos_count;
}

static void lurk_add_dismissed(const char *id, int64_t now) {
    if (!lr_valid_id(id)) return;
    for (int32_t i = 0; i < g_state.dismissed_count; ++i) {
        if (lr_streq(g_state.dismissed[i].id, id)) {
            g_state.dismissed[i].dismissed_at = now;
            return;
        }
    }
    if (g_state.dismissed_count >= LURK_MAX_DISMISSED) {
        int oldest = 0;
        for (int32_t i = 1; i < g_state.dismissed_count; ++i) {
            if (g_state.dismissed[i].dismissed_at < g_state.dismissed[oldest].dismissed_at) oldest = i;
        }
        for (int32_t i = oldest; i + 1 < g_state.dismissed_count; ++i) {
            g_state.dismissed[i] = g_state.dismissed[i + 1];
        }
        --g_state.dismissed_count;
    }
    lurk_dismissed_t *d = &g_state.dismissed[g_state.dismissed_count++];
    lr_zero(d, sizeof(*d));
    lr_copy(d->id, sizeof(d->id), id);
    d->dismissed_at = now;
}

static bool lurk_model_mark_read(const char *id, bool keep, char *msg, size_t msgcap) {
    if (!lr_valid_id(id)) {
        lurk_set_msg(msg, msgcap, "No post");
        return false;
    }
    int64_t now = lurk_now();
    if (keep) {
        int ki = lurk_kept_index(&g_state, id);
        if (ki < 0 && g_state.kept_count >= LURK_MAX_KEPT) {
            lurk_set_msg(msg, msgcap, "Kept list is full");
            return false;
        }
        lurk_kept_t summary;
        lr_zero(&summary, sizeof(summary));
        bool have = false;
        if (g_thread_loaded && lr_streq(g_thread.post.id, id)) {
            summary.id[0] = '\0';
            lr_copy(summary.id, sizeof(summary.id), id);
            lr_copy(summary.subreddit, sizeof(summary.subreddit), g_thread.post.subreddit);
            lr_copy(summary.title, sizeof(summary.title), g_thread.post.title);
            summary.created_utc = g_thread.post.created_utc;
            summary.score = g_thread.post.score;
            summary.num_comments = g_thread.comment_count > 0 ? g_thread.comment_count : g_thread.post.num_comments;
            have = true;
        } else {
            lurk_feed_post_t fp;
            if (lurk_feed_post_by_id(id, &fp)) {
                lr_copy(summary.id, sizeof(summary.id), id);
                lr_copy(summary.subreddit, sizeof(summary.subreddit), fp.subreddit);
                lr_copy(summary.title, sizeof(summary.title), fp.title);
                summary.created_utc = fp.created_utc;
                summary.score = fp.score;
                summary.num_comments = fp.num_comments;
                have = true;
            } else if (ki >= 0) {
                summary = g_state.kept[ki];
                have = true;
            }
        }
        if (!have) {
            lurk_set_msg(msg, msgcap, "Post not found");
            return false;
        }
        lurk_normalize_sub_field(summary.subreddit);
        summary.updated_utc = now;
        if (ki >= 0) g_state.kept[ki] = summary;
        else g_state.kept[g_state.kept_count++] = summary;
        /* remove any accidental dismissal for the same id */
        for (int32_t i = 0; i < g_state.dismissed_count; ++i) {
            if (lr_streq(g_state.dismissed[i].id, id)) {
                for (int32_t j = i; j + 1 < g_state.dismissed_count; ++j) {
                    g_state.dismissed[j] = g_state.dismissed[j + 1];
                }
                --g_state.dismissed_count;
                break;
            }
        }
        bool snap_ok = true;
        if (g_storage_ok && g_thread_loaded && lr_streq(g_thread.post.id, id)) {
            g_thread.updated_utc = now;
            snap_ok = lurk_thread_save(g_api, &g_thread);
        }
        bool saved = g_storage_ok ? lurk_save_state_now(NULL, 0) : true;
        if (msg != NULL && msgcap > 0) {
            if (g_storage_ok && (!saved || !snap_ok)) lurk_set_msg(msg, msgcap, "Kept; save failed");
            else if (!g_storage_ok) lurk_set_msg(msg, msgcap, "Kept for this session (no storage)");
            else lurk_set_msg(msg, msgcap, "Kept - comments stay available");
        }
        return true;
    }
    /* Delete and move on: remember dismissed id, drop snapshot and position. */
    int ki = lurk_kept_index(&g_state, id);
    if (ki >= 0) {
        for (int32_t i = ki; i + 1 < g_state.kept_count; ++i) g_state.kept[i] = g_state.kept[i + 1];
        --g_state.kept_count;
    }
    lurk_add_dismissed(id, now);
    lurk_model_remove_position(id);
    bool saved = g_storage_ok ? lurk_save_state_now(NULL, 0) : true;
    bool removed = false;
    bool remove_ok = true;
    if (g_storage_ok) {
        if (saved) {
            remove_ok = lurk_thread_remove(g_api, id);
            removed = remove_ok;
        }
    }
    if (g_thread_loaded && lr_streq(g_thread.post.id, id)) g_thread_loaded = false;
    if (msg != NULL && msgcap > 0) {
        if (!g_storage_ok) lurk_set_msg(msg, msgcap, "Dismissed for this session (no storage)");
        else if (!saved) lurk_set_msg(msg, msgcap, "Dismissed in memory; save failed");
        else if (!remove_ok) lurk_set_msg(msg, msgcap, "Dismissed; snapshot remove failed");
        else lurk_set_msg(msg, msgcap, removed ? "Dismissed - snapshot removed" : "Dismissed");
    }
    return true;
}

static bool lurk_model_save_state(void) {
    if (!g_storage_ok) return false;
    return lurk_save_state_now(NULL, 0);
}

/* ---- init / boot refresh ---- */
static void lurk_model_init(const struct mos_api *api) {
    g_api = api;
    lurk_defaults(&g_state);
    lr_zero(&g_feed, sizeof(g_feed));
    lr_zero(&g_thread, sizeof(g_thread));
    g_thread_loaded = false;
    g_storage_ok = lurk_storage_ready(api);
    lurk_fetch_set(NULL);
    g_prev_count = 0;
    g_response[0] = '\0';
    g_boot_msg[0] = '\0';
    if (!g_storage_ok) {
        lurk_set_msg(g_boot_msg, sizeof(g_boot_msg), "Storage unavailable - session only");
        return;
    }
    lurk_load_status_t ls = lurk_state_load(api, &g_state);
    if (ls == LURK_LOAD_OK) {
        lurk_sanitize_source(g_state.source);
    } else if (ls == LURK_LOAD_MISSING) {
        lurk_defaults(&g_state);
    } else {
        lurk_defaults(&g_state);
        lurk_set_msg(g_boot_msg, sizeof(g_boot_msg), "Saved data unreadable - defaults loaded");
    }
    lr_zero(&g_feed, sizeof(g_feed));
    lurk_load_status_t lf = lurk_feed_load(api, &g_feed);
    if (lf == LURK_LOAD_OK) {
        /* normalize loaded subreddits */
        for (int32_t i = 0; i < g_feed.count; ++i) lurk_normalize_sub_field(g_feed.posts[i].subreddit);
    } else {
        lr_zero(&g_feed, sizeof(g_feed));
        if (lf == LURK_LOAD_CORRUPT && g_boot_msg[0] == '\0') {
            lurk_set_msg(g_boot_msg, sizeof(g_boot_msg), "Feed cache unreadable - ignored");
        }
    }
    int64_t now = lurk_now();
    if (g_state.feed_interval > 0 && g_state.sub_count > 0 &&
        (g_feed.updated_utc <= 0 || now - g_feed.updated_utc >= g_state.feed_interval)) {
        char rmsg[128];
        rmsg[0] = '\0';
        lurk_refresh_feed(rmsg, sizeof(rmsg));
        if (rmsg[0] != '\0') lurk_set_msg(g_boot_msg, sizeof(g_boot_msg), rmsg);
    } else if (g_boot_msg[0] == '\0') {
        lurk_set_msg(g_boot_msg, sizeof(g_boot_msg), "Ready");
    }
}
