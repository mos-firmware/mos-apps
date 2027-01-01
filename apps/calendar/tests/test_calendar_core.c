/* Host tests for pure calendar date math and grid hit testing. */
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "calendar_core.h"

static int g_checks;
static int g_failures;

static void Check(bool ok, const char* what) {
    ++g_checks;
    printf("  [%s] %s\n", ok ? "ok" : "FAIL", what);
    if (!ok) {
        ++g_failures;
    }
}

static bool DateEq(cal_date_t a, int32_t y, int32_t m, int32_t d) {
    return a.year == y && a.month == m && a.day == d;
}

static void TestLeapAndMonthLengths(void) {
    printf("month lengths and leap years\n");
    Check(cal_is_leap(2000), "2000 is a leap year (divisible by 400)");
    Check(!cal_is_leap(1900), "1900 is not a leap year");
    Check(!cal_is_leap(2100), "2100 is not a leap year");
    Check(cal_is_leap(2024), "2024 is a leap year");
    Check(!cal_is_leap(2023), "2023 is not a leap year");
    Check(cal_days_in_month(2000, 2) == 29, "February 2000 has 29 days");
    Check(cal_days_in_month(2023, 2) == 28, "February 2023 has 28 days");
    Check(cal_days_in_month(2024, 2) == 29, "February 2024 has 29 days");
    Check(cal_days_in_month(2026, 1) == 31 && cal_days_in_month(2026, 4) == 30 &&
              cal_days_in_month(2026, 12) == 31,
          "30/31-day months");
    Check(cal_days_in_month(2026, 0) == 0 && cal_days_in_month(2026, 13) == 0,
          "invalid month length is 0");
    Check(cal_days_in_year(2000) == 366 && cal_days_in_year(2026) == 365, "days in year");

    cal_date_t good = {2000, 2, 29};
    cal_date_t bad = {2023, 2, 29};
    cal_date_t supported = {2099, 12, 31};
    cal_date_t unsupported = {2100, 1, 1};
    cal_date_t before = {1969, 12, 31};
    Check(cal_date_valid(&good) && !cal_date_valid(&bad), "date validation around leap day");
    Check(cal_date_supported(&good) && cal_date_supported(&supported), "supported dates");
    Check(!cal_date_supported(&unsupported) && !cal_date_supported(&before), "range 1970..2099");
    Check(!cal_date_valid(0), "null date invalid");
}

static void TestWeekdays(void) {
    printf("weekdays and leap boundaries (Monday = 0)\n");
    Check(cal_weekday(1970, 1, 1) == 3, "1970-01-01 is Thursday");
    Check(cal_weekday(2000, 1, 1) == 5, "2000-01-01 is Saturday");
    Check(cal_weekday(2000, 2, 29) == 1, "2000-02-29 is Tuesday");
    Check(cal_weekday(2000, 3, 1) == 2, "2000-03-01 is Wednesday");
    Check(cal_weekday(2024, 2, 29) == 3, "2024-02-29 is Thursday");
    Check(cal_weekday(2026, 12, 16) == 2, "2026-12-16 is Wednesday");
    Check(cal_weekday(2026, 2, 29) == -1, "invalid date has no weekday");
    Check(cal_first_weekday(2026, 12) == 1, "2026-12-01 is Tuesday");
    Check(cal_first_weekday(2021, 2) == 0, "2021-02-01 is Monday");
    Check(cal_first_weekday(2026, 8) == 5, "2026-08-01 is Saturday");
}

static void TestRollover(void) {
    printf("month/year rollover and clamping\n");
    int32_t y = 2026, m = 12;
    Check(cal_add_month(&y, &m, 1) && y == 2027 && m == 1, "Dec 2026 + 1 -> Jan 2027");
    Check(cal_add_month(&y, &m, -1) && y == 2026 && m == 12, "Jan 2027 - 1 -> Dec 2026");
    Check(cal_add_month(&y, &m, -11) && y == 2026 && m == 1, "Dec 2026 - 11 -> Jan 2026");
    Check(cal_add_month(&y, &m, -1) && y == 2025 && m == 12, "Jan 2026 - 1 -> Dec 2025");

    int32_t min_y = 1970, min_m = 1;
    Check(!cal_add_month(&min_y, &min_m, -1) && min_y == 1970 && min_m == 1,
          "lower bound clamps at Jan 1970");
    int32_t max_y = 2099, max_m = 12;
    Check(!cal_add_month(&max_y, &max_m, 1) && max_y == 2099 && max_m == 12,
          "upper bound clamps at Dec 2099");
    int32_t far_y = 2026, far_m = 6;
    cal_add_month(&far_y, &far_m, 100000);
    Check(far_y == 2099 && far_m == 12, "huge positive delta clamps");
    cal_add_month(&far_y, &far_m, -100000);
    Check(far_y == 1970 && far_m == 1, "huge negative delta clamps");
    Check(!cal_add_month(0, &far_m, 1), "null year rejected");
}

