/*
 * P2-01 Notes UI callback suite.
 *
 * Includes ../app.c textually and drives its real callbacks through the shared
 * scripted mock host: list/search, create/edit/autosave/relaunch, daily notes,
 * intent handling (OK/cancel/stale/busy/missing/old host), quote capture,
 * edit-note/edit-daily-note nested in-place edits with metadata preservation,
 * CREATE_NEW creation on save, frontmatter read-only refusal and deferred
 * RETURN_TO_ORIGIN finish outcomes, annotations/attachment links, storage/
 * permission/IO/full/short-write recovery, short old API tables and both
 * portrait/landscape layouts. All IO is the scripted mock host; nothing
 * touches a real file.
 */
#include "../../../mos/sdk/host/mock_host.h"

#include "../app.c"

/* ------------------------------------------------------- test scaffolding */

static int g_take_calls;
static int g_finish_calls;
static uint32_t g_finish_id;
static uint32_t g_finish_outcome;
static int g_take_mode;    /* 1 = stale/invalid */
static int g_finish_mode;  /* 1 = stale/invalid */
static int g_status_mode;  /* 1 = busy, 2 = denied */

static int g_fail_reads;
static const char* g_block_open_path;
static int g_dirlist_mode; /* 1 = deny user/notes, 2 = IO everywhere, 3 = user/notes too large */
static int g_textarea_ex_calls;
static uint32_t g_textarea_ex_flags;

static mos_result_t TestIntentStatus(void* host, mos_intent_result_t* out, uint32_t size) {
    if (g_status_mode == 1) {
        return MOS_ERR_BUSY;
    }
    if (g_status_mode == 2) {
        return MOS_ERR_DENIED;
    }
    return MockIntentStatus(host, out, size);
}

static mos_result_t TestIntentTake(void* host, uint32_t request_id, mos_intent_t* out,
                                   uint32_t out_size) {
    (void)host;
    ++g_take_calls;
    if (g_take_mode == 1) {
        return MOS_ERR_INVALID;
    }
    if (out == NULL || out_size < (uint32_t)sizeof(mos_intent_t) ||
        out->version != MOS_INTENT_VERSION ||
        out->struct_size != (uint32_t)sizeof(mos_intent_t) ||
        out->struct_size != out_size) {
        return MOS_ERR_INVALID;
    }
    if (g_mock_intent_state != MOS_INTENT_STATE_PENDING ||
        request_id != g_mock_intent_id) {
        return MOS_ERR_INVALID;
    }
    *out = g_mock_intent_payload;
    out->struct_size = (uint32_t)sizeof(mos_intent_t);
    out->version = MOS_INTENT_VERSION;
    return MOS_OK;
}

static mos_result_t TestIntentFinish(void* host, uint32_t request_id, uint32_t outcome) {
    (void)host;
    ++g_finish_calls;
    g_finish_id = request_id;
    g_finish_outcome = outcome;
    if (g_finish_mode == 1) {
        return MOS_ERR_INVALID;
    }
    if (g_mock_intent_state != MOS_INTENT_STATE_PENDING ||
        request_id != g_mock_intent_id) {
        return MOS_ERR_INVALID;
    }
    return MockIntentComplete(outcome) ? MOS_OK : MOS_ERR_INVALID;
}

static void InstallIntentHandlers(void) {
    MockApi()->intent_status = TestIntentStatus;
    MockApi()->intent_take = TestIntentTake;
    MockApi()->intent_finish = TestIntentFinish;
}

static mos_caps_t CapsWithout(mos_caps_t drop) {
    const mos_caps_t all = MOS_CAP_UI | MOS_CAP_CANVAS | MOS_CAP_FONTS | MOS_CAP_TOUCH |
                           MOS_CAP_KEYBOARD | MOS_CAP_STORAGE | MOS_CAP_SHARED_FS |
                           MOS_CAP_NOTIFY | MOS_CAP_DIALOGS | MOS_CAP_TASKS | MOS_CAP_POWER |
                           MOS_CAP_READING_CONTEXT | MOS_CAP_INTENTS |
                           MOS_CAP_INTENT_NOTE_HANDOFF | MOS_CAP_AUDIO |
                           MOS_CAP_AUDIO_SESSION | MOS_CAP_LOCAL_TIME;
    return all & ~drop;
}

static void ResetIntentCounters(void) {
    g_take_calls = 0;
    g_finish_calls = 0;
    g_finish_id = 0;
    g_finish_outcome = 0;
    g_take_mode = 0;
    g_finish_mode = 0;
    g_status_mode = 0;
}

static void ResetAppStatics(void) {
    g_view = VIEW_LIST;
    g_query[0] = '\0';
    g_status[0] = '\0';
    g_suppress_changes = false;
    g_note_path[0] = '\0';
    g_note_name[0] = '\0';
    g_dirty = false;
    g_readonly = false;
    g_note_absent = false;
    g_deferred = false;
    g_row_count = 0;
    g_ui_rows = 0;
    g_intent_id = 0;
    g_intent_last_id = 0;
    g_intent_source_ok = false;
    g_intent_quote_truncated = false;
    g_capture_has_block = false;
    g_capture_block_len = 0;
    memset(&g_intent, 0, sizeof(g_intent));
    g_header = NULL;
    g_status_label = NULL;
    g_list = NULL;
    g_search = NULL;
    g_title = NULL;
    g_body = NULL;
    for (int i = 0; i < 4; ++i) {
        g_btn[i] = NULL;
    }
    A = NULL;
    H = NULL;
    g_root = NULL;
}

static void NewHost(int32_t width, int32_t height, mos_caps_t caps) {
    MockInit(width, height, caps, NULL);
    InstallIntentHandlers();
    ResetIntentCounters();
    g_fail_reads = 0;
    g_block_open_path = NULL;
    g_dirlist_mode = 0;
    g_textarea_ex_calls = 0;
    g_textarea_ex_flags = 0;
}

static void LaunchApp(void) {
    ResetAppStatics();
    char* argv[2];
    argv[0] = MockArgv0();
    argv[1] = NULL;
    MockCheck(mos_app_main(1, argv) == 0, "app launches");
}

static MockFsNode g_saved_fs[MOCK_FS_MAX];
static int32_t g_saved_fs_count;
static MockFsNode g_saved_shared[MOCK_FS_MAX];
static int32_t g_saved_shared_count;

static void RelaunchHost(void) {
    int32_t width = g_mock_api.width;
    int32_t height = g_mock_api.height;
    mos_caps_t caps = g_mock_api.caps;
    memcpy(g_saved_fs, g_mock_fs, sizeof(g_saved_fs));
    g_saved_fs_count = g_mock_fs_count;
    memcpy(g_saved_shared, g_mock_shared, sizeof(g_saved_shared));
    g_saved_shared_count = g_mock_shared_count;
    MockInit(width, height, caps, NULL);
    InstallIntentHandlers();
    ResetIntentCounters();
    memcpy(g_mock_fs, g_saved_fs, sizeof(g_saved_fs));
    g_mock_fs_count = g_saved_fs_count;
    memcpy(g_mock_shared, g_saved_shared, sizeof(g_saved_shared));
    g_mock_shared_count = g_saved_shared_count;
    LaunchApp();
}

/* ------------------------------------------------------------- utilities */

static MockWidget* Widget(void* widget) {
    return (MockWidget*)widget;
}

static void FireEvent(void* widget, mos_event_t event) {
    MockWidget* w = Widget(widget);
    if (w != NULL && w->cb != NULL) {
        w->cb(w, event, NULL, w->context);
    }
}

static const char* StatusText(void) {
    MockWidget* w = MockFindVisible("label", NULL);
    return w != NULL ? w->text : "";
}

static bool StatusContains(const char* text) {
    return strstr(StatusText(), text) != NULL;
}

static const char* HeaderText(void) {
    return g_header != NULL ? Widget(g_header)->text : "";
}

static bool RowContains(int index, const char* text) {
    return index >= 0 && index < g_mock_row_count &&
           strstr(g_mock_rows[index], text) != NULL;
}

static int RowIndex(const char* text) {
    for (int32_t i = 0; i < g_mock_row_count; ++i) {
        if (strstr(g_mock_rows[i], text) != NULL) {
            return (int)i;
        }
    }
    return -1;
}

static void Tap(const char* label) {
    MockCheck(MockTap(label), label);
}

static void TapRow(int index) {
    MockCheck(MockTapRow(index), "row tap");
}

static void SetField(void* widget, const char* text) {
    MockSetText(Widget(widget), text);
}

static void EditAndChange(void* widget, const char* text) {
    SetField(widget, text);
    FireEvent(widget, MOS_EVENT_CHANGED);
}

static void SeedDir(void) {
    MockFsAddDir("user");
    MockFsAddDir("user/notes");
}

static void SeedNote(const char* name, const char* text) {
    char path[160];
    snprintf(path, sizeof(path), "user/notes/%s", name);
    MockFsAddFile(path, text);
}

static MockFsNode* FileNode(const char* path) {
    return MockFindNode(g_mock_fs, g_mock_fs_count, path);
}

static bool FileIs(const char* path, const char* expected) {
    MockFsNode* node = FileNode(path);
    return node != NULL && !node->dir && strcmp(node->data, expected) == 0;
}

static bool AnyTemp(void) {
    for (int32_t i = 0; i < g_mock_fs_count; ++i) {
        if (strstr(g_mock_fs[i].path, "/.") != NULL &&
            strstr(g_mock_fs[i].path, ".tmp") != NULL) {
            return true;
        }
    }
    return false;
}

static void NowLocal(notes_datetime_t* out) {
    memset(out, 0, sizeof(*out));
    mos_local_time_snapshot_t snap;
    memset(&snap, 0, sizeof(snap));
    snap.struct_size = (uint32_t)sizeof(snap);
    snap.version = MOS_LOCAL_TIME_SNAPSHOT_VERSION;
    mos_result_t rc = g_mock_api.local_time_snapshot(NULL, &snap, (uint32_t)sizeof(snap));
    MockCheck(rc == MOS_OK && snap.valid, "mock local time snapshot");
    out->valid = true;
    out->year = snap.year;
    out->month = snap.month;
    out->day = snap.day;
    out->hour = snap.hour;
    out->minute = snap.minute;
    out->second = snap.second;
}

