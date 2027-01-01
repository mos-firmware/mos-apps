/*
 * P2-02 archive/card-catalogue companion suite for apps/files.
 *
 * Exercises path containment, catalogue helpers, real app callbacks for
 * browsing/viewing/paging, typed open intents (payload + stale owner
 * lifetime + unavailable/text fallback), confirmed user/ mutations with
 * cancel-no-IO, success/denied/IO failures, read-only shared library,
 * permission/storage/short-IO/short-API paths, empty folder, Close and both
 * portrait and landscape layouts. All host IO is the scripted mock host.
 */
#include "../../../mos/sdk/host/mock_host.h"

#include "../app.c"
#include "files_core.h"

static const char* StatusA(void) {
    return s_status_label != NULL ? ((MockWidget*)s_status_label)->text : "";
}

static bool StatusIsA(const char* expected) {
    bool ok = strcmp(StatusA(), expected) == 0;
    if (!ok) {
        printf("    expected status \"%s\", got \"%s\"\n", expected, StatusA());
    }
    return ok;
}

static bool StatusHas(const char* part) {
    bool ok = strstr(StatusA(), part) != NULL;
    if (!ok) {
        printf("    expected status to contain \"%s\", got \"%s\"\n", part, StatusA());
    }
    return ok;
}

static const char* WidgetText(void* widget) {
    return widget != NULL ? ((MockWidget*)widget)->text : "";
}

/* --------------------------------------------------------- spy/fault hooks */

static int32_t s_rename_calls;
static int32_t s_create_calls;
static int32_t s_remove_calls;
static int32_t s_shared_calls;
static int32_t s_read_calls;
static char s_last_from[128];
static char s_last_to[128];
static char s_last_removed[128];

static mos_result_t SpyRename(void* host, const char* from, const char* to) {
    ++s_rename_calls;
    snprintf(s_last_from, sizeof(s_last_from), "%s", from != NULL ? from : "");
    snprintf(s_last_to, sizeof(s_last_to), "%s", to != NULL ? to : "");
    return MockFileRename(host, from, to);
}

static mos_result_t FailRenameIO(void* host, const char* from, const char* to) {
    (void)host;
    (void)from;
    (void)to;
    ++s_rename_calls;
    return MOS_ERR_IO;
}

static mos_result_t DenyRename(void* host, const char* from, const char* to) {
    (void)host;
    (void)from;
    (void)to;
    ++s_rename_calls;
    return MOS_ERR_DENIED;
}

static int32_t SpyCreate(void* host, const char* path) {
    (void)host;
    ++s_create_calls;
    MockFsAddDir(path);
    return MOS_OK;
}

static int32_t FailCreateDenied(void* host, const char* path) {
    (void)host;
    (void)path;
    ++s_create_calls;
    return MOS_ERR_DENIED;
}

static mos_result_t SpyRemove(void* host, const char* path) {
    (void)host;
    ++s_remove_calls;
    snprintf(s_last_removed, sizeof(s_last_removed), "%s", path != NULL ? path : "");
    return MockFileRemove(host, path);
}

static mos_result_t FailRemoveIO(void* host, const char* path) {
    (void)host;
    (void)path;
    ++s_remove_calls;
    return MOS_ERR_IO;
}

static int32_t DeniedDirList(void* host, const char* path, void* out, uint32_t max_bytes) {
    (void)host;
    (void)path;
    (void)out;
    (void)max_bytes;
    return MOS_ERR_DENIED;
}

static int32_t DirListMissing(void* host, const char* path, void* out, uint32_t max_bytes) {
    if (path != NULL && strcmp(path, "user/missing") == 0) {
        return MOS_ERR_IO;
    }
    return MockDirList(host, path, out, max_bytes);
}

static int32_t ShortIORead(void* host, void* file, void* buffer, uint32_t bytes) {
    (void)host;
    (void)file;
    ++s_read_calls;
    if (s_read_calls == 1) {
        uint32_t n = bytes < 4096 ? bytes : 4096;
        memset(buffer, 'a', n);
        return (int32_t)n;
    }
    return MOS_ERR_IO;
}

static mos_result_t SpySharedReadAt(void* host, const char* path, int64_t offset, void* buffer,
                                    uint32_t bytes, uint32_t* read) {
    ++s_shared_calls;
    return MockSharedReadAt(host, path, offset, buffer, bytes, read);
}

static void ResetSpies(void) {
    s_rename_calls = 0;
    s_create_calls = 0;
    s_remove_calls = 0;
    s_shared_calls = 0;
    s_read_calls = 0;
    s_last_from[0] = '\0';
    s_last_to[0] = '\0';
    s_last_removed[0] = '\0';
}

static void InstallMutationSpies(void) {
    ResetSpies();
    g_mock_api.file_rename = SpyRename;
    g_mock_api.dir_create = SpyCreate;
    g_mock_api.file_remove = SpyRemove;
}

/* --------------------------------------------------------------- core */

