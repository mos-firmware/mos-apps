/* Audiobooks — the Audiobook bookplate.
 *
 * A read-only library of user/audiobooks/<Book>/ chapter MP3 folders and an
 * optional book.json (USER-AREA-CONTRACT section 6), with per-book private
 * resume stamps and chapter-level read-along mapping. Playback uses the
 * service-owned audio session/queue so audio and EOF advance continue while
 * the app is closed; the app never stops or pauses audio on suspend/close.
 */
#include <string.h>

#include "mos_api.h"
#include "ab_audio.h"
#include "ab_book.h"
#include "ab_store.h"
#include "ab_util.h"

#define AB_UI_MAX_WIDGETS 40
#define AB_RAIL_ROWS 12
#define AB_TICK_MS 2000
#define AB_TICK_CHUNKS 10
#define AB_TICKER_MAX_SPAWNS 8
#define AB_WARNED_MAX 16
#define AB_SKIP_MS 30000u

typedef enum {
    AB_VIEW_LIBRARY = 0,
    AB_VIEW_PLAYER = 1,
} AbView;

typedef struct {
    const struct mos_api* api;
    void* host;
    void* root;
    int32_t width;
    int32_t height;
    AbAudioCaps caps;
    bool canvas_ok;

    AbView view;
    AbLibrary lib;
    AbBook book;
    bool have_book;
    int32_t chapter;
    uint32_t position_ms;
    uint32_t duration_ms;

    bool attached;          /* our book owns the active session (or legacy audio) */
    bool legacy_playing;    /* old host: we started audio_play and not stopped it */
    uint32_t state;         /* observed mos_audio_playback_state_t */
    uint32_t source;        /* observed mos_audio_source_t */
    uint32_t route;
    int32_t volume;
    uint32_t interruptions;
    uint32_t flags;
    char error[MOS_AUDIO_SESSION_ERROR_MAX + 1];
    char remote_title[MOS_AUDIO_SESSION_TITLE_MAX + 1];

    bool queue_mode;        /* service BOOK queue is our current window */
    int32_t window_start;
    int32_t window_count;
    bool pending_valid;     /* observed ENDED: resume target for Play */
    int32_t pending_chapter;
    bool auto_continue;     /* player-open continuation across a window end */
    bool in_poll;
    int32_t follow_target;

    void* widgets[AB_UI_MAX_WIDGETS];
    int32_t widget_count;
    void* w_title;
    void* w_author;
    void* w_heading;
    void* w_state;
    void* w_pos;
    void* w_route;
    void* w_readalong;
    void* w_railcap;
    void* w_rail;
    void* w_progress;
    void* w_warn;
    void* w_lib_hint;
    void* w_lib_list;
    void* w_open_player;
    void* b_play;
    void* b_route;
    void* b_follow;
    void* b_stop;
    void* b_prev;
    void* b_next;
    void* b_minus;
    void* b_plus;
    void* b_library;

    int32_t rail_start;
    int32_t rail_rows;
    int32_t rail_shown_start;
    int32_t rail_shown_chapter;
    int32_t rail_shown_rows;
    uint32_t shown_ratio;
    int32_t progress_w;
    int32_t progress_h;

    int8_t play_enabled_shown;
    int8_t route_enabled_shown;
    int8_t stop_enabled_shown;
    int8_t minus_enabled_shown;
    int8_t plus_enabled_shown;
    int8_t prev_enabled_shown;
    int8_t next_enabled_shown;
    int8_t follow_shown;
    int8_t warn_shown;
    int8_t open_player_shown;

    bool ticker_alive;
    bool ticker_stop;
    bool suspended;
    int32_t ticker_spawns;
    uint32_t warned[AB_WARNED_MAX];
    int32_t warned_count;
    bool stamp_warned;
    bool ui_built;
} AbApp;

static AbApp s;

static void ab_poll_now(void);
static void ab_build_library(void);
static void ab_build_player(void);
static void ab_render_live(bool allow_refresh);

/* ------------------------------------------------------------------ helpers */

static void ab_toast(const char* text) {
    if (s.api != NULL && s.api->toast != NULL && text != NULL && text[0] != '\0') {
        s.api->toast(s.host, text);
    }
}

static void ab_display(uint32_t mode) {
    if (s.api != NULL && s.api->display_refresh != NULL &&
        MOS_HAS_FIELD(s.api, display_refresh)) {
        s.api->display_refresh(s.host, mode);
    }
}

static const char* ab_rc_text(int32_t rc) {
    switch (rc) {
        case MOS_OK: return "ok";
        case MOS_ERR_INVALID: return "invalid request";
        case MOS_ERR_NOMEM: return "out of memory";
        case MOS_ERR_UNSUPPORTED: return "not supported on this host";
        case MOS_ERR_DENIED: return "audio permission denied";
        case MOS_ERR_IO: return "audio file unavailable";
        case MOS_ERR_BUSY: return "busy (call or recording)";
        case MOS_ERR_TIMEOUT: return "timed out";
        default: return "audio error";
    }
}

static void ab_toast_rc(const char* action, int32_t rc) {
    char msg[AB_WARN_MAX];
    msg[0] = '\0';
    ab_cat(msg, sizeof(msg), action);
    ab_cat(msg, sizeof(msg), ": ");
    ab_cat(msg, sizeof(msg), ab_rc_text(rc));
    ab_toast(msg);
}

static bool ab_set_text(void* widget, const char* text) {
    if (widget == NULL || s.api == NULL || s.api->set_text == NULL) {
        return false;
    }
    const char* current = s.api->get_text != NULL ? s.api->get_text(s.host, widget) : NULL;
    if (current != NULL && strcmp(current, text) == 0) {
        return false;
    }
    s.api->set_text(s.host, widget, text);
    return true;
}

static bool ab_set_visible(void* widget, bool visible, int8_t* shown) {
    if (widget == NULL || s.api == NULL || s.api->set_visible == NULL) {
        return false;
    }
    if (shown != NULL && *shown == (int8_t)visible) {
        return false;
    }
    s.api->set_visible(s.host, widget, visible);
    if (shown != NULL) {
        *shown = (int8_t)visible;
    }
    return true;
}

static bool ab_set_enabled(void* widget, bool enabled, int8_t* shown) {
    if (widget == NULL || s.api == NULL || s.api->set_enabled == NULL) {
        return false;
    }
    if (shown != NULL && *shown == (int8_t)enabled) {
        return false;
    }
    s.api->set_enabled(s.host, widget, enabled);
    if (shown != NULL) {
        *shown = (int8_t)enabled;
    }
    return true;
}

static void* ab_track(void* widget) {
    if (widget != NULL && s.widget_count < AB_UI_MAX_WIDGETS) {
        s.widgets[s.widget_count++] = widget;
    }
    return widget;
}

static void* ab_label(mos_rect_t rect, const char* text, int32_t font, bool filled) {
    if (s.api == NULL || s.api->label == NULL) {
        return NULL;
    }
    void* widget = s.api->label(s.host, s.root, rect, text != NULL ? text : "");
    if (widget != NULL && s.api->set_style != NULL) {
        mos_style_t style;
        memset(&style, 0, sizeof(style));
        style.font_size = font;
        style.align = MOS_ALIGN_LEFT;
        style.radius = -1;
        style.border = 0;
        style.filled = filled;
        s.api->set_style(s.host, widget, &style);
    }
    return ab_track(widget);
}

static void* ab_button(mos_rect_t rect, const char* text, mos_event_cb cb, void* ctx) {
    if (s.api == NULL || s.api->button == NULL) {
        return NULL;
    }
    return ab_track(s.api->button(s.host, s.root, rect, text, cb, ctx));
}

static void* ab_list_widget(mos_rect_t rect, mos_event_cb cb) {
    if (s.api == NULL || s.api->list == NULL) {
        return NULL;
    }
    return ab_track(s.api->list(s.host, s.root, rect, cb, NULL));
}

static void ab_ui_teardown(void) {
    if (s.api != NULL && s.api->destroy != NULL) {
        for (int32_t i = 0; i < s.widget_count; ++i) {
            if (s.widgets[i] != NULL) {
                s.api->destroy(s.host, s.widgets[i]);
            }
        }
    }
    s.widget_count = 0;
    s.w_title = s.w_author = s.w_heading = s.w_state = s.w_pos = NULL;
    s.w_route = s.w_readalong = s.w_railcap = s.w_rail = s.w_progress = s.w_warn = NULL;
    s.w_lib_hint = s.w_lib_list = s.w_open_player = NULL;
    s.b_play = s.b_route = s.b_follow = s.b_stop = s.b_prev = s.b_next = NULL;
    s.b_minus = s.b_plus = s.b_library = NULL;
    s.rail_shown_start = -1;
    s.rail_shown_chapter = -1;
    s.rail_shown_rows = -1;
    s.shown_ratio = 0xFFFFFFFFu;
    s.play_enabled_shown = -1;
    s.route_enabled_shown = -1;
    s.stop_enabled_shown = -1;
    s.minus_enabled_shown = -1;
    s.plus_enabled_shown = -1;
    s.prev_enabled_shown = -1;
    s.next_enabled_shown = -1;
    s.follow_shown = -1;
    s.warn_shown = -1;
    s.open_player_shown = -1;
}

/* --------------------------------------------------------------- text build */

