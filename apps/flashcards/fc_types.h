/*
 * Flashcards — data model.
 *
 * A deck is a flat array of cards held in app storage as JSON lines
 * ("cards.jsonl", one object per line). The app keeps the whole deck in RAM
 * (small on purpose: a daily queue, not a reference library).
 *
 * Lengths are UTF-8 bytes, matching the ABI's text calls. The editor is a
 * single-line text area, so a line break in `back` is typed as "\n" and is
 * stored as a real newline.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define FC_MAX_CARDS 400

#define FC_FRONT_MAX 160
#define FC_BACK_MAX 320
#define FC_DECK_MAX 24
#define FC_LINE_MAX 2048
#define FC_KEY_MAX 24

#define FC_EASE_DEFAULT 250 /* hundredths: 250 = 2.50 */
#define FC_EASE_MIN 130
#define FC_EASE_MAX 400
#define FC_INTERVAL_MAX 3650

typedef struct {
    char front[FC_FRONT_MAX];
    char back[FC_BACK_MAX];
    char deck[FC_DECK_MAX];
    int32_t created_day;   /* UTC day number since 1970-01-01 */
    int32_t due_day;       /* day the card enters the queue again */
    int32_t interval_days; /* 0 = new or relearning */
    int32_t ease;          /* hundredths, 130..400 */
    int32_t reps;          /* successful reviews since the last lapse */
    int32_t lapses;
} FcCard;

typedef enum {
    FC_AGAIN = 0,
    FC_HARD = 1,
    FC_GOOD = 2,
    FC_EASY = 3,
} FcGrade;

typedef struct {
    int32_t files;      /* inbox files consumed */
    int32_t added;      /* cards appended */
    int32_t duplicates; /* lines already present */
    int32_t bad_lines;  /* unparseable / empty-front lines */
    int32_t truncated;  /* fields shortened to the byte limits */
    bool full;          /* the deck hit FC_MAX_CARDS */
} FcImportResult;

typedef struct {
    int32_t corrupt_lines; /* lines skipped while loading */
    bool io_error;         /* the file existed but could not be read */
    bool truncated;        /* the file was larger than the line reader */
    bool overflow;         /* valid cards past the cap were left out of the model */
} FcLoadResult;
