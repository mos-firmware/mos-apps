#pragma once
/* Small freestanding helpers. Only what the app needs; no libc. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

int dict_len(const char* s);
void dict_copy(char* dst, int cap, const char* src);
void dict_append(char* dst, int cap, const char* src);
bool dict_eq(const char* a, const char* b);
bool dict_contains(const char* s, const char* needle);
bool dict_starts_with(const char* s, const char* prefix);
void dict_trim(char* s);
void dict_lower(char* s);
void dict_itoa(long long value, char* out);
void dict_upper(char* s);

/* Trim, lower-case and validate one lookup word. Rejects spaces (v1: one word
 * at a time) and anything outside a-z, apostrophe and hyphen. `err` receives a
 * sentence the UI can show verbatim. Returns false and clears `out` on error. */
bool dict_normalize_word(const char* in, char* out, int cap, char* err, int err_cap);