static const char* ab_interrupt_text(uint32_t bits, char* out, size_t cap) {
    out[0] = '\0';
    if ((bits & MOS_AUDIO_INTERRUPT_CALL) != 0) {
        ab_cat(out, cap, "call in progress");
    }
    if ((bits & MOS_AUDIO_INTERRUPT_RING) != 0) {
        if (out[0] != '\0') {
            ab_cat(out, cap, " + ");
        }
        ab_cat(out, cap, "ring in progress");
    }
    if ((bits & MOS_AUDIO_INTERRUPT_RECORD) != 0) {
        if (out[0] != '\0') {
            ab_cat(out, cap, " + ");
        }
        ab_cat(out, cap, "recording in progress");
    }
    return out;
}

static void ab_state_text(char* out, size_t cap) {
    out[0] = '\0';
    if (!s.caps.audio) {
        ab_copy(out, cap, "Audio unavailable");
        return;
    }
    if (!s.caps.session) {
        if (!s.caps.info) {
            ab_copy(out, cap, "Audio status unavailable");
            return;
        }
        if (s.legacy_playing) {
            if (s.state == MOS_AUDIO_PLAYBACK_PLAYING) {
                ab_copy(out, cap, "Playing");
            } else if (s.state == MOS_AUDIO_PLAYBACK_PAUSED) {
                ab_copy(out, cap, "Paused");
            } else if (s.state == MOS_AUDIO_PLAYBACK_ERROR) {
                ab_copy(out, cap, "Playback error");
            } else {
                ab_copy(out, cap, s.pending_valid ? "Ended" : "Stopped");
            }
        } else if (s.state == MOS_AUDIO_PLAYBACK_PLAYING) {
            ab_copy(out, cap, "Other audio playing");
        } else if (s.state == MOS_AUDIO_PLAYBACK_PAUSED) {
            ab_copy(out, cap, "Other audio paused");
        } else if (s.state == MOS_AUDIO_PLAYBACK_ERROR) {
            ab_copy(out, cap, "Playback error");
        } else {
            ab_copy(out, cap, "Stopped");
        }
        return;
    }
    if (s.source == MOS_AUDIO_SOURCE_MUSIC) {
        if (s.state == MOS_AUDIO_PLAYBACK_STARTING) {
            ab_copy(out, cap, "Music starting");
        } else if (s.state == MOS_AUDIO_PLAYBACK_PLAYING) {
            ab_copy(out, cap, "Music playing");
        } else if (s.state == MOS_AUDIO_PLAYBACK_PAUSED) {
            ab_copy(out, cap, "Music paused");
        } else if (s.state == MOS_AUDIO_PLAYBACK_ERROR) {
            ab_copy(out, cap, "Music error");
        } else if ((s.flags & MOS_AUDIO_SESSION_FLAG_ENDED) != 0) {
            ab_copy(out, cap, "Music ended");
        } else {
            ab_copy(out, cap, "Music stopped");
        }
    } else if (s.source == MOS_AUDIO_SOURCE_VOICE) {
        if (s.state == MOS_AUDIO_PLAYBACK_STARTING) {
            ab_copy(out, cap, "Voice note starting");
        } else if (s.state == MOS_AUDIO_PLAYBACK_PLAYING) {
            ab_copy(out, cap, "Voice note playing");
        } else if (s.state == MOS_AUDIO_PLAYBACK_PAUSED) {
            ab_copy(out, cap, "Voice note paused");
        } else if (s.state == MOS_AUDIO_PLAYBACK_ERROR) {
            ab_copy(out, cap, "Voice note error");
        } else {
            ab_copy(out, cap, "Voice note stopped");
        }
    } else if (s.source == MOS_AUDIO_SOURCE_BOOK) {
        if (!s.attached) {
            ab_copy(out, cap, "Another audiobook is active");
            return;
        }
        if (s.state == MOS_AUDIO_PLAYBACK_STARTING) {
            ab_copy(out, cap, "Starting");
        } else if (s.state == MOS_AUDIO_PLAYBACK_PLAYING) {
            ab_copy(out, cap, "Playing");
        } else if (s.state == MOS_AUDIO_PLAYBACK_PAUSED) {
            ab_copy(out, cap, "Paused");
        } else if (s.state == MOS_AUDIO_PLAYBACK_ERROR) {
            ab_copy(out, cap, "Playback error");
        } else if ((s.flags & MOS_AUDIO_SESSION_FLAG_ENDED) != 0) {
            ab_copy(out, cap, "Ended");
        } else {
            ab_copy(out, cap, "Stopped");
        }
        if (s.interruptions != 0) {
            char intr[80];
            ab_interrupt_text(s.interruptions, intr, sizeof(intr));
            if (intr[0] != '\0') {
                ab_cat(out, cap, " - ");
                ab_cat(out, cap, intr);
            }
        }
        if (s.state == MOS_AUDIO_PLAYBACK_ERROR && s.error[0] != '\0') {
            ab_cat(out, cap, ": ");
            ab_cat(out, cap, s.error);
        }
        return;
    } else {
        ab_copy(out, cap, "Stopped");
        return;
    }
    if (s.state == MOS_AUDIO_PLAYBACK_ERROR && s.error[0] != '\0') {
        ab_cat(out, cap, ": ");
        ab_cat(out, cap, s.error);
    }
}

static void ab_position_text(char* out, size_t cap) {
    out[0] = '\0';
    if (!s.have_book || s.book.chapter_count <= 0) {
        ab_copy(out, cap, "--:-- / --:--");
        return;
    }
    char pos[16];
    char dur[16];
    ab_fmt_time(pos, sizeof(pos), s.position_ms);
    ab_copy(out, cap, pos);
    ab_cat(out, cap, " / ");
    if (s.duration_ms > 0) {
        ab_fmt_time(dur, sizeof(dur), s.duration_ms);
        ab_cat(out, cap, dur);
    } else {
        ab_cat(out, cap, "--:--");
    }
}

static void ab_route_text(char* out, size_t cap) {
    out[0] = '\0';
    if (!s.caps.audio) {
        ab_copy(out, cap, "Route unavailable");
        return;
    }
    ab_copy(out, cap, s.route == MOS_AUDIO_ROUTE_BT ? "Headphones" : "Speaker");
    if (s.volume >= 0) {
        char num[16];
        ab_u32_buf((uint32_t)s.volume, num, sizeof(num));
        ab_cat(out, cap, " - Volume ");
        ab_cat(out, cap, num);
    }
}

static void ab_book_warning_text(char* out, size_t cap) {
    out[0] = '\0';
    if (!s.have_book) {
        return;
    }
    if (s.book.warn[0] != '\0') {
        ab_copy(out, cap, s.book.warn);
    }
    if (s.book.map_warn[0] != '\0') {
        if (out[0] != '\0') {
            ab_cat(out, cap, "; ");
        }
        ab_cat(out, cap, s.book.map_warn);
    }
    if (s.book.chapter_count > (int32_t)MOS_AUDIO_QUEUE_MAX_ENTRIES) {
        if (out[0] != '\0') {
            ab_cat(out, cap, "; ");
        }
        ab_cat(out, cap, "16-entry queue window; next window continues only while open");
    }
}

static void ab_readalong_text(char* out, size_t cap) {
    s.follow_target = -1;
    out[0] = '\0';
    if (!s.have_book || s.book.chapter_count <= 0) {
        ab_copy(out, cap, "Read-along: off");
        return;
    }
    if (!s.book.mapping_valid) {
        ab_copy(out, cap, "Read-along: off (no valid text mapping)");
        return;
    }
    if (s.book.text_kind == AB_TEXT_EPUB) {
        ab_copy(out, cap, "Read-along: off - EPUB spine mapping pending reader support");
        return;
    }
    if (!s.book.mapping_enabled) {
        ab_copy(out, cap, "Read-along: off (paired text identity not usable)");
        return;
    }
    mos_reading_context_t ctx;
    if (!ab_audio_reading_snapshot(s.api, &s.caps, &ctx)) {
        ab_copy(out, cap, "Read-along: off - reader context unavailable");
        return;
    }
    if ((ctx.flags & MOS_READING_CTX_ACTIVE) == 0) {
        ab_copy(out, cap, "Read-along: off - no book open in mReader");
        return;
    }
    if ((ctx.flags & MOS_READING_CTX_HAS_BOOK_ID) == 0) {
        ab_copy(out, cap, "Read-along: off - reader has no book_id");
        return;
    }
    if (!ab_eq(ctx.book_id, s.book.book_id)) {
        ab_copy(out, cap, "Read-along: off - reader book_id mismatch");
        return;
    }
    int32_t target = -1;
    if ((ctx.flags & MOS_READING_CTX_HAS_CHAPTER) != 0) {
        int32_t offset = 0;
        if ((ctx.flags & MOS_READING_CTX_HAS_OFFSET) != 0 && ctx.offset > 0) {
            offset = ctx.offset > 0x7fffffff ? 0x7fffffff : (int32_t)ctx.offset;
        }
        target = ab_map_text_to_audio(&s.book, ctx.chapter_index, offset);
    }
    int32_t text_ch = -1;
    int32_t text_off = 0;
    int32_t spine = -1;
    bool mapped_audio = ab_map_audio_to_text(&s.book, s.chapter, &text_ch, &text_off, &spine);
    if ((ctx.flags & MOS_READING_CTX_HAS_CHAPTER) == 0) {
        ab_cat(out, cap, "Read-along: reader chapter unknown; audio only");
    } else {
        char num[16];
        ab_cat(out, cap, "Read-along: text ch ");
        ab_i32_buf(ctx.chapter_index, num, sizeof(num));
        ab_cat(out, cap, num);
        if (target < 0) {
            ab_cat(out, cap, " before first mapped audio chapter");
        } else {
            ab_cat(out, cap, " -> audio ch ");
            ab_i32_buf(target, num, sizeof(num));
            ab_cat(out, cap, num);
        }
    }
    ab_cat(out, cap, " | ");
    if (mapped_audio) {
        char num[16];
        ab_cat(out, cap, "audio ");
        ab_i32_buf(s.chapter, num, sizeof(num));
        ab_cat(out, cap, num);
        ab_cat(out, cap, " text start ch ");
        ab_i32_buf(text_ch, num, sizeof(num));
        ab_cat(out, cap, num);
        ab_cat(out, cap, ", offset ");
        ab_i32_buf(text_off, num, sizeof(num));
        ab_cat(out, cap, num);
    } else {
        ab_cat(out, cap, "active audio chapter unmapped");
    }
    if ((ctx.flags & MOS_READING_CTX_HAS_CHAPTER) != 0 && target >= 0 &&
        target != s.chapter) {
        s.follow_target = target;
    }
}

