/*
 * Scripted host test for the converter.
 *
 * Includes ../app.c textually and drives the real callbacks through the shared
 * scripted mock host: conversion arithmetic, category rail, readouts, presets,
 * Swap, the ruled table, settings persistence across relaunch, both layouts
 * and missing/short optional-API hosts. Run through tests/run.sh.
 */
#include "../../../mos/sdk/host/mock_host.h"

#include "../app.c"
#include "dec.h"
#include "units.h"

static const char* Result(void) {
    return s_result != NULL ? ((MockWidget*)s_result)->text : "<no result>";
}

static bool ResultIs(const char* expected) {
    bool ok = strcmp(Result(), expected) == 0;
    if (!ok) {
        printf("    expected result \"%s\", got \"%s\"\n", expected, Result());
    }
    return ok;
}

static void SetValue(const char* text) {
    MockSetText((MockWidget*)s_value_box, text);
    OnValueChanged(s_value_box, MOS_EVENT_CHANGED, NULL, NULL);
}

static const char* WidgetText(void* widget) {
    return widget != NULL ? ((MockWidget*)widget)->text : "<none>";
}

static bool WidgetTextIs(void* widget, const char* expected, const char* what) {
    bool ok = widget != NULL && strcmp(((MockWidget*)widget)->text, expected) == 0;
    if (!ok) {
        printf("    expected %s \"%s\", got \"%s\"\n", what, expected, WidgetText(widget));
    }
    return ok;
}

static bool RowIs(int32_t row, const char* expected) {
    bool ok = row >= 0 && row < g_mock_row_count && strcmp(g_mock_rows[row], expected) == 0;
    if (!ok) {
        printf("    expected table row %d \"%s\", got \"%s\"\n", (int)row, expected,
               row >= 0 && row < g_mock_row_count ? g_mock_rows[row] : "<missing>");
    }
    return ok;
}

static void CoreChecks(void) {
    char text[40];
    dec_t value;
    dec_t out;
    dec_t big;
    static const int32_t k_length = 0;

    MockCheck(dec_from_text("1", &value), "parse 1");
    out = conv_convert(k_length, 0, 1, value); /* m -> km */
    dec_to_text(out, text, sizeof(text));
    MockCheck(strcmp(text, "0.001") == 0, "1 m = 0.001 km");

    MockCheck(dec_from_text("1", &value), "parse 1");
    out = conv_convert(0, 7, 0, value); /* mi -> m */
    dec_to_text(out, text, sizeof(text));
    MockCheck(strcmp(text, "1609.344") == 0, "1 mi = 1609.344 m");

    out = conv_convert(2, 1, 0, dec_from_int(212)); /* F -> C */
    dec_to_text(out, text, sizeof(text));
    MockCheck(strcmp(text, "100") == 0, "212 F = 100 C");

    out = conv_convert(2, 0, 1, dec_from_int(25)); /* C -> F */
    dec_to_text(out, text, sizeof(text));
    MockCheck(strcmp(text, "77") == 0, "25 C = 77 F");

    out = conv_convert(2, 0, 2, dec_from_int(0)); /* C -> K */
    dec_to_text(out, text, sizeof(text));
    MockCheck(strcmp(text, "273.15") == 0, "0 C = 273.15 K");

    out = conv_convert(3, 3, 4, dec_from_int(1)); /* GB -> KiB */
    dec_to_text(out, text, sizeof(text));
    MockCheck(strcmp(text, "976562.5") == 0, "1 GB = 976562.5 KiB");

    out = conv_convert(3, 4, 5, dec_from_int(1)); /* KiB -> MiB */
    dec_to_text(out, text, sizeof(text));
    MockCheck(strcmp(text, "0.0009765625") == 0, "1 KiB = 0.0009765625 MiB");

    out = conv_convert(4, 1, 2, dec_from_int(90)); /* min -> h */
    dec_to_text(out, text, sizeof(text));
    MockCheck(strcmp(text, "1.5") == 0, "90 min = 1.5 h");

    /* GiB's factor is above 1e9: MulInt must keep it exact. */
    out = conv_convert(3, 6, 0, dec_from_int(1)); /* GiB -> B */
    dec_to_text(out, text, sizeof(text));
    MockCheck(strcmp(text, "1073741824") == 0, "1 GiB = 1073741824 B");
    out = conv_convert(3, 6, 2, dec_from_int(1)); /* GiB -> MB */
    dec_to_text(out, text, sizeof(text));
    MockCheck(strcmp(text, "1073.741824") == 0, "1 GiB = 1073.741824 MB");
    out = conv_convert(3, 6, 3, dec_from_int(1)); /* GiB -> GB */
    dec_to_text(out, text, sizeof(text));
    MockCheck(strcmp(text, "1.073741824") == 0, "1 GiB = 1.073741824 GB");

    /* A large 15-digit mantissa keeps every digit through x1000/1000. */
    MockCheck(dec_from_text("123456789012345", &big), "parse large mantissa");
    out = dec_mul_div(big, 1000, 1000);
    dec_to_text(out, text, sizeof(text));
    MockCheck(strcmp(text, "123456789012345") == 0,
              "large mantissa x 1000 / 1000 stays exact");

    /* A product that cannot fit int64 is reported, not silently rounded. */
    out = dec_mul_div(big, 1073741824, 1);
    MockCheck(out.err == DEC_ERR_OVERFLOW, "overflowing product reports overflow");
    dec_to_text(out, text, sizeof(text));
    MockCheck(strcmp(text, "overflow") == 0, "overflow renders as overflow");

    out = conv_convert(1, 3, 1, dec_from_int(1)); /* lb -> kg */
    dec_to_text(out, text, sizeof(text));
    MockCheck(strncmp(text, "0.45359237", 10) == 0, "1 lb = 0.45359237 kg");

    MockCheck(conv_unit_count(0) == 8 && conv_unit_count(2) == 3, "unit counts");
    MockCheck(conv_unit(9, 0) == NULL, "invalid category is rejected");
}

