/* Pure Voice Notes helper tests (names, listing JSON, sidecars, formatting). */
#include <stdio.h>
#include <string.h>

#include "voicenotes_core.h"

static int g_failures;

static void Check(bool ok, const char* what) {
    printf("  [%s] %s\n", ok ? "ok" : "FAIL", what);
    if (!ok) {
        ++g_failures;
    }
}
#define CHECK(cond) Check((cond), #cond)

static voicenotes_datetime_t When(int y, int mo, int d, int h, int mi, int s) {
    voicenotes_datetime_t dt;
    memset(&dt, 0, sizeof(dt));
    dt.valid = true;
    dt.year = y;
    dt.month = mo;
    dt.day = d;
    dt.hour = h;
    dt.minute = mi;
    dt.second = s;
    return dt;
}

static void TestDatesAndNames(void) {
    printf("== dates and names\n");
    voicenotes_datetime_t dt = When(2026, 12, 17, 8, 26, 40);
    CHECK(voicenotes_datetime_valid(&dt));
    CHECK(!voicenotes_datetime_valid(&(voicenotes_datetime_t){0}));
    voicenotes_datetime_t bad = When(2026, 2, 30, 0, 0, 0);
    CHECK(!voicenotes_datetime_valid(&bad));
    voicenotes_datetime_t leap = When(2024, 2, 29, 23, 59, 59);
    CHECK(voicenotes_datetime_valid(&leap));
    voicenotes_datetime_t notleap = When(2025, 2, 29, 0, 0, 0);
    CHECK(!voicenotes_datetime_valid(&notleap));
    voicenotes_datetime_t early = When(1969, 12, 31, 0, 0, 0);
    CHECK(!voicenotes_datetime_valid(&early));
    voicenotes_datetime_t late = When(2100, 1, 1, 0, 0, 0);
    CHECK(!voicenotes_datetime_valid(&late));

    CHECK(voicenotes_date_valid("2026-12-17"));
    CHECK(!voicenotes_date_valid("2026-02-30"));
    CHECK(!voicenotes_date_valid("2026-2-1"));
    CHECK(!voicenotes_date_valid("2026-12-17 "));
    CHECK(!voicenotes_date_valid(""));

    char name[64];
    voicenotes_format_name(&dt, 0, name, sizeof(name));
    CHECK(strcmp(name, "20261217-082640.wav") == 0);
    voicenotes_format_name(&dt, 2, name, sizeof(name));
    CHECK(strcmp(name, "20261217-082640-2.wav") == 0);
    voicenotes_format_name(&dt, 99, name, sizeof(name));
    CHECK(strcmp(name, "20261217-082640-99.wav") == 0);
    voicenotes_format_fallback_name(1, name, sizeof(name));
    CHECK(strcmp(name, "untimed-0001.wav") == 0);
    voicenotes_format_fallback_name(42, name, sizeof(name));
    CHECK(strcmp(name, "untimed-0042.wav") == 0);

    voicenotes_datetime_t parsed;
    bool has_time = false;
    int suffix = -1;
    CHECK(voicenotes_parse_name("20261217-082640.wav", &parsed, &has_time, &suffix) &&
          has_time && suffix == 0 && parsed.year == 2026 && parsed.month == 12 &&
          parsed.day == 17 && parsed.hour == 8 && parsed.minute == 26 && parsed.second == 40);
    CHECK(voicenotes_parse_name("20261217-082640-7.wav", &parsed, &has_time, &suffix) &&
          has_time && suffix == 7);
    CHECK(voicenotes_parse_name("untimed-0042.wav", &parsed, &has_time, &suffix) &&
          !has_time && suffix == 42);
    CHECK(!voicenotes_parse_name("20260230-082640.wav", &parsed, &has_time, &suffix));
    CHECK(!voicenotes_parse_name("20261217-082640-0.wav", &parsed, &has_time, &suffix));
    CHECK(!voicenotes_parse_name("20261217-082640-100.wav", &parsed, &has_time, &suffix));
    CHECK(!voicenotes_parse_name("random.wav", &parsed, &has_time, &suffix));
    CHECK(!voicenotes_parse_name("20261217-082640.wav.pdf", &parsed, &has_time, &suffix));
    CHECK(!voicenotes_parse_name(".wav", &parsed, &has_time, &suffix));
}

