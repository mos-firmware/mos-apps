/* Host UI tests for Calendar using the shared mock host harness.
 * Includes app.c textually so tests can inspect app state and geometry.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "mock_host.h"
#include "../app.c"

static int g_checks;
static char g_rec[96][96];
static int g_rec_count;

static void Check(bool ok, const char* what) {
    ++g_checks;
    MockCheck(ok, what);
}

static void RecordClear(void) {
    g_rec_count = 0;
}

static void RecCanvasText(void* host, void* canvas, const void* font, int32_t x, int32_t y,
                          const char* text, uint8_t level) {
    (void)host;
    (void)canvas;
    (void)font;
    (void)x;
    (void)y;
    (void)level;
    if (g_rec_count < 96 && text != NULL) {
        snprintf(g_rec[g_rec_count], sizeof(g_rec[0]), "%s", text);
        ++g_rec_count;
    }
}

static bool RecordHas(const char* needle) {
    for (int32_t i = 0; i < g_rec_count; ++i) {
        if (strstr(g_rec[i], needle) != NULL) {
            return true;
        }
    }
    return false;
}

static void RecorderInstall(void) {
    g_mock_api.canvas_text = RecCanvasText;
    RecordClear();
}

static int Launch(void) {
    char* argv[1] = {MockArgv0()};
    return mos_app_main(1, argv);
}

static void ResetWidgetsForRelaunch(void) {
    memset(g_mock_widgets, 0, sizeof(g_mock_widgets));
    g_mock_widget_count = 0;
    g_mock_canvas_commits = 0;
    g_mock_refreshes = 0;
    RecordClear();
}

static bool DateIs(cal_date_t d, int32_t y, int32_t m, int32_t day) {
    return d.year == y && d.month == m && d.day == day;
}

static int64_t EpochFor(int32_t y, int32_t m, int32_t d) {
    return cal_days_from_civil(y, m, d) * 86400;
}

static void TouchCell(int32_t row, int32_t col, mos_touch_phase_t phase) {
    MockWidget* canvas = MockFindVisible("canvas", NULL);
    cal_grid_t grid = BuildGrid(g_canvas_w, g_canvas_h, g_view_year, g_view_month);
    int32_t x = grid.x + col * grid.cell_w + grid.cell_w / 2;
    int32_t y = grid.y + row * grid.cell_h + grid.cell_h / 2;
    MockTouch(canvas, x, y, phase);
}

static void TouchDay(int32_t year, int32_t month, int32_t day, mos_touch_phase_t phase) {
    int32_t cell = -1;
    if (!cal_day_to_cell(year, month, day, &cell)) {
        return;
    }
    TouchCell(cell / CAL_GRID_COLS, cell % CAL_GRID_COLS, phase);
}

static MockWidget* FindLabelContaining(const char* needle) {
    for (int32_t i = 0; i < g_mock_widget_count; ++i) {
        MockWidget* w = &g_mock_widgets[i];
        if (w->visible && strcmp(w->kind, "label") == 0 && strstr(w->text, needle) != NULL) {
            return w;
        }
    }
    return NULL;
}

static void* FailCanvas(void* host, void* parent, mos_rect_t rect, mos_event_cb cb, void* ctx) {
    (void)host;
    (void)parent;
    (void)rect;
    (void)cb;
    (void)ctx;
    return NULL;
}

static void* NullRoot(void* host) {
    (void)host;
    return NULL;
}

static void TestPortraitMainFlow(void) {
    printf("portrait main flow: grid, selection, navigation, Today\n");
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL); /* 2026-12-16 00:00 UTC */
    RecorderInstall();
    int rc = Launch();
    Check(rc == 0, "launch returns 0");
    Check(!g_fallback, "canvas mode active");
    Check(g_clock_ok && DateIs(g_today, 2026, 12, 16), "UTC clock parsed to 2026-12-16");
    Check(DateIs(g_selected, 2026, 12, 16), "default selection is today");
    Check(g_view_year == 2026 && g_view_month == 12, "default view is December 2026");
    Check(MockFindVisible("canvas", NULL) != NULL, "canvas widget created");
    Check(MockButton("Prev") != NULL && MockButton("Today") != NULL && MockButton("Next") != NULL,
          "Prev/Today/Next native buttons present");
    Check(g_mock_canvas_commits == 1, "initial draw commits once");
    ++g_checks;
    MockCheckBounds(684, 1172, "all widgets inside 684x1172");
    Check(RecordHas("December") && RecordHas("2026"), "canvas draws month and year heading");
    Check(RecordHas("Wednesday, 16 December 2026"), "canvas draws selected date detail");
    Check(RecordHas("UTC - Today"), "canvas labels UTC and Today");
    Check(RecordHas("MON") && RecordHas("SUN"), "canvas draws Monday-first weekday header");

    RecordClear();
    int32_t commits = g_mock_canvas_commits;
    TouchDay(2026, 12, 10, MOS_TOUCH_UP);
    Check(DateIs(g_selected, 2026, 12, 10), "touch UP selects Dec 10");
    Check(g_mock_canvas_commits == commits + 1, "selection redraw commits once");
    Check(RecordHas("Thursday, 10 December 2026") && RecordHas("UTC - Selected day"),
          "redraw shows new selected-day detail and UTC status");

    commits = g_mock_canvas_commits;
    TouchDay(2026, 12, 11, MOS_TOUCH_DOWN);
    TouchDay(2026, 12, 11, MOS_TOUCH_MOVE);
    Check(DateIs(g_selected, 2026, 12, 10) && g_mock_canvas_commits == commits,
          "DOWN/MOVE do not select and do not redraw");

    TouchCell(0, 0, MOS_TOUCH_UP); /* Dec 2026 starts on Tuesday: cell 0 blank */
    TouchCell(4, 4, MOS_TOUCH_UP); /* trailing blank cell 32 */
    Check(DateIs(g_selected, 2026, 12, 10) && g_mock_canvas_commits == commits,
          "blank grid cells never select and do not redraw");
    MockWidget* canvas = MockFindVisible("canvas", NULL);
    MockTouch(canvas, 4, 4, MOS_TOUCH_UP);
    MockTouch(canvas, 680, 1070, MOS_TOUCH_UP);
    Check(DateIs(g_selected, 2026, 12, 10) && g_mock_canvas_commits == commits,
          "taps outside grid ignored");

    RecordClear();
    Check(MockTap("Next"), "tap Next");
    Check(g_view_year == 2027 && g_view_month == 1, "Next crosses year to January 2027");
    Check(DateIs(g_selected, 2026, 12, 10), "month navigation keeps selected date");
    Check(g_mock_canvas_commits == commits + 1, "Next redraw commits once");
    Check(RecordHas("January") && RecordHas("2027"), "heading updates to January 2027");
    Check(MockTap("Prev") && g_view_year == 2026 && g_view_month == 12, "Prev returns to Dec 2026");
    for (int32_t i = 0; i < 12; ++i) {
        MockTap("Next");
    }
    Check(g_view_year == 2027 && g_view_month == 12, "twelve Next taps from Dec 2026 reach Dec 2027");
    for (int32_t i = 0; i < 12; ++i) {
        MockTap("Next");
    }
    Check(g_view_year == 2028 && g_view_month == 12, "twelve more Next taps reach Dec 2028");

    RecordClear();
    commits = g_mock_canvas_commits;
    Check(MockTap("Today"), "tap Today");
    Check(DateIs(g_selected, 2026, 12, 16) && g_view_year == 2026 && g_view_month == 12,
          "Today restores today date and month");
    Check(g_mock_canvas_commits == commits + 1, "Today redraw commits once");
    Check(RecordHas("UTC - Today"), "Today status drawn");
    commits = g_mock_canvas_commits;
    MockTap("Today");
    Check(g_mock_canvas_commits == commits, "Today when already shown is a no-op");
}