static void LocalDateString(char* out, size_t cap) {
    notes_datetime_t now;
    NowLocal(&now);
    snprintf(out, cap, "%04d-%02d-%02d", now.year, now.month, now.day);
}

static mos_intent_t MakeIntent(uint32_t action) {
    mos_intent_t in;
    memset(&in, 0, sizeof(in));
    in.struct_size = (uint32_t)sizeof(in);
    in.version = MOS_INTENT_VERSION;
    in.action = action;
    in.chapter_index = -1;
    in.page = -1;
    in.source.struct_size = (uint32_t)sizeof(mos_reading_context_t);
    in.source.version = MOS_READING_CONTEXT_VERSION;
    in.source.chapter_index = -1;
    in.source.page = -1;
    return in;
}

static mos_intent_t MakeEditNoteIntent(const char* path, uint32_t flags) {
    mos_intent_t in = MakeIntent(MOS_INTENT_EDIT_NOTE);
    in.flags = flags;
    snprintf(in.path, sizeof(in.path), "%s", path);
    return in;
}

static mos_intent_t MakeEditDailyIntent(const char* date, uint32_t flags) {
    mos_intent_t in = MakeIntent(MOS_INTENT_EDIT_DAILY_NOTE);
    in.flags = flags;
    snprintf(in.date, sizeof(in.date), "%s", date);
    return in;
}

static void SetQuoteSource(mos_intent_t* in, const char* book, const char* author,
                           int chapter, int page, const char* id, const char* quote) {
    in->flags |= MOS_INTENT_FLAG_HAS_SOURCE;
    in->source.flags = MOS_READING_CTX_ACTIVE;
    if (book != NULL) {
        snprintf(in->source.title, sizeof(in->source.title), "%s", book);
    }
    if (author != NULL) {
        snprintf(in->source.author, sizeof(in->source.author), "%s", author);
    }
    if (id != NULL) {
        snprintf(in->source.book_id, sizeof(in->source.book_id), "%s", id);
        in->source.flags |= MOS_READING_CTX_HAS_BOOK_ID;
    }
    if (chapter >= 0) {
        in->source.chapter_index = chapter;
        snprintf(in->source.chapter_title, sizeof(in->source.chapter_title), "Chapter %d",
                 chapter + 1);
        in->source.flags |= MOS_READING_CTX_HAS_CHAPTER;
    }
    if (page >= 0) {
        in->source.page = page;
        in->source.flags |= MOS_READING_CTX_HAS_PAGE;
    }
    if (quote != NULL) {
        snprintf(in->source.quote, sizeof(in->source.quote), "%s", quote);
        in->source.flags |= MOS_READING_CTX_HAS_QUOTE;
    }
}

static uint32_t QueueIntent(const mos_intent_t* in) {
    uint32_t id = 0;
    mos_result_t rc =
        g_mock_api.intent_submit(NULL, in, (uint32_t)sizeof(*in), &id);
    MockCheck(rc == MOS_OK && id != 0, "intent queued");
    return id;
}

static void* TestTextAreaEx(void* host, void* parent, mos_rect_t rect, const char* text,
                            uint32_t max_bytes, uint32_t flags, mos_event_cb cb,
                            void* context) {
    ++g_textarea_ex_calls;
    g_textarea_ex_flags = flags;
    return MockTextArea(host, parent, rect, text, max_bytes, cb, context);
}

/* ----------------------------------------------------------- failure stubs */

static void* FailFileOpen(void* host, const char* path, uint32_t flags) {
    if (g_block_open_path != NULL && strcmp(path, g_block_open_path) == 0 &&
        (flags & MOS_FILE_READ) != 0 &&
        (flags & (MOS_FILE_WRITE | MOS_FILE_CREATE)) == 0) {
        return NULL;
    }
    return MockFileOpen(host, path, flags);
}

static int32_t FailFileRead(void* host, void* file, void* buffer, uint32_t bytes) {
    if (g_fail_reads) {
        return MOS_ERR_IO;
    }
    return MockFileRead(host, file, buffer, bytes);
}

static int32_t FailDirList(void* host, const char* path, void* out, uint32_t max_bytes) {
    if (g_dirlist_mode == 1 && strcmp(path, "user/notes") == 0) {
        return MOS_ERR_DENIED;
    }
    if (g_dirlist_mode == 2) {
        return MOS_ERR_IO;
    }
    if (g_dirlist_mode == 3 && strcmp(path, "user/notes") == 0) {
        return MOS_ERR_NOMEM; /* the host's answer when the JSON outgrows the buffer */
    }
    return MockDirList(host, path, out, max_bytes);
}

static mos_result_t FailRenameIO(void* host, const char* from, const char* to) {
    (void)host;
    (void)from;
    (void)to;
    return MOS_ERR_IO;
}

static mos_result_t FailRenameDenied(void* host, const char* from, const char* to) {
    (void)host;
    (void)from;
    (void)to;
    return MOS_ERR_DENIED;
}

static int32_t FailWriteFull(void* host, void* file, const void* buffer, uint32_t bytes) {
    (void)host;
    (void)file;
    (void)buffer;
    (void)bytes;
    return MOS_ERR_NOMEM;
}

static int32_t FailWriteShort(void* host, void* file, const void* buffer, uint32_t bytes) {
    (void)host;
    (void)file;
    (void)buffer;
    return bytes > 1 ? (int32_t)(bytes - 1) : 0;
}

static int32_t FailDirCreate(void* host, const char* path) {
    (void)host;
    (void)path;
    return MOS_ERR_IO;
}

static int32_t DenyDirCreate(void* host, const char* path) {
    (void)host;
    (void)path;
    return MOS_ERR_DENIED;
}

/* -------------------------------------------------------------- scenarios */

static void TestListSearchEditAutosaveRelaunch(void) {
    printf("-- list/search/edit/autosave/relaunch\n");
    NewHost(684, 1216, 0);
    SeedDir();
    /* Seed in an order that differs from the recent-name sort. */
    SeedNote("alpha.md", "# Alpha\nSearchable line gamma\n");
    SeedNote("note-20261215-090000.md", "Quick title\nQuick body beta\n");
    SeedNote("2026-12-16.md", "Daily\nBody alpha\n");
    SeedNote(".hidden.md", "Hidden\n");
    SeedNote("readme.txt", "Txt\n");
    LaunchApp();
    MockCheckBounds(684, 1216, "portrait list bounds");
    MockCheck(g_view == VIEW_LIST, "starts on list");
    MockCheck(g_mock_row_count == 3, "only visible *.md notes are listed");
    MockCheck(RowContains(0, "Daily"), "newest daily first");
    MockCheck(strstr(StatusText(), "3 notes") != NULL, "status shows 3 notes");

    SetField(g_search, "Quick title");
    Tap("Search");
    MockCheck(g_mock_row_count == 1 && RowContains(0, "Quick title"), "search by title");
    MockCheck(strstr(StatusText(), "1 match") != NULL, "search status");

    SetField(g_search, "gamma");
    Tap("Search");
    MockCheck(g_mock_row_count == 1 && RowContains(0, "Alpha"), "search by text");

    SetField(g_search, "no-such-text");
    Tap("Search");
    MockCheck(g_mock_row_count == 1 && RowContains(0, "No matches."), "no-match state");

    SetField(g_search, "");
    Tap("Search");
    MockCheck(g_mock_row_count == 3, "clearing search restores list");

    int row = RowIndex("Daily");
    MockCheck(row >= 0, "daily row found");
    TapRow(row);
    MockCheck(g_view == VIEW_EDIT, "row opens editor");
    MockCheck(strcmp(Widget(g_title)->text, "Daily") == 0, "title loaded");
    MockCheck(strcmp(Widget(g_body)->text, "Body alpha\n") == 0, "body loaded");
    MockCheckBounds(684, 1216, "portrait edit bounds");

    EditAndChange(g_body, "Body alpha\nchanged");
    MockCheck(strcmp(StatusText(), "Unsaved changes") == 0, "CHANGED marks unsaved");
    Tap("Save");
    MockCheck(strcmp(StatusText(), "Saved") == 0, "Save reports saved");
    MockCheck(FileIs("user/notes/2026-12-16.md", "Daily\nBody alpha\nchanged"),
              "saved bytes are Files-visible");
    MockCheck(strcmp(HeaderText(), "2026-12-16.md") == 0, "header shows file name");

    SetField(g_body, "Submitted body");
    FireEvent(g_body, MOS_EVENT_SUBMIT);
    MockCheck(FileIs("user/notes/2026-12-16.md", "Daily\nSubmitted body"),
              "submit autosaves");
    MockCheck(strcmp(StatusText(), "Saved") == 0, "submit shows saved");

    SetField(g_body, "Paused body");
    FireEvent(g_body, MOS_EVENT_CHANGED);
    mos_app_pause(NULL);
    MockCheck(FileIs("user/notes/2026-12-16.md", "Daily\nPaused body"),
              "pause autosaves before Home/close");

    SetField(g_body, "Discard me");
    FireEvent(g_body, MOS_EVENT_CHANGED);
    Tap("Cancel");
    MockCheck(g_view == VIEW_LIST, "cancel returns to list");
    MockCheck(FileIs("user/notes/2026-12-16.md", "Daily\nPaused body"),
              "cancel discards unsaved text");

    row = RowIndex("Daily");
    TapRow(row);
    SetField(g_body, "Back saved");
    FireEvent(g_body, MOS_EVENT_CHANGED);
    Tap("Back");
    MockCheck(g_view == VIEW_LIST, "back returns to list");
    MockCheck(FileIs("user/notes/2026-12-16.md", "Daily\nBack saved"),
              "back autosaves accepted text");
    MockCheck(!AnyTemp(), "no temporary file remains");

    RelaunchHost();
    MockCheck(g_view == VIEW_LIST && g_mock_row_count == 3, "relaunch lists notes");
    row = RowIndex("Daily");
    TapRow(row);
    MockCheck(g_view == VIEW_EDIT && strcmp(Widget(g_title)->text, "Daily") == 0 &&
                  strcmp(Widget(g_body)->text, "Back saved") == 0,
              "relaunch preserves saved note");
}

