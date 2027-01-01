/*
 * Scripted host test for the timer.
 *
 * Build: gcc -I mos/sdk/include -I apps/timer apps/timer/tests/test_timer.c \
 *             apps/timer/timer_core.c -o test_timer
 */
#include "../../../mos/sdk/host/mock_host.h"

#include "../app.c"
#include "timer_core.h"

static const char* Clock(void) {
    return s_time_btn != NULL ? ((MockWidget*)s_time_btn)->text : "<no clock>";
}

static bool ClockIs(const char* expected) {
    bool ok = strcmp(Clock(), expected) == 0;
    if (!ok) {
        printf("    expected clock \"%s\", got \"%s\"\n", expected, Clock());
    }
    return ok;
}

static const char* State(void) {
    return s_state != NULL ? ((MockWidget*)s_state)->text : "";
}

static void Refresh(void) {
    MockTapWidget((MockWidget*)s_time_btn);
}

static void CoreChecks(void) {
    char text[24];

    timer_format(0, text, sizeof(text));
    MockCheck(strcmp(text, "00:00") == 0, "format 0");
    timer_format(59, text, sizeof(text));
    MockCheck(strcmp(text, "00:59") == 0, "format 59");
    timer_format(60, text, sizeof(text));
    MockCheck(strcmp(text, "01:00") == 0, "format 60");
    timer_format(3600, text, sizeof(text));
    MockCheck(strcmp(text, "1:00:00") == 0, "format 3600");
    timer_format(3661, text, sizeof(text));
    MockCheck(strcmp(text, "1:01:01") == 0, "format 3661");
    timer_format(-5, text, sizeof(text));
    MockCheck(strcmp(text, "00:00") == 0, "format negative clamps");
    MockCheck(timer_countdown_remaining(60, 61) == 0, "remaining clamps at zero");
    MockCheck(timer_countdown_remaining(60, 15) == 45, "remaining subtracts elapsed");
    MockCheck(timer_clamp(5, 10, 100) == 10, "clamp low");

    MockCheck(timer_progress_blocks(30, true, 30, 60) == 15, "countdown rail half");
    MockCheck(timer_progress_blocks(30, true, 0, 60) == 0, "countdown rail empty");
    MockCheck(timer_progress_blocks(30, true, 60, 60) == 30, "countdown rail full");
    MockCheck(timer_progress_blocks(30, true, 10, 0) == 0, "countdown rail zero total");
    MockCheck(timer_progress_blocks(0, true, 30, 60) == 0, "rail zero blocks");
    MockCheck(timer_progress_blocks(30, false, 0, 0) == 0, "stopwatch rail start");
    MockCheck(timer_progress_blocks(30, false, 1, 0) == 1, "stopwatch rail first second");
    MockCheck(timer_progress_blocks(30, false, 30, 0) == 15, "stopwatch rail half minute");
    MockCheck(timer_progress_blocks(30, false, 59, 0) == 30, "stopwatch rail near minute end");
    MockCheck(timer_progress_blocks(30, false, 61, 0) == 1, "stopwatch rail sweeps each minute");
}

static void* MockCanvasAllocFail(void* host, void* parent, mos_rect_t rect, mos_event_cb cb,
                                 void* ctx) {
    (void)host;
    (void)parent;
    (void)rect;
    (void)cb;
    (void)ctx;
    return NULL;
}