static void TestLandscape(void) {
    printf("landscape 800x480 layout and touch\n");
    MockInit(800, 480, 0, NULL);
    MockSetEpoch(1797379200LL);
    RecorderInstall();
    int rc = Launch();
    Check(rc == 0 && !g_fallback, "landscape launches in canvas mode");
    MockWidget* canvas = MockFindVisible("canvas", NULL);
    Check(canvas != NULL, "landscape canvas present");
    Check(g_canvas_rect.w > 400 && g_canvas_rect.h == 480, "landscape reserves right control column");
    Check(canvas != NULL && canvas->rect.w == g_canvas_rect.w && canvas->rect.h == 480,
          "canvas fills left content area");
    MockWidget* prev = MockButton("Prev");
    Check(prev != NULL && prev->rect.x >= g_canvas_rect.w, "controls sit right of canvas");
    ++g_checks;
    MockCheckBounds(800, 480, "all landscape widgets inside 800x480");
    Check(RecordHas("December") && RecordHas("2026"), "landscape heading drawn");
    TouchDay(2026, 12, 5, MOS_TOUCH_UP);
    Check(DateIs(g_selected, 2026, 12, 5), "landscape grid touch selects Dec 5");
    Check(MockTap("Next") && g_view_year == 2027 && g_view_month == 1, "landscape Next works");
    Check(MockTap("Today") && DateIs(g_selected, 2026, 12, 16), "landscape Today works");

    MockInit(800, 480, 0, NULL);
    MockSetEpoch(1797379200LL);
    g_mock_api.caps &= ~MOS_CAP_CANVAS;
    rc = Launch();
    Check(rc == 0 && g_fallback, "landscape fallback without canvas");
    ++g_checks;
    MockCheckBounds(800, 480, "landscape fallback widgets inside 800x480");
}

static void TestFallback(void) {
    printf("fallback: absent canvas, allocation failure, absent list\n");
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    g_mock_api.caps &= ~MOS_CAP_CANVAS;
    int rc = Launch();
    Check(rc == 0 && g_fallback, "no CANVAS cap selects readable fallback");
    Check(MockFindVisible("canvas", NULL) == NULL, "no canvas widget created");
    Check(MockFindVisible("label", "December 2026") != NULL, "fallback heading label");
    Check(FindLabelContaining("Wednesday, 16 December 2026") != NULL, "fallback detail label");
    Check(FindLabelContaining("UTC - Today") != NULL, "fallback UTC status label");
    Check(MockFindVisible("list", NULL) != NULL, "fallback day list present");
    Check(g_mock_row_count == 31, "fallback list has 31 day rows for December");
    ++g_checks;
    MockCheckBounds(684, 1172, "fallback widgets inside 684x1172");

    Check(MockTap("Next"), "fallback Next");
    Check(g_view_year == 2027 && g_view_month == 1, "fallback navigates to January 2027");
    Check(MockFindVisible("label", "January 2027") != NULL, "fallback heading updates");
    Check(g_mock_row_count == 31, "fallback list rebuilt for January");

    MockWidget* list = MockFindVisible("list", NULL);
    int32_t row = 9;
    if (list != NULL && list->cb != NULL) {
        list->cb(list, MOS_EVENT_CLICK, &row, list->context);
    }
    Check(DateIs(g_selected, 2027, 1, 10), "fallback list row selects day 10");
    Check(FindLabelContaining("Sunday, 10 January 2027") != NULL, "fallback detail updates");
    int32_t bad_row = 40;
    if (list != NULL && list->cb != NULL) {
        list->cb(list, MOS_EVENT_CLICK, &bad_row, list->context);
    }
    Check(DateIs(g_selected, 2027, 1, 10), "fallback out-of-range row ignored");
    Check(MockTap("Today") && DateIs(g_selected, 2026, 12, 16), "fallback Today works");
    Check(FindLabelContaining("Wednesday, 16 December 2026") != NULL,
          "fallback detail returns to today");

    /* Allocation failure: canvas() returns NULL even though cap/pointers exist. */
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    g_mock_api.canvas = FailCanvas;
    rc = Launch();
    Check(rc == 0 && g_fallback, "canvas allocation failure falls back cleanly");
    Check(MockFindVisible("canvas", NULL) == NULL, "failed canvas not registered");
    ++g_checks;
    MockCheckBounds(684, 1172, "allocation-failure fallback bounds");

    /* Missing canvas function pointer. */
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    g_mock_api.canvas_commit = NULL;
    rc = Launch();
    Check(rc == 0 && g_fallback, "missing canvas_commit falls back");

    /* Fallback without a native list uses week-row labels. */
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    g_mock_api.caps &= ~MOS_CAP_CANVAS;
    g_mock_api.list = NULL;
    rc = Launch();
    Check(rc == 0 && g_fallback && !g_fallback_list, "fallback without list uses labels");
    Check(MockFindVisible("list", NULL) == NULL, "no list widget when list unavailable");
    Check(FindLabelContaining(" 1 ") != NULL || FindLabelContaining("  1") != NULL,
          "week-row labels drawn");
    Check(MockTap("Next") && g_view_year == 2027 && g_view_month == 1, "label fallback navigates");
    Check(MockFindVisible("label", "January 2027") != NULL, "label fallback heading updates");
    ++g_checks;
    MockCheckBounds(684, 1172, "label-fallback widgets inside bounds");
}