static void TestNewNoteDailyAndMacros(void) {
    printf("-- new note/daily note/name collisions\n");
    NewHost(684, 1216, 0);
    SeedDir();
    LaunchApp();
    char date[16];
    LocalDateString(date, sizeof(date));
    char daily_path[160];
    snprintf(daily_path, sizeof(daily_path), "user/notes/%s.md", date);
    Tap("Today");
    MockCheck(g_view == VIEW_EDIT, "Today opens the daily note");
    char daily_bytes[32];
    snprintf(daily_bytes, sizeof(daily_bytes), "%s\n", date);
    MockCheck(FileIs(daily_path, daily_bytes), "daily note created at exact path");
    MockCheck(strcmp(Widget(g_title)->text, date) == 0, "daily title is the date");
    MockCheck(strcmp(HeaderText(), daily_path + 11) == 0, "daily file name shown");
    EditAndChange(g_body, "Today body");
    Tap("Save");
    char daily_saved[64];
    snprintf(daily_saved, sizeof(daily_saved), "%s\nToday body", date);
    MockCheck(FileIs(daily_path, daily_saved), "daily note edits save");
    Tap("Back");
    MockCheck(g_view == VIEW_LIST, "daily note closes to list");

    notes_datetime_t now;
    NowLocal(&now);
    char quick1[NOTES_NAME_MAX];
    char quick2[NOTES_NAME_MAX];
    char quick3[NOTES_NAME_MAX];
    MockCheck(notes_quick_name(&now, 1, quick1, sizeof(quick1)), "expected quick name");
    MockCheck(notes_quick_name(&now, 2, quick2, sizeof(quick2)), "expected collision name");
    MockCheck(notes_quick_name(&now, 3, quick3, sizeof(quick3)), "expected third name");

    Tap("New");
    MockCheck(g_view == VIEW_EDIT && strcmp(HeaderText(), "New note") == 0,
              "new note opens editor");
    EditAndChange(g_title, "My note");
    EditAndChange(g_body, "Hello");
    Tap("Save");
    char quick_path[160];
    snprintf(quick_path, sizeof(quick_path), "user/notes/%s", quick1);
    MockCheck(FileIs(quick_path, "My note\nHello"), "new note saved with generated name");
    MockCheck(strcmp(StatusText(), "Saved") == 0, "new note saved status");
    MockCheck(strcmp(HeaderText(), quick1) == 0, "new note header updates");

    Tap("Back");
    MockCheck(g_view == VIEW_LIST && RowIndex("My note") >= 0,
              "list rows map to the right sorted note after save");
    Tap("New");
    EditAndChange(g_title, "Second");
    EditAndChange(g_body, "x");
    Tap("Save");
    char quick2_path[160];
    snprintf(quick2_path, sizeof(quick2_path), "user/notes/%s", quick2);
    MockCheck(FileIs(quick2_path, "Second\nx"), "same-second collision gets -2 suffix");

    Tap("Back");
    MockCheck(g_view == VIEW_LIST && RowIndex("Second") >= 0,
              "list title mapping survives a second save");
    Tap("New");
    EditAndChange(g_title, "Never");
    FireEvent(g_title, MOS_EVENT_CHANGED);
    Tap("Cancel");
    MockCheck(g_view == VIEW_LIST, "cancel discards new note");
    char quick3_early[160];
    snprintf(quick3_early, sizeof(quick3_early), "user/notes/%s", quick3);
    MockCheck(FileNode(quick3_early) == NULL, "cancelled new note not written");

    Tap("New");
    Tap("Save");
    MockCheck(strcmp(StatusText(), "Nothing to save.") == 0, "empty new note refused");
    MockCheck(g_view == VIEW_EDIT, "empty new note stays in editor");

    EditAndChange(g_body, "No title body");
    Tap("Save");
    char quick3_path[160];
    snprintf(quick3_path, sizeof(quick3_path), "user/notes/%s", quick3);
    MockCheck(FileIs(quick3_path, "\nNo title body"), "note without title saves");
}

static void TestClockDegrade(void) {
    printf("-- clock/local-time degradation\n");
    NewHost(684, 1216, CapsWithout(MOS_CAP_LOCAL_TIME));
    SeedDir();
    SeedNote("fixed.md", "Fixed\nOld\n");
    LaunchApp();
    int32_t fs_before = g_mock_fs_count;
    Tap("Today");
    MockCheck(g_view == VIEW_LIST, "Today unavailable without local time");
    MockCheck(StatusContains("Clock") || StatusContains("date"), "explicit clock message");
    MockCheck(g_mock_fs_count == fs_before, "no daily note fabricated");
    Tap("New");
    EditAndChange(g_title, "No clock");
    Tap("Save");
    MockCheck(StatusContains("Clock unavailable"), "new note save refused without clock");
    MockCheck(g_view == VIEW_EDIT, "text kept in editor");
    MockCheck(strcmp(Widget(g_title)->text, "No clock") == 0, "accepted text kept");
    Tap("Cancel");
    int row = RowIndex("Fixed");
    TapRow(row);
    MockCheck(g_view == VIEW_EDIT, "existing note still opens without clock");
    EditAndChange(g_body, "New");
    Tap("Save");
    MockCheck(FileIs("user/notes/fixed.md", "Fixed\nNew"), "existing note saves without clock");
}

static void TestIntentsOkayAndMissing(void) {
    printf("-- intents: OK/invalid/missing\n");
    NewHost(684, 1216, 0);
    SeedDir();
    mos_intent_t in = MakeIntent(MOS_INTENT_OPEN_DAILY_NOTE);
    snprintf(in.date, sizeof(in.date), "%s", "2026-12-20");
    uint32_t id = QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_EDIT, "open-daily-note opens editor");
    MockCheck(FileIs("user/notes/2026-12-20.md", "2026-12-20\n"),
              "open-daily-note creates exact date file");
    MockCheck(g_finish_calls == 1 && g_finish_id == id &&
                  g_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "open-daily-note finishes OK once");
    MockCheck(g_take_calls == 1, "payload taken once");

    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("alpha.md", "Alpha\nBody\n");
    in = MakeIntent(MOS_INTENT_OPEN_PATH);
    snprintf(in.path, sizeof(in.path), "%s", "user/notes/alpha.md");
    id = QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_EDIT && strcmp(Widget(g_title)->text, "Alpha") == 0,
              "open-path opens public note");
    MockCheck(g_finish_calls == 1 && g_finish_id == id &&
                  g_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "open-path finishes OK once");
    MockCheck(FileIs("user/notes/alpha.md", "Alpha\nBody\n"), "open does not mutate note");

    NewHost(684, 1216, 0);
    SeedDir();
    in = MakeIntent(MOS_INTENT_OPEN_PATH);
    snprintf(in.path, sizeof(in.path), "%s", "user/notes/missing.md");
    id = QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_LIST, "missing open-path stays on list");
    MockCheck(g_finish_calls == 1 && g_finish_id == id &&
                  g_finish_outcome == MOS_INTENT_OUTCOME_FAILED,
              "missing open-path finishes FAILED once");
    MockCheck(StatusContains("not found"), "missing message is explicit");
    MockCheck(FileNode("user/notes/missing.md") == NULL, "missing file not created");

    NewHost(684, 1216, 0);
    SeedDir();
    in = MakeIntent(MOS_INTENT_OPEN_PATH);
    snprintf(in.path, sizeof(in.path), "%s", "user/../escape.md");
    id = QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_LIST, "invalid open-path stays on list");
    MockCheck(g_finish_calls == 1 && g_finish_outcome == MOS_INTENT_OUTCOME_INVALID,
              "invalid path finishes INVALID");
    MockCheck(g_take_calls == 1, "invalid intent taken once");
}

