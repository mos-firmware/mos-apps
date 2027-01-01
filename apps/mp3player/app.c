/*
 * mp3player — a local MP3 player for Mos.
 *
 * Screens
 *   library    user/music (falls back to the app's music/), one folder level,
 *              album folders, pages and folders remembered
 *   playing    album plate: title, file name, elapsed / total, progress
 *              hairline, transport, volume and the Speaker / Headphones route
 *   settings   default output and default volume
 *   error      missing file, decode error, denied audio, unreadable folder
 *   session    another source owns the audio service, or Music is remembered
 *
 * Where the firmware publishes MOS_CAP_AUDIO_SESSION the app attaches to the
 * service-owned audio session: the service owns source, state, position,
 * duration, remembered Music, route and volume, and playback survives leaving
 * the app. With MOS_CAP_AUDIO_QUEUE plus every queue hook the open album is
 * handed to the service-owned queue and started at the selected track; the
 * service then owns Next/Previous and EOF advance (also while Music is not
 * loaded). Albums larger than 16 entries or a failed queue set/start fall back
 * to a direct single-track play with a clear note; old/short hosts keep the
 * legacy audio group (or the session without a queue) and the open-album
 * Prev/Next fallback. On an older/short host the app falls back honestly to
 * the legacy audio group and keeps its saved-position hand-off.
 *
 * E-ink: one redraw per user action. A background task polls the session (or
 * legacy audio_info) every two seconds and asks for a PARTIAL refresh only when
 * the second or the state actually changed; view changes ask for FULL. Nothing
 * ticks at 1 Hz.
 *
 * The app never assumes the audio group exists: MOS_CAP_AUDIO,
 * MOS_CAP_AUDIO_SESSION, MOS_CAP_AUDIO_QUEUE, MOS_HAS_FIELD and a non-NULL
 * pointer are checked for every call (mp3_player.c).
 */
#include "mos_api.h"

#include "mp3_lib.h"
#include "mp3_player.h"
#include "mp3_types.h"
#include "mp3_util.h"

#define MARGIN 28
#define GAP 8

#define FONT_TITLE 36
#define FONT_BODY 30
#define FONT_UI 24
#define FONT_SMALL 18
#define FONT_TIME 44

#define LIB_TITLE_Y 12
#define LIB_SUB_Y 58
#define LIB_BANNER_Y 86
#define LIB_LIST_Y 124
#define LIB_LIST_Y_BANNER 152
#define LIB_LIST_BOTTOM (HGT - 221)
#define LIB_PAGE_Y (HGT - 210)
#define LIB_FOOTER_Y (HGT - 134)

#define NP_TIME_Y 154
#define NP_PROGRESS_Y 222
#define NP_STATE_Y 258
#define NP_INFO_Y 306
#define NP_ROW1_Y (HGT - 300)
#define NP_ROW2_Y (HGT - 224)
#define NP_VOL_Y (HGT - 156)
#define NP_HINT_Y (HGT - 78)

#define SET_ROW_Y 120
#define SET_VOL_Y 236

enum {
    SCR_LIBRARY = 0,
    SCR_NOW,
    SCR_SETTINGS,
    SCR_ERROR,
};

enum {
    PLAY_STOPPED = 0,
    PLAY_PLAYING,
    PLAY_PAUSED,
    PLAY_ENDED,
    PLAY_ERROR,
    PLAY_STARTING,
};

enum {
    RETRY_NONE = 0,
    RETRY_PLAY = 1,
    RETRY_LIBRARY = 2,
};

static const struct mos_api* A;
static void* H;
static void* ROOT;
static int32_t W;
static int32_t HGT;

static const void* g_font_title;
static const void* g_font_body;
static const void* g_font_ui;
static const void* g_font_small;
static const void* g_font_time;

static void* g_widgets[160];
static int32_t g_widget_count;

static int32_t g_screen;

static mp3_library_t g_lib;
static char g_folder[MP3_FOLDER_MAX];
static int32_t g_page;

static mp3_audio_t g_audio;
static bool g_has_track;
static char g_track_path[MP3_PATH_MAX];
static char g_track_name[MP3_NAME_MAX];
static char g_track_title[MP3_TITLE_MAX];
static int32_t g_playback;
static uint32_t g_position_ms;
static uint32_t g_duration_ms;
static int32_t g_volume;
static uint32_t g_route;
static bool g_user_stopped;

/* Latest service-owned snapshot (only rendered, never treated as editable
 * state). g_other_source means BOOK/VOICE owns the service; g_remembered is
 * the service's MUSIC_REMEMBERED flag (restore_music is available). */
static mp3_session_t g_session;
static bool g_session_valid;
static bool g_remembered;
static bool g_other_source;
static uint32_t g_other_kind;
static char g_other_title[MOS_AUDIO_SESSION_TITLE_MAX + 1];
static char g_error_text[MOS_AUDIO_SESSION_ERROR_MAX + 1];

/* Latest service-owned queue snapshot (P1-03c). The app only renders it: the
 * service owns the entries, the current index and the EOF advance. */
static mp3_queue_info_t g_queue;
static bool g_queue_valid;
static bool g_queue_fallback;        /* queue host, but this play used the single-track path */
static int32_t g_queue_fallback_count; /* >16 album count, for the honest note */
static mos_audio_queue_t g_qbuild;    /* reusable queue input buffer (no app pointer survives set) */

static void* g_prev_btn;
static void* g_next_btn;
static int8_t g_prev_enabled;
static int8_t g_next_enabled;

static bool g_landscape;
static int32_t g_page_rows;
static int32_t g_progress_width;

static char g_saved_track[MP3_PATH_MAX];
static int32_t g_saved_position_ms;

static void* g_time_label;
static void* g_state_label;
static void* g_play_btn;
static void* g_route_btn;
static void* g_volume_label;
static void* g_progress;
static void* g_set_volume_label;
static void* g_set_speaker_btn;
static void* g_set_headphones_btn;
static char g_cache_time[64];
static char g_cache_state[32];
static char g_cache_play[16];
static char g_cache_route[32];
static char g_cache_volume[32];
static char g_cache_set_volume[32];

static void* g_ticker;
static void* g_lock;
static bool g_ticker_running;
static bool g_tick_stop;
static int32_t g_tick_gen;
static int32_t g_spawns;

static char g_retry_path[MP3_PATH_MAX];
static int32_t g_retry_kind;

/* ------------------------------------------------------------- plumbing */

static void Lock(void) {
    if (g_lock != NULL && A != NULL && A->mutex_lock != NULL) {
        (void)A->mutex_lock(H, g_lock, 1000);
    }
}

static void Unlock(void) {
    if (g_lock != NULL && A != NULL && A->mutex_unlock != NULL) {
        A->mutex_unlock(H, g_lock);
    }
}

static void Track(void* widget) {
    if (widget != NULL && g_widget_count < (int32_t)(sizeof(g_widgets) / sizeof(g_widgets[0]))) {
        g_widgets[g_widget_count++] = widget;
    }
}

static void DestroyWidgets(void) {
    if (A != NULL && A->destroy != NULL) {
        for (int32_t i = g_widget_count - 1; i >= 0; --i) {
            A->destroy(H, g_widgets[i]);
        }
    }
    g_widget_count = 0;
    g_time_label = NULL;
    g_state_label = NULL;
    g_play_btn = NULL;
    g_route_btn = NULL;
    g_volume_label = NULL;
    g_progress = NULL;
    g_progress_width = 0;
    g_set_volume_label = NULL;
    g_set_speaker_btn = NULL;
    g_set_headphones_btn = NULL;
    g_prev_btn = NULL;
    g_next_btn = NULL;
    g_prev_enabled = -1;
    g_next_enabled = -1;
    g_cache_set_volume[0] = '\0';
}

static void Refresh(uint32_t mode) {
    if (A != NULL && MOS_HAS_FIELD(A, display_refresh) && A->display_refresh != NULL) {
        A->display_refresh(H, mode);
    }
}

static void Toast(const char* text) {
    if (A != NULL && A->toast != NULL && text != NULL && text[0] != '\0') {
        A->toast(H, text);
    }
}

static void StyleText(void* widget, const void* font, int32_t size, mos_align_t align,
                      bool filled) {
    mos_style_t style;
    (void)font;
    if (widget == NULL || A == NULL || A->set_style == NULL) {
        return;
    }
    style.font_size = size;
    style.align = align;
    style.radius = -1;
    style.border = 0;
    style.filled = filled;
    A->set_style(H, widget, &style);
}

static void* LabelAt(int32_t x, int32_t y, int32_t w, int32_t h, const char* text, int32_t size) {
    mos_rect_t rect = {x, y, w, h};
    void* label = A->label != NULL ? A->label(H, ROOT, rect, text) : NULL;
    StyleText(label, NULL, size, MOS_ALIGN_LEFT, false);
    Track(label);
    return label;
}

static void* ButtonAt(int32_t x, int32_t y, int32_t w, int32_t h, const char* text,
                      mos_event_cb cb, void* context, bool filled) {
    mos_rect_t rect = {x, y, w, h};
    void* button = A->button != NULL ? A->button(H, ROOT, rect, text, cb, context) : NULL;
    StyleText(button, NULL, FONT_UI, MOS_ALIGN_CENTER, filled);
    Track(button);
    return button;
}

static void SetCached(void* widget, char* cache, int32_t cap, const char* text) {
    if (widget == NULL || text == NULL || mp3_eq(cache, text)) {
        return;
    }
    mp3_copy(cache, cap, text);
    if (A->set_text != NULL) {
        A->set_text(H, widget, text);
    }
}

static void FitText(const char* text, const void* font, int32_t size, int32_t width, char* out,
                    int32_t cap) {
    int32_t chars = 96;
    (void)size;
    if (out == NULL || cap <= 0) {
        return;
    }
    for (;;) {
        mp3_clip(text, out, cap, chars);
        if (A->text_measure == NULL || width <= 0) {
            break;
        }
        {
            int32_t w = 0;
            int32_t h = 0;
            A->text_measure(H, font, out, 0, &w, &h);
            if (w <= width || chars <= 8) {
                break;
            }
        }
        chars -= 2;
    }
}

/* -------------------------------------------------------------- settings */

static void SaveSettings(void) {
    char value[32];
    if (A == NULL || A->setting_set == NULL) {
        return;
    }
    value[0] = '\0';
    mp3_append_int(value, (int32_t)sizeof(value), g_volume);
    (void)A->setting_set(H, "mp3.volume", value);
    (void)A->setting_set(H, "mp3.route",
                         g_route == MOS_AUDIO_ROUTE_BT ? "headphones" : "speaker");
    (void)A->setting_set(H, "mp3.folder", g_folder);
    if (g_has_track) {
        (void)A->setting_set(H, "mp3.track", g_track_path);
        value[0] = '\0';
        mp3_append_int(value, (int32_t)sizeof(value), (int32_t)(g_position_ms / 1000u));
        (void)A->setting_set(H, "mp3.position", value);
    }
}

static bool GetSetting(const char* key, char* out, int32_t cap) {
    out[0] = '\0';
    if (A == NULL || A->setting_get == NULL || cap <= 0) {
        return false;
    }
    return A->setting_get(H, key, out, (uint32_t)cap);
}

static void LoadSettings(void) {
    char value[MP3_PATH_MAX];
    int32_t n;

    g_volume = 60;
    g_route = MOS_AUDIO_ROUTE_LOCAL;
    mp3_copy(g_folder, (int32_t)sizeof(g_folder), MP3_USER_ROOT);
    g_saved_track[0] = '\0';
    g_saved_position_ms = 0;

    if (GetSetting("mp3.volume", value, (int32_t)sizeof(value))) {
        n = mp3_parse_int(value, 60);
        if (n >= 0 && n <= 100) {
            g_volume = n;
        }
    }
    if (GetSetting("mp3.route", value, (int32_t)sizeof(value))) {
        if (mp3_eq(value, "headphones") || mp3_eq(value, "1") || mp3_eq(value, "bt")) {
            g_route = MOS_AUDIO_ROUTE_BT;
        }
    }
    if (GetSetting("mp3.folder", value, (int32_t)sizeof(value))) {
        char base[MP3_FOLDER_MAX];
        if (mp3_split_root(value, base, (int32_t)sizeof(base))) {
            mp3_copy(g_folder, (int32_t)sizeof(g_folder), value);
        }
    }
    if (GetSetting("mp3.track", value, (int32_t)sizeof(value))) {
        mp3_copy(g_saved_track, (int32_t)sizeof(g_saved_track), value);
    }
    if (GetSetting("mp3.position", value, (int32_t)sizeof(value))) {
        n = mp3_parse_int(value, 0);
        if (n > 0) {
            g_saved_position_ms = n * 1000;
        }
    }
}

static void ApplyAudioPreferences(void) {
    if (g_audio.has_volume) {
        (void)mp3_audio_volume(A, H, g_volume);
    }
    if (g_audio.has_route) {
        (void)mp3_audio_route(A, H, g_route);
    }
}

/* ------------------------------------------------------- session bridge */

static const char* SourceName(uint32_t source) {
    switch (source) {
        case MOS_AUDIO_SOURCE_MUSIC:
            return "Music";
        case MOS_AUDIO_SOURCE_BOOK:
            return "Audiobook";
        case MOS_AUDIO_SOURCE_VOICE:
            return "Voice note";
        default:
            return "Audio";
    }
}

static const char* SessionStateText(uint32_t state) {
    switch (state) {
        case MOS_AUDIO_PLAYBACK_PLAYING:
            return "Playing";
        case MOS_AUDIO_PLAYBACK_PAUSED:
            return "Paused";
        case MOS_AUDIO_PLAYBACK_STARTING:
            return "Starting";
        case MOS_AUDIO_PLAYBACK_ERROR:
            return "Error";
        default:
            return "Stopped";
    }
}

