/* wiki_cache.c - see wiki_cache.h. */
#include "wiki_cache.h"

#include <string.h>

#include "wiki_text.h"

#define CACHE_DIR "cache"
#define CACHE_INDEX CACHE_DIR "/index.txt"
#define CACHE_TMP CACHE_DIR "/tmp.txt"

static const struct mos_api* A;
static void* H;

static char g_iobuf[4096];  /* index */
static char g_sbuf[8192];   /* one search result set */

void wc_init(const struct mos_api* api, void* host) {
    A = api;
    H = host;
    if (A != NULL && MOS_HAS_FIELD(A, dir_create) && A->dir_create != NULL) {
        A->dir_create(H, CACHE_DIR);
    }
}

static void* Open(const char* path, uint32_t flags) {
    if (A == NULL || A->file_open == NULL) {
        return NULL;
    }
    return A->file_open(H, path, flags);
}

static int ReadFile(const char* path, char* buf, int cap) {
    if (buf == NULL || cap <= 0) {
        return -1;
    }
    buf[0] = '\0';
    void* f = Open(path, MOS_FILE_READ);
    if (f == NULL) {
        return -1;
    }
    int64_t size = (A->file_size != NULL) ? A->file_size(H, f) : 0;
    int want = cap - 1;
    if (size > 0 && size < (int64_t)want) {
        want = (int)size;
    }
    int got = 0;
    while (got < want && A->file_read != NULL) {
        int32_t n = A->file_read(H, f, buf + got, (uint32_t)(want - got));
        if (n <= 0) {
            break;
        }
        got += n;
    }
    A->file_close(H, f);
    buf[got] = '\0';
    return got;
}

static bool WriteParts(const char* path, const char* head, int head_len, const char* body, int body_len) {
    void* f = Open(CACHE_TMP, MOS_FILE_WRITE | MOS_FILE_CREATE | MOS_FILE_TRUNCATE);
    if (f == NULL) {
        return false;
    }
    bool ok = true;
    int at = 0;
    while (ok && at < head_len) {
        int32_t n = A->file_write(H, f, head + at, (uint32_t)(head_len - at));
        if (n <= 0) {
            ok = false;
            break;
        }
        at += n;
    }
    at = 0;
    while (ok && at < body_len) {
        int32_t n = A->file_write(H, f, body + at, (uint32_t)(body_len - at));
        if (n <= 0) {
            ok = false;
            break;
        }
        at += n;
    }
    A->file_close(H, f);
    if (!ok) {
        if (A->file_remove != NULL) {
            A->file_remove(H, CACHE_TMP);
        }
        return false;
    }
    if (A->file_rename == NULL || A->file_rename(H, CACHE_TMP, path) != MOS_OK) {
        /* Never leave the half-written temp behind when the move fails. */
        if (A->file_remove != NULL) {
            A->file_remove(H, CACHE_TMP);
        }
        return false;
    }
    return true;
}

static bool WriteFile(const char* path, const char* data, int len) {
    return WriteParts(path, data, len, NULL, 0);
}

static int Split(char* line, char* fields[], int max) {
    int n = 0;
    fields[n++] = line;
    for (char* p = line; *p != '\0'; ++p) {
        if (*p == '|') {
            *p = '\0';
            if (n < max) {
                fields[n++] = p + 1;
            }
        }
    }
    return n;
}

void wc_load(WikiCache* cache) {
    if (cache == NULL) {
        return;
    }
    memset(cache, 0, sizeof(*cache));
    if (ReadFile(CACHE_INDEX, g_iobuf, (int)sizeof(g_iobuf)) <= 0) {
        return;
    }
    const char* p = g_iobuf;
    while (*p != '\0') {
        const char* eol = p;
        while (*eol != '\0' && *eol != '\n') {
            ++eol;
        }
        int len = (int)(eol - p);
        if (len > 0 && len < 220) {
            char line[220];
            for (int i = 0; i < len; ++i) {
                line[i] = p[i];
            }
            line[len] = '\0';
            if (len > 2 && line[len - 1] == '\r') {
                line[len - 1] = '\0';
            }
            char* f[6];
            int nf = Split(line, f, 6);
            if (nf == 6 && (f[0][0] == 'a' || f[0][0] == 's')) {
                WikiCacheEntry* e = NULL;
                if (f[0][0] == 'a' && cache->art_count < WIKI_CACHE_ARTICLES) {
                    e = &cache->art[cache->art_count++];
                } else if (f[0][0] == 's' && cache->search_count < WIKI_CACHE_SEARCHES) {
                    e = &cache->searches[cache->search_count++];
                }
                if (e != NULL) {
                    wt_copy(e->lang, (int)sizeof(e->lang), f[1]);
                    wt_copy(e->file, (int)sizeof(e->file), f[2]);
                    e->seq = wt_parse_int(f[3], 0);
                    e->saved = (int32_t)wt_parse_i64(f[4], 0);
                    wt_copy(e->title, (int)sizeof(e->title), f[5]);
                    if (e->seq > cache->seq) {
                        cache->seq = e->seq;
                    }
                }
            }
        }
        p = (*eol != '\0') ? eol + 1 : eol;
    }
}

