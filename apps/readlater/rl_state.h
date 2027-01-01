/*
 * Read later — per-article reading position.
 *
 * One small text file, `state/positions.txt`, one line per article:
 *
 *   article.txt<TAB>byte-offset
 *
 * A page turn writes it (a few hundred bytes at most); opening an article
 * reads it. Marking an article done or deleting it removes its line, so the
 * file cannot grow past the inbox over time. Stored as bytes, not page
 * numbers, so a change in font size or screen does not scramble positions.
 */
#pragma once

#include <stdint.h>

#include "mos_api.h"

#define RL_POS_PATH "state/positions.txt"

/* 0 when the article has no saved position. */
int32_t rl_pos_get(const struct mos_api* api, void* host, const char* name);

/* Writes (or replaces) the entry. Returns MOS_OK or a negative error. */
int32_t rl_pos_set(const struct mos_api* api, void* host, const char* name, int32_t offset);

/* Drops the entry; missing is success. */
int32_t rl_pos_remove(const struct mos_api* api, void* host, const char* name);
