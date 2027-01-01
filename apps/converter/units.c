/* Unit tables. Factors are exact integers so conversions stay decimal. */
#include "units.h"

static const conv_unit_t k_length[] = {
    {"m", 1, 1},           {"km", 1000, 1},      {"cm", 1, 100},
    {"mm", 1, 1000},       {"in", 254, 10000},   {"ft", 3048, 10000},
    {"yd", 9144, 10000},   {"mi", 1609344, 1000},
};

static const conv_unit_t k_mass[] = {
    {"g", 1, 1},        {"kg", 1000, 1},          {"mg", 1, 1000},
    {"lb", 45359237, 100000}, {"oz", 28349523, 1000000}, {"t", 1000000, 1},
};

static const conv_unit_t k_temperature[] = {
    {"C", 1, 1},
    {"F", 1, 1},
    {"K", 1, 1},
};

static const conv_unit_t k_data[] = {
    {"B", 1, 1},          {"KB", 1000, 1},    {"MB", 1000000, 1},
    {"GB", 1000000000, 1}, {"KiB", 1024, 1},  {"MiB", 1048576, 1},
    {"GiB", 1073741824, 1},
};

static const conv_unit_t k_time[] = {
    {"s", 1, 1},     {"min", 60, 1},    {"h", 3600, 1},
    {"day", 86400, 1}, {"week", 604800, 1},
};

static const conv_category_t k_categories[CONV_CATEGORY_COUNT] = {
    {"Length", "\xe9\x95\xbf\xe5\xba\xa6", k_length, 8, false},
    {"Mass", "\xe8\xb4\xa8\xe9\x87\x8f", k_mass, 6, false},
    {"Temperature", "\xe6\xb8\xa9\xe5\xba\xa6", k_temperature, 3, true},
    {"Data", "\xe6\x95\xb0\xe6\x8d\xae", k_data, 7, false},
    {"Time", "\xe6\x97\xb6\xe9\x97\xb4", k_time, 5, false},
};

const conv_category_t* conv_categories(void) {
    return k_categories;
}

int32_t conv_unit_count(int32_t category) {
    if (category < 0 || category >= CONV_CATEGORY_COUNT) {
        return 0;
    }
    return k_categories[category].count;
}

const conv_unit_t* conv_unit(int32_t category, int32_t index) {
    if (category < 0 || category >= CONV_CATEGORY_COUNT) {
        return NULL;
    }
    if (index < 0 || index >= k_categories[category].count) {
        return NULL;
    }
    return &k_categories[category].units[index];
}

static dec_t ToCelsius(int32_t unit, dec_t value) {
    static dec_t offset = {27315, -2, DEC_OK}; /* 273.15 */
    switch (unit) {
        case 1: {
            dec_t shifted = dec_sub(value, dec_from_int(32));
            return dec_mul_div(shifted, 5, 9);
        }
        case 2:
            return dec_sub(value, offset);
        default:
            return value;
    }
}

static dec_t FromCelsius(int32_t unit, dec_t value) {
    static dec_t offset = {27315, -2, DEC_OK};
    switch (unit) {
        case 1:
            return dec_add(dec_mul_div(value, 9, 5), dec_from_int(32));
        case 2:
            return dec_add(value, offset);
        default:
            return value;
    }
}

dec_t conv_convert(int32_t category, int32_t from, int32_t to, dec_t value) {
    if (category < 0 || category >= CONV_CATEGORY_COUNT) {
        return dec_zero();
    }
    const conv_category_t* cat = &k_categories[category];
    if (from < 0 || from >= cat->count || to < 0 || to >= cat->count) {
        return dec_zero();
    }
    if (cat->temperature) {
        return FromCelsius(to, ToCelsius(from, value));
    }
    const conv_unit_t* f = &cat->units[from];
    const conv_unit_t* t = &cat->units[to];
    dec_t base = dec_mul_div(value, f->num, f->den);
    return dec_mul_div(base, t->den, t->num);
}
