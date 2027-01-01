/* mp3player — string, time and dir_list JSON helpers. See mp3_util.c. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "mp3_types.h"

/* ------------------------------------------------------------- strings */

int32_t mp3_strlen(const char* s);
void mp3_copy(char* dst, int32_t cap, const char* src);
void mp3_append(char* dst, int32_t cap, const char* src);
void mp3_append_ch(char* dst, int32_t cap, char c);
void mp3_append_int(char* dst, int32_t cap, int32_t value);
bool mp3_eq(const char* a, const char* b);
bool mp3_starts_with(const char* s, const char* prefix);
bool mp3_ends_with_ci(const char* s, const char* suffix);
const char* mp3_basename(const char* path);
bool mp3_is_mp3(const char* name);
bool mp3_is_hidden(const char* name);

/* "01_Intro.mp3" -> "01 Intro" (extension dropped, underscores as spaces). */
void mp3_stem(const char* name, char* out, int32_t cap);

/* Copy at most max_chars UTF-8 characters, appending "..." when clipped. */
int32_t mp3_clip(const char* src, char* dst, int32_t cap, int32_t max_chars);
int32_t mp3_utf8_trim(char* s);

/* folder + "/" + name, clamped. */
void mp3_join(char* out, int32_t cap, const char* folder, const char* name);

/* Number of path components below one of the two music roots (0 = root). */
int32_t mp3_depth(const char* folder);
/* Fills `base` with "user/music" or "music"; returns false for an unknown path. */
bool mp3_split_root(const char* folder, char* base, int32_t cap);

/* ---------------------------------------------------------- formatting */

void mp3_format_size(int64_t bytes, char* out, int32_t cap);      /* "4.2 MB" */
void mp3_format_time(uint32_t ms, char* out, int32_t cap);        /* "0:07", "1:02:03" */
int32_t mp3_parse_int(const char* s, int32_t fallback);

/* ----------------------------------------------------- dir_list parser */

typedef struct {
    char name[MP3_NAME_MAX];
    int64_t size;
    bool is_dir;
} mp3_dirent_t;

/* Parses the JSON array documented for dir_list (both the {"type":"file"} and
 * the older {"dir":true} form). Returns entries written, or a negative error
 * when the text is not a JSON array at all. `truncated` is set when more
 * entries existed than `max`. */
int32_t mp3_dir_parse(const char* json, int32_t len, mp3_dirent_t* out, int32_t max,
                      bool* truncated);