static void TestPaths(void) {
    printf("== paths\n");
    CHECK(voicenotes_public_path_ok("user/voicenotes/20261217-082640.wav"));
    CHECK(voicenotes_public_path_ok("user/notes/2026-12-17.md"));
    CHECK(!voicenotes_public_path_ok("user/"));
    CHECK(!voicenotes_public_path_ok("sd/books/x.epub"));
    CHECK(!voicenotes_public_path_ok("user/../x"));
    CHECK(!voicenotes_public_path_ok("user/notes/./x"));
    CHECK(!voicenotes_public_path_ok("user/notes//x"));
    CHECK(!voicenotes_public_path_ok("user/notes\\x"));
    CHECK(!voicenotes_public_path_ok("user/notes/x:y"));
    CHECK(!voicenotes_public_path_ok("user/notes/line\nbreak"));
    CHECK(!voicenotes_public_path_ok("user/notes/"));
    CHECK(!voicenotes_public_path_ok("/user/notes/x"));
    CHECK(!voicenotes_public_path_ok("user/notes/.."));
    CHECK(!voicenotes_public_path_ok("user"));
    CHECK(voicenotes_public_path_ok("user/f"));

    CHECK(voicenotes_path_is_note("user/voicenotes/20261217-082640.wav"));
    CHECK(!voicenotes_path_is_note("user/voicenotes/20261217-082640.json"));
    CHECK(!voicenotes_path_is_note("user/voicenotes/.20261217-082640.wav"));
    CHECK(!voicenotes_path_is_note("user/voicenotes/sub/20261217-082640.wav"));
    CHECK(!voicenotes_path_is_note("user/notes/20261217-082640.wav"));
    CHECK(!voicenotes_path_is_note("user/voicenotes/bad.txt"));
    CHECK(!voicenotes_path_is_note("user/voicenotes/.wav"));

    char rel[64];
    CHECK(voicenotes_user_relative_path("user/notes/2026-12-16.md", rel, sizeof(rel)) &&
          strcmp(rel, "notes/2026-12-16.md") == 0);
    CHECK(!voicenotes_user_relative_path("user/", rel, sizeof(rel)));
    CHECK(!voicenotes_user_relative_path("sd/x", rel, sizeof(rel)));
    CHECK(!voicenotes_user_relative_path("user/notes/2026-12-16.md", rel, 8));

    char path[VOICENOTES_PATH_MAX];
    CHECK(voicenotes_wav_to_sidecar_path("user/voicenotes/20261217-082640.wav", path,
                                         sizeof(path)) &&
          strcmp(path, "user/voicenotes/20261217-082640.json") == 0);
    CHECK(voicenotes_sidecar_temp_path("user/voicenotes/20261217-082640.wav", path,
                                       sizeof(path)) &&
          strcmp(path, "user/voicenotes/.20261217-082640.json.tmp") == 0);
    CHECK(voicenotes_part_path("user/voicenotes/20261217-082640.wav", path, sizeof(path)) &&
          strcmp(path, "user/voicenotes/.20261217-082640.wav.part") == 0);
    CHECK(!voicenotes_wav_to_sidecar_path("user/notes/x.wav", path, sizeof(path)));
}