static void CoreArchiveChecks(void) {
    printf("== core containment/catalogue checks\n");
    MockCheck(files_valid_utf8("plain"), "valid utf8 ascii");
    MockCheck(files_valid_utf8("笔记.md"), "valid utf8 cjk");
    MockCheck(!files_valid_utf8("bad\xff"), "invalid utf8 rejected");

    MockCheck(files_name_valid("a.txt", false), "name valid");
    MockCheck(files_name_valid("笔记.md", true), "utf8 name valid");
    MockCheck(files_name_valid("my note.md", true), "space name valid");
    MockCheck(!files_name_valid("", true), "empty name rejected");
    MockCheck(!files_name_valid(".", true) && !files_name_valid("..", true), "dot names rejected");
    MockCheck(!files_name_valid("a/b", true) && !files_name_valid("a\\b", true),
              "separator names rejected");
    MockCheck(!files_name_valid("a:b", true) && !files_name_valid("a*b", true), "colon/star rejected");
    MockCheck(!files_name_valid("a?b", true) && !files_name_valid("a\"b", true), "query/quote rejected");
    MockCheck(!files_name_valid("a<b", true) && !files_name_valid("a>b", true) &&
                  !files_name_valid("a|b", true),
              "angle/pipe rejected");
    MockCheck(!files_name_valid("a\x01b", true), "control byte rejected");
    MockCheck(files_name_valid(".hidden", true) && !files_name_valid(".hidden", false),
              "hidden only when allowed");
    MockCheck(!files_name_valid("x.tmp", false) && !files_name_valid("x.part", false) &&
                  !files_name_valid("x.mosrep.y", false),
              "owned temp/journal names rejected");
    char huge[80];
    memset(huge, 'a', sizeof(huge) - 1);
    huge[sizeof(huge) - 1] = '\0';
    MockCheck(!files_name_valid(huge, true), "over-long name rejected");
    MockCheck(files_ui_name_ok("notes.md") && !files_ui_name_ok(".secret") &&
                  !files_ui_name_ok("a.tmp"),
              "ui name filter skips hidden/temp");

    MockCheck(files_user_path_valid("user/notes/a.md", false), "user path valid");
    MockCheck(files_user_path_valid("user/笔记/2026-12-16.md", false), "utf8 user path valid");
    MockCheck(files_user_path_valid("user/notes/my note.md", false), "space user path valid");
    MockCheck(!files_user_path_valid("notes/a.md", false), "missing user root rejected");
    MockCheck(!files_user_path_valid("user/", false) && !files_user_path_valid("user", false),
              "empty user path rejected");
    MockCheck(!files_user_path_valid("user//a", false), "empty segment rejected");
    MockCheck(!files_user_path_valid("user/../a", false), "traversal rejected");
    MockCheck(!files_user_path_valid("user/a/", false), "trailing slash rejected");
    MockCheck(!files_user_path_valid("/user/a", false), "absolute path rejected");
    MockCheck(!files_user_path_valid("sd/a", false) && !files_user_path_valid("apps/files/x", false),
              "private/sd roots rejected");
    MockCheck(!files_user_path_valid("user/a\\b", false) &&
                  !files_user_path_valid("user/a:b", false) &&
                  !files_user_path_valid("user/a\x01b", false),
              "backslash/colon/control user path rejected");
    MockCheck(!files_user_path_valid("user/.hidden", false), "hidden user path rejected");
    char longpath[230];
    memset(longpath, 'a', sizeof(longpath) - 1);
    longpath[0] = 'u';
    longpath[1] = 's';
    longpath[2] = 'e';
    longpath[3] = 'r';
    longpath[4] = '/';
    longpath[sizeof(longpath) - 1] = '\0';
    MockCheck(!files_user_path_valid(longpath, true), "over-200 user path rejected");

    char path[FILE_PATH_MAX + 8];
    MockCheck(files_user_join(path, sizeof(path), "notes", "a.md") &&
                  strcmp(path, "user/notes/a.md") == 0,
              "join user path in folder");
    MockCheck(files_user_join(path, sizeof(path), "", "a.md") &&
                  strcmp(path, "user/a.md") == 0,
              "join user path at root");
    MockCheck(files_user_join(path, sizeof(path), "笔记", "我的 笔记.md") &&
                  strcmp(path, "user/笔记/我的 笔记.md") == 0,
              "join utf8/space user path");
    MockCheck(!files_user_join(path, sizeof(path), "../x", "a.md"), "join rejects traversal dir");
    MockCheck(!files_user_join(path, sizeof(path), "/sd", "a.md"), "join rejects absolute dir");
    MockCheck(!files_user_join(path, sizeof(path), "sd/..", "a.md"), "join rejects sd escape");
    MockCheck(!files_user_join(path, sizeof(path), "a\\b", "a.md"), "join rejects backslash dir");
    MockCheck(!files_user_join(path, sizeof(path), "a:b", "a.md"), "join rejects colon dir");
    MockCheck(!files_user_join(path, sizeof(path), "", ".."), "join rejects parent name");
    MockCheck(!files_user_join(path, sizeof(path), "", "a/b"), "join rejects slash name");
    MockCheck(!files_user_join(path, sizeof(path), "", ".hidden"), "join rejects hidden name");
    MockCheck(!files_user_join(path, sizeof(path), "", "x.tmp"), "join rejects temp name");
    MockCheck(files_rel_join(path, sizeof(path), "", "a.txt") && strcmp(path, "a.txt") == 0,
              "rel join at root");
    MockCheck(files_rel_join(path, sizeof(path), "notes", "a.txt") &&
                  strcmp(path, "notes/a.txt") == 0,
              "rel join in folder");

    char dir[FILE_PATH_MAX + 1];
    MockCheck(files_normalize_user_dir("", dir, sizeof(dir)) && dir[0] == '\0',
              "empty destination is user root");
    MockCheck(files_normalize_user_dir("user", dir, sizeof(dir)) && dir[0] == '\0',
              "user is destination root");
    MockCheck(files_normalize_user_dir("user/", dir, sizeof(dir)) && dir[0] == '\0',
              "user/ is destination root");
    MockCheck(files_normalize_user_dir("archive", dir, sizeof(dir)) &&
                  strcmp(dir, "archive") == 0,
              "relative destination accepted");
    MockCheck(files_normalize_user_dir("user/notes/sub", dir, sizeof(dir)) &&
                  strcmp(dir, "notes/sub") == 0,
              "user/ destination prefix normalized");
    MockCheck(!files_normalize_user_dir("/sd", dir, sizeof(dir)), "dest rejects absolute");
    MockCheck(!files_normalize_user_dir("../x", dir, sizeof(dir)), "dest rejects traversal");
    MockCheck(!files_normalize_user_dir("user/../x", dir, sizeof(dir)), "dest rejects prefixed traversal");
    MockCheck(!files_normalize_user_dir("notes/", dir, sizeof(dir)), "dest rejects trailing slash");
    MockCheck(!files_normalize_user_dir("a\\b", dir, sizeof(dir)), "dest rejects backslash");
    MockCheck(!files_normalize_user_dir("a:b", dir, sizeof(dir)), "dest rejects colon");
    MockCheck(!files_normalize_user_dir("user//x", dir, sizeof(dir)), "dest rejects empty segment");
    MockCheck(!files_normalize_user_dir("a\x01" "b", dir, sizeof(dir)), "dest rejects control");

    MockCheck(files_shared_path_valid("books/welcome.txt", false), "shared path valid");
    MockCheck(files_shared_path_valid("library/笔记.txt", false), "shared utf8 path valid");
    MockCheck(!files_shared_path_valid("", false) && !files_shared_path_valid("/books", false),
              "shared empty/absolute rejected");
    MockCheck(!files_shared_path_valid("books/", false) && !files_shared_path_valid("books//x", false),
              "shared trailing/empty segment rejected");
    MockCheck(!files_shared_path_valid("../books", false) &&
                  !files_shared_path_valid("books/../x", false),
              "shared traversal rejected");
    MockCheck(!files_shared_path_valid("a\\b", false) && !files_shared_path_valid("a:b", false) &&
                  !files_shared_path_valid(".hidden", false),
              "shared forbidden chars rejected");
    MockCheck(files_name_ci_equal("A.txt", "a.TXT") && !files_name_ci_equal("a", "ab"),
              "case-insensitive collision compare");

    char stamp[8];
    files_type_stamp("notes/x.md", false, stamp, sizeof(stamp));
    MockCheck(strcmp(stamp, "NOTE") == 0, "stamp note");
    files_type_stamp("sub", true, stamp, sizeof(stamp));
    MockCheck(strcmp(stamp, "DIR") == 0, "stamp dir");
    files_type_stamp("a.TXT", false, stamp, sizeof(stamp));
    MockCheck(strcmp(stamp, "TXT") == 0, "stamp txt");
    files_type_stamp("a.epub", false, stamp, sizeof(stamp));
    MockCheck(strcmp(stamp, "BOOK") == 0, "stamp book");
    files_type_stamp("a.mp3", false, stamp, sizeof(stamp));
    MockCheck(strcmp(stamp, "AUDIO") == 0, "stamp audio");
    files_type_stamp("a.wav", false, stamp, sizeof(stamp));
    MockCheck(strcmp(stamp, "VOICE") == 0, "stamp voice");
    files_type_stamp("a.json", false, stamp, sizeof(stamp));
    MockCheck(strcmp(stamp, "JSON") == 0, "stamp json");
    files_type_stamp("a.vcf", false, stamp, sizeof(stamp));
    MockCheck(strcmp(stamp, "CARD") == 0, "stamp card");
    files_type_stamp("a.csv", false, stamp, sizeof(stamp));
    MockCheck(strcmp(stamp, "DATA") == 0, "stamp data");
    files_type_stamp("a.pdf", false, stamp, sizeof(stamp));
    MockCheck(strcmp(stamp, "PDF") == 0, "stamp pdf");
    files_type_stamp("a.dat", false, stamp, sizeof(stamp));
    MockCheck(strcmp(stamp, "FILE") == 0, "stamp unknown");

    char small[32];
    files_ellipsize_utf8("short.md", small, sizeof(small), 20);
    MockCheck(strcmp(small, "short.md") == 0, "ellipsize keeps short");
    files_ellipsize_utf8("a-very-long-file-name-for-the-card.md", small, sizeof(small), 16);
    MockCheck(strlen(small) <= (size_t)16 && strstr(small, "...") != NULL,
              "ellipsize truncates");
    files_ellipsize_utf8("笔记笔记笔记笔记笔记笔记", small, sizeof(small), 12);
    MockCheck(files_valid_utf8(small) && strstr(small, "...") != NULL,
              "ellipsize keeps utf8 valid");

    char crumb[80];
    files_breadcrumb(crumb, sizeof(crumb), "user:/", "notes");
    MockCheck(strcmp(crumb, "user:/notes") == 0, "breadcrumb short");
    files_breadcrumb(crumb, sizeof(crumb), "user:/",
                     "very/long/path/with/many/segments/and/a/final-note-name-that-matters.md");
    MockCheck(strlen(crumb) <= (size_t)64 && strstr(crumb, "final-note-name") != NULL &&
                  strncmp(crumb, "user:/", 6) == 0,
              "breadcrumb keeps tail and root bounded");

    MockCheck(files_page_hit(10, 10, 100, 100) == -1, "page hit left");
    MockCheck(files_page_hit(60, 10, 100, 100) == 1, "page hit right");
    MockCheck(files_page_hit(-1, 10, 100, 100) == 0 && files_page_hit(100, 10, 100, 100) == 0 &&
                  files_page_hit(10, -1, 100, 100) == 0 && files_page_hit(10, 100, 100, 100) == 0,
              "page hit outside ignored");
    MockCheck(files_page_hit(10, 10, 0, 100) == 0, "page hit degenerate size ignored");

    MockCheck(files_open_route("user/notes/a.md") == FILE_OPEN_NOTE, "route note");
    MockCheck(files_open_route("user/books/a.txt") == FILE_OPEN_BOOK, "route book txt");
    MockCheck(files_open_route("user/books/a.epub") == FILE_OPEN_BOOK, "route book epub");
    MockCheck(files_open_route("user/sub/a.txt") == FILE_OPEN_TEXT, "route generic txt");
    MockCheck(files_open_route("user/music/a.mp3") == FILE_OPEN_AUDIO, "route audio mp3");
    MockCheck(files_open_route("user/voicenotes/a.wav") == FILE_OPEN_AUDIO, "route audio wav");
    MockCheck(files_open_route("user/a.DAT") == FILE_OPEN_TEXT, "route generic dat");
    MockCheck(files_open_route("user/notes/README.MD") == FILE_OPEN_NOTE, "route case-insensitive md");

    const char* with_bad =
        "[{\"name\":\"good.txt\",\"dir\":false,\"size\":1},"
        "{\"name\":\"\",\"dir\":false,\"size\":0},"
        "{\"dir\":true,\"size\":0}]";
    file_entry_t entries[4];
    int32_t count = 0;
    int32_t skipped = 0;
    MockCheck(files_parse_list_ex(with_bad, (int32_t)strlen(with_bad), entries, 4, &count,
                                  &skipped) &&
                  count == 1 && skipped == 2,
              "malformed entries skipped and counted");
    char over_json[180];
    char over_name[76];
    memset(over_name, 'n', sizeof(over_name) - 1);
    over_name[sizeof(over_name) - 1] = '\0';
    snprintf(over_json, sizeof(over_json), "[{\"name\":\"%s\",\"dir\":false,\"size\":1}]",
             over_name);
    MockCheck(files_parse_list_ex(over_json, (int32_t)strlen(over_json), entries, 4, &count,
                                  &skipped) &&
                  count == 0 && skipped == 1,
              "over-long entry skipped");
}

