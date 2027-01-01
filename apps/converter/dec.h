/*
 * dec — decimal numbers for the converter (m * 10^e), no printf, no FPU.
 * Same representation as the calculator: base-10 keeps 0.1 + 0.2 exact.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    DEC_OK = 0,
    DEC_ERR_OVERFLOW = 1,
    DEC_ERR_DIVZERO = 2,
};

typedef struct {
    int64_t m;
    int32_t e;
    uint8_t err;
} dec_t;

dec_t dec_zero(void);
dec_t dec_from_int(int64_t value);
bool dec_from_text(const char* text, dec_t* out);
int32_t dec_to_text(dec_t value, char* out, size_t cap);

dec_t dec_add(dec_t a, dec_t b);
dec_t dec_sub(dec_t a, dec_t b);
/* a * num / den, in one normalising step (unit factors). */
dec_t dec_mul_div(dec_t a, int64_t num, int64_t den);

bool dec_is_zero(dec_t value);