static void ab_library_hint_text(char* out, size_t cap) {
    out[0] = '\0';
    if (!s.lib.storage_ok) {
        ab_copy(out, cap, "Storage unavailable - check the SD card and tap Refresh");
    } else if (!s.lib.area_found) {
        ab_copy(out, cap, "No audiobooks area. Put book folders in user/audiobooks and tap Refresh");
    } else if (s.lib.count == 0) {
        ab_copy(out, cap, "No audiobooks. Put book folders in user/audiobooks and tap Refresh");
        if (s.lib.warn[0] != '\0') {
            ab_cat(out, cap, " - ");
            ab_cat(out, cap, s.lib.warn);
        }
    } else {
        char num[16];
        ab_u32_buf((uint32_t)s.lib.count, num, sizeof(num));
        ab_copy(out, cap, num);
        ab_cat(out, cap, " book(s) - tap to play");
        bool any_warn = false;
        for (int32_t i = 0; i < s.lib.count; ++i) {
            if (s.lib.entries[i].warn_flag) {
                any_warn = true;
                break;
            }
        }
        if (any_warn) {
            ab_cat(out, cap, " - * has a warning");
        }
        if (s.lib.warn[0] != '\0') {
            ab_cat(out, cap, " - ");
            ab_cat(out, cap, s.lib.warn);
        }
    }
    if (s.caps.audio) {
        const char* status = NULL;
        if (s.caps.session) {
            if (s.source == MOS_AUDIO_SOURCE_BOOK && s.attached) {
                status = (s.state == MOS_AUDIO_PLAYBACK_PLAYING ||
                          s.state == MOS_AUDIO_PLAYBACK_STARTING)
                             ? "Audiobook playing"
                             : (s.state == MOS_AUDIO_PLAYBACK_PAUSED
                                    ? "Audiobook paused"
                                    : (s.state == MOS_AUDIO_PLAYBACK_ERROR
                                           ? "Audiobook error"
                                           : ((s.flags & MOS_AUDIO_SESSION_FLAG_ENDED) != 0
                                                  ? "Audiobook ended"
                                                  : "Audiobook stopped")));
            } else if (s.source == MOS_AUDIO_SOURCE_BOOK) {
                status = "Another audiobook active";
            } else if (s.source == MOS_AUDIO_SOURCE_MUSIC) {
                status = "Music session active";
            } else if (s.source == MOS_AUDIO_SOURCE_VOICE) {
                status = "Voice note active";
            }
        } else if (s.legacy_playing) {
            status = s.state == MOS_AUDIO_PLAYBACK_PLAYING
                         ? "Audiobook playing"
                         : (s.state == MOS_AUDIO_PLAYBACK_PAUSED ? "Audiobook paused"
                                                                 : "Audiobook active");
        }
        if (status != NULL) {
            ab_cat(out, cap, " | ");
            ab_cat(out, cap, status);
        }
    }
}

/* ------------------------------------------------------------------- stamps */

static void ab_save_stamp(int32_t chapter, uint32_t position_ms) {
    if (!s.have_book || chapter < 0 || chapter >= s.book.chapter_count) {
        return;
    }
    if (!ab_stamp_save(s.api, s.book.folder, chapter, position_ms)) {
        if (!s.stamp_warned) {
            s.stamp_warned = true;
            ab_toast("Could not save the resume position");
        }
    }
}

static void ab_query_state(void);

static void ab_sync_stamp(void) {
    if (!s.have_book || s.book.chapter_count <= 0 || !s.caps.audio) {
        return;
    }
    ab_query_state();
    if (s.caps.session) {
        if (!s.attached) {
            return;
        }
    } else if (!s.legacy_playing) {
        return;
    }
    if (s.pending_valid) {
        ab_save_stamp(s.pending_chapter, 0);
    } else {
        ab_save_stamp(s.chapter, s.position_ms);
    }
}

static void ab_warn_once_toast(void) {
    if (!s.have_book || s.book.folder[0] == '\0') {
        return;
    }
    char text[AB_WARN_MAX * 2 + 8];
    ab_book_warning_text(text, sizeof(text));
    if (text[0] == '\0') {
        return;
    }
    uint32_t h = ab_hash(s.book.folder);
    for (int32_t i = 0; i < s.warned_count; ++i) {
        if (s.warned[i] == h) {
            return;
        }
    }
    if (s.warned_count < AB_WARNED_MAX) {
        s.warned[s.warned_count++] = h;
    }
    ab_toast(text);
}

/* ----------------------------------------------------------------- playback */

static bool ab_full_audio_path(const AbBook* book, int32_t index, char* out, size_t cap) {
    out[0] = '\0';
    if (book == NULL || index < 0 || index >= book->chapter_count) {
        return false;
    }
    char prefix[AB_PATH_MAX + 1];
    prefix[0] = '\0';
    if (!ab_cat(prefix, sizeof(prefix), "user/audiobooks/") ||
        !ab_cat(prefix, sizeof(prefix), book->folder) ||
        !ab_cat(prefix, sizeof(prefix), "/") ||
        !ab_cat(out, cap, prefix) ||
        !ab_cat(out, cap, book->chapters[index].audio)) {
        return false;
    }
    return strlen(out) <= AB_PATH_MAX;
}

static bool ab_path_suffix_match(const char* full, const char* snapshot) {
    if (full == NULL || snapshot == NULL) {
        return false;
    }
    size_t fl = strlen(full);
    size_t sl = strlen(snapshot);
    if (sl == fl) {
        return ab_eq_ci(full, snapshot);
    }
    if (sl < fl) {
        return false;
    }
    if (!ab_eq_ci(snapshot + sl - fl, full)) {
        return false;
    }
    char before = snapshot[sl - fl - 1];
    return before == '/' || before == '\\';
}

static int32_t ab_find_chapter_by_path(const AbBook* book, const char* path) {
    for (int32_t i = 0; i < book->chapter_count; ++i) {
        char full[AB_PATH_MAX + 1];
        if (ab_full_audio_path(book, i, full, sizeof(full)) &&
            ab_path_suffix_match(full, path)) {
            return i;
        }
    }
    return -1;
}

static bool ab_parse_session_folder(const char* path, char* folder, size_t folder_cap,
                                    char* audio, size_t audio_cap) {
    static const char mark[] = "user/audiobooks/";
    if (path == NULL) {
        return false;
    }
    const char* hit = NULL;
    for (const char* p = path; *p != '\0'; ++p) {
        if (strncmp(p, mark, sizeof(mark) - 1) == 0 && (p == path || p[-1] == '/')) {
            hit = p + sizeof(mark) - 1;
            break;
        }
    }
    if (hit == NULL) {
        return false;
    }
    const char* slash = strchr(hit, '/');
    if (slash == NULL) {
        return false;
    }
    size_t flen = (size_t)(slash - hit);
    if (flen == 0 || flen > AB_NAME_MAX || flen >= folder_cap) {
        return false;
    }
    memcpy(folder, hit, flen);
    folder[flen] = '\0';
    if (!ab_valid_rel_path(folder, false)) {
        return false;
    }
    const char* rest = slash + 1;
    if (!ab_valid_rel_path(rest, true) || strlen(rest) >= audio_cap) {
        return false;
    }
    ab_copy(audio, audio_cap, rest);
    return true;
}

static void ab_queue_clear(void) {
    if (!s.caps.queue) {
        return;
    }
    static mos_audio_queue_t q;
    memset(&q, 0, sizeof(q));
    q.struct_size = (uint32_t)sizeof(q);
    q.version = MOS_AUDIO_QUEUE_VERSION;
    q.count = 0;
    q.start_index = 0;
    q.flags = 0;
    (void)s.api->audio_queue_set(s.host, &q, (uint32_t)sizeof(q), MOS_AUDIO_SOURCE_BOOK, 0);
}

