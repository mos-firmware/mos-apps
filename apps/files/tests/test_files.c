/*
 * Scripted host test for the files app (baseline 97 checks).
 *
 * Build: gcc -I mos/sdk/include -I apps/files apps/files/tests/test_files.c \
 *             apps/files/files_core.c -o test_files
 *
 * P2-02 retarget note: the locked user-area contract replaces the old v1
 * app-private data root with the public `user/` root. Fixtures therefore live
 * under `user/`, viewer paths are public `user/...` paths, row text carries
 * the archive type stamp (`notes/   [DIR]`, `a.txt   [TXT]   11 B`), and the
 * mode button back to user files is labelled `User files`. All 97 original
 * core/navigation/error assertions are otherwise kept with the same checks.
 */
#include "../../../mos/sdk/host/mock_host.h"

#include "../app.c"
#include "files_core.h"

static const char* Status(void) {
    return s_status_label != NULL ? ((MockWidget*)s_status_label)->text : "";
}

static bool StatusIs(const char* expected) {
    bool ok = strcmp(Status(), expected) == 0;
    if (!ok) {
        printf("    expected status \"%s\", got \"%s\"\n", expected, Status());
    }
    return ok;
}

static void CoreChecks(void) {
    file_entry_t entries[8];
    int32_t count = 0;
    char text[32];

    const char* modern =
        "[{\"name\":\"b.txt\",\"dir\":false,\"size\":5},"
        "{\"name\":\"sub\",\"dir\":true,\"size\":0}]";
    MockCheck(files_parse_list(modern, (int32_t)strlen(modern), entries, 8, &count),
              "parse modern dir_list JSON");
    MockCheck(count == 2, "two entries");
    MockCheck(strcmp(entries[0].name, "b.txt") == 0 && !entries[0].dir && entries[0].size == 5,
              "file entry fields");
    MockCheck(strcmp(entries[1].name, "sub") == 0 && entries[1].dir, "dir entry fields");

    const char* legacy = "[{\"name\":\"c\",\"type\":\"dir\",\"size\":0}]";
    MockCheck(files_parse_list(legacy, (int32_t)strlen(legacy), entries, 8, &count),
              "parse legacy dir_list JSON");
    MockCheck(count == 1 && entries[0].dir, "legacy type=dir accepted");

    const char* escaped = "[{\"name\":\"a\\\"b.txt\",\"dir\":false,\"size\":1}]";
    MockCheck(files_parse_list(escaped, (int32_t)strlen(escaped), entries, 8, &count),
              "parse escaped name");
    MockCheck(count == 1 && strcmp(entries[0].name, "a\"b.txt") == 0, "escaped quote decoded");

    MockCheck(!files_parse_list("nope", 4, entries, 8, &count), "reject non-array");

    files_format_size(0, text, sizeof(text));
    MockCheck(strcmp(text, "0 B") == 0, "size 0");
    files_format_size(999, text, sizeof(text));
    MockCheck(strcmp(text, "999 B") == 0, "size 999");
    files_format_size(1000, text, sizeof(text));
    MockCheck(strcmp(text, "1 KB") == 0, "size 1000");
    files_format_size(1536, text, sizeof(text));
    MockCheck(strcmp(text, "1.5 KB") == 0, "size 1536");
    files_format_size(1500000, text, sizeof(text));
    MockCheck(strcmp(text, "1.5 MB") == 0, "size 1.5 MB");

    MockCheck(!files_looks_binary((const uint8_t*)"hello", 5), "text is not binary");
    MockCheck(files_looks_binary((const uint8_t*)"a\0b", 3), "NUL byte means binary");

    char path[32];
    MockCheck(files_path_join(path, sizeof(path), "", "a.txt") &&
                  strcmp(path, "a.txt") == 0,
              "join at root");
    MockCheck(files_path_join(path, sizeof(path), "sub", "b.txt") &&
                  strcmp(path, "sub/b.txt") == 0,
              "join in subdir");
    MockCheck(!files_path_join(path, sizeof(path), "x", ".."), "reject parent segment");
    strcpy(path, "a/b");
    files_path_parent(path);
    MockCheck(strcmp(path, "a") == 0, "parent of a/b");
    files_path_parent(path);
    MockCheck(path[0] == '\0', "parent of a is root");

    file_entry_t list[3];
    strcpy(list[0].name, "b");
    list[0].dir = false;
    strcpy(list[1].name, "z");
    list[1].dir = true;
    strcpy(list[2].name, "a");
    list[2].dir = false;
    files_sort_entries(list, 3);
    MockCheck(list[0].dir && strcmp(list[0].name, "z") == 0, "dirs sort first");
    MockCheck(strcmp(list[1].name, "a") == 0, "files sort by name");
}