static void TestIntentsCaptureInsertCancel(void) {
    printf("-- quote capture/insert/cancel\n");
    NewHost(684, 1216, 0);
    SeedDir();
    mos_intent_t in = MakeIntent(MOS_INTENT_OPEN_DAILY_NOTE);
    snprintf(in.date, sizeof(in.date), "%s", "2026-12-21");
    snprintf(in.quote, sizeof(in.quote), "%s", "A selected passage");
    SetQuoteSource(&in, "Dune", "Frank Herbert", 3, 12, "dune-01", "A selected passage");
    uint32_t id = QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_CAPTURE, "quote intent opens capture");
    MockCheck(g_finish_calls == 0, "no finish before confirmation");
    MockCheck(FileIs("user/notes/2026-12-21.md", "2026-12-21\n"),
              "no automatic mutation before confirmation");
    MockCheck(RowContains(0, "Book: Dune"), "capture shows book");
    MockCheck(RowContains(RowIndex("Author"), "Frank Herbert"), "capture shows author");
    MockCheck(RowIndex("Chapter: 3") >= 0, "capture shows chapter");
    MockCheck(RowIndex("Page: 12") >= 0, "capture shows page");
    MockCheck(RowIndex("Book ID: dune-01") >= 0, "capture shows book id");
    MockCheck(RowIndex("A selected passage") >= 0, "capture shows quote");
    MockCheckBounds(684, 1216, "portrait capture bounds");
    Tap("Cancel");
    MockCheck(g_view == VIEW_EDIT, "capture cancel returns to editor");
    MockCheck(g_finish_calls == 1 && g_finish_id == id &&
                  g_finish_outcome == MOS_INTENT_OUTCOME_CANCELLED,
              "capture cancel finishes CANCELLED once");
    MockCheck(FileIs("user/notes/2026-12-21.md", "2026-12-21\n"),
              "cancel leaves note unchanged");

    /* Insert with intent.quote and no source metadata. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("quote.md", "Title\nBody\n");
    in = MakeIntent(MOS_INTENT_OPEN_PATH);
    snprintf(in.path, sizeof(in.path), "%s", "user/notes/quote.md");
    snprintf(in.quote, sizeof(in.quote), "%s", "A selected passage");
    id = QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_CAPTURE, "plain quote opens capture");
    MockCheck(FileIs("user/notes/quote.md", "Title\nBody\n"), "note untouched before Insert");
    MockCheck(RowIndex("(no book metadata)") >= 0, "missing metadata shown");
    Tap("Insert");
    MockCheck(g_view == VIEW_EDIT, "Insert returns to editor");
    MockCheck(g_finish_calls == 1 && g_finish_id == id &&
                  g_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "Insert finishes OK once");
    MockCheck(FileIs("user/notes/quote.md", "Title\nBody\n\n> A selected passage\n"),
              "plain blockquote inserted and saved");

    /* Insert with source quote + metadata. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("q.md", "Title\nBody\n");
    in = MakeIntent(MOS_INTENT_OPEN_PATH);
    snprintf(in.path, sizeof(in.path), "%s", "user/notes/q.md");
    SetQuoteSource(&in, "Dune", NULL, 3, 12, "dune-01", "From source");
    id = QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_CAPTURE, "source quote opens capture");
    MockCheck(FileIs("user/notes/q.md", "Title\nBody\n"), "source quote not auto-inserted");
    Tap("Insert");
    MockCheck(g_finish_calls == 1 && g_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "source quote insert finishes OK");
    const char* expected =
        "Title\nBody\n\n> From source\n>\n"
        "> - *Dune* - ch. 3 - p. 12\n\n"
        "<!-- mos-quote book_id=dune-01 chapter=3 page=12 -->\n";
    MockCheck(FileIs("user/notes/q.md", expected),
              "source blockquote with metadata and comment saved");

    /* Truncated source quote is refused, not silently truncated. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("t.md", "Title\nBody\n");
    in = MakeIntent(MOS_INTENT_OPEN_PATH);
    snprintf(in.path, sizeof(in.path), "%s", "user/notes/t.md");
    SetQuoteSource(&in, "Dune", NULL, 3, 12, "dune-01", "Partial");
    in.source.flags |= MOS_READING_CTX_TRUNCATED;
    id = QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_CAPTURE, "truncated quote opens capture");
    MockCheck(RowIndex("truncated") >= 0, "truncation warning shown");
    Tap("Insert");
    MockCheck(FileIs("user/notes/t.md", "Title\nBody\n"),
              "truncated quote does not mutate note");
    MockCheck(g_finish_calls == 0, "truncated insert does not finish");
    Tap("Cancel");
    MockCheck(g_finish_calls == 1 && g_finish_id == id &&
                  g_finish_outcome == MOS_INTENT_OUTCOME_CANCELLED,
              "cancel after refused insert finishes CANCELLED");

    /* Source flagged but malformed degrades: still capture by intent.quote. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("m.md", "Title\n");
    in = MakeIntent(MOS_INTENT_OPEN_PATH);
    snprintf(in.path, sizeof(in.path), "%s", "user/notes/m.md");
    snprintf(in.quote, sizeof(in.quote), "%s", "Intent quote");
    in.flags |= MOS_INTENT_FLAG_HAS_SOURCE;
    in.source.version = 0;
    id = QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_CAPTURE, "malformed source still captures intent quote");
    MockCheck(RowIndex("(no book metadata)") >= 0, "malformed source metadata ignored");
    Tap("Insert");
    MockCheck(g_finish_calls == 1 && g_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "degraded source still inserts");
    MockCheck(FileIs("user/notes/m.md", "Title\n> Intent quote\n"),
              "degraded source inserts blockquote");
}

static void TestIntentStaleBusyOldHost(void) {
    printf("-- intents: stale/busy/old host\n");
    /* Stale take: invalid id is remembered and not retried. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("alpha.md", "Alpha\nBody\n");
    mos_intent_t in = MakeIntent(MOS_INTENT_OPEN_PATH);
    snprintf(in.path, sizeof(in.path), "%s", "user/notes/alpha.md");
    uint32_t id = QueueIntent(&in);
    g_take_mode = 1;
    LaunchApp();
    MockCheck(g_view == VIEW_LIST, "stale take leaves the user on the list");
    MockCheck(g_take_calls == 1 && g_finish_calls == 0, "stale take never finishes");
    mos_app_resume(NULL);
    MockCheck(g_take_calls == 1, "stale request id not retried on resume");

    /* Stale finish: single attempt, app keeps working. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("alpha.md", "Alpha\nBody\n");
    in = MakeIntent(MOS_INTENT_OPEN_PATH);
    snprintf(in.path, sizeof(in.path), "%s", "user/notes/alpha.md");
    id = QueueIntent(&in);
    g_finish_mode = 1;
    LaunchApp();
    MockCheck(g_view == VIEW_EDIT, "stale finish still shows opened note");
    MockCheck(g_finish_calls == 1 && g_finish_id == id, "stale finish attempted once");
    mos_app_resume(NULL);
    MockCheck(g_finish_calls == 1, "stale finish not retried");
    MockCheck(FileIs("user/notes/alpha.md", "Alpha\nBody\n"), "stale finish keeps file");

    /* Busy host: no intent handling until a later poll succeeds. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("alpha.md", "Alpha\nBody\n");
    in = MakeIntent(MOS_INTENT_OPEN_PATH);
    snprintf(in.path, sizeof(in.path), "%s", "user/notes/alpha.md");
    id = QueueIntent(&in);
    g_status_mode = 1;
    LaunchApp();
    MockCheck(g_view == VIEW_LIST, "busy intent status leaves list usable");
    MockCheck(g_take_calls == 0 && g_finish_calls == 0, "busy host takes nothing");
    MockCheck(RowIndex("Alpha") >= 0, "busy host list still works");
    g_status_mode = 0;
    mos_app_resume(NULL);
    MockCheck(g_view == VIEW_EDIT, "retry after busy opens note");
    MockCheck(g_finish_calls == 1 && g_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "retry after busy finishes OK");

    /* Short API table: intent fields and local time are absent. */
    NewHost(684, 1216, 0);
    MockApi()->struct_size = (uint32_t)offsetof(struct mos_api, reading_context_get);
    SeedDir();
    SeedNote("alpha.md", "Alpha\nBody\n");
    in = MakeIntent(MOS_INTENT_OPEN_PATH);
    snprintf(in.path, sizeof(in.path), "%s", "user/notes/alpha.md");
    id = QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_LIST, "short old API table starts on list");
    MockCheck(g_take_calls == 0 && g_finish_calls == 0, "short old table calls no intents");
    MockCheck(RowIndex("Alpha") >= 0, "short old table lists notes");
    Tap("Today");
    MockCheck(StatusContains("Clock") || StatusContains("date"),
              "short old table degrades local time");
    (void)id;

    /* Capability bit absent: fields exist but intents are not available. */
    NewHost(684, 1216, CapsWithout(MOS_CAP_INTENTS));
    SeedDir();
    SeedNote("alpha.md", "Alpha\nBody\n");
    in = MakeIntent(MOS_INTENT_OPEN_PATH);
    snprintf(in.path, sizeof(in.path), "%s", "user/notes/alpha.md");
    QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_LIST && g_take_calls == 0 && g_finish_calls == 0,
              "missing MOS_CAP_INTENTS degrades to list");

    /* Very short table: text_area_ex also absent; base editing still works. */
    NewHost(684, 1216, 0);
    MockApi()->struct_size = (uint32_t)offsetof(struct mos_api, text_area_ex);
    SeedDir();
    SeedNote("old.md", "Old\nBody\n");
    LaunchApp();
    MockCheck(g_view == VIEW_LIST && RowContains(RowIndex("Old"), "Old"),
              "ABI 2.1-length table still lists notes");
    TapRow(RowIndex("Old"));
    MockCheck(g_view == VIEW_EDIT, "short table opens editor with text_area fallback");
    EditAndChange(g_body, "Old new");
    Tap("Save");
    MockCheck(FileIs("user/notes/old.md", "Old\nOld new"), "short table saves");
}

static void TestEditNoteInPlace(void) {
    printf("-- edit-note: nested in place, metadata preserved\n");
    NewHost(684, 1216, 0);
    SeedDir();
    MockFsAddDir("user/notes/projects");
    MockFsAddDir("user/voicenotes");
    const char* original =
        "# Plan\nTags: #work #shared\nSee [[Other Note]] and [voice](../voicenotes/x.wav)\n"
        "<!-- mos-quote book_id=dune-01 chapter=1 page=2 -->\n";
    SeedNote("projects/plan.md", original);
    mos_intent_t in = MakeEditNoteIntent("user/notes/projects/plan.md", 0);
    uint32_t id = QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_EDIT, "edit-note opens the nested note in place");
    MockCheck(strcmp(Widget(g_title)->text, "# Plan") == 0, "nested title loaded");
    MockCheck(strstr(Widget(g_body)->text, "[[Other Note]]") != NULL &&
                  strstr(Widget(g_body)->text, "#work") != NULL &&
                  strstr(Widget(g_body)->text, "[voice](../voicenotes/x.wav)") != NULL,
              "tags/wiki/attachment text loaded");
    MockCheck(g_finish_calls == 1 && g_finish_id == id &&
                  g_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "non-return edit-note finishes OK after open");
    MockCheck(FileIs("user/notes/projects/plan.md", original),
              "opening does not mutate the nested note");
    MockCheck(FileNode("user/notes/plan.md") == NULL, "note is not copied to the notes root");
    EditAndChange(g_body, "Tags: #work #shared\nSee [[Other Note]] and "
                          "[voice](../voicenotes/x.wav)\n"
                          "<!-- mos-quote book_id=dune-01 chapter=1 page=2 -->\nEdited line");
    Tap("Save");
    MockCheck(FileIs("user/notes/projects/plan.md",
                     "# Plan\nTags: #work #shared\nSee [[Other Note]] and "
                     "[voice](../voicenotes/x.wav)\n"
                     "<!-- mos-quote book_id=dune-01 chapter=1 page=2 -->\nEdited line"),
              "edited nested note keeps tags, wiki links, attachment link and metadata");
    MockCheck(FileNode("user/notes/plan.md") == NULL, "save stays at the original path");
    MockCheck(g_finish_calls == 1, "non-return edit does not finish again on save");
    Tap("Cancel");
    MockCheck(g_view == VIEW_LIST, "Cancel returns to the list");
}