static void RunAt(int32_t width, int32_t height) {
    printf("== converter at %dx%d\n", width, height);
    MockInit(width, height, 0, "en-US");
    char* argv[1] = {MockArgv0()};
    int rc = mos_app_main(1, argv);
    MockCheck(rc == 0, "mos_app_main returns 0");
    MockCheckBounds(width, height, "every widget fits the screen");
    MockCheck(strcmp(((MockWidget*)s_from_btn)->text, "From: m") == 0, "default from unit m");
    MockCheck(strcmp(((MockWidget*)s_to_btn)->text, "To: km") == 0, "default to unit km");
    MockCheck(ResultIs("0.001"), "1 m = 0.001 km on the display");
    MockCheck(g_mock_row_count == 8, "table lists all eight length units");

    MockTap("+");
    MockCheck(strcmp(((MockWidget*)s_value_box)->text, "2") == 0, "stepper writes the value");
    MockCheck(ResultIs("0.002"), "2 m = 0.002 km");

    MockTap("Swap");
    MockCheck(strcmp(((MockWidget*)s_from_btn)->text, "From: km") == 0, "swap changes from");
    MockCheck(ResultIs("2000"), "2 km = 2000 m");

    MockTap("Temperature");
    MockCheck(s_cat == 2, "temperature category selected");
    SetValue("25");
    MockCheck(strncmp(((MockWidget*)s_from_btn)->text, "From: C", 7) == 0, "temp from C");
    MockCheck(ResultIs("77"), "25 C shown as 77 F");
    MockCheck(strcmp(((MockWidget*)s_result_unit)->text, "F") == 0, "result unit F");

    SetValue("not a number");
    MockCheck(!s_value_ok, "invalid text rejected");
    MockCheck(ResultIs("-"), "invalid value shows a dash");
    SetValue("212");
    MockCheck(ResultIs("413.6"), "212 C = 413.6 F");
    MockTap("Swap");
    MockCheck(strcmp(((MockWidget*)s_from_btn)->text, "From: F") == 0, "swap temp units");
    MockCheck(ResultIs("100"), "212 F = 100 C");
    MockTap("To: C");
    MockCheck(strcmp(((MockWidget*)s_to_btn)->text, "To: K") == 0, "to-unit cycles");
    MockCheck(ResultIs("373.15"), "212 F = 373.15 K");
    MockTap("Swap");
    MockCheck(strcmp(((MockWidget*)s_from_btn)->text, "From: K") == 0, "from unit is K");
    SetValue("373.15");
    MockCheck(ResultIs("212"), "373.15 K = 212 F");

    MockTap("Data");
    SetValue("1");
    MockCheck(ResultIs("0.000931322574"), "1 MB in GiB is small");
    MockCheck(g_mock_row_count == 7, "data table has seven units");

    MockTap("Time");
    SetValue("90");
    MockCheck(ResultIs("1.5"), "90 min = 1.5 h");
    MockCheck(g_mock_row_count == 5, "time table has five units");

    /* Persistence: the chosen category survives a relaunch. */
    s_cat = 0;
    mos_app_main(1, argv);
    MockCheck(s_cat == 4, "category remembered across launches");
}

