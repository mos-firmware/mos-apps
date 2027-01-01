/* wiki_net.c - see wiki_net.h. */
#include "wiki_net.h"

#include <string.h>

#include "wiki_json.h"
#include "wiki_text.h"

#define WIKI_HEADER_MAX 400

static char g_headers[WIKI_HEADER_MAX];

void wn_sink_init(WikiSink* sink, char* buf, int cap) {
    if (sink == NULL) {
        return;
    }
    sink->buf = buf;
    sink->cap = cap;
    sink->len = 0;
    sink->overflow = false;
    if (buf != NULL && cap > 0) {
        buf[0] = '\0';
    }
}

static void SinkChunk(void* ctx, const uint8_t* data, uint32_t len) {
    WikiSink* sink = (WikiSink*)ctx;
    if (sink == NULL || data == NULL || sink->buf == NULL) {
        return;
    }
    uint32_t room = (sink->len + 1 < sink->cap) ? (uint32_t)(sink->cap - 1 - sink->len) : 0u;
    uint32_t take = (len < room) ? len : room;
    for (uint32_t i = 0; i < take; ++i) {
        sink->buf[sink->len + (int)i] = (char)data[i];
    }
    sink->len += (int)take;
    sink->buf[sink->len] = '\0';
    if (take < len) {
        sink->overflow = true;
    }
}

static void BuildHeaders(void) {
    int n = 0;
    n = wt_append(g_headers, WIKI_HEADER_MAX, n, "User-Agent: " WIKI_UA "\n");
    n = wt_append(g_headers, WIKI_HEADER_MAX, n, "Accept: application/json\n");
    (void)wt_append(g_headers, WIKI_HEADER_MAX, n, "Accept-Encoding: identity\n");
}

void wn_build_search_url(char* out, int cap, const char* lang, const char* query) {
    int n = 0;
    n = wt_append(out, cap, n, "https://");
    n = wt_append(out, cap, n, (lang != NULL && lang[0] != '\0') ? lang : "en");
    n = wt_append(out, cap, n, ".wikipedia.org/w/api.php?action=query&list=search&srsearch=");
    {
        char enc[WIKI_QUERY_MAX * 3 + 8];
        wt_url_encode(query, enc, (int)sizeof(enc));
        n = wt_append(out, cap, n, enc);
    }
    (void)wt_append(out, cap, n, "&format=json&utf8=1&srlimit=10");
}

void wn_build_article_url(char* out, int cap, const char* lang, const char* title) {
    int n = 0;
    n = wt_append(out, cap, n, "https://");
    n = wt_append(out, cap, n, (lang != NULL && lang[0] != '\0') ? lang : "en");
    n = wt_append(out, cap, n, ".wikipedia.org/w/api.php?action=query&prop=extracts%7Clinks&explaintext=1&titles=");
    {
        char enc[WIKI_TITLE_MAX * 3 + 8];
        wt_url_encode(title, enc, (int)sizeof(enc));
        n = wt_append(out, cap, n, enc);
    }
    (void)wt_append(out, cap, n, "&format=json&redirects=1&pllimit=100&plnamespace=0");
}

void wn_build_random_url(char* out, int cap, const char* lang) {
    int n = 0;
    n = wt_append(out, cap, n, "https://");
    n = wt_append(out, cap, n, (lang != NULL && lang[0] != '\0') ? lang : "en");
    (void)wt_append(out, cap, n,
                    ".wikipedia.org/w/api.php?action=query&generator=random&grnnamespace=0"
                    "&grnfilterredir=nonredirects&grnlimit=1"
                    "&prop=extracts%7Clinks&exintro=1&explaintext=1&exlimit=1&pllimit=20&plnamespace=0"
                    "&format=json&utf8=1");
}