/* ---------------------------------------------------- browse/view/input */

static void SetupBrowseFs(void) {
    MockFsAddDir("user/notes");
    static char long_text[1600];
    int32_t at = 0;
    for (int32_t i = 1; i <= 40 && at < (int32_t)sizeof(long_text) - 32; ++i) {
        at += snprintf(long_text + at, sizeof(long_text) - (size_t)at, "line %d\n", (int)i);
    }
    MockFsAddFile("user/long.txt", long_text);
    MockFsAddFile("user/readme.txt", "Plain readme");
    MockFsAddFile("user/.hidden", "hidden");
    MockFsAddFile("user/note.tmp", "temp");
    MockSharedAddFile("books/welcome.txt", "Shared library text.");
}

static void BrowseFlowsAt(int32_t width, int32_t height) {
    printf("== browse/view/input at %dx%d\n", width, height);
    MockInit(width, height, 0, "en-US");
    SetupBrowseFs();
    char* argv[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "browse app starts");
    MockCheckBounds(width, height, "browse widgets fit");
    MockCheck(g_mock_row_count == 3, "hidden/temp skipped, three visible");
    MockCheck(strstr(g_mock_rows[0], "notes/") != NULL && strstr(g_mock_rows[0], "[DIR]") != NULL,
              "folder row stamped");
    MockCheck(strstr(g_mock_rows[1], "long.txt") != NULL &&
                  strstr(g_mock_rows[1], "[TXT]") != NULL,
              "text row stamped");
    MockCheck(StatusHas("3 items") && StatusHas("2 skipped"), "skipped warning in status");

    /* Empty-area tap regression in manage mode too. */
    MockTap("Manage");
    ((MockWidget*)s_list)->cb(s_list, MOS_EVENT_CLICK, NULL, NULL);
    MockCheck(!s_viewer && s_screen == SCREEN_BROWSE && strcmp(s_path, "") == 0,
              "empty list click ignored in manage mode");
    MockTap("Manage");

    /* Text reading page and canvas touch hit/outside-page input. */
    MockTapRow(1); /* long.txt: plain in-app text route */
    MockCheck(s_viewer && strcmp(s_view_path, "user/long.txt") == 0,
              "plain text opens internal page without intent");
    MockCheck(g_mock_intent_next_id == 0, "plain text did not submit an intent");
    MockCheck(s_screen == SCREEN_VIEW && PageCount() > 1, "long text has pages");
    MockCheck(StatusHas("Page 1"), "page chrome shown");
    int32_t p0 = s_page;
    MockTouch(s_canvas, s_canvas_w / 2 + 2, s_canvas_h / 2, MOS_TOUCH_UP);
    MockCheck(s_page == p0 + 1, "right-half canvas tap advances page");
    MockTouch(s_canvas, s_canvas_w / 4, s_canvas_h / 2, MOS_TOUCH_UP);
    MockCheck(s_page == p0, "left-half canvas tap goes back");
    MockTouch(s_canvas, -5, s_canvas_h / 2, MOS_TOUCH_UP);
    MockTouch(s_canvas, s_canvas_w, s_canvas_h / 2, MOS_TOUCH_UP);
    MockTouch(s_canvas, s_canvas_w / 2, s_canvas_h, MOS_TOUCH_UP);
    MockTouch(s_canvas, s_canvas_w - 2, s_canvas_h / 2, MOS_TOUCH_DOWN);
    MockTouch(s_canvas, s_canvas_w - 2, s_canvas_h / 2, MOS_TOUCH_MOVE);
    MockCheck(s_page == p0, "outside-page and down/move touches ignored");
    MockTap("Next >");
    MockCheck(s_page == p0 + 1, "Next button advances");
    MockTap("< Prev");
    MockCheck(s_page == p0, "Prev button returns");
    MockTap("Back");
    MockCheck(!s_viewer && s_screen == SCREEN_BROWSE &&
                  strcmp(s_path, "") == 0,
              "Back restores browser location");
    MockCheck(g_mock_row_count == 3 && StatusHas("3 items"), "browser listing restored");

    /* Folder enter/empty/up and binary safety. */
    MockTapRow(0); /* notes/ */
    MockCheck(strcmp(s_path, "notes") == 0 && g_mock_row_count == 0 &&
                  StatusIsA("Empty folder."),
              "empty folder explicit");
    MockTap("Up");
    MockCheck(strcmp(s_path, "") == 0, "Up returns to user root");
    MockFsAddFile("user/blob.bin", "a\x01\x02\x03\x04");
    MockTap("Refresh");
    MockCheck(g_mock_row_count == 4, "bin file appears after refresh");
    MockTapRow(1); /* blob.bin (sorted after notes/ dir) */
    MockCheck(s_viewer && s_view_binary && StatusIsA("Binary file"),
              "binary file not rendered as text");
    MockTap("Back");

    /* Close works. */
    MockTap("Close");
    MockCheck(g_mock_exit_code == 0, "Close exits cleanly");
}