/* New identity: category rail, presets, readouts, ruled table and swap. */
static void PresetChecksAt(int32_t width, int32_t height) {
    printf("== converter bench at %dx%d\n", width, height);
    MockInit(width, height, 0, "en-US");
    char* argv[1] = {MockArgv0()};
    int rc = mos_app_main(1, argv);
    MockCheck(rc == 0, "bench launch returns 0");
    MockCheckBounds(width, height, "bench widgets fit the screen");
    MockCheck(g_mock_refreshes == 1, "launch performs one refresh");
    MockCheck(((MockWidget*)s_cat_btn[0])->filled, "length rail entry is active");
    MockCheck(!((MockWidget*)s_cat_btn[1])->filled, "mass rail entry is inactive");
    MockCheck(WidgetTextIs(s_preset_btn[0], "1 m > ft", "length preset 1"),
              "length preset 1 label");
    MockCheck(WidgetTextIs(s_preset_btn[1], "1 km > mi", "length preset 2"),
              "length preset 2 label");
    MockCheck(WidgetTextIs(s_preset_btn[2], "1 in > cm", "length preset 3"),
              "length preset 3 label");
    MockCheck(WidgetTextIs(s_value_box, "1", "source readout"), "source readout starts at 1");
    MockCheck(WidgetTextIs(s_result, "0.001", "target readout"), "target readout starts");
    MockCheck(WidgetTextIs(s_result_unit, "km", "target unit"), "target unit starts as km");
    MockCheck(g_mock_row_count == 8, "length table has eight rows");
    MockCheck(RowIs(0, "m   1"), "table row for m");
    MockCheck(RowIs(1, "km   0.001"), "table row for km");

    int32_t before = g_mock_refreshes;
    MockTap("1 km > mi");
    MockCheck(g_mock_refreshes == before + 1, "preset performs one refresh");
    MockCheck(WidgetTextIs(s_from_btn, "From: km", "from button"), "preset sets the from unit");
    MockCheck(WidgetTextIs(s_to_btn, "To: mi", "to button"), "preset sets the to unit");
    MockCheck(WidgetTextIs(s_value_box, "1", "source readout"), "preset sets the value readout");
    MockCheck(ResultIs("0.621371192237"), "1 km = mi");
    MockCheck(WidgetTextIs(s_result_unit, "mi", "target unit"), "preset sets the target unit");
    MockCheck(g_mock_row_count == 8, "preset keeps the length table");
    MockCheck(RowIs(0, "m   1000"), "table row for m from km");
    MockCheck(RowIs(1, "km   1"), "table row for km from km");

    before = g_mock_refreshes;
    MockTap("Swap");
    MockCheck(g_mock_refreshes == before + 1, "swap performs one refresh");
    MockCheck(WidgetTextIs(s_from_btn, "From: mi", "from button"), "swap exchanges the units");
    MockCheck(WidgetTextIs(s_to_btn, "To: km", "to button"), "swap keeps the value");
    MockCheck(ResultIs("1.609344"), "1 mi = 1.609344 km after swap");

    before = g_mock_refreshes;
    MockTap("1 in > cm");
    MockCheck(g_mock_refreshes == before + 1, "second preset performs one refresh");
    MockCheck(WidgetTextIs(s_from_btn, "From: in", "from button"), "inch preset from unit");
    MockCheck(WidgetTextIs(s_to_btn, "To: cm", "to button"), "inch preset to unit");
    MockCheck(ResultIs("2.54"), "1 in = 2.54 cm");

    /* Category rail: each category restores its own units and preset labels. */
    MockTap("Mass");
    MockCheck(s_cat == 1, "mass rail entry selected");
    MockCheck(WidgetTextIs(s_from_btn, "From: kg", "from button"), "mass default from unit");
    MockCheck(WidgetTextIs(s_to_btn, "To: lb", "to button"), "mass default to unit");
    MockCheck(WidgetTextIs(s_preset_btn[0], "1 kg > lb", "mass preset 1"),
              "mass preset label 1");
    MockCheck(WidgetTextIs(s_preset_btn[1], "1 lb > g", "mass preset 2"),
              "mass preset label 2");
    MockCheck(WidgetTextIs(s_preset_btn[2], "1 oz > g", "mass preset 3"),
              "mass preset label 3");
    MockTap("1 lb > g");
    MockCheck(ResultIs("453.59237"), "1 lb = 453.59237 g");
    MockCheck(g_mock_row_count == 6, "mass table has six rows");

    MockTap("Temperature");
    MockCheck(s_cat == 2, "temperature rail entry selected");
    MockCheck(WidgetTextIs(s_preset_btn[0], "0 C > F", "temperature preset 1"),
              "temperature preset label 1");
    MockCheck(WidgetTextIs(s_preset_btn[1], "100 C > F", "temperature preset 2"),
              "temperature preset label 2");
    MockTap("100 C > F");
    MockCheck(ResultIs("212"), "100 C = 212 F");
    MockCheck(g_mock_row_count == 3, "temperature table has three rows");
    MockTap("98.6 F > C");
    MockCheck(ResultIs("37"), "98.6 F = 37 C");

    MockTap("Data");
    MockCheck(s_cat == 3, "data rail entry selected");
    MockCheck(WidgetTextIs(s_preset_btn[0], "1 GB > MiB", "data preset 1"),
              "data preset label 1");
    MockCheck(WidgetTextIs(s_preset_btn[1], "1 MiB > KiB", "data preset 2"),
              "data preset label 2");
    MockCheck(WidgetTextIs(s_preset_btn[2], "1 KiB > B", "data preset 3"),
              "data preset label 3");
    /* GiB as a source unit through the real unit-cycle callbacks. */
    MockTap("To: GiB");
    MockCheck(WidgetTextIs(s_to_btn, "To: B", "to button"), "data to-unit cycles to B");
    MockTap("From: MB");
    MockTap("From: GB");
    MockTap("From: KiB");
    MockTap("From: MiB");
    MockCheck(WidgetTextIs(s_from_btn, "From: GiB", "from button"),
              "data from-unit cycles to GiB");
    SetValue("1");
    MockCheck(ResultIs("1073741824"), "1 GiB = 1073741824 B on the readout");
    MockCheck(g_mock_row_count == 7, "data table still has seven rows");
    MockCheck(RowIs(0, "B   1073741824"), "table row for B from GiB");
    MockTap("1 GB > MiB");
    MockCheck(ResultIs("953.674316406"), "1 GB = 953.674316406 MiB");
    MockCheck(g_mock_row_count == 7, "data table has seven rows");
    MockTap("1 MiB > KiB");
    MockCheck(ResultIs("1024"), "1 MiB = 1024 KiB");

    MockTap("Time");
    MockCheck(s_cat == 4, "time rail entry selected");
    MockCheck(WidgetTextIs(s_preset_btn[0], "1 h > min", "time preset 1"),
              "time preset label 1");
    MockCheck(WidgetTextIs(s_preset_btn[1], "1 day > h", "time preset 2"),
              "time preset label 2");
    MockCheck(WidgetTextIs(s_preset_btn[2], "1 week > day", "time preset 3"),
              "time preset label 3");
    MockTap("1 day > h");
    MockCheck(ResultIs("24"), "1 day = 24 h");
    MockCheck(g_mock_row_count == 5, "time table has five rows");

    before = g_mock_refreshes;
    MockTap("1 week > day");
    MockCheck(g_mock_refreshes == before + 1, "time preset performs one refresh");
    MockCheck(ResultIs("7"), "1 week = 7 days");
    MockCheck(WidgetTextIs(s_from_btn, "From: week", "from button"), "week preset from unit");
    MockCheck(WidgetTextIs(s_to_btn, "To: day", "to button"), "week preset to unit");

    /* Persistence: category and preset units survive a relaunch. */
    s_cat = 0;
    s_from[4] = 0;
    s_to[4] = 4;
    rc = mos_app_main(1, argv);
    MockCheck(rc == 0, "relaunch returns 0");
    MockCheckBounds(width, height, "relaunched widgets fit the screen");
    MockCheck(s_cat == 4, "time category remembered after relaunch");
    MockCheck(s_from[4] == 4 && s_to[4] == 3, "preset units remembered after relaunch");
    MockCheck(WidgetTextIs(s_value_box, "1", "source readout"), "value resets on relaunch");
    MockCheck(ResultIs("7"), "relaunch recomputes 1 week = 7 days");
}