void wn_build_summary_url(char* out, int cap, const char* lang, const char* title) {
    int n = 0;
    n = wt_append(out, cap, n, "https://");
    n = wt_append(out, cap, n, (lang != NULL && lang[0] != '\0') ? lang : "en");
    n = wt_append(out, cap, n, ".wikipedia.org/api/rest_v1/page/summary/");
    {
        char enc[WIKI_TITLE_MAX * 3 + 8];
        wt_url_encode(title, enc, (int)sizeof(enc));
        n = wt_append(out, cap, n, enc);
    }
}

int wn_request(const struct mos_api* api, void* host, const char* url, WikiSink* sink) {
    if (api == NULL || url == NULL || sink == NULL) {
        return MOS_ERR_INVALID;
    }
    wn_sink_init(sink, sink->buf, sink->cap);
    if ((api->caps & MOS_CAP_NET) == 0) {
        return MOS_ERR_UNSUPPORTED;
    }
    BuildHeaders();
    int rc;
    if (MOS_HAS_FIELD(api, http_request_ex) && api->http_request_ex != NULL) {
        int32_t status = 0;
        int32_t transport = api->http_request_ex(host, "GET", url, g_headers, NULL, 0, WIKI_TIMEOUT_MS,
                                                 &status, SinkChunk, sink);
        if (transport < 0) {
            rc = transport;
        } else if (status >= 100) {
            rc = status;
        } else {
            rc = (sink->len > 0) ? 200 : MOS_ERR_IO;
        }
    } else if (api->http_request != NULL) {
        rc = api->http_request(host, "GET", url, g_headers, NULL, 0, SinkChunk, sink);
        if (rc == 0) {
            rc = 200; /* host did not report a status */
        }
    } else {
        rc = MOS_ERR_UNSUPPORTED;
    }
    g_headers[0] = '\0'; /* it held the UA, not a secret, but keep it tidy */
    return rc;
}

/* ------------------------------------------------------------------ parsing */

static void ReadStr(const char* obj, const char* key, char* out, int cap) {
    out[0] = '\0';
    const char* v = wj_member(obj, key);
    if (v != NULL && *v == '"') {
        wj_string(v, out, cap);
    }
}

int wn_parse_search(const char* json, WikiSearch* out) {
    if (json == NULL || out == NULL) {
        return 0;
    }
    out->count = 0;
    out->query[0] = '\0';
    out->lang[0] = '\0';
    const char* query = wj_member(json, "query");
    if (query == NULL) {
        return 0;
    }
    const char* arr = wj_member(query, "search");
    if (arr == NULL) {
        return 0;
    }
    const char* p = wj_array_start(arr);
    while (p != NULL && *p == '{' && out->count < WIKI_MAX_HITS) {
        WikiHit* hit = &out->hits[out->count];
        ReadStr(p, "title", hit->title, (int)sizeof(hit->title));
        char raw[WIKI_SNIP_MAX * 2];
        ReadStr(p, "snippet", raw, (int)sizeof(raw));
        if (hit->title[0] != '\0') {
            wt_html_strip(raw, hit->snippet, (int)sizeof(hit->snippet));
            ++out->count;
        }
        p = wj_array_next(p);
    }
    return 1;
}

int wn_parse_article(const char* json, WikiArticle* article, char* text, int text_cap) {
    if (json == NULL || article == NULL || text == NULL || text_cap <= 0) {
        return 2;
    }
    text[0] = '\0';
    article->truncated = false;
    const char* query = wj_member(json, "query");
    if (query == NULL) {
        return 2;
    }
    const char* pages = wj_member(query, "pages");
    if (pages == NULL) {
        return 2;
    }
    const char* page = wj_first_value(pages);
    if (page == NULL || *page != '{') {
        return 2;
    }
    if (wj_member(page, "missing") != NULL || wj_member(page, "invalidreason") != NULL) {
        return 1;
    }
    ReadStr(page, "title", article->title, (int)sizeof(article->title));
    const char* extract = wj_member(page, "extract");
    if (extract == NULL || *extract != '"') {
        return 3;
    }
    if (!wj_string(extract, text, text_cap)) {
        return 2;
    }
    int n = wt_plain_inplace(text);
    if (n >= text_cap - 1) {
        article->truncated = true;
    }
    return (text[0] == '\0') ? 3 : 0;
}