static bool SessionHost(void) {
    return g_audio.has_session;
}

/* Reads the service-owned queue snapshot. Failure clears it, so no stale
 * queue state is ever presented as live. */
static void RefreshQueueInfo(void) {
    mp3_queue_info_t q;
    if (!g_audio.has_queue || !mp3_audio_queue_info(A, H, &q)) {
        g_queue.source = 0;
        g_queue.count = 0;
        g_queue.index = 0;
        g_queue.valid = false;
        g_queue_valid = false;
        return;
    }
    g_queue = q;
    g_queue_valid = true;
}

/* True only for an active Music queue the service actually owns. */
static bool QueueMatchesMusic(void) {
    return g_audio.has_queue && g_queue_valid && g_queue.valid &&
           g_queue.source == MOS_AUDIO_SOURCE_MUSIC && g_queue.count > 0 &&
           g_queue.count <= MOS_AUDIO_QUEUE_MAX_ENTRIES && g_queue.index < g_queue.count;
}

static void QueueSetEnabled(void* button, int8_t* cache, bool enabled) {
    int8_t want = enabled ? 1 : 0;
    if (button == NULL || *cache == want) {
        return;
    }
    *cache = want;
    if (A != NULL && A->set_enabled != NULL) {
        A->set_enabled(H, button, enabled);
    }
}

/* Queue info drives the boundary state of Prev/Next. Without a matching
 * owned queue the buttons stay enabled for the open-album fallback. */
static void UpdateQueueButtons(void) {
    bool prev_on = true;
    bool next_on = true;
    if (!g_audio.has_queue || (g_prev_btn == NULL && g_next_btn == NULL)) {
        return;
    }
    if (QueueMatchesMusic()) {
        prev_on = g_queue.index > 0;
        next_on = g_queue.index + 1 < g_queue.count;
    }
    QueueSetEnabled(g_prev_btn, &g_prev_enabled, prev_on);
    QueueSetEnabled(g_next_btn, &g_next_enabled, next_on);
}

static bool QueueErrorLine(char* out, int32_t cap) {
    if (!QueueMatchesMusic()) {
        return false;
    }
    out[0] = '\0';
    mp3_append(out, cap, "Queue entry ");
    mp3_append_int(out, cap, (int32_t)g_queue.index + 1);
    mp3_append(out, cap, " of ");
    mp3_append_int(out, cap, (int32_t)g_queue.count);
    mp3_append(out, cap, " could not be played.");
    return true;
}

/* Fills the reusable queue input from the open album listing. Returns false
 * when the album is empty, too large or the selected track is not in it. */
static bool BuildAlbumQueue(int32_t start_index) {
    int32_t count = mp3_lib_file_count(&g_lib);
    if (count <= 0 || count > (int32_t)MOS_AUDIO_QUEUE_MAX_ENTRIES || start_index < 0 ||
        start_index >= count) {
        return false;
    }
    g_qbuild.struct_size = (uint32_t)sizeof(g_qbuild);
    g_qbuild.version = MOS_AUDIO_QUEUE_VERSION;
    g_qbuild.count = (uint32_t)count;
    g_qbuild.start_index = (uint32_t)start_index;
    g_qbuild.flags = 0;
    for (int32_t n = 0; n < count; ++n) {
        int32_t index = mp3_lib_file_at(&g_lib, n);
        if (index < 0) {
            return false;
        }
        mp3_lib_path(&g_lib, index, g_qbuild.paths[n], (int32_t)sizeof(g_qbuild.paths[n]));
        mp3_stem(g_lib.items[index].name, g_qbuild.titles[n],
                 (int32_t)sizeof(g_qbuild.titles[n]));
        if (g_qbuild.paths[n][0] == '\0') {
            return false;
        }
    }
    return true;
}

/* Best-effort clear after a failed queue start, so a replaced-but-unplayed
 * queue is never left behind. */
static void ClearMusicQueue(void) {
    if (!g_audio.has_queue) {
        return;
    }
    g_qbuild.struct_size = (uint32_t)sizeof(g_qbuild);
    g_qbuild.version = MOS_AUDIO_QUEUE_VERSION;
    g_qbuild.count = 0;
    g_qbuild.start_index = 0;
    g_qbuild.flags = 0;
    (void)mp3_audio_queue_set(A, H, &g_qbuild, (uint32_t)sizeof(g_qbuild),
                              MOS_AUDIO_SOURCE_MUSIC);
}

static bool ReadSession(mp3_session_t* out) {
    if (!SessionHost()) {
        return false;
    }
    return mp3_audio_session_info(A, H, out);
}

static void SetTrackTitleFromName(void) {
    mp3_stem(g_track_name, g_track_title, (int32_t)sizeof(g_track_title));
}

/* Copies a service snapshot into the render state. Returns true when the
 * snapshot was accepted. `auto_advance` is set only when a poll observes the
 * currently attached Music track finish; the caller then offers the next file
 * in the open album (the 0.1.0 behaviour, now only while Music is open). */
static bool UpdateFromSession(const mp3_session_t* s, bool from_tick, bool* auto_advance) {
    bool was_playing;
    bool was_other;
    if (s == NULL) {
        return false;
    }
    g_session = *s;
    g_session_valid = true;
    g_remembered = (s->flags & MOS_AUDIO_SESSION_FLAG_MUSIC_REMEMBERED) != 0;
    was_playing = (g_playback == PLAY_PLAYING || g_playback == PLAY_STARTING) && !g_other_source;
    was_other = g_other_source;
    if (s->volume >= 0 && s->volume <= 100) {
        g_volume = s->volume;
    }
    if (s->route == MOS_AUDIO_ROUTE_LOCAL || s->route == MOS_AUDIO_ROUTE_BT) {
        g_route = s->route;
    }

    if (s->source == MOS_AUDIO_SOURCE_MUSIC) {
        g_other_source = false;
        g_other_kind = 0;
        g_other_title[0] = '\0';
        if (s->path[0] != '\0') {
            mp3_copy(g_track_path, (int32_t)sizeof(g_track_path), s->path);
            mp3_copy(g_track_name, (int32_t)sizeof(g_track_name), mp3_basename(s->path));
            if (s->title[0] != '\0') {
                mp3_copy(g_track_title, (int32_t)sizeof(g_track_title), s->title);
            } else {
                SetTrackTitleFromName();
            }
            g_has_track = true;
        }
        g_position_ms = s->position_ms;
        if (s->duration_ms > 0) {
            g_duration_ms = s->duration_ms;
        }
        mp3_copy(g_error_text, (int32_t)sizeof(g_error_text), s->error);
        switch (s->state) {
            case MOS_AUDIO_PLAYBACK_STARTING:
                g_playback = PLAY_STARTING;
                g_user_stopped = false;
                break;
            case MOS_AUDIO_PLAYBACK_PLAYING:
                g_playback = PLAY_PLAYING;
                g_user_stopped = false;
                break;
            case MOS_AUDIO_PLAYBACK_PAUSED:
                g_playback = PLAY_PAUSED;
                break;
            case MOS_AUDIO_PLAYBACK_ERROR:
                g_playback = PLAY_ERROR;
                break;
            default:
                if ((s->flags & MOS_AUDIO_SESSION_FLAG_ENDED) != 0) {
                    g_playback = PLAY_ENDED;
                    if (g_duration_ms > 0) {
                        g_position_ms = g_duration_ms;
                    }
                    if (from_tick && was_playing && !g_user_stopped && auto_advance != NULL) {
                        *auto_advance = true;
                    }
                } else {
                    g_playback = PLAY_STOPPED;
                }
                break;
        }
        return true;
    }

    /* NONE or another source: Music is not the active track. */
    g_other_source = (s->source != MOS_AUDIO_SOURCE_NONE);
    g_other_kind = s->source;
    mp3_copy(g_other_title, (int32_t)sizeof(g_other_title), s->title);
    mp3_copy(g_error_text, (int32_t)sizeof(g_error_text), s->error);
    if (s->source == MOS_AUDIO_SOURCE_NONE) {
        if (!g_remembered) {
            g_playback = PLAY_STOPPED;
            g_position_ms = 0;
        }
        /* A remembered Music keeps the last local metadata; the service owns
         * the remembered path/position and exposes it only on restore. */
    } else {
        g_playback = PLAY_STOPPED;
    }
    (void)was_other;
    return true;
}

static bool RefreshSession(bool from_tick, bool* auto_advance) {
    mp3_session_t s;
    if (!ReadSession(&s)) {
        return false;
    }
    return UpdateFromSession(&s, from_tick, auto_advance);
}

/* --------------------------------------------------------------- ticker */

static void TickOnce(void);
static void StartTicker(void);
static void StopTicker(void);

static void TickerFn(void* arg) {
    int32_t gen = (int32_t)(intptr_t)arg;
    while (gen == g_tick_gen && !g_tick_stop) {
        for (int32_t i = 0; i < 4 && gen == g_tick_gen && !g_tick_stop; ++i) {
            if (A->sleep_ms != NULL) {
                A->sleep_ms(H, MP3_TICK_MS / 4u);
            }
        }
        if (gen != g_tick_gen || g_tick_stop) {
            break;
        }
        Lock();
        if (gen == g_tick_gen && !g_tick_stop) {
            TickOnce();
        }
        Unlock();
    }
    if (gen == g_tick_gen) {
        g_ticker_running = false;
    }
}

static void StopTicker(void) {
    g_tick_stop = true;
    g_ticker_running = false;
}

static void StartTicker(void) {
    if (g_ticker_running || !(g_audio.has_info || SessionHost())) {
        return;
    }
    if (A == NULL || (A->caps & MOS_CAP_TASKS) == 0 || !MOS_HAS_FIELD(A, task_spawn) ||
        A->task_spawn == NULL || A->sleep_ms == NULL) {
        return;
    }
    if (g_spawns >= 8) {
        return;
    }
    ++g_spawns;
    ++g_tick_gen;
    g_tick_stop = false;
    g_ticker_running = true;
    g_ticker = A->task_spawn(H, TickerFn, (void*)(intptr_t)g_tick_gen, "mp3tick", 4096, 1);
    if (g_ticker == NULL) {
        g_ticker_running = false;
    }
}

/* A service host keeps observing while Music, remembered Music or another
 * source owns the session (so a shell now-playing pause/resume is reflected).
 * Legacy hosts keep their old play-only ticker lifecycle. */
static void SyncTickerForSession(void) {
    bool want;
    if (!SessionHost()) {
        return;
    }
    want = g_other_source || g_remembered || g_playback == PLAY_PLAYING ||
           g_playback == PLAY_STARTING || g_playback == PLAY_PAUSED;
    if (want) {
        StartTicker();
    } else {
        StopTicker();
    }
}

/* ------------------------------------------------------------- transport */

static const char* StateText(void) {
    switch (g_playback) {
        case PLAY_PLAYING:
            return "Playing";
        case PLAY_STARTING:
            return "Starting";
        case PLAY_PAUSED:
            return "Paused";
        case PLAY_ENDED:
            return "Ended";
        case PLAY_ERROR:
            return "Error";
        default:
            return "Stopped";
    }
}

static void TimeText(char* out, int32_t cap) {
    char pos[24];
    char dur[24];
    out[0] = '\0';
    if (!g_audio.has_info && !SessionHost() && g_position_ms == 0) {
        mp3_copy(out, cap, "--:-- / --:--");
        return;
    }
    mp3_format_time(g_position_ms, pos, (int32_t)sizeof(pos));
    if (g_duration_ms > 0) {
        mp3_format_time(g_duration_ms, dur, (int32_t)sizeof(dur));
    } else {
        mp3_copy(dur, (int32_t)sizeof(dur), "--:--");
    }
    mp3_append(out, cap, pos);
    mp3_append(out, cap, " / ");
    mp3_append(out, cap, dur);
}

static const char* PlayText(void) {
    if (g_playback == PLAY_PLAYING || g_playback == PLAY_STARTING) {
        return "Pause";
    }
    if (g_playback == PLAY_PAUSED) {
        return "Resume";
    }
    return "Play";
}

static const char* RouteText(void) {
    return g_route == MOS_AUDIO_ROUTE_BT ? "Headphones" : "Speaker";
}

static void ShowLibrary(void);
static void ShowNowPlaying(uint32_t mode);
static void ShowSettings(void);
static void ShowError(const char* title, const char* line1, const char* line2,
                      const char* detail, int32_t retry_kind, bool offer_next, bool offer_back);
static void StartTrack(const char* path, bool show_player);
static void ShowPlaybackError(void);

static void DrawProgress(void) {
    int32_t w;
    if (g_progress == NULL || A->canvas_clear == NULL) {
        return;
    }
    A->canvas_clear(H, g_progress, 255);
    w = g_progress_width > 0 ? g_progress_width : W - 2 * MARGIN;
    if (A->canvas_line != NULL) {
        A->canvas_line(H, g_progress, 0, 13, w, 13, 0);
    }
    if (g_duration_ms > 0 && A->canvas_rect != NULL) {
        uint64_t span = ((uint64_t)w * (uint64_t)g_position_ms) / (uint64_t)g_duration_ms;
        int32_t filled = (int32_t)span;
        if (filled > w) {
            filled = w;
        }
        if (filled > 0) {
            mos_rect_t bar = {0, 9, filled, 9};
            A->canvas_rect(H, g_progress, bar, 0, 0, true);
        }
    }
}