/* ---------------------------------------------------- typed intents */

static void IntentFlows(void) {
    printf("== typed intents and fallbacks\n");
    MockInit(684, 1216, 0, "en-US");
    MockFsAddDir("user/books");
    MockFsAddDir("user/music");
    MockFsAddDir("user/notes");
    MockFsAddFile("user/books/book.epub", "epub bytes");
    MockFsAddFile("user/books/sample.txt", "Book sample text");
    MockFsAddFile("user/music/song.mp3", "ID3 mp3");
    MockFsAddFile("user/notes/todo.md", "# Todo\nRemember this");
    MockFsAddFile("user/readme.txt", "Root text");
    char* argv[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "intent app starts");
    MockCheck(g_mock_row_count == 4, "intent fixture rows");

    MockTapRow(3); /* readme.txt plain */
    MockCheck(s_viewer && g_mock_intent_next_id == 0, "plain root text opens internally");
    MockTap("Back");

    /* Note pending payload and stale owner-id handling. */
    MockTapRow(2); /* notes/ */
    MockCheck(strcmp(s_path, "notes") == 0, "entered notes");
    MockTapRow(0); /* todo.md */
    const mos_intent_t* payload = MockIntentLastPayload();
    MockCheck(s_open_pending && s_screen == SCREEN_BROWSE && !s_viewer,
              "queued intent not reported as opened");
    MockCheck(payload->struct_size == sizeof(mos_intent_t) &&
                  payload->version == MOS_INTENT_VERSION,
              "intent struct owned/sized");
    MockCheck(payload->action == MOS_INTENT_OPEN_PATH &&
                  strcmp(payload->path, "user/notes/todo.md") == 0,
              "note intent payload path/action");
    MockCheck(payload->flags == 0 && payload->chapter_index == -1 && payload->page == -1 &&
                  payload->reserved0 == 0,
              "note intent optional fields clean");
    MockCheck(StatusHas("Opening") && StatusHas("user:/notes/todo.md"),
              "pending status shows useful path");
    uint32_t req = s_open_req_id;
    MockIntentComplete(MOS_INTENT_OUTCOME_OK);
    g_mock_intent_last_id = req + 77;
    MockTap("Refresh");
    MockCheck(s_open_pending && s_screen == SCREEN_BROWSE,
              "stale completion id ignored");
    g_mock_intent_last_id = req;
    MockTap("Refresh");
    MockCheck(!s_open_pending && s_screen == SCREEN_BROWSE &&
                  StatusHas("Opened in another app") && strcmp(s_path, "notes") == 0,
              "matching completion succeeds and browser location retained");

    /* Unavailable handler falls back to internal text page, preserving path. */
    MockTapRow(0); /* todo.md again */
    MockCheck(s_open_pending, "second note intent pending");
    MockIntentComplete(MOS_INTENT_OUTCOME_UNAVAILABLE);
    mos_app_resume(NULL);
    MockCheck(s_viewer && s_screen == SCREEN_VIEW &&
                  strcmp(s_view_path, "user/notes/todo.md") == 0,
              "unavailable note opens internal text fallback");
    MockTap("Back");
    MockCheck(!s_viewer && strcmp(s_path, "notes") == 0,
              "fallback Back returns original browser location");

    /* Audio explicit unavailable fallback, browser retained. */
    MockTap("Up");
    MockTapRow(1); /* music/ */
    MockCheck(strcmp(s_path, "music") == 0, "entered music");
    MockTapRow(0); /* song.mp3 */
    payload = MockIntentLastPayload();
    MockCheck(payload->action == MOS_INTENT_OPEN_FILE &&
                  strcmp(payload->path, "user/music/song.mp3") == 0,
              "audio intent payload uses OPEN_FILE");
    MockIntentComplete(MOS_INTENT_OUTCOME_UNAVAILABLE);
    MockTap("Refresh");
    MockCheck(!s_viewer && s_screen == SCREEN_BROWSE && strcmp(s_path, "music") == 0 &&
                  !s_open_pending,
              "audio unavailable keeps browser location");
    MockCheck(StatusHas("No handler available") && StatusHas("user:/music/song.mp3"),
              "audio unavailable explicit path status");

    /* Book epub explicit fallback. */
    MockTap("Up");
    MockTapRow(0); /* books/ */
    MockCheck(strcmp(s_path, "books") == 0, "entered books");
    MockTapRow(0); /* book.epub */
    payload = MockIntentLastPayload();
    MockCheck(payload->action == MOS_INTENT_OPEN_BOOK &&
                  strcmp(payload->path, "user/books/book.epub") == 0 &&
                  payload->chapter_index == -1,
              "epub intent payload uses OPEN_BOOK");
    MockIntentComplete(MOS_INTENT_OUTCOME_UNAVAILABLE);
    MockTap("Refresh");
    MockCheck(!s_viewer && strcmp(s_path, "books") == 0 &&
                  StatusHas("No handler available") &&
                  StatusHas("user:/books/book.epub"),
              "epub unavailable explicit fallback");

    /* Book .txt uses OPEN_BOOK and text fallback when unavailable. */
    MockTapRow(1); /* sample.txt */
    payload = MockIntentLastPayload();
    MockCheck(payload->action == MOS_INTENT_OPEN_BOOK &&
                  strcmp(payload->path, "user/books/sample.txt") == 0,
              "book txt intent payload");
    MockIntentComplete(MOS_INTENT_OUTCOME_UNAVAILABLE);
    MockTap("Refresh");
    MockCheck(s_viewer && strcmp(s_view_path, "user/books/sample.txt") == 0,
              "unavailable book txt falls back to text view");
    MockTap("Back");
    MockCheck(strcmp(s_path, "books") == 0, "book txt fallback Back retains books");
}