static void TestFormatting(void) {
    printf("== formatting\n");
    char text[128];
    voicenotes_format_duration(0, text, sizeof(text));
    CHECK(strcmp(text, "0:00") == 0);
    voicenotes_format_duration(61200, text, sizeof(text));
    CHECK(strcmp(text, "1:01") == 0);
    voicenotes_format_duration(1800000, text, sizeof(text));
    CHECK(strcmp(text, "30:00") == 0);
    voicenotes_format_duration(3661000, text, sizeof(text));
    CHECK(strcmp(text, "1:01:01") == 0);
    voicenotes_format_elapsed(12345, 1800000, text, sizeof(text));
    CHECK(strcmp(text, "0:12 / 30:00") == 0);
    voicenotes_format_elapsed(1000, 0, text, sizeof(text));
    CHECK(strcmp(text, "0:01 / 30:00") == 0);
    voicenotes_format_level(0, text, sizeof(text));
    CHECK(strcmp(text, "Level [--------------------] 0%") == 0);
    voicenotes_format_level(32768, text, sizeof(text));
    CHECK(strcmp(text, "Level [####################] 100%") == 0);
    voicenotes_format_level(16384, text, sizeof(text));
    CHECK(strcmp(text, "Level [##########----------] 50%") == 0);
    voicenotes_format_level(40000, text, sizeof(text));
    CHECK(strcmp(text, "Level [####################] 100%") == 0);

    char small[8];
    voicenotes_copy_utf8(small, sizeof(small), "a\xC3\xA9z");
    CHECK(strcmp(small, "a\xC3\xA9z") == 0);
    char cut[3];
    voicenotes_copy_utf8(cut, sizeof(cut), "a\xC3\xA9z");
    CHECK(strcmp(cut, "a") == 0);
    char cut2[4];
    voicenotes_copy_utf8(cut2, sizeof(cut2), "a\xC3\xA9z");
    CHECK(strcmp(cut2, "a\xC3\xA9") == 0);
    char line[32];
    voicenotes_copy_line(line, sizeof(line), "one\ntwo\tthree");
    CHECK(strcmp(line, "one two three") == 0);

    voicenotes_entry_t e;
    memset(&e, 0, sizeof(e));
    snprintf(e.name, sizeof(e.name), "20261217-082640.wav");
    snprintf(e.title, sizeof(e.title), "Quote");
    snprintf(e.date_text, sizeof(e.date_text), "2026-12-17 08:26");
    e.has_date = true;
    e.has_duration = true;
    e.duration_ms = 12000;
    voicenotes_format_row(&e, false, text, sizeof(text));
    CHECK(strcmp(text, "2026-12-17 08:26  Quote  0:12") == 0);
    voicenotes_format_row(&e, true, text, sizeof(text));
    CHECK(strcmp(text, "> 2026-12-17 08:26  Quote  0:12") == 0);
    memset(&e, 0, sizeof(e));
    snprintf(e.title, sizeof(e.title), "Notes");
    voicenotes_format_row(&e, false, text, sizeof(text));
    CHECK(strcmp(text, "date unknown  Notes  duration unknown") == 0);
    char tiny[40];
    memset(&e, 0, sizeof(e));
    snprintf(e.title, sizeof(e.title), "abcdefghijklmnopqrstuvwxyz");
    e.has_date = true;
    snprintf(e.date_text, sizeof(e.date_text), "2026-01-01 00:00");
    e.has_duration = true;
    e.duration_ms = 1000;
    voicenotes_format_row(&e, false, tiny, sizeof(tiny));
    CHECK(strlen(tiny) < sizeof(tiny));
}

