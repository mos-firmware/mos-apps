/* Flashcards — string, number and date helpers (no libc, no printf). */
#pragma once
#include <stdbool.h>
#include <stdint.h>

int32_t fc_len(const char* s);
void fc_copy(char* out, int32_t cap, const char* in);
int32_t fc_append(char* out, int32_t at, int32_t cap, const char* s);
int32_t fc_append_char(char* out, int32_t at, int32_t cap, char c);
int32_t fc_append_int(char* out, int32_t at, int32_t cap, int64_t value);
int32_t fc_append2(char* out, int32_t at, int32_t cap, int32_t value);
bool fc_same(const char* a, const char* b);
bool fc_parse_int(const char* s, int32_t* out);
void fc_trim(char* s);

/* UTC day number for an epoch second (the ABI has no timezone). */
int32_t fc_day_of(int64_t epoch);
/* "YYYY-MM-DD" for a day number. */
void fc_format_date(int32_t day, char* out, int32_t cap);
/* Minutes since midnight for an epoch second (UTC), 0..1439. */
int32_t fc_minute_of(int64_t epoch);

/*
 * User-text escapes (the same rules in the editor and in TSV files):
 *   \\ -> backslash, \n -> newline, \t -> tab.
 * fc_escape_user writes the inverse; a real newline becomes "\n".
 */
int32_t fc_unescape_user(const char* in, char* out, int32_t cap);
int32_t fc_escape_user(const char* in, char* out, int32_t cap);
