/* Voice Notes — Pocket voice recorder (mOS core app, ABI 2).
 *
 * The audio service owns WAV capture and playback; this app picks a fresh
 * public user/voicenotes/ name, drives the microphone session, shows the
 * service-owned elapsed/level/state, lists WAVs (with optional sidecars),
 * plays through audio_play_session(VOICE), deletes only after confirmation,
 * and handles the fixed-owner attach-voice-note intent. See README.md for
 * the format, limits and known gaps.
 */
#include "mos_api.h"
#include "voicenotes_core.h"

#include <string.h>

#define VN_ROWS_MAX 64
#define VN_BTN_COUNT 5
#define VN_TEXT_MAX 512
#define VN_TICK_MS 250u
#define VN_TICKER_SPAWNS_MAX 128

static const struct mos_api* A;
static void* H;
static void* g_lock;
static void* g_root;
static void* g_header;
static void* g_status_label;
static void* g_context_label;
static void* g_source_label;
static void* g_elapsed_label;
static void* g_level_label;
static void* g_list;
static void* g_btn[VN_BTN_COUNT];

static int g_shown_state = -1;
static uint32_t g_shown_second = 0xFFFFFFFFu;

static voicenotes_entry_t g_entries[VOICENOTES_MAX_ENTRIES];
static int g_entry_count = 0;
static int g_ui_rows = 0;
static int g_selected = -1;
static char g_selected_path[VOICENOTES_PATH_MAX];
static bool g_confirm_delete = false;
static char g_pending_delete[VOICENOTES_PATH_MAX];
static bool g_list_skipped = false;

/* Intent handling state. */
static mos_intent_t g_intent;
static uint32_t g_intent_id = 0;
static uint32_t g_intent_last_id = 0;

/* Recording/playback observation. */
static bool g_rec_pending = false;
static char g_rec_path[VOICENOTES_PATH_MAX];
static voicenotes_sidecar_t g_rec_meta;
static bool g_have_mic_info = false;
static mos_microphone_info_t g_mic_info;
static bool g_voice_active = false;
static uint32_t g_last_voice_state = 0xFFFFFFFFu;
static char g_last_voice_path[VOICENOTES_PATH_MAX];
static bool g_session_poll_error = false;

/* Cached label state. */
static char g_status[VN_TEXT_MAX];
static char g_context_text[VN_TEXT_MAX];
static char g_source_text[VN_TEXT_MAX];
static char g_elapsed_text[64];
static char g_level_text[64];
static char g_btn_text[VN_BTN_COUNT][32];

/* Ticker task state. */
static void* g_ticker = NULL;
static volatile bool g_tick_stop = true;
static volatile int32_t g_tick_gen = 0;
static volatile bool g_ticker_running = false;
static int g_ticker_spawns = 0;
static bool g_in_ticker = false;

/* Bounded scratch buffers (static to keep the app stack small). */
static char g_list_buf[12288];
static char g_parent_buf[4096];
static char g_sidecar_buf[VOICENOTES_SIDECAR_MAX];
static voicenotes_sidecar_t g_sidecar_tmp;

static void TickerFn(void* arg);
static bool RefreshSession(bool force);

/* ------------------------------------------------------------- strings */

typedef struct {
    char* buf;
    size_t cap;
    size_t len;
    bool ok;
} bsb_t;

static void BInit(bsb_t* sb, char* buf, size_t cap) {
    sb->buf = buf;
    sb->cap = cap;
    sb->len = 0;
    sb->ok = (cap > 0);
    if (cap > 0) {
        buf[0] = '\0';
    }
}

static void BChar(bsb_t* sb, char c) {
    if (!sb->ok) {
        return;
    }
    if (sb->len + 1 >= sb->cap) {
        sb->ok = false;
        return;
    }
    sb->buf[sb->len++] = c;
    sb->buf[sb->len] = '\0';
}

static void BStr(bsb_t* sb, const char* text) {
    if (text == NULL) {
        return;
    }
    while (*text != '\0') {
        BChar(sb, *text++);
    }
}

static void BUInt(bsb_t* sb, uint32_t value) {
    char digits[10];
    int count = 0;
    do {
        digits[count++] = (char)('0' + (value % 10u));
        value /= 10u;
    } while (value != 0 && count < (int)sizeof(digits));
    while (count > 0) {
        BChar(sb, digits[--count]);
    }
}

static bool EndsWith(const char* text, const char* suffix) {
    size_t text_len = strlen(text);
    size_t suffix_len = strlen(suffix);
    if (suffix_len > text_len) {
        return false;
    }
    return strcmp(text + text_len - suffix_len, suffix) == 0;
}

/* --------------------------------------------------------- UI helpers */

static void Lock(void) {
    if (g_lock != NULL && A != NULL && A->mutex_lock != NULL) {
        A->mutex_lock(H, g_lock, 1000);
    }
}

static void Unlock(void) {
    if (g_lock != NULL && A != NULL && A->mutex_unlock != NULL) {
        A->mutex_unlock(H, g_lock);
    }
}

static void SetLabelText(void* widget, char* cache, size_t cap, const char* text) {
    char tmp[VN_TEXT_MAX];
    voicenotes_copy_line(tmp, sizeof(tmp), text);
    if (strcmp(tmp, cache) == 0) {
        return;
    }
    voicenotes_copy_line(cache, cap, tmp);
    if (widget != NULL) {
        A->set_text(H, widget, cache);
    }
}

static void SetStatus(const char* text) {
    SetLabelText(g_status_label, g_status, sizeof(g_status), text);
}

static void SetButtonText(int index, const char* text) {
    if (index < 0 || index >= VN_BTN_COUNT) {
        return;
    }
    char tmp[32];
    voicenotes_copy_line(tmp, sizeof(tmp), text);
    if (strcmp(tmp, g_btn_text[index]) == 0) {
        return;
    }
    voicenotes_copy_utf8(g_btn_text[index], sizeof(g_btn_text[index]), tmp);
    if (g_btn[index] != NULL) {
        A->set_text(H, g_btn[index], g_btn_text[index]);
    }
}

static void ShowWidget(void* widget, bool visible) {
    if (widget != NULL && A->set_visible != NULL) {
        A->set_visible(H, widget, visible);
    }
}

static void RectWidget(void* widget, int x, int y, int w, int h) {
    if (widget == NULL) {
        return;
    }
    mos_rect_t r;
    r.x = x;
    r.y = y;
    r.w = w > 0 ? w : 1;
    r.h = h > 0 ? h : 1;
    A->set_rect(H, widget, r);
}

static void RequestRefresh(uint32_t mode) {
    /* display_refresh takes the host display lock. A poller task must not
     * wait for that lock while holding the app mutex the UI task may want. */
    if (g_in_ticker) {
        return;
    }
    if (MOS_HAS_FIELD(A, display_refresh) && A->display_refresh != NULL) {
        A->display_refresh(H, mode);
    }
}

/* ----------------------------------------------------- capability checks */

static bool StorageReady(void) {
    if ((A->caps & MOS_CAP_STORAGE) == 0) {
        return false;
    }
    return A->file_open != NULL && A->file_read != NULL && A->file_write != NULL &&
           A->file_close != NULL && A->file_size != NULL && A->file_rename != NULL &&
           A->file_remove != NULL && A->dir_list != NULL;
}

static bool MicReady(void) {
    if ((A->caps & MOS_CAP_MICROPHONE) == 0) {
        return false;
    }
    if (!MOS_HAS_FIELD(A, audio_mic_start) || !MOS_HAS_FIELD(A, audio_mic_info) ||
        !MOS_HAS_FIELD(A, audio_mic_pause) || !MOS_HAS_FIELD(A, audio_mic_stop)) {
        return false;
    }
    return A->audio_mic_start != NULL && A->audio_mic_info != NULL &&
           A->audio_mic_pause != NULL && A->audio_mic_stop != NULL;
}

static bool AudioReady(void) {
    if ((A->caps & (MOS_CAP_AUDIO | MOS_CAP_AUDIO_SESSION)) !=
        (MOS_CAP_AUDIO | MOS_CAP_AUDIO_SESSION)) {
        return false;
    }
    if (!MOS_HAS_FIELD(A, audio_play_session) || !MOS_HAS_FIELD(A, audio_session_info)) {
        return false;
    }
    return A->audio_play_session != NULL && A->audio_session_info != NULL &&
           A->audio_stop != NULL;
}