static void TestEditNoteDeferredReturn(void) {
    printf("-- edit-note: RETURN_TO_ORIGIN finish timing\n");
    const char* base = "Title\nBody [[Wiki]] #tag [a](../x.txt)\n";
    mos_intent_t in;
    uint32_t id;

    /* Pending through the edit session, OK on Save exactly once. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("sub/note.md", base);
    in = MakeEditNoteIntent("user/notes/sub/note.md", MOS_INTENT_FLAG_RETURN_TO_ORIGIN);
    id = QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_EDIT, "deferred edit opens nested note");
    MockCheck(g_finish_calls == 0, "deferred intent stays pending at open");
    MockCheck(FileIs("user/notes/sub/note.md", base), "deferred open leaves bytes");
    mos_app_resume(NULL);
    MockCheck(g_take_calls == 1 && g_finish_calls == 0,
              "resume neither retakes nor finishes a pending edit");
    EditAndChange(g_body, "Body [[Wiki]] #tag [a](../x.txt)\nAdded");
    Tap("Save");
    MockCheck(g_finish_calls == 1 && g_finish_id == id &&
                  g_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "deferred Save finishes OK once");
    MockCheck(FileIs("user/notes/sub/note.md",
                     "Title\nBody [[Wiki]] #tag [a](../x.txt)\nAdded"),
              "deferred Save persists edits and keeps links");
    mos_app_resume(NULL);
    MockCheck(g_finish_calls == 1, "resume after deferred finish does not finish again");

    /* Back saves and finishes OK. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("sub/note.md", base);
    in = MakeEditNoteIntent("user/notes/sub/note.md", MOS_INTENT_FLAG_RETURN_TO_ORIGIN);
    id = QueueIntent(&in);
    LaunchApp();
    EditAndChange(g_body, "Back edit");
    Tap("Back");
    MockCheck(g_finish_calls == 1 && g_finish_id == id &&
                  g_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "deferred Back after save finishes OK once");
    MockCheck(FileIs("user/notes/sub/note.md", "Title\nBack edit"),
              "deferred Back persists edits");
    MockCheck(g_view == VIEW_LIST, "deferred Back returns to list");

    /* Back with no edits leaves saved content and finishes OK. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("sub/note.md", base);
    in = MakeEditNoteIntent("user/notes/sub/note.md", MOS_INTENT_FLAG_RETURN_TO_ORIGIN);
    id = QueueIntent(&in);
    LaunchApp();
    Tap("Back");
    MockCheck(g_finish_calls == 1 && g_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "deferred Back without edits finishes OK");
    MockCheck(FileIs("user/notes/sub/note.md", base), "unchanged note stays intact");

    /* Cancel discards and finishes CANCELLED. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("sub/note.md", base);
    in = MakeEditNoteIntent("user/notes/sub/note.md", MOS_INTENT_FLAG_RETURN_TO_ORIGIN);
    id = QueueIntent(&in);
    LaunchApp();
    EditAndChange(g_body, "Changed then discarded");
    Tap("Cancel");
    MockCheck(g_finish_calls == 1 && g_finish_id == id &&
                  g_finish_outcome == MOS_INTENT_OUTCOME_CANCELLED,
              "deferred Cancel finishes CANCELLED once");
    MockCheck(FileIs("user/notes/sub/note.md", base), "Cancel leaves the note unchanged");
    MockCheck(g_view == VIEW_LIST, "Cancel returns to list");

    /* App close (pause) without a save finishes CANCELLED. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("sub/note.md", base);
    in = MakeEditNoteIntent("user/notes/sub/note.md", MOS_INTENT_FLAG_RETURN_TO_ORIGIN);
    id = QueueIntent(&in);
    LaunchApp();
    mos_app_pause(NULL);
    MockCheck(g_finish_calls == 1 && g_finish_outcome == MOS_INTENT_OUTCOME_CANCELLED,
              "deferred close without save finishes CANCELLED");
    MockCheck(FileIs("user/notes/sub/note.md", base), "close without save leaves bytes");

    /* App close (pause) autosaves a dirty editor and finishes OK. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("sub/note.md", base);
    in = MakeEditNoteIntent("user/notes/sub/note.md", MOS_INTENT_FLAG_RETURN_TO_ORIGIN);
    id = QueueIntent(&in);
    LaunchApp();
    EditAndChange(g_body, "Paused edit");
    mos_app_pause(NULL);
    MockCheck(g_finish_calls == 1 && g_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "deferred close after autosave finishes OK");
    MockCheck(FileIs("user/notes/sub/note.md", "Title\nPaused edit"),
              "deferred close autosave persists edits");

    /* App close whose autosave fails finishes FAILED and keeps the file. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("sub/note.md", base);
    in = MakeEditNoteIntent("user/notes/sub/note.md", MOS_INTENT_FLAG_RETURN_TO_ORIGIN);
    id = QueueIntent(&in);
    LaunchApp();
    EditAndChange(g_body, "Paused fail");
    MockApi()->file_rename = FailRenameIO;
    mos_app_pause(NULL);
    MockCheck(g_finish_calls == 1 && g_finish_outcome == MOS_INTENT_OUTCOME_FAILED,
              "deferred close with failed save finishes FAILED");
    MockCheck(FileIs("user/notes/sub/note.md", base), "failed pause save keeps live file");
    MockApi()->file_rename = MockFileRename;

    /* Explicit Save failure finishes FAILED once and keeps editor/live bytes. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("sub/note.md", base);
    in = MakeEditNoteIntent("user/notes/sub/note.md", MOS_INTENT_FLAG_RETURN_TO_ORIGIN);
    id = QueueIntent(&in);
    LaunchApp();
    EditAndChange(g_body, "Save fail text");
    MockApi()->file_rename = FailRenameIO;
    Tap("Save");
    MockCheck(g_finish_calls == 1 && g_finish_id == id &&
                  g_finish_outcome == MOS_INTENT_OUTCOME_FAILED,
              "deferred save failure finishes FAILED once");
    MockCheck(FileIs("user/notes/sub/note.md", base), "failed save keeps live file");
    MockCheck(g_view == VIEW_EDIT && strcmp(Widget(g_body)->text, "Save fail text") == 0,
              "failed save keeps editor text");
    MockApi()->file_rename = MockFileRename;
    Tap("Cancel");
    MockCheck(g_finish_calls == 1, "no second finish after failed deferred save");

    /* Open failure finishes FAILED and creates nothing. */
    NewHost(684, 1216, 0);
    SeedDir();
    in = MakeEditNoteIntent("user/notes/missing.md", MOS_INTENT_FLAG_RETURN_TO_ORIGIN);
    id = QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_LIST, "missing deferred edit stays on list");
    MockCheck(g_finish_calls == 1 && g_finish_id == id &&
                  g_finish_outcome == MOS_INTENT_OUTCOME_FAILED,
              "missing deferred edit finishes FAILED once");
    MockCheck(FileNode("user/notes/missing.md") == NULL, "missing edit creates no file");
    MockCheck(StatusContains("not found"), "missing edit is explained");

    /* Read error on an existing deferred target finishes FAILED. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("raw.md", base);
    in = MakeEditNoteIntent("user/notes/raw.md", MOS_INTENT_FLAG_RETURN_TO_ORIGIN);
    id = QueueIntent(&in);
    g_block_open_path = "user/notes/raw.md";
    MockApi()->file_open = FailFileOpen;
    LaunchApp();
    MockCheck(g_view == VIEW_LIST && g_finish_calls == 1 &&
                  g_finish_outcome == MOS_INTENT_OUTCOME_FAILED,
              "deferred read failure finishes FAILED once");
    MockCheck(FileIs("user/notes/raw.md", base), "read failure keeps note bytes");
}

static void TestEditNoteCreateNewAndDaily(void) {
    printf("-- edit-note CREATE_NEW/daily creation on save\n");
    const char* base = "Keep\nBody\n";
    mos_intent_t in;
    uint32_t id;

    /* CREATE_NEW on an existing file edits it and never truncates. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("keep.md", base);
    in = MakeEditNoteIntent("user/notes/keep.md",
                            MOS_INTENT_FLAG_CREATE_NEW | MOS_INTENT_FLAG_RETURN_TO_ORIGIN);
    id = QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_EDIT && strcmp(Widget(g_title)->text, "Keep") == 0,
              "CREATE_NEW on an existing note opens it");
    MockCheck(g_finish_calls == 0, "existing CREATE_NEW edit stays pending");
    MockCheck(FileIs("user/notes/keep.md", base), "CREATE_NEW does not truncate existing bytes");
    Tap("Cancel");
    MockCheck(g_finish_calls == 1 && g_finish_id == id &&
                  g_finish_outcome == MOS_INTENT_OUTCOME_CANCELLED,
              "cancelled existing CREATE_NEW finishes CANCELLED");
    MockCheck(FileIs("user/notes/keep.md", base), "existing bytes survive cancel");

    /* New targeted note in a nested folder is created only on Save. */
    NewHost(684, 1216, 0);
    SeedDir();
    in = MakeEditNoteIntent("user/notes/projects/new.md", MOS_INTENT_FLAG_CREATE_NEW);
    id = QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_EDIT, "CREATE_NEW opens an empty targeted editor");
    MockCheck(FileNode("user/notes/projects/new.md") == NULL, "no file before save");
    MockCheck(g_finish_calls == 1 && g_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "non-return CREATE_NEW finishes OK after open");
    EditAndChange(g_title, "New nested");
    EditAndChange(g_body, "Body");
    Tap("Save");
    MockCheck(FileIs("user/notes/projects/new.md", "New nested\nBody"),
              "targeted nested note created on save");
    MockCheck(g_finish_calls == 1, "non-return CREATE_NEW does not finish again");

    /* Cancel on a new targeted note leaves no file. */
    NewHost(684, 1216, 0);
    SeedDir();
    in = MakeEditNoteIntent("user/notes/cancel.md",
                            MOS_INTENT_FLAG_CREATE_NEW | MOS_INTENT_FLAG_RETURN_TO_ORIGIN);
    id = QueueIntent(&in);
    LaunchApp();
    MockCheck(g_finish_calls == 0, "pending CREATE_NEW cancel session");
    EditAndChange(g_title, "Nope");
    Tap("Cancel");
    MockCheck(g_finish_calls == 1 && g_finish_outcome == MOS_INTENT_OUTCOME_CANCELLED,
              "cancelled CREATE_NEW finishes CANCELLED");
    MockCheck(FileNode("user/notes/cancel.md") == NULL, "cancel leaves no new file");

    /* Back with no content leaves no file and finishes OK. */
    NewHost(684, 1216, 0);
    SeedDir();
    in = MakeEditNoteIntent("user/notes/backempty.md",
                            MOS_INTENT_FLAG_CREATE_NEW | MOS_INTENT_FLAG_RETURN_TO_ORIGIN);
    id = QueueIntent(&in);
    LaunchApp();
    Tap("Back");
    MockCheck(g_finish_calls == 1 && g_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "unchanged CREATE_NEW Back finishes OK");
    MockCheck(FileNode("user/notes/backempty.md") == NULL, "Back with no content leaves no file");

    /* Save with no content is a no-op: no file, session stays open. */
    NewHost(684, 1216, 0);
    SeedDir();
    in = MakeEditNoteIntent("user/notes/nothing.md",
                            MOS_INTENT_FLAG_CREATE_NEW | MOS_INTENT_FLAG_RETURN_TO_ORIGIN);
    id = QueueIntent(&in);
    LaunchApp();
    Tap("Save");
    MockCheck(FileNode("user/notes/nothing.md") == NULL, "empty save leaves no new file");
    MockCheck(g_finish_calls == 0 && g_view == VIEW_EDIT,
              "nothing-to-save keeps the deferred session open");
    Tap("Cancel");
    MockCheck(g_finish_calls == 1 && g_finish_outcome == MOS_INTENT_OUTCOME_CANCELLED,
              "cancel after empty save finishes CANCELLED");
    MockCheck(FileNode("user/notes/nothing.md") == NULL, "still no new file");

    /* Failed creation finishes FAILED, keeps editor, and leaves no file. */
    NewHost(684, 1216, 0);
    SeedDir();
    in = MakeEditNoteIntent("user/notes/newdir/n.md",
                            MOS_INTENT_FLAG_CREATE_NEW | MOS_INTENT_FLAG_RETURN_TO_ORIGIN);
    id = QueueIntent(&in);
    LaunchApp();
    EditAndChange(g_title, "Dir");
    MockApi()->dir_create = FailDirCreate;
    Tap("Save");
    MockCheck(g_finish_calls == 1 && g_finish_outcome == MOS_INTENT_OUTCOME_FAILED,
              "failed target creation finishes FAILED once");
    MockCheck(FileNode("user/notes/newdir/n.md") == NULL, "failed creation leaves no file");
    MockCheck(g_view == VIEW_EDIT && strcmp(Widget(g_title)->text, "Dir") == 0,
              "failed creation keeps editor text");
    MockApi()->dir_create = MockDirCreate;
    Tap("Save");
    MockCheck(FileIs("user/notes/newdir/n.md", "Dir\n"), "retry creates the note");
    MockCheck(g_finish_calls == 1, "retry after failed finish does not finish again");

    /* edit-daily-note missing target: no file at open, created on Save. */
    NewHost(684, 1216, 0);
    SeedDir();
    in = MakeEditDailyIntent("2026-12-22", MOS_INTENT_FLAG_RETURN_TO_ORIGIN);
    id = QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_EDIT && strcmp(Widget(g_title)->text, "2026-12-22") == 0,
              "edit-daily-note opens the exact date editor");
    MockCheck(FileNode("user/notes/2026-12-22.md") == NULL,
              "daily note is not created before save");
    MockCheck(g_finish_calls == 0, "deferred daily edit stays pending");
    EditAndChange(g_body, "Daily entry");
    Tap("Save");
    MockCheck(g_finish_calls == 1 && g_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "daily Save finishes OK once");
    MockCheck(FileIs("user/notes/2026-12-22.md", "2026-12-22\nDaily entry"),
              "daily note created at the exact path on save");

    /* edit-daily-note existing target: cancel leaves it unchanged. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("2026-12-23.md", "2026-12-23\nExisting\n");
    in = MakeEditDailyIntent("2026-12-23", MOS_INTENT_FLAG_RETURN_TO_ORIGIN);
    id = QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_EDIT && strcmp(Widget(g_title)->text, "2026-12-23") == 0,
              "edit-daily-note opens an existing daily note");
    EditAndChange(g_body, "Changed");
    Tap("Cancel");
    MockCheck(g_finish_calls == 1 && g_finish_outcome == MOS_INTENT_OUTCOME_CANCELLED,
              "cancelled daily edit finishes CANCELLED");
    MockCheck(FileIs("user/notes/2026-12-23.md", "2026-12-23\nExisting\n"),
              "cancelled daily edit leaves bytes");

    /* Non-return edit-daily-note finishes immediately after opening. */
    NewHost(684, 1216, 0);
    SeedDir();
    in = MakeEditDailyIntent("2026-12-24", 0);
    id = QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_EDIT && g_finish_calls == 1 &&
                  g_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "non-return edit-daily-note finishes OK after open");
    MockCheck(FileNode("user/notes/2026-12-24.md") == NULL,
              "non-return daily edit creates nothing before save");
}