static void UpdateNowPlaying(bool full, uint32_t mode) {
    char text[96];
    char value[32];
    SetCached(g_state_label, g_cache_state, (int32_t)sizeof(g_cache_state), StateText());
    TimeText(text, (int32_t)sizeof(text));
    SetCached(g_time_label, g_cache_time, (int32_t)sizeof(g_cache_time), text);
    SetCached(g_play_btn, g_cache_play, (int32_t)sizeof(g_cache_play), PlayText());
    SetCached(g_route_btn, g_cache_route, (int32_t)sizeof(g_cache_route), RouteText());
    value[0] = '\0';
    mp3_append_int(value, (int32_t)sizeof(value), g_volume);
    SetCached(g_volume_label, g_cache_volume, (int32_t)sizeof(g_cache_volume), value);
    DrawProgress();
    UpdateQueueButtons();
    Refresh(full ? mode : MOS_REFRESH_PARTIAL);
    if (g_progress != NULL && A->canvas_commit != NULL) {
        A->canvas_commit(H, g_progress);
    }
}

static void UpdateSettingsVolume(void) {
    char value[32];
    value[0] = '\0';
    mp3_append_int(value, (int32_t)sizeof(value), g_volume);
    SetCached(g_set_volume_label, g_cache_set_volume, (int32_t)sizeof(g_cache_set_volume), value);
    Refresh(MOS_REFRESH_PARTIAL);
}

static void UpdateSettingsRoute(void) {
    mos_style_t style;
    style.font_size = FONT_UI;
    style.align = MOS_ALIGN_CENTER;
    style.radius = -1;
    style.border = 0;
    if (A->set_style != NULL) {
        if (g_set_speaker_btn != NULL) {
            style.filled = g_route == MOS_AUDIO_ROUTE_LOCAL;
            A->set_style(H, g_set_speaker_btn, &style);
        }
        if (g_set_headphones_btn != NULL) {
            style.filled = g_route == MOS_AUDIO_ROUTE_BT;
            A->set_style(H, g_set_headphones_btn, &style);
        }
    }
    if (A->invalidate != NULL) {
        if (g_set_speaker_btn != NULL) {
            A->invalidate(H, g_set_speaker_btn);
        }
        if (g_set_headphones_btn != NULL) {
            A->invalidate(H, g_set_headphones_btn);
        }
    }
    Refresh(MOS_REFRESH_PARTIAL);
}

static void ApplyVolume(int32_t value) {
    int32_t rc;
    if (!g_audio.has_volume) {
        Toast("Volume is not supported by this firmware");
        return;
    }
    if (value < 0) {
        value = 0;
    } else if (value > 100) {
        value = 100;
    }
    rc = mp3_audio_volume(A, H, value);
    if (rc != MOS_OK) {
        Toast(mp3_audio_error_text(rc));
        return;
    }
    g_volume = value;
    SaveSettings();
}

static void ApplyRoute(uint32_t route) {
    int32_t rc;
    if (!g_audio.has_route) {
        Toast("Output switching is not supported by this firmware");
        return;
    }
    if (route != MOS_AUDIO_ROUTE_BT) {
        route = MOS_AUDIO_ROUTE_LOCAL;
    }
    rc = mp3_audio_route(A, H, route);
    if (rc != MOS_OK) {
        Toast(mp3_audio_error_text(rc));
        return;
    }
    g_route = route;
    SaveSettings();
}

static void SeekBy(int32_t delta_ms) {
    int64_t target;
    uint32_t old_position;
    int32_t rc;
    if (!g_has_track) {
        Toast("Choose a track in the library");
        return;
    }
    if (!g_audio.has_seek) {
        Toast("Seeking is not supported by this firmware");
        return;
    }
    if (g_other_source) {
        Toast("Another audio source is playing");
        return;
    }
    target = (int64_t)g_position_ms + delta_ms;
    if (target < 0) {
        target = 0;
    }
    if (g_duration_ms > 0 && target > (int64_t)g_duration_ms) {
        target = g_duration_ms;
    }
    old_position = g_position_ms;
    if (g_playback == PLAY_STOPPED || g_playback == PLAY_ENDED) {
        /* Nothing is open: move the saved start position; Play seeks there. */
        g_position_ms = (uint32_t)target;
        SaveSettings();
        if (g_screen == SCR_NOW) {
            UpdateNowPlaying(false, MOS_REFRESH_PARTIAL);
        }
        return;
    }
    if (SessionHost()) {
        /* The service owns the position. A failed seek leaves the displayed
         * position alone; a successful one is read back from the snapshot. */
        rc = mp3_audio_seek(A, H, (uint32_t)target);
        if (rc != MOS_OK) {
            Toast(mp3_audio_error_text(rc));
            return;
        }
        (void)RefreshSession(false, NULL);
        if (g_playback == PLAY_ERROR) {
            StopTicker();
            SaveSettings();
            ShowError("Playback error", "The decoder could not play this file.",
                      g_error_text[0] != '\0' ? g_error_text : "The position could not be changed.",
                      g_track_path, RETRY_PLAY, true, true);
            return;
        }
        SaveSettings();
        if (g_screen == SCR_NOW) {
            UpdateNowPlaying(false, MOS_REFRESH_PARTIAL);
        }
        return;
    }
    /* Legacy host: optimistic move with rollback on failure. */
    g_position_ms = (uint32_t)target;
    rc = mp3_audio_seek(A, H, g_position_ms);
    if (rc != MOS_OK) {
        g_position_ms = old_position;
        Toast(mp3_audio_error_text(rc));
        return;
    }
    SaveSettings();
    if (g_screen == SCR_NOW) {
        UpdateNowPlaying(false, MOS_REFRESH_PARTIAL);
    }
}

static bool NextTrack(int32_t delta, bool show_player) {
    int32_t files = mp3_lib_file_count(&g_lib);
    int32_t index;
    int32_t next;
    if (files <= 0) {
        Toast("No tracks in this folder");
        return false;
    }
    index = mp3_lib_file_index(&g_lib, g_track_name);
    if (index < 0) {
        Toast("This track is not in the open folder");
        return false;
    }
    next = index + delta;
    while (next < 0) {
        next += files;
    }
    while (next >= files) {
        next -= files;
    }
    index = mp3_lib_file_at(&g_lib, next);
    if (index >= 0) {
        char path[MP3_PATH_MAX];
        mp3_lib_path(&g_lib, index, path, (int32_t)sizeof(path));
        StartTrack(path, show_player);
        return true;
    }
    return false;
}

/* Next/Previous: use the service-owned queue when a matching active Music
 * queue exists (the service moves the index and owns EOF); otherwise keep
 * the accepted open-album wrap-around fallback. */
static void TransportNextPrev(int32_t delta) {
    bool next = delta > 0;
    int32_t rc;
    char prev_path[MP3_PATH_MAX];
    if (g_other_source) {
        Toast("Another audio source is playing");
        return;
    }
    if (g_audio.has_queue) {
        RefreshQueueInfo();
    }
    if (!(g_audio.has_queue && QueueMatchesMusic())) {
        NextTrack(delta, true);
        return;
    }
    mp3_copy(prev_path, (int32_t)sizeof(prev_path), g_track_path);
    rc = next ? mp3_audio_next(A, H) : mp3_audio_prev(A, H);
    if (rc != MOS_OK) {
        if (rc == MOS_ERR_INVALID) {
            Toast(next ? "Already at the last queued track." : "Already at the first queued track.");
        } else {
            Toast(mp3_audio_error_text(rc));
        }
        RefreshQueueInfo();
        SyncTickerForSession();
        if (rc == MOS_ERR_UNSUPPORTED) {
            NextTrack(delta, true); /* queue vanished: accepted album fallback */
            return;
        }
        if (g_screen == SCR_NOW) {
            UpdateQueueButtons();
        }
        return;
    }
    /* Accepted: observed STARTING, never fake PLAYING. */
    g_error_text[0] = '\0';
    g_user_stopped = false;
    RefreshQueueInfo();
    (void)RefreshSession(false, NULL);
    if (g_playback == PLAY_ERROR) {
        ShowPlaybackError();
        return;
    }
    SaveSettings();
    SyncTickerForSession();
    if (g_screen == SCR_NOW) {
        if (!mp3_eq(prev_path, g_track_path)) {
            ShowNowPlaying(MOS_REFRESH_FULL);
        } else {
            UpdateNowPlaying(false, MOS_REFRESH_PARTIAL);
        }
    } else if (g_screen == SCR_LIBRARY && !mp3_eq(prev_path, g_track_path)) {
        ShowLibrary();
    }
}

static void PollInfoQuiet(void) {
    mp3_snapshot_t snap;
    if (!g_audio.has_info) {
        return;
    }
    if (!mp3_audio_info(A, H, &snap) || !snap.valid) {
        return;
    }
    g_position_ms = snap.position_ms;
    if (snap.duration_ms > 0) {
        g_duration_ms = snap.duration_ms;
    }
    if (snap.volume >= 0 && snap.volume <= 100) {
        g_volume = snap.volume;
    }
    if (snap.route == MOS_AUDIO_ROUTE_LOCAL || snap.route == MOS_AUDIO_ROUTE_BT) {
        g_route = snap.route;
    }
    if (snap.state == MOS_AUDIO_PLAYING) {
        g_playback = PLAY_PLAYING;
    } else if (snap.state == MOS_AUDIO_PAUSED) {
        g_playback = PLAY_PAUSED;
    }
}

static void ShowPlaybackError(void) {
    char line[96];
    StopTicker();
    SaveSettings();
    ShowError("Playback error",
              QueueErrorLine(line, (int32_t)sizeof(line)) ? line
                                                          : "The decoder could not play this file.",
              g_error_text[0] != '\0' ? g_error_text : g_track_path, g_track_path, RETRY_PLAY, true,
              true);
}

static void PlayCurrent(void) {
    int32_t rc;
    if (!g_has_track) {
        Toast("Choose a track in the library");
        return;
    }
    if (!g_audio.available) {
        ShowError("Audio unavailable", g_audio.reason, "The library is still readable.",
                  g_track_path, RETRY_NONE, false, true);
        return;
    }
    if (SessionHost()) {
        uint32_t previous_position = g_position_ms;
        bool queued_restart;
        RefreshQueueInfo();
        queued_restart = g_audio.has_queue && QueueMatchesMusic();
        if (g_playback == PLAY_ENDED || g_playback == PLAY_ERROR) {
            g_position_ms = 0;
        }
        if (queued_restart) {
            /* The owned queue is still active: restart its current entry so
             * the queue (and its EOF/next/prev) survives. */
            rc = mp3_audio_queue_start(A, H, MOS_AUDIO_SOURCE_MUSIC, g_queue.index);
            if (rc != MOS_OK) {
                RefreshQueueInfo();
                if (rc == MOS_ERR_UNSUPPORTED || rc == MOS_ERR_INVALID) {
                    queued_restart = false;
                }
            }
        }
        if (!queued_restart) {
            /* Direct single-track play: the service clears that source's
             * queue by contract. */
            rc = mp3_audio_session_play(A, H, g_track_path, g_track_title,
                                        MOS_AUDIO_SOURCE_MUSIC, 0);
        }
        if (rc != MOS_OK) {
            /* Keep the last observed session; a failed request must not
             * pretend the previous track stopped or errored. */
            g_position_ms = previous_position;
            RefreshQueueInfo();
            ShowError("Cannot play", mp3_audio_error_text(rc), "", g_track_path, RETRY_PLAY, true, true);
            return;
        }
        /* Accepted but not acknowledged: STARTING, never fake PLAYING. */
        g_playback = PLAY_STARTING;
        g_error_text[0] = '\0';
        g_user_stopped = false;
        if (!queued_restart && g_position_ms > 0 && g_audio.has_seek) {
            int32_t seek_rc = mp3_audio_seek(A, H, g_position_ms);
            if (seek_rc != MOS_OK) {
                Toast(mp3_audio_error_text(seek_rc));
            }
        }
        RefreshQueueInfo();
        (void)RefreshSession(false, NULL);
        if (g_playback == PLAY_ERROR) {
            ShowPlaybackError();
            return;
        }
        SaveSettings();
        SyncTickerForSession();
        if (g_screen == SCR_NOW) {
            UpdateNowPlaying(false, MOS_REFRESH_PARTIAL);
        } else {
            ShowNowPlaying(MOS_REFRESH_FULL);
        }
        return;
    }
    rc = mp3_audio_play(A, H, g_track_path);
    if (rc != MOS_OK) {
        ShowError("Cannot play", mp3_audio_error_text(rc), "", g_track_path, RETRY_PLAY, true, true);
        return;
    }
    ApplyAudioPreferences();
    if (g_position_ms > 0 && g_audio.has_seek) {
        (void)mp3_audio_seek(A, H, g_position_ms);
    }
    PollInfoQuiet();
    g_playback = PLAY_PLAYING;
    g_user_stopped = false;
    SaveSettings();
    StartTicker();
    if (g_screen == SCR_NOW) {
        UpdateNowPlaying(false, MOS_REFRESH_PARTIAL);
    } else {
        ShowNowPlaying(MOS_REFRESH_FULL);
    }
}

