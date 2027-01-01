/* Unit tables and conversion for the converter app. */
#pragma once

#include "dec.h"

#define CONV_CATEGORY_COUNT 5

typedef struct {
    const char* name;
    int64_t num; /* value in base units = value * num / den */
    int64_t den;
} conv_unit_t;

typedef struct {
    const char* name;
    const char* nameZh;
    const conv_unit_t* units;
    int32_t count;
    bool temperature;
} conv_category_t;

const conv_category_t* conv_categories(void);
int32_t conv_unit_count(int32_t category);
const conv_unit_t* conv_unit(int32_t category, int32_t index);
dec_t conv_convert(int32_t category, int32_t from, int32_t to, dec_t value);
