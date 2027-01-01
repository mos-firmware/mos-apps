#include "timer_core.h"

static void Put(char* out, size_t cap, int32_t* at, char c) {
    if (*at < (int32_t)cap - 1) {
        out[*at] = c;
        ++(*at);
        out[*at] = '\0';
    }
}

static void Put2(char* out, size_t cap, int32_t* at, int64_t value) {
    Put(out, cap, at, (char)('0' + (int32_t)(value / 10) % 10));
    Put(out, cap, at, (char)('0' + (int32_t)value % 10));
}

int32_t timer_format(int64_t seconds, char* out, size_t cap) {
    if (out == NULL || cap == 0) {
        return 0;
    }
    out[0] = '\0';
    if (seconds < 0) {
        seconds = 0;
    }
    int64_t hours = seconds / 3600;
    int64_t minutes = (seconds % 3600) / 60;
    int64_t secs = seconds % 60;
    int32_t at = 0;
    if (hours > 0) {
        /* Hours are printed without padding: 1:02:03, 12:00:00. */
        char digits[8];
        int32_t n = 0;
        int64_t h = hours;
        do {
            digits[n++] = (char)('0' + h % 10);
            h /= 10;
        } while (h > 0 && n < (int32_t)sizeof(digits));
        while (n > 0) {
            Put(out, cap, &at, digits[--n]);
        }
        Put(out, cap, &at, ':');
    }
    Put2(out, cap, &at, minutes);
    Put(out, cap, &at, ':');
    Put2(out, cap, &at, secs);
    return at;
}

int64_t timer_countdown_remaining(int64_t total, int64_t elapsed) {
    if (total <= 0) {
        return 0;
    }
    if (elapsed < 0) {
        elapsed = 0;
    }
    int64_t remaining = total - elapsed;
    return remaining > 0 ? remaining : 0;
}

int64_t timer_clamp(int64_t value, int64_t low, int64_t high) {
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

int32_t timer_progress_blocks(int32_t blocks, bool countdown, int64_t seconds, int64_t total) {
    if (blocks <= 0) {
        return 0;
    }
    if (countdown) {
        if (total <= 0 || seconds <= 0) {
            return 0;
        }
        if (seconds > total) {
            seconds = total;
        }
        int64_t lit = (seconds * blocks + total - 1) / total;
        return (int32_t)timer_clamp(lit, 0, blocks);
    }
    if (seconds < 0) {
        seconds = 0;
    }
    int64_t sweep = seconds % 60;
    if (sweep == 0) {
        return 0;
    }
    int64_t lit = (sweep * blocks + 59) / 60;
    return (int32_t)timer_clamp(lit, 0, blocks);
}
