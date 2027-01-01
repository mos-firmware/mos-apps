/*
 * Scripted host test for the calculator.
 *
 * Build:  gcc -I mos/sdk/include -I apps/calculator apps/calculator/tests/test_calc.c -o test_calc
 * Run:    ./test_calc        (exit 0 = all checks passed)
 *
 * The app source is included so the test can read the label/state statics.
 */
#include "../../../mos/sdk/host/mock_host.h"

#include "../app.c"
#include "calc_engine.h"

/* Canvas draw counters wrapping the shared mock host. */
static int32_t g_canvas_clear_calls;
static int32_t g_canvas_rect_calls;
static int32_t g_canvas_line_calls;
static int32_t g_canvas_created;

static void CountCanvasClear(void* host, void* canvas, uint8_t level) {
    ++g_canvas_clear_calls;
    MockCanvasClear(host, canvas, level);
}

static void CountCanvasRect(void* host, void* canvas, mos_rect_t r, uint8_t level, int32_t t,
                            bool fill) {
    ++g_canvas_rect_calls;
    MockCanvasRect(host, canvas, r, level, t, fill);
}

static void CountCanvasLine(void* host, void* canvas, int32_t x0, int32_t y0, int32_t x1,
                            int32_t y1, uint8_t level) {
    ++g_canvas_line_calls;
    MockCanvasLine(host, canvas, x0, y0, x1, y1, level);
}

static void* CanvasCountCreate(void* host, void* parent, mos_rect_t r, mos_event_cb cb,
                               void* ctx) {
    ++g_canvas_created;
    return MockCanvas(host, parent, r, cb, ctx);
}

static void* CanvasFailCreate(void* host, void* parent, mos_rect_t r, mos_event_cb cb,
                              void* ctx) {
    (void)host;
    (void)parent;
    (void)r;
    (void)cb;
    (void)ctx;
    ++g_canvas_created;
    return NULL;
}

static MockWidget* FindVisibleKind(const char* kind) {
    for (int32_t i = 0; i < MockWidgetCount(); ++i) {
        MockWidget* w = MockWidgetAt(i);
        if (strcmp(w->kind, kind) == 0 && w->visible) {
            return w;
        }
    }
    return NULL;
}

static const char* Result(void) {
    return s_result != NULL ? ((MockWidget*)s_result)->text : "<no result label>";
}

static const char* Expr(void) {
    return s_expr != NULL ? ((MockWidget*)s_expr)->text : "<no expr label>";
}

static bool ResultIs(const char* expected) {
    bool ok = strcmp(Result(), expected) == 0;
    if (!ok) {
        printf("    expected \"%s\", got \"%s\"\n", expected, Result());
    }
    return ok;
}

static bool ResultStarts(const char* prefix) {
    bool ok = strncmp(Result(), prefix, strlen(prefix)) == 0;
    if (!ok) {
        printf("    expected prefix \"%s\", got \"%s\"\n", prefix, Result());
    }
    return ok;
}

static void TapText(const char* text) {
    if (!MockTap(text)) {
        MockCheck(false, text);
    }
}

static void ClearAll(void) {
    /* C clears everything; use it between cases. */
    TapText("C");
    MockCheck(ResultIs("0"), "C resets the display");
}

static void EngineChecks(void) {
    calc_num_t a;
    calc_num_t b;
    char text[40];

    MockCheck(calc_from_text("0.1", &a) && calc_from_text("0.2", &b), "parse decimals");
    calc_to_text(calc_add(a, b), text, sizeof(text));
    MockCheck(strcmp(text, "0.3") == 0, "0.1 + 0.2 == 0.3 exactly");

    MockCheck(calc_from_text("1.5", &a) && calc_from_text("2", &b), "parse 1.5 / 2");
    calc_to_text(calc_mul(a, b), text, sizeof(text));
    MockCheck(strcmp(text, "3") == 0, "1.5 * 2 == 3");

    MockCheck(calc_from_text("100", &a) && calc_from_text("3", &b), "parse 100 / 3");
    calc_to_text(calc_div(a, b), text, sizeof(text));
    MockCheck(strcmp(text, "33.3333333333333") == 0, "100 / 3 keeps 13 decimals");

    calc_to_text(calc_div(calc_from_int(1), calc_from_int(0)), text, sizeof(text));
    MockCheck(strcmp(text, "divide by zero") == 0, "divide by zero is reported");

    MockCheck(calc_from_text("1e3", &a) == false, "malformed text rejected");

    /* Big values degrade to scientific instead of wrapping. */
    MockCheck(calc_from_text("999999999999999", &a), "parse 15-digit number");
    calc_to_text(calc_mul(a, a), text, sizeof(text));
    MockCheck(strchr(text, 'e') != NULL, "huge product uses exponent form");
}

