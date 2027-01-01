#pragma once
/* App-scoped persistence: feeds, cached items, the day's queue, seen/kept
 * records, reading positions and cached article text.
 *
 * Files are tab-separated lines (types F/I/Q/S/K/P) so a damaged line costs one
 * record, not the store. Writes go to `.tmp` then rename, as the SDK asks. */
#include "rss_types.h"
#include "mos_api.h"

void rs_defaults(RssState* s);
bool rs_load(RssState* s, const struct mos_api* A, void* H);
void rs_save_feeds(RssState* s, const struct mos_api* A, void* H);
void rs_save_items(RssState* s, const struct mos_api* A, void* H);
void rs_save_queue(RssState* s, const struct mos_api* A, void* H);
void rs_save_seen(RssState* s, const struct mos_api* A, void* H);
void rs_save_kept(RssState* s, const struct mos_api* A, void* H);
void rs_save_pos(RssState* s, const struct mos_api* A, void* H);

int32_t rs_pos_get(RssState* s, const char* key);
void rs_pos_set(RssState* s, const char* key, int32_t off);

bool rs_article_exists(const struct mos_api* A, void* H, const char* key);
int rs_article_read(const struct mos_api* A, void* H, const char* key, char* out, int cap);
bool rs_article_write(const struct mos_api* A, void* H, const char* key, const char* text, int len);

int rs_setting_daily(const struct mos_api* A, void* H);
bool rs_setting_auto(const struct mos_api* A, void* H);
void rs_setting_store(const struct mos_api* A, void* H, int daily, bool auto_fetch);

extern const RssSuggestedFeed kRssSuggested[RSS_SUGGESTED_COUNT];
