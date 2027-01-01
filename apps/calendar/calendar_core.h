/* Pure Gregorian calendar math for the Calendar app.
 *
 * No libc, no host calls, no allocation. Weekdays are Monday-first:
 * 0 = Monday ... 6 = Sunday. Supported app range is 1970-01-01 .. 2099-12-31.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define CAL_MIN_YEAR 1970
#define CAL_MAX_YEAR 2099
#define CAL_GRID_COLS 7
#define CAL_GRID_ROWS_MAX 6

typedef struct {
    int32_t year;
    int32_t month; /* 1..12 */
    int32_t day;   /* 1..31 */
} cal_date_t;

typedef struct {
    int32_t x, y;       /* top-left of the grid in canvas pixels */
    int32_t cell_w, cell_h;
    int32_t year, month;
} cal_grid_t;

bool cal_is_leap(int32_t year);
int32_t cal_days_in_month(int32_t year, int32_t month);
int32_t cal_days_in_year(int32_t year);

/* Days since 1970-01-01 (can be negative). */
int64_t cal_days_from_civil(int32_t year, int32_t month, int32_t day);
void cal_civil_from_days(int64_t days, int32_t* year, int32_t* month, int32_t* day);

bool cal_date_valid(const cal_date_t* date);
bool cal_date_supported(const cal_date_t* date);
int32_t cal_compare(const cal_date_t* a, const cal_date_t* b);

/* 0 = Monday .. 6 = Sunday, or -1 for an invalid date. */
int32_t cal_weekday(int32_t year, int32_t month, int32_t day);
int32_t cal_first_weekday(int32_t year, int32_t month);

/* Converts a UTC Unix timestamp. Returns false for timestamps outside
 * 0001-01-01 .. 9999-12-31 (no overflow / undefined behavior). */
bool cal_epoch_to_civil(int64_t epoch_seconds, cal_date_t* out);
/* Same, and the resulting date must be in 1970..2099. */
bool cal_epoch_to_supported_date(int64_t epoch_seconds, cal_date_t* out);

/* Adds delta months, clamped to 1970-01 .. 2099-12. Returns true if changed. */
bool cal_add_month(int32_t* year, int32_t* month, int32_t delta);

/* Month grid helpers. */
int32_t cal_weeks_in_month(int32_t year, int32_t month); /* 4..6, or -1 */
int32_t cal_cell_to_day(int32_t year, int32_t month, int32_t cell); /* 0 = blank */
bool cal_day_to_cell(int32_t year, int32_t month, int32_t day, int32_t* cell);

/* Raw touch hit test. Returns 1..31 for a real day, 0 for blank/outside. */
int32_t cal_grid_hit(const cal_grid_t* grid, int32_t px, int32_t py);

/* Public marker helpers. Only the documented shared user-area names and
 * bounded directory JSON are understood here; everything else is ignored. */
#define CAL_DIR_NAME_MAX 96
#define CAL_DIR_MAX 64

typedef struct {
    char name[CAL_DIR_NAME_MAX + 1];
    bool is_dir;
} cal_dir_entry_t;

typedef struct {
    cal_dir_entry_t entries[CAL_DIR_MAX];
    int32_t count;
    bool truncated; /* more entries than CAL_DIR_MAX */
    bool skipped;   /* an entry had no usable/oversized name */
    bool malformed;
} cal_dir_list_t;

/* Exact supported YYYY-MM-DD. */
bool cal_parse_iso_date(const char* s, cal_date_t* out);
/* Exact public day-note name YYYY-MM-DD.md. */
bool cal_day_note_name_date(const char* name, cal_date_t* out);
/* Public voice-note name YYYYMMDD-HHMMSS.wav with optional -2..-99 collision. */
bool cal_voice_note_name_date(const char* name, cal_date_t* out);
/* Sidecar v1 `date` (YYYY-MM-DD); false for absent/unsupported version/invalid. */
bool cal_sidecar_date(const char* json, cal_date_t* out);
/* Bounded dir_list JSON: both {"type":"file"} and old {"dir":false} forms. */
void cal_parse_dir_list(const char* json, cal_dir_list_t* out);