static void TestClockFailures(void) {
    printf("missing, invalid and boundary clocks\n");
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    RecorderInstall();
    g_mock_api.time_epoch = NULL;
    int rc = Launch();
    Check(rc == 0 && !g_clock_ok, "missing time_epoch uses default date");
    Check(DateIs(g_selected, 2000, 1, 1) && g_view_year == 2000 && g_view_month == 1,
          "default date is 2000-01-01");
    Check(RecordHas("Saturday, 1 January 2000") && RecordHas("UTC - Clock unavailable"),
          "default date labeled UTC with clock-unavailable status");
    Check(MockTap("Next") && g_view_year == 2000 && g_view_month == 2, "default month still navigates");

    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(-1);
    rc = Launch();
    Check(rc == 0 && !g_clock_ok && DateIs(g_selected, 2000, 1, 1),
          "negative timestamp falls back to default");
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(9999999999999LL);
    rc = Launch();
    Check(rc == 0 && !g_clock_ok && DateIs(g_selected, 2000, 1, 1),
          "large out-of-range timestamp falls back to default");

    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(0);
    RecorderInstall();
    rc = Launch();
    Check(rc == 0 && g_clock_ok && DateIs(g_selected, 1970, 1, 1),
          "epoch 0 is valid 1970-01-01");
    int32_t commits = g_mock_canvas_commits;
    MockTap("Prev");
    Check(g_view_year == 1970 && g_view_month == 1 && g_mock_canvas_commits == commits,
          "lower boundary Prev is clamped with no redraw");
    Check(MockTap("Next") && g_view_year == 1970 && g_view_month == 2, "Next from lower boundary");

    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(EpochFor(2099, 12, 31) + 3600);
    RecorderInstall();
    rc = Launch();
    Check(rc == 0 && g_clock_ok && DateIs(g_selected, 2099, 12, 31),
          "upper boundary clock 2099-12-31");
    commits = g_mock_canvas_commits;
    MockTap("Next");
    Check(g_view_year == 2099 && g_view_month == 12 && g_mock_canvas_commits == commits,
          "upper boundary Next is clamped with no redraw");
    Check(MockTap("Prev") && g_view_year == 2099 && g_view_month == 11, "Prev from upper boundary");
    Check(MockTap("Today") && g_view_year == 2099 && g_view_month == 12, "Today at upper boundary");
}

static void TestPersistence(void) {
    printf("settings persistence, relaunch and invalid values\n");
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    RecorderInstall();
    int rc = Launch();
    Check(rc == 0, "first launch");
    TouchDay(2026, 12, 10, MOS_TOUCH_UP);
    MockTap("Next");
    Check(g_view_year == 2027 && g_view_month == 1, "view moved to Jan 2027");
    char value[48];
    Check(MockSettingGet(NULL, "cal.selected", value, sizeof(value)) &&
              strcmp(value, "2026-12-10") == 0,
          "selected date persisted as ISO");
    Check(MockSettingGet(NULL, "cal.view", value, sizeof(value)) && strcmp(value, "2027-01") == 0,
          "view month persisted as YYYY-MM");

    mos_app_pause(NULL);
    ResetWidgetsForRelaunch();
    MockSetEpoch(EpochFor(2027, 3, 5));
    rc = Launch();
    Check(rc == 0, "relaunch returns 0");
    Check(DateIs(g_selected, 2026, 12, 10), "selected date restored after relaunch");
    Check(g_view_year == 2027 && g_view_month == 1, "displayed month restored after relaunch");
    Check(g_clock_ok && DateIs(g_today, 2027, 3, 5), "today refreshed from clock on relaunch");
    Check(RecordHas("Thursday, 10 December 2026"), "restored selected detail drawn");
    Check(MockTap("Today") && DateIs(g_selected, 2027, 3, 5) && g_view_year == 2027 &&
              g_view_month == 3,
          "Today moves to new clock date after relaunch");
    mos_app_resume(NULL);
    Check(DateIs(g_selected, 2027, 3, 5), "resume keeps state");

    /* Invalid stored values fall back to clock/today. */
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    MockSettingSet(NULL, "cal.selected", "2026-02-31");
    MockSettingSet(NULL, "cal.view", "2026-13");
    rc = Launch();
    Check(rc == 0 && DateIs(g_selected, 2026, 12, 16) && g_view_year == 2026 &&
              g_view_month == 12,
          "invalid stored date/view ignored");

    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    MockSettingSet(NULL, "cal.selected", "2026-12-10");
    MockSettingSet(NULL, "cal.view", "garbage");
    rc = Launch();
    Check(rc == 0 && DateIs(g_selected, 2026, 12, 10) && g_view_year == 2026 &&
              g_view_month == 12,
          "valid selected date with invalid view derives view from selection");

    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    MockSettingSet(NULL, "cal.selected", "1969-12-31");
    MockSettingSet(NULL, "cal.view", "2025-05");
    rc = Launch();
    Check(rc == 0 && DateIs(g_selected, 2026, 12, 16) && g_view_year == 2025 &&
              g_view_month == 5,
          "out-of-range date ignored but valid view restored");

    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    MockSettingSet(NULL, "cal.selected", "2026-12-16x");
    MockSettingSet(NULL, "cal.view", "2026-2");
    rc = Launch();
    Check(rc == 0 && DateIs(g_selected, 2026, 12, 16) && g_view_year == 2026 &&
              g_view_month == 12,
          "malformed lengths rejected");

    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    MockSettingSet(NULL, "cal.selected", "2099-12-31");
    MockSettingSet(NULL, "cal.view", "2099-12");
    rc = Launch();
    Check(rc == 0 && DateIs(g_selected, 2099, 12, 31), "upper-range stored date accepted");

    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    MockSettingSet(NULL, "cal.selected", "1970-01-01");
    MockSettingSet(NULL, "cal.view", "1970-01");
    rc = Launch();
    Check(rc == 0 && DateIs(g_selected, 1970, 1, 1), "lower-range stored date accepted");

    /* Single-digit day/month formatting must persist as YYYY-MM-DD (not padded thrice). */
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    RecorderInstall();
    rc = Launch();
    TouchDay(2026, 12, 5, MOS_TOUCH_UP);
    Check(DateIs(g_selected, 2026, 12, 5), "single-digit day selected");
    Check(MockSettingGet(NULL, "cal.selected", value, sizeof(value)) &&
              strcmp(value, "2026-12-05") == 0,
          "single-digit day persisted as YYYY-MM-DD");
    ResetWidgetsForRelaunch();
    rc = Launch();
    Check(rc == 0 && DateIs(g_selected, 2026, 12, 5),
          "single-digit day restored after relaunch");

    /* Missing settings callbacks: run in memory, no persistence, no crash. */
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    g_mock_api.setting_get = NULL;
    g_mock_api.setting_set = NULL;
    rc = Launch();
    Check(rc == 0 && DateIs(g_selected, 2026, 12, 16), "missing settings functions still launch");
    TouchDay(2026, 12, 9, MOS_TOUCH_UP);
    Check(MockTap("Next") && g_view_year == 2027 && g_view_month == 1,
          "selection and navigation work without settings");
}

