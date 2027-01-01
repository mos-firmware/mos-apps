#pragma once
/* App-scoped storage: lookup history and the per-word response cache.
 *
 * Paths are relative to the app's data directory (ABI storage rules):
 *   history.txt              one normalized word per line, newest first
 *   cache/<word>.json        the raw successful API response
 *   cache/index.txt          up to DICT_CACHE_MAX words, newest first
 *
 * Every call is a no-op when MOS_CAP_STORAGE / file_open is unavailable, so the
 * app still works on a host without storage (the stock harness). */
#include "dict_types.h"
#include "mos_api.h"

void dict_store_init(const struct mos_api* api, void* host);

void dict_history_load(dict_history_t* history);
void dict_history_save(const dict_history_t* history);
void dict_history_add(dict_history_t* history, const char* word);
void dict_history_clear(dict_history_t* history);

/* Returns the cached JSON length (>0) or a negative code. */
int dict_cache_load(const char* word, char* buf, int cap);

/* Stores a successful response and keeps the cache index bounded. */
bool dict_cache_save(const char* word, const char* body, int len);