static void ab_window_for(const AbBook* book, int32_t chapter, int32_t* start, int32_t* index,
                          int32_t* count) {
    int32_t n = book->chapter_count;
    int32_t ws = 0;
    if (n > (int32_t)MOS_AUDIO_QUEUE_MAX_ENTRIES) {
        ws = chapter - ((int32_t)MOS_AUDIO_QUEUE_MAX_ENTRIES / 2 - 1);
        if (ws < 0) {
            ws = 0;
        }
        if (ws > n - (int32_t)MOS_AUDIO_QUEUE_MAX_ENTRIES) {
            ws = n - (int32_t)MOS_AUDIO_QUEUE_MAX_ENTRIES;
        }
    }
    int32_t c = n - ws;
    if (c > (int32_t)MOS_AUDIO_QUEUE_MAX_ENTRIES) {
        c = (int32_t)MOS_AUDIO_QUEUE_MAX_ENTRIES;
    }
    *start = ws;
    *index = chapter - ws;
    *count = c;
}

static void ab_query_state(void);

static bool ab_start_chapter(int32_t chapter, uint32_t position_ms, bool poll_after) {
    if (!s.have_book || chapter < 0 || chapter >= s.book.chapter_count) {
        return false;
    }
    if (!s.caps.audio) {
        ab_toast("Audio unavailable on this host");
        return false;
    }
    char full[AB_PATH_MAX + 1];
    if (!ab_full_audio_path(&s.book, chapter, full, sizeof(full))) {
        ab_toast("Chapter path is not usable");
        return false;
    }
    char title[MOS_AUDIO_SESSION_TITLE_MAX + 1];
    ab_copy(title, sizeof(title), s.book.chapters[chapter].title);
    bool started = false;
    bool queue_failed = false;
    if (s.caps.session) {
        if (s.caps.queue) {
            int32_t ws = 0;
            int32_t idx = 0;
            int32_t count = 0;
            ab_window_for(&s.book, chapter, &ws, &idx, &count);
            static mos_audio_queue_t queue;
            memset(&queue, 0, sizeof(queue));
            queue.struct_size = (uint32_t)sizeof(queue);
            queue.version = MOS_AUDIO_QUEUE_VERSION;
            queue.count = (uint32_t)count;
            queue.start_index = (uint32_t)idx;
            queue.flags = 0;
            bool paths_ok = true;
            for (int32_t i = 0; i < count; ++i) {
                char path[AB_PATH_MAX + 1];
                if (!ab_full_audio_path(&s.book, ws + i, path, sizeof(path))) {
                    paths_ok = false;
                    break;
                }
                if (!ab_copy(queue.paths[i], sizeof(queue.paths[i]), path)) {
                    paths_ok = false;
                    break;
                }
                /* A chapter title may be up to 128 bytes while a queue title
                 * holds 127: bound/truncate it rather than failing the queue. */
                (void)ab_copy(queue.titles[i], sizeof(queue.titles[i]),
                              s.book.chapters[ws + i].title);
            }
            int32_t rc = paths_ok ? s.api->audio_queue_set(s.host, &queue,
                                                           (uint32_t)sizeof(queue),
                                                           MOS_AUDIO_SOURCE_BOOK, 0)
                                  : MOS_ERR_INVALID;
            if (rc == MOS_OK) {
                int32_t rc2 = s.api->audio_queue_start(s.host, MOS_AUDIO_SOURCE_BOOK,
                                                       (uint32_t)idx);
                if (rc2 == MOS_OK) {
                    started = true;
                    s.queue_mode = true;
                    s.window_start = ws;
                    s.window_count = count;
                } else if (rc2 == MOS_ERR_BUSY || rc2 == MOS_ERR_DENIED) {
                    ab_toast_rc("Cannot play", rc2);
                    return false;
                } else {
                    ab_queue_clear();
                    queue_failed = true;
                    ab_toast_rc("Queue start failed; playing one chapter at a time", rc2);
                }
            } else if (rc == MOS_ERR_BUSY || rc == MOS_ERR_DENIED) {
                ab_toast_rc("Cannot play", rc);
                return false;
            } else {
                queue_failed = true;
                ab_toast_rc("Queue unavailable; playing one chapter at a time", rc);
            }
        }
        if (!started) {
            int32_t rc = s.api->audio_play_session(s.host, full, title,
                                                   MOS_AUDIO_SOURCE_BOOK, 0);
            if (rc != MOS_OK) {
                ab_toast_rc("Cannot play", rc);
                return false;
            }
            started = true;
            s.queue_mode = false;
        }
    } else {
        if (s.legacy_playing) {
            (void)s.api->audio_stop(s.host);
            s.legacy_playing = false;
        }
        int32_t rc = s.api->audio_play(s.host, full, 0);
        if (rc != MOS_OK) {
            ab_toast_rc("Cannot play", rc);
            return false;
        }
        started = true;
        s.legacy_playing = true;
        s.queue_mode = false;
    }
    if (!started) {
        return false;
    }
    (void)queue_failed;
    s.chapter = chapter;
    s.position_ms = position_ms;
    s.pending_valid = false;
    s.auto_continue = s.caps.session;
    if (position_ms > 0 && s.caps.seek) {
        int32_t rc = s.api->audio_seek_ms(s.host, position_ms);
        if (rc != MOS_OK) {
            s.position_ms = 0;
            ab_toast_rc("Could not resume at the saved position", rc);
        }
    }
    ab_save_stamp(chapter, s.position_ms);
    if (poll_after) {
        ab_poll_now();
    }
    return true;
}

/* ------------------------------------------------------------- state update */

static void ab_query_state(void) {
    if (s.caps.session) {
        mos_audio_session_t snap;
        if (ab_audio_session_snapshot(s.api, &s.caps, &snap) == MOS_OK) {
            s.source = snap.source;
            s.state = snap.state;
            s.route = snap.route;
            s.volume = snap.volume;
            s.interruptions = snap.interruptions;
            s.flags = snap.flags;
            ab_copy(s.error, sizeof(s.error), snap.error);
            ab_copy(s.remote_title, sizeof(s.remote_title), snap.title);
            bool ours = false;
            int32_t path_chapter = -1;
            if (snap.source == MOS_AUDIO_SOURCE_BOOK && s.have_book &&
                s.book.chapter_count > 0) {
                path_chapter = ab_find_chapter_by_path(&s.book, snap.path);
                ours = path_chapter >= 0;
            }
            s.attached = ours;
            if (ours) {
                int32_t derived = path_chapter;
                if (s.caps.queue) {
                    mos_audio_queue_info_t qi;
                    if (ab_audio_queue_snapshot(s.api, &s.caps, &qi) == MOS_OK) {
                        if (qi.source == MOS_AUDIO_SOURCE_BOOK && qi.count > 0 &&
                            qi.count <= (uint32_t)MOS_AUDIO_QUEUE_MAX_ENTRIES) {
                            if (s.queue_mode && (int32_t)qi.count == s.window_count &&
                                s.window_start >= 0 && (int32_t)qi.index < s.window_count) {
                                int32_t qch = s.window_start + (int32_t)qi.index;
                                if (qch >= 0 && qch < s.book.chapter_count) {
                                    derived = qch;
                                }
                            } else if (!s.queue_mode && (int32_t)qi.index <= path_chapter) {
                                int32_t ws = path_chapter - (int32_t)qi.index;
                                if (ws >= 0 && ws + (int32_t)qi.count <= s.book.chapter_count) {
                                    s.window_start = ws;
                                    s.window_count = (int32_t)qi.count;
                                    s.queue_mode = true;
                                }
                            } else if (s.queue_mode &&
                                       (int32_t)qi.count != s.window_count) {
                                s.queue_mode = false;
                            }
                        } else {
                            s.queue_mode = false;
                        }
                    }
                } else {
                    s.queue_mode = false;
                }
                s.chapter = derived;
                s.position_ms = snap.position_ms;
                s.duration_ms = snap.duration_ms;
                s.pending_valid = false;
                if (snap.state == MOS_AUDIO_PLAYBACK_IDLE &&
                    (snap.flags & MOS_AUDIO_SESSION_FLAG_ENDED) != 0) {
                    int32_t next = derived + 1 < s.book.chapter_count ? derived + 1 : -1;
                    s.pending_valid = true;
                    s.pending_chapter = next >= 0 ? next : derived;
                    if (next < 0) {
                        s.auto_continue = false;
                    }
                }
            }
        }
    } else if (s.caps.audio) {
        mos_audio_info_t info;
        if (ab_audio_legacy_snapshot(s.api, &s.caps, &info) == MOS_OK) {
            s.route = info.route;
            s.volume = info.volume;
            uint32_t st = MOS_AUDIO_PLAYBACK_IDLE;
            if (info.state == MOS_AUDIO_PLAYING) {
                st = MOS_AUDIO_PLAYBACK_PLAYING;
            } else if (info.state == MOS_AUDIO_PAUSED) {
                st = MOS_AUDIO_PLAYBACK_PAUSED;
            } else if (info.state == MOS_AUDIO_ERROR) {
                st = MOS_AUDIO_PLAYBACK_ERROR;
            }
            s.error[0] = '\0';
            s.interruptions = 0;
            s.flags = 0;
            if (s.legacy_playing) {
                s.state = st;
                s.source = MOS_AUDIO_SOURCE_BOOK;
                s.position_ms = info.position_ms;
                s.duration_ms = info.duration_ms;
                s.pending_valid = false;
                if (st == MOS_AUDIO_PLAYBACK_IDLE) {
                    s.attached = false;
                    if (info.duration_ms > 0 && info.position_ms >= info.duration_ms) {
                        int32_t next = s.chapter + 1 < s.book.chapter_count ? s.chapter + 1 : -1;
                        s.pending_valid = true;
                        s.pending_chapter = next >= 0 ? next : s.chapter;
                    }
                    s.auto_continue = false;
                } else {
                    s.attached = true;
                }
            } else {
                s.state = st;
                s.source = st == MOS_AUDIO_PLAYBACK_IDLE ? MOS_AUDIO_SOURCE_NONE
                                                          : MOS_AUDIO_SOURCE_MUSIC;
                s.attached = false;
                s.pending_valid = false;
            }
        }
    }
}