static void SetupFs(void) {
    MockFsAddDir("user/notes");
    MockFsAddFile("user/a.txt", "hello world");
    MockFsAddFile("user/bin.dat", "a\x01\x02\x03\x04");
    MockFsAddFile("user/empty.txt", "");
    MockFsAddDir("user/sub");
    static char long_text[1600];
    int32_t at = 0;
    for (int32_t i = 1; i <= 40 && at < (int32_t)sizeof(long_text) - 32; ++i) {
        at += snprintf(long_text + at, sizeof(long_text) - (size_t)at, "line %d\n", (int)i);
    }
    MockFsAddFile("user/sub/b.txt", long_text);
    MockSharedAddFile("books/welcome.txt", "Welcome to the shared library.\nSecond line.");
}

static void RunAt(int32_t width, int32_t height) {
    printf("== files at %dx%d\n", width, height);
    MockInit(width, height, 0, "en-US");
    SetupFs();
    char* argv[1] = {MockArgv0()};
    int rc = mos_app_main(1, argv);
    MockCheck(rc == 0, "mos_app_main returns 0");
    MockCheckBounds(width, height, "every widget fits the screen");
    MockCheck(g_mock_row_count == 5, "five entries listed");
    MockCheck(strncmp(g_mock_rows[0], "notes/", 6) == 0 &&
                  strstr(g_mock_rows[0], "[DIR]") != NULL,
              "dirs sorted first with type stamp");
    MockCheck(strstr(g_mock_rows[2], "a.txt") != NULL, "file row has a name");
    MockCheck(strstr(g_mock_rows[2], "11 B") != NULL, "file row has a size");
    MockCheck(StatusIs("5 items"), "status shows the item count");

    /* A list-level click (no row index) must not act as row 0. The simulator
     * emits one when the empty area of the list is tapped. */
    ((MockWidget*)s_list)->cb(s_list, MOS_EVENT_CLICK, NULL, NULL);
    MockCheck(s_path[0] == '\0' && !s_viewer && g_mock_row_count == 5,
              "list click without a row index is ignored");

    /* Enter a folder and come back. */
    MockTapRow(0);
    MockCheck(strcmp(s_path, "notes") == 0, "entered notes/");
    MockCheck(g_mock_row_count == 0, "empty folder has no rows");
    MockCheck(StatusIs("Empty folder."), "empty folder status");
    MockTap("Up");
    MockCheck(s_path[0] == '\0', "Up returns to the root");
    MockCheck(g_mock_row_count == 5, "root listing restored");

    /* Text viewer. */
    MockTapRow(2); /* a.txt */
    MockCheck(s_viewer, "viewer opened");
    MockCheck(strcmp(s_view_path, "user/a.txt") == 0, "viewer path");
    MockCheck(!s_view_binary, "a.txt is text");
    MockCheck(strstr(Status(), "Page 1") != NULL, "page indicator");

    MockTap("Back");
    MockCheck(!s_viewer, "Back returns to the browser");

    /* Subfolder with a longer file and paging. */
    MockTapRow(1); /* sub/ */
    MockCheck(strcmp(s_path, "sub") == 0, "entered sub/");
    MockTapRow(0); /* b.txt */
    if (s_line_count < 10) {
        printf("    debug: lines=%d len=%d per=%d canvas=%dx%d\n", s_line_count, s_view_len,
               s_lines_per_page, s_canvas_w, s_canvas_h);
    }
    MockCheck(s_viewer && s_line_count >= 10, "long file wrapped into lines");
    int32_t first_page = s_page;
    if (s_page + 1 >= PageCount()) {
        printf("    debug: page=%d pages=%d lines=%d per=%d\n", s_page, PageCount(),
               s_line_count, s_lines_per_page);
    }
    printf("    tap Next -> %d (page %d of %d)\n", (int)MockTap("Next >"), s_page, PageCount());
    MockCheck(s_page == first_page + 1, "Next advances the page");
    MockTap("< Prev");
    MockCheck(s_page == first_page, "Prev goes back");
    MockTap("Back");
    MockTap("Up");
    MockCheck(s_path[0] == '\0', "back at the root");

    /* Binary preview. */
    MockTapRow(3); /* bin.dat */
    MockCheck(s_view_binary, "binary file detected");
    MockCheck(StatusIs("Binary file"), "binary status");
    MockTap("Back");

    /* Storage errors and recovery. */
    MockSetStorage(false);
    MockTap("Refresh");
    MockCheck(StatusIs("SD card not found or not mounted."), "SD error state");
    MockSetStorage(true);
    MockTap("Refresh");
    MockCheck(g_mock_row_count == 5 && StatusIs("5 items"),
              "Refresh recovers after the card returns");

    /* Library: no listing, open by typed path (read-only shared tree). */
    MockTap("Library");
    MockCheck(!s_library || ((MockWidget*)s_list)->visible == false, "list hidden in library mode");
    MockSetText((MockWidget*)s_lib_path, "books/welcome.txt");
    MockTap("Open");
    MockCheck(s_viewer && s_view_shared, "library file opened");
    MockCheck(strstr(Status(), "Page 1") != NULL, "library viewer page indicator");
    MockTap("Back");
    MockCheck(!s_viewer && s_library, "back to the library panel");

    MockSetText((MockWidget*)s_lib_path, "books/missing.txt");
    MockTap("Open");
    MockCheck(strcmp(Status(), "No such file in the shared library.") == 0,
              "missing library file reported");
    MockTap("User files");
    MockCheck(!s_library, "returned to user files");
}