void wc_save(const WikiCache* cache) {
    if (cache == NULL) {
        return;
    }
    int n = 0;
    n = wt_append(g_iobuf, (int)sizeof(g_iobuf), n, "v1\n");
    for (int i = 0; i < cache->art_count; ++i) {
        const WikiCacheEntry* e = &cache->art[i];
        char title[WIKI_TITLE_MAX];
        wt_copy(title, (int)sizeof(title), e->title);
        wt_sanitize_line(title);
        n = wt_append(g_iobuf, (int)sizeof(g_iobuf), n, "a|");
        n = wt_append(g_iobuf, (int)sizeof(g_iobuf), n, e->lang);
        n = wt_append(g_iobuf, (int)sizeof(g_iobuf), n, "|");
        n = wt_append(g_iobuf, (int)sizeof(g_iobuf), n, e->file);
        n = wt_append(g_iobuf, (int)sizeof(g_iobuf), n, "|");
        n = wt_append_int(g_iobuf, (int)sizeof(g_iobuf), n, e->seq);
        n = wt_append(g_iobuf, (int)sizeof(g_iobuf), n, "|");
        n = wt_append_int(g_iobuf, (int)sizeof(g_iobuf), n, e->saved);
        n = wt_append(g_iobuf, (int)sizeof(g_iobuf), n, "|");
        n = wt_append(g_iobuf, (int)sizeof(g_iobuf), n, title);
        n = wt_append(g_iobuf, (int)sizeof(g_iobuf), n, "\n");
    }
    for (int i = 0; i < cache->search_count; ++i) {
        const WikiCacheEntry* e = &cache->searches[i];
        char query[WIKI_QUERY_MAX];
        wt_copy(query, (int)sizeof(query), e->title);
        wt_sanitize_line(query);
        n = wt_append(g_iobuf, (int)sizeof(g_iobuf), n, "s|");
        n = wt_append(g_iobuf, (int)sizeof(g_iobuf), n, e->lang);
        n = wt_append(g_iobuf, (int)sizeof(g_iobuf), n, "|");
        n = wt_append(g_iobuf, (int)sizeof(g_iobuf), n, e->file);
        n = wt_append(g_iobuf, (int)sizeof(g_iobuf), n, "|");
        n = wt_append_int(g_iobuf, (int)sizeof(g_iobuf), n, e->seq);
        n = wt_append(g_iobuf, (int)sizeof(g_iobuf), n, "|");
        n = wt_append_int(g_iobuf, (int)sizeof(g_iobuf), n, e->saved);
        n = wt_append(g_iobuf, (int)sizeof(g_iobuf), n, "|");
        n = wt_append(g_iobuf, (int)sizeof(g_iobuf), n, query);
        n = wt_append(g_iobuf, (int)sizeof(g_iobuf), n, "\n");
    }
    WriteFile(CACHE_INDEX, g_iobuf, n);
}

int wc_find_article(const WikiCache* cache, const char* lang, const char* title) {
    if (cache == NULL || title == NULL) {
        return -1;
    }
    for (int i = 0; i < cache->art_count; ++i) {
        if (wt_eq_ci(cache->art[i].lang, lang) && wt_eq_ci(cache->art[i].title, title)) {
            return i;
        }
    }
    return -1;
}

int wc_find_search(const WikiCache* cache, const char* lang, const char* query) {
    if (cache == NULL || query == NULL) {
        return -1;
    }
    for (int i = 0; i < cache->search_count; ++i) {
        if (wt_eq_ci(cache->searches[i].lang, lang) && wt_eq_ci(cache->searches[i].title, query)) {
            return i;
        }
    }
    return -1;
}

static void SlotFile(char* out, int cap, char kind, int slot) {
    int n = 0;
    n = wt_append(out, cap, n, CACHE_DIR "/");
    n = wt_append_char(out, cap, n, kind);
    n = wt_append_int(out, cap, n, slot + 1);
    (void)wt_append(out, cap, n, ".txt");
}

