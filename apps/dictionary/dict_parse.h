#pragma once
/* Parse one Free Dictionary API response into dict_result_t. */
#include "dict_types.h"

/* Returns the number of entries parsed (0 for an error object or truncated
 * body). `out` is fully cleared first. */
int dict_parse(const char* json, dict_result_t* out);