static void RelaunchCheck(void) {
    printf("== files relaunch\n");
    MockInit(684, 1216, 0, "en-US");
    SetupFs();
    char* argv[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "first launch returns 0");
    MockTap("Library");
    MockTap("Open");
    MockCheck(s_viewer && s_library, "first launch leaves the library viewer");

    /* The shell reloads the app with a fresh host, so state must not persist. */
    MockInit(684, 1216, 0, "en-US");
    SetupFs();
    argv[0] = MockArgv0();
    MockCheck(mos_app_main(1, argv) == 0, "relaunch returns 0");
    MockCheck(!s_library && !s_viewer && s_path[0] == '\0',
              "relaunch starts back at the user root");
    MockCheck(g_mock_row_count == 5 && StatusIs("5 items"),
              "relaunch lists the user files again");
}

static void NoStorageCaps(void) {
    printf("== files without MOS_CAP_STORAGE\n");
    MockInit(684, 1216, MOS_CAP_UI | MOS_CAP_FONTS | MOS_CAP_TOUCH, "en-US");
    char* argv[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "app still starts");
    MockCheck(strcmp(Status(), "Storage is not available on this device.") == 0,
              "storage-less host reported");
    MockCheck(g_mock_row_count == 0, "no rows without storage");
}

int main(void) {
    printf("files host test\n");
    CoreChecks();
    RunAt(684, 1216);
    RunAt(800, 480);
    RelaunchCheck();
    NoStorageCaps();
    printf("\n%s (%d failures)\n", MockFailures() == 0 ? "PASS" : "FAIL", MockFailures());
    return MockFailures() == 0 ? 0 : 1;
}
