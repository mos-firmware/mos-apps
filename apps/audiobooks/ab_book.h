/* Audiobook model, book.json v1 reader and chapter-level read-along mapping
 * (USER-AREA-CONTRACT section 6). Pure data: no host calls here. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "ab_util.h"

#define AB_MAP_INDEX_MAX 1000000

typedef enum {
    AB_TEXT_NONE = 0,
    AB_TEXT_TXT = 1,
    AB_TEXT_EPUB = 2,
} AbTextKind;

typedef struct {
    char audio[AB_PATH_MAX + 1];   /* relative to the book folder, .mp3 */
    char title[AB_TITLE_MAX + 1];  /* chapter title or filename stem */
    bool has_spine, has_chapter, has_offset;
    int32_t spine, chapter, offset;
    bool map_error;                /* a mapping value was invalid/out of range */
    bool mapped;                   /* participates in the active valid mapping */
    int32_t map_chapter;           /* mapped text start (txt) */
    int32_t map_offset;            /* mapped text start offset (txt, 0 default) */
    int32_t map_spine;             /* mapped OPF itemref start (epub) */
} AbChapter;

typedef struct {
    char folder[AB_NAME_MAX + 1];
    char book_id[AB_BOOK_ID_MAX + 1];
    char title[AB_TITLE_MAX + 1];
    char author[AB_AUTHOR_MAX + 1];
    char epub[AB_PATH_MAX + 1];    /* relative to user/ root, .epub or .txt */
    bool has_id;
    bool from_json;                /* book.json parsed successfully */
    bool id_conflict;              /* another folder claims the same book_id */
    bool text_exists;
    bool text_identity_ok;         /* paired text sidecar has the same book_id */
    AbTextKind text_kind;
    bool mapping_valid;            /* mapping syntactically valid/nondecreasing */
    bool mapping_enabled;          /* safe to use with the reader snapshot now */
    bool mapping_epub_pending;     /* valid spine map, reader support pending */
    int32_t chapter_count;
    AbChapter chapters[AB_MAX_CHAPTERS];
    char warn[AB_WARN_MAX];        /* file/identity/fallback warnings */
    char map_warn[AB_WARN_MAX];    /* mapping warnings */
} AbBook;

void ab_book_init(AbBook* book, const char* folder);
void ab_book_set_warn(AbBook* book, const char* message);
void ab_book_add_warn(AbBook* book, const char* message);
void ab_sort_chapters(AbBook* book);
void ab_chapter_default_title(AbChapter* chapter);
/* Parse book.json v1 into `book` (already initialised with its folder). On
 * failure the call resets the model to folder defaults and leaves a reason in
 * book->warn; the caller then uses folder MP3s. */
bool ab_parse_book_json(const char* json, size_t len, AbBook* book);
/* Parse the small user/books/<file>.book.json identity sidecar. */
bool ab_parse_text_identity(const char* json, size_t len, char* book_id, size_t cap);
/* Compute per-chapter mapped starts, validate order and set mapping_* flags. */
void ab_finish_mapping(AbBook* book);
/* Text position -> audio chapter (greatest mapped start <= position; ties use
 * the lowest audio index). `text_index` is the .txt chapter or the EPUB spine;
 * `offset` only matters for .txt. Returns -1 when unmatched. */
int32_t ab_map_text_to_audio(const AbBook* book, int32_t text_index, int32_t offset);
/* Active audio chapter -> mapped text start. Fills chapter/offset (txt) and
 * spine (epub); unused outputs are -1. */
bool ab_map_audio_to_text(const AbBook* book, int32_t audio_index, int32_t* chapter,
                          int32_t* offset, int32_t* spine);
