/* files_core — directory JSON, paths, catalogue stamps and text helpers. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FILE_NAME_MAX 72
#define FILE_LIST_MAX 96
#define FILE_PATH_MAX 200

typedef struct {
    char name[FILE_NAME_MAX];
    bool dir;
    int64_t size;
} file_entry_t;

typedef enum {
    FILE_OPEN_TEXT = 0, /* in-app calm text reading page */
    FILE_OPEN_NOTE,     /* note: public OPEN_PATH intent, text fallback */
    FILE_OPEN_BOOK,     /* book: public OPEN_BOOK intent, text fallback if .txt */
    FILE_OPEN_AUDIO,    /* audio: public OPEN_FILE intent, explicit fallback */
} file_open_route_t;

/* dir_list JSON: [{"name":"a.txt","dir":false,"size":12}, ...]
 * Also accepts the older {"type":"file"|"dir"} spelling.
 * Returns false when the payload is not a JSON array. */
bool files_parse_list(const char* json, int32_t len, file_entry_t* out, int32_t max,
                      int32_t* count);
/* Same, and counts corrupt/over-long entries skipped while parsing. */
bool files_parse_list_ex(const char* json, int32_t len, file_entry_t* out, int32_t max,
                         int32_t* count, int32_t* skipped);

/* "12 B", "1.2 KB", "3.4 MB", "1 GB". */
void files_format_size(int64_t bytes, char* out, size_t cap);

/* True for NUL bytes or a high share of control characters in the sample. */
bool files_looks_binary(const uint8_t* data, int32_t len);

/* Joins a relative directory and a child name; rejects "", "/", "..". */
bool files_path_join(char* out, size_t cap, const char* dir, const char* name);
/* Removes the last component; "a/b" -> "a", "a" -> "". */
void files_path_parent(char* path);

/* Directories first, then names ascending. */
void files_sort_entries(file_entry_t* entries, int32_t count);

/* --- public user-area path containment ------------------------------- */

bool files_valid_utf8(const char* text);
/* One path segment: non-empty, valid UTF-8, no separators/control/forbidden
 * characters, no "."/"..". With allow_hidden false also rejects hidden names
 * and owned temp/journal artifacts. */
bool files_name_valid(const char* name, bool allow_hidden);
/* Visible entry name accepted by the catalogue (skips hidden/artifacts/bad). */
bool files_ui_name_ok(const char* name);
/* "user/..." public path, validated segment by segment (<= 200 bytes). */
bool files_user_path_valid(const char* path, bool allow_hidden);
/* Relative path under the shared library root (read-only). */
bool files_shared_path_valid(const char* path, bool allow_hidden);
/* Relative directory under user/; "" is the user root. */
bool files_dir_rel_valid(const char* rel, bool allow_hidden);
/* Builds "user/<dir_rel>/<name>" (or "user/<name>") and re-checks containment. */
bool files_user_join(char* out, size_t cap, const char* dir_rel, const char* name);
/* Builds "<dir_rel>/<name>" relative to user root. */
bool files_rel_join(char* out, size_t cap, const char* dir_rel, const char* name);
/* Accepts a typed folder such as "notes", "user/notes", "" or "user" (root)
 * and returns the contained relative directory. */
bool files_normalize_user_dir(const char* text, char* out, size_t cap);
bool files_name_ci_equal(const char* a, const char* b);

/* --- catalogue/display helpers --------------------------------------- */

void files_type_stamp(const char* name, bool dir, char* out, size_t cap);
void files_ellipsize_utf8(const char* in, char* out, size_t cap, size_t max_bytes);
/* Compact "root + path" header that keeps tail segments inside cap-1 bytes. */
void files_breadcrumb(char* out, size_t cap, const char* root, const char* rel);
/* -1 left half (previous), +1 right half (next), 0 outside the page. */
int files_page_hit(int32_t x, int32_t y, int32_t w, int32_t h);
file_open_route_t files_open_route(const char* public_path);
