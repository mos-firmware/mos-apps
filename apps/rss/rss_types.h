#pragma once
/*
 * RSS Digest for Mos - shared types and limits.
 *
 * The app is freestanding C: no libc beyond mos/sdk/abi_symbols.txt, no malloc.
 * Every buffer is static and sized here. The digest is finite on purpose: at
 * most RSS_MAX_QUEUE items per day, newest first, and no way to ask for more.
 */
#include <stdbool.h>
#include <stdint.h>

#define RSS_VERSION "0.2.0"

#define RSS_MAX_FEEDS 12
#define RSS_MAX_ITEMS 192
#define RSS_MAX_QUEUE 20
#define RSS_MAX_SEEN 400
#define RSS_MAX_KEPT 100
#define RSS_MAX_POS 40

#define RSS_URL_MAX 400
#define RSS_TITLE_MAX 200
#define RSS_FEED_NAME_MAX 100
#define RSS_SUMMARY_MAX 360
#define RSS_ERROR_MAX 120
#define RSS_KEY_MAX 20
#define RSS_DATE_MAX 48
#define RSS_ITEMS_PER_FETCH 40

/* Article text comes from the page HTML, stripped to paragraphs. The receive
 * buffer is deliberately larger than the text: pages carry a lot of markup. */
#define RSS_TEXT_MAX 65536
#define RSS_RX_MAX 131072
#define RSS_LINES_MAX 4000
#define RSS_MIN_ARTICLE 160

#define RSS_DAILY_DEFAULT 10
#define RSS_UA "Mos/0.1 RSS (https://github.com/mos-firmware/mos-apps)"
#define RSS_TIMEOUT_MS 15000u

/* One cached feed item, also the unit a feed parse produces. */
typedef struct {
    char key[RSS_KEY_MAX];
    char feed[RSS_FEED_NAME_MAX];
    char title[RSS_TITLE_MAX];
    char link[RSS_URL_MAX];
    char summary[RSS_SUMMARY_MAX];
    int32_t pub;      /* epoch seconds, 0 = the feed gave no usable date */
    int32_t fetched;  /* epoch seconds when this copy was fetched */
} RssItem;

typedef struct {
    char url[RSS_URL_MAX];
    char title[RSS_FEED_NAME_MAX];
    int32_t last_fetch;
    bool ok;
    char error[RSS_ERROR_MAX];
    int32_t items;    /* item count from the last successful parse */
} RssFeed;

/* The day's digest. The queue owns its own copy of the item text so it stays
 * readable after the cache evicts the feed item (or the feed is removed). */
typedef struct {
    char key[RSS_KEY_MAX];
    char feed[RSS_FEED_NAME_MAX];
    char title[RSS_TITLE_MAX];
    char link[RSS_URL_MAX];
    char summary[RSS_SUMMARY_MAX];
    int32_t pub;
} RssQueueItem;

enum {
    RSS_SEEN_DONE = 1,
    RSS_SEEN_KEPT = 2,
    RSS_SEEN_SKIPPED = 3,
};

typedef struct {
    char key[RSS_KEY_MAX];
    int32_t day;      /* digest day the action happened on */
    uint8_t state;    /* RSS_SEEN_* */
} RssSeen;

typedef struct {
    char key[RSS_KEY_MAX];
    char feed[RSS_FEED_NAME_MAX];
    char title[RSS_TITLE_MAX];
    char link[RSS_URL_MAX];
    int32_t pub;
    int32_t saved;    /* epoch seconds when kept */
} RssKept;

typedef struct {
    char key[RSS_KEY_MAX];
    int32_t off;      /* byte offset in the article text */
} RssPos;

typedef struct {
    RssFeed feeds[RSS_MAX_FEEDS];
    int feed_count;

    RssItem items[RSS_MAX_ITEMS];
    int item_count;

    RssQueueItem queue[RSS_MAX_QUEUE];
    int queue_count;
    int32_t queue_day;   /* day the queue was filled, -1 = none yet */

    RssSeen seen[RSS_MAX_SEEN];
    int seen_count;

    RssKept kept[RSS_MAX_KEPT];
    int kept_count;

    RssPos pos[RSS_MAX_POS];
    int pos_count;

    int32_t last_fetch;  /* newest successful feed fetch */
    int daily;           /* 5 / 10 / 15 / 20 */
    bool auto_fetch;     /* try once on the first open of a day */
    int32_t now;         /* epoch seconds captured at load */
} RssState;

/* A feed the app offers but never adds by itself. */
typedef struct {
    const char* name;
    const char* url;
} RssSuggestedFeed;

#define RSS_SUGGESTED_COUNT 5
extern const RssSuggestedFeed kRssSuggested[RSS_SUGGESTED_COUNT];