static void StartTrack(const char* path, bool show_player) {
    bool opened;
    int32_t rc;
    bool prev_has_track = g_has_track;
    bool prev_other = g_other_source;
    bool prev_remembered = g_remembered;
    bool prev_user_stopped = g_user_stopped;
    int32_t prev_playback = g_playback;
    uint32_t prev_position = g_position_ms;
    uint32_t prev_duration = g_duration_ms;
    uint32_t prev_other_kind = g_other_kind;
    char prev_track_path[MP3_PATH_MAX];
    char prev_track_name[MP3_NAME_MAX];
    char prev_track_title[MP3_TITLE_MAX];
    char prev_other_title[MOS_AUDIO_SESSION_TITLE_MAX + 1];
    char prev_error[MOS_AUDIO_SESSION_ERROR_MAX + 1];
    if (path == NULL || path[0] == '\0') {
        return;
    }
    mp3_copy(prev_track_path, (int32_t)sizeof(prev_track_path), g_track_path);
    mp3_copy(prev_track_name, (int32_t)sizeof(prev_track_name), g_track_name);
    mp3_copy(prev_track_title, (int32_t)sizeof(prev_track_title), g_track_title);
    mp3_copy(prev_other_title, (int32_t)sizeof(prev_other_title), g_other_title);
    mp3_copy(prev_error, (int32_t)sizeof(prev_error), g_error_text);
    if (!g_audio.available) {
        ShowError("Audio unavailable", g_audio.reason, "The library is still readable.", path,
                  RETRY_NONE, false, true);
        return;
    }
    opened = true;
    if (A->file_open != NULL) {
        void* file = A->file_open(H, path, MOS_FILE_READ);
        opened = file != NULL;
        if (file != NULL && A->file_close != NULL) {
            A->file_close(H, file);
        }
    }
    if (!opened) {
        ShowError("File not found", "The track is no longer on the card.", "Insert the card or pick another track.",
                  path, RETRY_PLAY, true, true);
        return;
    }
    if (g_has_track) {
        SaveSettings();
    }
    mp3_copy(g_track_path, (int32_t)sizeof(g_track_path), path);
    mp3_copy(g_track_name, (int32_t)sizeof(g_track_name), mp3_basename(path));
    SetTrackTitleFromName();
    g_has_track = true;
    g_position_ms = 0;
    g_duration_ms = 0;
    g_playback = PLAY_STOPPED;
    g_user_stopped = false;
    g_error_text[0] = '\0';
    g_queue_fallback = false;
    g_queue_fallback_count = 0;

    if (SessionHost()) {
        int32_t rc = MOS_OK;
        bool queued = false;
        bool queue_failed = false;
        if (g_audio.has_queue) {
            int32_t files = mp3_lib_file_count(&g_lib);
            int32_t start_index = mp3_lib_file_index(&g_lib, g_track_name);
            if (files > (int32_t)MOS_AUDIO_QUEUE_MAX_ENTRIES) {
                /* No silent truncation: play this one track directly and say
                 * so in the toast and the player hint. */
                g_queue_fallback = true;
                g_queue_fallback_count = files;
            } else if (files > 0 && start_index >= 0 && BuildAlbumQueue(start_index)) {
                rc = mp3_audio_queue_set(A, H, &g_qbuild, (uint32_t)sizeof(g_qbuild),
                                         MOS_AUDIO_SOURCE_MUSIC);
                if (rc == MOS_OK) {
                    rc = mp3_audio_queue_start(A, H, MOS_AUDIO_SOURCE_MUSIC,
                                               (uint32_t)start_index);
                    if (rc == MOS_OK) {
                        queued = true;
                    }
                }
                if (!queued) {
                    queue_failed = true;
                    ClearMusicQueue();
                }
            } else {
                g_queue_fallback = true;
            }
        }
        if (!queued) {
            if (g_audio.has_queue) {
                g_queue_fallback = true;
            }
            /* Fallback (old host, >16 album, or failed queue set/start): the
             * direct single-track play clears that source's queue. */
            rc = mp3_audio_session_play(A, H, g_track_path, g_track_title,
                                        MOS_AUDIO_SOURCE_MUSIC, 0);
        }
        if (rc != MOS_OK) {
            mp3_session_t check;
            /* A rejected request leaves the service session untouched. Put the
             * last observed state back, then re-read the service for truth. */
            g_has_track = prev_has_track;
            g_other_source = prev_other;
            g_remembered = prev_remembered;
            g_other_kind = prev_other_kind;
            g_user_stopped = prev_user_stopped;
            g_playback = prev_playback;
            g_position_ms = prev_position;
            g_duration_ms = prev_duration;
            mp3_copy(g_track_path, (int32_t)sizeof(g_track_path), prev_track_path);
            mp3_copy(g_track_name, (int32_t)sizeof(g_track_name), prev_track_name);
            mp3_copy(g_track_title, (int32_t)sizeof(g_track_title), prev_track_title);
            mp3_copy(g_other_title, (int32_t)sizeof(g_other_title), prev_other_title);
            mp3_copy(g_error_text, (int32_t)sizeof(g_error_text), prev_error);
            if (ReadSession(&check) &&
                (check.source != MOS_AUDIO_SOURCE_NONE ||
                 (check.flags & MOS_AUDIO_SESSION_FLAG_MUSIC_REMEMBERED) != 0)) {
                (void)UpdateFromSession(&check, false, NULL);
            }
            RefreshQueueInfo();
            StopTicker();
            ShowError("Cannot play", mp3_audio_error_text(rc), "", path, RETRY_PLAY, true, true);
            return;
        }
        g_playback = PLAY_STARTING;
        RefreshQueueInfo();
        (void)RefreshSession(false, NULL);
        if (g_playback == PLAY_ERROR) {
            ShowPlaybackError();
            return;
        }
        SaveSettings();
        SyncTickerForSession();
        if (queue_failed) {
            Toast("Queue unavailable - playing one track only");
        } else if (g_queue_fallback_count > (int32_t)MOS_AUDIO_QUEUE_MAX_ENTRIES) {
            char note[96];
            note[0] = '\0';
            mp3_append(note, (int32_t)sizeof(note), "Album has ");
            mp3_append_int(note, (int32_t)sizeof(note), g_queue_fallback_count);
            mp3_append(note, (int32_t)sizeof(note),
                       " tracks; queue limit is 16 - playing one track only");
            Toast(note);
        }
        if (show_player || g_screen == SCR_NOW) {
            ShowNowPlaying(MOS_REFRESH_FULL);
        }
        return;
    }

    rc = mp3_audio_play(A, H, g_track_path);
    if (rc != MOS_OK) {
        g_playback = PLAY_ERROR;
        ShowError("Cannot play", mp3_audio_error_text(rc), "", g_track_path, RETRY_PLAY, true, true);
        return;
    }
    ApplyAudioPreferences();
    PollInfoQuiet();
    g_playback = PLAY_PLAYING;
    SaveSettings();
    StartTicker();
    if (show_player || g_screen == SCR_NOW) {
        ShowNowPlaying(MOS_REFRESH_FULL);
    }
}

/* ------------------------------------------------------------- callbacks */

static void OnLibraryRow(void* widget, mos_event_t event, void* data, void* context) {
    int32_t row;
    int32_t index;
    (void)widget;
    (void)context;
    if (event != MOS_EVENT_CLICK || data == NULL) {
        return;
    }
    Lock();
    row = *(const int32_t*)data;
    index = g_page * g_page_rows + row;
    if (index >= 0 && index < g_lib.count) {
        const mp3_entry_t* entry = &g_lib.items[index];
        if (entry->kind == MP3_ENTRY_DIR) {
            char next[MP3_FOLDER_MAX];
            mp3_join(next, (int32_t)sizeof(next), g_lib.folder, entry->name);
            mp3_copy(g_folder, (int32_t)sizeof(g_folder), next);
            g_page = 0;
            SaveSettings();
            ShowLibrary();
        } else {
            char path[MP3_PATH_MAX];
            mp3_lib_path(&g_lib, index, path, (int32_t)sizeof(path));
            StartTrack(path, true);
        }
    }
    Unlock();
}

static void OnFolderUp(void* widget, mos_event_t event, void* data, void* context) {
    char base[MP3_FOLDER_MAX];
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    if (mp3_split_root(g_lib.folder, base, (int32_t)sizeof(base))) {
        mp3_copy(g_folder, (int32_t)sizeof(g_folder), base);
        g_page = 0;
        SaveSettings();
        ShowLibrary();
    }
    Unlock();
}

static void OnPagePrev(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    if (g_page > 0) {
        --g_page;
        ShowLibrary();
    }
    Unlock();
}

static void OnPageNext(void* widget, mos_event_t event, void* data, void* context) {
    int32_t pages;
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    pages = (g_lib.count + g_page_rows - 1) / g_page_rows;
    if (g_page + 1 < pages) {
        ++g_page;
        ShowLibrary();
    }
    Unlock();
}

static void OnRefresh(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    ShowLibrary();
    Unlock();
}

static void OnOpenSettings(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    ShowSettings();
    Unlock();
}

static void OnOpenNowPlaying(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    if (g_has_track || g_remembered || g_other_source) {
        ShowNowPlaying(MOS_REFRESH_FULL);
    } else {
        Toast("Choose a track first");
    }
    Unlock();
}

static void OnRestoreMusic(void* widget, mos_event_t event, void* data, void* context) {
    int32_t rc;
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    if (!g_audio.has_session || !g_audio.has_restore) {
        Toast("Restoring Music is not supported by this firmware");
        Unlock();
        return;
    }
    rc = mp3_audio_restore_music(A, H);
    if (rc != MOS_OK) {
        Toast(mp3_audio_error_text(rc));
        Unlock();
        return;
    }
    RefreshQueueInfo();
    (void)RefreshSession(false, NULL);
    SyncTickerForSession();
    if (g_screen == SCR_NOW) {
        ShowNowPlaying(MOS_REFRESH_FULL);
    } else if (g_screen == SCR_LIBRARY) {
        ShowLibrary();
    }
    Unlock();
}

static void OnBackToLibrary(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    SaveSettings();
    ShowLibrary();
    Unlock();
}

static void TogglePlayPause(void) {
    int32_t rc;
    if (!g_has_track) {
        Toast("Choose a track in the library");
        return;
    }
    if (g_other_source) {
        Toast("Another audio source is playing");
        return;
    }
    if (g_playback == PLAY_PLAYING || g_playback == PLAY_STARTING) {
        if (!g_audio.has_pause) {
            Toast("Pause is not supported by this firmware");
            return;
        }
        rc = mp3_audio_pause(A, H);
        if (rc != MOS_OK) {
            Toast(mp3_audio_error_text(rc));
            return;
        }
        if (SessionHost()) {
            if (!RefreshSession(false, NULL)) {
                g_playback = PLAY_PAUSED;
            }
            SyncTickerForSession();
        } else {
            g_playback = PLAY_PAUSED;
            StopTicker();
        }
        SaveSettings();
        UpdateNowPlaying(false, MOS_REFRESH_PARTIAL);
    } else if (g_playback == PLAY_PAUSED) {
        if (!g_audio.has_resume) {
            Toast("Resume is not supported by this firmware");
            return;
        }
        rc = mp3_audio_resume(A, H);
        if (rc != MOS_OK) {
            Toast(mp3_audio_error_text(rc));
            return;
        }
        if (SessionHost()) {
            if (!RefreshSession(false, NULL)) {
                g_playback = PLAY_PLAYING;
            }
            SyncTickerForSession();
        } else {
            g_playback = PLAY_PLAYING;
            StartTicker();
        }
        g_user_stopped = false;
        SaveSettings();
        UpdateNowPlaying(false, MOS_REFRESH_PARTIAL);
    } else {
        PlayCurrent();
    }
}

static void OnPlayPause(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    TogglePlayPause();
    Unlock();
}

static void OnStop(void* widget, mos_event_t event, void* data, void* context) {
    int32_t rc;
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    if (g_other_source) {
        Toast("Another audio source is playing");
        Unlock();
        return;
    }
    if (!g_audio.has_stop) {
        Toast("Stop is not supported by this firmware");
        Unlock();
        return;
    }
    rc = mp3_audio_stop(A, H);
    if (rc != MOS_OK) {
        Toast(mp3_audio_error_text(rc));
        Unlock();
        return;
    }
    if (SessionHost()) {
        if (!RefreshSession(false, NULL)) {
            g_playback = PLAY_STOPPED;
            g_position_ms = 0;
        }
    } else {
        g_playback = PLAY_STOPPED;
        g_position_ms = 0;
    }
    RefreshQueueInfo();
    g_user_stopped = true;
    g_error_text[0] = '\0';
    StopTicker();
    SaveSettings();
    UpdateNowPlaying(false, MOS_REFRESH_PARTIAL);
    Unlock();
}

static void OnSeekBack(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    SeekBy(-(int32_t)MP3_SEEK_STEP_MS);
    Unlock();
}

static void OnSeekForward(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    SeekBy((int32_t)MP3_SEEK_STEP_MS);
    Unlock();
}

static void OnPrev(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    TransportNextPrev(-1);
    Unlock();
}

static void OnNext(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    TransportNextPrev(1);
    Unlock();
}

static void OnVolumeDown(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    ApplyVolume(g_volume - MP3_VOLUME_STEP);
    UpdateNowPlaying(false, MOS_REFRESH_PARTIAL);
    Unlock();
}

static void OnVolumeUp(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    ApplyVolume(g_volume + MP3_VOLUME_STEP);
    UpdateNowPlaying(false, MOS_REFRESH_PARTIAL);
    Unlock();
}

static void OnRouteToggle(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    ApplyRoute(g_route == MOS_AUDIO_ROUTE_BT ? MOS_AUDIO_ROUTE_LOCAL : MOS_AUDIO_ROUTE_BT);
    UpdateNowPlaying(false, MOS_REFRESH_PARTIAL);
    Unlock();
}

static void OnSettingsRoute(void* widget, mos_event_t event, void* data, void* context) {
    intptr_t route = (intptr_t)context;
    (void)widget;
    (void)data;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    ApplyRoute((uint32_t)route);
    UpdateSettingsRoute();
    Unlock();
}

static void OnSettingsVolumeDown(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    ApplyVolume(g_volume - MP3_VOLUME_STEP);
    UpdateSettingsVolume();
    Unlock();
}

static void OnSettingsVolumeUp(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    ApplyVolume(g_volume + MP3_VOLUME_STEP);
    UpdateSettingsVolume();
    Unlock();
}

static void OnErrorBack(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    ShowLibrary();
    SyncTickerForSession();
    Unlock();
}

