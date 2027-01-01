#pragma once
/* wiki_text - freestanding string, URL, HTML and date helpers. */
#include <stdbool.h>
#include <stdint.h>

int wt_len(const char* s);
void wt_copy(char* dst, int cap, const char* src);
int wt_append(char* dst, int cap, int n, const char* src);
int wt_append_char(char* dst, int cap, int n, char c);
int wt_append_int(char* dst, int cap, int n, long long value);
int wt_append_hex8(char* dst, int cap, int n, uint32_t value);
bool wt_eq(const char* a, const char* b);
bool wt_eq_ci(const char* a, const char* b);
bool wt_prefix(const char* s, const char* prefix);
bool wt_contains(const char* s, const char* needle);
bool wt_contains_ci(const char* s, const char* needle);
void wt_trim(char* s);
void wt_itoa(long long value, char* out);
int wt_parse_int(const char* s, int fallback);
long long wt_parse_i64(const char* s, long long fallback);

/* Search snippet: strip tags, decode entities, collapse whitespace. */
int wt_html_strip(const char* in, char* out, int cap);

/* Article extract: decode entities, normalise CRLF/tabs, cap blank runs,
 * keep paragraph newlines. */
int wt_plain_text(const char* in, char* out, int cap);

/* Same normalisation, in place (no second 128 KB buffer on the stack). */
int wt_plain_inplace(char* s);

/* Percent-encode for a query value or a REST path segment. */
int wt_url_encode(const char* in, char* out, int cap);

/* "2026-12-14" from epoch seconds; "unknown" when epoch <= 0. */
void wt_date(int32_t epoch, char* out, int cap);

/* FNV-1a, for settings keys derived from a title. */
uint32_t wt_hash32(const char* s);

/* Replace '|', tabs, CR/LF and control bytes with spaces (cache/index lines). */
void wt_sanitize_line(char* s);