static bool IntentsReady(void) {
    if ((A->caps & MOS_CAP_INTENTS) == 0) {
        return false;
    }
    if (!MOS_HAS_FIELD(A, intent_status) || !MOS_HAS_FIELD(A, intent_take) ||
        !MOS_HAS_FIELD(A, intent_finish)) {
        return false;
    }
    return A->intent_status != NULL && A->intent_take != NULL && A->intent_finish != NULL;
}

static bool TasksReady(void) {
    if ((A->caps & MOS_CAP_TASKS) == 0) {
        return false;
    }
    return A->task_spawn != NULL && A->sleep_ms != NULL;
}

/* ------------------------------------------------------------- storage */

static bool FileExists(const char* path) {
    if (!StorageReady() || path == NULL) {
        return false;
    }
    void* f = A->file_open(H, path, MOS_FILE_READ);
    if (f == NULL) {
        return false;
    }
    A->file_close(H, f);
    return true;
}

static bool MicInfo(mos_microphone_info_t* out) {
    if (!MicReady()) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(*out);
    out->version = MOS_MICROPHONE_INFO_VERSION;
    return A->audio_mic_info(H, out, (uint32_t)sizeof(*out)) == MOS_OK;
}

static bool SessionInfo(mos_audio_session_t* out) {
    if (!AudioReady()) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(*out);
    out->version = MOS_AUDIO_SESSION_VERSION;
    return A->audio_session_info(H, out, (uint32_t)sizeof(*out)) == MOS_OK;
}

static bool LocalNow(voicenotes_datetime_t* out) {
    memset(out, 0, sizeof(*out));
    if ((A->caps & MOS_CAP_LOCAL_TIME) == 0 || !MOS_HAS_FIELD(A, local_time_snapshot) ||
        A->local_time_snapshot == NULL) {
        return false;
    }
    mos_local_time_snapshot_t snap;
    memset(&snap, 0, sizeof(snap));
    snap.struct_size = (uint32_t)sizeof(snap);
    snap.version = MOS_LOCAL_TIME_SNAPSHOT_VERSION;
    if (A->local_time_snapshot(H, &snap, (uint32_t)sizeof(snap)) != MOS_OK || !snap.valid) {
        return false;
    }
    voicenotes_datetime_t dt;
    memset(&dt, 0, sizeof(dt));
    dt.year = snap.year;
    dt.month = snap.month;
    dt.day = snap.day;
    dt.hour = snap.hour;
    dt.minute = snap.minute;
    dt.second = snap.second;
    if (!voicenotes_datetime_valid(&dt)) {
        return false;
    }
    *out = dt;
    return true;
}

static bool LoadSidecar(const char* wav_path, voicenotes_sidecar_t* out) {
    char path[VOICENOTES_PATH_MAX];
    if (!voicenotes_wav_to_sidecar_path(wav_path, path, sizeof(path))) {
        return false;
    }
    void* f = A->file_open(H, path, MOS_FILE_READ);
    if (f == NULL) {
        return false;
    }
    int64_t size = A->file_size(H, f);
    if (size <= 0 || size >= (int64_t)sizeof(g_sidecar_buf)) {
        A->file_close(H, f);
        return false;
    }
    size_t want = (size_t)size;
    size_t got = 0;
    while (got < want) {
        int32_t n = A->file_read(H, f, g_sidecar_buf + got, (uint32_t)(want - got));
        if (n <= 0) {
            break;
        }
        got += (size_t)n;
    }
    A->file_close(H, f);
    if (got == 0 || got >= sizeof(g_sidecar_buf)) {
        return false;
    }
    g_sidecar_buf[got] = '\0';
    return voicenotes_parse_sidecar(g_sidecar_buf, got, out);
}

static bool WriteSidecar(const char* wav_path, const voicenotes_sidecar_t* sidecar) {
    if (!StorageReady()) {
        return false;
    }
    char final_path[VOICENOTES_PATH_MAX];
    char temp_path[VOICENOTES_PATH_MAX];
    if (!voicenotes_wav_to_sidecar_path(wav_path, final_path, sizeof(final_path)) ||
        !voicenotes_sidecar_temp_path(wav_path, temp_path, sizeof(temp_path))) {
        return false;
    }
    if (!voicenotes_sidecar_json(sidecar, g_sidecar_buf, sizeof(g_sidecar_buf))) {
        return false;
    }
    size_t len = strlen(g_sidecar_buf);
    void* f = A->file_open(H, temp_path,
                           MOS_FILE_WRITE | MOS_FILE_CREATE | MOS_FILE_TRUNCATE);
    if (f == NULL) {
        return false;
    }
    int32_t written = A->file_write(H, f, g_sidecar_buf, (uint32_t)len);
    if (written < 0 || (size_t)written != len) {
        A->file_close(H, f);
        A->file_remove(H, temp_path);
        return false;
    }
    A->file_close(H, f);

    /* Verify the complete temp before it replaces the sidecar. */
    f = A->file_open(H, temp_path, MOS_FILE_READ);
    if (f == NULL) {
        A->file_remove(H, temp_path);
        return false;
    }
    size_t off = 0;
    bool ok = true;
    char chunk[256];
    while (off < len) {
        uint32_t ask = (uint32_t)(len - off);
        if (ask > (uint32_t)sizeof(chunk)) {
            ask = (uint32_t)sizeof(chunk);
        }
        int32_t got = A->file_read(H, f, chunk, ask);
        if (got <= 0 || memcmp(chunk, g_sidecar_buf + off, (size_t)got) != 0) {
            ok = false;
            break;
        }
        off += (size_t)got;
    }
    A->file_close(H, f);
    if (!ok || off != len) {
        A->file_remove(H, temp_path);
        return false;
    }
    if (A->file_rename(H, temp_path, final_path) != MOS_OK) {
        A->file_remove(H, temp_path);
        return false;
    }
    return true;
}

static bool NamePath(const char* name, char* out, size_t cap) {
    bsb_t sb;
    BInit(&sb, out, cap);
    BStr(&sb, "user/voicenotes/");
    BStr(&sb, name);
    return sb.ok;
}

static bool RecordingNameFree(const char* name) {
    char path[VOICENOTES_PATH_MAX];
    char sidecar[VOICENOTES_PATH_MAX];
    char part[VOICENOTES_PATH_MAX];
    if (!NamePath(name, path, sizeof(path))) {
        return false;
    }
    if (FileExists(path)) {
        return false;
    }
    if (voicenotes_wav_to_sidecar_path(path, sidecar, sizeof(sidecar)) &&
        FileExists(sidecar)) {
        return false;
    }
    if (voicenotes_part_path(path, part, sizeof(part)) && FileExists(part)) {
        return false;
    }
    return true;
}

static bool ChooseRecordingPath(char* out, size_t cap, voicenotes_datetime_t* dt,
                                bool* have_time) {
    memset(dt, 0, sizeof(*dt));
    *have_time = false;
    if (LocalNow(dt)) {
        for (int suffix = 0; suffix <= 99; ++suffix) {
            if (suffix == 1) {
                continue;
            }
            char name[VOICENOTES_NAME_MAX + 1];
            voicenotes_format_name(dt, suffix, name, sizeof(name));
            if (name[0] == '\0' || !RecordingNameFree(name)) {
                continue;
            }
            if (!NamePath(name, out, cap)) {
                return false;
            }
            *have_time = true;
            return true;
        }
        return false;
    }
    int next = 1;
    for (int i = 0; i < g_entry_count; ++i) {
        voicenotes_datetime_t parsed_dt;
        bool parsed_time = false;
        int suffix = 0;
        if (voicenotes_parse_name(g_entries[i].name, &parsed_dt, &parsed_time, &suffix) &&
            !parsed_time && suffix >= next) {
            next = suffix + 1;
        }
    }
    if (next < 1) {
        next = 1;
    }
    for (int attempt = 0; attempt < 100 && next <= 9999; ++attempt, ++next) {
        char name[VOICENOTES_NAME_MAX + 1];
        voicenotes_format_fallback_name(next, name, sizeof(name));
        if (name[0] == '\0' || !RecordingNameFree(name)) {
            continue;
        }
        if (!NamePath(name, out, cap)) {
            return false;
        }
        *have_time = false;
        return true;
    }
    return false;
}

