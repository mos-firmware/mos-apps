/* Small bounded JSON reader used for book.json, text sidecars and dir_list. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AB_JSON_MAX_DEPTH 16

typedef struct {
    const char* p;
    const char* end;
    int depth;
} AbJson;

void ab_json_init(AbJson* j, const char* text, size_t len);
bool ab_json_ws(AbJson* j);
/* `out` may be NULL to validate only; output always NUL terminated. Long
 * strings are truncated (never mid UTF-8 code point) and set *overflow. */
bool ab_json_string(AbJson* j, char* out, size_t cap, bool* overflow);
/* Parses an integer value. A syntactically valid fraction/exponent returns
 * true with *is_int=false (and consumes the number). */
bool ab_json_integer(AbJson* j, int64_t* out, bool* is_int);
bool ab_json_bool(AbJson* j, bool* out);
bool ab_json_expect(AbJson* j, char c);
bool ab_json_skip_value(AbJson* j);
bool ab_json_done(AbJson* j);