static void OnErrorRetry(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    if (g_retry_kind == RETRY_PLAY && g_retry_path[0] != '\0') {
        StartTrack(g_retry_path, true);
    } else if (g_retry_kind == RETRY_LIBRARY) {
        ShowLibrary();
    }
    Unlock();
}

static void OnErrorNext(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    NextTrack(1, true);
    Unlock();
}

static void OnNowEvent(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if (event == MOS_EVENT_KEY && data != NULL) {
        const mos_key_event_t* key = (const mos_key_event_t*)data;
        Lock();
        switch (key->key) {
            case MOS_KEY_LEFT:
                SeekBy(-(int32_t)MP3_SEEK_STEP_MS);
                break;
            case MOS_KEY_RIGHT:
                SeekBy((int32_t)MP3_SEEK_STEP_MS);
                break;
            case MOS_KEY_UP:
                ApplyVolume(g_volume + MP3_VOLUME_STEP);
                UpdateNowPlaying(false, MOS_REFRESH_PARTIAL);
                break;
            case MOS_KEY_DOWN:
                ApplyVolume(g_volume - MP3_VOLUME_STEP);
                UpdateNowPlaying(false, MOS_REFRESH_PARTIAL);
                break;
            case MOS_KEY_ENTER:
                TogglePlayPause();
                break;
            case MOS_KEY_ESC:
                SaveSettings();
                ShowLibrary();
                break;
            default:
                break;
        }
        Unlock();
    }
}

/* --------------------------------------------------------------- library */

static void BuildLibraryList(void) {
    int32_t first = g_page * g_page_rows;
    int32_t last = first + g_page_rows;
    int32_t list_y = g_audio.available ? LIB_LIST_Y : LIB_LIST_Y_BANNER;
    mos_rect_t list_rect = {MARGIN, list_y, W - 2 * MARGIN, LIB_LIST_BOTTOM - list_y};
    void* list;

    if (last > g_lib.count) {
        last = g_lib.count;
    }
    list = A->list != NULL ? A->list(H, ROOT, list_rect, OnLibraryRow, NULL) : NULL;
    Track(list);
    if (list == NULL) {
        return;
    }
    for (int32_t i = first; i < last; ++i) {
        char row[MP3_NAME_MAX + 48];
        char size[16];
        const mp3_entry_t* entry = &g_lib.items[i];
        row[0] = '\0';
        mp3_append(row, (int32_t)sizeof(row), entry->name);
        mp3_append_ch(row, (int32_t)sizeof(row), '\n');
        if (entry->kind == MP3_ENTRY_DIR) {
            mp3_append(row, (int32_t)sizeof(row), "album - tap to open");
        } else {
            mp3_format_size(entry->size, size, (int32_t)sizeof(size));
            mp3_append(row, (int32_t)sizeof(row), size);
        }
        if (A->list_row_add != NULL) {
            (void)A->list_row_add(H, list, row);
        }
    }
    if (g_lib.truncated) {
        LabelAt(MARGIN, LIB_LIST_BOTTOM - 24, W - 2 * MARGIN, 22, "Showing the first 64 items.",
                FONT_SMALL);
    }
}

static void ShowLibrary(void) {
    char subtitle[288];
    char banner[MP3_PATH_MAX + 96];
    char extra[MP3_TITLE_MAX + 64];
    int32_t pages;

    DestroyWidgets();
    g_screen = SCR_LIBRARY;

    (void)mp3_lib_scan(A, H, &g_lib, g_folder);
    if (!g_lib.ok) {
        ShowError("Cannot read music", "Neither user/music nor the app's music/ folder could be read.",
                  "Insert the card, then try again.", g_folder, RETRY_LIBRARY, false, false);
        return;
    }
    mp3_copy(g_folder, (int32_t)sizeof(g_folder), g_lib.folder);
    pages = (g_lib.count + g_page_rows - 1) / g_page_rows;
    if (pages < 1) {
        pages = 1;
    }
    if (g_page >= pages) {
        g_page = pages - 1;
    }
    if (g_page < 0) {
        g_page = 0;
    }

    LabelAt(MARGIN, LIB_TITLE_Y, W - 2 * MARGIN, 46, "Music", FONT_TITLE);
    if (mp3_depth(g_lib.folder) > 0) {
        ButtonAt(W - MARGIN - 100, LIB_TITLE_Y, 100, 44, "Up", OnFolderUp, NULL, false);
    }

    subtitle[0] = '\0';
    if (mp3_depth(g_lib.folder) > 0) {
        mp3_append(subtitle, (int32_t)sizeof(subtitle), "Album  ");
        mp3_append(subtitle, (int32_t)sizeof(subtitle), mp3_basename(g_lib.folder));
        if (!g_lib.user_area) {
            mp3_append(subtitle, (int32_t)sizeof(subtitle), "  (app folder)");
        }
    } else {
        mp3_append(subtitle, (int32_t)sizeof(subtitle), g_lib.folder);
        if (!g_lib.user_area) {
            mp3_append(subtitle, (int32_t)sizeof(subtitle), "  (app folder)");
        }
    }
    mp3_append(subtitle, (int32_t)sizeof(subtitle), "  -  ");
    mp3_append_int(subtitle, (int32_t)sizeof(subtitle), mp3_lib_file_count(&g_lib));
    mp3_append(subtitle, (int32_t)sizeof(subtitle),
               mp3_lib_file_count(&g_lib) == 1 ? " track" : " tracks");
    if (g_lib.count > 0 && pages > 1) {
        mp3_append(subtitle, (int32_t)sizeof(subtitle), "  -  page ");
        mp3_append_int(subtitle, (int32_t)sizeof(subtitle), g_page + 1);
        mp3_append_ch(subtitle, (int32_t)sizeof(subtitle), '/');
        mp3_append_int(subtitle, (int32_t)sizeof(subtitle), pages);
    }
    {
        char fitted[288];
        FitText(subtitle, g_font_small, FONT_SMALL, W - 2 * MARGIN, fitted,
                (int32_t)sizeof(fitted));
        LabelAt(MARGIN, LIB_SUB_Y, W - 2 * MARGIN, 26, fitted, FONT_SMALL);
    }

    if (!g_audio.available) {
        banner[0] = '\0';
        mp3_append(banner, (int32_t)sizeof(banner), "Audio unavailable - ");
        mp3_append(banner, (int32_t)sizeof(banner), g_audio.reason != NULL ? g_audio.reason : "");
        {
            char fitted[MP3_PATH_MAX + 48];
            FitText(banner, g_font_small, FONT_SMALL, W - 2 * MARGIN, fitted,
                    (int32_t)sizeof(fitted));
            LabelAt(MARGIN, LIB_BANNER_Y, W - 2 * MARGIN, 26, fitted, FONT_SMALL);
        }
    } else if (g_other_source) {
        extra[0] = '\0';
        mp3_append(extra, (int32_t)sizeof(extra), SourceName(g_other_kind));
        mp3_append_ch(extra, (int32_t)sizeof(extra), ' ');
        mp3_append(extra, (int32_t)sizeof(extra), SessionStateText(g_session.state));
        mp3_append(extra, (int32_t)sizeof(extra), "  ");
        mp3_append(extra, (int32_t)sizeof(extra), g_other_title);
        if (g_remembered) {
            mp3_append(extra, (int32_t)sizeof(extra), "  -  Music remembered");
        }
        {
            char fitted[MP3_TITLE_MAX + 64];
            FitText(extra, g_font_small, FONT_SMALL, W - 2 * MARGIN, fitted,
                    (int32_t)sizeof(fitted));
            LabelAt(MARGIN, LIB_BANNER_Y, W - 2 * MARGIN, 26, fitted, FONT_SMALL);
        }
    } else if (g_remembered) {
        LabelAt(MARGIN, LIB_BANNER_Y, W - 2 * MARGIN, 26,
                "Music remembered - tap Now playing to restore", FONT_SMALL);
    } else if (g_playback == PLAY_STARTING || g_playback == PLAY_PLAYING ||
               g_playback == PLAY_PAUSED || g_playback == PLAY_ERROR ||
               g_playback == PLAY_ENDED) {
        extra[0] = '\0';
        if (g_playback == PLAY_PLAYING) {
            mp3_append(extra, (int32_t)sizeof(extra), "Playing  ");
        } else if (g_playback == PLAY_PAUSED) {
            mp3_append(extra, (int32_t)sizeof(extra), "Paused  ");
        } else if (g_playback == PLAY_STARTING) {
            mp3_append(extra, (int32_t)sizeof(extra), "Starting  ");
        } else if (g_playback == PLAY_ERROR) {
            mp3_append(extra, (int32_t)sizeof(extra), "Playback error  ");
        } else {
            mp3_append(extra, (int32_t)sizeof(extra), "Ended  ");
        }
        mp3_append(extra, (int32_t)sizeof(extra),
                   g_track_title[0] != '\0' ? g_track_title : g_track_name);
        {
            char fitted[MP3_TITLE_MAX + 64];
            FitText(extra, g_font_small, FONT_SMALL, W - 2 * MARGIN, fitted,
                    (int32_t)sizeof(fitted));
            LabelAt(MARGIN, LIB_BANNER_Y, W - 2 * MARGIN, 26, fitted, FONT_SMALL);
        }
    }

    if (g_lib.count == 0) {
        LabelAt(MARGIN, LIB_LIST_Y + 20, W - 2 * MARGIN, 40, "No MP3 files", FONT_BODY);
        LabelAt(MARGIN, LIB_LIST_Y + 74, W - 2 * MARGIN, 26,
                "Put .mp3 files in user/music/ on the card,", FONT_SMALL);
        LabelAt(MARGIN, LIB_LIST_Y + 104, W - 2 * MARGIN, 26,
                "or in this app's own music/ folder.", FONT_SMALL);
        LabelAt(MARGIN, LIB_LIST_Y + 156, W - 2 * MARGIN, 26,
                "Albums are supported one folder deep.", FONT_SMALL);
    } else {
        BuildLibraryList();
    }

    if (pages > 1) {
        int32_t bw = 110;
        void* prev = ButtonAt(MARGIN, LIB_PAGE_Y, bw, 52, "Prev", OnPagePrev, NULL, false);
        void* next = ButtonAt(W - MARGIN - bw, LIB_PAGE_Y, bw, 52, "Next", OnPageNext, NULL, false);
        char page_text[32];
        page_text[0] = '\0';
        mp3_append_int(page_text, (int32_t)sizeof(page_text), g_page + 1);
        mp3_append(page_text, (int32_t)sizeof(page_text), " / ");
        mp3_append_int(page_text, (int32_t)sizeof(page_text), pages);
        LabelAt(MARGIN + bw + GAP, LIB_PAGE_Y + 12, W - 2 * MARGIN - 2 * bw - 2 * GAP, 30,
                page_text, FONT_UI);
        if (A->set_enabled != NULL) {
            if (g_page == 0 && prev != NULL) {
                A->set_enabled(H, prev, false);
            }
            if (g_page + 1 >= pages && next != NULL) {
                A->set_enabled(H, next, false);
            }
        }
    }

    {
        int32_t gap = GAP;
        int32_t bw = (W - 2 * MARGIN - 2 * gap) / 3;
        ButtonAt(MARGIN, LIB_FOOTER_Y, bw, 62, "Now playing", OnOpenNowPlaying, NULL, true);
        ButtonAt(MARGIN + bw + gap, LIB_FOOTER_Y, bw, 62, "Settings", OnOpenSettings, NULL, false);
        ButtonAt(MARGIN + (bw + gap) * 2, LIB_FOOTER_Y, bw, 62, "Refresh", OnRefresh, NULL, false);
    }

    Refresh(MOS_REFRESH_FULL);
}

/* ----------------------------------------------------------- now playing */

static void PathFolder(const char* path, char* out, int32_t cap) {
    int32_t n;
    mp3_copy(out, cap, path != NULL ? path : "");
    n = mp3_strlen(out);
    while (n > 0) {
        --n;
        if (out[n] == '/' || out[n] == '\\') {
            out[n] = '\0';
            return;
        }
    }
    out[0] = '\0';
}

static void AlbumName(const char* path, char* out, int32_t cap) {
    char folder[MP3_FOLDER_MAX];
    PathFolder(path, folder, (int32_t)sizeof(folder));
    if (folder[0] == '\0') {
        mp3_copy(out, cap, "Unknown album");
    } else if (mp3_eq(folder, MP3_USER_ROOT) || mp3_eq(folder, MP3_APP_ROOT)) {
        mp3_copy(out, cap, "Singles");
    } else {
        mp3_copy(out, cap, mp3_basename(folder));
    }
}

/* The service is playing another source (or Music is remembered while nothing
 * else plays). Show the observed session and offer restore instead of fake
 * Music transport controls. */