static void TestEpoch(void) {
    printf("epoch conversion, negative and large timestamps\n");
    cal_date_t d;
    Check(cal_epoch_to_civil(0, &d) && DateEq(d, 1970, 1, 1), "epoch 0 -> 1970-01-01");
    Check(cal_epoch_to_civil(946684800, &d) && DateEq(d, 2000, 1, 1),
          "epoch 946684800 -> 2000-01-01");
    int64_t dec16 = cal_days_from_civil(2026, 12, 16) * 86400 + 3661;
    Check(cal_epoch_to_civil(dec16, &d) && DateEq(d, 2026, 12, 16),
          "2026-12-16 01:01:01 UTC");
    Check(cal_epoch_to_civil(86400 - 1, &d) && DateEq(d, 1970, 1, 1),
          "end of first day stays 1970-01-01");
    Check(cal_epoch_to_civil(86400, &d) && DateEq(d, 1970, 1, 2), "day boundary rolls to Jan 2");

    Check(cal_epoch_to_civil(-1, &d) && DateEq(d, 1969, 12, 31),
          "-1 floors to 1969-12-31 (not truncation)");
    Check(!cal_epoch_to_supported_date(-1, &d), "-1 is outside 1970..2099 range");
    Check(cal_epoch_to_civil(-86400, &d) && DateEq(d, 1969, 12, 31), "-86400 -> 1969-12-31");
    Check(cal_epoch_to_civil(-86401, &d) && DateEq(d, 1969, 12, 30), "-86401 -> 1969-12-30");
    Check(cal_epoch_to_civil(-62135596800LL, &d) && DateEq(d, 1, 1, 1),
          "minimum civil timestamp 0001-01-01");
    Check(!cal_epoch_to_civil(-62135596801LL, &d), "below year 1 rejected");

    Check(cal_epoch_to_civil(253402300799LL, &d) && DateEq(d, 9999, 12, 31),
          "maximum civil timestamp 9999-12-31");
    Check(!cal_epoch_to_civil(253402300800LL, &d), "above year 9999 rejected");
    Check(!cal_epoch_to_civil(INT64_MAX, &d) && !cal_epoch_to_civil(INT64_MIN, &d),
          "int64 extremes rejected without overflow");
    Check(!cal_epoch_to_civil(0, 0), "null output rejected");

    Check(cal_epoch_to_supported_date(0, &d) && DateEq(d, 1970, 1, 1),
          "1970-01-01 is supported");
    int64_t max_supported = cal_days_from_civil(2099, 12, 31) * 86400 + 86399;
    Check(cal_epoch_to_supported_date(max_supported, &d) && DateEq(d, 2099, 12, 31),
          "2099-12-31 23:59:59 supported");
    Check(!cal_epoch_to_supported_date(cal_days_from_civil(2100, 1, 1) * 86400, &d),
          "2100-01-01 unsupported");
    Check(!cal_epoch_to_supported_date(cal_days_from_civil(1969, 12, 31) * 86400, &d),
          "1969-12-31 unsupported");

    /* Round-trip a wide sample of supported dates. */
    bool roundtrip = true;
    for (int32_t year = 1970; year <= 2099; year += 7) {
        for (int32_t month = 1; month <= 12; ++month) {
            int32_t day = cal_days_in_month(year, month);
            int64_t z = cal_days_from_civil(year, month, day);
            int32_t ry = 0, rm = 0, rd = 0;
            cal_civil_from_days(z, &ry, &rm, &rd);
            if (ry != year || rm != month || rd != day) {
                roundtrip = false;
            }
        }
    }
    Check(roundtrip, "days_from_civil / civil_from_days round-trip 1970..2099");
}