static void TestEditIntentsReadOnlyAndOldHost(void) {
    printf("-- edit intents: frontmatter read-only, validation, old host\n");
    const char* meta = "---\ntags: [a, b]\n---\n# Title\nBody\n";
    mos_intent_t in;
    uint32_t id;

    /* Frontmatter/metadata note refuses lossy edits read-only. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("meta.md", meta);
    in = MakeEditNoteIntent("user/notes/meta.md",
                            MOS_INTENT_FLAG_CREATE_NEW | MOS_INTENT_FLAG_RETURN_TO_ORIGIN);
    id = QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_EDIT, "frontmatter note opens in the editor");
    MockCheck(strcmp(Widget(g_title)->text, "---") == 0, "frontmatter delimiter kept as line 1");
    MockCheck(g_finish_calls == 0, "read-only deferred edit stays pending");
    EditAndChange(g_body, "tags: [a, b]\n---\n# Title\nChanged");
    Tap("Save");
    MockCheck(FileIs("user/notes/meta.md", meta), "read-only edit never rewrites frontmatter");
    MockCheck(g_finish_calls == 1 && g_finish_id == id &&
                  g_finish_outcome == MOS_INTENT_OUTCOME_FAILED,
              "read-only save refusal finishes FAILED once");
    MockCheck(StatusContains("frontmatter"), "read-only refusal is explained");
    MockCheck(g_view == VIEW_EDIT, "editor stays open after refusal");
    Tap("Cancel");
    MockCheck(g_finish_calls == 1, "no second finish after read-only refusal");
    MockCheck(FileIs("user/notes/meta.md", meta), "frontmatter note stays intact");

    /* Invalid edit-note payload paths (bypassing host submit validation). */
    const char* bad_paths[] = {"user/notes/../escape.md", "user/other/a.md",
                               "user/notes/a.txt", "user/notes/.hidden/a.md"};
    for (int i = 0; i < 4; ++i) {
        NewHost(684, 1216, 0);
        SeedDir();
        in = MakeEditNoteIntent("user/notes/ok.md", 0);
        QueueIntent(&in);
        snprintf(g_mock_intent_payload.path, sizeof(g_mock_intent_payload.path), "%s",
                 bad_paths[i]);
        LaunchApp();
        MockCheck(g_view == VIEW_LIST, "invalid edit-note path stays on list");
        MockCheck(g_take_calls == 1 && g_finish_calls == 1 &&
                      g_finish_outcome == MOS_INTENT_OUTCOME_INVALID,
                  "invalid edit-note path finishes INVALID");
        MockCheck(FileNode("user/notes/ok.md") == NULL && FileNode(bad_paths[i]) == NULL,
                  "invalid edit-note path creates no file");
    }

    /* Invalid daily date and invalid flag combinations are rejected. */
    NewHost(684, 1216, 0);
    SeedDir();
    in = MakeEditDailyIntent("2026-12-25", 0);
    QueueIntent(&in);
    snprintf(g_mock_intent_payload.date, sizeof(g_mock_intent_payload.date), "%s", "2026-2-1");
    LaunchApp();
    MockCheck(g_view == VIEW_LIST && g_finish_calls == 1 &&
                  g_finish_outcome == MOS_INTENT_OUTCOME_INVALID,
              "invalid edit-daily-note date finishes INVALID");
    NewHost(684, 1216, 0);
    SeedDir();
    in = MakeEditNoteIntent("user/notes/ok.md", MOS_INTENT_FLAG_CREATE_NEW);
    QueueIntent(&in);
    /* Host replay: the stored request is a daily edit carrying CREATE_NEW. */
    g_mock_intent_action = MOS_INTENT_EDIT_DAILY_NOTE;
    g_mock_intent_payload.action = MOS_INTENT_EDIT_DAILY_NOTE;
    snprintf(g_mock_intent_payload.date, sizeof(g_mock_intent_payload.date), "%s", "2026-12-25");
    LaunchApp();
    MockCheck(g_view == VIEW_LIST && g_finish_calls == 1 &&
                  g_finish_outcome == MOS_INTENT_OUTCOME_INVALID,
              "CREATE_NEW on edit-daily-note is rejected INVALID");
    MockCheck(FileNode("user/notes/2026-12-25.md") == NULL,
              "rejected daily edit creates no file");
    NewHost(684, 1216, 0);
    SeedDir();
    in = MakeEditNoteIntent("user/notes/ok.md", 0);
    QueueIntent(&in);
    g_mock_intent_payload.flags = 0x80000000u;
    LaunchApp();
    MockCheck(g_view == VIEW_LIST && g_finish_calls == 1 &&
                  g_finish_outcome == MOS_INTENT_OUTCOME_INVALID,
              "unknown edit-note flag bit is rejected INVALID");

    /* Old host without the notebook handoff cap: edit requests are not taken. */
    NewHost(684, 1216, CapsWithout(MOS_CAP_INTENT_NOTE_HANDOFF));
    SeedDir();
    SeedNote("alpha.md", "Alpha\nBody\n");
    in = MakeEditNoteIntent("user/notes/alpha.md", MOS_INTENT_FLAG_RETURN_TO_ORIGIN);
    QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_LIST && g_take_calls == 0 && g_finish_calls == 0,
              "missing handoff cap leaves edit request to the host");
    MockCheck(RowIndex("Alpha") >= 0, "list still works without handoff cap");
    MockCheck(FileIs("user/notes/alpha.md", "Alpha\nBody\n"), "old host leaves note bytes");

    /* The same old host still handles the existing open actions. */
    NewHost(684, 1216, CapsWithout(MOS_CAP_INTENT_NOTE_HANDOFF));
    SeedDir();
    SeedNote("alpha.md", "Alpha\nBody\n");
    in = MakeIntent(MOS_INTENT_OPEN_PATH);
    snprintf(in.path, sizeof(in.path), "%s", "user/notes/alpha.md");
    id = QueueIntent(&in);
    LaunchApp();
    MockCheck(g_view == VIEW_EDIT && g_finish_calls == 1 && g_finish_id == id &&
                  g_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "old host still opens notes via open-path");
}

