/*
 * Timer — a calm timekeeping instrument: stopwatch, countdown presets and a
 * custom countdown.
 *
 * Composition: an oversized clock, a static 1-bit segmented progress rail
 * drawn on an app canvas (with a readable text-rail fallback when canvas
 * services or allocation are unavailable), focused Start/Pause/Reset controls,
 * a row of distinct presets and a custom-total strip.  No animation: the rail
 * and clock only change on a displayed-second change or a control action.
 *
 * Time comes from api->time_epoch() (seconds); a small background task refreshes
 * the display once per second while running. The task stops in mos_app_pause()
 * so the runtime can unload the ELF; wall-clock math keeps the count accurate
 * across standby, and mos_app_resume() restarts the task.
 *
 * ABI note: there is no UI timer primitive and no monotonic millisecond clock in
 * ABI 2, so the resolution is one second and the ticker is a FreeRTOS task that
 * calls set_text (the runtime serialises callbacks).
 */
#include "mos_api.h"
#include "timer_core.h"

#define MODE_STOPWATCH 0
#define MODE_COUNTDOWN 1
#define PRESET_COUNT 5
#define RAIL_BLOCKS 30
#define FALLBACK_BLOCKS 10

static const struct mos_api* api;
static void* s_lock;
static void* s_ticker;
static volatile bool s_tick_stop;
static bool s_ticker_running;
static volatile int32_t s_tick_gen;
static int32_t s_spawns;
static int32_t s_ticker_gen;            /* generation s_ticker was spawned with */
static volatile int32_t s_exited_gen;   /* last ticker generation that returned */

static int32_t s_w;
static int32_t s_h;

static bool s_countdown;
static bool s_running;
static bool s_done;
static int64_t s_total;
static int64_t s_accum;
static int64_t s_start;

static void* s_title;
static void* s_mode_btn[2];
static void* s_time_btn;
static void* s_state;
static void* s_start_btn;
static void* s_reset_btn;
static void* s_presets[PRESET_COUNT];
static void* s_custom_label;
static void* s_custom_btn[4];
static void* s_canvas;
static void* s_progress_label;
static void* s_hint_label;

static int32_t s_clock_font_base;
static int32_t s_clock_font_size;
static int32_t s_mode_font;
static int32_t s_preset_font;
static int32_t s_rail_w;
static int32_t s_rail_h;
static int32_t s_progress_key;
static int32_t s_selected_preset;

static char s_time_cache[24];
static char s_state_cache[64];
static char s_progress_cache[40];

static void ApplyModeStyles(void);

/* ---------------------------------------------------------------- helpers */

static const char* Tr(const char* en, const char* zh) {
    if (api->language != NULL && api->language[0] == 'z' && api->language[1] == 'h') {
        return zh;
    }
    return en;
}