static void ab_auto_continue(void) {
    if (s.suspended || !s.auto_continue || !s.caps.session || !s.attached ||
        !s.have_book || !s.pending_valid) {
        return;
    }
    if (s.state != MOS_AUDIO_PLAYBACK_IDLE ||
        (s.flags & MOS_AUDIO_SESSION_FLAG_ENDED) == 0) {
        return;
    }
    int32_t target = s.pending_chapter;
    if (target < 0 || target >= s.book.chapter_count || target == s.chapter) {
        return;
    }
    if (!ab_start_chapter(target, 0, false)) {
        s.auto_continue = false;
        return;
    }
    ab_query_state();
}

/* --------------------------------------------------------------------- UI */

static void ab_rail_geometry(int32_t* start, int32_t* rows) {
    int32_t n = s.have_book ? s.book.chapter_count : 0;
    if (n <= 0) {
        *start = 0;
        *rows = 0;
        return;
    }
    *rows = n < AB_RAIL_ROWS ? n : AB_RAIL_ROWS;
    int32_t st = s.chapter - (AB_RAIL_ROWS / 2 - 1);
    if (st < 0) {
        st = 0;
    }
    if (st > n - *rows) {
        st = n - *rows;
    }
    *start = st;
}

static bool ab_sync_rail(void) {
    if (s.w_rail == NULL || s.api == NULL) {
        return false;
    }
    int32_t start = 0;
    int32_t rows = 0;
    ab_rail_geometry(&start, &rows);
    if (start == s.rail_shown_start && s.chapter == s.rail_shown_chapter &&
        rows == s.rail_shown_rows) {
        return false;
    }
    s.rail_shown_start = start;
    s.rail_shown_chapter = s.chapter;
    s.rail_shown_rows = rows;
    s.rail_start = start;
    s.rail_rows = rows;
    if (s.api->clear != NULL) {
        s.api->clear(s.host, s.w_rail);
    }
    if (s.api->list_row_add == NULL) {
        return true;
    }
    for (int32_t i = 0; i < rows; ++i) {
        int32_t ch = start + i;
        char row[AB_TITLE_MAX + 16];
        row[0] = '\0';
        if (ch == s.chapter) {
            ab_cat(row, sizeof(row), "> ");
        } else {
            ab_cat(row, sizeof(row), "  ");
        }
        char num[16];
        ab_i32_buf(ch + 1, num, sizeof(num));
        ab_cat(row, sizeof(row), num);
        ab_cat(row, sizeof(row), ". ");
        if (ch >= 0 && ch < s.book.chapter_count) {
            ab_cat(row, sizeof(row), s.book.chapters[ch].title);
        }
        s.api->list_row_add(s.host, s.w_rail, row);
    }
    return true;
}

static bool ab_draw_progress(bool force) {
    if (!s.canvas_ok || s.w_progress == NULL) {
        return false;
    }
    uint32_t ratio = 0;
    if (s.duration_ms > 0) {
        uint32_t ps = s.position_ms / 1000u;
        uint32_t ds = s.duration_ms / 1000u;
        if (ds == 0) {
            ratio = s.position_ms >= s.duration_ms ? 1000u : 0u;
        } else {
            ratio = (ps * 1000u) / ds;
            if (ratio > 1000u) {
                ratio = 1000u;
            }
        }
    }
    if (!force && ratio == s.shown_ratio) {
        return false;
    }
    s.shown_ratio = ratio;
    int32_t w = s.progress_w;
    int32_t h = s.progress_h;
    if (w <= 0 || h <= 0) {
        return false;
    }
    s.api->canvas_clear(s.host, s.w_progress, 255);
    mos_rect_t outer = {0, 0, w, h};
    s.api->canvas_rect(s.host, s.w_progress, outer, 0, 2, false);
    if (ratio > 0) {
        int32_t fill = ((w - 8) * (int32_t)ratio) / 1000;
        if (fill > 0) {
            mos_rect_t bar = {4, 4, fill, h - 8};
            s.api->canvas_rect(s.host, s.w_progress, bar, 0, 0, true);
        }
    }
    s.api->canvas_commit(s.host, s.w_progress);
    return true;
}

static void ab_render_live(bool allow_refresh) {
    if (!s.ui_built || s.api == NULL) {
        return;
    }
    bool changed = false;
    if (s.view == AB_VIEW_LIBRARY) {
        if (s.w_lib_hint != NULL) {
            char hint[AB_WARN_MAX * 2];
            ab_library_hint_text(hint, sizeof(hint));
            if (ab_set_text(s.w_lib_hint, hint)) {
                changed = true;
            }
        }
        if (ab_set_visible(s.w_open_player, s.have_book, &s.open_player_shown)) {
            changed = true;
        }
        if (changed && allow_refresh) {
            ab_display(MOS_REFRESH_PARTIAL);
        }
        return;
    }
    if (!s.have_book) {
        return;
    }
    char heading[AB_TITLE_MAX + 8];
    heading[0] = '\0';
    if (s.book.chapter_count <= 0) {
        ab_copy(heading, sizeof(heading), "No playable chapters");
    } else if (s.chapter >= 0 && s.chapter < s.book.chapter_count) {
        ab_copy(heading, sizeof(heading), s.book.chapters[s.chapter].title);
    } else {
        ab_copy(heading, sizeof(heading), "Select a chapter");
    }
    if (ab_set_text(s.w_heading, heading)) {
        changed = true;
    }
    char state[AB_WARN_MAX];
    ab_state_text(state, sizeof(state));
    if (ab_set_text(s.w_state, state)) {
        changed = true;
    }
    char pos[40];
    ab_position_text(pos, sizeof(pos));
    if (ab_set_text(s.w_pos, pos)) {
        changed = true;
    }
    char route[AB_WARN_MAX];
    ab_route_text(route, sizeof(route));
    if (ab_set_text(s.w_route, route)) {
        changed = true;
    }
    char readalong[AB_WARN_MAX];
    ab_readalong_text(readalong, sizeof(readalong));
    if (ab_set_text(s.w_readalong, readalong)) {
        changed = true;
    }
    char warning[AB_WARN_MAX * 2 + 8];
    ab_book_warning_text(warning, sizeof(warning));
    if (ab_set_text(s.w_warn, warning)) {
        changed = true;
    }
    bool show_warn = warning[0] != '\0';
    if (ab_set_visible(s.w_warn, show_warn, &s.warn_shown)) {
        changed = true;
    }
    int32_t rail_start = 0;
    int32_t rail_rows = 0;
    ab_rail_geometry(&rail_start, &rail_rows);
    if (ab_sync_rail()) {
        changed = true;
    }
    char railcap[64];
    railcap[0] = '\0';
    if (s.book.chapter_count <= 0) {
        ab_copy(railcap, sizeof(railcap), "Chapters - no playable files");
    } else {
        char a[16];
        char b[16];
        char n[16];
        ab_cat(railcap, sizeof(railcap), "Chapters ");
        ab_i32_buf(rail_start + 1, a, sizeof(a));
        ab_cat(railcap, sizeof(railcap), a);
        ab_cat(railcap, sizeof(railcap), "-");
        ab_i32_buf(rail_start + rail_rows, b, sizeof(b));
        ab_cat(railcap, sizeof(railcap), b);
        ab_cat(railcap, sizeof(railcap), " of ");
        ab_u32_buf((uint32_t)s.book.chapter_count, n, sizeof(n));
        ab_cat(railcap, sizeof(railcap), n);
    }
    if (ab_set_text(s.w_railcap, railcap)) {
        changed = true;
    }

    bool have_chapters = s.book.chapter_count > 0;
    bool active_ours;
    if (s.caps.session) {
        active_ours = s.attached && s.source == MOS_AUDIO_SOURCE_BOOK;
    } else {
        active_ours = s.legacy_playing && s.attached;
    }
    bool active_playing = active_ours &&
                          (s.state == MOS_AUDIO_PLAYBACK_STARTING ||
                           s.state == MOS_AUDIO_PLAYBACK_PLAYING);
    const char* play_text = active_playing ? "Pause" : "Play";
    if (ab_set_text(s.b_play, play_text)) {
        changed = true;
    }
    const char* route_text = s.route == MOS_AUDIO_ROUTE_BT ? "Headphones" : "Speaker";
    if (ab_set_text(s.b_route, route_text)) {
        changed = true;
    }
    bool can_follow = s.follow_target >= 0 && have_chapters;
    if (ab_set_visible(s.b_follow, can_follow, &s.follow_shown)) {
        changed = true;
    }
    bool can_seek = active_ours && s.caps.seek &&
                    (s.state == MOS_AUDIO_PLAYBACK_PLAYING ||
                     s.state == MOS_AUDIO_PLAYBACK_PAUSED ||
                     s.state == MOS_AUDIO_PLAYBACK_STARTING);
    if (ab_set_enabled(s.b_play, have_chapters, &s.play_enabled_shown)) {
        changed = true;
    }
    if (ab_set_enabled(s.b_route, s.caps.route, &s.route_enabled_shown)) {
        changed = true;
    }
    if (ab_set_enabled(s.b_stop, active_ours && have_chapters, &s.stop_enabled_shown)) {
        changed = true;
    }
    if (ab_set_enabled(s.b_minus, can_seek, &s.minus_enabled_shown)) {
        changed = true;
    }
    if (ab_set_enabled(s.b_plus, can_seek, &s.plus_enabled_shown)) {
        changed = true;
    }
    bool can_nav = have_chapters && s.book.chapter_count > 1;
    if (ab_set_enabled(s.b_prev, can_nav, &s.prev_enabled_shown)) {
        changed = true;
    }
    if (ab_set_enabled(s.b_next, can_nav, &s.next_enabled_shown)) {
        changed = true;
    }
    if (ab_draw_progress(false)) {
        changed = true;
    }
    if (changed && allow_refresh) {
        ab_display(MOS_REFRESH_PARTIAL);
    }
}

