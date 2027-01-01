/* dict_store.c — history.txt + cache/<word>.json on app-scoped storage. */
#include "dict_store.h"

#include "dict_util.h"

static const struct mos_api* g_api;
static void* g_host;

void dict_store_init(const struct mos_api* api, void* host) {
    g_api = api;
    g_host = host;
}

static bool Storage(void) {
    return g_api != NULL && (g_api->caps & MOS_CAP_STORAGE) != 0 && g_api->file_open != NULL;
}

static int ReadAll(const char* path, char* buf, int cap) {
    void* file;
    int len = 0;

    if (!Storage() || buf == NULL || cap <= 1) {
        return -1;
    }
    buf[0] = '\0';
    file = g_api->file_open(g_host, path, MOS_FILE_READ);
    if (file == NULL) {
        return -1;
    }
    while (len < cap - 1) {
        int32_t n = g_api->file_read(g_host, file, buf + len, (uint32_t)(cap - 1 - len));
        if (n < 0) {
            len = -1;
            break;
        }
        if (n == 0) {
            break;
        }
        len += n;
    }
    g_api->file_close(g_host, file);
    if (len < 0) {
        buf[0] = '\0';
        return -1;
    }
    buf[len] = '\0';
    return len;
}

static bool WriteAll(const char* path, const char* data, int len) {
    void* file;
    int at = 0;

    if (!Storage()) {
        return false;
    }
    file = g_api->file_open(g_host, path,
                            MOS_FILE_WRITE | MOS_FILE_CREATE | MOS_FILE_TRUNCATE);
    if (file == NULL) {
        return false;
    }
    while (at < len) {
        int32_t n = g_api->file_write(g_host, file, data + at, (uint32_t)(len - at));
        if (n <= 0) {
            g_api->file_close(g_host, file);
            return false;
        }
        at += n;
    }
    g_api->file_close(g_host, file);
    return true;
}

/* Split a newline-separated buffer into fixed-stride strings. */
static int SplitLines(char* buf, int len, char* out, int stride, int max) {
    int count = 0;
    int start = 0;
    int i;

    for (i = 0; i <= len && count < max; ++i) {
        if (i == len || buf[i] == '\n') {
            int end = i;
            int n;
            int k;
            while (end > start && (buf[end - 1] == '\r' || buf[end - 1] == ' ')) {
                --end;
            }
            n = end - start;
            if (n > 0) {
                char* dst = out + count * stride;
                if (n > stride - 1) {
                    n = stride - 1;
                }
                for (k = 0; k < n; ++k) {
                    dst[k] = buf[start + k];
                }
                dst[n] = '\0';
                ++count;
            }
            start = i + 1;
        }
    }
    return count;
}

/* ------------------------------------------------------------------ history */

void dict_history_load(dict_history_t* history) {
    static char buf[DICT_HISTORY_MAX * DICT_WORD_CAP + 32];
    int len;

    history->count = 0;
    len = ReadAll("history.txt", buf, (int)sizeof(buf));
    if (len <= 0) {
        return;
    }
    history->count = SplitLines(buf, len, (char*)history->words, DICT_WORD_CAP, DICT_HISTORY_MAX);
}

void dict_history_save(const dict_history_t* history) {
    static char buf[DICT_HISTORY_MAX * (DICT_WORD_CAP + 1) + 1];
    int at = 0;
    int i;

    buf[0] = '\0';
    for (i = 0; i < history->count && i < DICT_HISTORY_MAX; ++i) {
        dict_copy(buf + at, (int)sizeof(buf) - at, history->words[i]);
        at += dict_len(history->words[i]);
        if (at < (int)sizeof(buf) - 1) {
            buf[at++] = '\n';
        }
    }
    buf[at] = '\0';
    WriteAll("history.txt", buf, at);
}

void dict_history_add(dict_history_t* history, const char* word) {
    int found = -1;
    int i;

    if (word == NULL || word[0] == '\0') {
        return;
    }
    for (i = 0; i < history->count; ++i) {
        if (dict_eq(history->words[i], word)) {
            found = i;
            break;
        }
    }
    if (found >= 0) {
        for (i = found; i + 1 < history->count; ++i) {
            dict_copy(history->words[i], DICT_WORD_CAP, history->words[i + 1]);
        }
        --history->count;
    }
    if (history->count >= DICT_HISTORY_MAX) {
        history->count = DICT_HISTORY_MAX - 1;
    }
    for (i = history->count; i > 0; --i) {
        dict_copy(history->words[i], DICT_WORD_CAP, history->words[i - 1]);
    }
    dict_copy(history->words[0], DICT_WORD_CAP, word);
    ++history->count;
}

void dict_history_clear(dict_history_t* history) {
    history->count = 0;
    WriteAll("history.txt", "", 0);
}

/* -------------------------------------------------------------------- cache */

static void CachePath(const char* word, char* out, int cap) {
    dict_copy(out, cap, "cache/");
    dict_append(out, cap, word);
    dict_append(out, cap, ".json");
}

int dict_cache_load(const char* word, char* buf, int cap) {
    char path[96];
    if (word == NULL || word[0] == '\0') {
        return -1;
    }
    CachePath(word, path, (int)sizeof(path));
    return ReadAll(path, buf, cap);
}

static void WriteIndex(char words[][DICT_WORD_CAP], int count) {
    static char buf[DICT_CACHE_MAX * (DICT_WORD_CAP + 1) + 1];
    int at = 0;
    int i;

    buf[0] = '\0';
    for (i = 0; i < count; ++i) {
        dict_copy(buf + at, (int)sizeof(buf) - at, words[i]);
        at += dict_len(words[i]);
        if (at < (int)sizeof(buf) - 1) {
            buf[at++] = '\n';
        }
    }
    buf[at] = '\0';
    WriteAll("cache/index.txt", buf, at);
}

static void UpdateIndex(const char* word) {
    static char buf[DICT_CACHE_MAX * (DICT_WORD_CAP + 1) + 32];
    char words[DICT_CACHE_MAX][DICT_WORD_CAP];
    int count = 0;
    int len;
    int at = -1;
    int i;

    len = ReadAll("cache/index.txt", buf, (int)sizeof(buf));
    if (len > 0) {
        count = SplitLines(buf, len, (char*)words, DICT_WORD_CAP, DICT_CACHE_MAX);
    }
    for (i = 0; i < count; ++i) {
        if (dict_eq(words[i], word)) {
            at = i;
            break;
        }
    }
    if (at >= 0) {
        for (i = at; i + 1 < count; ++i) {
            dict_copy(words[i], DICT_WORD_CAP, words[i + 1]);
        }
        --count;
    }
    while (count > DICT_CACHE_MAX - 1) {
        char path[96];
        CachePath(words[count - 1], path, (int)sizeof(path));
        if (g_api->file_remove != NULL) {
            g_api->file_remove(g_host, path);
        }
        --count;
    }
    for (i = count; i > 0; --i) {
        dict_copy(words[i], DICT_WORD_CAP, words[i - 1]);
    }
    dict_copy(words[0], DICT_WORD_CAP, word);
    ++count;
    WriteIndex(words, count);
}

bool dict_cache_save(const char* word, const char* body, int len) {
    char path[96];

    if (!Storage() || word == NULL || word[0] == '\0' || body == NULL || len <= 0) {
        return false;
    }
    if (MOS_HAS_FIELD(g_api, dir_create) && g_api->dir_create != NULL) {
        g_api->dir_create(g_host, "cache");
    }
    CachePath(word, path, (int)sizeof(path));
    if (!WriteAll(path, body, len)) {
        return false;
    }
    UpdateIndex(word);
    return true;
}