static bool Same(const char* a, const char* b) {
    while (*a != '\0' && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

static void Copy(char* out, size_t cap, const char* text) {
    size_t i = 0;
    if (cap == 0) {
        return;
    }
    while (text[i] != '\0' && i + 1 < cap) {
        out[i] = text[i];
        ++i;
    }
    out[i] = '\0';
}

static int32_t ClampI32(int32_t value, int32_t low, int32_t high) {
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

static int64_t Now(void) {
    return api->time_epoch(api->host_context);
}

static void Lock(void) {
    if (s_lock != NULL && api->mutex_lock != NULL) {
        api->mutex_lock(api->host_context, s_lock, 1000);
    }
}

static void Unlock(void) {
    if (s_lock != NULL && api->mutex_unlock != NULL) {
        api->mutex_unlock(api->host_context, s_lock);
    }
}

static void KeepAwake(bool on) {
    if ((api->caps & MOS_CAP_POWER) != 0 && api->keep_awake != NULL) {
        api->keep_awake(api->host_context, on);
    }
}

static void StyleWidget(void* widget, int32_t font_size, mos_align_t align, int32_t radius,
                        int32_t border, bool filled) {
    if (widget == NULL || api->set_style == NULL) {
        return;
    }
    mos_style_t st = {font_size, align, radius, border, filled};
    api->set_style(api->host_context, widget, &st);
}

static void* NewLabel(void* parent, mos_rect_t rect, const char* text, int32_t font_size,
                      mos_align_t align, int32_t radius, int32_t border, bool filled) {
    if (api->label == NULL) {
        return NULL;
    }
    void* widget = api->label(api->host_context, parent, rect, text);
    StyleWidget(widget, font_size, align, radius, border, filled);
    return widget;
}

static void* NewButton(void* parent, mos_rect_t rect, const char* text, mos_event_cb cb,
                       void* context, int32_t font_size, mos_align_t align, int32_t radius,
                       int32_t border, bool filled) {
    if (api->button == NULL) {
        return NULL;
    }
    void* widget = api->button(api->host_context, parent, rect, text, cb, context);
    StyleWidget(widget, font_size, align, radius, border, filled);
    return widget;
}

/* ---------------------------------------------------------------- timing */

/* Caller holds the lock. */
static int64_t ElapsedLocked(void) {
    int64_t elapsed = s_accum;
    if (s_running) {
        int64_t now = Now();
        if (now > s_start) {
            elapsed += now - s_start;
        }
    }
    return elapsed < 0 ? 0 : elapsed;
}

/* Caller holds the lock. */
static int64_t DisplayLocked(void) {
    if (!s_countdown) {
        return ElapsedLocked();
    }
    return timer_countdown_remaining(s_total, ElapsedLocked());
}

static void SetLabel(void* widget, const char* text, char* cache, size_t cap) {
    if (widget == NULL) {
        return;
    }
    if (Same(cache, text)) {
        return;
    }
    Copy(cache, cap, text);
    api->set_text(api->host_context, widget, text);
    /* A tick is a deliberate small update, never a full clear. */
    if (MOS_HAS_FIELD(api, display_refresh) && api->display_refresh != NULL) {
        api->display_refresh(api->host_context, MOS_REFRESH_PARTIAL);
    }
}

static void SetClock(const char* text) {
    if (s_time_btn == NULL) {
        return;
    }
    int32_t len = 0;
    while (text[len] != '\0') {
        ++len;
    }
    int32_t font = s_clock_font_base;
    if (len > 5 && len > 0) {
        font = s_clock_font_base * 5 / len;
        if (font < 44) {
            font = 44;
        }
    }
    if (font != s_clock_font_size) {
        s_clock_font_size = font;
        StyleWidget(s_time_btn, font, MOS_ALIGN_CENTER, 0, 0, false);
    }
    SetLabel(s_time_btn, text, s_time_cache, sizeof(s_time_cache));
}

static void RefreshTime(void) {
    Lock();
    int64_t seconds = DisplayLocked();
    Unlock();
    char text[24];
    timer_format(seconds, text, sizeof(text));
    SetClock(text);
}

/* ------------------------------------------------------------- progress */

static bool CanvasReady(void) {
    if (api == NULL || s_canvas == NULL) {
        return false;
    }
    if ((api->caps & MOS_CAP_CANVAS) == 0) {
        return false;
    }
    if (!MOS_HAS_FIELD(api, canvas_clear) || api->canvas_clear == NULL ||
        !MOS_HAS_FIELD(api, canvas_rect) || api->canvas_rect == NULL ||
        !MOS_HAS_FIELD(api, canvas_commit) || api->canvas_commit == NULL) {
        return false;
    }
    return true;
}

static void DrawProgressRail(int32_t lit) {
    if (!CanvasReady()) {
        return;
    }
    void* host = api->host_context;
    api->canvas_clear(host, s_canvas, 255);
    int32_t gap = s_rail_w >= 400 ? 5 : 3;
    int32_t margin = s_rail_w >= 400 ? 10 : 6;
    if (margin * 2 + gap * (RAIL_BLOCKS - 1) + RAIL_BLOCKS * 3 > s_rail_w) {
        gap = 2;
        margin = 4;
    }
    int32_t cell_w = (s_rail_w - 2 * margin - gap * (RAIL_BLOCKS - 1)) / RAIL_BLOCKS;
    if (cell_w < 2) {
        cell_w = 2;
    }
    int32_t total_w = RAIL_BLOCKS * cell_w + gap * (RAIL_BLOCKS - 1);
    int32_t x0 = (s_rail_w - total_w) / 2;
    if (x0 < 0) {
        x0 = 0;
    }
    int32_t cell_h = s_rail_h * 2 / 3;
    if (cell_h < 2) {
        cell_h = 2;
    }
    if (cell_h > s_rail_h - 4) {
        cell_h = s_rail_h - 4;
    }
    if (cell_h < 2) {
        cell_h = s_rail_h > 2 ? s_rail_h - 2 : 1;
    }
    int32_t y0 = (s_rail_h - cell_h) / 2;
    if (y0 < 0) {
        y0 = 0;
    }
    for (int32_t i = 0; i < RAIL_BLOCKS; ++i) {
        int32_t x = x0 + i * (cell_w + gap);
        mos_rect_t r = {x, y0, cell_w, cell_h};
        if (r.x + r.w > s_rail_w) {
            r.w = s_rail_w - r.x;
        }
        if (r.w <= 0) {
            continue;
        }
        if (i < lit) {
            api->canvas_rect(host, s_canvas, r, 0, 1, true);
        } else {
            api->canvas_rect(host, s_canvas, r, 0, 1, false);
        }
    }
    api->canvas_commit(host, s_canvas);
}

static void BuildFallbackText(int32_t blocks, char* text, size_t cap) {
    int32_t at = 0;
    if (cap < 20) {
        return;
    }
    text[at++] = '[';
    for (int32_t i = 0; i < FALLBACK_BLOCKS; ++i) {
        text[at++] = i < blocks ? '#' : '-';
    }
    text[at++] = ']';
    text[at++] = ' ';
    int32_t percent = blocks * 100 / FALLBACK_BLOCKS;
    if (percent >= 100) {
        text[at++] = '1';
        text[at++] = '0';
        text[at++] = '0';
    } else {
        if (percent < 10) {
            text[at++] = ' ';
            text[at++] = ' ';
            text[at++] = (char)('0' + percent);
        } else {
            text[at++] = ' ';
            text[at++] = (char)('0' + (percent / 10) % 10);
            text[at++] = (char)('0' + percent % 10);
        }
    }
    text[at++] = '%';
    text[at] = '\0';
}

static void RefreshProgress(void) {
    Lock();
    bool countdown = s_countdown;
    int64_t seconds = DisplayLocked();
    int64_t total = s_total;
    Unlock();
    if (s_canvas != NULL && CanvasReady()) {
        int32_t blocks = timer_progress_blocks(RAIL_BLOCKS, countdown, seconds, total);
        if (blocks != s_progress_key) {
            s_progress_key = blocks;
            DrawProgressRail(blocks);
        }
        return;
    }
    if (s_progress_label != NULL) {
        int32_t blocks = timer_progress_blocks(FALLBACK_BLOCKS, countdown, seconds, total);
        char text[32];
        BuildFallbackText(blocks, text, sizeof(text));
        SetLabel(s_progress_label, text, s_progress_cache, sizeof(s_progress_cache));
    }
}

static const char* StateText(void) {
    if (s_done) {
        return Tr("Time's up", "时间到");
    }
    if (s_running) {
        if (!s_ticker_running) {
            return Tr("Running - tap the time to refresh", "计时中 - 点时间刷新");
        }
        return s_countdown ? Tr("Counting down", "倒计时中") : Tr("Running", "计时中");
    }
    if (s_countdown) {
        return Tr("Ready - start when you are", "就绪");
    }
    return Tr("Ready", "就绪");
}

static void RefreshState(void) {
    SetLabel(s_state, StateText(), s_state_cache, sizeof(s_state_cache));
}

/* Caller holds the lock: completes a due countdown once. */
static bool FinishIfDueLocked(void) {
    if (s_running && s_countdown && DisplayLocked() <= 0) {
        s_running = false;
        s_done = true;
        s_accum = s_total;
        return true;
    }
    return false;
}

static void SetStartLabel(void) {
    const char* text = s_running ? Tr("Pause", "暂停")
                       : s_done  ? Tr("Restart", "重新开始")
                                 : Tr("Start", "开始");
    if (s_start_btn != NULL) {
        api->set_text(api->host_context, s_start_btn, text);
    }
}

static void UpdateAll(void) {
    RefreshTime();
    RefreshProgress();
    RefreshState();
    SetStartLabel();
}

static void FireDone(void) {
    KeepAwake(false);
    if ((api->caps & MOS_CAP_NOTIFY) != 0 && MOS_HAS_FIELD(api, notify) &&
        api->notify != NULL) {
        api->notify(api->host_context, Tr("Timer", "计时器"), Tr("Time's up", "时间到"));
    }
    if (api->vibrate != NULL) {
        api->vibrate(api->host_context, 700);
    }
    UpdateAll();
    if (MOS_HAS_FIELD(api, display_refresh) && api->display_refresh != NULL) {
        api->display_refresh(api->host_context, MOS_REFRESH_FULL);
    }
}

/* ---------------------------------------------------------------- ticker */

static void TickerFn(void* arg) {
    int32_t gen = (int32_t)(intptr_t)arg;
    int64_t last = -1;
    while (!s_tick_stop && gen == s_tick_gen) {
        api->sleep_ms(api->host_context, 250);
        if (s_tick_stop || gen != s_tick_gen) {
            break;
        }
        bool finished = false;
        int64_t seconds;
        Lock();
        seconds = DisplayLocked();
        finished = FinishIfDueLocked();
        if (finished) {
            seconds = 0;
        }
        Unlock();
        if (finished) {
            FireDone();
            break;
        }
        if (seconds != last) {
            last = seconds;
            char text[24];
            timer_format(seconds, text, sizeof(text));
            SetClock(text);
            RefreshProgress();
        }
        RefreshState();
    }
    if (gen == s_tick_gen) {
        s_ticker_running = false;
    }
    s_exited_gen = gen;
}

static bool StartTicker(void) {
    if ((api->caps & MOS_CAP_TASKS) == 0 || !MOS_HAS_FIELD(api, task_spawn) ||
        api->task_spawn == NULL || api->sleep_ms == NULL) {
        return false;
    }
    if (s_ticker_running) {
        return true;
    }
    /* A host task slot stays taken until joined. Join a ticker that already
     * returned (pause, then standby/wake) so its slot and spawn count come
     * back; one that has not seen its stop flag yet keeps counting. */
    if (s_ticker != NULL && s_exited_gen == s_ticker_gen && MOS_HAS_FIELD(api, task_join) &&
        api->task_join != NULL) {
        api->task_join(api->host_context, s_ticker);
        s_ticker = NULL;
        if (s_spawns > 0) {
            --s_spawns;
        }
    }
    if (s_spawns >= 6) {
        return false;
    }
    ++s_spawns;
    ++s_tick_gen;
    s_tick_stop = false;
    s_ticker_running = true;
    s_ticker_gen = s_tick_gen;
    s_ticker = api->task_spawn(api->host_context, TickerFn, (void*)(intptr_t)s_tick_gen, "timer",
                               4096, 1);
    if (s_ticker == NULL) {
        s_ticker_running = false;
        return false;
    }
    return true;
}

/* ----------------------------------------------------------------- input */

static void OnStart(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    bool keep = false;
    Lock();
    if (!s_running) {
        if (s_done) {
            s_accum = 0;
            s_done = false;
        }
        if (s_countdown && timer_countdown_remaining(s_total, s_accum) <= 0) {
            s_accum = 0;
            s_done = false;
        }
        s_start = Now();
        s_running = true;
        keep = true;
    } else {
        s_accum = ElapsedLocked();
        s_running = false;
    }
    Unlock();
    KeepAwake(keep);
    if (keep && !s_ticker_running) {
        StartTicker();
    }
    UpdateAll();
}

static void OnReset(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    Lock();
    s_running = false;
    s_done = false;
    s_accum = 0;
    Unlock();
    KeepAwake(false);
    UpdateAll();
}

static void OnTimeTap(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    /* The display is a button so e-ink users can force a refresh when the host
     * gave the app no task. It also completes a countdown that is already due. */
    bool finished;
    Lock();
    finished = FinishIfDueLocked();
    Unlock();
    if (finished) {
        FireDone();
        return;
    }
    UpdateAll();
}

static void OnPreset(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    int32_t index = (int32_t)(intptr_t)context;
    static const int32_t k_minutes[PRESET_COUNT] = {1, 3, 5, 10, 25};
    if (index < 0 || index >= PRESET_COUNT) {
        return;
    }
    Lock();
    s_countdown = true;
    s_running = false;
    s_done = false;
    s_accum = 0;
    s_total = (int64_t)k_minutes[index] * 60;
    s_selected_preset = index;
    Unlock();
    KeepAwake(false);
    ApplyModeStyles();
    UpdateAll();
}

static void OnCustom(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    static const int32_t k_delta[4] = {-60, 60, -10, 10};
    int32_t index = (int32_t)(intptr_t)context;
    if (index < 0 || index >= 4) {
        return;
    }
    Lock();
    s_countdown = true;
    s_running = false;
    s_done = false;
    s_accum = 0;
    s_total = timer_clamp(s_total + k_delta[index], 10, TIMER_MAX_SECONDS);
    s_selected_preset = -1;
    Unlock();
    KeepAwake(false);
    ApplyModeStyles();
    UpdateAll();
}

static void OnMode(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    bool countdown = (int32_t)(intptr_t)context == MODE_COUNTDOWN;
    if (countdown != s_countdown) {
        Lock();
        s_countdown = countdown;
        s_running = false;
        s_done = false;
        s_accum = 0;
        Unlock();
        KeepAwake(false);
    }
    ApplyModeStyles();
    UpdateAll();
}

/* ---------------------------------------------------------------- layout */

static void ApplyModeStyles(void) {
    void* host = api->host_context;
    int32_t mode_font = s_mode_font > 0 ? s_mode_font : 20;
    StyleWidget(s_mode_btn[0], mode_font, MOS_ALIGN_CENTER, 8, 1, !s_countdown);
    StyleWidget(s_mode_btn[1], mode_font, MOS_ALIGN_CENTER, 8, 1, s_countdown);
    for (int32_t i = 0; i < PRESET_COUNT; ++i) {
        if (s_presets[i] != NULL) {
            if (api->set_visible != NULL) {
                api->set_visible(host, s_presets[i], s_countdown);
            }
            if (s_countdown) {
                int32_t preset_font = s_preset_font > 0 ? s_preset_font : 22;
                bool chosen = i == s_selected_preset;
                StyleWidget(s_presets[i], preset_font, MOS_ALIGN_CENTER, 10, 2, chosen);
            }
        }
    }
    if (s_custom_label != NULL && api->set_visible != NULL) {
        api->set_visible(host, s_custom_label, s_countdown);
    }
    for (int32_t i = 0; i < 4; ++i) {
        if (s_custom_btn[i] != NULL && api->set_visible != NULL) {
            api->set_visible(host, s_custom_btn[i], s_countdown);
        }
    }
    char text[40];
    int64_t total;
    Lock();
    total = s_total;
    Unlock();
    char clock[24];
    timer_format(total, clock, sizeof(clock));
    int32_t at = 0;
    const char* prefix = Tr("Custom ", "自定义 ");
    while (*prefix != '\0' && at < (int32_t)sizeof(text) - 1) {
        text[at++] = *prefix++;
    }
    for (int32_t i = 0; clock[i] != '\0' && at < (int32_t)sizeof(text) - 1; ++i) {
        text[at++] = clock[i];
    }
    text[at] = '\0';
    if (s_custom_label != NULL && api->set_text != NULL) {
        api->set_text(host, s_custom_label, text);
    }
}

static void CreateProgressSurface(void* parent, mos_rect_t rail, int32_t font_size) {
    s_canvas = NULL;
    s_progress_label = NULL;
    s_progress_key = -1;
    s_progress_cache[0] = '\0';
    s_rail_w = rail.w;
    s_rail_h = rail.h;
    bool can_create = (api->caps & MOS_CAP_CANVAS) != 0 && MOS_HAS_FIELD(api, canvas) &&
                      api->canvas != NULL && MOS_HAS_FIELD(api, canvas_clear) &&
                      api->canvas_clear != NULL && MOS_HAS_FIELD(api, canvas_rect) &&
                      api->canvas_rect != NULL && MOS_HAS_FIELD(api, canvas_commit) &&
                      api->canvas_commit != NULL;
    if (can_create) {
        s_canvas = api->canvas(api->host_context, parent, rail, NULL, NULL);
        if (s_canvas != NULL) {
            return;
        }
    }
    s_canvas = NULL;
    /* Readable fallback when canvas is absent, incomplete or allocation failed. */
    s_progress_label = NewLabel(parent, rail, "[----------]   0%", font_size, MOS_ALIGN_CENTER,
                                8, 1, false);
}

static const char* PresetLabel(int32_t i) {
    static const char* k_labels[PRESET_COUNT] = {"1m", "3m", "5m", "10m", "25m"};
    return k_labels[i];
}

static void BuildPortrait(void* root) {
    int32_t pad = ClampI32(s_w / 20, 24, 40);
    int32_t content_w = s_w - 2 * pad;
    int32_t header_y = pad;
    int32_t header_h = ClampI32(s_h / 20, 48, 64);
    int32_t gap = 14;

    int32_t title_w = content_w * 28 / 100;
    int32_t mode_gap = 10;
    int32_t mode_w = (content_w - title_w - mode_gap * 2) / 2;
    if (mode_w < 40) {
        mode_w = 40;
    }
    s_mode_font = ClampI32(header_h * 38 / 100, 16, 24);
    s_title = NewLabel(root, (mos_rect_t){pad, header_y, title_w, header_h}, Tr("Timer", "计时器"),
                       ClampI32(header_h * 50 / 100, 20, 30), MOS_ALIGN_LEFT, 0, 0, false);
    s_mode_btn[0] = NewButton(root,
                              (mos_rect_t){pad + title_w + mode_gap, header_y, mode_w, header_h},
                              Tr("Stopwatch", "秒表"), OnMode, (void*)(intptr_t)MODE_STOPWATCH,
                              s_mode_font, MOS_ALIGN_CENTER, 8, 1, false);
    s_mode_btn[1] = NewButton(
        root, (mos_rect_t){pad + title_w + mode_gap * 2 + mode_w, header_y, mode_w, header_h},
        Tr("Countdown", "倒计时"), OnMode, (void*)(intptr_t)MODE_COUNTDOWN, s_mode_font,
        MOS_ALIGN_CENTER, 8, 1, false);

    int32_t y = header_y + header_h + gap;
    int32_t clock_h = ClampI32(s_h * 30 / 100, 160, 420);
    s_clock_font_base = ClampI32(clock_h * 48 / 100, 72, 190);
    s_clock_font_size = s_clock_font_base;
    s_time_btn = NewButton(root, (mos_rect_t){pad, y, content_w, clock_h}, "00:00", OnTimeTap,
                           NULL, s_clock_font_base, MOS_ALIGN_CENTER, 0, 0, false);
    y += clock_h + 10;

    int32_t state_h = ClampI32(s_h * 4 / 100, 32, 52);
    s_state = NewLabel(root, (mos_rect_t){pad, y, content_w, state_h}, Tr("Ready", "就绪"),
                       ClampI32(state_h * 58 / 100, 18, 28), MOS_ALIGN_CENTER, 0, 0, false);
    y += state_h + 12;

    int32_t rail_h = ClampI32(s_h * 15 / 100, 96, 200);
    CreateProgressSurface(root, (mos_rect_t){pad, y, content_w, rail_h},
                          ClampI32(rail_h * 16 / 100, 16, 24));
    y += rail_h + 16;

    int32_t controls_h = ClampI32(s_h * 12 / 100, 84, 150);
    int32_t control_font = ClampI32(controls_h * 32 / 100, 24, 46);
    int32_t control_gap = 16;
    int32_t start_w = content_w * 62 / 100;
    int32_t reset_w = content_w - start_w - control_gap;
    s_start_btn = NewButton(root, (mos_rect_t){pad, y, start_w, controls_h}, Tr("Start", "开始"),
                            OnStart, NULL, control_font, MOS_ALIGN_CENTER, 12, 2, true);
    s_reset_btn =
        NewButton(root, (mos_rect_t){pad + start_w + control_gap, y, reset_w, controls_h},
                  Tr("Reset", "重置"), OnReset, NULL, control_font, MOS_ALIGN_CENTER, 12, 2, false);
    y += controls_h + control_gap;

    int32_t preset_h = ClampI32(s_h * 10 / 100, 76, 128);
    int32_t preset_gap = 10;
    int32_t preset_w = (content_w - preset_gap * (PRESET_COUNT - 1)) / PRESET_COUNT;
    if (preset_w < 30) {
        preset_w = 30;
    }
    s_preset_font = ClampI32(preset_h * 28 / 100, 18, 34);
    for (int32_t i = 0; i < PRESET_COUNT; ++i) {
        s_presets[i] = NewButton(root,
                                 (mos_rect_t){pad + i * (preset_w + preset_gap), y, preset_w,
                                              preset_h},
                                 PresetLabel(i), OnPreset, (void*)(intptr_t)i, s_preset_font,
                                 MOS_ALIGN_CENTER, 10, 2, false);
    }
    y += preset_h + 14;

    int32_t custom_h = ClampI32(s_h * 9 / 100, 68, 112);
    int32_t label_w = content_w * 34 / 100;
    int32_t adjust_gap = 8;
    int32_t adjust_w = (content_w - label_w - adjust_gap * 4) / 4;
    if (adjust_w < 30) {
        adjust_w = 30;
    }
    int32_t custom_font = ClampI32(custom_h * 24 / 100, 16, 26);
    s_custom_label =
        NewLabel(root, (mos_rect_t){pad, y, label_w, custom_h}, Tr("Custom 05:00", "自定义 05:00"),
                 custom_font, MOS_ALIGN_LEFT, 0, 0, false);
    static const char* k_adjust[4] = {"-1m", "+1m", "-10s", "+10s"};
    int32_t adjust_font = ClampI32(custom_font * 9 / 10, 14, 22);
    int32_t x = pad + label_w + adjust_gap;
    for (int32_t i = 0; i < 4; ++i) {
        s_custom_btn[i] = NewButton(root, (mos_rect_t){x, y, adjust_w, custom_h}, k_adjust[i],
                                    OnCustom, (void*)(intptr_t)i, adjust_font, MOS_ALIGN_CENTER,
                                    8, 1, false);
        x += adjust_w + adjust_gap;
    }
    y += custom_h + 10;

    if (y + 30 <= s_h) {
        int32_t hint_h = ClampI32(s_h - y, 24, 32);
        s_hint_label =
            NewLabel(root, (mos_rect_t){pad, y, content_w, hint_h},
                     Tr("Tap the clock to refresh", "点击时钟刷新"),
                     ClampI32(hint_h * 45 / 100, 12, 16), MOS_ALIGN_CENTER, 0, 0, false);
    }
}

static void BuildLandscape(void* root) {
    int32_t pad = ClampI32(s_w / 32, 18, 32);
    int32_t column_gap = 28;
    int32_t inner_w = s_w - 2 * pad - column_gap;
    int32_t left_w = inner_w * 62 / 100;
    int32_t right_w = inner_w - left_w;
    int32_t x_left = pad;
    int32_t x_right = pad + left_w + column_gap;

    int32_t header_y = pad;
    int32_t header_h = ClampI32(s_h * 10 / 100, 42, 56);
    int32_t title_w = left_w * 26 / 100;
    int32_t mode_gap = 8;
    int32_t mode_w = (left_w - title_w - mode_gap * 2) / 2;
    if (mode_w < 40) {
        mode_w = 40;
    }
    s_mode_font = ClampI32(header_h * 40 / 100, 15, 22);
    s_title = NewLabel(root, (mos_rect_t){x_left, header_y, title_w, header_h},
                       Tr("Timer", "计时器"), ClampI32(header_h * 48 / 100, 18, 26),
                       MOS_ALIGN_LEFT, 0, 0, false);
    s_mode_btn[0] =
        NewButton(root,
                  (mos_rect_t){x_left + title_w + mode_gap, header_y, mode_w, header_h},
                  Tr("Stopwatch", "秒表"), OnMode, (void*)(intptr_t)MODE_STOPWATCH, s_mode_font,
                  MOS_ALIGN_CENTER, 8, 1, false);
    s_mode_btn[1] = NewButton(
        root,
        (mos_rect_t){x_left + title_w + mode_gap * 2 + mode_w, header_y, mode_w, header_h},
        Tr("Countdown", "倒计时"), OnMode, (void*)(intptr_t)MODE_COUNTDOWN, s_mode_font,
        MOS_ALIGN_CENTER, 8, 1, false);

    int32_t clock_y = header_y + header_h + 10;
    int32_t clock_h = ClampI32(s_h * 37 / 100, 140, 200);
    s_clock_font_base = ClampI32(clock_h * 60 / 100, 64, 120);
    s_clock_font_size = s_clock_font_base;
    s_time_btn = NewButton(root, (mos_rect_t){x_left, clock_y, left_w, clock_h}, "00:00",
                           OnTimeTap, NULL, s_clock_font_base, MOS_ALIGN_CENTER, 0, 0, false);

    int32_t state_y = clock_y + clock_h + 8;
    int32_t state_h = 34;
    s_state = NewLabel(root, (mos_rect_t){x_left, state_y, left_w, state_h}, Tr("Ready", "就绪"),
                       ClampI32(state_h * 58 / 100, 17, 22), MOS_ALIGN_CENTER, 0, 0, false);

    int32_t rail_y = state_y + state_h + 14;
    int32_t rail_h = ClampI32(s_h * 15 / 100, 56, 84);
    CreateProgressSurface(root, (mos_rect_t){x_left, rail_y, left_w, rail_h},
                          ClampI32(rail_h * 26 / 100, 16, 22));

    int32_t hint_y = rail_y + rail_h + 10;
    if (hint_y + 26 <= s_h) {
        int32_t hint_h = ClampI32(s_h - hint_y - 12, 22, 30);
        s_hint_label =
            NewLabel(root, (mos_rect_t){x_left, hint_y, left_w, hint_h},
                     Tr("Tap the clock to refresh", "点击时钟刷新"),
                     ClampI32(hint_h * 46 / 100, 12, 15), MOS_ALIGN_CENTER, 0, 0, false);
    }

    int32_t y = pad;
    int32_t start_h = ClampI32(s_h * 22 / 100, 72, 110);
    s_start_btn =
        NewButton(root, (mos_rect_t){x_right, y, right_w, start_h}, Tr("Start", "开始"), OnStart,
                  NULL, ClampI32(start_h * 30 / 100, 22, 34), MOS_ALIGN_CENTER, 12, 2, true);
    y += start_h + 10;

    int32_t reset_h = ClampI32(s_h * 15 / 100, 52, 76);
    s_reset_btn =
        NewButton(root, (mos_rect_t){x_right, y, right_w, reset_h}, Tr("Reset", "重置"), OnReset,
                  NULL, ClampI32(reset_h * 34 / 100, 20, 26), MOS_ALIGN_CENTER, 10, 2, false);
    y += reset_h + 18;

    int32_t preset_h = ClampI32(s_h * 19 / 100, 72, 96);
    int32_t preset_gap = 6;
    int32_t preset_w = (right_w - preset_gap * (PRESET_COUNT - 1)) / PRESET_COUNT;
    if (preset_w < 24) {
        preset_w = 24;
    }
    s_preset_font = ClampI32(preset_h * 22 / 100, 15, 20);
    for (int32_t i = 0; i < PRESET_COUNT; ++i) {
        s_presets[i] = NewButton(root,
                                 (mos_rect_t){x_right + i * (preset_w + preset_gap), y, preset_w,
                                              preset_h},
                                 PresetLabel(i), OnPreset, (void*)(intptr_t)i, s_preset_font,
                                 MOS_ALIGN_CENTER, 8, 2, false);
    }
    y += preset_h + 12;

    int32_t custom_h = ClampI32(s_h * 10 / 100, 40, 52);
    s_custom_label = NewLabel(root, (mos_rect_t){x_right, y, right_w, custom_h},
                              Tr("Custom 05:00", "自定义 05:00"),
                              ClampI32(custom_h * 40 / 100, 15, 20), MOS_ALIGN_LEFT, 0, 0, false);
    y += custom_h + 8;

    int32_t adjust_h = ClampI32(s_h * 14 / 100, 56, 72);
    int32_t adjust_gap = 6;
    int32_t adjust_w = (right_w - adjust_gap * 3) / 4;
    if (adjust_w < 28) {
        adjust_w = 28;
    }
    static const char* k_adjust[4] = {"-1m", "+1m", "-10s", "+10s"};
    int32_t adjust_font = ClampI32(adjust_h * 24 / 100, 14, 18);
    int32_t x = x_right;
    for (int32_t i = 0; i < 4; ++i) {
        s_custom_btn[i] = NewButton(root, (mos_rect_t){x, y, adjust_w, adjust_h}, k_adjust[i],
                                    OnCustom, (void*)(intptr_t)i, adjust_font, MOS_ALIGN_CENTER,
                                    8, 1, false);
        x += adjust_w + adjust_gap;
    }
}

static void BuildUi(void) {
    void* host = api->host_context;
    void* root = api->root(host);
    s_mode_font = 0;
    s_preset_font = 0;
    s_selected_preset = -1;
    if (s_w > s_h) {
        BuildLandscape(root);
    } else {
        BuildPortrait(root);
    }

    s_total = 5 * 60;
    s_accum = 0;
    s_countdown = false;
    s_running = false;
    s_done = false;
    ApplyModeStyles();
}

/* ------------------------------------------------------------------ app */

static bool AbiUsable(void) {
    if (api == NULL) {
        return false;
    }
    if (api->abi_version != MOS_ABI_VERSION || api->width <= 0 || api->height <= 0) {
        return false;
    }
    if (!MOS_HAS_FIELD(api, set_visible) || !MOS_HAS_FIELD(api, notify) ||
        !MOS_HAS_FIELD(api, time_epoch)) {
        return false;
    }
    if ((api->caps & MOS_CAP_UI) == 0) {
        return false;
    }
    if (api->root == NULL || api->label == NULL || api->button == NULL || api->set_text == NULL ||
        api->set_style == NULL || api->set_visible == NULL || api->time_epoch == NULL) {
        return false;
    }
    return true;
}

int mos_app_main(int argc, char** argv) {
    if (argc != 1 || argv == NULL || argv[0] == NULL) {
        return 1;
    }
    api = (const struct mos_api*)argv[0];
    if (!AbiUsable()) {
        return 2;
    }
    s_w = api->width;
    s_h = api->height;
    s_spawns = 0;
    s_tick_gen = 0;
    s_ticker_gen = 0;
    s_exited_gen = -1;
    s_tick_stop = true;
    s_ticker_running = false;
    s_ticker = NULL;
    s_lock = (api->mutex_create != NULL) ? api->mutex_create(api->host_context) : NULL;
    s_canvas = NULL;
    s_progress_label = NULL;
    s_hint_label = NULL;
    s_clock_font_base = 0;
    s_clock_font_size = 0;
    s_rail_w = 0;
    s_rail_h = 0;
    s_progress_key = -1;
    s_selected_preset = -1;
    s_time_cache[0] = '\0';
    s_state_cache[0] = '\0';
    s_progress_cache[0] = '\0';
    BuildUi();
    UpdateAll();
    return 0;
}

void mos_app_pause(void* host) {
    (void)host;
    /* The runtime unloads the ELF after pause; the ticker must stop. Timing is
     * wall-clock based, so it resumes exactly where it should. */
    s_tick_stop = true;
    s_ticker_running = false;
}

void mos_app_resume(void* host) {
    (void)host;
    Lock();
    bool finished = FinishIfDueLocked();
    bool running = s_running;
    Unlock();
    if (running && !s_ticker_running) {
        StartTicker();
    }
    if (finished) {
        FireDone();
    } else {
        UpdateAll();
    }
}