static void RunAt(int32_t width, int32_t height) {
    printf("== calculator at %dx%d\n", width, height);
    MockInit(width, height, 0, "en-US");
    g_mock_api.canvas_clear = CountCanvasClear;
    g_mock_api.canvas_rect = CountCanvasRect;
    g_mock_api.canvas_line = CountCanvasLine;
    g_mock_api.canvas = CanvasCountCreate;
    g_canvas_clear_calls = 0;
    g_canvas_rect_calls = 0;
    g_canvas_line_calls = 0;
    g_canvas_created = 0;
    char* argv[1] = {MockArgv0()};
    int rc = mos_app_main(1, argv);
    MockCheck(rc == 0, "mos_app_main returns 0");
    MockCheck(s_result != NULL && s_expr != NULL && s_mem != NULL, "display labels exist");
    MockCheck(g_canvas_created == 1, "instrument canvas created when available");
    MockCheck(FindVisibleKind("canvas") != NULL, "canvas visible at launch");
    MockCheck(g_canvas_clear_calls >= 1 && g_canvas_rect_calls >= 3 &&
                  g_canvas_line_calls >= 2,
              "canvas draws bezel, header and graduated ruler");
    MockCheck(g_mock_canvas_commits == 1, "canvas committed once at launch");

    int32_t buttons = 0;
    for (int32_t i = 0; i < MockWidgetCount(); ++i) {
        MockWidget* w = MockWidgetAt(i);
        if (strcmp(w->kind, "button") == 0 && w->visible) {
            ++buttons;
        }
    }
    MockCheck(buttons >= 24, "24 keypad buttons plus History");
    MockCheck(strcmp(Result(), "0") == 0, "starts at 0");
    MockCheckBounds(width, height, "every widget fits the screen");

    TapText("C");
    TapText("1");
    TapText("2");
    TapText("+");
    TapText("3");
    TapText("=");
    MockCheck(ResultIs("15"), "12 + 3 = 15");
    MockCheck(strcmp(Expr(), "12 + 3 =") == 0, "expression line frozen");
    MockCheck(g_mock_canvas_commits == 1, "key presses do not redraw the canvas");

    /* History screen. */
    TapText("History");
    MockCheck(g_mock_row_count == 1, "history has one row");
    MockCheck(strcmp(g_mock_rows[0], "12 + 3 = 15") == 0, "history row text");
    MockCheck(FindVisibleKind("canvas") == NULL, "canvas hidden while history is open");
    MockCheck(g_mock_canvas_commits == 1, "opening history does not redraw canvas");
    MockCheck(MockTapRow(0), "history row clickable");
    MockCheck(!s_hist_open, "recall returns to the calculator");
    MockCheck(ResultIs("15"), "recalled result is on the display");
    MockCheck(FindVisibleKind("canvas") != NULL, "canvas restored after history");
    MockCheck(g_mock_canvas_commits == 2, "canvas recommitted once after history");

    ClearAll();
    TapText("0");
    TapText(".");
    TapText("1");
    TapText("+");
    TapText("0");
    TapText(".");
    TapText("2");
    TapText("=");
    MockCheck(ResultIs("0.3"), "0.1 + 0.2 = 0.3");

    ClearAll();
    TapText("2");
    TapText("/");
    TapText("3");
    TapText("=");
    MockCheck(ResultStarts("0.666666"), "2 / 3 has a decimal tail");

    ClearAll();
    TapText("5");
    TapText("/");
    TapText("0");
    TapText("=");
    MockCheck(ResultIs("Error"), "divide by zero shows Error");
    MockCheck(strcmp(Expr(), "Cannot divide by zero") == 0, "error message on the expression line");
    TapText("C");
    MockCheck(ResultIs("0"), "C recovers from the error");

    TapText("2");
    TapText("0");
    TapText("0");
    TapText("+");
    TapText("1");
    TapText("0");
    TapText("%");
    MockCheck(ResultIs("20"), "10% of 200 is 20 on the operand");
    TapText("=");
    MockCheck(ResultIs("220"), "200 + 10% = 220");

    ClearAll();
    TapText("5");
    TapText("M+");
    TapText("C");
    TapText("3");
    TapText("M+");
    TapText("MR");
    MockCheck(ResultIs("8"), "memory: 5 M+ 3 M+ MR = 8");
    MockCheck(strcmp(((MockWidget*)s_mem)->text, "M") == 0, "memory indicator shown");
    TapText("MC");
    MockCheck(strcmp(((MockWidget*)s_mem)->text, "") == 0, "MC clears the indicator");

    ClearAll();
    TapText("1");
    TapText("2");
    TapText("3");
    TapText("DEL");
    MockCheck(ResultIs("12"), "DEL removes the last digit");

    ClearAll();
    TapText("5");
    TapText("+/-");
    MockCheck(ResultIs("-5"), "+/- negates");
    TapText(".");
    TapText("5");
    MockCheck(ResultIs("-5.5"), "+/- keeps accepting decimals");

    /* Chained without equals. */
    ClearAll();
    TapText("1");
    TapText("+");
    TapText("2");
    TapText("+");
    TapText("3");
    TapText("=");
    MockCheck(ResultIs("6"), "1 + 2 + 3 = 6");
    MockCheck(strcmp(Expr(), "3 + 3 =") == 0, "chained expression shows the last step");

    /* Layout sanity: portrait is 4 wide, landscape 6 wide. */
    MockWidget* seven = MockButton("7");
    MockCheck(seven != NULL, "key 7 exists");
    if (seven != NULL) {
        int32_t row = seven->rect.y;
        int32_t columns = 0;
        for (int32_t i = 0; i < MockWidgetCount(); ++i) {
            MockWidget* w = MockWidgetAt(i);
            if (strcmp(w->kind, "button") == 0 && w->visible && w->rect.y == row) {
                ++columns;
            }
        }
        MockCheck(columns == (width > height ? 6 : 4), "keypad columns match orientation");
    }
}