static void ShowExternalSession(uint32_t mode) {
    char title[MOS_AUDIO_SESSION_TITLE_MAX + 1];
    char time_text[64];
    char pos[24];
    char dur[24];

    DestroyWidgets();
    g_screen = SCR_NOW;
    g_cache_time[0] = '\0';
    g_cache_state[0] = '\0';
    g_cache_play[0] = '\0';
    g_cache_route[0] = '\0';
    g_cache_volume[0] = '\0';

    if (g_other_source) {
        mp3_copy(title, (int32_t)sizeof(title), SourceName(g_other_kind));
    } else {
        mp3_copy(title, (int32_t)sizeof(title), "Music remembered");
    }

    time_text[0] = '\0';
    if (g_other_source) {
        mp3_format_time(g_session.position_ms, pos, (int32_t)sizeof(pos));
        if (g_session.duration_ms > 0) {
            mp3_format_time(g_session.duration_ms, dur, (int32_t)sizeof(dur));
        } else {
            mp3_copy(dur, (int32_t)sizeof(dur), "--:--");
        }
        mp3_append(time_text, (int32_t)sizeof(time_text), pos);
        mp3_append(time_text, (int32_t)sizeof(time_text), " / ");
        mp3_append(time_text, (int32_t)sizeof(time_text), dur);
    }

    if (!g_landscape) {
        LabelAt(MARGIN, 10, W - 2 * MARGIN, 24, "NOW PLAYING", FONT_SMALL);
        {
            char fitted[MP3_TITLE_MAX];
            FitText(title, g_font_title, FONT_TITLE, W - 2 * MARGIN, fitted,
                    (int32_t)sizeof(fitted));
            LabelAt(MARGIN, 38, W - 2 * MARGIN, 50, fitted, FONT_TITLE);
        }
        {
            char fitted[MOS_AUDIO_SESSION_TITLE_MAX + 1];
            FitText(g_other_source ? (g_other_title[0] != '\0' ? g_other_title : "Another source")
                                   : "Restore returns to the remembered track.",
                    g_font_small, FONT_SMALL, W - 2 * MARGIN, fitted, (int32_t)sizeof(fitted));
            LabelAt(MARGIN, 92, W - 2 * MARGIN, 26, fitted, FONT_SMALL);
        }
        if (g_other_source) {
            LabelAt(MARGIN, NP_TIME_Y, W - 2 * MARGIN, 54, time_text, FONT_TIME);
            LabelAt(MARGIN, NP_STATE_Y, W - 2 * MARGIN, 28, SessionStateText(g_session.state),
                    FONT_UI);
        }
        LabelAt(MARGIN, NP_INFO_Y, W - 2 * MARGIN, 26,
                g_other_source
                    ? (g_remembered ? "Music is remembered - restore it from the right side."
                                    : "Music is not the active audio source.")
                    : "Playback is paused while another source owns the audio service.",
                FONT_SMALL);
        if (g_remembered && !g_audio.has_restore) {
            LabelAt(MARGIN, NP_INFO_Y + 30, W - 2 * MARGIN, 26,
                    "Restoring Music is not supported by this firmware.", FONT_SMALL);
        }
    } else {
        int32_t left_w = W - 2 * MARGIN - 376;
        if (left_w < 260) {
            left_w = (W - 2 * MARGIN) * 3 / 5;
        }
        int32_t right_x = MARGIN + left_w + 16;
        int32_t right_w = W - MARGIN - right_x;
        int32_t bw = (right_w - 2 * 6) / 3;
        LabelAt(MARGIN, 8, left_w, 22, "NOW PLAYING", FONT_SMALL);
        {
            char fitted[MP3_TITLE_MAX];
            FitText(title, g_font_title, FONT_TITLE, left_w, fitted, (int32_t)sizeof(fitted));
            LabelAt(MARGIN, 28, left_w, 44, fitted, FONT_TITLE);
        }
        {
            char fitted[MOS_AUDIO_SESSION_TITLE_MAX + 1];
            FitText(g_other_source ? (g_other_title[0] != '\0' ? g_other_title : "Another source")
                                   : "Restore returns to the remembered track.",
                    g_font_small, FONT_SMALL, left_w, fitted, (int32_t)sizeof(fitted));
            LabelAt(MARGIN, 72, left_w, 24, fitted, FONT_SMALL);
        }
        if (g_other_source) {
            LabelAt(MARGIN, 100, left_w, 50, time_text, FONT_TIME);
            LabelAt(MARGIN, 188, left_w, 28, SessionStateText(g_session.state), FONT_UI);
        }
        {
            char fitted[MOS_AUDIO_SESSION_TITLE_MAX + 1];
            FitText(g_other_source
                        ? (g_remembered ? "Music is remembered - restore it."
                                        : "Music is not the active audio source.")
                        : "Playback is paused while another source owns the audio service.",
                    g_font_small, FONT_SMALL, left_w, fitted, (int32_t)sizeof(fitted));
            LabelAt(MARGIN, 222, left_w, 24, fitted, FONT_SMALL);
        }
        if (g_remembered && !g_audio.has_restore) {
            LabelAt(MARGIN, 248, left_w, 24, "Restoring Music is not supported by this firmware.",
                    FONT_SMALL);
        }
        if (g_remembered && g_audio.has_restore) {
            ButtonAt(right_x, 92, right_w, 60, "Restore music", OnRestoreMusic, NULL, true);
        }
        ButtonAt(right_x, 164, right_w, 60, "Library", OnBackToLibrary, NULL, false);
        (void)bw;
    }

    if (!g_landscape) {
        if (g_remembered && g_audio.has_restore) {
            int32_t bw = (W - 2 * MARGIN - 10) / 2;
            ButtonAt(MARGIN, HGT - 224, bw, 58, "Restore music", OnRestoreMusic, NULL, true);
            ButtonAt(MARGIN + bw + 10, HGT - 224, bw, 58, "Library", OnBackToLibrary, NULL, false);
        } else {
            ButtonAt(MARGIN, HGT - 224, W - 2 * MARGIN, 58, "Library", OnBackToLibrary, NULL,
                      false);
        }
        if (g_remembered && !g_audio.has_restore) {
            LabelAt(MARGIN, HGT - 150, W - 2 * MARGIN, 26,
                    "This firmware has no restore_music hook.", FONT_SMALL);
        }
    }
    Refresh(MOS_REFRESH_FULL);
    (void)mode;
}

static void ShowNowPlaying(uint32_t mode) {
    char title[MP3_TITLE_MAX];
    char detail[MP3_PATH_MAX + 64];
    char hint[MP3_TITLE_MAX + 96];
    char fitted[MP3_TITLE_MAX];

    if (g_other_source ||
        (g_remembered && !(g_session_valid && g_session.source == MOS_AUDIO_SOURCE_MUSIC))) {
        ShowExternalSession(mode);
        return;
    }

    DestroyWidgets();
    g_screen = SCR_NOW;
    g_cache_time[0] = '\0';
    g_cache_state[0] = '\0';
    g_cache_play[0] = '\0';
    g_cache_route[0] = '\0';
    g_cache_volume[0] = '\0';

    if (g_track_title[0] != '\0') {
        mp3_copy(title, (int32_t)sizeof(title), g_track_title);
    } else {
        mp3_stem(g_has_track ? g_track_name : "", title, (int32_t)sizeof(title));
    }

    hint[0] = '\0';
    if (g_playback == PLAY_ERROR && g_error_text[0] != '\0') {
        mp3_append(hint, (int32_t)sizeof(hint), "Service error: ");
        mp3_append(hint, (int32_t)sizeof(hint), g_error_text);
    } else if (g_audio.has_queue) {
        if (g_queue_fallback_count > (int32_t)MOS_AUDIO_QUEUE_MAX_ENTRIES) {
            mp3_append(hint, (int32_t)sizeof(hint), "Album has ");
            mp3_append_int(hint, (int32_t)sizeof(hint), g_queue_fallback_count);
            mp3_append(hint, (int32_t)sizeof(hint),
                       " tracks; queue limit is 16 - playing one track only.");
        } else if (QueueMatchesMusic()) {
            mp3_append(hint, (int32_t)sizeof(hint), "2 s progress updates. Album queue ");
            mp3_append_int(hint, (int32_t)sizeof(hint), (int32_t)g_queue.index + 1);
            mp3_append_ch(hint, (int32_t)sizeof(hint), '/');
            mp3_append_int(hint, (int32_t)sizeof(hint), (int32_t)g_queue.count);
        } else if (g_queue_fallback) {
            mp3_append(hint, (int32_t)sizeof(hint),
                       "Queue unavailable - Prev/Next stay in this album.");
        } else {
            mp3_append(hint, (int32_t)sizeof(hint),
                       "2 s progress updates. Prev/Next stay in this album.");
        }
    } else {
        mp3_append(hint, (int32_t)sizeof(hint),
                   "2 s progress updates. Prev/Next stay in this album.");
    }

    if (!g_landscape) {
        int32_t gap = 6;
        int32_t bw = (W - 2 * MARGIN - 4 * gap) / 5;

        LabelAt(MARGIN, 10, W - 2 * MARGIN, 24, "NOW PLAYING", FONT_SMALL);
        FitText(title[0] != '\0' ? title : "No track", g_font_title, FONT_TITLE,
                W - 2 * MARGIN, fitted, (int32_t)sizeof(fitted));
        LabelAt(MARGIN, 38, W - 2 * MARGIN, 50, fitted, FONT_TITLE);
        FitText(g_has_track ? g_track_name : "Pick a file from the library", g_font_small,
                FONT_SMALL, W - 2 * MARGIN, fitted, (int32_t)sizeof(fitted));
        LabelAt(MARGIN, 92, W - 2 * MARGIN, 26, fitted, FONT_SMALL);

        g_time_label = LabelAt(MARGIN, NP_TIME_Y, W - 2 * MARGIN, 54, "", FONT_TIME);
        g_state_label = LabelAt(MARGIN, NP_STATE_Y, W - 2 * MARGIN, 28, "", FONT_UI);

        if ((A->caps & MOS_CAP_CANVAS) != 0 && A->canvas != NULL && A->canvas_clear != NULL) {
            mos_rect_t rect = {MARGIN, NP_PROGRESS_Y, W - 2 * MARGIN, 28};
            g_progress = A->canvas(H, ROOT, rect, OnNowEvent, NULL);
            g_progress_width = W - 2 * MARGIN;
            Track(g_progress);
        }

        detail[0] = '\0';
        {
            char album[MP3_FOLDER_MAX];
            AlbumName(g_track_path, album, (int32_t)sizeof(album));
            mp3_append(detail, (int32_t)sizeof(detail), "Album  ");
            mp3_append(detail, (int32_t)sizeof(detail), album);
        }
        LabelAt(MARGIN, NP_INFO_Y, W - 2 * MARGIN, 26, detail, FONT_SMALL);
        detail[0] = '\0';
        {
            char track_folder[MP3_FOLDER_MAX];
            PathFolder(g_track_path, track_folder, (int32_t)sizeof(track_folder));
            mp3_append(detail, (int32_t)sizeof(detail), "Folder  ");
            mp3_append(detail, (int32_t)sizeof(detail), track_folder);
        }
        LabelAt(MARGIN, NP_INFO_Y + 30, W - 2 * MARGIN, 26, detail, FONT_SMALL);
        detail[0] = '\0';
        {
            int32_t index = mp3_lib_file_index(&g_lib, g_track_name);
            int32_t files = mp3_lib_file_count(&g_lib);
            if (index >= 0 && files > 0) {
                mp3_append(detail, (int32_t)sizeof(detail), "Track ");
                mp3_append_int(detail, (int32_t)sizeof(detail), index + 1);
                mp3_append(detail, (int32_t)sizeof(detail), " of ");
                mp3_append_int(detail, (int32_t)sizeof(detail), files);
                mp3_append(detail, (int32_t)sizeof(detail), "  -  ");
            }
            mp3_append(detail, (int32_t)sizeof(detail), RouteText());
            mp3_append(detail, (int32_t)sizeof(detail), "  -  volume ");
            mp3_append_int(detail, (int32_t)sizeof(detail), g_volume);
        }
        LabelAt(MARGIN, NP_INFO_Y + 60, W - 2 * MARGIN, 26, detail, FONT_SMALL);

        g_prev_btn = ButtonAt(MARGIN, NP_ROW1_Y, bw, 64, "Prev", OnPrev, NULL, false);
        ButtonAt(MARGIN + (bw + gap), NP_ROW1_Y, bw, 64, "-15s", OnSeekBack, NULL, false);
        g_play_btn = ButtonAt(MARGIN + (bw + gap) * 2, NP_ROW1_Y, bw, 64, "Play", OnPlayPause,
                              NULL, true);
        ButtonAt(MARGIN + (bw + gap) * 3, NP_ROW1_Y, bw, 64, "+15s", OnSeekForward, NULL, false);
        g_next_btn = ButtonAt(MARGIN + (bw + gap) * 4, NP_ROW1_Y, bw, 64, "Next", OnNext, NULL,
                              false);

        {
            int32_t bw2 = (W - 2 * MARGIN - 2 * gap) / 3;
            ButtonAt(MARGIN, NP_ROW2_Y, bw2, 58, "Stop", OnStop, NULL, false);
            g_route_btn = ButtonAt(MARGIN + bw2 + gap, NP_ROW2_Y, bw2, 58, RouteText(),
                                   OnRouteToggle, NULL, false);
            ButtonAt(MARGIN + (bw2 + gap) * 2, NP_ROW2_Y, bw2, 58, "Library", OnBackToLibrary,
                     NULL, false);
        }

        {
            int32_t bw3 = 96;
            ButtonAt(MARGIN, NP_VOL_Y, bw3, 54, "Vol -", OnVolumeDown, NULL, false);
            g_volume_label = LabelAt(MARGIN + bw3 + GAP, NP_VOL_Y + 8,
                                     W - 2 * MARGIN - 2 * bw3 - 2 * GAP, 40, "", FONT_BODY);
            if (A->set_style != NULL && g_volume_label != NULL) {
                mos_style_t style = {FONT_BODY, MOS_ALIGN_CENTER, -1, 0, false};
                A->set_style(H, g_volume_label, &style);
            }
            ButtonAt(W - MARGIN - bw3, NP_VOL_Y, bw3, 54, "Vol +", OnVolumeUp, NULL, false);
        }

        FitText(hint, g_font_small, FONT_SMALL, W - 2 * MARGIN, fitted, (int32_t)sizeof(fitted));
        LabelAt(MARGIN, NP_HINT_Y, W - 2 * MARGIN, 24, fitted, FONT_SMALL);
    } else {
        int32_t gap = 6;
        int32_t left_w = W - 2 * MARGIN - 376;
        int32_t right_x;
        int32_t right_w;
        int32_t bw;
        if (left_w < 260) {
            left_w = (W - 2 * MARGIN) * 3 / 5;
        }
        right_x = MARGIN + left_w + 16;
        right_w = W - MARGIN - right_x;
        bw = (right_w - 2 * gap) / 3;

        LabelAt(MARGIN, 8, left_w, 22, "NOW PLAYING", FONT_SMALL);
        FitText(title[0] != '\0' ? title : "No track", g_font_title, FONT_TITLE, left_w, fitted,
                (int32_t)sizeof(fitted));
        LabelAt(MARGIN, 28, left_w, 44, fitted, FONT_TITLE);
        FitText(g_has_track ? g_track_name : "Pick a file from the library", g_font_small,
                FONT_SMALL, left_w, fitted, (int32_t)sizeof(fitted));
        LabelAt(MARGIN, 72, left_w, 24, fitted, FONT_SMALL);

        g_time_label = LabelAt(MARGIN, 100, left_w, 50, "", FONT_TIME);
        g_state_label = LabelAt(MARGIN, 188, left_w, 28, "", FONT_UI);

        if ((A->caps & MOS_CAP_CANVAS) != 0 && A->canvas != NULL && A->canvas_clear != NULL) {
            mos_rect_t rect = {MARGIN, 156, left_w, 28};
            g_progress = A->canvas(H, ROOT, rect, OnNowEvent, NULL);
            g_progress_width = left_w;
            Track(g_progress);
        }

        detail[0] = '\0';
        {
            char album[MP3_FOLDER_MAX];
            AlbumName(g_track_path, album, (int32_t)sizeof(album));
            mp3_append(detail, (int32_t)sizeof(detail), "Album  ");
            mp3_append(detail, (int32_t)sizeof(detail), album);
        }
        FitText(detail, g_font_small, FONT_SMALL, left_w, fitted, (int32_t)sizeof(fitted));
        LabelAt(MARGIN, 222, left_w, 24, fitted, FONT_SMALL);
        detail[0] = '\0';
        {
            char track_folder[MP3_FOLDER_MAX];
            PathFolder(g_track_path, track_folder, (int32_t)sizeof(track_folder));
            mp3_append(detail, (int32_t)sizeof(detail), "Folder  ");
            mp3_append(detail, (int32_t)sizeof(detail), track_folder);
        }
        FitText(detail, g_font_small, FONT_SMALL, left_w, fitted, (int32_t)sizeof(fitted));
        LabelAt(MARGIN, 248, left_w, 24, fitted, FONT_SMALL);
        detail[0] = '\0';
        {
            int32_t index = mp3_lib_file_index(&g_lib, g_track_name);
            int32_t files = mp3_lib_file_count(&g_lib);
            if (index >= 0 && files > 0) {
                mp3_append(detail, (int32_t)sizeof(detail), "Track ");
                mp3_append_int(detail, (int32_t)sizeof(detail), index + 1);
                mp3_append(detail, (int32_t)sizeof(detail), " of ");
                mp3_append_int(detail, (int32_t)sizeof(detail), files);
                mp3_append(detail, (int32_t)sizeof(detail), "  -  ");
            }
            mp3_append(detail, (int32_t)sizeof(detail), RouteText());
            mp3_append(detail, (int32_t)sizeof(detail), "  -  volume ");
            mp3_append_int(detail, (int32_t)sizeof(detail), g_volume);
        }
        FitText(detail, g_font_small, FONT_SMALL, left_w, fitted, (int32_t)sizeof(fitted));
        LabelAt(MARGIN, 274, left_w, 24, fitted, FONT_SMALL);

        g_prev_btn = ButtonAt(right_x, 44, bw, 60, "Prev", OnPrev, NULL, false);
        g_play_btn = ButtonAt(right_x + bw + gap, 44, bw, 60, "Play", OnPlayPause, NULL, true);
        g_next_btn = ButtonAt(right_x + (bw + gap) * 2, 44, bw, 60, "Next", OnNext, NULL, false);
        ButtonAt(right_x, 112, bw, 60, "-15s", OnSeekBack, NULL, false);
        ButtonAt(right_x + bw + gap, 112, bw, 60, "+15s", OnSeekForward, NULL, false);
        ButtonAt(right_x + (bw + gap) * 2, 112, bw, 60, "Stop", OnStop, NULL, false);

        ButtonAt(right_x, 180, bw, 60, "Vol -", OnVolumeDown, NULL, false);
        g_volume_label = LabelAt(right_x + bw + gap, 188, bw, 44, "", FONT_BODY);
        if (A->set_style != NULL && g_volume_label != NULL) {
            mos_style_t style = {FONT_BODY, MOS_ALIGN_CENTER, -1, 0, false};
            A->set_style(H, g_volume_label, &style);
        }
        ButtonAt(right_x + (bw + gap) * 2, 180, bw, 60, "Vol +", OnVolumeUp, NULL, false);

        {
            int32_t bw2 = (right_w - gap) / 2;
            g_route_btn = ButtonAt(right_x, 248, bw2, 60, RouteText(), OnRouteToggle, NULL, false);
            ButtonAt(right_x + bw2 + gap, 248, bw2, 60, "Library", OnBackToLibrary, NULL, false);
        }

        FitText(hint, g_font_small, FONT_SMALL, W - 2 * MARGIN, fitted, (int32_t)sizeof(fitted));
        LabelAt(MARGIN, HGT - 34, W - 2 * MARGIN, 24, fitted, FONT_SMALL);
    }

    if (g_progress != NULL && A->focus != NULL) {
        A->focus(H, g_progress);
    }
    UpdateNowPlaying(true, mode);
}

