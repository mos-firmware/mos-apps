#pragma once
/* dict_json — a tiny, allocation-free JSON scanner.
 *
 * Adapted from apps/opencode/oc_json.c (read-only source in this repo) for the
 * Dictionary response shape. It is not a tree parser: it answers "give me this
 * member of this object", "where does this value end", and "where is the next
 * array item", skipping nested values. Truncated bodies degrade to NULL
 * instead of reading past the NUL. */
#include <stdbool.h>
#include <stdint.h>

const char* dict_json_skip_ws(const char* p);
const char* dict_json_skip_value(const char* p);              /* after the value */
const char* dict_json_member(const char* obj, const char* key); /* value start or NULL */
const char* dict_json_array_start(const char* arr);           /* after '[' */
const char* dict_json_array_next(const char* item);           /* next value or NULL at ']' */

/* Decode a JSON string (escapes, \uXXXX, surrogate pairs) into UTF-8. */
bool dict_json_string(const char* value, char* out, int cap);
