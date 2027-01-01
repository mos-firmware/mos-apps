#pragma once
/* wiki_cache - the last N articles and searches in app storage.
 *
 * Plain text files under cache/, an index in cache/index.txt. Writes go to a
 * temp file and are renamed, so an interrupted save never truncates a good
 * copy. All paths are app-relative (ABI file_*), no "..", no absolute paths.
 * No storage means the cache quietly does nothing. */
#include "wiki_types.h"

void wc_init(const struct mos_api* api, void* host);
void wc_load(WikiCache* cache);
void wc_save(const WikiCache* cache);

int wc_find_article(const WikiCache* cache, const char* lang, const char* title);
int wc_find_search(const WikiCache* cache, const char* lang, const char* query);

/* Stores (or refreshes) the article. Returns the slot or -1 if it could not
 * be written. Evicts the oldest entry when full. */
int wc_put_article(WikiCache* cache, const char* lang, const char* title, const char* desc, int32_t saved,
                   const char* text);

/* 1 = loaded, 0 = missing/unreadable. */
int wc_get_article(const WikiCache* cache, const char* lang, const char* title, WikiArticle* out, char* text,
                   int text_cap);

void wc_put_search(WikiCache* cache, const WikiSearch* search, int32_t saved);
int wc_get_search(const WikiCache* cache, const char* lang, const char* query, WikiSearch* out);