/* --------------------------------------------------------------- settings */

static void ShowSettings(void) {
    char value[32];
    int32_t gap = 10;
    int32_t bw = (W - 2 * MARGIN - gap) / 2;
    int32_t row_y = g_landscape ? 96 : SET_ROW_Y;
    int32_t vol_y = g_landscape ? 190 : SET_VOL_Y;
    int32_t note_y = g_landscape ? 262 : 330;
    int32_t row_h = g_landscape ? 54 : 64;
    int32_t vol_h = g_landscape ? 52 : 58;

    DestroyWidgets();
    g_screen = SCR_SETTINGS;
    g_cache_set_volume[0] = '\0';

    LabelAt(MARGIN, g_landscape ? 8 : 14, W - 2 * MARGIN, 46, "Settings", FONT_TITLE);
    LabelAt(MARGIN, g_landscape ? 58 : 82, W - 2 * MARGIN, 30, "Default output", FONT_UI);

    g_set_speaker_btn = ButtonAt(MARGIN, row_y, bw, row_h, "Speaker", OnSettingsRoute,
                                 (void*)(intptr_t)MOS_AUDIO_ROUTE_LOCAL,
                                 g_route == MOS_AUDIO_ROUTE_LOCAL);
    g_set_headphones_btn = ButtonAt(MARGIN + bw + gap, row_y, bw, row_h, "Headphones",
                                   OnSettingsRoute, (void*)(intptr_t)MOS_AUDIO_ROUTE_BT,
                                   g_route == MOS_AUDIO_ROUTE_BT);

    LabelAt(MARGIN, g_landscape ? 156 : 204, W - 2 * MARGIN, 30, "Default volume", FONT_UI);
    ButtonAt(MARGIN, vol_y, 110, vol_h, "Vol -", OnSettingsVolumeDown, NULL, false);
    value[0] = '\0';
    mp3_append_int(value, (int32_t)sizeof(value), g_volume);
    g_set_volume_label = LabelAt(MARGIN + 120, vol_y + 6, W - 2 * MARGIN - 240, 42, value,
                                 FONT_BODY);
    if (A->set_style != NULL && g_set_volume_label != NULL) {
        mos_style_t style = {FONT_BODY, MOS_ALIGN_CENTER, -1, 0, false};
        A->set_style(H, g_set_volume_label, &style);
    }
    ButtonAt(W - MARGIN - 110, vol_y, 110, vol_h, "Vol +", OnSettingsVolumeUp, NULL, false);

    LabelAt(MARGIN, note_y, W - 2 * MARGIN, 26,
            "Applied to the current track and to the next one.", FONT_SMALL);
    LabelAt(MARGIN, note_y + 30, W - 2 * MARGIN, 26,
            "Speaker uses the built-in amplifier; Headphones sends", FONT_SMALL);
    LabelAt(MARGIN, note_y + 56, W - 2 * MARGIN, 26,
            "the same audio over Bluetooth through the audio chip.", FONT_SMALL);
    if (!g_audio.available) {
        LabelAt(MARGIN, note_y + (g_landscape ? 82 : 106), W - 2 * MARGIN, 26,
                "Audio is unavailable on this build; settings cannot be applied.", FONT_SMALL);
    }

    ButtonAt(MARGIN, HGT - (g_landscape ? 78 : 96), W - 2 * MARGIN, g_landscape ? 56 : 62, "Back",
             OnBackToLibrary, NULL, true);
    Refresh(MOS_REFRESH_FULL);
}

/* ------------------------------------------------------------------ error */

static void ShowError(const char* title, const char* line1, const char* line2,
                      const char* detail, int32_t retry_kind, bool offer_next, bool offer_back) {
    int32_t button_count = 0;
    int32_t gap = 10;
    int32_t bw;

    int32_t title_y = g_landscape ? 8 : 14;
    int32_t line1_y = g_landscape ? 58 : 94;
    int32_t line2_y = g_landscape ? 100 : 136;
    int32_t detail_y = g_landscape ? 142 : 194;
    int32_t hint_y = g_landscape ? 188 : 250;
    int32_t buttons_y = g_landscape ? HGT - 78 : HGT - 100;
    int32_t buttons_h = g_landscape ? 56 : 62;

    DestroyWidgets();
    g_screen = SCR_ERROR;
    g_retry_kind = retry_kind;
    mp3_copy(g_retry_path, (int32_t)sizeof(g_retry_path), detail != NULL ? detail : "");

    LabelAt(MARGIN, title_y, W - 2 * MARGIN, 46, title != NULL ? title : "Cannot play", FONT_TITLE);
    if (line1 != NULL && line1[0] != '\0') {
        char fitted[MP3_PATH_MAX + 64];
        FitText(line1, g_font_body, FONT_BODY, W - 2 * MARGIN, fitted, (int32_t)sizeof(fitted));
        LabelAt(MARGIN, line1_y, W - 2 * MARGIN, 40, fitted, FONT_BODY);
    }
    if (line2 != NULL && line2[0] != '\0') {
        char fitted[MP3_PATH_MAX + 64];
        FitText(line2, g_font_small, FONT_SMALL, W - 2 * MARGIN, fitted, (int32_t)sizeof(fitted));
        LabelAt(MARGIN, line2_y, W - 2 * MARGIN, 28, fitted, FONT_SMALL);
    }
    if (detail != NULL && detail[0] != '\0') {
        char fitted[MP3_PATH_MAX + 64];
        FitText(detail, g_font_small, FONT_SMALL, W - 2 * MARGIN, fitted, (int32_t)sizeof(fitted));
        LabelAt(MARGIN, detail_y, W - 2 * MARGIN, 26, fitted, FONT_SMALL);
    }
    if (retry_kind == RETRY_PLAY) {
        LabelAt(MARGIN, hint_y, W - 2 * MARGIN, 26,
                "Try again replays the same file; Next moves to the next track.", FONT_SMALL);
    }

    if (offer_back) {
        ++button_count;
    }
    if (retry_kind != RETRY_NONE) {
        ++button_count;
    }
    if (offer_next) {
        ++button_count;
    }
    if (button_count > 0) {
        bw = (W - 2 * MARGIN - (button_count - 1) * gap) / button_count;
        int32_t x = MARGIN;
        if (offer_back) {
            ButtonAt(x, buttons_y, bw, buttons_h, "Back", OnErrorBack, NULL, false);
            x += bw + gap;
        }
        if (retry_kind != RETRY_NONE) {
            ButtonAt(x, buttons_y, bw, buttons_h, "Try again", OnErrorRetry, NULL, true);
            x += bw + gap;
        }
        if (offer_next) {
            ButtonAt(x, buttons_y, bw, buttons_h, "Next track", OnErrorNext, NULL, false);
        }
    }
    Refresh(MOS_REFRESH_FULL);
}

/* -------------------------------------------------------------------- app */

static void ResetState(void) {
    for (int32_t i = 0; i < (int32_t)(sizeof(g_widgets) / sizeof(g_widgets[0])); ++i) {
        g_widgets[i] = NULL;
    }
    g_widget_count = 0;
    g_screen = SCR_LIBRARY;
    g_lib.count = 0;
    g_lib.ok = false;
    g_lib.truncated = false;
    g_lib.error = MOS_OK;
    g_lib.user_area = false;
    g_lib.folder[0] = '\0';
    g_page = 0;
    g_has_track = false;
    g_track_path[0] = '\0';
    g_track_name[0] = '\0';
    g_track_title[0] = '\0';
    g_playback = PLAY_STOPPED;
    g_position_ms = 0;
    g_duration_ms = 0;
    g_volume = 60;
    g_route = MOS_AUDIO_ROUTE_LOCAL;
    g_user_stopped = false;
    g_saved_track[0] = '\0';
    g_saved_position_ms = 0;
    {
        char* bytes = (char*)&g_session;
        for (int32_t i = 0; i < (int32_t)sizeof(g_session); ++i) {
            bytes[i] = 0;
        }
    }
    g_session_valid = false;
    g_remembered = false;
    g_other_source = false;
    g_other_kind = 0;
    g_other_title[0] = '\0';
    g_error_text[0] = '\0';
    g_queue.source = 0;
    g_queue.count = 0;
    g_queue.index = 0;
    g_queue.valid = false;
    g_queue_valid = false;
    g_queue_fallback = false;
    g_queue_fallback_count = 0;
    g_qbuild.struct_size = 0;
    g_qbuild.version = 0;
    g_qbuild.count = 0;
    g_qbuild.start_index = 0;
    g_qbuild.flags = 0;
    g_prev_btn = NULL;
    g_next_btn = NULL;
    g_prev_enabled = -1;
    g_next_enabled = -1;
    g_landscape = false;
    g_page_rows = MP3_PAGE_ROWS;
    g_progress_width = 0;
    g_time_label = NULL;
    g_state_label = NULL;
    g_play_btn = NULL;
    g_route_btn = NULL;
    g_volume_label = NULL;
    g_progress = NULL;
    g_cache_time[0] = '\0';
    g_cache_state[0] = '\0';
    g_cache_play[0] = '\0';
    g_cache_route[0] = '\0';
    g_cache_volume[0] = '\0';
    g_cache_set_volume[0] = '\0';
    g_set_volume_label = NULL;
    g_set_speaker_btn = NULL;
    g_set_headphones_btn = NULL;
    g_ticker = NULL;
    g_ticker_running = false;
    g_tick_stop = true;
    g_tick_gen = 0;
    g_spawns = 0;
    g_retry_path[0] = '\0';
    g_retry_kind = RETRY_NONE;
}