/* ---------------------------------------------------------------- callbacks */

static void cb_refresh(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget;
    (void)data;
    (void)ctx;
    if (event != MOS_EVENT_CLICK || s.api == NULL) {
        return;
    }
    ab_library_scan(s.api, &s.lib);
    if (s.view == AB_VIEW_LIBRARY) {
        ab_build_library();
        ab_render_live(false);
        ab_display(MOS_REFRESH_FULL);
    }
}

static void cb_open_player(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget;
    (void)data;
    (void)ctx;
    if (event != MOS_EVENT_CLICK || !s.have_book) {
        return;
    }
    ab_query_state();
    s.view = AB_VIEW_PLAYER;
    ab_build_player();
    ab_render_live(false);
    ab_display(MOS_REFRESH_FULL);
}

static void cb_library(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget;
    (void)data;
    (void)ctx;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    ab_sync_stamp();
    s.view = AB_VIEW_LIBRARY;
    if (s.api != NULL) {
        ab_library_scan(s.api, &s.lib);
    }
    ab_build_library();
    ab_render_live(false);
    ab_display(MOS_REFRESH_FULL);
}

static void cb_play(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget;
    (void)data;
    (void)ctx;
    if (event != MOS_EVENT_CLICK || !s.have_book) {
        return;
    }
    if (s.book.chapter_count <= 0) {
        ab_toast("No playable chapters in this book");
        return;
    }
    if (!s.caps.audio) {
        ab_toast("Audio unavailable on this host");
        return;
    }
    bool ours_session = s.caps.session && s.attached && s.source == MOS_AUDIO_SOURCE_BOOK;
    if (ours_session &&
        (s.state == MOS_AUDIO_PLAYBACK_STARTING || s.state == MOS_AUDIO_PLAYBACK_PLAYING)) {
        ab_sync_stamp();
        int32_t rc = s.api->audio_pause(s.host);
        if (rc != MOS_OK) {
            ab_toast_rc("Cannot pause", rc);
        }
        ab_poll_now();
        return;
    }
    if (ours_session && s.state == MOS_AUDIO_PLAYBACK_PAUSED) {
        int32_t rc = s.api->audio_resume(s.host);
        if (rc != MOS_OK) {
            ab_toast_rc("Cannot resume", rc);
        }
        ab_poll_now();
        return;
    }
    if (!s.caps.session && s.legacy_playing &&
        (s.state == MOS_AUDIO_PLAYBACK_PLAYING || s.state == MOS_AUDIO_PLAYBACK_PAUSED)) {
        ab_sync_stamp();
        int32_t rc = s.state == MOS_AUDIO_PLAYBACK_PAUSED ? s.api->audio_resume(s.host)
                                                          : s.api->audio_pause(s.host);
        if (rc != MOS_OK) {
            ab_toast_rc(s.state == MOS_AUDIO_PLAYBACK_PAUSED ? "Cannot resume" : "Cannot pause",
                        rc);
        }
        ab_poll_now();
        return;
    }
    int32_t target = s.chapter;
    uint32_t pos = s.position_ms;
    if (s.pending_valid) {
        target = s.pending_chapter;
        pos = 0;
    }
    ab_sync_stamp();
    if (target < 0 || target >= s.book.chapter_count) {
        target = 0;
        pos = 0;
    }
    ab_start_chapter(target, pos, true);
}

static void ab_switch_chapter(int32_t dir) {
    if (!s.have_book || s.book.chapter_count <= 0) {
        return;
    }
    if (!s.caps.audio) {
        ab_toast("Audio unavailable on this host");
        return;
    }
    int32_t target = s.chapter + dir;
    if (target < 0 || target >= s.book.chapter_count) {
        ab_toast(dir < 0 ? "First chapter" : "Last chapter");
        return;
    }
    ab_sync_stamp();
    if (s.caps.session && s.attached && s.source == MOS_AUDIO_SOURCE_BOOK && s.queue_mode &&
        s.window_start >= 0 && target >= s.window_start &&
        target < s.window_start + s.window_count) {
        int32_t rc = dir > 0 ? s.api->audio_next(s.host) : s.api->audio_prev(s.host);
        if (rc == MOS_OK) {
            s.chapter = target;
            s.position_ms = 0;
            s.pending_valid = false;
            ab_save_stamp(target, 0);
            ab_poll_now();
            return;
        }
        if (rc == MOS_ERR_BUSY || rc == MOS_ERR_DENIED) {
            ab_toast_rc(dir > 0 ? "Cannot go to the next chapter" : "Cannot go to the previous chapter",
                        rc);
            return;
        }
    }
    ab_start_chapter(target, 0, true);
}

static void cb_prev(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget;
    (void)data;
    (void)ctx;
    if (event == MOS_EVENT_CLICK) {
        ab_switch_chapter(-1);
    }
}

static void cb_next(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget;
    (void)data;
    (void)ctx;
    if (event == MOS_EVENT_CLICK) {
        ab_switch_chapter(1);
    }
}

static void cb_stop(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget;
    (void)data;
    (void)ctx;
    if (event != MOS_EVENT_CLICK || !s.have_book) {
        return;
    }
    if (!s.caps.audio) {
        ab_toast("Audio unavailable on this host");
        return;
    }
    ab_sync_stamp();
    if (s.caps.session) {
        if (!s.attached) {
            ab_toast("No audiobook is active");
            return;
        }
    } else if (!s.legacy_playing) {
        ab_toast("No audiobook is active");
        return;
    }
    int32_t rc = s.api->audio_stop(s.host);
    if (rc != MOS_OK) {
        ab_toast_rc("Cannot stop", rc);
        return;
    }
    if (!s.caps.session) {
        s.legacy_playing = false;
    }
    s.auto_continue = false;
    s.pending_valid = false;
    s.queue_mode = false;
    ab_poll_now();
    ab_toast("Stopped");
}

static void ab_seek_by(int32_t delta_ms) {
    if (!s.have_book || s.book.chapter_count <= 0) {
        return;
    }
    if (!s.caps.audio || !s.caps.seek) {
        ab_toast("Seeking is not supported on this host");
        return;
    }
    bool active_ours;
    if (s.caps.session) {
        active_ours = s.attached && s.source == MOS_AUDIO_SOURCE_BOOK;
    } else {
        active_ours = s.legacy_playing && s.attached;
    }
    if (!active_ours ||
        (s.state != MOS_AUDIO_PLAYBACK_PLAYING && s.state != MOS_AUDIO_PLAYBACK_PAUSED &&
         s.state != MOS_AUDIO_PLAYBACK_STARTING)) {
        ab_toast("No audiobook is active");
        return;
    }
    int64_t target = (int64_t)s.position_ms + (int64_t)delta_ms;
    if (target < 0) {
        target = 0;
    }
    if (s.duration_ms > 0 && target > (int64_t)s.duration_ms) {
        target = s.duration_ms;
    }
    int32_t rc = s.api->audio_seek_ms(s.host, (uint32_t)target);
    if (rc != MOS_OK) {
        ab_toast_rc("Cannot seek", rc);
        ab_poll_now();
        return;
    }
    s.position_ms = (uint32_t)target;
    ab_save_stamp(s.chapter, s.position_ms);
    ab_poll_now();
}

static void cb_minus(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget;
    (void)data;
    (void)ctx;
    if (event == MOS_EVENT_CLICK) {
        ab_seek_by(-(int32_t)AB_SKIP_MS);
    }
}

static void cb_plus(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget;
    (void)data;
    (void)ctx;
    if (event == MOS_EVENT_CLICK) {
        ab_seek_by((int32_t)AB_SKIP_MS);
    }
}

static void cb_route(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget;
    (void)data;
    (void)ctx;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (!s.caps.route) {
        ab_toast("Route switching is not supported on this host");
        return;
    }
    uint32_t target = s.route == MOS_AUDIO_ROUTE_BT ? MOS_AUDIO_ROUTE_LOCAL : MOS_AUDIO_ROUTE_BT;
    int32_t rc = s.api->audio_route(s.host, target);
    if (rc != MOS_OK) {
        ab_toast_rc("Cannot switch route", rc);
    }
    ab_poll_now();
}

