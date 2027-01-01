/* Host-side library discovery, book.json/book-folder loading and app-private
 * per-book resume stamps. Read-only over user/; stamps live in app data. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "ab_book.h"
#include "mos_api.h"

typedef struct {
    char folder[AB_NAME_MAX + 1];
    char title[AB_TITLE_MAX + 1];
    char author[AB_AUTHOR_MAX + 1];
    char book_id[AB_BOOK_ID_MAX + 1];
    char warn[AB_WARN_MAX];
    int32_t chapter_count;
    bool has_id;
    bool from_json;
    bool id_conflict;
    bool warn_flag;
} AbLibraryEntry;

typedef struct {
    AbLibraryEntry entries[AB_MAX_BOOKS];
    int32_t count;
    bool storage_ok;     /* area reachable (SD/storage available) */
    bool area_found;     /* user/audiobooks/ listed */
    bool truncated;
    char warn[AB_WARN_MAX];
} AbLibrary;

void ab_library_clear(AbLibrary* lib);
void ab_library_scan(const struct mos_api* api, AbLibrary* lib);
const AbLibraryEntry* ab_library_find(const AbLibrary* lib, const char* folder);
/* Load one book from user/audiobooks/<folder>/ (book.json + contained .mp3
 * chapters, or folder MP3 fallback), verify chapter files and the paired text
 * identity, and compute mapping flags. Returns false only when the folder
 * cannot be read/listed at all; an empty or bad book is true with 0 chapters
 * and a warning. Never writes inside user/. */
bool ab_book_open(const struct mos_api* api, const char* folder, bool id_conflict, AbBook* book);
bool ab_stamp_load(const struct mos_api* api, const char* folder, int32_t* chapter,
                   uint32_t* position_ms);
bool ab_stamp_save(const struct mos_api* api, const char* folder, int32_t chapter,
                   uint32_t position_ms);