/* ---------------------------------------------------- mutation flows */

static void SetupMutationFs(void) {
    MockFsAddDir("user/archive");
    MockFsAddFile("user/todo.txt", "task one");
}

static void RunMutationFlows(int32_t width, int32_t height) {
    printf("== confirmed mutations at %dx%d\n", width, height);
    MockInit(width, height, 0, "en-US");
    SetupMutationFs();
    InstallMutationSpies();
    char* argv[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "mutation app starts");
    MockCheckBounds(width, height, "mutation widgets fit");
    MockCheck(g_mock_row_count == 2, "mutation fixture rows");

    /* Rename form -> confirm -> Cancel writes nothing. */
    MockTap("Manage");
    MockTapRow(1); /* todo.txt */
    MockCheck(s_screen == SCREEN_ACTIONS && strcmp(s_sel_name, "todo.txt") == 0 &&
                  strstr(WidgetText(s_act_detail), "user:/todo.txt") != NULL,
              "actions card shows selected path");
    MockTap("Rename");
    MockCheck(s_screen == SCREEN_EDIT &&
                  strstr(WidgetText(s_edit_detail), "user:/todo.txt") != NULL &&
                  ((MockWidget*)s_edit_field)->text[0] == '\0',
              "rename form starts empty with exact source");
    MockSetText((MockWidget*)s_edit_field, "renamed.txt");
    MockTap("Continue");
    MockCheck(s_screen == SCREEN_CONFIRM &&
                  strstr(WidgetText(s_confirm_detail), "user:/todo.txt") != NULL &&
                  strstr(WidgetText(s_confirm_detail), "user:/renamed.txt") != NULL,
              "rename confirm shows exact source/destination");
    MockTap("Cancel");
    MockCheck(s_screen == SCREEN_ACTIONS && s_rename_calls == 0 && s_create_calls == 0 &&
                  s_remove_calls == 0 && StatusIsA("Cancelled. Nothing changed."),
              "rename cancel makes zero IO");

    /* Rename success. */
    MockTap("Rename");
    MockSetText((MockWidget*)s_edit_field, "renamed.txt");
    MockTap("Continue");
    MockTap("Confirm");
    MockCheck(s_screen == SCREEN_BROWSE && s_rename_calls == 1 &&
                  strcmp(s_last_from, "user/todo.txt") == 0 &&
                  strcmp(s_last_to, "user/renamed.txt") == 0,
              "rename executed contained user paths");
    MockCheck(StatusIsA("Renamed.") && g_mock_row_count == 2 &&
                  strstr(g_mock_rows[1], "renamed.txt") != NULL &&
                  strstr(g_mock_rows[1], "todo.txt") == NULL,
              "rename updates listing");

    /* Move confirm cancel no IO. */
    MockTap("Manage");
    MockTapRow(1); /* renamed.txt */
    MockTap("Move");
    MockCheck(s_screen == SCREEN_EDIT &&
                  strstr(WidgetText(s_edit_detail), "user:/renamed.txt") != NULL,
              "move form shows source");
    MockSetText((MockWidget*)s_edit_field, "archive");
    MockTap("Continue");
    MockCheck(s_screen == SCREEN_CONFIRM &&
                  strstr(WidgetText(s_confirm_detail), "user:/renamed.txt") != NULL &&
                  strstr(WidgetText(s_confirm_detail), "user:/archive/renamed.txt") != NULL,
              "move confirm shows exact paths");
    MockTap("Cancel");
    MockCheck(s_screen == SCREEN_ACTIONS && s_rename_calls == 1 &&
                  StatusIsA("Cancelled. Nothing changed."),
              "move cancel makes zero extra IO");

    /* Move success accepts user/ prefix normalized to relative destination. */
    MockTap("Move");
    MockSetText((MockWidget*)s_edit_field, "user/archive");
    MockTap("Continue");
    MockTap("Confirm");
    MockCheck(s_rename_calls == 2 && strcmp(s_last_from, "user/renamed.txt") == 0 &&
                  strcmp(s_last_to, "user/archive/renamed.txt") == 0,
              "move executed contained destination");
    MockCheck(s_screen == SCREEN_BROWSE && StatusIsA("Moved.") &&
                  g_mock_row_count == 1 && strstr(g_mock_rows[0], "archive/") != NULL,
              "move updates browser listing");

    /* Enter archive; delete confirm cancel no IO; delete success. */
    MockTapRow(0); /* archive/ */
    MockCheck(strcmp(s_path, "archive") == 0 && g_mock_row_count == 1 &&
                  strstr(g_mock_rows[0], "renamed.txt") != NULL,
              "archive folder entered");
    MockTap("Manage");
    MockTapRow(0);
    MockTap("Delete");
    MockCheck(s_screen == SCREEN_CONFIRM &&
                  strstr(WidgetText(s_confirm_detail), "user:/archive/renamed.txt") != NULL,
              "delete confirm shows exact path");
    MockTap("Cancel");
    MockCheck(s_screen == SCREEN_ACTIONS && s_remove_calls == 0 &&
                  StatusIsA("Cancelled. Nothing changed."),
              "delete cancel makes zero IO");
    MockTap("Back");
    MockTap("Manage");
    MockTapRow(0);
    MockTap("Delete");
    MockTap("Confirm");
    MockCheck(s_remove_calls == 1 && strcmp(s_last_removed, "user/archive/renamed.txt") == 0 &&
                  s_screen == SCREEN_BROWSE && strcmp(s_path, "archive") == 0 &&
                  g_mock_row_count == 0 && StatusIsA("Deleted."),
              "delete executed inside user folder");
    MockTap("Up");
    MockCheck(strcmp(s_path, "") == 0 && g_mock_row_count == 1 &&
                  strstr(g_mock_rows[0], "archive/") != NULL,
              "archive folder retained after file delete");

    /* New folder conflict, cancel, and success. */
    MockTap("New folder");
    MockSetText((MockWidget*)s_edit_field, "archive");
    MockTap("Continue");
    MockCheck(s_screen == SCREEN_EDIT && s_create_calls == 0 &&
                  StatusIsA("That name already exists."),
              "new folder conflict refused before confirm");
    MockSetText((MockWidget*)s_edit_field, "inbox");
    MockTap("Continue");
    MockCheck(s_screen == SCREEN_CONFIRM &&
                  strstr(WidgetText(s_confirm_detail), "user:/inbox") != NULL,
              "new folder confirm shows exact path");
    MockTap("Cancel");
    MockCheck(s_screen == SCREEN_BROWSE && s_create_calls == 0 &&
                  StatusIsA("Cancelled. Nothing changed.") && g_mock_row_count == 1,
              "new folder cancel makes zero IO");
    MockTap("New folder");
    MockSetText((MockWidget*)s_edit_field, "inbox");
    MockTap("Continue");
    MockTap("Confirm");
    MockCheck(s_create_calls == 1 && s_screen == SCREEN_BROWSE &&
                  StatusIsA("Folder created.") && g_mock_row_count == 2 &&
                  strstr(g_mock_rows[1], "inbox/") != NULL,
              "new folder created via public dir_create");

    /* Folder rename/move/delete refused (no recursive delete). */
    int32_t rename_before = s_rename_calls;
    int32_t remove_before = s_remove_calls;
    MockTap("Manage");
    MockTapRow(0); /* archive/ directory */
    MockTap("Rename");
    MockCheck(StatusIsA("Folders cannot be renamed here.") && s_screen == SCREEN_ACTIONS &&
                  s_rename_calls == rename_before,
              "folder rename refused without IO");
    MockTap("Move");
    MockCheck(StatusIsA("Only files can be moved.") && s_rename_calls == rename_before,
              "folder move refused without IO");
    MockTap("Delete");
    MockCheck(StatusIsA("Folders cannot be deleted (no recursive delete).") &&
                  s_remove_calls == remove_before,
              "folder delete refused without recursive delete");
    MockTap("Back");
    MockCheck(s_screen == SCREEN_BROWSE && s_path[0] == '\0', "actions Back returns to browser");
}

