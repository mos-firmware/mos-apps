/*
 * Flashcards — scheduler.
 *
 * SM-2's shape (interval, ease, lapses) with four explicit grades, no random
 * jitter, no fuzz: the same card graded the same way always lands on the same
 * day. Days are UTC day numbers; see README for the exact rules.
 */
#pragma once
#include "fc_types.h"

/* Fill a brand-new card (front/back/deck already copied by the caller). */
void fc_new_card(FcCard* card, int32_t today);

/* Apply a grade. `today` is a UTC day number. */
void fc_grade(FcCard* card, FcGrade grade, int32_t today);