static void TestAnnotationsAndLinks(void) {
    printf("-- annotations and attachment links\n");
    NewHost(684, 1216, 0);
    SeedDir();
    MockFsAddDir("user/voicenotes");
    SeedNote("annot.md",
             "Annot\n> Quoted passage\n>\n> \xE2\x80\x94 *B* \xE2\x80\x94 ch. 2 \xE2\x80\x94 p. 5\n\n"
             "<!-- mos-quote book_id=b1 chapter=2 page=5 -->\n\n"
             "[voice](../voicenotes/a.wav)\n"
             "[miss](../voicenotes/no.wav)\n"
             "[esc](../../apps/x.md)\n"
             "[sch](http://x/y)\n"
             "[sp](<../my%20file.txt>)\n");
    MockFsAddFile("user/voicenotes/a.wav", "RIFF");
    MockFsAddFile("user/my file.txt", "text");
    LaunchApp();
    TapRow(RowIndex("Annot"));
    MockCheck(g_view == VIEW_EDIT, "annotation note opens");
    Tap("Links");
    MockCheck(g_view == VIEW_ANNOT, "Links view opens");
    MockCheck(RowIndex("Quotes") >= 0, "quote section shown");
    MockCheck(RowIndex("Quoted passage") >= 0, "quote text shown");
    MockCheck(RowIndex("mos-quote book_id=b1 chapter=2 page=5") >= 0,
              "quote metadata shown");
    MockCheck(RowIndex("Attachment links") >= 0, "links section shown");
    MockCheck(RowIndex("[found]") >= 0, "existing attachment marked found");
    MockCheck(RowIndex("[missing]") >= 0, "missing attachment marked missing");
    MockCheck(RowIndex("[invalid link]") >= 0, "invalid links marked invalid");
    MockCheck(RowIndex("my file.txt") >= 0, "decoded attachment target shown");
    MockCheckBounds(684, 1216, "portrait annotations bounds");
    Tap("Back");
    MockCheck(g_view == VIEW_EDIT && strcmp(Widget(g_title)->text, "Annot") == 0,
              "Back returns to editor unchanged");
}

static void TestStorageReadFailures(void) {
    printf("-- storage/permission/read recovery\n");
    /* Ambiguous open error must not become an empty note or overwrite it. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("real.md", "Real\nKeep\n");
    g_block_open_path = "user/notes/real.md";
    MockApi()->file_open = FailFileOpen;
    LaunchApp();
    MockCheck(g_view == VIEW_LIST, "ambiguous open keeps list");
    MockCheck(RowIndex("unreadable") >= 0, "unreadable note marked");
    MockCheck(StatusContains("unreadable"), "unreadable count shown");
    TapRow(0);
    MockCheck(g_view == VIEW_LIST, "failed open does not enter editor");
    MockCheck(StatusContains("Could not read"), "failed open is explicit");
    MockCheck(FileIs("user/notes/real.md", "Real\nKeep\n"), "failed open keeps bytes");
    MockApi()->file_open = MockFileOpen;
    TapRow(RowIndex("real.md"));
    MockCheck(g_view == VIEW_EDIT, "recovered open works after restore");
    MockCheck(FileIs("user/notes/real.md", "Real\nKeep\n"), "recovered open keeps bytes");

    /* Read error (not EOF) is never treated as empty. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("real.md", "Real\nKeep\n");
    g_fail_reads = 1;
    MockApi()->file_read = FailFileRead;
    LaunchApp();
    MockCheck(RowIndex("unreadable") >= 0, "read error marked unreadable");
    TapRow(0);
    MockCheck(g_view == VIEW_LIST && StatusContains("Could not read"),
              "read error does not open empty note");
    MockCheck(FileIs("user/notes/real.md", "Real\nKeep\n"), "read error keeps bytes");

    /* Listing denied. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("x.md", "X\n");
    g_dirlist_mode = 1;
    MockApi()->dir_list = FailDirList;
    LaunchApp();
    MockCheck(g_view == VIEW_LIST, "denied list keeps UI");
    MockCheck(StatusContains("Permission denied"), "denied list explains");
    MockCheck(g_mock_row_count == 1 && RowContains(0, "could not be loaded"),
              "denied list shows unavailable state");
    MockCheck(FileIs("user/notes/x.md", "X\n"), "denied list keeps file");

    /* Listing IO error. */
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("x.md", "X\n");
    g_dirlist_mode = 2;
    MockApi()->dir_list = FailDirList;
    LaunchApp();
    MockCheck(StatusContains("Storage error"), "IO list error explains");
    MockCheck(FileIs("user/notes/x.md", "X\n"), "IO list error keeps file");
}

/* A folder larger than the listing (over NOTES_MAX_NOTES entries or the JSON
 * buffer) must still open, create daily and quick notes, and never overwrite. */
static void TestLargeFolder(void) {
    printf("-- notes folder too large to list\n");
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("real.md", "Real\nKeep\n");
    LaunchApp();
    g_dirlist_mode = 3;
    MockApi()->dir_list = FailDirList;
    TapRow(RowIndex("Real"));
    MockCheck(g_view == VIEW_EDIT, "large folder: existing note opens");
    MockCheck(strstr(Widget(g_body)->text, "Keep") != NULL,
              "large folder: existing note content loaded");
    Tap("Back");

    char date[16];
    LocalDateString(date, sizeof(date));
    char daily_path[160];
    snprintf(daily_path, sizeof(daily_path), "user/notes/%s.md", date);
    char daily_bytes[32];
    snprintf(daily_bytes, sizeof(daily_bytes), "%s\n", date);
    Tap("Today");
    MockCheck(g_view == VIEW_EDIT, "large folder: Today creates the daily note");
    MockCheck(FileIs(daily_path, daily_bytes), "large folder: daily note at exact path");
    EditAndChange(g_body, "Kept");
    Tap("Save");
    char daily_saved[64];
    snprintf(daily_saved, sizeof(daily_saved), "%s\nKept", date);
    MockCheck(FileIs(daily_path, daily_saved), "large folder: daily note saves");
    Tap("Back");
    Tap("Today");
    MockCheck(g_view == VIEW_EDIT, "large folder: Today reopens the daily note");
    MockCheck(FileIs(daily_path, daily_saved), "large folder: reopening keeps the daily note");
    Tap("Back");

    notes_datetime_t now;
    NowLocal(&now);
    char quick1[NOTES_NAME_MAX];
    char quick2[NOTES_NAME_MAX];
    MockCheck(notes_quick_name(&now, 1, quick1, sizeof(quick1)) &&
                  notes_quick_name(&now, 2, quick2, sizeof(quick2)),
              "large folder: expected quick names");
    char quick1_path[160];
    char quick2_path[160];
    snprintf(quick1_path, sizeof(quick1_path), "user/notes/%s", quick1);
    snprintf(quick2_path, sizeof(quick2_path), "user/notes/%s", quick2);
    SeedNote(quick1, "Taken\nDo not touch");
    Tap("New");
    EditAndChange(g_title, "Big");
    EditAndChange(g_body, "Body");
    Tap("Save");
    MockCheck(FileIs(quick1_path, "Taken\nDo not touch"), "large folder: taken name kept");
    MockCheck(FileIs(quick2_path, "Big\nBody"), "large folder: quick note takes the next name");
    MockCheck(strcmp(StatusText(), "Saved") == 0, "large folder: quick note saved status");

    /* Without exclusive create there is no safe proof of absence: refuse. */
    NewHost(684, 1216, CapsWithout(0));
    SeedDir();
    LaunchApp();
    g_dirlist_mode = 3;
    MockApi()->dir_list = FailDirList;
    Tap("New");
    EditAndChange(g_title, "Old host");
    EditAndChange(g_body, "x");
    Tap("Save");
    MockCheck(StatusContains("Could not list"), "large folder, old host: save refused");
    MockCheck(g_view == VIEW_EDIT, "large folder, old host: editor kept");
}

