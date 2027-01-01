#pragma once
/* HTML -> plain text with paragraph handling. No rendering beyond that. */
#include <stdbool.h>

/* Strip tags, decode entities, keep paragraph breaks. NUL-terminates out and
 * returns its length. Stops at cap and sets *truncated when the input is long. */
int rh_html_to_text(const char* in, int len, char* out, int cap, bool* truncated);

/* Tags removed, entities decoded, whitespace collapsed: for titles. */
void rh_strip_tags(const char* in, int len, char* out, int cap);

/* Decode HTML/XML entities from src into dst (NUL-terminated). */
void rh_decode_entities(const char* src, char* dst, int cap);
