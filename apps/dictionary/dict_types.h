#pragma once
/* Shared data model for the Dictionary app (ABI 2).

 * Everything is fixed-size and freestanding: no malloc, no libc strings.
 * The caps are deliberately small — the API returns a handful of entries and
 * the panel shows the first few senses of each. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DICT_MAX_ENTRIES 3
#define DICT_MAX_MEANINGS 4
#define DICT_MAX_DEFS 4

#define DICT_WORD_CAP 48
#define DICT_PHONETIC_CAP 80
#define DICT_AUDIO_CAP 192
#define DICT_POS_CAP 24
#define DICT_DEF_CAP 320
#define DICT_EXAMPLE_CAP 200

#define DICT_HISTORY_MAX 50
#define DICT_CACHE_MAX 20

typedef struct {
    char text[DICT_DEF_CAP];
    char example[DICT_EXAMPLE_CAP];
} dict_definition_t;

typedef struct {
    char pos[DICT_POS_CAP]; /* part of speech: noun, verb, adjective ... */
    int def_count;
    dict_definition_t defs[DICT_MAX_DEFS];
} dict_meaning_t;

typedef struct {
    char word[DICT_WORD_CAP];
    char phonetic[DICT_PHONETIC_CAP]; /* text form, often already "/.../" */
    char audio[DICT_AUDIO_CAP];       /* MP3 URL; display-only in ABI 2 */
    int meaning_count;
    dict_meaning_t meanings[DICT_MAX_MEANINGS];
} dict_entry_t;

typedef struct {
    int count;
    dict_entry_t entries[DICT_MAX_ENTRIES];
} dict_result_t;

typedef struct {
    int count;
    char words[DICT_HISTORY_MAX][DICT_WORD_CAP];
} dict_history_t;
