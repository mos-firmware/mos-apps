/*
 * Read later — queue scanning and file moves. See rl_queue.h.
 *
 * dir_list() schema: ABI 2.1 documents
 *   [{"name":"x.txt","type":"file","size":1234}]
 * Older hosts emitted {"name","dir":bool,"size"}, and some hosts repeat the
 * app-rooted path in `name`. All three are accepted; only the basename is kept.
 */
#include "rl_queue.h"

#define RL_DIR_JSON_MAX 8192
#define RL_CHUNK 4096

static char g_dir_json[RL_DIR_JSON_MAX];
static char g_chunk[RL_CHUNK];

/* ------------------------------------------------------------------ scanning */

static char LowerChar(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static const char* FindChar(const char* p, const char* end, char needle) {
    while (p < end) {
        if (*p == needle) {
            return p;
        }
        ++p;
    }
    return NULL;
}

static const char* SkipWs(const char* p, const char* end) {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) {
        ++p;
    }
    return p;
}

static int32_t HexDigit(char c) {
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

/* p points at the opening quote. Copies the JSON string (including \u
 * escapes, which dir_list may use for non-ASCII file names) and advances
 * *out. */
static const char* ReadString(const char* p, const char* end, char* out, int32_t cap) {
    int32_t w = 0;
    if (p >= end || *p != '"') {
        return NULL;
    }
    ++p;
    while (p < end && *p != '"') {
        char c = *p;
        if (c == '\\' && p + 1 < end) {
            ++p;
            switch (*p) {
                case 'n': c = '\n'; break;
                case 't': c = '\t'; break;
                case 'r': c = '\r'; break;
                case 'b': c = '\b'; break;
                case 'f': c = '\f'; break;
                case 'u': {
                    uint32_t cp = 0;
                    bool ok = true;
                    for (int32_t k = 1; k <= 4; ++k) {
                        int32_t d = (p + k < end) ? HexDigit(p[k]) : -1;
                        if (d < 0) {
                            ok = false;
                            break;
                        }
                        cp = cp * 16u + (uint32_t)d;
                    }
                    if (!ok) {
                        c = '?';
                        break;
                    }
                    p += 4;
                    /* A UTF-16 surrogate pair arrives as two escapes. */
                    if (cp >= 0xD800u && cp <= 0xDBFFu && p + 6 < end && p[1] == '\\' &&
                        p[2] == 'u') {
                        uint32_t low = 0;
                        bool low_ok = true;
                        for (int32_t k = 3; k <= 6; ++k) {
                            int32_t d = HexDigit(p[k]);
                            if (d < 0) {
                                low_ok = false;
                                break;
                            }
                            low = low * 16u + (uint32_t)d;
                        }
                        if (low_ok && low >= 0xDC00u && low <= 0xDFFFu) {
                            cp = 0x10000u + ((cp - 0xD800u) << 10) + (low - 0xDC00u);
                            p += 6;
                        }
                    }
                    char utf8[4];
                    int32_t n = 0;
                    if (cp < 0x80u) {
                        utf8[n++] = (char)cp;
                    } else if (cp < 0x800u) {
                        utf8[n++] = (char)(0xC0 | (cp >> 6));
                        utf8[n++] = (char)(0x80 | (cp & 0x3Fu));
                    } else if (cp < 0x10000u) {
                        utf8[n++] = (char)(0xE0 | (cp >> 12));
                        utf8[n++] = (char)(0x80 | ((cp >> 6) & 0x3Fu));
                        utf8[n++] = (char)(0x80 | (cp & 0x3Fu));
                    } else {
                        utf8[n++] = (char)(0xF0 | (cp >> 18));
                        utf8[n++] = (char)(0x80 | ((cp >> 12) & 0x3Fu));
                        utf8[n++] = (char)(0x80 | ((cp >> 6) & 0x3Fu));
                        utf8[n++] = (char)(0x80 | (cp & 0x3Fu));
                    }
                    for (int32_t k = 0; k < n; ++k) {
                        if (out != NULL && w < cap - 1) {
                            out[w++] = utf8[k];
                        }
                    }
                    ++p;
                    continue;
                }
                default: c = *p; break;
            }
        }
        if (out != NULL && w < cap - 1) {
            out[w++] = c;
        }
        ++p;
    }
    if (p < end) {
        ++p; /* closing quote */
    }
    if (out != NULL && cap > 0) {
        out[w] = '\0';
    }
    return p;
}

static const char* FindKeyValue(const char* start, const char* end, const char* key) {
    int32_t klen = rl_strlen(key);
    const char* p = start;
    while (p < end) {
        if (*p != '"') {
            ++p;
            continue;
        }
        const char* key_start = p + 1;
        const char* key_end = FindChar(key_start, end, '"');
        if (key_end == NULL) {
            return NULL;
        }
        p = key_end + 1;
        if (key_end - key_start == klen) {
            bool same = true;
            for (int32_t i = 0; i < klen; ++i) {
                if (LowerChar(key_start[i]) != LowerChar(key[i])) {
                    same = false;
                    break;
                }
            }
            if (same) {
                p = SkipWs(p, end);
                if (p < end && *p == ':') {
                    return SkipWs(p + 1, end);
                }
            }
        }
        /* skip this value so a string value cannot look like a key */
        p = SkipWs(p, end);
        if (p < end && *p == ':') {
            p = SkipWs(p + 1, end);
            if (p < end && *p == '"') {
                const char* q = ReadString(p, end, NULL, 0);
                p = q != NULL ? q : end;
            } else {
                while (p < end && *p != ',' && *p != '}') {
                    ++p;
                }
            }
        }
    }
    return NULL;
}

static bool KeyBool(const char* start, const char* end, const char* key, bool* value) {
    const char* p = FindKeyValue(start, end, key);
    if (p == NULL) {
        return false;
    }
    if (rl_starts_with_ci(p, "true")) {
        *value = true;
        return true;
    }
    if (rl_starts_with_ci(p, "false")) {
        *value = false;
        return true;
    }
    return false;
}

static int64_t KeyInt(const char* start, const char* end, const char* key) {
    const char* p = FindKeyValue(start, end, key);
    int64_t v = 0;
    if (p == NULL) {
        return 0;
    }
    while (p < end && *p >= '0' && *p <= '9') {
        v = v * 10 + (*p - '0');
        ++p;
    }
    return v;
}

static bool KeyString(const char* start, const char* end, const char* key, char* out, int32_t cap) {
    const char* p = FindKeyValue(start, end, key);
    if (p == NULL || p >= end || *p != '"') {
        return false;
    }
    return ReadString(p, end, out, cap) != NULL;
}

static void ReadOne(const struct mos_api* api, void* host, rl_item_t* item, int64_t dir_bytes,
                    const char* dir) {
    char path[RL_PATH_MAX];
    char* buf = g_chunk;
    rl_meta_t meta;

    item->saved = 0;
    item->words = 0;
    item->minutes = 0;
    item->bytes = dir_bytes > 0 && dir_bytes < 0x7FFFFFFF ? (int32_t)dir_bytes : 0;
    item->host[0] = '\0';
    item->source[0] = '\0';
    rl_stem(item->name, item->title, (int32_t)sizeof(item->title));

    rl_queue_path(path, (int32_t)sizeof(path), dir, item->name);
    void* file = api->file_open != NULL ? api->file_open(host, path, MOS_FILE_READ) : NULL;
    if (file == NULL) {
        /* Still listed, so a broken file can be deleted from the device. */
        rl_copy(item->title, (int32_t)sizeof(item->title), item->name);
        return;
    }

    int64_t size = api->file_size != NULL ? api->file_size(host, file) : 0;
    if (size > 0 && size < 0x7FFFFFFF) {
        item->bytes = (int32_t)size;
    }
    int32_t first = api->file_read != NULL ? api->file_read(host, file, buf, RL_CHUNK) : 0;
    if (first <= 0) {
        api->file_close(host, file);
        return;
    }

    rl_parse_header(buf, first, &meta);
    if (meta.title[0] != '\0') {
        rl_copy(item->title, (int32_t)sizeof(item->title), meta.title);
    }
    rl_copy(item->source, (int32_t)sizeof(item->source), meta.source);
    rl_url_host(item->source, item->host, (int32_t)sizeof(item->host));
    item->saved = meta.saved;

    /* Count words in the body bytes already read, then scale by the file
     * size. The queue reads ~4 KB per article; opening the article counts the
     * text exactly. */
    int32_t body_in_first = first > meta.body_at ? first - meta.body_at : 0;
    int32_t prefix_words = rl_count_words(buf + meta.body_at, body_in_first);
    int32_t words = prefix_words;
    int64_t total_body = item->bytes > meta.body_at ? (int64_t)item->bytes - meta.body_at
                                                     : body_in_first;
    if (body_in_first > 0 && total_body > body_in_first) {
        words = (int32_t)(((int64_t)prefix_words * total_body) / body_in_first);
    }
    api->file_close(host, file);

    item->words = words;
    item->minutes = rl_reading_minutes(words);
}

static void SortNewestFirst(rl_queue_t* queue) {
    for (int32_t i = 1; i < queue->count; ++i) {
        rl_item_t hold = queue->items[i];
        int32_t j = i - 1;
        while (j >= 0) {
            rl_item_t* prev = &queue->items[j];
            bool before;
            if (prev->saved != hold.saved) {
                before = prev->saved > hold.saved;
            } else {
                int32_t cmp = 0;
                for (int32_t k = 0; prev->name[k] != '\0' || hold.name[k] != '\0'; ++k) {
                    if (prev->name[k] != hold.name[k]) {
                        cmp = (unsigned char)prev->name[k] - (unsigned char)hold.name[k];
                        break;
                    }
                }
                before = cmp > 0; /* descending name: timestamped names sort newest first */
            }
            if (before) {
                break;
            }
            queue->items[j + 1] = *prev;
            --j;
        }
        queue->items[j + 1] = hold;
    }
}

static void AddEntry(rl_queue_t* queue, const char* name, int64_t size) {
    if (!rl_is_article_name(name)) {
        return;
    }
    if (queue->count >= RL_MAX_ITEMS) {
        queue->truncated = true;
        return;
    }
    rl_item_t* item = &queue->items[queue->count];
    rl_copy(item->name, (int32_t)sizeof(item->name), rl_basename(name));
    item->bytes = size > 0 && size < 0x7FFFFFFF ? (int32_t)size : 0;
    ++queue->count;
}

int32_t rl_queue_load_dir(const struct mos_api* api, void* host, rl_queue_t* queue,
                          const char* dir) {
    if (queue == NULL) {
        return MOS_ERR_INVALID;
    }
    if (dir == NULL || dir[0] == '\0') {
        dir = RL_INBOX_DIR;
    }
    queue->count = 0;
    queue->truncated = false;
    queue->error = MOS_OK;
    if (api == NULL || api->dir_list == NULL) {
        queue->error = MOS_ERR_UNSUPPORTED;
        return queue->error;
    }
    if ((api->caps & MOS_CAP_STORAGE) == 0) {
        queue->error = MOS_ERR_UNSUPPORTED;
        return queue->error;
    }

    int32_t length = api->dir_list(host, dir, g_dir_json, (uint32_t)sizeof(g_dir_json) - 1);
    if (length < 0) {
        queue->error = length;
        return length;
    }
    if (length >= (int32_t)sizeof(g_dir_json) - 1) {
        queue->truncated = true;
        length = (int32_t)sizeof(g_dir_json) - 1;
    }
    g_dir_json[length] = '\0';

    const char* p = g_dir_json;
    const char* end = g_dir_json + length;
    while (p < end) {
        p = SkipWs(p, end);
        if (p >= end) {
            break;
        }
        if (*p == '{') {
            const char* obj = p;
            const char* obj_end = p;
            bool in_string = false;
            int32_t depth = 0;
            while (obj_end < end) {
                char c = *obj_end;
                if (in_string) {
                    if (c == '\\' && obj_end + 1 < end) {
                        obj_end += 2;
                        continue;
                    }
                    if (c == '"') {
                        in_string = false;
                    }
                } else if (c == '"') {
                    in_string = true;
                } else if (c == '{') {
                    ++depth;
                } else if (c == '}') {
                    --depth;
                    if (depth == 0) {
                        ++obj_end;
                        break;
                    }
                }
                ++obj_end;
            }
            char name[RL_PATH_MAX];
            name[0] = '\0';
            bool have_name = KeyString(obj, obj_end, "name", name, (int32_t)sizeof(name));
            int64_t size = KeyInt(obj, obj_end, "size");
            bool is_dir = false;
            if (!KeyBool(obj, obj_end, "dir", &is_dir)) {
                char type[16];
                type[0] = '\0';
                if (KeyString(obj, obj_end, "type", type, (int32_t)sizeof(type))) {
                    is_dir = rl_starts_with_ci(type, "dir");
                }
            }
            if (have_name && !is_dir) {
                AddEntry(queue, name, size);
            }
            p = obj_end;
            continue;
        }
        if (*p == '"') {
            /* Legacy/bare string entry. */
            char name[RL_PATH_MAX];
            name[0] = '\0';
            const char* next = ReadString(p, end, name, (int32_t)sizeof(name));
            if (name[0] != '\0') {
                AddEntry(queue, name, 0);
            }
            p = next != NULL ? next : p + 1;
            continue;
        }
        ++p;
    }

    for (int32_t i = 0; i < queue->count; ++i) {
        ReadOne(api, host, &queue->items[i], queue->items[i].bytes, dir);
    }
    SortNewestFirst(queue);
    return queue->count;
}

int32_t rl_queue_load(const struct mos_api* api, void* host, rl_queue_t* queue) {
    return rl_queue_load_dir(api, host, queue, RL_INBOX_DIR);
}

/* -------------------------------------------------------------------- moves */

void rl_queue_path(char* out, int32_t cap, const char* dir, const char* name) {
    if (out == NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    rl_append(out, cap, dir);
    rl_append_ch(out, cap, '/');
    rl_append(out, cap, rl_basename(name));
}

static void EnsureDir(const struct mos_api* api, void* host, const char* dir) {
    if (api->dir_create != NULL && MOS_HAS_FIELD(api, dir_create)) {
        (void)api->dir_create(host, dir);
    }
}

static int32_t CopyThenRemove(const struct mos_api* api, void* host, const char* from,
                              const char* to) {
    char* buf = g_chunk;
    void* in = api->file_open(host, from, MOS_FILE_READ);
    if (in == NULL) {
        return MOS_ERR_IO;
    }
    void* out = api->file_open(host, to, MOS_FILE_WRITE | MOS_FILE_CREATE | MOS_FILE_TRUNCATE);
    if (out == NULL) {
        api->file_close(host, in);
        return MOS_ERR_IO;
    }
    int32_t rc = MOS_OK;
    for (;;) {
        int32_t n = api->file_read(host, in, buf, (uint32_t)sizeof(buf));
        if (n < 0) {
            rc = MOS_ERR_IO;
            break;
        }
        if (n == 0) {
            break;
        }
        int32_t written = api->file_write(host, out, buf, (uint32_t)n);
        if (written != n) {
            rc = MOS_ERR_IO;
            break;
        }
    }
    api->file_close(host, in);
    api->file_close(host, out);
    if (rc == MOS_OK && api->file_remove != NULL) {
        rc = api->file_remove(host, from);
    }
    if (rc != MOS_OK && api->file_remove != NULL) {
        (void)api->file_remove(host, to);
    }
    return rc;
}

static bool PathExists(const struct mos_api* api, void* host, const char* path) {
    void* f = api->file_open(host, path, MOS_FILE_READ);
    if (f == NULL) {
        return false;
    }
    api->file_close(host, f);
    return true;
}

/* Archive path for `name` that does not replace an earlier article with the
 * same title: "a.txt", then "a-2.txt" .. "a-99.txt". */
static bool ArchivePath(const struct mos_api* api, void* host, const char* name, char* out,
                        int32_t cap) {
    rl_queue_path(out, cap, RL_ARCHIVE_DIR, name);
    if (!PathExists(api, host, out)) {
        return true;
    }
    int32_t len = 0;
    while (name[len] != '\0') {
        ++len;
    }
    int32_t dot = len;
    for (int32_t i = len - 1; i > 0; --i) {
        if (name[i] == '.') {
            dot = i;
            break;
        }
    }
    for (int32_t n = 2; n <= 99; ++n) {
        char alt[RL_NAME_MAX];
        int32_t k = 0;
        for (int32_t i = 0; i < dot && k < (int32_t)sizeof(alt) - 1; ++i) {
            alt[k++] = name[i];
        }
        alt[k] = '\0';
        rl_append_ch(alt, (int32_t)sizeof(alt), '-');
        rl_append_int(alt, (int32_t)sizeof(alt), n);
        rl_append(alt, (int32_t)sizeof(alt), name + dot);
        rl_queue_path(out, cap, RL_ARCHIVE_DIR, alt);
        if (!PathExists(api, host, out)) {
            return true;
        }
    }
    return false;
}

int32_t rl_queue_done(const struct mos_api* api, void* host, const char* name) {
    char from[RL_PATH_MAX];
    char to[RL_PATH_MAX];
    if (api == NULL || name == NULL || name[0] == '\0') {
        return MOS_ERR_INVALID;
    }
    rl_queue_path(from, (int32_t)sizeof(from), RL_INBOX_DIR, name);
    EnsureDir(api, host, RL_ARCHIVE_DIR);
    if (!ArchivePath(api, host, name, to, (int32_t)sizeof(to))) {
        return MOS_ERR_BUSY;
    }
    if (api->file_rename != NULL) {
        mos_result_t rc = api->file_rename(host, from, to);
        if (rc == MOS_OK) {
            return MOS_OK;
        }
    }
    return CopyThenRemove(api, host, from, to);
}

int32_t rl_queue_delete(const struct mos_api* api, void* host, const char* name) {
    char path[RL_PATH_MAX];
    if (api == NULL || name == NULL || api->file_remove == NULL) {
        return MOS_ERR_INVALID;
    }
    rl_queue_path(path, (int32_t)sizeof(path), RL_INBOX_DIR, name);
    return api->file_remove(host, path);
}
