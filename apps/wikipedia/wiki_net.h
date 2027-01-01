#pragma once
/* wiki_net - Wikipedia endpoints, the request wrapper and reply parsing.
 *
 * No auth. A descriptive User-Agent is sent (Wikimedia policy) plus
 * "Accept-Encoding: identity" so the payload is JSON, not gzip.
 * Anonymous reads are rate-limited (~200 req/min per IP); the app counts
 * requests per wall-clock second and backs off on HTTP 429. */
#include "wiki_links.h"
#include "wiki_types.h"

void wn_sink_init(WikiSink* sink, char* buf, int cap);

void wn_build_search_url(char* out, int cap, const char* lang, const char* query);
void wn_build_article_url(char* out, int cap, const char* lang, const char* title);
void wn_build_summary_url(char* out, int cap, const char* lang, const char* title);
void wn_build_random_url(char* out, int cap, const char* lang);

/* One GET. Returns an HTTP status (>= 100) or a negative MOS_ERR_* code.
 * Uses http_request_ex when the host has it (status + timeout). */
int wn_request(const struct mos_api* api, void* host, const char* url, WikiSink* sink);

/* 1 = parsed (count may be 0), 0 = not the shape we expect. */
int wn_parse_search(const char* json, WikiSearch* out);

/* 0 = ok, 1 = page missing, 2 = malformed, 3 = no extract text. */
int wn_parse_article(const char* json, WikiArticle* article, char* text, int text_cap);

/* REST summary: fills title/description/has_image when present. 1 = any field. */
int wn_parse_summary(const char* json, WikiArticle* article);

/* Linked titles from a query page ("links": [{"ns":0,"title":...}]). Returns
 * the number of titles found (0 when the page has no links). */
int wn_parse_links(const char* json, WikiLinkTitles* out);

/* Random intro page (generator=random): title, plain-text intro and links.
 * Returns 1 when a page with a title was parsed, 0 otherwise. */
int wn_parse_random(const char* json, char* title, int title_cap, char* extract, int extract_cap,
                    WikiLinkTitles* links);

/* Human reason for a status / MOS_ERR_* code, e.g. "Wikipedia rate limit (HTTP 429).".
 * Appends " (response truncated)" when overflow. */
void wn_status_text(int rc, bool overflow, char* out, int cap);

/* Rate limiter. now_s <= 0 means "no clock": always allow, never cool down. */
void wr_init(WikiRate* rate);
bool wr_allow(WikiRate* rate, int32_t now_s, int requests, int32_t* wait_s);
void wr_note(WikiRate* rate, int rc, int32_t now_s);
