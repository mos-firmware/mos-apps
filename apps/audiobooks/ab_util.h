/* Small bounded helpers shared by the Audiobook app modules. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AB_PATH_MAX 200          /* longest path passed to a host file/audio call */
#define AB_NAME_MAX 128          /* book folder name */
#define AB_TITLE_MAX 128         /* book/chapter title */
#define AB_AUTHOR_MAX 96         /* author */
#define AB_BOOK_ID_MAX 64        /* book_id token */
#define AB_WARN_MAX 256          /* one bounded warning message */
#define AB_BOOK_JSON_MAX 16384   /* bound on book.json / text sidecar bytes */
#define AB_MAX_CHAPTERS 128      /* chapters held for one opened book */
#define AB_MAX_BOOKS 32          /* books listed from user/audiobooks/ */
#define AB_DIR_JSON_MAX 8192     /* dir_list output buffer */

size_t ab_len(const char* text);
/* Copy bounded, never splitting a UTF-8 code point. Returns true when the
 * whole source fitted (the copy is still NUL terminated). */
bool ab_copy(char* dst, size_t cap, const char* src);
/* Append bounded; returns true when the whole suffix fitted. */
bool ab_cat(char* dst, size_t cap, const char* suffix);
bool ab_eq(const char* a, const char* b);
bool ab_eq_ci(const char* a, const char* b);
bool ab_ends_with_ci(const char* text, const char* suffix);
bool ab_starts_with(const char* text, const char* prefix);
int32_t ab_natural_cmp(const char* a, const char* b);
uint32_t ab_hash(const char* text);
void ab_u32_buf(uint32_t value, char* out, size_t cap);
void ab_i32_buf(int32_t value, char* out, size_t cap);
void ab_fmt_time(char* out, size_t cap, uint32_t ms);
bool ab_valid_id(const char* text);
/* Relative, contained path: no absolute/leading slash, no backslash, no '.'
 * or '..' segment, no empty segment, no control/forbidden characters, at most
 * AB_PATH_MAX bytes; optionally must end with .mp3 (case-insensitive). */
bool ab_valid_rel_path(const char* path, bool require_mp3);
void ab_base_stem(const char* path, char* out, size_t cap);
const char* ab_base_name(const char* path);
/* Append a warning, separated by "; ", bounded; a full buffer keeps the
 * already collected text. */
void ab_warn_add(char* buf, size_t cap, const char* message);