static void RunAt(int32_t width, int32_t height) {
    printf("== timer at %dx%d\n", width, height);
    MockInit(width, height, 0, "en-US");
    MockSetEpoch(1000000);
    char* argv[1] = {MockArgv0()};
    int rc = mos_app_main(1, argv);
    MockCheck(rc == 0, "mos_app_main returns 0");
    MockCheck(strcmp(Clock(), "00:00") == 0, "starts at 00:00");
    MockCheck(strcmp(State(), "Ready") == 0, "starts ready");
    MockCheckBounds(width, height, "every widget fits the screen");
    MockCheck(s_canvas != NULL, "segmented progress canvas created");
    MockCheck(s_progress_label == NULL, "no text fallback while canvas works");
    MockCheck(((MockWidget*)s_time_btn)->font_size >= 100, "oversized clock font");
    int32_t commits = g_mock_canvas_commits;
    MockCheck(commits >= 1, "initial progress rail committed");
    Refresh();
    MockCheck(g_mock_canvas_commits == commits, "same-second refresh does not redraw rail");

    /* Stopwatch: run 5 s, pause, wait, resume. */
    MockTap("Start");
    MockCheck(!s_ticker_running, "no-task fallback reports no ticker");
    MockCheck(strcmp(State(), "Running - tap the time to refresh") == 0,
              "no-task fallback text");
    MockAdvanceSeconds(5);
    Refresh();
    MockCheck(g_mock_canvas_commits == commits + 1, "second change commits one rail update");
    MockCheck(ClockIs("00:05"), "stopwatch counts while running");
    MockTap("Pause");
    MockAdvanceSeconds(10);
    Refresh();
    MockCheck(ClockIs("00:05"), "pause stops the clock");
    MockCheck(strcmp(State(), "Paused") == 0 || strcmp(State(), "Ready") == 0,
              "paused state shown");
    MockTap("Start");
    MockAdvanceSeconds(2);
    Refresh();
    MockCheck(ClockIs("00:07"), "resume continues from the paused value");
    MockTap("Reset");
    MockCheck(ClockIs("00:00"), "reset clears the stopwatch");

    /* Countdown preset. */
    MockTap("Countdown");
    MockCheck(MockButton("1m") != NULL, "presets visible in countdown mode");
    MockTap("1m");
    MockCheck(ClockIs("01:00"), "preset 1m shows 01:00");
    MockCheck(strcmp(State(), "Ready - start when you are") == 0, "countdown ready text");
    MockTap("Start");
    MockAdvanceSeconds(30);
    Refresh();
    MockCheck(ClockIs("00:30"), "countdown counts down");
    MockAdvanceSeconds(30);
    Refresh();
    MockCheck(ClockIs("00:00"), "countdown reaches 00:00");
    MockCheck(strcmp(State(), "Time's up") == 0, "done state shown");
    MockCheck(g_mock_notify_count == 1, "one notification fired");
    MockCheck(g_mock_vibrate_count == 1, "vibration fired");
    MockCheck(strcmp(g_mock_last_notify, "Timer / Time's up") == 0, "notification text");
    Refresh();
    MockCheck(g_mock_notify_count == 1, "notification is not repeated");

    /* Stopwatch mode hides the countdown rows. */
    MockTap("Stopwatch");
    MockCheck(MockButton("1m") == NULL, "presets hidden in stopwatch mode");
    MockCheck(!((MockWidget*)s_presets[0])->visible, "preset widget hidden");

    /* Custom countdown from the 5:00 preset. */
    MockTap("Countdown");
    MockTap("5m");
    MockCheck(ClockIs("05:00"), "5m preset shows 05:00");
    MockCheck(MockButton("+1m") != NULL, "custom adjust visible");
    MockTap("+1m");
    MockCheck(ClockIs("06:00"), "+1m raises the custom total");
    MockTap("-10s");
    MockCheck(ClockIs("05:50"), "-10s lowers the custom total");
    MockCheck(strcmp(((MockWidget*)s_custom_label)->text, "Custom 05:50") == 0,
              "custom label tracks the total");

    /* Tasks available: the ticker is reported as running (mock task id). */
    MockSetTasks(true);
    MockTap("Start");
    MockCheck(s_ticker_running, "ticker starts when the host supports tasks");
    mos_app_pause(NULL);
    MockCheck(s_tick_stop, "pause stops the ticker for unload");
    mos_app_resume(NULL);
    MockCheck(s_ticker_running, "resume restarts the ticker");
    MockTap("Reset");
    mos_app_pause(NULL);

    /* Focused 1m flow: start, pause, resume, reset, once-only completion. */
    MockSetTasks(false);
    MockTap("1m");
    MockCheck(ClockIs("01:00"), "1m preset reloads after reset");
    MockTap("Start");
    MockAdvanceSeconds(10);
    Refresh();
    MockCheck(ClockIs("00:50"), "1m countdown starts");
    MockTap("Pause");
    MockAdvanceSeconds(5);
    Refresh();
    MockCheck(ClockIs("00:50"), "countdown pause holds remaining time");
    MockTap("Start");
    MockAdvanceSeconds(5);
    Refresh();
    MockCheck(ClockIs("00:45"), "countdown resume continues remaining time");
    MockTap("Reset");
    MockCheck(ClockIs("01:00"), "reset returns countdown to full preset");
    int32_t notify_before = g_mock_notify_count;
    int32_t vibrate_before = g_mock_vibrate_count;
    MockTap("Start");
    MockAdvanceSeconds(60);
    Refresh();
    MockCheck(ClockIs("00:00"), "countdown completes at host-controlled epoch");
    MockCheck(strcmp(State(), "Time's up") == 0, "completion state shown");
    MockCheck(g_mock_notify_count == notify_before + 1, "completion notifies once");
    MockCheck(g_mock_vibrate_count == vibrate_before + 1, "completion vibrates once");
    Refresh();
    mos_app_resume(NULL);
    MockCheck(g_mock_notify_count == notify_before + 1, "completion is not repeated");
    MockCheck(g_mock_vibrate_count == vibrate_before + 1, "vibration is not repeated");
    MockTap("Reset");
    MockCheck(ClockIs("01:00"), "reset after completion restores preset");
}