int mos_app_main(int argc, char** argv) {
    if (argc != 1 || argv == NULL || argv[0] == NULL) {
        return 1;
    }
    A = (const struct mos_api*)argv[0];
    if (A->abi_version != MOS_ABI_VERSION || (A->caps & (MOS_CAP_UI | MOS_CAP_FONTS)) !=
                                                 (MOS_CAP_UI | MOS_CAP_FONTS) ||
        A->root == NULL || A->width <= 0 || A->height <= 0) {
        return 2;
    }
    H = A->host_context;
    ROOT = A->root(H);
    W = A->width;
    HGT = A->height;

    ResetState();
    g_landscape = W > HGT;
    g_page_rows = g_landscape ? MP3_PAGE_ROWS_COMPACT : MP3_PAGE_ROWS;

    g_font_title = A->font_load != NULL ? A->font_load(H, NULL, FONT_TITLE) : NULL;
    g_font_body = A->font_load != NULL ? A->font_load(H, NULL, FONT_BODY) : NULL;
    g_font_ui = A->font_load != NULL ? A->font_load(H, NULL, FONT_UI) : NULL;
    g_font_small = A->font_load != NULL ? A->font_load(H, NULL, FONT_SMALL) : NULL;
    g_font_time = A->font_load != NULL ? A->font_load(H, NULL, FONT_TIME) : NULL;

    if (g_lock == NULL && (A->caps & MOS_CAP_TASKS) != 0 && MOS_HAS_FIELD(A, mutex_create) &&
        A->mutex_create != NULL) {
        g_lock = A->mutex_create(H);
    }

    LoadSettings();
    mp3_audio_probe(&g_audio, A);

    if (g_audio.has_session) {
        mp3_session_t s;
        if (ReadSession(&s)) {
            bool idle = s.source == MOS_AUDIO_SOURCE_NONE &&
                        (s.flags & MOS_AUDIO_SESSION_FLAG_MUSIC_REMEMBERED) == 0;
            if (idle) {
                /* No active or remembered music: hand the saved user
                 * preferences to the service once, then treat it as owner. */
                ApplyAudioPreferences();
                {
                    mp3_session_t after;
                    if (ReadSession(&after)) {
                        s = after;
                    }
                }
            }
            (void)UpdateFromSession(&s, false, NULL);
        }
    }
    RefreshQueueInfo();
    if (!g_has_track && g_saved_track[0] != '\0') {
        mp3_copy(g_track_path, (int32_t)sizeof(g_track_path), g_saved_track);
        mp3_copy(g_track_name, (int32_t)sizeof(g_track_name), mp3_basename(g_saved_track));
        SetTrackTitleFromName();
        g_has_track = true;
        g_position_ms = (uint32_t)g_saved_position_ms;
        if (g_playback != PLAY_ENDED && g_playback != PLAY_ERROR) {
            g_playback = PLAY_STOPPED;
        }
    }

    ShowLibrary();
    SyncTickerForSession();
    return 0;
}

void mos_app_pause(void* host) {
    (void)host;
    if (A == NULL) {
        return;
    }
    Lock();
    if (SessionHost()) {
        /* Observe the service, then stop only the ticker: leaving the app,
         * going Home or a lifecycle pause must never stop/pause playback. */
        (void)RefreshSession(false, NULL);
    } else if (g_audio.has_info) {
        mp3_snapshot_t snap;
        if (mp3_audio_info(A, H, &snap) && snap.valid) {
            g_position_ms = snap.position_ms;
            if (snap.duration_ms > 0) {
                g_duration_ms = snap.duration_ms;
            }
        }
    }
    SaveSettings();
    StopTicker();
    Unlock();
}

void mos_app_resume(void* host) {
    (void)host;
    if (A == NULL) {
        return;
    }
    Lock();
    if (SessionHost()) {
        mp3_session_t s;
        RefreshQueueInfo();
        if (ReadSession(&s)) {
            int32_t old_playback = g_playback;
            bool old_other = g_other_source;
            bool old_remembered = g_remembered;
            char old_title[MP3_TITLE_MAX];
            char old_other_title[MOS_AUDIO_SESSION_TITLE_MAX + 1];
            char old_path[MP3_PATH_MAX];
            bool rebuilt;
            mp3_copy(old_title, (int32_t)sizeof(old_title), g_track_title);
            mp3_copy(old_other_title, (int32_t)sizeof(old_other_title), g_other_title);
            mp3_copy(old_path, (int32_t)sizeof(old_path), g_track_path);
            (void)UpdateFromSession(&s, false, NULL);
            rebuilt = old_other != g_other_source || old_remembered != g_remembered ||
                      !mp3_eq(old_title, g_track_title) || !mp3_eq(old_path, g_track_path) ||
                      !mp3_eq(old_other_title, g_other_title);
            if (g_screen == SCR_NOW) {
                if (rebuilt) {
                    ShowNowPlaying(MOS_REFRESH_FULL);
                } else {
                    UpdateNowPlaying(false, MOS_REFRESH_PARTIAL);
                }
            } else if (g_screen == SCR_LIBRARY) {
                if (rebuilt || old_playback != g_playback) {
                    ShowLibrary();
                }
            }
            SyncTickerForSession();
        }
    } else {
        if (g_audio.has_info) {
            mp3_snapshot_t snap;
            if (mp3_audio_info(A, H, &snap) && snap.valid) {
                g_position_ms = snap.position_ms;
                if (snap.duration_ms > 0) {
                    g_duration_ms = snap.duration_ms;
                }
                if (snap.volume >= 0 && snap.volume <= 100) {
                    g_volume = snap.volume;
                }
                if (snap.route == MOS_AUDIO_ROUTE_LOCAL || snap.route == MOS_AUDIO_ROUTE_BT) {
                    g_route = snap.route;
                }
                if (snap.state == MOS_AUDIO_PLAYING) {
                    g_playback = PLAY_PLAYING;
                } else if (snap.state == MOS_AUDIO_PAUSED) {
                    g_playback = PLAY_PAUSED;
                } else if (snap.state == MOS_AUDIO_ERROR) {
                    g_playback = PLAY_ERROR;
                } else if (g_playback == PLAY_PLAYING) {
                    /* the service stopped us (a call, or the end of the file) */
                    g_playback = PLAY_PAUSED;
                }
            }
        }
        if (g_screen == SCR_NOW) {
            UpdateNowPlaying(false, MOS_REFRESH_PARTIAL);
        }
        if (g_playback == PLAY_PLAYING) {
            StartTicker();
        }
    }
    Unlock();
}

/* Polls the service and repaints only when the visible second or state moved. */
static void TickOnce(void) {
    mp3_snapshot_t snap;
    uint32_t old_position;
    int32_t old_playback;
    int32_t old_volume;
    uint32_t old_route;

    if (!g_audio.available) {
        return;
    }

    if (SessionHost()) {
        mp3_session_t s;
        bool auto_advance = false;
        bool old_other = g_other_source;
        bool old_remembered = g_remembered;
        char old_title[MP3_TITLE_MAX];
        char old_other_title[MOS_AUDIO_SESSION_TITLE_MAX + 1];
        char old_path[MP3_PATH_MAX];
        bool title_changed;
        bool other_changed;
        bool path_changed;
        bool state_changed;
        bool old_queue_active = QueueMatchesMusic();
        bool queue_active_changed;

        if (!ReadSession(&s)) {
            return; /* service did not answer: preserve the last good state */
        }
        RefreshQueueInfo();
        old_position = g_position_ms;
        old_playback = g_playback;
        old_volume = g_volume;
        old_route = g_route;
        mp3_copy(old_title, (int32_t)sizeof(old_title), g_track_title);
        mp3_copy(old_other_title, (int32_t)sizeof(old_other_title), g_other_title);
        mp3_copy(old_path, (int32_t)sizeof(old_path), g_track_path);
        (void)UpdateFromSession(&s, true, &auto_advance);
        SyncTickerForSession();

        if (s.source == MOS_AUDIO_SOURCE_MUSIC && s.state == MOS_AUDIO_PLAYBACK_ERROR) {
            char line[96];
            RefreshQueueInfo();
            StopTicker();
            SaveSettings();
            ShowError("Playback error",
                      QueueErrorLine(line, (int32_t)sizeof(line))
                          ? line
                          : "The decoder could not play this file.",
                      g_error_text[0] != '\0' ? g_error_text
                                              : "The file may be corrupt or use an unsupported codec.",
                      g_track_path, RETRY_PLAY, true, true);
            return;
        }
        /* The service-owned queue advances EOF by itself (also while Music is
         * closed); the app must not start a second, competing advance. The
         * direct-play fallback (>16 album / failed queue) keeps the old
         * open-album auto-advance while Music is open. */
        if (auto_advance && QueueMatchesMusic()) {
            auto_advance = false;
        }
        queue_active_changed = old_queue_active != QueueMatchesMusic();
        if (auto_advance) {
            if (!NextTrack(1, false) && g_screen == SCR_NOW) {
                UpdateNowPlaying(false, MOS_REFRESH_PARTIAL);
            }
            return;
        }

        state_changed = old_playback != g_playback;
        title_changed = !mp3_eq(old_title, g_track_title) ||
                        !mp3_eq(old_other_title, g_other_title);
        other_changed = old_other != g_other_source || old_remembered != g_remembered;
        path_changed = !mp3_eq(old_path, g_track_path);
        if (g_position_ms / 1000u == old_position / 1000u && !state_changed &&
            g_volume == old_volume && g_route == old_route && !title_changed && !other_changed &&
            !path_changed && !queue_active_changed) {
            return;
        }
        if (g_volume != old_volume || g_route != old_route) {
            SaveSettings();
        }
        if (g_screen == SCR_NOW) {
            if (title_changed || other_changed || path_changed || queue_active_changed) {
                ShowNowPlaying(MOS_REFRESH_FULL);
            } else {
                UpdateNowPlaying(false, MOS_REFRESH_PARTIAL);
            }
        } else if (g_screen == SCR_LIBRARY) {
            if (state_changed || title_changed || other_changed) {
                ShowLibrary();
            }
        }
        return;
    }

    if (!g_audio.has_info) {
        return;
    }
    if (!mp3_audio_info(A, H, &snap) || !snap.valid) {
        return;
    }
    old_position = g_position_ms;
    old_playback = g_playback;
    old_volume = g_volume;
    old_route = g_route;

    g_position_ms = snap.position_ms;
    if (snap.duration_ms > 0) {
        g_duration_ms = snap.duration_ms;
    }
    if (snap.volume >= 0 && snap.volume <= 100) {
        g_volume = snap.volume;
    }
    if (snap.route == MOS_AUDIO_ROUTE_LOCAL || snap.route == MOS_AUDIO_ROUTE_BT) {
        g_route = snap.route;
    }

    if (snap.state == MOS_AUDIO_ERROR) {
        g_playback = PLAY_ERROR;
        StopTicker();
        SaveSettings();
        ShowError("Playback error", "The decoder could not play this file.",
                  "The file may be corrupt or use an unsupported codec.", g_track_path,
                  RETRY_PLAY, true, true);
        return;
    }
    if (snap.state == MOS_AUDIO_PAUSED) {
        if (g_playback == PLAY_PLAYING) {
            g_playback = PLAY_PAUSED;
            SaveSettings();
            StopTicker();
        }
    } else if (snap.state == MOS_AUDIO_PLAYING) {
        g_playback = PLAY_PLAYING;
    } else {
        /* IDLE */
        if (g_playback == PLAY_PLAYING && !g_user_stopped) {
            g_playback = PLAY_ENDED;
            g_position_ms = g_duration_ms;
            SaveSettings();
            StopTicker();
            if (!NextTrack(1, false) && g_screen == SCR_NOW) {
                UpdateNowPlaying(false, MOS_REFRESH_PARTIAL);
            }
            return;
        }
        if (g_playback != PLAY_STOPPED && g_playback != PLAY_ERROR) {
            g_playback = PLAY_STOPPED;
            g_position_ms = 0;
            StopTicker();
        }
    }

    if (g_position_ms / 1000u == old_position / 1000u && g_playback == old_playback &&
        g_volume == old_volume && g_route == old_route) {
        return;
    }
    if (g_volume != old_volume || g_route != old_route) {
        SaveSettings();
    }
    if (g_screen == SCR_NOW) {
        UpdateNowPlaying(false, MOS_REFRESH_PARTIAL);
    }
}
