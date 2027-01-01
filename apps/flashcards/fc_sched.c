#include "fc_sched.h"

#include <stddef.h>

static int32_t Clamp(int32_t value, int32_t lo, int32_t hi) {
    if (value < lo) {
        return lo;
    }
    if (value > hi) {
        return hi;
    }
    return value;
}

void fc_new_card(FcCard* card, int32_t today) {
    if (card == NULL) {
        return;
    }
    card->created_day = today;
    card->due_day = today;
    card->interval_days = 0;
    card->ease = FC_EASE_DEFAULT;
    card->reps = 0;
    card->lapses = 0;
}

void fc_grade(FcCard* card, FcGrade grade, int32_t today) {
    int32_t iv;
    int32_t ef;
    if (card == NULL) {
        return;
    }
    iv = card->interval_days;
    ef = card->ease;
    if (ef < FC_EASE_MIN || ef > FC_EASE_MAX) {
        ef = FC_EASE_DEFAULT;
    }

    switch (grade) {
        case FC_AGAIN:
            /* Back in today's queue; ease drops, the lapse is counted. */
            card->lapses += 1;
            card->reps = 0;
            iv = 0;
            ef = Clamp(ef - 20, FC_EASE_MIN, FC_EASE_MAX);
            card->due_day = today;
            break;

        case FC_HARD:
            /* A pass, but the interval grows slowly and ease drifts down. */
            iv = iv < 1 ? 1 : (iv * 12 + 5) / 10; /* x1.2, rounded */
            ef = Clamp(ef - 15, FC_EASE_MIN, FC_EASE_MAX);
            card->reps += 1;
            card->due_day = today + iv;
            break;

        case FC_GOOD:
            /* First two successes are fixed steps, then interval x ease. */
            if (card->reps == 0) {
                iv = 1;
            } else if (card->reps == 1) {
                iv = 3;
            } else {
                iv = iv < 1 ? 1 : (iv * ef + 50) / 100;
            }
            card->reps += 1;
            card->due_day = today + iv;
            break;

        case FC_EASY:
            /* Longer first step and a 30% bonus thereafter; ease rewards it. */
            if (card->reps == 0) {
                iv = 4;
            } else {
                iv = iv < 1 ? 4 : (iv * ef * 13 + 500) / 1000;
            }
            ef = Clamp(ef + 15, FC_EASE_MIN, FC_EASE_MAX);
            card->reps += 1;
            card->due_day = today + iv;
            break;
    }

    iv = Clamp(iv, 0, FC_INTERVAL_MAX);
    card->interval_days = iv;
    card->ease = ef;
}
