#pragma once

/* Bounded, pure helpers for the Voice Notes app (no host/API dependency). */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VOICENOTES_DIR "user/voicenotes"
#define VOICENOTES_PATH_MAX 208u
#define VOICENOTES_NAME_MAX 95u
#define VOICENOTES_TITLE_MAX 128u
#define VOICENOTES_DATE_MAX 10u
#define VOICENOTES_DATE_TEXT_MAX 23u
#define VOICENOTES_ROW_MAX 120u
#define VOICENOTES_MAX_ENTRIES 64
#define VOICENOTES_SIDECAR_MAX 2048u
#define VOICENOTES_NOTE_MAX 200u
#define VOICENOTES_BOOK_ID_MAX 64u
#define VOICENOTES_QUOTE_MAX 256u
#define VOICENOTES_MAX_MS 1800000u

typedef struct {
    bool valid;
    int32_t year;
    int32_t month;
    int32_t day;
    int32_t hour;
    int32_t minute;
    int32_t second;
} voicenotes_datetime_t;

typedef struct {
    char name[VOICENOTES_NAME_MAX + 1];
    char path[VOICENOTES_PATH_MAX];
    char title[VOICENOTES_TITLE_MAX + 1];
    char date_text[VOICENOTES_DATE_TEXT_MAX + 1];
    bool has_date;
    bool has_duration;
    uint32_t duration_ms;
    bool has_name_time;
    int64_t sort_key;      /* YYYYMMDDHHMMSS for timestamped names, else 0 */
    int32_t sort_suffix;   /* collision / untimed sequence, else 0 */
} voicenotes_entry_t;

typedef struct {
    int32_t version;       /* 1 */
    char title[VOICENOTES_TITLE_MAX + 1];
    bool has_title;
    bool has_duration;
    uint32_t duration_ms;
    char date[VOICENOTES_DATE_MAX + 1];
    bool has_date;
    char note[VOICENOTES_NOTE_MAX + 1];
    char book_id[VOICENOTES_BOOK_ID_MAX + 1];
    bool has_chapter;
    int32_t chapter;
    char quote[VOICENOTES_QUOTE_MAX + 1];
} voicenotes_sidecar_t;

typedef struct {
    int count;
    bool skipped;
    bool valid;
} voicenotes_list_parse_t;

bool voicenotes_datetime_valid(const voicenotes_datetime_t* dt);
bool voicenotes_date_valid(const char* date);
void voicenotes_format_name(const voicenotes_datetime_t* dt, int suffix, char* out,
                            size_t cap);
void voicenotes_format_fallback_name(int index, char* out, size_t cap);
bool voicenotes_parse_name(const char* name, voicenotes_datetime_t* dt, bool* has_time,
                           int* suffix);

bool voicenotes_public_path_ok(const char* path);
bool voicenotes_path_is_note(const char* path);
bool voicenotes_user_relative_path(const char* path, char* out, size_t cap);
bool voicenotes_wav_to_sidecar_path(const char* wav_path, char* out, size_t cap);
bool voicenotes_sidecar_temp_path(const char* wav_path, char* out, size_t cap);
bool voicenotes_part_path(const char* wav_path, char* out, size_t cap);

void voicenotes_copy_utf8(char* out, size_t cap, const char* in);
void voicenotes_copy_line(char* out, size_t cap, const char* in);

void voicenotes_format_duration(uint32_t ms, char* out, size_t cap);
void voicenotes_format_elapsed(uint32_t elapsed_ms, uint32_t max_ms, char* out, size_t cap);
void voicenotes_format_level(uint32_t level, char* out, size_t cap);
void voicenotes_format_row(const voicenotes_entry_t* entry, bool selected, char* out,
                           size_t cap);

voicenotes_list_parse_t voicenotes_parse_dir_list(const char* json,
                                                  voicenotes_entry_t* out, int max);
bool voicenotes_list_has_name(const char* json, const char* name);
void voicenotes_apply_sidecar(voicenotes_entry_t* entry, const voicenotes_sidecar_t* sidecar);
void voicenotes_sort_entries(voicenotes_entry_t* entries, int count);

void voicenotes_sidecar_init(voicenotes_sidecar_t* sidecar);
bool voicenotes_sidecar_json(const voicenotes_sidecar_t* sidecar, char* out, size_t cap);
bool voicenotes_parse_sidecar(const char* json, size_t len, voicenotes_sidecar_t* out);
