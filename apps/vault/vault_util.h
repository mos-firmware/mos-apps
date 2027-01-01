/*
 * Vault — freestanding string, path and formatting helpers.
 *
 * No libc beyond the handful of symbols the Mos runtime exports (memcpy,
 * strlen, ...). Everything writes into caller buffers so the same code runs on
 * the host tests and on the device.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

int32_t v_len(const char* s);
void v_copy(char* dst, int32_t cap, const char* src);
void v_append(char* dst, int32_t cap, const char* src);
void v_append_ch(char* dst, int32_t cap, char c);
void v_append_int(char* dst, int32_t cap, int32_t value);
void v_append_uint(char* dst, int32_t cap, uint32_t value);

char v_lower(char c);
bool v_is_space(char c);
bool v_eq(const char* a, const char* b);
int32_t v_cmp(const char* a, const char* b);
int32_t v_ci_cmp(const char* a, const char* b);
bool v_has_prefix(const char* s, const char* prefix);
bool v_ci_has_prefix(const char* s, const char* prefix);
bool v_has_suffix(const char* s, const char* suffix);
bool v_ci_has_suffix(const char* s, const char* suffix);
bool v_ci_contains(const char* haystack, const char* needle);

/* Case-insensitive copy of at most cap-1 bytes, lowercased. */
void v_lower_copy(char* dst, int32_t cap, const char* src);

/* Paths are '/'-separated and vault-relative. */
const char* v_basename(const char* path);
void v_dirname(const char* path, char* out, int32_t cap);
void v_stem(const char* name, char* out, int32_t cap);   /* basename without .md */
bool v_is_md_name(const char* name);
bool v_is_hidden(const char* name);
void v_clean_name(const char* in, char* out, int32_t cap);   /* trim + collapse spaces */

/* Join base_dir and a link target, resolving "." and "..". Absolute targets
 * (leading '/') are vault-root relative. Returns false on overflow/depth. */
bool v_path_join(const char* base_dir, const char* target, char* out, int32_t cap);

/* UTF-8: drop an incomplete trailing sequence; count characters; clip with "...". */
int32_t v_utf8_trim(char* s);
int32_t v_utf8_chars(const char* s);
int32_t v_clip(const char* src, char* dst, int32_t cap, int32_t max_chars);
int32_t v_find(const char* s, int32_t len, const char* needle);

/* Formatting (no printf on the device). */
void v_format_size(int64_t bytes, char* out, int32_t cap);   /* "512 B", "1.2 KB" */
void v_format_date(int64_t epoch, char* out, int32_t cap);   /* "2026-12-14", UTC */

uint64_t v_hash64(const char* s);
uint64_t v_hash_mix(uint64_t h, uint64_t value);