int wc_put_article(WikiCache* cache, const char* lang, const char* title, const char* desc, int32_t saved,
                   const char* text) {
    if (cache == NULL || title == NULL || text == NULL) {
        return -1;
    }
    int slot = wc_find_article(cache, lang, title);
    if (slot < 0) {
        if (cache->art_count < WIKI_CACHE_ARTICLES) {
            slot = cache->art_count++;
        } else {
            slot = 0;
            for (int i = 1; i < cache->art_count; ++i) {
                if (cache->art[i].seq < cache->art[slot].seq) {
                    slot = i;
                }
            }
            char old[32];
            SlotFile(old, (int)sizeof(old), 'a', slot);
            if (A != NULL && A->file_remove != NULL) {
                A->file_remove(H, old);
            }
        }
    }
    WikiCacheEntry* e = &cache->art[slot];
    wt_copy(e->lang, (int)sizeof(e->lang), lang != NULL ? lang : "en");
    wt_copy(e->title, (int)sizeof(e->title), title);
    SlotFile(e->file, (int)sizeof(e->file), 'a', slot);
    e->saved = saved;
    e->seq = ++cache->seq;

    char head[512];
    int n = 0;
    n = wt_append(head, (int)sizeof(head), n, "v1\nlang: ");
    n = wt_append(head, (int)sizeof(head), n, e->lang);
    n = wt_append(head, (int)sizeof(head), n, "\ntitle: ");
    {
        char t[WIKI_TITLE_MAX];
        wt_copy(t, (int)sizeof(t), e->title);
        wt_sanitize_line(t);
        n = wt_append(head, (int)sizeof(head), n, t);
    }
    n = wt_append(head, (int)sizeof(head), n, "\ndesc: ");
    {
        char d[WIKI_DESC_MAX];
        wt_copy(d, (int)sizeof(d), desc != NULL ? desc : "");
        wt_sanitize_line(d);
        n = wt_append(head, (int)sizeof(head), n, d);
    }
    n = wt_append(head, (int)sizeof(head), n, "\nsaved: ");
    n = wt_append_int(head, (int)sizeof(head), n, saved);
    n = wt_append(head, (int)sizeof(head), n, "\nbody:\n");

    if (!WriteParts(e->file, head, n, text, wt_len(text))) {
        return -1;
    }
    wc_save(cache);
    return slot;
}

/* Copies the value of "key: " on the line [p,eol). */
static void HeaderField(const char* p, const char* eol, const char* key, char* out, int cap) {
    int kl = wt_len(key);
    if (eol - p < kl) {
        return;
    }
    if (strncmp(p, key, (size_t)kl) != 0) {
        return;
    }
    int n = 0;
    for (const char* q = p + kl; q < eol && n < cap - 1; ++q) {
        out[n++] = *q;
    }
    out[n] = '\0';
}

int wc_get_article(const WikiCache* cache, const char* lang, const char* title, WikiArticle* out, char* text,
                   int text_cap) {
    int idx = wc_find_article(cache, lang, title);
    if (idx < 0 || out == NULL || text == NULL || text_cap <= 0) {
        return 0;
    }
    const WikiCacheEntry* e = &cache->art[idx];
    int got = ReadFile(e->file, text, text_cap);
    if (got <= 0) {
        return 0;
    }
    memset(out, 0, sizeof(*out));
    wt_copy(out->title, (int)sizeof(out->title), e->title);
    wt_copy(out->lang, (int)sizeof(out->lang), e->lang);
    out->saved = e->saved;

    int body_at = -1;
    const char* p = text;
    const char* end = text + got;
    while (p < end) {
        const char* eol = p;
        while (eol < end && *eol != '\n') {
            ++eol;
        }
        int len = (int)(eol - p);
        if (len == 5 && strncmp(p, "body:", 5) == 0) {
            body_at = (int)(eol + 1 - text);
            break;
        }
        if (len > 3) {
            HeaderField(p, eol, "lang: ", out->lang, (int)sizeof(out->lang));
            HeaderField(p, eol, "title: ", out->title, (int)sizeof(out->title));
            HeaderField(p, eol, "desc: ", out->desc, (int)sizeof(out->desc));
            if (len > 7) {
                char num[16];
                HeaderField(p, eol, "saved: ", num, (int)sizeof(num));
                if (num[0] != '\0') {
                    out->saved = (int32_t)wt_parse_i64(num, out->saved);
                }
            }
        }
        p = (eol < end) ? eol + 1 : eol;
    }
    if (body_at < 0 || body_at >= got) {
        text[0] = '\0';
        return 0;
    }
    int body_len = got - body_at;
    for (int i = 0; i < body_len; ++i) {
        text[i] = text[body_at + i];
    }
    text[body_len] = '\0';
    out->truncated = (body_len >= text_cap - 1);
    return 1;
}