static void ParsePageLinks(const char* page, WikiLinkTitles* out) {
    if (page == NULL || out == NULL) {
        return;
    }
    const char* arr = wj_member(page, "links");
    if (arr == NULL) {
        return;
    }
    const char* p = wj_array_start(arr);
    while (p != NULL && *p == '{' && out->count < WIKI_MAX_LINK_TITLES) {
        const char* tv = wj_member(p, "title");
        if (tv != NULL && *tv == '"') {
            char t[WIKI_LINK_TITLE_MAX];
            if (wj_string(tv, t, (int)sizeof(t)) && t[0] != '\0') {
                wt_copy(out->title[out->count], (int)sizeof(out->title[0]), t);
                ++out->count;
            }
        }
        p = wj_array_next(p);
    }
}

int wn_parse_links(const char* json, WikiLinkTitles* out) {
    if (out == NULL) {
        return 0;
    }
    out->count = 0;
    if (json == NULL) {
        return 0;
    }
    const char* query = wj_member(json, "query");
    if (query == NULL) {
        return 0;
    }
    const char* pages = wj_member(query, "pages");
    if (pages == NULL) {
        return 0;
    }
    const char* page = wj_first_value(pages);
    if (page == NULL || *page != '{') {
        return 0;
    }
    ParsePageLinks(page, out);
    return out->count;
}

int wn_parse_random(const char* json, char* title, int title_cap, char* extract, int extract_cap,
                    WikiLinkTitles* links) {
    if (title != NULL && title_cap > 0) {
        title[0] = '\0';
    }
    if (extract != NULL && extract_cap > 0) {
        extract[0] = '\0';
    }
    if (links != NULL) {
        links->count = 0;
    }
    if (json == NULL || title == NULL || title_cap <= 0) {
        return 0;
    }
    const char* query = wj_member(json, "query");
    if (query == NULL) {
        return 0;
    }
    const char* pages = wj_member(query, "pages");
    if (pages == NULL) {
        return 0;
    }
    const char* page = wj_first_value(pages);
    if (page == NULL || *page != '{') {
        return 0;
    }
    ReadStr(page, "title", title, title_cap);
    if (title[0] == '\0') {
        return 0;
    }
    if (extract != NULL && extract_cap > 0) {
        const char* ex = wj_member(page, "extract");
        if (ex != NULL && *ex == '"') {
            if (wj_string(ex, extract, extract_cap)) {
                (void)wt_plain_inplace(extract);
            }
        }
    }
    ParsePageLinks(page, links);
    return 1;
}

int wn_parse_summary(const char* json, WikiArticle* article) {
    if (json == NULL || article == NULL) {
        return 0;
    }
    int found = 0;
    const char* title = wj_member(json, "title");
    if (title != NULL && *title == '"') {
        char t[WIKI_TITLE_MAX];
        if (wj_string(title, t, (int)sizeof(t)) && t[0] != '\0') {
            wt_copy(article->title, (int)sizeof(article->title), t);
            found = 1;
        }
    }
    const char* desc = wj_member(json, "description");
    if (desc != NULL && *desc == '"') {
        char d[WIKI_DESC_MAX];
        if (wj_string(desc, d, (int)sizeof(d)) && d[0] != '\0') {
            wt_copy(article->desc, (int)sizeof(article->desc), d);
            found = 1;
        }
    }
    article->has_image = (wj_member(json, "thumbnail") != NULL);
    return found;
}

