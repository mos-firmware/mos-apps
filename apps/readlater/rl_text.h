/*
 * Read later — text helpers shared by the queue, the reader and the host tests.
 *
 * Freestanding: no libc, no allocation, no file access. Everything works on
 * caller buffers, which is also what makes it testable off-device.
 *
 * Article file format (what mos/tools/send-to-mos writes):
 *
 *   The Quiet Web
 *   source: https://example.com/quiet-web
 *   saved: 1797300000
 *
 *   First paragraph...
 *
 * Line 1 is the title. Then optional `key: value` lines (`source:`, `saved:`,
 * `date:`), a blank line, and plain text. The reader never needs the network.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RL_TITLE_MAX 160
#define RL_SOURCE_MAX 200
#define RL_HOST_MAX 64
#define RL_NAME_MAX 96
#define RL_PATH_MAX 192

/* Body text cap. One page is ~4 KB, so this is roughly an hour of reading. */
#define RL_TEXT_MAX (128 * 1024)

typedef struct {
    char title[RL_TITLE_MAX];
    char source[RL_SOURCE_MAX];
    int64_t saved;    /* unix seconds; 0 when the file has no saved: line */
    int32_t body_at;  /* byte offset of the first body byte in the input */
} rl_meta_t;

/* ------------------------------------------------------------- strings */

int32_t rl_strlen(const char* s);
void rl_copy(char* dst, int32_t cap, const char* src);
void rl_append(char* dst, int32_t cap, const char* src);
void rl_append_ch(char* dst, int32_t cap, char c);
void rl_append_int(char* dst, int32_t cap, int32_t value);
void rl_append_i64(char* dst, int32_t cap, int64_t value);
bool rl_starts_with(const char* s, const char* prefix);
bool rl_starts_with_ci(const char* s, const char* prefix);
bool rl_ends_with(const char* s, const char* suffix);
const char* rl_basename(const char* path);
bool rl_is_article_name(const char* name);      /* .txt / .md, not hidden, not a dir */
void rl_stem(const char* name, char* out, int32_t cap);  /* basename without extension */
int32_t rl_utf8_trim(char* s);                  /* drop a partial sequence at the end */

/* Copy at most max_chars UTF-8 characters, appending "..." when clipped. */
int32_t rl_clip(const char* src, char* dst, int32_t cap, int32_t max_chars);

/* --------------------------------------------------------------- text */

/* Decode &amp; &#39; &#x2014; and friends. Unknown entities stay literal. */
void rl_entity_decode(const char* in, char* out, int32_t cap);

/* Display preparation for one article body:
 *  - CRLF / CR to LF, BOM dropped by the header parser
 *  - entities decoded, <br> and <p> become line breaks (no other HTML)
 *  - trailing spaces trimmed, runs of 3+ newlines collapsed to 2
 *  - leading/trailing blank lines dropped
 * in and out may alias (out <= in is required for in-place use).
 * Returns the output length; the output is NUL-terminated. */
int32_t rl_prepare_body(const char* in, int32_t len, char* out, int32_t cap);

int32_t rl_count_words(const char* text, int32_t len);
int32_t rl_reading_minutes(int32_t words);      /* words / 220, rounded up, 0 for 0 */

/* ---------------------------------------------------------- formatting */

void rl_format_size(int64_t bytes, char* out, int32_t cap);   /* "512 B", "12.3 KB" */
void rl_format_date(int64_t epoch, char* out, int32_t cap);   /* "2026-12-14" (UTC) */
void rl_url_host(const char* url, char* out, int32_t cap);    /* "example.com" */

/* ------------------------------------------------------- header parse */

/* Parses title / source / saved and sets body_at. Tolerates a BOM, CRLF, a
 * `title:` first line, and extra unknown header keys. Title entities are
 * decoded. Never reads past len and always NUL-terminates the strings. */
int32_t rl_parse_header(const char* data, int32_t len, rl_meta_t* out);
