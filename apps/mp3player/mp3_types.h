/* mp3player — shared types. Freestanding: no libc, no allocation. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "mos_api.h"

#define MP3_NAME_MAX 120
#define MP3_TITLE_MAX 128
#define MP3_PATH_MAX 512
#define MP3_FOLDER_MAX 224
#define MP3_MAX_ENTRIES 64
#define MP3_PAGE_ROWS 8
#define MP3_PAGE_ROWS_COMPACT 4
#define MP3_MAX_PAGES 16

#define MP3_SEEK_STEP_MS 15000u
#define MP3_VOLUME_STEP 5
#define MP3_TICK_MS 2000u

#define MP3_USER_ROOT "user/music"
#define MP3_APP_ROOT "music"

typedef enum {
    MP3_ENTRY_DIR = 0,
    MP3_ENTRY_FILE = 1,
} mp3_entry_kind_t;

typedef struct {
    char name[MP3_NAME_MAX];
    int64_t size;
    mp3_entry_kind_t kind;
} mp3_entry_t;

/* One folder as listed by dir_list(). `folder` is the path that was read. */
typedef struct {
    mp3_entry_t items[MP3_MAX_ENTRIES];
    int32_t count;
    bool truncated;
    bool ok;          /* false when no candidate folder could be read */
    bool user_area;   /* true: user/music, false: the app's own music/ */
    int32_t error;    /* last dir_list result when !ok */
    char folder[MP3_FOLDER_MAX];
} mp3_library_t;

typedef struct {
    bool available;
    bool has_play;
    bool has_pause;
    bool has_resume;
    bool has_stop;
    bool has_seek;
    bool has_volume;
    bool has_route;
    bool has_info;
    /* MOS_CAP_AUDIO_SESSION + the appended fields. has_session is true only
     * when both the play and observe hooks are present, so the app never
     * starts a session it cannot observe. has_restore is optional. */
    bool has_session_play;
    bool has_session_info;
    bool has_restore;
    bool has_session;
    bool has_next;
    bool has_prev;
    /* MOS_CAP_AUDIO_QUEUE + every queue/navigation hook (P1-03c). has_queue
     * is true only when the whole service-owned queue contract is present. */
    bool has_queue_set;
    bool has_queue_start;
    bool has_queue_info;
    bool has_queue;
    const char* reason;   /* why audio is unavailable, static string */
} mp3_audio_t;

/* Copy of a service-owned queue snapshot. Music only renders it; it never
 * invents entries, a count or an index. */
typedef struct {
    uint32_t source;
    uint32_t count;
    uint32_t index;
    bool valid;
} mp3_queue_info_t;

typedef struct {
    mos_audio_state_t state;
    uint32_t position_ms;
    uint32_t duration_ms;
    uint32_t route;
    int32_t volume;
    bool valid;
} mp3_snapshot_t;

/* A copy of the service-owned session snapshot (mos_audio_session_t). The app
 * only renders this; it never edits it to invent state. */
typedef struct {
    uint32_t revision;
    uint32_t source;
    uint32_t state;          /* MOS_AUDIO_PLAYBACK_* */
    uint32_t route;
    int32_t volume;
    uint32_t position_ms;
    uint32_t duration_ms;
    uint32_t interruptions;
    uint32_t flags;
    char title[MOS_AUDIO_SESSION_TITLE_MAX + 1];
    char path[MOS_AUDIO_SESSION_PATH_MAX + 1];
    char error[MOS_AUDIO_SESSION_ERROR_MAX + 1];
} mp3_session_t;