static int FindEntry(const char* path) {
    if (path == NULL || path[0] == '\0') {
        return -1;
    }
    for (int i = 0; i < g_entry_count; ++i) {
        if (strcmp(g_entries[i].path, path) == 0) {
            return i;
        }
    }
    return -1;
}

static void RowsClear(void) {
    if (g_list != NULL && A->clear != NULL) {
        A->clear(H, g_list);
    }
    g_ui_rows = 0;
}

static void RebuildRows(void) {
    RowsClear();
    if (g_list == NULL || A->list_row_add == NULL) {
        return;
    }
    for (int i = 0; i < g_entry_count && g_ui_rows < VN_ROWS_MAX; ++i) {
        char row[VOICENOTES_ROW_MAX + 1];
        voicenotes_format_row(&g_entries[i], i == g_selected, row, sizeof(row));
        A->list_row_add(H, g_list, row);
        ++g_ui_rows;
    }
}

static bool RefreshList(void) {
    g_entry_count = 0;
    g_list_skipped = false;
    if (!StorageReady()) {
        RowsClear();
        g_selected = -1;
        g_selected_path[0] = '\0';
        SetStatus("Storage is not available; list and recording are disabled.");
        return false;
    }
    int32_t rc = A->dir_list(H, VOICENOTES_DIR, g_list_buf, (uint32_t)sizeof(g_list_buf));
    if (rc < 0) {
        bool missing = false;
        int32_t parent = A->dir_list(H, "user", g_parent_buf, (uint32_t)sizeof(g_parent_buf));
        if (parent >= 0 && !voicenotes_list_has_name(g_parent_buf, "voicenotes")) {
            missing = true;
        }
        if (!missing) {
            RowsClear();
            g_selected = -1;
            g_selected_path[0] = '\0';
            SetStatus("Could not read the recordings folder.");
            return false;
        }
        RowsClear();
        g_selected = -1;
        g_selected_path[0] = '\0';
        if (MOS_HAS_FIELD(A, dir_create) && A->dir_create != NULL) {
            A->dir_create(H, VOICENOTES_DIR);
        }
        return true;
    }
    voicenotes_list_parse_t parsed =
        voicenotes_parse_dir_list(g_list_buf, g_entries, VOICENOTES_MAX_ENTRIES);
    if (!parsed.valid) {
        RowsClear();
        g_selected = -1;
        g_selected_path[0] = '\0';
        SetStatus("The recordings folder listing is malformed.");
        return false;
    }
    g_entry_count = parsed.count;
    g_list_skipped = parsed.skipped;
    for (int i = 0; i < g_entry_count; ++i) {
        if (LoadSidecar(g_entries[i].path, &g_sidecar_tmp)) {
            voicenotes_apply_sidecar(&g_entries[i], &g_sidecar_tmp);
        }
    }
    voicenotes_sort_entries(g_entries, g_entry_count);
    g_selected = FindEntry(g_selected_path);
    if (g_selected < 0) {
        g_selected_path[0] = '\0';
    }
    RebuildRows();
    return true;
}

/* --------------------------------------------------------- intent state */

static void BuildContextText(char* context, size_t context_cap, char* source,
                             size_t source_cap) {
    bsb_t sb;
    BInit(&sb, context, context_cap);
    BStr(&sb, "Attach to: ");
    BStr(&sb, g_intent.path);

    BInit(&sb, source, source_cap);
    if ((g_intent.flags & MOS_INTENT_FLAG_HAS_SOURCE) == 0) {
        BStr(&sb, "No reading context supplied.");
    } else {
        const mos_reading_context_t* src = &g_intent.source;
        bool any = false;
        if (src->title[0] != '\0') {
            BStr(&sb, src->title);
            any = true;
        }
        if ((src->flags & MOS_READING_CTX_HAS_CHAPTER) != 0 && src->chapter_index >= 0) {
            if (any) {
                BStr(&sb, " - ");
            }
            BStr(&sb, "ch. ");
            BUInt(&sb, (uint32_t)src->chapter_index);
            if (src->chapter_title[0] != '\0') {
                BStr(&sb, " ");
                BStr(&sb, src->chapter_title);
            }
            any = true;
        } else if (src->chapter_title[0] != '\0') {
            if (any) {
                BStr(&sb, " - ");
            }
            BStr(&sb, src->chapter_title);
            any = true;
        }
        if ((src->flags & MOS_READING_CTX_HAS_QUOTE) != 0 && src->quote[0] != '\0') {
            if (any) {
                BStr(&sb, " - ");
            }
            BStr(&sb, "\"");
            BStr(&sb, src->quote);
            BStr(&sb, "\"");
            any = true;
        }
        if ((src->flags & MOS_READING_CTX_HAS_BOOK_ID) != 0 && src->book_id[0] != '\0') {
            if (any) {
                BStr(&sb, " - ");
            }
            BStr(&sb, "book ");
            BStr(&sb, src->book_id);
            any = true;
        }
        if (!any) {
            BStr(&sb, "Reading context has no fields.");
        }
        if ((src->flags & MOS_READING_CTX_TRUNCATED) != 0) {
            BStr(&sb, " (truncated)");
        }
    }
}

static void Layout(void) {
    int w = A->width;
    int h = A->height;
    if (w < 1) {
        w = 1;
    }
    if (h < 1) {
        h = 1;
    }
    bool portrait = h >= w;
    int m = portrait ? 24 : 12;
    int gap = portrait ? 12 : 6;
    int inner_w = w - 2 * m;
    if (inner_w < 1) {
        inner_w = 1;
    }
    int header_h = portrait ? 36 : 26;
    int status_h = portrait ? 30 : 18;
    int ctx_line_h = portrait ? 22 : 16;
    int ctx_h = g_intent_id != 0 ? (2 * ctx_line_h + 2) : 0;
    int elapsed_h = portrait ? 64 : 36;
    int level_h = portrait ? 26 : 18;
    int record_h = portrait ? 152 : 76;
    int buttons_h = portrait ? 72 : 52;
    int y = m;

    RectWidget(g_header, m, y, inner_w, header_h);
    y += header_h + gap;
    RectWidget(g_status_label, m, y, inner_w, status_h);
    y += status_h + gap;
    RectWidget(g_context_label, m, y, inner_w, ctx_line_h);
    RectWidget(g_source_label, m, y + ctx_line_h + 2, inner_w, ctx_line_h);
    y += ctx_h + gap;
    RectWidget(g_elapsed_label, m, y, inner_w, elapsed_h);
    y += elapsed_h + gap;
    RectWidget(g_level_label, m, y, inner_w, level_h);
    y += level_h + gap;
    RectWidget(g_btn[0], m, y, inner_w, record_h);
    y += record_h + gap;
    int bw = (inner_w - 3 * gap) / 4;
    if (bw < 1) {
        bw = 1;
    }
    for (int i = 0; i < 4; ++i) {
        int x = m + i * (bw + gap);
        RectWidget(g_btn[i + 1], x, y, bw, buttons_h);
    }
    y += buttons_h + gap;
    int list_h = h - y - m;
    if (g_entry_count <= 0) {
        list_h = 0;
    } else if (list_h < 1) {
        list_h = 1;
    }
    RectWidget(g_list, m, y, inner_w, list_h);
}

static void UpdateModeUi(void) {
    bool intent = g_intent_id != 0;
    SetButtonText(2, "Stop");
    if (g_confirm_delete) {
        SetButtonText(3, "Confirm");
        SetButtonText(4, "Cancel");
    } else if (intent) {
        SetButtonText(3, "Open");
        SetButtonText(4, "Cancel");
    } else {
        SetButtonText(3, "Delete");
        SetButtonText(4, "Refresh");
    }
    ShowWidget(g_context_label, intent);
    ShowWidget(g_source_label, intent);
    if (intent) {
        char context[VN_TEXT_MAX];
        char source[VN_TEXT_MAX];
        BuildContextText(context, sizeof(context), source, sizeof(source));
        SetLabelText(g_context_label, g_context_text, sizeof(g_context_text), context);
        SetLabelText(g_source_label, g_source_text, sizeof(g_source_text), source);
    } else {
        g_context_text[0] = '\0';
        g_source_text[0] = '\0';
    }
    Layout();
    RequestRefresh(MOS_REFRESH_PARTIAL);
}