static void TestDefensiveApi(void) {
    printf("defensive API: short tables, missing optional callbacks, bad args\n");
    Check(mos_app_main(0, NULL) != 0, "null argv rejected");
    Check(mos_app_main(2, NULL) != 0, "wrong argc rejected");

    MockInit(684, 1172, 0, NULL);
    g_mock_api.abi_version = 1;
    char* argv[1] = {MockArgv0()};
    Check(mos_app_main(1, argv) != 0, "wrong abi_version rejected");

    MockInit(684, 1172, 0, NULL);
    g_mock_api.caps = MOS_CAP_CANVAS;
    Check(mos_app_main(1, argv) != 0, "missing UI cap rejected");

    MockInit(100, 100, 0, NULL);
    Check(mos_app_main(1, argv) != 0, "tiny drawable rejected");

    MockInit(684, 1172, 0, NULL);
    g_mock_api.root = NULL;
    Check(mos_app_main(1, argv) != 0, "missing root pointer rejected");

    MockInit(684, 1172, 0, NULL);
    g_mock_api.button = NULL;
    Check(mos_app_main(1, argv) != 0, "missing button pointer rejected");

    MockInit(684, 1172, 0, NULL);
    g_mock_api.root = NullRoot;
    Check(mos_app_main(1, argv) != 0, "root returning NULL rejected");

    /* Short table ending before appended 2.1 display_refresh: optional call absent. */
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    RecorderInstall();
    g_mock_api.struct_size = (uint32_t)offsetof(struct mos_api, display_refresh);
    int rc = Launch();
    Check(rc == 0 && !g_fallback, "short 2.0 table launches");
    Check(g_mock_refreshes == 0, "absent display_refresh not called");
    Check(MockTap("Next") && g_view_year == 2027 && g_view_month == 1,
          "short 2.0 table navigates");

    /* A table cut inside mandatory ABI 2.0 fields (time_epoch/settings/canvas)
     * is not a valid old host; the app rejects it cleanly instead of mutating
     * UI without set_text/clear/destroy. */
    MockInit(684, 1172, 0, NULL);
    RecorderInstall();
    g_mock_api.struct_size = (uint32_t)offsetof(struct mos_api, canvas);
    rc = Launch();
    Check(rc != 0, "table cut inside mandatory ABI 2.0 base rejected cleanly");
    Check(g_mock_widget_count == 0, "rejected short table creates no widgets");

    /* Valid old host: complete ABI 2.0 base table, no appended optional fields. */
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    RecorderInstall();
    g_mock_api.struct_size =
        (uint32_t)offsetof(struct mos_api, display_refresh);
    rc = Launch();
    Check(rc == 0 && !g_fallback && DateIs(g_selected, 2026, 12, 16),
          "complete ABI 2.0 base table without appended fields launches");
    Check(MockTap("Next") && g_view_year == 2027 && g_view_month == 1,
          "complete ABI 2.0 base table navigates without display_refresh");

    /* Missing optional styling/text callbacks should not crash. */
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    g_mock_api.caps &= ~MOS_CAP_CANVAS;
    g_mock_api.set_style = NULL;
    g_mock_api.set_text = NULL;
    rc = Launch();
    Check(rc == 0 && g_fallback, "fallback without set_style/set_text launches");
    Check(MockTap("Next") && g_view_year == 2027 && g_view_month == 1,
          "fallback navigation without set_text works");
}

static int font_loads, font_frees;
static const void* CountLoad(void* host,const char* name,int32_t size) {
    ++font_loads; return MockFontLoad(host,name,size);
}
static void CountFree(void* host,const void* font) {
    ++font_frees; MockFontFree(host,font);
}
static void TestFontOwnership(void) {
    MockInit(684,1172,0,NULL);font_loads=font_frees=0;
    g_mock_api.font_load=CountLoad;g_mock_api.font_free=CountFree;
    Check(Launch()==0 && font_loads==7,"canvas loads seven font references");
    mos_app_pause(NULL);
    Check(font_frees==7,"pause releases all font references");
    mos_app_pause(NULL);
    Check(font_frees==7,"repeated pause does not double-free");
    mos_app_resume(NULL);
    Check(font_loads==14 && g_fonts_loaded,"resume reloads fonts before redraw");
    mos_app_resume(NULL);
    Check(font_loads==14,"repeated resume does not leak font references");
    mos_app_pause(NULL);
    Check(font_frees==14,"second close releases reloaded fonts");
    MockInit(684,1172,0,NULL);g_mock_api.text_measure=NULL;
    Check(Launch()==0 && g_fallback,"missing real metrics uses native fallback");
    int32_t old_month=g_view_month;
    Check(MockTap("Next") && g_view_month!=old_month,"native fallback navigates without metrics");
    MockInit(684,1172,0,NULL);g_mock_api.caps&=~MOS_CAP_FONTS;
    Check(Launch()==0 && g_fallback,"missing font capability uses native fallback");
}

