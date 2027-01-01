#pragma once
/*
 * Shared types and limits for the Wikipedia app.
 *
 * Everything here is freestanding C: no libc beyond the symbols in
 * mos/sdk/abi_symbols.txt, integer math only. Large buffers live in app.c (the
 * article text and the HTTP receive buffer) and are handed to the modules.
 */
#include <stdbool.h>
#include <stdint.h>

#include "mos_api.h"

#define WIKI_VERSION "0.4.1"

#define WIKI_MAX_HITS 10
#define WIKI_MAX_PAGES 512
#define WIKI_MAX_LINES 64
#define WIKI_MAX_WIDGETS 96

/* In-article links and home suggestions. */
#define WIKI_MAX_LINKS 48
#define WIKI_LINK_POOL 2048
#define WIKI_MAX_LINK_TITLES 64
#define WIKI_LINK_TITLE_MAX 128
#define WIKI_SUGGEST_LINKS 10
#define WIKI_HISTORY_MAX 16

/* Article plain text and the HTTP body that produced it. */
#define WIKI_TEXT_MAX 131072
#define WIKI_RX_MAX 131072

#define WIKI_URL_MAX 1200
#define WIKI_TITLE_MAX 256
#define WIKI_DESC_MAX 200
#define WIKI_SNIP_MAX 200
#define WIKI_QUERY_MAX 120
#define WIKI_LANG_MAX 8

#define WIKI_CACHE_ARTICLES 8
#define WIKI_CACHE_SEARCHES 4

/* Wikimedia asks for a descriptive User-Agent and rate-limits anonymous reads
 * (~200 req/min per IP). The contact must stay actionable; this is the product
 * repository. */
#define WIKI_UA "Mos/0.1 (https://github.com/mos-firmware/mos-apps)"
#define WIKI_TIMEOUT_MS 15000u

typedef struct {
    const char* code; /* "en" */
    const char* name; /* "English" */
} WikiLang;

#define WIKI_LANG_COUNT 7
extern const WikiLang kWikiLangs[WIKI_LANG_COUNT];

typedef struct {
    char title[WIKI_TITLE_MAX];
    char snippet[WIKI_SNIP_MAX];
} WikiHit;

typedef struct {
    WikiHit hits[WIKI_MAX_HITS];
    int count;
    char query[WIKI_QUERY_MAX];
    char lang[WIKI_LANG_MAX];
} WikiSearch;

typedef struct {
    char title[WIKI_TITLE_MAX];
    char desc[WIKI_DESC_MAX];
    char lang[WIKI_LANG_MAX];
    int32_t saved;      /* epoch seconds of the cached copy, 0 = live */
    bool has_image;     /* REST summary carried a thumbnail (not decoded) */
    bool truncated;     /* text hit WIKI_TEXT_MAX */
} WikiArticle;

typedef struct {
    char lang[WIKI_LANG_MAX];
    char title[WIKI_TITLE_MAX]; /* the query, for search entries */
    char file[16];
    int32_t saved;
    int32_t seq;
} WikiCacheEntry;

typedef struct {
    WikiCacheEntry art[WIKI_CACHE_ARTICLES];
    int art_count;
    WikiCacheEntry searches[WIKI_CACHE_SEARCHES];
    int search_count;
    int32_t seq;
} WikiCache;

typedef struct {
    char* buf;
    int cap;
    int len;
    bool overflow;
} WikiSink;

/* Requests-per-second bucket plus the 429 backoff. Counted per request, not
 * per tap: an article open is two requests (summary + extract). */
typedef struct {
    int32_t last_s;       /* wall-clock second of the current bucket */
    int32_t count;        /* requests allowed so far in that second */
    int32_t block_until_s;/* 0 = not rate-limited */
    int32_t backoff_s;    /* current 429 backoff, 0 = none */
} WikiRate;