static uint32_t OutcomeForStart(int32_t rc) {
    switch (rc) {
        case MOS_ERR_DENIED:
            return MOS_INTENT_OUTCOME_DENIED;
        case MOS_ERR_BUSY:
            return MOS_INTENT_OUTCOME_BUSY;
        case MOS_ERR_INVALID:
            return MOS_INTENT_OUTCOME_INVALID;
        case MOS_ERR_UNSUPPORTED:
            return MOS_INTENT_OUTCOME_UNAVAILABLE;
        default:
            return MOS_INTENT_OUTCOME_FAILED;
    }
}

static void FinishIntent(uint32_t outcome) {
    if (g_intent_id == 0) {
        return;
    }
    uint32_t id = g_intent_id;
    g_intent_id = 0;
    if (IntentsReady()) {
        A->intent_finish(H, id, outcome);
    }
    memset(&g_intent, 0, sizeof(g_intent));
    UpdateModeUi();
}

static bool FieldTerminated(const char* field, size_t size) {
    for (size_t i = 0; i < size; ++i) {
        if (field[i] == '\0') {
            return true;
        }
    }
    return false;
}

static bool IntentPayloadValid(const mos_intent_t* in) {
    if (in->version != MOS_INTENT_VERSION || in->struct_size != (uint32_t)sizeof(*in)) {
        return false;
    }
    if (!FieldTerminated(in->path, sizeof(in->path)) ||
        !FieldTerminated(in->quote, sizeof(in->quote))) {
        return false;
    }
    if (!voicenotes_public_path_ok(in->path)) {
        return false;
    }
    if ((in->flags & MOS_INTENT_FLAG_HAS_SOURCE) != 0) {
        const mos_reading_context_t* src = &in->source;
        if (src->version != MOS_READING_CONTEXT_VERSION ||
            src->struct_size != (uint32_t)sizeof(*src)) {
            return false;
        }
        if (!FieldTerminated(src->book_id, sizeof(src->book_id)) ||
            !FieldTerminated(src->title, sizeof(src->title)) ||
            !FieldTerminated(src->chapter_title, sizeof(src->chapter_title)) ||
            !FieldTerminated(src->quote, sizeof(src->quote))) {
            return false;
        }
    }
    return true;
}

static void HandleIntentPayload(const mos_intent_t* in) {
    if (in->action != MOS_INTENT_ATTACH_VOICE_NOTE) {
        SetStatus("This app only handles voice-note attachment requests.");
        FinishIntent(MOS_INTENT_OUTCOME_UNSUPPORTED);
        return;
    }
    if (!IntentPayloadValid(in)) {
        SetStatus("The attach request is malformed.");
        FinishIntent(MOS_INTENT_OUTCOME_INVALID);
        return;
    }
    g_intent = *in;
    g_confirm_delete = false;
    UpdateModeUi();
    SetStatus("Attach request: record a voice note for this context, or Open an existing one.");
}

static void PollIntent(void) {
    if (g_intent_id != 0 || !IntentsReady()) {
        return;
    }
    mos_intent_result_t res;
    memset(&res, 0, sizeof(res));
    res.struct_size = (uint32_t)sizeof(res);
    res.version = MOS_INTENT_VERSION;
    if (A->intent_status(H, &res, (uint32_t)sizeof(res)) != MOS_OK) {
        return;
    }
    if (res.state != MOS_INTENT_STATE_PENDING || res.request_id == 0 ||
        res.request_id == g_intent_last_id) {
        return;
    }
    if (res.action != MOS_INTENT_ATTACH_VOICE_NOTE) {
        return;
    }
    mos_intent_t payload;
    memset(&payload, 0, sizeof(payload));
    payload.struct_size = (uint32_t)sizeof(payload);
    payload.version = MOS_INTENT_VERSION;
    mos_result_t rc = A->intent_take(H, res.request_id, &payload, (uint32_t)sizeof(payload));
    if (rc != MOS_OK) {
        if (rc == MOS_ERR_DENIED || rc == MOS_ERR_INVALID || rc == MOS_ERR_UNSUPPORTED) {
            g_intent_last_id = res.request_id;
        }
        return;
    }
    g_intent_last_id = res.request_id;
    g_intent_id = res.request_id;
    HandleIntentPayload(&payload);
}

/* ----------------------------------------------------------- recording */

static void UpdateRecorderLabels(bool force_level) {
    char text[128];
    uint32_t state = 0xFFu;
    uint32_t second = 0;
    if (!MicReady()) {
        voicenotes_copy_line(text, sizeof(text), "RECORDER UNAVAILABLE");
        SetLabelText(g_elapsed_label, g_elapsed_text, sizeof(g_elapsed_text), text);
        if (force_level || (int)state != g_shown_state) {
            SetLabelText(g_level_label, g_level_text, sizeof(g_level_text),
                         "Level unavailable");
        }
        SetButtonText(0, "Record");
        SetButtonText(1, "Play");
        g_shown_state = (int)state;
        return;
    }
    if (!g_have_mic_info) {
        SetLabelText(g_elapsed_label, g_elapsed_text, sizeof(g_elapsed_text),
                     "RECORDER STATE UNKNOWN");
        if (force_level || (int)state != g_shown_state) {
            SetLabelText(g_level_label, g_level_text, sizeof(g_level_text),
                         "Level unavailable");
        }
        SetButtonText(0, "Record");
        SetButtonText(1, "Play");
        g_shown_state = (int)state;
        return;
    }
    state = g_mic_info.state;
    second = g_mic_info.elapsed_ms / 1000u;
    char elapsed[48];
    voicenotes_format_elapsed(g_mic_info.elapsed_ms, g_mic_info.max_ms, elapsed,
                              sizeof(elapsed));
    char dur[24];
    voicenotes_format_duration(g_mic_info.elapsed_ms, dur, sizeof(dur));
    bsb_t sb;
    BInit(&sb, text, sizeof(text));
    if (state == MOS_MICROPHONE_RECORDING) {
        BStr(&sb, "RECORDING  ");
        BStr(&sb, elapsed);
        if ((g_mic_info.flags & MOS_MICROPHONE_FLAG_MUTED) != 0) {
            BStr(&sb, "  (muted)");
        }
    } else if (state == MOS_MICROPHONE_PAUSED) {
        BStr(&sb, "PAUSED  ");
        BStr(&sb, elapsed);
        if ((g_mic_info.flags & MOS_MICROPHONE_FLAG_MUTED) != 0) {
            BStr(&sb, "  (muted)");
        }
    } else if (state == MOS_MICROPHONE_FINISHED) {
        BStr(&sb, "FINISHED  ");
        BStr(&sb, dur);
    } else if (state == MOS_MICROPHONE_ERROR) {
        BStr(&sb, "ERROR");
    } else {
        BStr(&sb, "IDLE  ");
        BStr(&sb, elapsed);
    }
    SetLabelText(g_elapsed_label, g_elapsed_text, sizeof(g_elapsed_text), text);
    if (force_level || (int)state != g_shown_state || second != g_shown_second) {
        char level[48];
        voicenotes_format_level(g_mic_info.level, level, sizeof(level));
        SetLabelText(g_level_label, g_level_text, sizeof(g_level_text), level);
    }
    g_shown_state = (int)state;
    g_shown_second = second;

    if (state == MOS_MICROPHONE_RECORDING) {
        SetButtonText(0, "Recording");
        SetButtonText(1, "Pause");
    } else if (state == MOS_MICROPHONE_PAUSED) {
        SetButtonText(0, "Paused");
        SetButtonText(1, "Resume");
    } else {
        SetButtonText(0, "Record");
        SetButtonText(1, "Play");
    }
}