static void TestGrid(void) {
    printf("month grid mapping and hit testing\n");
    Check(cal_weeks_in_month(2026, 12) == 5, "December 2026 spans 5 weeks");
    Check(cal_weeks_in_month(2021, 2) == 4, "February 2021 spans 4 weeks");
    Check(cal_weeks_in_month(2026, 8) == 6, "August 2026 spans 6 weeks");
    Check(cal_weeks_in_month(2026, 13) == -1, "invalid month has no weeks");

    Check(cal_cell_to_day(2026, 12, 0) == 0, "leading blank cell is not a day");
    Check(cal_cell_to_day(2026, 12, 1) == 1, "Dec 1 is cell 1 (Tuesday column)");
    Check(cal_cell_to_day(2026, 12, 31) == 31, "Dec 31 is cell 31");
    Check(cal_cell_to_day(2026, 12, 32) == 0 && cal_cell_to_day(2026, 12, 34) == 0,
          "trailing blank cells are not days");
    Check(cal_cell_to_day(2026, 12, 42) == 0 && cal_cell_to_day(2026, 12, -1) == 0,
          "out-of-grid cells are blank");

    int32_t cell = -1;
    Check(cal_day_to_cell(2026, 12, 1, &cell) && cell == 1, "Dec 1 -> cell 1");
    Check(cal_day_to_cell(2026, 8, 31, &cell) && cell == 35, "Aug 31 -> cell 35 in 6-week grid");
    Check(!cal_day_to_cell(2026, 12, 32, &cell), "day 32 has no cell");
    Check(cal_cell_to_day(2021, 2, 0) == 1 && cal_cell_to_day(2021, 2, 27) == 28 &&
              cal_cell_to_day(2021, 2, 28) == 0,
          "Monday-first February 2021 cells");

    cal_grid_t grid = {27, 242, 90, 117, 2026, 12};
    Check(cal_grid_hit(&grid, 27, 242) == 0, "cell 0 (blank) does not select");
    Check(cal_grid_hit(&grid, 162, 300) == 1, "cell 1 center selects Dec 1");
    Check(cal_grid_hit(&grid, 252, 300) == 2, "cell 2 center selects Dec 2");
    Check(cal_grid_hit(&grid, 117, 242) == 1, "cell boundary selects column 1");
    Check(cal_grid_hit(&grid, 342, 768) == 31, "cell 31 (row 4 col 3) selects Dec 31");
    Check(cal_grid_hit(&grid, 432, 768) == 0, "trailing blank cell 32 does not select");
    Check(cal_grid_hit(&grid, 26, 300) == 0, "tap left of grid ignored");
    Check(cal_grid_hit(&grid, 300, 241) == 0, "tap above grid ignored");
    Check(cal_grid_hit(&grid, 657, 300) == 0, "tap right of 7 columns ignored");
    Check(cal_grid_hit(&grid, 162, 827) == 0, "tap below 5-week grid ignored");
    Check(cal_grid_hit(&grid, -10, -10) == 0, "negative coordinates ignored");
    Check(cal_grid_hit(0, 162, 300) == 0, "null grid ignored");
    grid.cell_w = 0;
    Check(cal_grid_hit(&grid, 162, 300) == 0, "zero cell size ignored");

    cal_grid_t aug = {27, 100, 90, 50, 2026, 8};
    Check(cal_grid_hit(&aug, 27, 100) == 0, "Aug 2026 leading blank");
    Check(cal_grid_hit(&aug, 27 + 5 * 90 + 45, 100 + 25) == 1, "Aug 1 in Saturday column");
    Check(cal_grid_hit(&aug, 27 + 0 * 90 + 10, 100 + 5 * 50 + 10) == 31,
          "Aug 31 in sixth week");
    Check(cal_grid_hit(&aug, 27 + 1 * 90 + 10, 100 + 5 * 50 + 10) == 0,
          "sixth-week trailing blank rejected");
}

