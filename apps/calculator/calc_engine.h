/*
 * calc_engine — decimal arithmetic for the Mos calculator.
 *
 * A number is m * 10^e with a 64-bit mantissa and a small exponent. Base-10
 * arithmetic (not binary floating point) means 0.1 + 0.2 is exactly 0.3 and
 * formatting needs no printf. The mantissa is kept to 15 significant digits,
 * which is what the display can show anyway; operations that would lose more
 * set the error flag instead of wrapping.
 *
 * Freestanding: no libc, no libm, no floating point.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    CALC_OK = 0,
    CALC_ERR_OVERFLOW = 1,
    CALC_ERR_DIVZERO = 2,
};

typedef struct {
    int64_t m;    /* mantissa, |m| <= 1e15 */
    int32_t e;    /* value = m * 10^e, clamped to [-30, 30] */
    uint8_t err;  /* CALC_* */
} calc_num_t;

/* 0 */
calc_num_t calc_zero(void);
calc_num_t calc_from_int(int64_t value);
calc_num_t calc_neg(calc_num_t value);

/* "123.45" / "-0.5" / "12." / ".5". Returns false on an unparsable string. */
bool calc_from_text(const char* text, calc_num_t* out);

/* Writes a display string. Returns the byte length. Never uses printf. */
int32_t calc_to_text(calc_num_t value, char* out, size_t cap);

calc_num_t calc_add(calc_num_t a, calc_num_t b);
calc_num_t calc_sub(calc_num_t a, calc_num_t b);
calc_num_t calc_mul(calc_num_t a, calc_num_t b);
calc_num_t calc_div(calc_num_t a, calc_num_t b);

/* a * 10^places; places is small (percent uses -2). */
calc_num_t calc_scale_pow10(calc_num_t a, int32_t places);

bool calc_is_zero(calc_num_t value);