static bool BuildRecordingMeta(const voicenotes_datetime_t* dt) {
    voicenotes_sidecar_init(&g_rec_meta);
    g_rec_meta.has_title = true;
    voicenotes_copy_utf8(g_rec_meta.title, sizeof(g_rec_meta.title), "Voice note");
    if (g_intent_id != 0) {
        if ((g_intent.flags & MOS_INTENT_FLAG_HAS_SOURCE) != 0 &&
            g_intent.source.title[0] != '\0') {
            voicenotes_copy_utf8(g_rec_meta.title, sizeof(g_rec_meta.title),
                                 g_intent.source.title);
        }
        char rel[VOICENOTES_NOTE_MAX + 1];
        if (voicenotes_user_relative_path(g_intent.path, rel, sizeof(rel)) &&
            (EndsWith(rel, ".md") || EndsWith(rel, ".txt"))) {
            voicenotes_copy_utf8(g_rec_meta.note, sizeof(g_rec_meta.note), rel);
        }
        if ((g_intent.flags & MOS_INTENT_FLAG_HAS_SOURCE) != 0) {
            const mos_reading_context_t* src = &g_intent.source;
            if ((src->flags & MOS_READING_CTX_HAS_BOOK_ID) != 0 &&
                src->book_id[0] != '\0') {
                voicenotes_copy_utf8(g_rec_meta.book_id, sizeof(g_rec_meta.book_id),
                                     src->book_id);
            }
            if ((src->flags & MOS_READING_CTX_HAS_CHAPTER) != 0 &&
                src->chapter_index >= 0) {
                g_rec_meta.has_chapter = true;
                g_rec_meta.chapter = src->chapter_index;
            }
            if ((src->flags & MOS_READING_CTX_HAS_QUOTE) != 0 &&
                src->quote[0] != '\0') {
                voicenotes_copy_utf8(g_rec_meta.quote, sizeof(g_rec_meta.quote),
                                     src->quote);
            }
        }
    }
    if (dt != NULL && voicenotes_datetime_valid(dt)) {
        bsb_t sb;
        BInit(&sb, g_rec_meta.date, sizeof(g_rec_meta.date));
        char digits[12];
        int n = 0;
        digits[n++] = (char)('0' + (dt->year / 1000) % 10);
        digits[n++] = (char)('0' + (dt->year / 100) % 10);
        digits[n++] = (char)('0' + (dt->year / 10) % 10);
        digits[n++] = (char)('0' + dt->year % 10);
        digits[n++] = '-';
        digits[n++] = (char)('0' + dt->month / 10);
        digits[n++] = (char)('0' + dt->month % 10);
        digits[n++] = '-';
        digits[n++] = (char)('0' + dt->day / 10);
        digits[n++] = (char)('0' + dt->day % 10);
        digits[n] = '\0';
        BStr(&sb, digits);
        g_rec_meta.has_date = sb.ok;
    }
    return true;
}

static bool FinalizeRecording(const mos_microphone_info_t* info) {
    if (!g_rec_pending) {
        return false;
    }
    g_rec_pending = false;
    char final_path[VOICENOTES_PATH_MAX];
    final_path[0] = '\0';
    if (voicenotes_path_is_note(info->path)) {
        voicenotes_copy_utf8(final_path, sizeof(final_path), info->path);
    } else if (voicenotes_path_is_note(g_rec_path)) {
        voicenotes_copy_utf8(final_path, sizeof(final_path), g_rec_path);
    }
    if (final_path[0] == '\0') {
        SetStatus("The finished recording has no usable path.");
        if (g_intent_id != 0) {
            FinishIntent(MOS_INTENT_OUTCOME_FAILED);
        }
        return true;
    }
    if (!FileExists(final_path)) {
        SetStatus("Recording finished, but the WAV is not visible in storage.");
        if (g_intent_id != 0) {
            FinishIntent(MOS_INTENT_OUTCOME_FAILED);
        }
        g_selected_path[0] = '\0';
        RefreshList();
        return true;
    }
    voicenotes_sidecar_t sidecar = g_rec_meta;
    sidecar.has_duration = true;
    sidecar.duration_ms = info->elapsed_ms;
    if (sidecar.title[0] == '\0') {
        sidecar.has_title = true;
        voicenotes_copy_utf8(sidecar.title, sizeof(sidecar.title), "Voice note");
    }
    bool sidecar_ok = WriteSidecar(final_path, &sidecar);
    voicenotes_copy_utf8(g_selected_path, sizeof(g_selected_path), final_path);
    RefreshList();
    bsb_t sb;
    char text[VN_TEXT_MAX];
    BInit(&sb, text, sizeof(text));
    BStr(&sb, sidecar_ok ? "Saved: " : "Saved WAV, sidecar write failed: ");
    BStr(&sb, final_path + 16);
    SetStatus(text);
    if (g_intent_id != 0) {
        FinishIntent(sidecar_ok ? MOS_INTENT_OUTCOME_OK : MOS_INTENT_OUTCOME_FAILED);
    }
    RequestRefresh(MOS_REFRESH_FULL);
    return true;
}

static void HandleCaptureError(const mos_microphone_info_t* info) {
    if (!g_rec_pending) {
        return;
    }
    g_rec_pending = false;
    bsb_t sb;
    char text[VN_TEXT_MAX];
    BInit(&sb, text, sizeof(text));
    BStr(&sb, "Recording failed");
    if (info->error[0] != '\0') {
        BStr(&sb, ": ");
        BStr(&sb, info->error);
    } else {
        BStr(&sb, ".");
    }
    SetStatus(text);
    if (g_intent_id != 0) {
        FinishIntent(MOS_INTENT_OUTCOME_FAILED);
    }
    RefreshList();
    RequestRefresh(MOS_REFRESH_FULL);
}

static bool PollCapture(void) {
    if (!MicReady()) {
        g_have_mic_info = false;
        return false;
    }
    mos_microphone_info_t info;
    if (!MicInfo(&info)) {
        g_have_mic_info = false;
        return false;
    }
    g_have_mic_info = true;
    g_mic_info = info;
    bool event = false;
    if (info.state == MOS_MICROPHONE_FINISHED && g_rec_pending) {
        event = FinalizeRecording(&info);
    } else if (info.state == MOS_MICROPHONE_ERROR && g_rec_pending) {
        HandleCaptureError(&info);
        event = true;
    } else if (info.state == MOS_MICROPHONE_ERROR && !g_rec_pending) {
        if (g_shown_state != (int)MOS_MICROPHONE_ERROR) {
            bsb_t sb;
            char text[VN_TEXT_MAX];
            BInit(&sb, text, sizeof(text));
            BStr(&sb, "Microphone error");
            if (info.error[0] != '\0') {
                BStr(&sb, ": ");
                BStr(&sb, info.error);
            } else {
                BStr(&sb, ".");
            }
            SetStatus(text);
        }
    }
    return event;
}

static void StartTicker(void) {
    if (!TasksReady()) {
        return;
    }
    if (g_ticker_running) {
        return;
    }
    if (g_ticker != NULL) {
        if (A->task_join != NULL) {
            A->task_join(H, g_ticker);
        }
        g_ticker = NULL;
    }
    if (g_ticker_spawns >= VN_TICKER_SPAWNS_MAX) {
        return;
    }
    ++g_ticker_spawns;
    ++g_tick_gen;
    g_tick_stop = false;
    g_ticker_running = true;
    g_ticker = A->task_spawn(H, TickerFn, (void*)(intptr_t)g_tick_gen, "voicenotes", 8192, 1);
    if (g_ticker == NULL) {
        g_ticker_running = false;
    }
}

static bool NeedTicker(void) {
    if (g_rec_pending) {
        return true;
    }
    if (g_have_mic_info && (g_mic_info.state == MOS_MICROPHONE_RECORDING ||
                           g_mic_info.state == MOS_MICROPHONE_PAUSED)) {
        return true;
    }
    return g_voice_active;
}

static void StartTickerIfNeeded(void) {
    if (NeedTicker()) {
        StartTicker();
    }
}

static void StopTickerAndJoin(void) {
    g_tick_stop = true;
    ++g_tick_gen;
    void* task = g_ticker;
    g_ticker = NULL;
    g_ticker_running = false;
    if (task != NULL && A != NULL && A->task_join != NULL) {
        A->task_join(H, task);
    }
}

static void TickerFn(void* arg) {
    int32_t gen = (int32_t)(intptr_t)arg;
    while (true) {
        A->sleep_ms(H, VN_TICK_MS);
        if (g_tick_stop || gen != g_tick_gen) {
            break;
        }
        Lock();
        if (g_tick_stop || gen != g_tick_gen) {
            Unlock();
            break;
        }
        g_in_ticker = true;
        PollCapture();
        RefreshSession(false);
        UpdateRecorderLabels(false);
        bool need = NeedTicker();
        if (!need && gen == g_tick_gen) {
            g_ticker_running = false;
        }
        g_in_ticker = false;
        Unlock();
        if (!need) {
            break;
        }
    }
}

/* ------------------------------------------------------------ playback */