static void TestPublicNames(void) {
    printf("public marker names and dates\n");
    cal_date_t d;
    Check(cal_parse_iso_date("2026-12-16", &d) && DateEq(d, 2026, 12, 16),
          "exact ISO date accepted");
    Check(cal_parse_iso_date("2024-02-29", &d) && DateEq(d, 2024, 2, 29), "leap day accepted");
    Check(!cal_parse_iso_date("2026-02-30", &d), "impossible date rejected");
    Check(!cal_parse_iso_date("2026-12-16x", &d), "trailing character rejected");
    Check(!cal_parse_iso_date("2026-2-16", &d), "unpadded date rejected");
    Check(!cal_parse_iso_date("1969-12-31", &d), "outside supported range rejected");
    Check(!cal_parse_iso_date("2026-12-16", 0), "null output rejected");

    Check(cal_day_note_name_date("2026-12-16.md", &d) && DateEq(d, 2026, 12, 16),
          "day note name parses");
    Check(cal_day_note_name_date("2026-12-05.md", &d) && DateEq(d, 2026, 12, 5),
          "single-digit day note name parses");
    Check(!cal_day_note_name_date("notes.md", &d), "quick note name ignored");
    Check(!cal_day_note_name_date("2026-12-16.markdown", &d), "wrong extension ignored");
    Check(!cal_day_note_name_date(".2026-12-16.md", &d), "hidden day note ignored");
    Check(!cal_day_note_name_date("2026-02-29.md", &d), "invalid day note date ignored");
    Check(!cal_day_note_name_date("2026-12-16.md.bak", &d), "suffix day note ignored");

    Check(cal_voice_note_name_date("20261216-093012.wav", &d) && DateEq(d, 2026, 12, 16),
          "voice note name parses");
    Check(cal_voice_note_name_date("20261216-093012-2.wav", &d) && DateEq(d, 2026, 12, 16),
          "voice collision suffix parses");
    Check(cal_voice_note_name_date("20261216-093012-99.wav", &d), "suffix 99 parses");
    Check(cal_voice_note_name_date("20240229-000000.wav", &d), "leap-day voice name parses");
    Check(!cal_voice_note_name_date("20261216-093012-1.wav", &d), "suffix 1 rejected");
    Check(!cal_voice_note_name_date("20261216-093012-100.wav", &d), "suffix 100 rejected");
    Check(!cal_voice_note_name_date("20261216-093012.mp3", &d), "wrong voice extension rejected");
    Check(!cal_voice_note_name_date("20261316-093012.wav", &d), "invalid voice month rejected");
    Check(!cal_voice_note_name_date("20261216-253012.wav", &d), "invalid voice hour rejected");
    Check(!cal_voice_note_name_date("20260229-093012.wav", &d), "invalid voice date rejected");
    Check(!cal_voice_note_name_date("20261216.wav", &d), "date-only voice name rejected");
    Check(!cal_voice_note_name_date("20261216-093012.part", &d), "part file rejected");
    Check(!cal_voice_note_name_date("untimed-0001.wav", &d), "untimed voice name rejected");
    Check(!cal_voice_note_name_date(".20261216-093012.wav", &d), "hidden voice name rejected");
    Check(!cal_voice_note_name_date("20261216-093012.wav", 0), "null voice output rejected");
}

static void TestSidecarDates(void) {
    printf("voice sidecar effective dates\n");
    cal_date_t d;
    Check(cal_sidecar_date("{\"version\":1,\"title\":\"x\",\"date\":\"2026-12-16\"}", &d) &&
              DateEq(d, 2026, 12, 16),
          "v1 sidecar date parsed");
    Check(cal_sidecar_date("{\"date\":\"2026-12-05\"}", &d) && DateEq(d, 2026, 12, 5),
          "missing version means v1");
    Check(cal_sidecar_date("\xEF\xBB\xBF{\"version\":1,\"date\":\"2026-12-16\"}", &d),
          "UTF-8 BOM accepted");
    Check(cal_sidecar_date("{\"version\":1,\"x\":{\"date\":\"2026-01-01\"},\"date\":\"2026-12-16\"}",
                           &d) &&
              DateEq(d, 2026, 12, 16),
          "unknown nested field skipped");
    Check(!cal_sidecar_date("{\"version\":2,\"date\":\"2026-12-16\"}", &d),
          "unknown sidecar version ignored");
    Check(!cal_sidecar_date("{\"version\":\"1\",\"date\":\"2026-12-16\"}", &d),
          "string version ignored");
    Check(!cal_sidecar_date("{\"version\":1,\"date\":\"2026-02-30\"}", &d),
          "invalid sidecar date ignored");
    Check(!cal_sidecar_date("{\"version\":1,\"date\":\"1969-12-31\"}", &d),
          "out-of-range sidecar date ignored");
    Check(!cal_sidecar_date("{\"version\":1}", &d), "missing sidecar date ignored");
    Check(!cal_sidecar_date("{\"version\":1,\"date\":\"2026-12-16\"", &d),
          "truncated sidecar ignored");
    Check(!cal_sidecar_date("not json", &d), "non-JSON sidecar ignored");
    Check(!cal_sidecar_date("{\"version\":1,\"date\":\"2026-12-16\"} trailing", &d),
          "trailing sidecar text ignored");
    Check(!cal_sidecar_date(0, &d), "null sidecar ignored");
}