static int g_small_rects;
static void CountingRect(void* host, void* canvas, mos_rect_t rect, uint8_t level, int32_t thickness,
                         bool fill) {
    if (fill && rect.w > 0 && rect.w <= 8 && rect.h > 0 && rect.h <= 8) {
        ++g_small_rects;
    }
    MockCanvasRect(host, canvas, rect, level, thickness, fill);
}

static int32_t MalformedNotesList(void* host, const char* path, void* out, uint32_t max_bytes) {
    if (path != NULL && strcmp(path, "user/notes") == 0) {
        if (out == NULL || max_bytes < 12) {
            return MOS_ERR_INVALID;
        }
        strcpy((char*)out, "not-json");
        return (int32_t)strlen("not-json");
    }
    return MockDirList(host, path, out, max_bytes);
}

static mos_result_t g_stub_result;
static mos_result_t StubSubmit(void* host, const mos_intent_t* intent, uint32_t intent_size,
                              uint32_t* request_id_out) {
    (void)host;
    (void)intent;
    (void)intent_size;
    (void)request_id_out;
    return g_stub_result;
}

static void TestDaySheet(void) {
    printf("selected-day sheet: open/close/actions/layout\n");
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    RecorderInstall();
    int rc = Launch();
    Check(rc == 0 && !g_fallback && g_sheet_available, "sheet available on portrait host");
    Check(!g_sheet_open, "sheet closed at launch");
    Check(MockButton("Back") == NULL && MockButton("Open/Create day note") == NULL &&
              MockButton("Add voice note") == NULL,
          "sheet actions hidden at launch");
    Check(MockButton("Today") != NULL && MockButton("Prev") != NULL && MockButton("Next") != NULL,
          "month controls stay available");

    int32_t commits = g_mock_canvas_commits;
    TouchDay(2026, 12, 10, MOS_TOUCH_UP);
    Check(g_sheet_open && DateIs(g_selected, 2026, 12, 10), "day tap selects and opens sheet");
    Check(g_mock_canvas_commits == commits + 1, "opening sheet draws once");
    Check(RecordHas("2026-12-10") && RecordHas("Thursday, 10 December 2026"),
          "sheet draws ISO and weekday date");
    Check(RecordHas("Day note: no; Voice notes: 0") &&
              RecordHas("Reading/audiobook: no public history"),
          "sheet draws marker summary and reading gap");
    Check(MockButton("Back") != NULL && MockButton("Open/Create day note") != NULL &&
              MockButton("Add voice note") != NULL && MockButton("Today") != NULL,
          "sheet action buttons visible");
    ++g_checks;
    MockCheckBounds(684, 1172, "open sheet widgets inside 684x1172");

    commits = g_mock_canvas_commits;
    MockTap("Back");
    Check(!g_sheet_open && g_mock_canvas_commits == commits + 1, "Back closes sheet with one redraw");
    Check(MockButton("Back") == NULL && MockButton("Open/Create day note") == NULL,
          "sheet actions hidden after Back");
    Check(DateIs(g_selected, 2026, 12, 10), "Back keeps selected day");
    Check(RecordHas("December") && RecordHas("Thursday, 10 December 2026"),
          "month view restored with selected detail");

    TouchDay(2026, 12, 10, MOS_TOUCH_UP);
    Check(g_sheet_open, "tapping the selected day reopens its sheet");
    commits = g_mock_canvas_commits;
    TouchDay(2026, 12, 11, MOS_TOUCH_UP);
    Check(g_sheet_open && DateIs(g_selected, 2026, 12, 10) && g_mock_canvas_commits == commits,
          "grid taps are ignored while the sheet is open");

    MockTap("Today");
    Check(!g_sheet_open && DateIs(g_selected, 2026, 12, 16) && g_view_year == 2026 &&
              g_view_month == 12,
          "sheet Today returns to today and closes the sheet");

    MockInit(800, 480, 0, NULL);
    MockSetEpoch(1797379200LL);
    RecorderInstall();
    rc = Launch();
    Check(rc == 0 && !g_fallback && g_sheet_available, "sheet available in landscape");
    TouchDay(2026, 12, 16, MOS_TOUCH_UP);
    Check(g_sheet_open && RecordHas("2026-12-16") && RecordHas("Wednesday, 16 December 2026"),
          "landscape sheet opens with dates");
    ++g_checks;
    MockCheckBounds(800, 480, "landscape open sheet widgets inside 800x480");
    CalSheet sheet = MakeSheet();
    Check(sheet.valid && sheet.panel.x >= 0 && sheet.panel.y >= 0 &&
              sheet.panel.x + sheet.panel.w <= g_canvas_rect.w &&
              sheet.panel.y + sheet.panel.h <= g_canvas_rect.h,
          "landscape sheet panel stays inside canvas");
    Check(sheet.button[SB_BACK].h >= 40 && sheet.button[SB_NOTE].h >= 40,
          "landscape sheet buttons keep touch target height");
    MockTap("Back");
    Check(!g_sheet_open, "landscape Back closes sheet");
    MockTap("Next");
    Check(g_view_year == 2027 && g_view_month == 1, "month navigation still works after Back");
}

static void TestFallbackSheet(void) {
    printf("native fallback day sheet\n");
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    g_mock_api.caps &= ~MOS_CAP_CANVAS;
    MockFsAddDir("user");
    MockFsAddDir("user/notes");
    MockFsAddFile("user/notes/2026-12-16.md", "# 2026-12-16\n");
    int rc = Launch();
    Check(rc == 0 && g_fallback && g_sheet_available, "fallback with sheet labels");
    Check(MockFindVisible("list", NULL) != NULL && FindLabelContaining("Wednesday, 16 December 2026") != NULL,
          "fallback month view visible at launch");
    MockTapRow(15);
    Check(g_sheet_open && DateIs(g_selected, 2026, 12, 16), "fallback row opens the day sheet");
    Check(MockFindVisible("list", NULL) == NULL, "fallback list hidden while sheet is open");
    Check(FindLabelContaining("2026-12-16") != NULL &&
              FindLabelContaining("Wednesday, 16 December 2026") != NULL,
          "fallback sheet shows dates");
    Check(FindLabelContaining("Day note: yes; Voice notes: 0") != NULL,
          "fallback sheet shows marker summary");
    Check(FindLabelContaining("Reading/audiobook: no public history") != NULL,
          "fallback sheet shows reading gap");
    ++g_checks;
    MockCheckBounds(684, 1172, "fallback sheet widgets inside 684x1172");
    MockTap("Back");
    Check(!g_sheet_open && MockFindVisible("list", NULL) != NULL, "fallback Back restores the list");
}