/* ------------------------------------------- permission/failure flows */

static void FailureFlows(void) {
    printf("== permission and failure flows\n");
    MockInit(684, 1216, 0, "en-US");
    SetupMutationFs();
    InstallMutationSpies();
    char* argv[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "failure app starts");

    /* Rename IO failure keeps original. */
    g_mock_api.file_rename = FailRenameIO;
    MockTap("Manage");
    MockTapRow(1);
    MockTap("Rename");
    MockSetText((MockWidget*)s_edit_field, "next.txt");
    MockTap("Continue");
    MockTap("Confirm");
    MockCheck(s_rename_calls == 1 && s_screen == SCREEN_BROWSE &&
                  StatusIsA("Rename failed. Original kept.") &&
                  g_mock_row_count == 2 && strstr(g_mock_rows[1], "todo.txt") != NULL,
              "rename IO failure preserves original");

    /* Rename denied keeps original. */
    g_mock_api.file_rename = DenyRename;
    MockTap("Manage");
    MockTapRow(1);
    MockTap("Rename");
    MockSetText((MockWidget*)s_edit_field, "deny.txt");
    MockTap("Continue");
    MockTap("Confirm");
    MockCheck(s_rename_calls == 2 && StatusIsA("Permission denied. Nothing changed.") &&
                  g_mock_row_count == 2 && strstr(g_mock_rows[1], "todo.txt") != NULL,
              "rename denied preserves original");

    /* Destination collision (archive/todo.txt exists) refused before IO. */
    g_mock_api.file_rename = SpyRename;
    MockFsAddFile("user/archive/todo.txt", "existing in archive");
    int32_t calls = s_rename_calls;
    MockTap("Manage");
    MockTapRow(1);
    MockTap("Move");
    MockSetText((MockWidget*)s_edit_field, "archive");
    MockTap("Continue");
    MockCheck(s_screen == SCREEN_EDIT && s_rename_calls == calls &&
                  StatusIsA("Destination already has that name."),
              "move destination collision refused");
    MockTap("Cancel");
    MockTap("Back");
    (void)MockFileRemove(NULL, "user/archive/todo.txt");

    /* Missing destination folder error, no IO. */
    g_mock_api.dir_list = DirListMissing;
    MockTap("Manage");
    MockTapRow(1);
    MockTap("Move");
    MockSetText((MockWidget*)s_edit_field, "missing");
    MockTap("Continue");
    MockCheck(s_screen == SCREEN_EDIT && s_rename_calls == calls &&
                  StatusIsA("Destination folder not found or unreadable."),
              "move missing destination refused");
    MockSetText((MockWidget*)s_edit_field, "../escape");
    MockTap("Continue");
    MockCheck(s_screen == SCREEN_EDIT && s_rename_calls == calls &&
                  StatusIsA("Invalid destination path."),
              "move traversal destination refused");
    g_mock_api.dir_list = MockDirList;
    MockTap("Cancel");
    MockTap("Back");

    /* Delete IO failure keeps original. */
    g_mock_api.file_remove = FailRemoveIO;
    MockTap("Manage");
    MockTapRow(1);
    MockTap("Delete");
    MockTap("Confirm");
    MockCheck(s_remove_calls == 1 && StatusIsA("Delete failed. File kept.") &&
                  g_mock_row_count == 2 && strstr(g_mock_rows[1], "todo.txt") != NULL,
              "delete IO failure preserves original");

    /* New folder denied keeps listing. */
    g_mock_api.dir_create = FailCreateDenied;
    int32_t creates = s_create_calls;
    MockTap("New folder");
    MockSetText((MockWidget*)s_edit_field, "newdir");
    MockTap("Continue");
    MockTap("Confirm");
    MockCheck(s_create_calls == creates + 1 &&
                  StatusIsA("Permission denied. Nothing changed.") &&
                  g_mock_row_count == 2,
              "folder create denied leaves listing unchanged");

    /* Read permission denied at launch; shared read-only library still works. */
    MockInit(684, 1216, 0, "en-US");
    MockFsAddDir("user/notes");
    MockFsAddFile("user/todo.txt", "task");
    MockSharedAddFile("books/welcome.txt", "Shared text");
    g_mock_api.dir_list = DeniedDirList;
    argv[0] = MockArgv0();
    MockCheck(mos_app_main(1, argv) == 0, "permission app still starts");
    MockCheck(StatusIsA("Permission denied for user files.") && g_mock_row_count == 0,
              "denied user read explicit and empty");
    MockTap("Library");
    MockSetText((MockWidget*)s_lib_path, "books/welcome.txt");
    MockTap("Open");
    MockCheck(s_viewer && s_view_shared && StatusHas("Page 1"),
              "read-only shared library works when user area denied");
    MockTap("Back");
    MockTap("User files");
    MockCheck(!s_library && strcmp(StatusA(), "Permission denied for user files.") == 0,
              "user area still reports permission denied on return");

    /* Short read error is explicit and bounded (no binary rendering). */
    MockInit(684, 1216, 0, "en-US");
    MockFsAddFile("user/read.txt", "hello");
    char* argv2[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv2) == 0, "short-IO app starts");
    ResetSpies();
    g_mock_api.file_read = ShortIORead;
    MockTapRow(0);
    MockCheck(s_read_calls == 2 && s_view_len == 4096 && s_screen == SCREEN_VIEW &&
                  StatusHas("Read error") && !s_view_binary,
              "short read error bounded and reported");
    MockTap("Back");
    MockCheck(!s_viewer && g_mock_row_count == 1, "short-IO viewer returns cleanly");
}

