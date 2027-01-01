#pragma once
/* Decode the inflated per-entry payload of a .mosdict record. */
#include <stdbool.h>
#include <stdint.h>

#include "dict_types.h"

/* `headword` is copied into the result; the payload supplies senses only.
 * Returns false on a malformed/oversized payload. */
bool dict_serial_decode(const uint8_t* data, int len, const char* headword, dict_result_t* out);