static void FallbackChecks(void) {
    printf("== canvas fallback: allocation failure\n");
    MockInit(684, 1216, 0, "en-US");
    g_mock_api.canvas = CanvasFailCreate;
    g_canvas_created = 0;
    g_canvas_clear_calls = 0;
    char* argv[1] = {MockArgv0()};
    int rc = mos_app_main(1, argv);
    MockCheck(rc == 0, "launches when canvas allocation fails");
    MockCheck(g_canvas_created == 1, "canvas creation was attempted once");
    MockCheck(FindVisibleKind("canvas") == NULL, "no canvas widget on allocation failure");
    MockCheck(g_mock_canvas_commits == 0, "no canvas commits on allocation failure");
    MockCheck(s_result != NULL && s_expr != NULL && s_mem != NULL, "display labels still exist");
    MockCheckBounds(684, 1216, "fallback widgets fit the screen");
    TapText("C");
    TapText("1");
    TapText("+");
    TapText("2");
    TapText("=");
    MockCheck(ResultIs("3"), "keys work without canvas (1 + 2 = 3)");
    TapText("History");
    MockCheck(g_mock_row_count == 1 && MockTapRow(0), "history works without canvas");
    MockCheck(ResultIs("3"), "history recall works without canvas");

    printf("== canvas fallback: capability absent\n");
    MockInit(684, 1172, MOS_CAP_UI | MOS_CAP_TOUCH | MOS_CAP_FONTS | MOS_CAP_KEYBOARD, "en-US");
    g_mock_api.canvas = CanvasCountCreate;
    g_canvas_created = 0;
    g_canvas_clear_calls = 0;
    rc = mos_app_main(1, argv);
    MockCheck(rc == 0, "launches without MOS_CAP_CANVAS");
    MockCheck(g_canvas_created == 0, "canvas API not called without capability");
    MockCheck(g_canvas_clear_calls == 0, "no canvas drawing without capability");
    MockCheck(FindVisibleKind("canvas") == NULL, "no canvas widget without capability");
    MockCheckBounds(684, 1172, "no-canvas widgets fit 684x1172");
    TapText("C");
    TapText("5");
    TapText("*");
    TapText("6");
    TapText("=");
    MockCheck(ResultIs("30"), "keys work without canvas capability (5 * 6 = 30)");

    printf("== canvas fallback: optional callback missing\n");
    MockInit(800, 480, 0, "en-US");
    g_mock_api.canvas = CanvasCountCreate;
    g_mock_api.canvas_line = NULL;
    g_canvas_created = 0;
    rc = mos_app_main(1, argv);
    MockCheck(rc == 0, "launches when canvas_line is absent");
    MockCheck(g_canvas_created == 0, "canvas not created when a callback is missing");
    MockCheck(g_mock_canvas_commits == 0, "no commit when callback is missing");
    MockCheckBounds(800, 480, "callback-missing widgets fit 800x480");
    TapText("C");
    TapText("8");
    TapText("/");
    TapText("2");
    TapText("=");
    MockCheck(ResultIs("4"), "keys work with missing canvas callback (8 / 2 = 4)");

    printf("== bilingual zh-CN labels\n");
    MockInit(684, 1172, 0, "zh-CN");
    g_canvas_clear_calls = 0;
    g_canvas_rect_calls = 0;
    g_canvas_line_calls = 0;
    g_mock_api.canvas_clear = CountCanvasClear;
    g_mock_api.canvas_rect = CountCanvasRect;
    g_mock_api.canvas_line = CountCanvasLine;
    g_mock_api.canvas = CanvasCountCreate;
    rc = mos_app_main(1, argv);
    MockCheck(rc == 0, "launches in zh-CN");
    MockCheck(MockButton("历史") != NULL, "History button is localized");
    TapText("历史");
    MockCheck(MockButton("返回") != NULL && MockButton("清空") != NULL,
              "history controls are localized");
}