static void cb_follow(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget;
    (void)data;
    (void)ctx;
    if (event != MOS_EVENT_CLICK || !s.have_book || s.follow_target < 0) {
        return;
    }
    if (!s.caps.audio) {
        ab_toast("Audio unavailable on this host");
        return;
    }
    int32_t target = s.follow_target;
    ab_sync_stamp();
    ab_start_chapter(target, 0, true);
}

static void cb_rail(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget;
    (void)ctx;
    if (event != MOS_EVENT_CLICK || data == NULL || !s.have_book) {
        return;
    }
    int32_t row = *(const int32_t*)data;
    if (row < 0 || row >= s.rail_rows) {
        return;
    }
    int32_t target = s.rail_start + row;
    if (target < 0 || target >= s.book.chapter_count || target == s.chapter) {
        return;
    }
    ab_sync_stamp();
    ab_start_chapter(target, 0, true);
}

static void cb_open_book(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget;
    (void)ctx;
    if (event != MOS_EVENT_CLICK || data == NULL) {
        return;
    }
    int32_t row = *(const int32_t*)data;
    if (row < 0 || row >= s.lib.count) {
        return;
    }
    char folder[AB_NAME_MAX + 1];
    const AbLibraryEntry* entry = &s.lib.entries[row];
    ab_copy(folder, sizeof(folder), entry->folder);
    bool conflict = entry->id_conflict;
    if (s.have_book && s.caps.session && s.attached &&
        s.source == MOS_AUDIO_SOURCE_BOOK && ab_eq(s.book.folder, folder) &&
        (s.state == MOS_AUDIO_PLAYBACK_STARTING || s.state == MOS_AUDIO_PLAYBACK_PLAYING ||
         s.state == MOS_AUDIO_PLAYBACK_PAUSED)) {
        s.view = AB_VIEW_PLAYER;
        ab_build_player();
        ab_render_live(false);
        ab_display(MOS_REFRESH_FULL);
        return;
    }
    ab_sync_stamp();
    if (!ab_book_open(s.api, folder, conflict, &s.book)) {
        s.have_book = false;
        ab_toast("Cannot read this book");
        return;
    }
    s.have_book = true;
    s.chapter = 0;
    s.position_ms = 0;
    s.duration_ms = 0;
    s.queue_mode = false;
    s.window_start = 0;
    s.window_count = 0;
    s.pending_valid = false;
    s.auto_continue = false;
    s.legacy_playing = false;
    s.state = MOS_AUDIO_PLAYBACK_IDLE;
    s.source = MOS_AUDIO_SOURCE_NONE;
    s.error[0] = '\0';
    s.follow_target = -1;
    if (s.book.chapter_count > 0) {
        int32_t ch = -1;
        uint32_t pos = 0;
        bool have_stamp = ab_stamp_load(s.api, folder, &ch, &pos) && ch >= 0 &&
                          ch < s.book.chapter_count;
        if (have_stamp) {
            s.chapter = ch;
            s.position_ms = pos;
        } else if (s.book.mapping_enabled) {
            mos_reading_context_t ctx;
            if (ab_audio_reading_snapshot(s.api, &s.caps, &ctx) &&
                (ctx.flags & MOS_READING_CTX_ACTIVE) != 0 &&
                (ctx.flags & MOS_READING_CTX_HAS_BOOK_ID) != 0 &&
                (ctx.flags & MOS_READING_CTX_HAS_CHAPTER) != 0 &&
                ab_eq(ctx.book_id, s.book.book_id)) {
                int32_t offset = 0;
                if ((ctx.flags & MOS_READING_CTX_HAS_OFFSET) != 0 && ctx.offset > 0) {
                    offset = ctx.offset > 0x7fffffff ? 0x7fffffff : (int32_t)ctx.offset;
                }
                int32_t target = ab_map_text_to_audio(&s.book, ctx.chapter_index, offset);
                if (target >= 0) {
                    s.chapter = target;
                }
            }
        }
    }
    s.view = AB_VIEW_PLAYER;
    ab_build_player();
    ab_render_live(false);
    ab_display(MOS_REFRESH_FULL);
    ab_warn_once_toast();
    if (s.book.chapter_count <= 0) {
        ab_poll_now();
        return;
    }
    if (s.caps.audio) {
        ab_start_chapter(s.chapter, s.position_ms, true);
    } else {
        ab_poll_now();
    }
}

/* -------------------------------------------------------------- view build */

static void ab_fill_library_rows(void) {
    if (s.w_lib_list == NULL || s.api == NULL || s.api->list_row_add == NULL) {
        return;
    }
    for (int32_t i = 0; i < s.lib.count; ++i) {
        const AbLibraryEntry* e = &s.lib.entries[i];
        char row[AB_TITLE_MAX + AB_AUTHOR_MAX + 32];
        row[0] = '\0';
        ab_cat(row, sizeof(row), e->title[0] != '\0' ? e->title : e->folder);
        if (e->author[0] != '\0') {
            ab_cat(row, sizeof(row), " - ");
            ab_cat(row, sizeof(row), e->author);
        }
        ab_cat(row, sizeof(row), " (");
        char num[16];
        ab_i32_buf(e->chapter_count, num, sizeof(num));
        ab_cat(row, sizeof(row), num);
        ab_cat(row, sizeof(row), " ch)");
        if (e->warn_flag) {
            ab_cat(row, sizeof(row), " *");
        }
        s.api->list_row_add(s.host, s.w_lib_list, row);
    }
}

static void ab_build_library(void) {
    ab_ui_teardown();
    s.ui_built = true;
    bool portrait = s.height >= 700;
    int32_t w = s.width;
    char hint[AB_WARN_MAX * 2];
    ab_library_hint_text(hint, sizeof(hint));
    if (portrait) {
        s.w_title = ab_label((mos_rect_t){24, 16, w - 48, 48}, "AUDIOBOOKS", 30, true);
        ab_label((mos_rect_t){24, 72, w - 48, 28}, "EX LIBRIS - user/audiobooks", 18, false);
        s.w_lib_hint = ab_label((mos_rect_t){24, 104, w - 48, 64}, hint, 16, false);
        s.w_lib_list = ab_list_widget((mos_rect_t){24, 176, w - 48, 844}, cb_open_book);
        ab_button((mos_rect_t){24, 1036, 200, 64}, "Refresh", cb_refresh, NULL);
        s.w_open_player = ab_button((mos_rect_t){240, 1036, 240, 64}, "Open player",
                                    cb_open_player, NULL);
    } else {
        s.w_title = ab_label((mos_rect_t){20, 8, w - 40, 36}, "AUDIOBOOKS", 26, true);
        ab_label((mos_rect_t){20, 48, w - 40, 22}, "EX LIBRIS - user/audiobooks", 16, false);
        s.w_lib_hint = ab_label((mos_rect_t){20, 72, w - 40, 26}, hint, 14, false);
        s.w_lib_list = ab_list_widget((mos_rect_t){20, 102, w - 40, 262}, cb_open_book);
        ab_button((mos_rect_t){20, 376, 180, 56}, "Refresh", cb_refresh, NULL);
        s.w_open_player = ab_button((mos_rect_t){212, 376, 220, 56}, "Open player",
                                    cb_open_player, NULL);
    }
    ab_fill_library_rows();
    if (s.w_open_player != NULL) {
        ab_set_visible(s.w_open_player, s.have_book, &s.open_player_shown);
    }
}

