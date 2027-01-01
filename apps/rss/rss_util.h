#pragma once
/* Small string, hash and calendar helpers. Integer math only. */
#include <stdbool.h>
#include <stdint.h>

void ru_copy(char* dst, int cap, const char* src);
int ru_len(const char* s);
int ru_append(char* dst, int cap, int n, const char* src);
int ru_append_char(char* dst, int cap, int n, char c);
int ru_append_int(char* dst, int cap, int n, int32_t v);
void ru_trim(char* s);
void ru_sanitize(char* s);
bool ru_eq(const char* a, const char* b);
bool ru_eq_ci(const char* a, const char* b);
bool ru_starts_ci(const char* s, const char* prefix);
bool ru_has_ci(const char* s, const char* needle);
int32_t ru_parse_int(const char* s, int32_t fallback);
const char* ru_strstr(const char* hay, const char* needle);

uint32_t ru_hash_fnv(const char* s);
uint32_t ru_hash_djb(const char* s);
/* Stable identity for a feed item: the link when present, else title+feed. */
void ru_key(char out[20], const char* link, const char* title, const char* feed);
void ru_hex8(uint32_t v, char* out);

int32_t ru_day(int32_t epoch);
int32_t ru_days_from_civil(int y, unsigned m, unsigned d);
void ru_civil_from_days(int32_t z, int* y, int* m, int* d);

/* "now", "3h", "2d", "5w"; empty when pub <= 0. */
void ru_age(int32_t pub, int32_t now, char* out, int cap);
/* "14 Dec" and "Wednesday 14 December". */
void ru_date_short(int32_t epoch, char* out, int cap);
void ru_date_long(int32_t epoch, char* out, int cap);
/* "06:00" (the device clock is treated as local time). */
void ru_clock(int32_t epoch, char* out, int cap);
void ru_weekday(int32_t epoch, char* out, int cap);
