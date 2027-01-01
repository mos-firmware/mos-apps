/* mp3player — the music folders. See mp3_lib.c. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "mp3_types.h"

/* Scans `wanted` (a folder remembered from settings), falling back to
 * user/music and then the app's own music/ when it is absent or unreadable.
 * Directories are listed only at the root (one level of albums is supported).
 * Returns lib->count; lib->ok is false only when no candidate could be read. */
int32_t mp3_lib_scan(const struct mos_api* api, void* host, mp3_library_t* lib,
                     const char* wanted);

/* Number of playable files in the listing and the entry index of file `n`. */
int32_t mp3_lib_file_count(const mp3_library_t* lib);
int32_t mp3_lib_file_at(const mp3_library_t* lib, int32_t n);
int32_t mp3_lib_file_index(const mp3_library_t* lib, const char* name);

/* Full path of entry `index` (folder + "/" + name). */
void mp3_lib_path(const mp3_library_t* lib, int32_t index, char* out, int32_t cap);