static void TestDirListing(void) {
    printf("bounded directory listing JSON\n");
    cal_dir_list_t l;
    cal_parse_dir_list("[]", &l);
    Check(l.count == 0 && !l.malformed && !l.truncated && !l.skipped, "empty listing");

    cal_parse_dir_list(
        "[{\"name\":\"2026-12-16.md\",\"type\":\"file\",\"size\":5},"
        "{\"name\":\"sub\",\"type\":\"dir\",\"size\":0}]",
        &l);
    Check(l.count == 2 && !l.malformed && !l.truncated && !l.skipped, "new listing parsed");
    Check(strcmp(l.entries[0].name, "2026-12-16.md") == 0 && !l.entries[0].is_dir,
          "new file entry parsed");
    Check(strcmp(l.entries[1].name, "sub") == 0 && l.entries[1].is_dir,
          "new directory entry parsed");

    cal_parse_dir_list(
        "[{\"name\":\"20261216-093012.wav\",\"dir\":false,\"size\":3},"
        "{\"name\":\"d\",\"dir\":true,\"size\":0}]",
        &l);
    Check(l.count == 2 && strcmp(l.entries[0].name, "20261216-093012.wav") == 0 &&
              !l.entries[0].is_dir && l.entries[1].is_dir,
          "old dir-bool listing parsed");

    cal_parse_dir_list("[{\"name\":\"x\",\"type\":\"file\"", &l);
    Check(l.malformed, "truncated listing marked malformed");
    cal_parse_dir_list("not json", &l);
    Check(l.malformed, "non-array listing marked malformed");
    cal_parse_dir_list("[{\"name\":\"\\u0041\",\"type\":\"file\"}]", &l);
    Check(l.count == 0 && l.skipped, "escaped/undecodable name skipped, not fatal");

    char big[8192];
    int32_t at = 0;
    big[at++] = '[';
    for (int32_t i = 0; i < CAL_DIR_MAX + 1; ++i) {
        int n = snprintf(big + at, sizeof(big) - (size_t)at,
                         "%s{\"name\":\"f%02d.md\",\"type\":\"file\",\"size\":1}", i == 0 ? "" : ",",
                         i);
        if (n <= 0 || at + n >= (int32_t)sizeof(big)) {
            break;
        }
        at += n;
    }
    big[at++] = ']';
    big[at] = '\0';
    cal_parse_dir_list(big, &l);
    Check(l.count == CAL_DIR_MAX && l.truncated && !l.malformed,
          "listing beyond CAL_DIR_MAX marks truncation");

    char over[CAL_DIR_NAME_MAX + 8];
    memset(over, 'a', sizeof(over) - 1);
    over[sizeof(over) - 1] = '\0';
    char json[512];
    snprintf(json, sizeof(json), "[{\"name\":\"%s\",\"type\":\"file\"}]", over);
    cal_parse_dir_list(json, &l);
    Check(l.count == 0 && l.skipped, "overlong name skipped with flag");
}

int main(void) {
    TestLeapAndMonthLengths();
    TestWeekdays();
    TestRollover();
    TestEpoch();
    TestGrid();
    TestPublicNames();
    TestSidecarDates();
    TestDirListing();
    printf("test_calendar_core: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