static void TestSaveRecovery(void) {
    printf("-- save/permission/IO/full/short-write recovery\n");
    NewHost(684, 1216, 0);
    SeedDir();
    SeedNote("live.md", "Live\nKeep\n");
    LaunchApp();
    TapRow(RowIndex("Live"));
    MockCheck(g_view == VIEW_EDIT, "live note opens");
    EditAndChange(g_body, "Changed");
    MockCheck(g_dirty, "edit marked dirty");

    MockApi()->file_rename = FailRenameIO;
    Tap("Save");
    MockCheck(StatusContains("Storage error"), "rename IO reports error");
    MockCheck(FileIs("user/notes/live.md", "Live\nKeep\n"), "rename IO keeps live file");
    MockCheck(!AnyTemp(), "rename IO cleans temp");
    MockCheck(g_view == VIEW_EDIT && strcmp(Widget(g_body)->text, "Changed") == 0,
              "rename IO keeps live editor text");
    MockCheck(g_dirty, "rename IO keeps dirty state");

    MockApi()->file_rename = FailRenameDenied;
    Tap("Save");
    MockCheck(StatusContains("Permission denied"), "rename denied reports error");
    MockCheck(FileIs("user/notes/live.md", "Live\nKeep\n"), "rename denied keeps live file");
    MockCheck(strcmp(Widget(g_body)->text, "Changed") == 0, "denied keeps editor text");

    MockApi()->file_rename = MockFileRename;
    MockApi()->file_write = FailWriteFull;
    Tap("Save");
    MockCheck(StatusContains("full"), "full storage reports error");
    MockCheck(FileIs("user/notes/live.md", "Live\nKeep\n"), "full storage keeps live file");
    MockCheck(!AnyTemp(), "full storage cleans temp");
    MockCheck(strcmp(Widget(g_body)->text, "Changed") == 0, "full keeps editor text");

    MockApi()->file_write = FailWriteShort;
    Tap("Save");
    MockCheck(StatusContains("Storage error"), "short write reports error");
    MockCheck(FileIs("user/notes/live.md", "Live\nKeep\n"), "short write keeps live file");
    MockCheck(!AnyTemp(), "short write cleans temp");
    MockCheck(strcmp(Widget(g_body)->text, "Changed") == 0, "short write keeps editor text");

    MockApi()->file_write = MockFileWrite;
    Tap("Save");
    MockCheck(strcmp(StatusText(), "Saved") == 0, "save succeeds after recovery");
    MockCheck(FileIs("user/notes/live.md", "Live\nChanged"), "recovered save updates bytes");
    MockCheck(!g_dirty, "successful save clears dirty");

    EditAndChange(g_body, "Annot saved");
    Tap("Links");
    mos_app_pause(NULL);
    MockCheck(FileIs("user/notes/live.md", "Live\nAnnot saved"),
              "pause autosaves while the annotation view is open");
    Tap("Back");

    /* New note with directory creation failure. */
    NewHost(684, 1216, 0);
    LaunchApp();
    MockCheck(g_view == VIEW_LIST, "empty listing works before directory exists");
    MockApi()->dir_create = FailDirCreate;
    Tap("New");
    EditAndChange(g_title, "Dir");
    Tap("Save");
    MockCheck(StatusContains("notes folder is unavailable"), "dir failure explains");
    MockCheck(g_view == VIEW_EDIT && strcmp(Widget(g_title)->text, "Dir") == 0,
              "dir failure keeps editor text");
    MockApi()->dir_create = DenyDirCreate;
    Tap("Save");
    MockCheck(StatusContains("notes folder is unavailable"), "denied dir creation explains");
    MockCheck(g_view == VIEW_EDIT, "denied dir creation keeps editor");
    MockApi()->dir_create = MockDirCreate;
    Tap("Save");
    MockCheck(strcmp(StatusText(), "Saved") == 0, "dir creation recovery saves");
    notes_datetime_t now;
    NowLocal(&now);
    char name[NOTES_NAME_MAX];
    notes_quick_name(&now, 1, name, sizeof(name));
    char path[160];
    snprintf(path, sizeof(path), "user/notes/%s", name);
    MockCheck(FileIs(path, "Dir\n"), "created note has title bytes");
}

static void TestLayouts(void) {
    printf("-- layouts 684x1216, 800x524, 800x480\n");
    const int sizes[3][2] = {{684, 1216}, {800, 524}, {800, 480}};
    for (int s = 0; s < 3; ++s) {
        int w = sizes[s][0];
        int h = sizes[s][1];
        NewHost(w, h, 0);
        SeedDir();
        SeedNote("layout.md", "Layout\nBody\n");
        LaunchApp();
        MockCheckBounds(w, h, "list bounds");
        TapRow(RowIndex("Layout"));
        MockCheckBounds(w, h, "edit bounds");
        EditAndChange(g_body, "Edited");
        Tap("Links");
        MockCheckBounds(w, h, "annotations bounds");
        Tap("Back");
        MockCheckBounds(w, h, "edit bounds after annotations");
        Tap("Cancel");
        MockCheckBounds(w, h, "list bounds after cancel");

        NewHost(w, h, 0);
        SeedDir();
        SeedNote("cap.md", "Cap\nBody\n");
        mos_intent_t in = MakeIntent(MOS_INTENT_OPEN_PATH);
        snprintf(in.path, sizeof(in.path), "%s", "user/notes/cap.md");
        snprintf(in.quote, sizeof(in.quote), "%s", "Layout quote");
        SetQuoteSource(&in, "Book", NULL, 1, 2, "book-1", "Layout quote");
        QueueIntent(&in);
        LaunchApp();
        MockCheck(g_view == VIEW_CAPTURE, "capture layout starts");
        MockCheckBounds(w, h, "capture bounds");
        Tap("Cancel");
        MockCheckBounds(w, h, "edit bounds after capture");
    }

    /* Device-style multiline text area path. */
    NewHost(684, 1216, 0);
    MockApi()->text_area_ex = TestTextAreaEx;
    SeedDir();
    SeedNote("multi.md", "Multi\nLine one\nLine two\n");
    LaunchApp();
    MockCheck(g_textarea_ex_calls == 1, "text_area_ex used when available");
    MockCheck((g_textarea_ex_flags & MOS_TEXT_MULTILINE) != 0,
              "multiline flag requested");
    TapRow(RowIndex("Multi"));
    MockCheck(strcmp(Widget(g_body)->text, "Line one\nLine two\n") == 0,
              "multiline body loaded");
    EditAndChange(g_body, "Line one\nLine two\nLine three");
    Tap("Save");
    MockCheck(FileIs("user/notes/multi.md", "Multi\nLine one\nLine two\nLine three"),
              "multiline body saved");
}

static void TestSharedCapture(void) {
    for (int returning = 0; returning < 2; ++returning) {
        NewHost(684, 1216, 0);
        SeedDir();
        SeedNote("2026-12-25.md", "Daily\nExisting body\n");
        mos_intent_t in = MakeEditDailyIntent("2026-12-25",
            returning ? MOS_INTENT_FLAG_RETURN_TO_ORIGIN : 0);
        if (returning) SetQuoteSource(&in, "Example", NULL, 3, 12, "book-01", NULL);
        snprintf(in.quote, sizeof(in.quote), "Captured quotation");
        QueueIntent(&in);
        LaunchApp();
        MockCheck(g_view == VIEW_CAPTURE && g_finish_calls == 0, "capture awaits confirmation");
        Tap("Insert");
        MockFsNode* n = FileNode("user/notes/2026-12-25.md");
        MockCheck(n && strstr(n->data, "Existing body") && strstr(n->data, "> Captured quotation"),
                  "daily capture persists alongside existing text");
        if (returning) MockCheck(n && strstr(n->data, "book_id=book-01 chapter=3 page=12"),
                                 "Reader capture keeps source metadata");
        MockCheck(g_finish_calls == 1 && g_finish_outcome == MOS_INTENT_OUTCOME_OK,
                  "capture completes once after insert");
    }
    NewHost(684, 1216, 0);
    SeedDir();
    mos_intent_t in = MakeEditDailyIntent("2026-12-26", MOS_INTENT_FLAG_RETURN_TO_ORIGIN);
    snprintf(in.quote, sizeof(in.quote), "Discarded quotation");
    QueueIntent(&in);
    LaunchApp();
    Tap("Cancel");
    MockCheck(!FileNode("user/notes/2026-12-26.md") && g_finish_calls == 1 &&
              g_finish_outcome == MOS_INTENT_OUTCOME_CANCELLED, "cancel leaves missing daily file absent");
}

int main(void) {
    TestListSearchEditAutosaveRelaunch();
    TestNewNoteDailyAndMacros();
    TestClockDegrade();
    TestIntentsOkayAndMissing();
    TestIntentsCaptureInsertCancel();
    TestSharedCapture();
    TestIntentStaleBusyOldHost();
    TestEditNoteInPlace();
    TestEditNoteDeferredReturn();
    TestEditNoteCreateNewAndDaily();
    TestEditIntentsReadOnlyAndOldHost();
    TestAnnotationsAndLinks();
    TestStorageReadFailures();
    TestLargeFolder();
    TestSaveRecovery();
    TestLayouts();
    printf("test_notes_ui: %d failures\n", MockFailures());
    return MockFailures() == 0 ? 0 : 1;
}