/* A host that reports CHANGED when set_text() writes the source field must
 * still produce one refresh per action (the mock host's default does not). */
static void EchoSetText(void* host, void* widget, const char* text) {
    MockSetTextFn(host, widget, text);
    if (widget == s_value_box) {
        OnValueChanged(s_value_box, MOS_EVENT_CHANGED, NULL, NULL);
    }
}

static void EchoChecks(void) {
    printf("== converter echoing set_text\n");
    MockInit(684, 1216, 0, "en-US");
    g_mock_api.set_text = EchoSetText;
    char* argv[1] = {MockArgv0()};
    int rc = mos_app_main(1, argv);
    MockCheck(rc == 0, "echoing host launches");
    MockCheck(g_mock_refreshes == 1, "echoing host launch refreshes once");

    int32_t before = g_mock_refreshes;
    MockTap("+");
    MockCheck(g_mock_refreshes == before + 1, "stepper refreshes once when set_text echoes");
    MockCheck(ResultIs("0.002"), "echoing stepper still converts");

    before = g_mock_refreshes;
    MockTap("1 km > mi");
    MockCheck(g_mock_refreshes == before + 1, "preset refreshes once when set_text echoes");
    MockCheck(ResultIs("0.621371192237"), "echoing preset still converts");

    before = g_mock_refreshes;
    MockSetText((MockWidget*)s_value_box, "2");
    OnValueChanged(s_value_box, MOS_EVENT_CHANGED, NULL, NULL);
    MockCheck(g_mock_refreshes == before + 1, "typed edit refreshes once");
    MockCheck(ResultIs("1.242742384474"), "2 km = mi");
}

