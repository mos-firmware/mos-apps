#pragma once
/* Raw DEFLATE (RFC 1951) decoder for the offline dictionary entries.
 *
 * The entry buffer is both the output and the LZ77 window: each record is
 * compressed independently, so every distance refers to bytes already written
 * in `out`. No 32 KB window is allocated. */
#include <stdint.h>

/* Returns the number of bytes written, or -1 on malformed input or overflow. */
int dict_inflate(const uint8_t* in, int in_len, uint8_t* out, int out_cap);