static void TestDirList(void) {
    printf("== directory listing\n");
    voicenotes_entry_t entries[VOICENOTES_MAX_ENTRIES];
    voicenotes_list_parse_t r = voicenotes_parse_dir_list("[]", entries, 8);
    CHECK(r.valid && r.count == 0 && !r.skipped);

    const char* json =
        "[{\"name\":\"20261216-093012.wav\",\"type\":\"file\",\"size\":10},"
        "{\"name\":\"20261216-093012.json\",\"type\":\"file\",\"size\":20},"
        "{\"name\":\"20261215-080000.wav\",\"dir\":false,\"size\":10},"
        "{\"name\":\"dir.wav\",\"dir\":true,\"size\":0},"
        "{\"name\":\".hidden.wav\",\"type\":\"file\",\"size\":1},"
        "{\"name\":\".20261216-093012.wav.part\",\"type\":\"file\",\"size\":1},"
        "{\"name\":\"readme.txt\",\"type\":\"file\",\"size\":1},"
        "{\"name\":\"untimed-0002.wav\",\"type\":\"file\",\"size\":1}]";
    r = voicenotes_parse_dir_list(json, entries, 8);
    CHECK(r.valid && r.count == 3 && !r.skipped);
    CHECK(strcmp(entries[0].name, "20261216-093012.wav") == 0);
    CHECK(strcmp(entries[0].path, "user/voicenotes/20261216-093012.wav") == 0);
    CHECK(strcmp(entries[0].title, "20261216-093012") == 0);
    CHECK(entries[0].has_date && strcmp(entries[0].date_text, "2026-12-16 09:30") == 0);
    CHECK(entries[0].has_name_time && entries[0].sort_key > 0);
    CHECK(strcmp(entries[1].name, "20261215-080000.wav") == 0);
    CHECK(entries[1].has_date && strcmp(entries[1].date_text, "2026-12-15 08:00") == 0);
    CHECK(!entries[2].has_name_time && entries[2].sort_suffix == 2);
    voicenotes_sort_entries(entries, r.count);
    CHECK(strcmp(entries[0].name, "20261216-093012.wav") == 0);
    CHECK(strcmp(entries[1].name, "20261215-080000.wav") == 0);
    CHECK(strcmp(entries[2].name, "untimed-0002.wav") == 0);

    const char* spaced =
        "[ {\"name\" : \"20261217-101112-2.wav\", \"type\" : \"file\", \"size\" : 5} ]";
    r = voicenotes_parse_dir_list(spaced, entries, 1);
    CHECK(r.valid && r.count == 1 && entries[0].sort_suffix == 2);
    CHECK(voicenotes_list_has_name(json, "20261215-080000.wav"));
    CHECK(voicenotes_list_has_name(json, "dir.wav"));
    CHECK(!voicenotes_list_has_name(json, "missing.wav"));
    CHECK(voicenotes_list_has_name(spaced, "20261217-101112-2.wav"));

    r = voicenotes_parse_dir_list("[{\"name\":\"x.wav\"", entries, 8);
    CHECK(!r.valid);
    r = voicenotes_parse_dir_list("not json", entries, 8);
    CHECK(!r.valid);
    r = voicenotes_parse_dir_list(
        "[{\"name\":\"20261217-101112.wav\",\"type\":\"file\"},"
        "{\"name\":\"20261217-101111.wav\",\"type\":\"file\"}]",
        entries, 1);
    CHECK(r.valid && r.count == 1 && r.skipped);

    /* Capacity/overflow and malformed UTF-8 names are not listed. */
    r = voicenotes_parse_dir_list(
        "[{\"name\":\"20261217-101112-1.wav\",\"type\":\"file\"},"
        "{\"name\":\"20261217-101112-2.wav\",\"type\":\"file\"}]",
        entries, 2);
    CHECK(r.valid && r.count == 2 && entries[0].sort_suffix == 1);
}

