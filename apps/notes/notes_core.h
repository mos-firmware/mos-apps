/* Notes — pure format, path, search and quote/link helpers (no host calls).
 *
 * This file deliberately uses only the small C subset exported to apps
 * (memcpy/memset/memmove/memcmp/strlen/strcmp/strncmp/strchr). All formatting
 * goes through the bounds-checked builder below; nothing here touches the
 * public mos_api or the file system.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Stable, documented limits (see README.md). */
#define NOTES_MAX_BYTES 8192u      /* whole serialized note, including NUL-free bytes */
#define NOTES_TITLE_MAX 120u       /* title line bytes (not counting NUL) */
#define NOTES_BODY_MAX 8000u       /* body bytes (not counting NUL) */
#define NOTES_NAME_MAX 96u         /* a file name in user/notes/ */
#define NOTES_PATH_MAX 208u        /* public user/ path, incl. NUL */
#define NOTES_MAX_NOTES 64         /* notes listed/searched at once */
#define NOTES_ROW_TEXT_MAX 120u    /* one list row */
#define NOTES_LINK_TEXT_MAX 64u
#define NOTES_LINK_TARGET_MAX 128u
#define NOTES_MAX_LINKS 16
#define NOTES_QUOTE_TEXT_MAX 512u
#define NOTES_QUOTE_META_MAX 160u
#define NOTES_MAX_QUOTES 8

typedef struct {
    char name[NOTES_NAME_MAX];
    bool is_dir;
    int64_t size;
} notes_entry_t;

typedef struct {
    int count;       /* entries stored (<= max) */
    bool skipped;    /* an entry was dropped (too long / capacity) */
    bool malformed;  /* the JSON was not a valid directory listing */
} notes_list_parse_t;

typedef struct {
    bool valid;
    int year, month, day, hour, minute, second;
} notes_datetime_t;

typedef struct {
    char text[NOTES_LINK_TEXT_MAX];
    char target[NOTES_LINK_TARGET_MAX];
    char resolved[NOTES_PATH_MAX];
    bool valid;
} notes_link_t;

typedef struct {
    char text[NOTES_QUOTE_TEXT_MAX];
    char meta[NOTES_QUOTE_META_MAX];
} notes_quote_view_t;

typedef struct {
    const char* quote;
    const char* title;
    const char* author;
    const char* chapter_title;
    const char* book_id;
    int chapter_index; /* -1 unknown */
    int page;          /* -1 unknown */
    bool has_book_id;
    bool has_chapter;
    bool has_page;
    bool truncated;      /* reader reported one or more truncated metadata strings */
    bool quote_truncated;/* the quote text itself came from a truncated snapshot */
} notes_quote_source_t;

/* Bounds-checked string builder (output is always NUL-terminated when cap > 0). */
typedef struct {
    char* buf;
    size_t cap;
    size_t len;
    bool ok;
} notes_sb_t;

void notes_sb_init(notes_sb_t* sb, char* buf, size_t cap);
void notes_sb_putc(notes_sb_t* sb, char c);
void notes_sb_puts(notes_sb_t* sb, const char* text);
void notes_sb_putn(notes_sb_t* sb, const char* text, size_t n);
void notes_sb_putu(notes_sb_t* sb, uint32_t value);
void notes_sb_pad2(notes_sb_t* sb, int value);
void notes_sb_pad4(notes_sb_t* sb, int value);

/* Bounded copies; notes_copy fails when the source does not fit. */
bool notes_copy(char* dst, size_t cap, const char* src);
void notes_copy_trunc(char* dst, size_t cap, const char* src);

/* Names and paths. */
bool notes_name_hidden(const char* name);
bool notes_name_has_ext(const char* name, const char* ext);
bool notes_name_same(const char* a, const char* b); /* FAT rules: ASCII case-insensitive */
bool notes_name_is_note(const char* name);      /* visible *.md */
bool notes_name_is_editable(const char* name);  /* visible *.md or *.txt */
bool notes_public_path_valid(const char* path); /* canonical user/... path */
bool notes_openable_path(const char* path);     /* public + editable, no hidden segment */
bool notes_notebook_path(const char* path);     /* user/notes/...md, nested, no hidden segment */
void notes_dirname(const char* path, char* out, size_t cap);
void notes_basename(const char* path, char* out, size_t cap);
bool notes_join(char* out, size_t cap, const char* dir, const char* name);

/* Dates, daily/quick note names and recent ordering. */
bool notes_date_valid(const char* date);
bool notes_daily_path(const char* date, char* out, size_t cap);
bool notes_quick_name(const notes_datetime_t* when, unsigned seq, char* out, size_t cap);
int64_t notes_recent_key(const char* name);
void notes_sort_entries(notes_entry_t* entries, int count);

/* Directory-listing JSON (new {"name","type","size"} and legacy {"name","dir"}). */
notes_list_parse_t notes_parse_dir_list(const char* json, notes_entry_t* out, int max);

/* Note body text: UTF-8 with optional BOM, CRLF/CR normalised to LF on load. */
bool notes_normalize_text(char* text, size_t* len_inout);
void notes_split_fields(char* text, char** title_out, char** body_out);
size_t notes_serialize_fields(const char* title, const char* body, char* out, size_t cap);
void notes_display_title(const char* first_line, const char* fallback, char* out, size_t cap);
bool notes_has_content(const char* text);
bool notes_has_frontmatter(const char* text);   /* first line is --- or +++ metadata */
bool notes_text_contains(const char* haystack, const char* needle);

/* Quotes. */
bool notes_book_id_valid(const char* id);
bool notes_build_blockquote(const notes_quote_source_t* src, char* out, size_t cap,
                            size_t* len_out);
bool notes_append_block(char* body, size_t cap, const char* block, size_t* len_out);
int notes_parse_quotes(const char* text, notes_quote_view_t* out, int max, bool* truncated_out);

/* Markdown attachment links, resolved relative to the containing note inside user/. */
bool notes_resolve_link(const char* note_path, const char* target, char* resolved, size_t cap);
int notes_parse_links(const char* note_path, const char* text, notes_link_t* out, int max,
                      bool* truncated_out);