void wn_status_text(int rc, bool overflow, char* out, int cap) {
    if (out == NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    int n = 0;
    if (rc >= 200 && rc < 300) {
        n = wt_append(out, cap, n, "OK");
    } else if (rc > 0) {
        if (rc == 404) {
            n = wt_append(out, cap, n, "Not found (HTTP 404).");
        } else if (rc == 429) {
            n = wt_append(out, cap, n, "Wikipedia rate limit (HTTP 429).");
        } else if (rc == 403) {
            n = wt_append(out, cap, n, "Wikipedia refused the request (HTTP 403).");
        } else if (rc == 400) {
            n = wt_append(out, cap, n, "Wikipedia rejected the title (HTTP 400).");
        } else if (rc == 408) {
            n = wt_append(out, cap, n, "Request timed out (HTTP 408).");
        } else if (rc >= 500) {
            n = wt_append(out, cap, n, "Wikipedia server error (HTTP ");
            n = wt_append_int(out, cap, n, rc);
            n = wt_append(out, cap, n, ").");
        } else {
            n = wt_append(out, cap, n, "Request failed (HTTP ");
            n = wt_append_int(out, cap, n, rc);
            n = wt_append(out, cap, n, ").");
        }
    } else {
        switch (rc) {
            case MOS_ERR_TIMEOUT: n = wt_append(out, cap, n, "Timed out."); break;
            case MOS_ERR_UNSUPPORTED: n = wt_append(out, cap, n, "This build has no network."); break;
            case MOS_ERR_DENIED: n = wt_append(out, cap, n, "Network permission denied."); break;
            case MOS_ERR_NOMEM: n = wt_append(out, cap, n, "Out of memory."); break;
            case MOS_ERR_BUSY: n = wt_append(out, cap, n, "Host busy."); break;
            case MOS_ERR_INVALID: n = wt_append(out, cap, n, "Invalid request."); break;
            case MOS_ERR_IO: n = wt_append(out, cap, n, "No network (offline)."); break;
            default: n = wt_append(out, cap, n, "No response."); break;
        }
    }
    if (overflow) {
        (void)wt_append(out, cap, n, " Response truncated.");
    }
}

/* -------------------------------------------------------------- rate limit */

#define WIKI_RATE_PER_SECOND 3
#define WIKI_RATE_BACKOFF_START 30
#define WIKI_RATE_BACKOFF_MAX 300

void wr_init(WikiRate* rate) {
    if (rate == NULL) {
        return;
    }
    rate->last_s = 0;
    rate->count = 0;
    rate->block_until_s = 0;
    rate->backoff_s = 0;
}

bool wr_allow(WikiRate* rate, int32_t now_s, int requests, int32_t* wait_s) {
    if (wait_s != NULL) {
        *wait_s = 0;
    }
    if (rate == NULL || now_s <= 0) {
        return true; /* no clock: do not invent a fake limit */
    }
    if (rate->block_until_s > now_s) {
        if (wait_s != NULL) {
            *wait_s = rate->block_until_s - now_s;
        }
        return false;
    }
    if (requests <= 0) {
        requests = 1;
    }
    if (rate->last_s != now_s) {
        rate->last_s = now_s;
        rate->count = 0;
    }
    if (rate->count + requests > WIKI_RATE_PER_SECOND) {
        if (wait_s != NULL) {
            *wait_s = 1;
        }
        return false;
    }
    rate->count += requests;
    return true;
}

void wr_note(WikiRate* rate, int rc, int32_t now_s) {
    if (rate == NULL) {
        return;
    }
    if (rc >= 200 && rc < 300) {
        rate->backoff_s = 0;
        rate->block_until_s = 0;
        return;
    }
    if (rc != 429 || now_s <= 0) {
        return;
    }
    int32_t next = (rate->backoff_s > 0) ? rate->backoff_s * 2 : WIKI_RATE_BACKOFF_START;
    if (next > WIKI_RATE_BACKOFF_MAX) {
        next = WIKI_RATE_BACKOFF_MAX;
    }
    rate->backoff_s = next;
    rate->block_until_s = now_s + next;
}