/* Missing/old optional ABI and unusable hosts still find a safe path. */
static void ShortApiChecks(void) {
    printf("== converter short hosts\n");
    MockInit(684, 1216, 0, "en-US");
    char* argv[1] = {MockArgv0()};

    /* Full table but the optional display_refresh pointer is absent. */
    g_mock_api.display_refresh = NULL;
    int rc = mos_app_main(1, argv);
    MockCheck(rc == 0, "missing display_refresh still launches");
    MockCheck(g_mock_refreshes == 0, "missing display_refresh makes no refresh calls");
    MockCheck(ResultIs("0.001"), "missing display_refresh still converts");
    MockTap("+");
    MockCheck(ResultIs("0.002"), "missing display_refresh callbacks still work");

    /* Older host: the API table ends before the optional refresh field. */
    MockInit(684, 1216, 0, "en-US");
    g_mock_api.struct_size = (uint32_t)offsetof(struct mos_api, display_refresh);
    g_mock_api.language = NULL;
    rc = mos_app_main(1, argv);
    MockCheck(rc == 0, "short API table still launches");
    MockCheck(g_mock_refreshes == 0, "short API table has no refresh field");
    MockCheck(WidgetTextIs(s_from_btn, "From: m", "from button"),
              "NULL language falls back to English");
    MockCheck(WidgetTextIs(s_cat_btn[0], "Length", "category rail"),
              "English category with NULL language");
    MockTap("Temperature");
    MockCheck(s_cat == 2, "category callback works with a short API table");

    /* A host without the UI capability is rejected cleanly. */
    MockInit(684, 1216, MOS_CAP_CANVAS, "en-US");
    rc = mos_app_main(1, argv);
    MockCheck(rc == 2, "host without the UI capability is rejected");

    /* A host without the list widget (base UI) is rejected, not crashed. */
    MockInit(684, 1216, 0, "en-US");
    g_mock_api.list = NULL;
    rc = mos_app_main(1, argv);
    MockCheck(rc == 2, "host without the list widget is rejected");
}

int main(void) {
    printf("converter host test\n");
    CoreChecks();
    RunAt(684, 1216);
    RunAt(684, 1172);
    RunAt(800, 480);
    RunAt(800, 524);
    PresetChecksAt(684, 1216);
    PresetChecksAt(800, 480);
    PresetChecksAt(800, 524);
    EchoChecks();
    ShortApiChecks();
    printf("\n%s (%d failures)\n", MockFailures() == 0 ? "PASS" : "FAIL", MockFailures());
    return MockFailures() == 0 ? 0 : 1;
}