void wc_put_search(WikiCache* cache, const WikiSearch* search, int32_t saved) {
    if (cache == NULL || search == NULL) {
        return;
    }
    int slot = wc_find_search(cache, search->lang, search->query);
    if (slot < 0) {
        if (cache->search_count < WIKI_CACHE_SEARCHES) {
            slot = cache->search_count++;
        } else {
            slot = 0;
            for (int i = 1; i < cache->search_count; ++i) {
                if (cache->searches[i].seq < cache->searches[slot].seq) {
                    slot = i;
                }
            }
            char old[32];
            SlotFile(old, (int)sizeof(old), 's', slot);
            if (A != NULL && A->file_remove != NULL) {
                A->file_remove(H, old);
            }
        }
    }
    WikiCacheEntry* e = &cache->searches[slot];
    wt_copy(e->lang, (int)sizeof(e->lang), search->lang);
    wt_copy(e->title, (int)sizeof(e->title), search->query);
    SlotFile(e->file, (int)sizeof(e->file), 's', slot);
    e->saved = saved;
    e->seq = ++cache->seq;

    int n = 0;
    n = wt_append(g_sbuf, (int)sizeof(g_sbuf), n, "v1\nlang: ");
    n = wt_append(g_sbuf, (int)sizeof(g_sbuf), n, e->lang);
    n = wt_append(g_sbuf, (int)sizeof(g_sbuf), n, "\nquery: ");
    {
        char q[WIKI_QUERY_MAX];
        wt_copy(q, (int)sizeof(q), search->query);
        wt_sanitize_line(q);
        n = wt_append(g_sbuf, (int)sizeof(g_sbuf), n, q);
    }
    n = wt_append(g_sbuf, (int)sizeof(g_sbuf), n, "\nresults:\n");
    for (int i = 0; i < search->count; ++i) {
        char t[WIKI_TITLE_MAX];
        char s[WIKI_SNIP_MAX];
        wt_copy(t, (int)sizeof(t), search->hits[i].title);
        wt_copy(s, (int)sizeof(s), search->hits[i].snippet);
        wt_sanitize_line(t);
        wt_sanitize_line(s);
        n = wt_append(g_sbuf, (int)sizeof(g_sbuf), n, t);
        n = wt_append_char(g_sbuf, (int)sizeof(g_sbuf), n, '\t');
        n = wt_append(g_sbuf, (int)sizeof(g_sbuf), n, s);
        n = wt_append_char(g_sbuf, (int)sizeof(g_sbuf), n, '\n');
    }
    WriteFile(e->file, g_sbuf, n);
    wc_save(cache);
}

int wc_get_search(const WikiCache* cache, const char* lang, const char* query, WikiSearch* out) {
    int idx = wc_find_search(cache, lang, query);
    if (idx < 0 || out == NULL) {
        return 0;
    }
    const WikiCacheEntry* e = &cache->searches[idx];
    if (ReadFile(e->file, g_sbuf, (int)sizeof(g_sbuf)) <= 0) {
        return 0;
    }
    memset(out, 0, sizeof(*out));
    wt_copy(out->lang, (int)sizeof(out->lang), e->lang);
    wt_copy(out->query, (int)sizeof(out->query), e->title);

    const char* p = g_sbuf;
    bool in_results = false;
    while (*p != '\0') {
        const char* eol = p;
        while (*eol != '\0' && *eol != '\n') {
            ++eol;
        }
        int len = (int)(eol - p);
        if (!in_results) {
            if (len == 8 && strncmp(p, "results:", 8) == 0) {
                in_results = true;
            } else if (len > 5) {
                HeaderField(p, eol, "lang: ", out->lang, (int)sizeof(out->lang));
                HeaderField(p, eol, "query: ", out->query, (int)sizeof(out->query));
            }
        } else if (len > 0 && out->count < WIKI_MAX_HITS) {
            const char* tab = p;
            while (tab < eol && *tab != '\t') {
                ++tab;
            }
            WikiHit* hit = &out->hits[out->count];
            int tn = (int)(tab - p);
            if (tn > (int)sizeof(hit->title) - 1) {
                tn = (int)sizeof(hit->title) - 1;
            }
            for (int i = 0; i < tn; ++i) {
                hit->title[i] = p[i];
            }
            hit->title[tn] = '\0';
            int sn = 0;
            for (const char* q = (tab < eol) ? tab + 1 : eol; q < eol && sn < (int)sizeof(hit->snippet) - 1; ++q) {
                hit->snippet[sn++] = *q;
            }
            hit->snippet[sn] = '\0';
            if (hit->title[0] != '\0') {
                ++out->count;
            }
        }
        p = (*eol != '\0') ? eol + 1 : eol;
    }
    return 1;
}