/* ------------------------------------------- short API / missing hooks */

static void ShortApiFlows(void) {
    printf("== short API and read-only shared checks\n");
    MockInit(684, 1216, 0, "en-US");
    MockFsAddDir("user/notes");
    MockFsAddFile("user/notes/todo.md", "# Todo");
    MockFsAddFile("user/plain.txt", "text");
    MockSharedAddFile("books/welcome.txt", "Shared text");
    g_mock_api.struct_size = (uint32_t)offsetof(struct mos_api, dir_create);
    char* argv[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "short API app starts");
    MockCheck(g_mock_row_count == 2, "short API lists user files");
    MockTap("New folder");
    MockCheck(StatusIsA("This host cannot create folders.") && s_screen == SCREEN_BROWSE,
              "missing dir_create hook reports unsupported");
    MockTap("Library");
    MockTap("Open");
    MockCheck(StatusIsA("The shared library is not available."),
              "missing shared_read_at hook reports unsupported");
    MockTap("User files");
    MockTapRow(0); /* notes/ */
    MockTapRow(0); /* todo.md; missing intent fields fall back to text page */
    MockCheck(s_viewer && strcmp(s_view_path, "user/notes/todo.md") == 0 &&
                  g_mock_intent_next_id == 0,
              "missing intent fields fall back to text view");
    MockTap("Back");

    /* Missing MOS_CAP_INTENTS also falls back to text view. */
    MockInit(684, 1216, MOS_CAP_UI | MOS_CAP_CANVAS | MOS_CAP_FONTS | MOS_CAP_TOUCH |
                              MOS_CAP_KEYBOARD | MOS_CAP_STORAGE | MOS_CAP_SHARED_FS |
                              MOS_CAP_DIALOGS | MOS_CAP_READING_CONTEXT,
             "en-US");
    MockFsAddDir("user/notes");
    MockFsAddFile("user/notes/todo.md", "# Todo");
    argv[0] = MockArgv0();
    MockCheck(mos_app_main(1, argv) == 0, "no-intents-cap app starts");
    MockTapRow(0);
    MockTapRow(0);
    MockCheck(s_viewer && strcmp(s_view_path, "user/notes/todo.md") == 0 &&
                  g_mock_intent_next_id == 0,
              "missing INTENTS cap falls back to text view");

    /* Shared library stays read-only even when mutation callbacks are poked. */
    MockInit(684, 1216, 0, "en-US");
    MockSharedAddFile("books/welcome.txt", "Shared text");
    InstallMutationSpies();
    g_mock_api.shared_read_at = SpySharedReadAt;
    argv[0] = MockArgv0();
    MockCheck(mos_app_main(1, argv) == 0, "library app starts");
    MockTap("Library");
    MockCheck(s_library && !((MockWidget*)s_list)->visible, "library hides user list");
    ((MockWidget*)s_newfolder_btn)->cb(s_newfolder_btn, MOS_EVENT_CLICK, NULL, NULL);
    ((MockWidget*)s_manage_btn)->cb(s_manage_btn, MOS_EVENT_CLICK, NULL, NULL);
    MockCheck(StatusIsA("The shared library is read-only.") && s_create_calls == 0 &&
                  s_rename_calls == 0 && s_remove_calls == 0 && !s_manage,
              "shared mutation callbacks refused without IO");
    MockSetText((MockWidget*)s_lib_path, "../secret.txt");
    MockTap("Open");
    MockCheck(StatusIsA("Invalid library path.") && s_shared_calls == 0,
              "invalid library traversal not read");
    MockSetText((MockWidget*)s_lib_path, "books/welcome.txt");
    MockTap("Open");
    MockCheck(s_viewer && s_view_shared && s_shared_calls == 1 && s_library,
              "valid shared file opens read-only");
    MockTap("Back");
    MockCheck(!s_viewer && s_library && s_create_calls == 0 && s_rename_calls == 0 &&
                  s_remove_calls == 0,
              "library remains read-only after open");
}