static void TestMarkers(void) {
    printf("public note/voice markers: scan, summary, limits, failures\n");
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    MockFsAddDir("user");
    MockFsAddDir("user/notes");
    MockFsAddDir("user/voicenotes");
    MockFsAddFile("user/notes/2026-12-16.md", "# 2026-12-16\n");
    MockFsAddFile("user/notes/2026-12-05.md", "# 2026-12-05\n");
    MockFsAddFile("user/notes/note-20261217-090000.md", "# quick\n");
    MockFsAddFile("user/notes/.hidden.md", "# hidden\n");
    MockFsAddFile("user/notes/2026-02-30.md", "# invalid\n");
    MockFsAddFile("user/voicenotes/20261216-093012.wav", "RIFF");
    MockFsAddFile("user/voicenotes/20261216-093012.json",
                  "{\"version\":1,\"title\":\"synthetic\",\"date\":\"2026-12-14\"}");
    MockFsAddFile("user/voicenotes/20261205-101010.wav", "RIFF");
    MockFsAddFile("user/voicenotes/20261206-000000-2.wav", "RIFF");
    MockFsAddFile("user/voicenotes/20261207-000000.wav", "RIFF");
    MockFsAddFile("user/voicenotes/20261207-000000.json", "{\"version\":2,\"date\":\"2026-12-08\"}");
    MockFsAddFile("user/voicenotes/untimed-0001.wav", "RIFF");
    MockFsAddFile("user/voicenotes/20261301-000000.wav", "RIFF");
    MockFsAddFile("user/voicenotes/.20261216-000000.wav", "RIFF");
    int32_t fs_before = g_mock_fs_count;
    RecorderInstall();
    g_mock_api.canvas_rect = CountingRect;
    g_small_rects = 0;
    int rc = Launch();
    Check(rc == 0 && !g_fallback && g_markers_available && !g_markers_partial,
          "markers scanned from public folders");
    Check(g_marker_count == 5, "day note/voice markers deduplicated by effective date");
    CalMarker* m = MarkerFind(&(cal_date_t){2026, 12, 16}, false);
    Check(m != NULL && m->has_note != 0 && m->voices == 0, "Dec 16 day note only");
    m = MarkerFind(&(cal_date_t){2026, 12, 14}, false);
    Check(m != NULL && m->has_note == 0 && m->voices == 1, "sidecar date moves the voice marker");
    m = MarkerFind(&(cal_date_t){2026, 12, 5}, false);
    Check(m != NULL && m->has_note != 0 && m->voices == 1, "Dec 5 note and voice marker");
    m = MarkerFind(&(cal_date_t){2026, 12, 6}, false);
    Check(m != NULL && m->has_note == 0 && m->voices == 1, "collision-suffixed voice marker");
    m = MarkerFind(&(cal_date_t){2026, 12, 7}, false);
    Check(m != NULL && m->has_note == 0 && m->voices == 1, "unknown-version sidecar falls back to filename");
    Check(MarkerFind(&(cal_date_t){2026, 12, 8}, false) == NULL, "unknown-version sidecar date not used");
    Check(MarkerFind(&(cal_date_t){2026, 12, 17}, false) == NULL, "quick note name not a day marker");
    Check(g_mock_fs_count == fs_before, "marker scan writes nothing");
    Check(g_small_rects >= 5, "month grid draws a marker dot per marked day");

    RecordClear();
    TouchDay(2026, 12, 5, MOS_TOUCH_UP);
    Check(g_sheet_open && RecordHas("Day note: yes; Voice notes: 1"),
          "sheet summarizes that day's markers");
    MockTap("Back");
    RecordClear();
    TouchDay(2026, 12, 14, MOS_TOUCH_UP);
    Check(RecordHas("Day note: no; Voice notes: 1"), "sheet lists voice-only marker");

    mos_app_pause(NULL);
    ResetWidgetsForRelaunch();
    rc = Launch();
    Check(rc == 0 && !g_sheet_open && g_markers_available && g_marker_count == 5,
          "relaunch closes sheet and rescans markers");

    /* Empty user area is an explicit empty marker state. */
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    RecorderInstall();
    rc = Launch();
    Check(rc == 0 && g_markers_available && g_marker_count == 0, "empty user area scans as empty");
    RecordClear();
    TouchDay(2026, 12, 10, MOS_TOUCH_UP);
    Check(RecordHas("Day note: no; Voice notes: 0"), "empty marker summary");

    /* No dir_list callback and no storage are explicit unavailable states. */
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    RecorderInstall();
    g_mock_api.dir_list = NULL;
    rc = Launch();
    Check(rc == 0 && !g_markers_available, "missing dir_list marks markers unavailable");
    RecordClear();
    TouchDay(2026, 12, 10, MOS_TOUCH_UP);
    Check(RecordHas("Markers unavailable"), "sheet explains unavailable markers");

    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    MockSetStorage(false);
    RecorderInstall();
    rc = Launch();
    Check(rc == 0 && !g_markers_available, "missing storage marks markers unavailable");
    RecordClear();
    TouchDay(2026, 12, 10, MOS_TOUCH_UP);
    Check(RecordHas("Markers unavailable"), "storage failure is not shown as empty");

    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    g_mock_api.caps &= ~MOS_CAP_STORAGE;
    RecorderInstall();
    rc = Launch();
    Check(rc == 0 && !g_markers_available, "missing STORAGE cap marks markers unavailable");
    RecordClear();
    TouchDay(2026, 12, 10, MOS_TOUCH_UP);
    Check(RecordHas("Markers unavailable"), "missing STORAGE cap is not shown as empty");

    /* A malformed notes listing is partial, not an empty folder. */
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    g_mock_api.dir_list = MalformedNotesList;
    MockFsAddFile("user/voicenotes/20261216-093012.wav", "RIFF");
    RecorderInstall();
    rc = Launch();
    Check(rc == 0 && g_markers_available && g_markers_partial,
          "one malformed folder keeps other markers and marks partial");
    RecordClear();
    TouchDay(2026, 12, 16, MOS_TOUCH_UP);
    Check(RecordHas("Day note: no; Voice notes: 1 (partial)"), "partial marker summary is explicit");
}