static void ab_build_player(void) {
    ab_ui_teardown();
    s.ui_built = true;
    bool portrait = s.height >= 700;
    int32_t w = s.width;
    if (portrait) {
        s.w_title = ab_label((mos_rect_t){24, 16, w - 48, 44},
                             s.book.title[0] != '\0' ? s.book.title : s.book.folder, 26, true);
        s.w_author = ab_label((mos_rect_t){24, 66, w - 48, 30},
                              s.book.author[0] != '\0' ? s.book.author : "Unknown author", 18,
                              false);
        s.w_heading = ab_label((mos_rect_t){24, 100, w - 48, 96}, "", 36, false);
        s.w_state = ab_label((mos_rect_t){24, 202, w - 48, 32}, "", 22, false);
        s.w_pos = ab_label((mos_rect_t){24, 238, w - 48, 28}, "", 18, false);
        s.w_route = ab_label((mos_rect_t){24, 286, w - 48, 28}, "", 18, false);
        s.w_readalong = ab_label((mos_rect_t){24, 318, w - 48, 50}, "", 16, false);
        s.w_railcap = ab_label((mos_rect_t){24, 374, w - 48, 24}, "", 16, false);
        s.w_rail = ab_list_widget((mos_rect_t){24, 402, w - 48, 390}, cb_rail);
        s.b_prev = ab_button((mos_rect_t){24, 802, 150, 64}, "Prev", cb_prev, NULL);
        s.b_play = ab_button((mos_rect_t){186, 802, 190, 64}, "Play", cb_play, NULL);
        s.b_next = ab_button((mos_rect_t){388, 802, 150, 64}, "Next", cb_next, NULL);
        s.b_stop = ab_button((mos_rect_t){550, 802, 110, 64}, "Stop", cb_stop, NULL);
        s.b_minus = ab_button((mos_rect_t){24, 878, 150, 64}, "-30s", cb_minus, NULL);
        s.b_plus = ab_button((mos_rect_t){186, 878, 190, 64}, "+30s", cb_plus, NULL);
        s.b_route = ab_button((mos_rect_t){388, 878, 150, 64}, "Speaker", cb_route, NULL);
        s.b_library = ab_button((mos_rect_t){550, 878, 110, 64}, "Library", cb_library, NULL);
        s.b_follow = ab_button((mos_rect_t){24, 952, 200, 56}, "Follow", cb_follow, NULL);
        s.w_warn = ab_label((mos_rect_t){24, 1016, w - 48, 76}, "", 14, false);
        s.progress_w = w - 48;
        s.progress_h = 10;
        if (s.canvas_ok) {
            s.w_progress = ab_track(s.api->canvas(s.host, s.root,
                                                  (mos_rect_t){24, 268, w - 48, 10}, NULL,
                                                  NULL));
        }
    } else {
        s.w_title = ab_label((mos_rect_t){20, 8, 370, 32},
                             s.book.title[0] != '\0' ? s.book.title : s.book.folder, 22, true);
        s.w_author = ab_label((mos_rect_t){20, 42, 370, 22},
                              s.book.author[0] != '\0' ? s.book.author : "Unknown author", 15,
                              false);
        s.w_heading = ab_label((mos_rect_t){20, 66, 370, 64}, "", 28, false);
        s.w_state = ab_label((mos_rect_t){20, 134, 370, 24}, "", 17, false);
        s.w_pos = ab_label((mos_rect_t){20, 160, 370, 22}, "", 15, false);
        s.w_route = ab_label((mos_rect_t){20, 202, 370, 22}, "", 15, false);
        s.w_readalong = ab_label((mos_rect_t){20, 228, 370, 44}, "", 14, false);
        s.w_warn = ab_label((mos_rect_t){20, 276, 370, 66}, "", 12, false);
        s.w_railcap = ab_label((mos_rect_t){420, 8, 360, 22}, "", 15, false);
        s.w_rail = ab_list_widget((mos_rect_t){420, 32, 360, 250}, cb_rail);
        s.b_prev = ab_button((mos_rect_t){420, 292, 100, 52}, "Prev", cb_prev, NULL);
        s.b_play = ab_button((mos_rect_t){528, 292, 140, 52}, "Play", cb_play, NULL);
        s.b_next = ab_button((mos_rect_t){676, 292, 104, 52}, "Next", cb_next, NULL);
        s.b_minus = ab_button((mos_rect_t){420, 352, 100, 52}, "-30s", cb_minus, NULL);
        s.b_plus = ab_button((mos_rect_t){528, 352, 140, 52}, "+30s", cb_plus, NULL);
        s.b_stop = ab_button((mos_rect_t){676, 352, 104, 52}, "Stop", cb_stop, NULL);
        s.b_route = ab_button((mos_rect_t){420, 412, 130, 48}, "Speaker", cb_route, NULL);
        s.b_library = ab_button((mos_rect_t){558, 412, 110, 48}, "Library", cb_library, NULL);
        s.b_follow = ab_button((mos_rect_t){676, 412, 104, 48}, "Follow", cb_follow, NULL);
        s.progress_w = 370;
        s.progress_h = 10;
        if (s.canvas_ok) {
            s.w_progress = ab_track(s.api->canvas(s.host, s.root,
                                                  (mos_rect_t){20, 186, 370, 10}, NULL, NULL));
        }
    }
    if (s.w_progress != NULL) {
        s.shown_ratio = 0xFFFFFFFFu;
        (void)s.w_progress;
    }
    (void)w;
    ab_set_visible(s.w_warn, false, &s.warn_shown);
    ab_set_visible(s.b_follow, false, &s.follow_shown);
}

/* ------------------------------------------------------------------ ticker */

static void ab_ticker_task(void* arg) {
    (void)arg;
    while (!s.ticker_stop) {
        for (int32_t i = 0; i < AB_TICK_CHUNKS; ++i) {
            if (s.ticker_stop || s.api == NULL) {
                break;
            }
            s.api->sleep_ms(s.host, AB_TICK_MS / AB_TICK_CHUNKS);
        }
        if (s.ticker_stop || s.api == NULL) {
            break;
        }
        ab_poll_now();
    }
    s.ticker_alive = false;
}

static void ab_ticker_start(void) {
    if (!s.caps.tasks || s.ticker_alive || s.api == NULL || s.api->task_spawn == NULL ||
        s.ticker_spawns >= AB_TICKER_MAX_SPAWNS) {
        return;
    }
    s.ticker_stop = false;
    void* task = s.api->task_spawn(s.host, ab_ticker_task, NULL, "abtick", 6144, 1);
    if (task != NULL) {
        s.ticker_alive = true;
        ++s.ticker_spawns;
    }
}

static void ab_poll_now(void) {
    if (s.api == NULL || s.in_poll) {
        return;
    }
    s.in_poll = true;
    ab_query_state();
    ab_auto_continue();
    s.in_poll = false;
    ab_render_live(true);
}

/* ------------------------------------------------------------------ attach */

static bool ab_attach_service(void) {
    if (!s.caps.session || s.api == NULL) {
        return false;
    }
    mos_audio_session_t snap;
    if (ab_audio_session_snapshot(s.api, &s.caps, &snap) != MOS_OK ||
        snap.source != MOS_AUDIO_SOURCE_BOOK) {
        return false;
    }
    char folder[AB_NAME_MAX + 1];
    char audio[AB_PATH_MAX + 1];
    if (!ab_parse_session_folder(snap.path, folder, sizeof(folder), audio, sizeof(audio))) {
        return false;
    }
    const AbLibraryEntry* entry = ab_library_find(&s.lib, folder);
    if (!ab_book_open(s.api, folder, entry != NULL && entry->id_conflict, &s.book)) {
        return false;
    }
    int32_t chapter = -1;
    for (int32_t i = 0; i < s.book.chapter_count; ++i) {
        if (ab_eq_ci(s.book.chapters[i].audio, audio)) {
            chapter = i;
            break;
        }
    }
    if (chapter < 0) {
        return false;
    }
    s.have_book = true;
    s.chapter = chapter;
    s.position_ms = snap.position_ms;
    s.duration_ms = snap.duration_ms;
    s.view = AB_VIEW_PLAYER;
    s.queue_mode = false;
    s.window_start = 0;
    s.window_count = 0;
    s.pending_valid = false;
    s.legacy_playing = false;
    s.auto_continue = snap.state == MOS_AUDIO_PLAYBACK_STARTING ||
                      snap.state == MOS_AUDIO_PLAYBACK_PLAYING ||
                      snap.state == MOS_AUDIO_PLAYBACK_PAUSED;
    return true;
}

/* ---------------------------------------------------------------- lifecycle */

void mos_app_pause(void* host) {
    (void)host;
    if (s.api == NULL) {
        return;
    }
    /* Never pause or stop the service session here; just flush the private
     * stamp and let the ticker exit so the ELF can be unloaded. Window
     * continuation is also suspended so an in-flight tick cannot cross one. */
    s.suspended = true;
    ab_sync_stamp();
    s.ticker_stop = true;
}

void mos_app_resume(void* host) {
    (void)host;
    if (s.api == NULL) {
        return;
    }
    s.ticker_stop = false;
    s.suspended = false;
    ab_ticker_start();
    ab_poll_now();
}

int mos_app_main(int argc, char** argv) {
    if (argc != 1 || argv == NULL || argv[0] == NULL) {
        return 1;
    }
    const struct mos_api* api = (const struct mos_api*)argv[0];
    if (api->abi_version != MOS_ABI_VERSION ||
        (api->caps & (MOS_CAP_UI | MOS_CAP_FONTS)) != (MOS_CAP_UI | MOS_CAP_FONTS) ||
        api->label == NULL || api->button == NULL || api->root == NULL) {
        return 2;
    }
    memset(&s, 0, sizeof(s));
    s.api = api;
    s.host = api->host_context;
    s.width = api->width;
    s.height = api->height;
    s.volume = -1;
    s.chapter = 0;
    s.follow_target = -1;
    s.view = AB_VIEW_LIBRARY;
    ab_audio_detect(api, &s.caps);
    s.canvas_ok = (api->caps & MOS_CAP_CANVAS) != 0 && api->canvas != NULL &&
                  api->canvas_clear != NULL && api->canvas_rect != NULL &&
                  api->canvas_commit != NULL;
    s.root = api->root(s.host);
    ab_library_scan(api, &s.lib);
    bool attached = false;
    if (s.caps.session) {
        attached = ab_attach_service();
    }
    ab_query_state();
    if (attached) {
        s.view = AB_VIEW_PLAYER;
    } else {
        s.view = AB_VIEW_LIBRARY;
    }
    if (s.view == AB_VIEW_PLAYER) {
        ab_build_player();
        ab_render_live(false);
        ab_display(MOS_REFRESH_FULL);
        ab_warn_once_toast();
    } else {
        ab_build_library();
        ab_render_live(false);
        ab_display(MOS_REFRESH_FULL);
    }
    ab_ticker_start();
    return 0;
}