static bool RefreshSession(bool force) {
    if (!AudioReady()) {
        g_voice_active = false;
        return false;
    }
    mos_audio_session_t snap;
    if (!SessionInfo(&snap)) {
        if (!g_session_poll_error) {
            SetStatus("Playback state is unavailable.");
            g_session_poll_error = true;
        }
        return false;
    }
    g_session_poll_error = false;
    if (snap.source == MOS_AUDIO_SOURCE_VOICE) {
        bool ended =
            (snap.state == MOS_AUDIO_PLAYBACK_IDLE &&
             (snap.flags & MOS_AUDIO_SESSION_FLAG_ENDED) != 0);
        bool changed = force || snap.state != g_last_voice_state ||
                       strcmp(snap.path, g_last_voice_path) != 0 ||
                       (snap.state == MOS_AUDIO_PLAYBACK_ERROR && snap.error[0] != '\0');
        if (changed) {
            bsb_t sb;
            char text[VN_TEXT_MAX];
            BInit(&sb, text, sizeof(text));
            if (snap.state == MOS_AUDIO_PLAYBACK_STARTING) {
                BStr(&sb, "Playback starting...");
            } else if (snap.state == MOS_AUDIO_PLAYBACK_PLAYING) {
                BStr(&sb, "Playing: ");
                BStr(&sb, snap.title[0] != '\0' ? snap.title : "voice note");
            } else if (snap.state == MOS_AUDIO_PLAYBACK_PAUSED) {
                BStr(&sb, "Playback paused");
                if (snap.interruptions != 0) {
                    BStr(&sb, " (interrupted)");
                }
                BStr(&sb, ".");
            } else if (snap.state == MOS_AUDIO_PLAYBACK_ERROR) {
                BStr(&sb, "Playback error");
                if (snap.error[0] != '\0') {
                    BStr(&sb, ": ");
                    BStr(&sb, snap.error);
                } else {
                    BStr(&sb, ".");
                }
            } else if (ended) {
                BStr(&sb, "Playback finished.");
            } else {
                BStr(&sb, "Playback stopped.");
            }
            SetStatus(text);
        }
        g_last_voice_state = snap.state;
        voicenotes_copy_utf8(g_last_voice_path, sizeof(g_last_voice_path), snap.path);
        g_voice_active = snap.state == MOS_AUDIO_PLAYBACK_STARTING ||
                         snap.state == MOS_AUDIO_PLAYBACK_PLAYING ||
                         snap.state == MOS_AUDIO_PLAYBACK_PAUSED;
    } else {
        bool was_active = g_voice_active;
        if (was_active || (g_last_voice_state == MOS_AUDIO_PLAYBACK_STARTING ||
                           g_last_voice_state == MOS_AUDIO_PLAYBACK_PLAYING ||
                           g_last_voice_state == MOS_AUDIO_PLAYBACK_PAUSED)) {
            SetStatus("Playback stopped.");
        }
        g_voice_active = false;
        g_last_voice_state = 0xFFFFFFFFu;
        g_last_voice_path[0] = '\0';
    }
    return true;
}

static const char* AudioErrorText(int32_t rc) {
    switch (rc) {
        case MOS_ERR_DENIED:
            return "Audio permission denied.";
        case MOS_ERR_BUSY:
            return "Audio is busy (another playback, recording, or a call/ring).";
        case MOS_ERR_INVALID:
            return "The playback path is invalid.";
        case MOS_ERR_IO:
            return "The recording file could not be opened.";
        case MOS_ERR_UNSUPPORTED:
            return "Playback is not available on this host.";
        default:
            return "Playback could not start.";
    }
}

static void PlayEntry(int index) {
    if (index < 0 || index >= g_entry_count) {
        return;
    }
    if (!AudioReady()) {
        SetStatus("Playback is not available on this host.");
        return;
    }
    char path[VOICENOTES_PATH_MAX];
    char title[MOS_AUDIO_SESSION_TITLE_MAX + 1];
    voicenotes_copy_utf8(path, sizeof(path), g_entries[index].path);
    voicenotes_copy_line(title, sizeof(title),
                         g_entries[index].title[0] != '\0' ? g_entries[index].title : "Voice note");
    if (MicReady()) {
        bool refreshed = PollCapture();
        if (refreshed) {
            int again = FindEntry(path);
            g_selected = again;
            if (again >= 0) {
                voicenotes_copy_utf8(g_selected_path, sizeof(g_selected_path), path);
            } else {
                g_selected_path[0] = '\0';
            }
            RebuildRows();
        }
    }
    if (g_rec_pending || (g_have_mic_info && (g_mic_info.state == MOS_MICROPHONE_RECORDING ||
                                               g_mic_info.state == MOS_MICROPHONE_PAUSED))) {
        SetStatus("Stop the recording before playing.");
        return;
    }
    if (!voicenotes_path_is_note(path)) {
        SetStatus("That row is not a playable voice note path.");
        return;
    }
    int32_t rc = A->audio_play_session(H, path, title, MOS_AUDIO_SOURCE_VOICE, 0);
    if (rc != MOS_OK) {
        SetStatus(AudioErrorText(rc));
        return;
    }
    g_last_voice_state = 0xFFFFFFFFu;
    g_last_voice_path[0] = '\0';
    RefreshSession(true);
    StartTickerIfNeeded();
    RequestRefresh(MOS_REFRESH_PARTIAL);
}

static void StopPlayback(void) {
    if (!AudioReady()) {
        SetStatus("Playback is not available on this host.");
        return;
    }
    mos_audio_session_t snap;
    if (!SessionInfo(&snap)) {
        SetStatus("Playback state is unavailable.");
        return;
    }
    if (snap.source != MOS_AUDIO_SOURCE_VOICE) {
        SetStatus("No voice note is playing.");
        return;
    }
    int32_t rc = A->audio_stop(H);
    if (rc != MOS_OK) {
        SetStatus(AudioErrorText(rc));
        return;
    }
    SetStatus("Playback stopped.");
    RefreshSession(false);
}

static void TogglePause(void) {
    if (!MicReady()) {
        SetStatus("Microphone capture is not available on this host.");
        return;
    }
    mos_microphone_info_t info;
    if (!MicInfo(&info)) {
        SetStatus("Microphone state is unavailable.");
        return;
    }
    g_mic_info = info;
    g_have_mic_info = true;
    if (info.state == MOS_MICROPHONE_RECORDING) {
        int32_t rc = A->audio_mic_pause(H, true);
        if (rc != MOS_OK) {
            SetStatus(rc == MOS_ERR_INVALID ? "Nothing is recording." : "Could not pause recording.");
            return;
        }
        SetStatus("Recording paused.");
    } else if (info.state == MOS_MICROPHONE_PAUSED) {
        int32_t rc = A->audio_mic_pause(H, false);
        if (rc != MOS_OK) {
            SetStatus(rc == MOS_ERR_INVALID ? "Nothing is paused." : "Could not resume recording.");
            return;
        }
        SetStatus("Recording resumed.");
    } else if (info.state == MOS_MICROPHONE_FINISHED) {
        SetStatus("The recording has finished.");
        return;
    } else if (info.state == MOS_MICROPHONE_ERROR) {
        SetStatus("The recording has stopped with an error.");
        return;
    } else {
        SetStatus("Nothing is recording.");
        return;
    }
    PollCapture();
    UpdateRecorderLabels(true);
    StartTickerIfNeeded();
    RequestRefresh(MOS_REFRESH_PARTIAL);
}

static void StopRecording(void) {
    if (!MicReady()) {
        SetStatus("Microphone capture is not available on this host.");
        return;
    }
    if (!g_rec_pending) {
        return;
    }
    int32_t rc = A->audio_mic_stop(H);
    bool event = PollCapture();
    UpdateRecorderLabels(true);
    if (!event && g_rec_pending) {
        SetStatus(rc == MOS_OK ? "Stopping the recording..." : "Could not finalize the recording.");
    }
    StartTickerIfNeeded();
}