static const void* SizedFont(void* host, const char* name, int32_t size) {
    (void)host; (void)name;
    return (const void*)(intptr_t)size;
}
static void SizedMeasure(void* host, const void* font, const char* text,
                         int32_t max_width, int32_t* w, int32_t* h) {
    (void)host; (void)max_width;
    *w = (int32_t)strlen(text) * ((int32_t)(intptr_t)font / 2);
    *h = (int32_t)(intptr_t)font;
}
static void LongResultChecks(void) {
    MockInit(800, 480, 0, "en-US");
    g_mock_api.font_load = SizedFont;
    g_mock_api.text_measure = SizedMeasure;
    char* argv[] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "long-number test launches");
    for (int i = 0; i < 15; ++i) TapText("9");
    MockCheck(ResultIs("999999999999999"), "all fifteen digits remain intact");
    MockWidget* result = (MockWidget*)s_result;
    int32_t width, height;
    SizedMeasure(NULL, (const void*)(intptr_t)result->font_size,
                 Result(), 0, &width, &height);
    MockCheck(width <= result->rect.w - 8, "long result fits one measured line");
    MockCheck(result->font_size < s_result_font_limit, "long result reduces font");
    TapText("C");
    MockCheck(result->font_size == s_result_font_limit, "short result restores large font");
    g_mock_api.text_measure = NULL;
    TapText("1");
    MockCheck(result->font_size == 14 && ResultIs("1"), "missing metrics uses readable fallback");
}

int main(void) {
    printf("calculator host test\n");
    EngineChecks();
    RunAt(684, 1216);
    RunAt(800, 480);
    RunAt(684, 1172);
    RunAt(800, 436);
    FallbackChecks();
    LongResultChecks();
    printf("\n%s (%d failures)\n", MockFailures() == 0 ? "PASS" : "FAIL", MockFailures());
    return MockFailures() == 0 ? 0 : 1;
}