static void TestLocalTime(void) {
    printf("P1-09 local-time snapshot and UTC fallback\n");
    MockInit(684, 1172, 0, NULL);
    MockSettingSet(NULL, "locale.tz_offset_min", "330");
    MockSetEpoch(EpochFor(2026, 12, 16) + 20 * 3600);
    RecorderInstall();
    int rc = Launch();
    Check(rc == 0 && g_local_used && g_local_offset_min == 330, "local snapshot used when available");
    Check(DateIs(g_today, 2026, 12, 17) && DateIs(g_selected, 2026, 12, 17),
          "today/selection use local date across the UTC day boundary");
    Check(RecordHas("Thursday, 17 December 2026") && RecordHas("Local - Today"),
          "nonzero local offset shows local date and Local label");
    TouchDay(2026, 12, 10, MOS_TOUCH_UP);
    MockTap("Today");
    Check(DateIs(g_selected, 2026, 12, 17), "sheet Today uses the local date");

    MockInit(684, 1172, 0, NULL);
    MockSettingSet(NULL, "locale.tz_offset_min", "-330");
    MockSetEpoch(EpochFor(2026, 12, 16) + 2 * 3600);
    RecorderInstall();
    rc = Launch();
    Check(rc == 0 && g_local_used && DateIs(g_today, 2026, 12, 15),
          "negative offset moves to the previous local day");
    Check(RecordHas("Local - Today"), "negative offset is labeled Local");

    MockInit(684, 1172, 0, NULL);
    MockSettingSet(NULL, "locale.tz_offset_min", "330");
    MockSetEpoch(EpochFor(2026, 12, 16) + 20 * 3600);
    g_mock_api.caps &= ~MOS_CAP_LOCAL_TIME;
    RecorderInstall();
    rc = Launch();
    Check(rc == 0 && !g_local_used && DateIs(g_today, 2026, 12, 16),
          "missing LOCAL_TIME cap falls back to UTC date");
    Check(RecordHas("UTC - Today") && !RecordHas("Local - Today"), "UTC fallback label");

    MockInit(684, 1172, 0, NULL);
    MockSettingSet(NULL, "locale.tz_offset_min", "330");
    MockSetEpoch(EpochFor(2026, 12, 16) + 20 * 3600);
    g_mock_api.local_time_snapshot = NULL;
    RecorderInstall();
    rc = Launch();
    Check(rc == 0 && !g_local_used && DateIs(g_today, 2026, 12, 16),
          "null local-time callback falls back to UTC date");

    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(EpochFor(2026, 12, 16) + 20 * 3600);
    g_mock_api.time_epoch = NULL;
    RecorderInstall();
    rc = Launch();
    Check(rc == 0 && !g_clock_ok && !g_local_used && DateIs(g_today, 2000, 1, 1),
          "missing time_epoch keeps the documented default");

    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(EpochFor(2026, 12, 16) + 20 * 3600);
    MockSettingSet(NULL, "locale.tz_offset_min", "0");
    RecorderInstall();
    rc = Launch();
    Check(rc == 0 && g_local_used && g_local_offset_min == 0 && RecordHas("UTC - Today"),
          "zero local offset keeps the truthful UTC label");
}