static void StartRecording(void) {
    if (g_confirm_delete) {
        SetStatus("Confirm or cancel the delete first.");
        return;
    }
    if (!MicReady()) {
        SetStatus("Microphone capture is unavailable (permission or service missing).");
        if (g_intent_id != 0) {
            FinishIntent(MOS_INTENT_OUTCOME_UNAVAILABLE);
        }
        return;
    }
    if (!StorageReady()) {
        SetStatus("Storage is not available; recording was not started.");
        if (g_intent_id != 0) {
            FinishIntent(MOS_INTENT_OUTCOME_UNAVAILABLE);
        }
        return;
    }
    mos_microphone_info_t current;
    if (MicInfo(&current) &&
        (current.state == MOS_MICROPHONE_RECORDING || current.state == MOS_MICROPHONE_PAUSED)) {
        SetStatus("A recording is already in progress.");
        return;
    }
    char path[VOICENOTES_PATH_MAX];
    voicenotes_datetime_t dt;
    bool have_time = false;
    if (!ChooseRecordingPath(path, sizeof(path), &dt, &have_time)) {
        SetStatus("No free recording name is available; nothing was recorded.");
        if (g_intent_id != 0) {
            FinishIntent(MOS_INTENT_OUTCOME_FAILED);
        }
        return;
    }
    BuildRecordingMeta(have_time ? &dt : NULL);
    int32_t rc = A->audio_mic_start(H, path, 0);
    if (rc != MOS_OK) {
        const char* text = "Recording could not start.";
        switch (rc) {
            case MOS_ERR_DENIED:
                text = "Microphone permission denied; recording not started.";
                break;
            case MOS_ERR_BUSY:
                text = "Microphone is busy (another capture or a call/ring).";
                break;
            case MOS_ERR_INVALID:
                text = "The recording path was rejected.";
                break;
            case MOS_ERR_IO:
                text = "Recording could not start: storage unavailable, full, or destination exists.";
                break;
            case MOS_ERR_UNSUPPORTED:
                text = "Microphone capture service is unavailable.";
                break;
            default:
                break;
        }
        SetStatus(text);
        if (g_intent_id != 0) {
            FinishIntent(OutcomeForStart(rc));
        }
        return;
    }
    voicenotes_copy_utf8(g_rec_path, sizeof(g_rec_path), path);
    g_rec_pending = true;
    PollCapture();
    UpdateRecorderLabels(true);
    RefreshSession(false);
    if (g_rec_pending) {
        SetStatus(g_intent_id != 0 ? "Recording for the attach request."
                                   : "Recording. Pause or Stop when done.");
    }
    StartTickerIfNeeded();
    RequestRefresh(MOS_REFRESH_PARTIAL);
}

/* ------------------------------------------------------------ deletion */

static void CancelConfirm(void) {
    g_confirm_delete = false;
    g_pending_delete[0] = '\0';
    UpdateModeUi();
    SetStatus("Delete cancelled.");
}

static void RequestDelete(void) {
    if (g_rec_pending ||
        (MicReady() && g_have_mic_info && (g_mic_info.state == MOS_MICROPHONE_RECORDING ||
                                           g_mic_info.state == MOS_MICROPHONE_PAUSED))) {
        SetStatus("Stop the recording before deleting.");
        return;
    }
    if (g_selected < 0 || g_selected >= g_entry_count) {
        SetStatus("Select a recording to delete.");
        return;
    }
    if (!voicenotes_path_is_note(g_entries[g_selected].path)) {
        SetStatus("That row is not a deletable voice note.");
        return;
    }
    voicenotes_copy_utf8(g_pending_delete, sizeof(g_pending_delete),
                         g_entries[g_selected].path);
    g_confirm_delete = true;
    UpdateModeUi();
    bsb_t sb;
    char text[VN_TEXT_MAX];
    BInit(&sb, text, sizeof(text));
    BStr(&sb, "Delete ");
    BStr(&sb, g_entries[g_selected].name);
    BStr(&sb, "? Tap Confirm or Cancel.");
    SetStatus(text);
}

static void ConfirmDelete(void) {
    if (!g_confirm_delete) {
        return;
    }
    g_confirm_delete = false;
    char target[VOICENOTES_PATH_MAX];
    voicenotes_copy_utf8(target, sizeof(target), g_pending_delete);
    g_pending_delete[0] = '\0';
    UpdateModeUi();
    if (!voicenotes_path_is_note(target)) {
        SetStatus("The delete target is not inside user/voicenotes.");
        return;
    }
    char sidecar[VOICENOTES_PATH_MAX];
    bool has_sidecar = voicenotes_wav_to_sidecar_path(target, sidecar, sizeof(sidecar)) &&
                       FileExists(sidecar);
    mos_audio_session_t snap;
    bool stop_ok = true;
    if (AudioReady() && SessionInfo(&snap) && snap.source == MOS_AUDIO_SOURCE_VOICE &&
        strcmp(snap.path, target) == 0) {
        if (A->audio_stop(H) != MOS_OK) {
            stop_ok = false;
        }
    }
    if (!stop_ok) {
        SetStatus("Could not stop playback; the recording was not deleted.");
        return;
    }
    if (has_sidecar) {
        if (A->file_remove(H, sidecar) != MOS_OK) {
            SetStatus("Delete failed: the sidecar could not be removed.");
            return;
        }
    }
    bool wav_exists = FileExists(target);
    if (wav_exists) {
        if (A->file_remove(H, target) != MOS_OK) {
            SetStatus("Delete failed: the recording could not be removed.");
            RefreshList();
            return;
        }
    }
    g_selected = -1;
    g_selected_path[0] = '\0';
    bool refreshed = RefreshList();
    if (AudioReady()) {
        RefreshSession(false);
    }
    if (refreshed) {
        if (wav_exists) {
            SetStatus("Recording deleted.");
        } else {
            SetStatus("The recording was already gone; its sidecar was cleaned up.");
        }
    }
    RequestRefresh(MOS_REFRESH_PARTIAL);
    StartTickerIfNeeded();
}

/* ------------------------------------------------------------- refresh */

static void RefreshNow(void) {
    RefreshList();
    PollCapture();
    RefreshSession(false);
    UpdateRecorderLabels(true);
    StartTickerIfNeeded();
}

/* ----------------------------------------------------------- intent UI */

static void OpenIntentTarget(void) {
    if (g_intent_id == 0) {
        return;
    }
    int idx = FindEntry(g_intent.path);
    if (idx < 0) {
        SetStatus(EndsWith(g_intent.path, ".wav")
                      ? "No existing voice note is at the request path."
                      : "The request path is not an existing voice note; record one or cancel.");
        return;
    }
    g_confirm_delete = false;
    g_selected = idx;
    voicenotes_copy_utf8(g_selected_path, sizeof(g_selected_path), g_entries[idx].path);
    RebuildRows();
    PlayEntry(idx);
}

static void CancelIntent(void) {
    if (g_intent_id == 0) {
        return;
    }
    if (g_rec_pending ||
        (MicReady() && g_have_mic_info && (g_mic_info.state == MOS_MICROPHONE_RECORDING ||
                                           g_mic_info.state == MOS_MICROPHONE_PAUSED))) {
        SetStatus("Stop the recording before cancelling the attach request.");
        return;
    }
    FinishIntent(MOS_INTENT_OUTCOME_CANCELLED);
    SetStatus("Attach request cancelled.");
}

/* -------------------------------------------------------------- events */

/* Play: the selected note, or the newest one when none is selected. */
static void PlaySelected(void) {
    if (g_entry_count <= 0) {
        SetStatus("No recordings yet. Tap Record to make one.");
        return;
    }
    int row = g_selected >= 0 && g_selected < g_entry_count ? g_selected : 0;
    g_selected = row;
    voicenotes_copy_utf8(g_selected_path, sizeof(g_selected_path), g_entries[row].path);
    RebuildRows();
    PlayEntry(row);
}

static void OnButton(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    int index = (int)(intptr_t)context;
    Lock();
    if (index == 0) {
        StartRecording();
    } else if (index == 1) {
        /* Pause/Resume while a recording runs; otherwise Play. */
        if (g_have_mic_info && (g_mic_info.state == MOS_MICROPHONE_RECORDING ||
                                g_mic_info.state == MOS_MICROPHONE_PAUSED)) {
            TogglePause();
        } else {
            PlaySelected();
        }
    } else if (index == 2) {
        bool cap_event = false;
        if (MicReady()) {
            cap_event = PollCapture();
        }
        if (g_have_mic_info && (g_mic_info.state == MOS_MICROPHONE_RECORDING ||
                                g_mic_info.state == MOS_MICROPHONE_PAUSED)) {
            StopRecording();
        } else if (cap_event) {
            UpdateRecorderLabels(true);
            StartTickerIfNeeded();
        } else if (AudioReady()) {
            StopPlayback();
            StartTickerIfNeeded();
        } else {
            SetStatus("Nothing is recording or playing.");
        }
    } else if (index == 3) {
        if (g_confirm_delete) {
            ConfirmDelete();
        } else if (g_intent_id != 0) {
            OpenIntentTarget();
        } else {
            RequestDelete();
        }
    } else if (index == 4) {
        if (g_confirm_delete) {
            CancelConfirm();
        } else if (g_intent_id != 0) {
            CancelIntent();
        } else {
            RefreshNow();
        }
    }
    Unlock();
}