static void RunFallbackChecks(void) {
    printf("== timer canvas fallback and lifecycle\n");
    char* argv[1];
    int rc;

    /* Canvas capability absent: readable text rail fallback. */
    MockInit(684, 1216,
             MOS_CAP_UI | MOS_CAP_FONTS | MOS_CAP_TOUCH | MOS_CAP_NOTIFY | MOS_CAP_POWER,
             "en-US");
    MockSetEpoch(1000000);
    argv[0] = MockArgv0();
    rc = mos_app_main(1, argv);
    MockCheck(rc == 0, "no-canvas main returns 0");
    MockCheck(s_canvas == NULL, "no canvas created without capability");
    MockCheck(s_progress_label != NULL, "readable fallback label created");
    char initial_rail[256] = "";
    if (s_progress_label != NULL) {
        snprintf(initial_rail, sizeof(initial_rail), "%s", ((MockWidget*)s_progress_label)->text);
        MockCheck(initial_rail[0] == '[' && strchr(initial_rail, '%') != NULL,
                  "fallback label shows text rail");
    }
    MockCheckBounds(684, 1216, "no-canvas widgets fit");
    MockTap("Start");
    MockCheck(!s_ticker_running, "no-task fallback without canvas");
    MockAdvanceSeconds(30);
    Refresh();
    MockCheck(ClockIs("00:30"), "clock refresh works without canvas or task");
    if (s_progress_label != NULL) {
        const char* now_text = ((MockWidget*)s_progress_label)->text;
        MockCheck(strcmp(now_text, initial_rail) != 0 && strchr(now_text, '#') != NULL,
                  "fallback text rail updates with progress");
    }
    MockTap("Reset");

    /* Canvas allocation failure: fallback remains usable at landscape size. */
    MockInit(800, 480, 0, "en-US");
    MockSetEpoch(1000000);
    MockApi()->canvas = MockCanvasAllocFail;
    argv[0] = MockArgv0();
    rc = mos_app_main(1, argv);
    MockCheck(rc == 0, "canvas allocation failure still launches");
    MockCheck(s_canvas == NULL && s_progress_label != NULL, "allocation failure uses fallback");
    MockCheckBounds(800, 480, "allocation-failure widgets fit");
    MockTap("Countdown");
    MockTap("1m");
    MockCheck(ClockIs("01:00"), "fallback controls work");

    /* Missing canvas callbacks: no call through NULL, fallback used. */
    MockInit(684, 1216, 0, "en-US");
    MockSetEpoch(1000000);
    MockApi()->canvas_commit = NULL;
    argv[0] = MockArgv0();
    rc = mos_app_main(1, argv);
    MockCheck(rc == 0, "missing canvas callback still launches");
    MockCheck(s_canvas == NULL && s_progress_label != NULL,
              "missing canvas callback uses fallback");
    MockCheckBounds(684, 1216, "missing-callback widgets fit");
    MockTap("Start");
    MockAdvanceSeconds(5);
    Refresh();
    MockCheck(ClockIs("00:05"), "missing canvas callback does not break timing");

    /* Task lifecycle: pause stops ticker, resume restarts, due fires once. */
    MockInit(684, 1216, 0, "en-US");
    MockSetEpoch(1000000);
    MockSetTasks(true);
    argv[0] = MockArgv0();
    rc = mos_app_main(1, argv);
    MockCheck(rc == 0, "task lifecycle main returns 0");
    MockTap("Countdown");
    MockTap("1m");
    MockTap("Start");
    MockCheck(s_ticker_running, "countdown ticker starts");
    MockAdvanceSeconds(10);
    Refresh();
    MockCheck(ClockIs("00:50"), "countdown elapsed before pause");
    mos_app_pause(NULL);
    MockCheck(s_tick_stop && !s_ticker_running, "pause stops ticker for unload");
    MockAdvanceSeconds(5);
    mos_app_resume(NULL);
    MockCheck(s_ticker_running, "resume restarts ticker");
    MockCheck(ClockIs("00:45"), "resume catches up wall-clock time");
    mos_app_pause(NULL);
    MockAdvanceSeconds(50);
    int32_t notify_before = g_mock_notify_count;
    int32_t vibrate_before = g_mock_vibrate_count;
    mos_app_resume(NULL);
    MockCheck(ClockIs("00:00"), "due countdown completes on resume");
    MockCheck(strcmp(State(), "Time's up") == 0, "done state after resume");
    MockCheck(g_mock_notify_count == notify_before + 1, "resume completion notified once");
    MockCheck(g_mock_vibrate_count == vibrate_before + 1, "resume completion vibrated once");
    mos_app_resume(NULL);
    MockCheck(g_mock_notify_count == notify_before + 1, "second resume does not repeat notify");
    MockCheck(g_mock_vibrate_count == vibrate_before + 1, "second resume does not repeat vibrate");
    MockTap("Reset");
    MockCheck(ClockIs("01:00"), "reset after resume completion");

    /* Invalid ABI / arguments fail cleanly. */
    MockInit(684, 1216, 0, "en-US");
    MockApi()->abi_version = 1;
    argv[0] = MockArgv0();
    rc = mos_app_main(1, argv);
    MockCheck(rc == 2, "wrong ABI rejected");
    MockCheck(mos_app_main(0, NULL) == 1, "bad argc rejected");
}

int main(void) {
    printf("timer host test\n");
    CoreChecks();
    RunAt(684, 1216);
    RunAt(800, 480);
    RunFallbackChecks();
    printf("\n%s (%d failures)\n", MockFailures() == 0 ? "PASS" : "FAIL", MockFailures());
    return MockFailures() == 0 ? 0 : 1;
}
