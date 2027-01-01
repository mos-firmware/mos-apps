/* timer_core — duration formatting and countdown math for the timer app. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TIMER_MAX_SECONDS (99LL * 3600LL + 59LL * 60LL + 59LL)

/* "00:00" under an hour, "1:02:03" above. Negative input clamps to zero. */
int32_t timer_format(int64_t seconds, char* out, size_t cap);

/* Rounds up a partial second so a countdown never shows 00:00 too early. */
int64_t timer_countdown_remaining(int64_t total, int64_t elapsed);

int64_t timer_clamp(int64_t value, int64_t low, int64_t high);

/* Number of lit blocks on a segmented 1-bit rail. For a countdown `seconds`
 * is the remaining time against `total`; for a stopwatch it is elapsed time
 * and the rail sweeps the current 60-second minute. */
int32_t timer_progress_blocks(int32_t blocks, bool countdown, int64_t seconds, int64_t total);
