#pragma once
/* Tolerant RSS 2.0 / Atom 1.0 parser. No DOM, no allocations. */
#include "rss_types.h"

typedef struct {
    char title[RSS_FEED_NAME_MAX];
} RssFeedMeta;

/* Parse a feed document. Fills meta->title from the channel/feed <title>.
 * Returns the number of items written to out (0 on a document with no items).
 * Titles, summaries and links are already stripped/decoded for display. */
int rss_xml_parse(const char* xml, int len, RssFeedMeta* meta, RssItem* out, int max_items);

/* RFC 822 (RSS) or ISO 8601 (Atom) -> epoch seconds, 0 when unparseable. */
int32_t rss_parse_date(const char* s);