static void TestSidecar(void) {
    printf("== sidecar\n");
    voicenotes_sidecar_t sc;
    voicenotes_sidecar_init(&sc);
    CHECK(sc.version == 1);
    sc.has_title = true;
    snprintf(sc.title, sizeof(sc.title), "A \"quote\" \\ line\nnext \xC3\xA9");
    sc.has_duration = true;
    sc.duration_ms = 42000;
    sc.has_date = true;
    snprintf(sc.date, sizeof(sc.date), "2026-12-16");
    snprintf(sc.note, sizeof(sc.note), "notes/2026-12-16.md");
    snprintf(sc.book_id, sizeof(sc.book_id), "dune-01");
    sc.has_chapter = true;
    sc.chapter = 3;
    snprintf(sc.quote, sizeof(sc.quote), "Selected passage with \xE4\xBD\xA0.");
    char json[VOICENOTES_SIDECAR_MAX];
    CHECK(voicenotes_sidecar_json(&sc, json, sizeof(json)));
    CHECK(strstr(json, "\"version\":1") != NULL);
    CHECK(strstr(json, "\"duration_ms\":42000") != NULL);
    CHECK(strstr(json, "\"book_id\":\"dune-01\"") != NULL);
    CHECK(strstr(json, "\"chapter\":3") != NULL);
    CHECK(strstr(json, "\"note\":\"notes/2026-12-16.md\"") != NULL);
    CHECK(strstr(json, "A \\\"quote\\\"") != NULL);
    CHECK(strstr(json, "\\u000a") != NULL);
    voicenotes_sidecar_t parsed;
    CHECK(voicenotes_parse_sidecar(json, strlen(json), &parsed));
    CHECK(parsed.version == 1 && parsed.has_title && parsed.has_duration &&
          parsed.duration_ms == 42000 && parsed.has_date && parsed.has_chapter &&
          parsed.chapter == 3);
    CHECK(strcmp(parsed.title, sc.title) == 0);
    CHECK(strcmp(parsed.quote, sc.quote) == 0);
    CHECK(strcmp(parsed.note, sc.note) == 0);
    CHECK(strcmp(parsed.book_id, sc.book_id) == 0);
    CHECK(strcmp(parsed.date, sc.date) == 0);

    const char* extra =
        " { \"unknown\" : {\"a\":[1,2,3]}, \"version\" : 1, "
        "\"title\" : \"\\u4f60\\u597d\", \"duration_ms\" : 0, \"date\" : \"2026-02-30\", "
        "\"chapter\" : 0 } ";
    CHECK(voicenotes_parse_sidecar(extra, strlen(extra), &parsed));
    CHECK(parsed.version == 1 && parsed.has_title && parsed.has_duration &&
          parsed.duration_ms == 0 && !parsed.has_date && parsed.has_chapter &&
          parsed.chapter == 0);
    CHECK(strcmp(parsed.title, "\xE4\xBD\xA0\xE5\xA5\xBD") == 0);

    const char* wrong_version = "{\"version\":2,\"title\":\"x\"}";
    CHECK(!voicenotes_parse_sidecar(wrong_version, strlen(wrong_version), &parsed));
    const char* no_version = "{\"title\":\"Old\"}";
    CHECK(voicenotes_parse_sidecar(no_version, strlen(no_version), &parsed) &&
          parsed.version == 1);
    const char* bom = "\xEF\xBB\xBF{\"version\":1,\"title\":\"BOM\"}";
    CHECK(voicenotes_parse_sidecar(bom, strlen(bom), &parsed) && parsed.has_title &&
          strcmp(parsed.title, "BOM") == 0);
    const char* bad_type = "{\"title\":5}";
    CHECK(!voicenotes_parse_sidecar(bad_type, strlen(bad_type), &parsed));
    const char* cut = "{\"title\":\"unterminated}";
    CHECK(!voicenotes_parse_sidecar(cut, strlen(cut), &parsed));
    CHECK(!voicenotes_parse_sidecar("[]", 2, &parsed));
    CHECK(!voicenotes_parse_sidecar("{\"title\":\"x\"} trailing", 21, &parsed));
    const char* negative = "{\"duration_ms\":-1}";
    CHECK(!voicenotes_parse_sidecar(negative, strlen(negative), &parsed));

    /* Effective title/date/duration applied to a listed entry. */
    voicenotes_entry_t entries[1];
    voicenotes_list_parse_t r = voicenotes_parse_dir_list(
        "[{\"name\":\"20261216-093012.wav\",\"type\":\"file\"}]", entries, 1);
    CHECK(r.valid && r.count == 1);
    voicenotes_sidecar_init(&sc);
    sc.has_title = true;
    snprintf(sc.title, sizeof(sc.title), "Thought on chapter 3");
    sc.has_duration = true;
    sc.duration_ms = 42000;
    sc.has_date = true;
    snprintf(sc.date, sizeof(sc.date), "2026-12-15");
    voicenotes_apply_sidecar(&entries[0], &sc);
    CHECK(strcmp(entries[0].title, "Thought on chapter 3") == 0);
    CHECK(entries[0].has_duration && entries[0].duration_ms == 42000);
    CHECK(entries[0].has_date && strcmp(entries[0].date_text, "2026-12-15") == 0);
    CHECK(entries[0].has_name_time); /* sorting still uses the filename timestamp */
    voicenotes_sidecar_init(&sc);
    sc.has_date = true;
    snprintf(sc.date, sizeof(sc.date), "2026-12-14");
    sc.has_title = true;
    sc.title[0] = '\0';
    voicenotes_apply_sidecar(&entries[0], &sc);
    CHECK(strcmp(entries[0].title, "Thought on chapter 3") == 0);

    char tiny[8];
    CHECK(!voicenotes_sidecar_json(&sc, tiny, sizeof(tiny)));
}

int main(void) {
    TestDatesAndNames();
    TestPaths();
    TestFormatting();
    TestDirList();
    TestSidecar();
    if (g_failures != 0) {
        printf("voicenotes_core: FAIL %d\n", g_failures);
        return 1;
    }
    printf("voicenotes_core: PASS\n");
    return 0;
}
