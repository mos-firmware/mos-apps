#pragma once
/* wiki_json - a tiny, allocation-free JSON scanner (same pattern as
 * apps/opencode/oc_json.c): it answers "give me this member" and "where does
 * this value end", skipping nested values safely. Truncated bodies degrade to
 * NULL instead of overrunning. */
#include <stdbool.h>
#include <stdint.h>

const char* wj_skip_ws(const char* p);
const char* wj_skip_value(const char* p);           /* pointer after the value */
const char* wj_member(const char* obj, const char* key);  /* value start or NULL */
const char* wj_first_value(const char* obj);        /* first member's value in an object */
const char* wj_array_start(const char* arr);        /* after '[' */
const char* wj_array_next(const char* item);        /* next value or NULL at ']' */

bool wj_string(const char* value, char* out, int cap); /* decodes escapes, UTF-8 */
bool wj_int(const char* value, long long* out);