static void OnListClick(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if (event != MOS_EVENT_CLICK || data == NULL) {
        return;
    }
    Lock();
    int row = *(const int32_t*)data;
    if (row < 0 || row >= g_entry_count) {
        Unlock();
        return;
    }
    bool was_confirm = g_confirm_delete;
    g_confirm_delete = false;
    g_pending_delete[0] = '\0';
    g_selected = row;
    voicenotes_copy_utf8(g_selected_path, sizeof(g_selected_path), g_entries[row].path);
    RebuildRows();
    if (was_confirm) {
        UpdateModeUi();
    }
    PlayEntry(row);
    Unlock();
}

/* ------------------------------------------------------------ lifecycle */

static void ResetStatics(void) {
    g_root = NULL;
    g_header = NULL;
    g_status_label = NULL;
    g_context_label = NULL;
    g_source_label = NULL;
    g_elapsed_label = NULL;
    g_level_label = NULL;
    g_list = NULL;
    for (int i = 0; i < VN_BTN_COUNT; ++i) {
        g_btn[i] = NULL;
    }
    g_entry_count = 0;
    g_ui_rows = 0;
    g_selected = -1;
    g_selected_path[0] = '\0';
    g_confirm_delete = false;
    g_pending_delete[0] = '\0';
    g_list_skipped = false;
    memset(&g_intent, 0, sizeof(g_intent));
    g_intent_id = 0;
    g_intent_last_id = 0;
    g_rec_pending = false;
    g_rec_path[0] = '\0';
    memset(&g_rec_meta, 0, sizeof(g_rec_meta));
    g_voice_active = false;
    g_last_voice_state = 0xFFFFFFFFu;
    g_last_voice_path[0] = '\0';
    g_session_poll_error = false;
    g_shown_state = -1;
    g_shown_second = 0xFFFFFFFFu;
    memset(g_status, 0, sizeof(g_status));
    memset(g_context_text, 0, sizeof(g_context_text));
    memset(g_source_text, 0, sizeof(g_source_text));
    memset(g_elapsed_text, 0, sizeof(g_elapsed_text));
    memset(g_level_text, 0, sizeof(g_level_text));
    for (int i = 0; i < VN_BTN_COUNT; ++i) {
        memset(g_btn_text[i], 0, sizeof(g_btn_text[i]));
    }
    memset(g_entries, 0, sizeof(g_entries));
    g_ticker = NULL;
    g_tick_stop = true;
    g_tick_gen = 0;
    g_ticker_running = false;
    g_ticker_spawns = 0;
    g_in_ticker = false;
    g_have_mic_info = false;
    memset(&g_mic_info, 0, sizeof(g_mic_info));
}

static void CreateUi(void) {
    g_root = A->root(H);
    if (g_root == NULL) {
        return;
    }
    mos_rect_t r;
    r.x = 0;
    r.y = 0;
    r.w = 10;
    r.h = 10;
    mos_style_t title_style;
    memset(&title_style, 0, sizeof(title_style));
    title_style.font_size = 32;
    title_style.radius = -1;
    mos_style_t status_style;
    memset(&status_style, 0, sizeof(status_style));
    status_style.font_size = 22;
    status_style.radius = -1;
    mos_style_t small_style;
    memset(&small_style, 0, sizeof(small_style));
    small_style.font_size = 14;
    small_style.radius = -1;
    mos_style_t elapsed_style;
    memset(&elapsed_style, 0, sizeof(elapsed_style));
    elapsed_style.font_size = 28;
    elapsed_style.radius = -1;
    mos_style_t level_style;
    memset(&level_style, 0, sizeof(level_style));
    level_style.font_size = 16;
    level_style.radius = -1;
    mos_style_t button_style;
    memset(&button_style, 0, sizeof(button_style));
    button_style.font_size = 18;
    button_style.radius = -1;
    mos_style_t record_style;
    memset(&record_style, 0, sizeof(record_style));
    record_style.font_size = 32;
    record_style.radius = 8;
    record_style.border = 2;
    record_style.filled = true;

    g_header = A->label(H, g_root, r, "Voice Notes");
    if (g_header != NULL) {
        A->set_style(H, g_header, &title_style);
    }
    g_status_label = A->label(H, g_root, r, "");
    if (g_status_label != NULL) {
        A->set_style(H, g_status_label, &status_style);
    }
    g_context_label = A->label(H, g_root, r, "");
    if (g_context_label != NULL) {
        A->set_style(H, g_context_label, &small_style);
        A->set_visible(H, g_context_label, false);
    }
    g_source_label = A->label(H, g_root, r, "");
    if (g_source_label != NULL) {
        A->set_style(H, g_source_label, &small_style);
        A->set_visible(H, g_source_label, false);
    }
    g_elapsed_label = A->label(H, g_root, r, "");
    if (g_elapsed_label != NULL) {
        A->set_style(H, g_elapsed_label, &elapsed_style);
    }
    g_level_label = A->label(H, g_root, r, "");
    if (g_level_label != NULL) {
        A->set_style(H, g_level_label, &level_style);
    }
    g_list = A->list(H, g_root, r, OnListClick, NULL);
    for (int i = 0; i < VN_BTN_COUNT; ++i) {
        g_btn[i] = A->button(H, g_root, r, "", OnButton, (void*)(intptr_t)i);
    }
    if (g_btn[0] != NULL) {
        A->set_style(H, g_btn[0], &record_style);
    }
    for (int i = 1; i < VN_BTN_COUNT; ++i) {
        if (g_btn[i] != NULL) {
            A->set_style(H, g_btn[i], &button_style);
        }
    }
}

int mos_app_main(int argc, char** argv) {
    if (argc != 1 || argv == NULL || argv[0] == NULL) {
        return 1;
    }
    A = (const struct mos_api*)argv[0];
    if (A->abi_version != 2 ||
        (A->caps & (MOS_CAP_UI | MOS_CAP_FONTS)) != (MOS_CAP_UI | MOS_CAP_FONTS)) {
        return 2;
    }
    if (A->root == NULL || A->label == NULL || A->button == NULL || A->list == NULL ||
        A->list_row_add == NULL || A->set_text == NULL || A->set_style == NULL ||
        A->set_visible == NULL || A->set_rect == NULL || A->clear == NULL) {
        return 2;
    }
    H = A->host_context;
    ResetStatics();
    g_lock = A->mutex_create != NULL ? A->mutex_create(H) : NULL;

    Lock();
    CreateUi();
    UpdateModeUi();
    UpdateRecorderLabels(true);
    bool listed = RefreshList();
    if (!StorageReady()) {
        SetStatus("Storage is not available; list and recording are disabled.");
    } else if (listed) {
        if (g_entry_count == 0) {
            SetStatus("No recordings yet. Tap Record to start.");
        } else if (g_list_skipped) {
            SetStatus("Only the first 64 recordings are listed.");
        } else {
            SetStatus("Tap a recording, or Play, to listen.");
        }
    }
    PollCapture();
    RefreshSession(false);
    UpdateRecorderLabels(true);
    PollIntent();
    StartTickerIfNeeded();
    Unlock();
    return 0;
}

void mos_app_pause(void* host) {
    (void)host;
    if (A == NULL) {
        return;
    }
    StopTickerAndJoin();
    Lock();
    if (MicReady()) {
        bool event = PollCapture();
        if (!event &&
            (g_have_mic_info && (g_mic_info.state == MOS_MICROPHONE_RECORDING ||
                                 g_mic_info.state == MOS_MICROPHONE_PAUSED))) {
            A->audio_mic_stop(H);
            PollCapture();
        }
        UpdateRecorderLabels(true);
    }
    Unlock();
}

void mos_app_resume(void* host) {
    (void)host;
    if (A == NULL) {
        return;
    }
    Lock();
    g_tick_stop = false;
    PollCapture();
    RefreshSession(false);
    RefreshList();
    UpdateRecorderLabels(true);
    PollIntent();
    StartTickerIfNeeded();
    Unlock();
}
