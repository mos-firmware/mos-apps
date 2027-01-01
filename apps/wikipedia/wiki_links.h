#pragma once
/* wiki_links - in-article link spans and title matching.
 *
 * A link is a byte range [start, start+len) in the article text plus a target
 * title. Offline packs v2 carry spans + target ids; online replies carry a
 * list of linked titles that wl_match_titles() finds in the plain text. */
#include <stdbool.h>
#include <stdint.h>

#include "wiki_types.h"

typedef struct {
    int32_t start;
    int32_t len;
    uint16_t title_off;
    uint16_t title_len;
} WikiLinkSpan;

typedef struct {
    char pool[WIKI_LINK_POOL];
    int pool_len;
    WikiLinkSpan spans[WIKI_MAX_LINKS];
    int count;
} WikiLinkSet;

typedef struct {
    char title[WIKI_MAX_LINK_TITLES][WIKI_LINK_TITLE_MAX];
    int count;
} WikiLinkTitles;

void wl_reset(WikiLinkSet* set);

/* Append a link; the title is copied into the pool. Returns its index or -1
 * when the set is full. */
int wl_add(WikiLinkSet* set, int32_t start, int32_t len, const char* title);

const char* wl_title(const WikiLinkSet* set, const WikiLinkSpan* span);

/* Find links in `text[0..len)` for any of `titles[0..n)`. Only first
 * occurrences are linked, ASCII case-insensitively, on word boundaries and up
 * to 5 words / 60 bytes per phrase. `exclude` (may be NULL) is skipped (the
 * article's own title). Returns the number of spans added. */
int wl_match_titles(WikiLinkSet* set, const char* text, int len, const char* const* titles,
                    int n, const char* exclude);

/* Case-insensitive ASCII title compare (used by pack matching helpers). */
int wl_ci_cmp(const char* a, const char* b);