/* ------------------------------------------- long names / empty / close */

static void LongNameAndEmptyFlows(void) {
    printf("== long names, UTF8 breadcrumb, empty root\n");
    int32_t sizes[2][2] = {{684, 1216}, {800, 480}};
    for (int32_t s = 0; s < 2; ++s) {
        int32_t w = sizes[s][0];
        int32_t h = sizes[s][1];
        MockInit(w, h, 0, "en-US");
        MockFsAddDir("user/a-very-long-folder-name-for-breadcrumb-tail-aaaaaaaaaaaaaaaa");
        MockFsAddDir("user/a-very-long-folder-name-for-breadcrumb-tail-aaaaaaaaaaaaaaaa/sub-2026");
        MockFsAddFile("user/笔记这是很长中文文件名测试布局不裁剪按钮.md", "# Long");
        char* argv[1] = {MockArgv0()};
        MockCheck(mos_app_main(1, argv) == 0, "long-name app starts");
        MockCheckBounds(w, h, "long-name widgets fit");
        MockCheck(strcmp(s_path, "") == 0, "long-name root path");
        MockTapRow(0); /* long folder */
        MockTapRow(0); /* sub-2026 folder */
        MockCheck(strstr(s_path, "sub-2026") != NULL && s_entry_count == 0,
                  "long nested folder entered");
        /* Verify path header stays bounded while tail retains meaning. */
        const char* header = WidgetText(s_path_label);
        MockCheck(strlen(header) <= (size_t)64 && strstr(header, "sub-2026") != NULL,
                  "long UTF8 breadcrumb bounded with tail");
        MockTap("Up");
        MockTap("Up");
        MockCheck(s_path[0] == '\0', "long folder flow returns to root");
        /* Long UTF8 file name: actions and confirmation remain reachable. */
        MockTap("Manage");
        MockTapRow(1);
        MockCheck(s_screen == SCREEN_ACTIONS && s_sel_name[0] != '\0',
                  "long UTF8 name selected in actions");
        MockTap("Rename");
        MockCheck(s_screen == SCREEN_EDIT, "long UTF8 rename form reachable");
        MockSetText((MockWidget*)s_edit_field, "short.md");
        MockTap("Continue");
        MockCheck(s_screen == SCREEN_CONFIRM, "long UTF8 confirm reachable");
        MockTap("Cancel");
        MockTap("Back");
        MockCheck(s_path[0] == '\0' && s_screen == SCREEN_BROWSE,
                  "long-name flow returns to root");
    }

    MockInit(684, 1216, 0, "en-US");
    char* argv[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "empty root starts");
    MockCheck(g_mock_row_count == 0 && StatusIsA("Empty folder."),
              "empty user root explicit");
    MockTap("New folder");
    MockCheck(s_screen == SCREEN_EDIT, "new folder offered in empty root");
    MockTap("Cancel");
    MockCheck(s_screen == SCREEN_BROWSE && StatusIsA("Cancelled. Nothing changed."),
              "empty root cancel returns browser");
    MockTap("Close");
    MockCheck(g_mock_exit_code == 0, "empty root Close exits");
}


/* Maintainer regression: truncated directories must not authorize replacement. */
static int32_t OversizedDir(void* ctx, const char* path, void* buffer, uint32_t cap) {
    char* out = buffer;
    (void)ctx; (void)path;
    int n = snprintf(out, cap, "[");
    for (int i = 0; i <= FILE_LIST_MAX; ++i) {
        n += snprintf(out+n, cap-(uint32_t)n,
                      "%s{\"name\":\"f%d.txt\",\"dir\":false,\"size\":1}", i ? "," : "", i);
    }
    n += snprintf(out+n, cap-(uint32_t)n, "]");
    return n;
}
static void CollisionCapacityRegression(void) {
    MockInit(684, 1216, 0, "en-US");
    char* argv[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "capacity regression starts");
    MockCheck(!files_name_valid("existing.", false) && !files_name_valid("existing ", false),
              "FAT trailing dot and space aliases rejected");
    file_entry_t entry[1]; int32_t count = 0, skipped = 0;
    const char* json = "[{\"name\":\"a\"},{\"name\":\"b\"}]";
    MockCheck(files_parse_list_ex(json, (int32_t)strlen(json), entry, 1, &count, &skipped) &&
              count == 1 && skipped == 1, "capacity overflow is reported as incomplete");
    int32_t (*saved)(void*, const char*, void*, uint32_t) = g_mock_api.dir_list;
    g_mock_api.dir_list = OversizedDir;
    bool found = false; mos_result_t err = MOS_OK;
    MockCheck(!DirHasName("", "f96.txt", &found, &err) && err == MOS_ERR_INVALID,
              "incomplete destination listing refuses mutation");
    g_mock_api.dir_list = saved;
}

int main(void) {
    printf("files archive companion suite\n");
    CoreArchiveChecks();
    CollisionCapacityRegression();
    BrowseFlowsAt(684, 1216);
    BrowseFlowsAt(800, 480);
    IntentFlows();
    RunMutationFlows(684, 1216);
    RunMutationFlows(800, 480);
    FailureFlows();
    ShortApiFlows();
    LongNameAndEmptyFlows();
    printf("\n%s (%d failures)\n", MockFailures() == 0 ? "PASS" : "FAIL", MockFailures());
    return MockFailures() == 0 ? 0 : 1;
}