static void TestIntentPayloads(void) {
    printf("typed intents: day-note/voice-note payloads and outcomes\n");
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    RecorderInstall();
    int rc = Launch();
    Check(rc == 0, "launch for intent tests");
    TouchDay(2026, 12, 10, MOS_TOUCH_UP);
    int32_t fs_before = g_mock_fs_count;
    MockTap("Open/Create day note");
    const mos_intent_t* payload = MockIntentLastPayload();
    Check(payload != NULL && payload->action == (uint32_t)MOS_INTENT_OPEN_DAILY_NOTE,
          "day-note intent action");
    Check(payload != NULL && strcmp(payload->date, "2026-12-10") == 0,
          "day-note intent uses the exact sheet date");
    Check(payload != NULL && payload->path[0] == '\0' && payload->flags == 0 &&
              payload->chapter_index == -1 && payload->page == -1,
          "day-note intent has no path/source flags");
    Check(g_intent_pending && strstr(g_intent_text, "Day note request sent for 2026-12-10.") != NULL,
          "day-note submit shows pending text");
    Check(g_sheet_open && RecordHas("Day note request sent for 2026-12-10."),
          "day-note request text stays on the sheet");
    Check(g_mock_fs_count == fs_before, "day-note submit writes no files itself");
    Check(MockIntentComplete(MOS_INTENT_OUTCOME_OK), "handler completes day note");
    mos_app_resume(NULL);
    Check(!g_intent_pending && strstr(g_intent_text, "Day note opened for 2026-12-10.") != NULL,
          "day-note OK outcome is polled");
    Check(g_sheet_open && RecordHas("Day note opened for 2026-12-10."),
          "day-note outcome shown on the sheet");

    MockTap("Add voice note");
    payload = MockIntentLastPayload();
    Check(payload != NULL && payload->action == (uint32_t)MOS_INTENT_ATTACH_VOICE_NOTE,
          "voice-note intent action");
    Check(payload != NULL && strcmp(payload->path, "user/notes/2026-12-10.md") == 0,
          "voice-note intent uses the public day-note path");
    Check(payload != NULL && payload->date[0] == '\0' && payload->flags == 0,
          "voice-note intent has no date/source flags");
    Check(g_mock_fs_count == fs_before, "voice-note submit creates no WAV or file");
    Check(MockIntentComplete(MOS_INTENT_OUTCOME_OK), "handler completes voice note");
    mos_app_resume(NULL);
    Check(!g_intent_pending &&
              strstr(g_intent_text, "Voice note request completed for 2026-12-10.") != NULL,
          "voice-note OK outcome is polled");
    Check(g_sheet_open, "voice-note outcome stays on the sheet");

    /* Submit-time failures: no handler API, busy, denied, unsupported, invalid. */
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    RecorderInstall();
    g_mock_api.caps &= ~MOS_CAP_INTENTS;
    rc = Launch();
    Check(rc == 0, "launch without intents cap");
    TouchDay(2026, 12, 10, MOS_TOUCH_UP);
    MockTap("Open/Create day note");
    Check(strstr(g_intent_text, "Day notes unavailable: intent API/capability missing.") != NULL,
          "missing intents cap gives honest unavailable text");
    Check(g_sheet_open && !g_intent_pending, "missing cap stays on the sheet without pending claim");

    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    RecorderInstall();
    g_mock_api.intent_submit = NULL;
    rc = Launch();
    Check(rc == 0, "launch without intent_submit");
    TouchDay(2026, 12, 10, MOS_TOUCH_UP);
    MockTap("Add voice note");
    Check(strstr(g_intent_text, "Voice notes unavailable: intent API/capability missing.") != NULL,
          "missing intent API gives honest unavailable text");

    mos_intent_t other;
    memset(&other, 0, sizeof(other));
    other.struct_size = (uint32_t)sizeof(other);
    other.version = MOS_INTENT_VERSION;
    other.action = (uint32_t)MOS_INTENT_OPEN_DAILY_NOTE;
    other.chapter_index = -1;
    other.page = -1;
    strcpy(other.date, "2026-12-11");
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    RecorderInstall();
    rc = Launch();
    TouchDay(2026, 12, 10, MOS_TOUCH_UP);
    uint32_t other_id = 0;
    Check(MockIntentSubmit(NULL, &other, (uint32_t)sizeof(other), &other_id) == MOS_OK &&
              other_id != 0,
          "host holds another app's request");
    MockTap("Open/Create day note");
    Check(strstr(g_intent_text, "Day note: request busy - another request is in progress.") != NULL,
          "busy submit outcome is honest");
    Check(g_sheet_open, "busy outcome stays on the sheet");

    struct {
        mos_result_t result;
        const char* text;
        const char* what;
    } failures[] = {
        {MOS_ERR_DENIED, "Day note: permission denied.", "denied submit"},
        {MOS_ERR_UNSUPPORTED, "Day note: requests are not supported.", "unsupported submit"},
        {MOS_ERR_INVALID, "Day note: the request was invalid.", "invalid submit"},
        {MOS_ERR_IO, "Day note: the request failed.", "failed submit"},
    };
    for (size_t i = 0; i < sizeof(failures) / sizeof(failures[0]); ++i) {
        MockInit(684, 1172, 0, NULL);
        MockSetEpoch(1797379200LL);
        RecorderInstall();
        g_stub_result = failures[i].result;
        g_mock_api.intent_submit = StubSubmit;
        rc = Launch();
        TouchDay(2026, 12, 10, MOS_TOUCH_UP);
        MockTap("Open/Create day note");
        char label[160];
        snprintf(label, sizeof(label), "%s gives honest text and stays on sheet", failures[i].what);
        Check(strstr(g_intent_text, failures[i].text) != NULL && g_sheet_open && !g_intent_pending,
              label);
    }

    struct {
        uint32_t outcome;
        const char* text;
        const char* what;
    } outcomes[] = {
        {MOS_INTENT_OUTCOME_UNAVAILABLE, "Notes is unavailable (not installed or no handler).",
         "handler unavailable"},
        {MOS_INTENT_OUTCOME_BUSY, "Request busy - another request is in progress.", "handler busy"},
        {MOS_INTENT_OUTCOME_DENIED, "Permission denied for the day-note request.",
         "handler denied"},
        {MOS_INTENT_OUTCOME_INVALID, "The day-note request was invalid.", "handler invalid"},
        {MOS_INTENT_OUTCOME_UNSUPPORTED, "Day note requests are not supported.",
         "handler unsupported"},
        {MOS_INTENT_OUTCOME_CANCELLED, "The day-note request was cancelled.", "handler cancelled"},
        {MOS_INTENT_OUTCOME_FAILED, "The day-note request failed.", "handler failed"},
    };
    for (size_t i = 0; i < sizeof(outcomes) / sizeof(outcomes[0]); ++i) {
        MockInit(684, 1172, 0, NULL);
        MockSetEpoch(1797379200LL);
        RecorderInstall();
        rc = Launch();
        TouchDay(2026, 12, 10, MOS_TOUCH_UP);
        MockTap("Open/Create day note");
        Check(MockIntentComplete(outcomes[i].outcome), "handler completes request");
        mos_app_resume(NULL);
        char label[160];
        snprintf(label, sizeof(label), "%s outcome text while sheet stays open", outcomes[i].what);
        Check(!g_intent_pending && strstr(g_intent_text, outcomes[i].text) != NULL && g_sheet_open,
              label);
    }
}

static void TestOldHostIntentsAndSheetFallback(void) {
    printf("old host: short table and no sheet controls\n");
    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    RecorderInstall();
    g_mock_api.struct_size = (uint32_t)offsetof(struct mos_api, display_refresh);
    int rc = Launch();
    Check(rc == 0 && !g_fallback, "short 2.0 table launches with sheet controls present");
    TouchDay(2026, 12, 10, MOS_TOUCH_UP);
    Check(g_sheet_open && !g_local_used && DateIs(g_today, 2026, 12, 16),
          "short table uses UTC fallback and opens sheet");
    MockTap("Open/Create day note");
    Check(strstr(g_intent_text, "Day notes unavailable: intent API/capability missing.") != NULL,
          "short table reports intents unavailable without calling absent fields");

    MockInit(684, 1172, 0, NULL);
    MockSetEpoch(1797379200LL);
    RecorderInstall();
    g_mock_api.set_visible = NULL;
    rc = Launch();
    Check(rc == 0 && !g_fallback && !g_sheet_available, "missing set_visible keeps month-only mode");
    TouchDay(2026, 12, 10, MOS_TOUCH_UP);
    Check(!g_sheet_open && DateIs(g_selected, 2026, 12, 10), "selection still works without sheet");
    Check(RecordHas("Thursday, 10 December 2026"), "month detail still draws without sheet");
}

int main(void) {
    TestPortraitMainFlow();
    TestLandscape();
    TestFallback();
    TestClockFailures();
    TestPersistence();
    TestDefensiveApi();
    TestFontOwnership();
    TestDaySheet();
    TestFallbackSheet();
    TestMarkers();
    TestLocalTime();
    TestIntentPayloads();
    TestOldHostIntentsAndSheetFallback();
    printf("test_calendar_ui: %d checks, %d failures\n", g_checks, MockFailures());
    return MockFailures() == 0 ? 0 : 1;
}
