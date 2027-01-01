/*
 * P2-09 Voice Notes real-callback host suite.
 *
 * Includes ../app.c textually and drives its callbacks through the shared
 * scripted mock host: empty/list/sidecars, naming/timestamps, record start/
 * pause/resume/stop with elapsed/level, microphone/storage failures, playback
 * STARTING/PLAYING/PAUSED/ERROR/ENDED, delete confirmation/cancel, relaunch,
 * attach-voice-note acceptance/finish/context, old short API tables and both
 * layouts. Nothing here touches a real file or audio device.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "../../../mos/sdk/host/mock_host.h"

#include "../app.c"

/* ------------------------------------------------------ test scaffolding */

static int g_mic_start_calls;
static char g_mic_start_path[MOS_MICROPHONE_PATH_MAX + 1];
static bool g_mic_start_fail;
static int32_t g_mic_start_fail_code;
static bool g_mic_publish = true;
static char g_mic_current_path[MOS_MICROPHONE_PATH_MAX + 1];
static int g_take_calls;
static int g_finish_calls;
static uint32_t g_finish_id;
static uint32_t g_finish_outcome;
static int g_remove_fail_mode;

static int32_t TestMicStart(void* host, const char* path, uint32_t flags) {
    ++g_mic_start_calls;
    snprintf(g_mic_start_path, sizeof(g_mic_start_path), "%s", path != NULL ? path : "");
    if (g_mic_start_fail) {
        return g_mic_start_fail_code;
    }
    int32_t rc = MockMicStart(host, path, flags);
    if (rc == MOS_OK) {
        snprintf(g_mic_current_path, sizeof(g_mic_current_path), "%s", path);
    }
    return rc;
}

static mos_result_t TestMicInfo(void* host, mos_microphone_info_t* out, uint32_t out_size) {
    return MockMicInfo(host, out, out_size);
}

static int32_t TestMicPause(void* host, bool paused) {
    return MockMicPause(host, paused);
}

static mos_result_t TestMicStop(void* host) {
    bool was_active = g_mock_mic.active;
    char path[MOS_MICROPHONE_PATH_MAX + 1];
    snprintf(path, sizeof(path), "%s", g_mic_current_path);
    mos_result_t rc = MockMicStop(host);
    if (was_active && rc == MOS_OK && g_mic_publish &&
        g_mock_mic.state == MOS_MICROPHONE_FINISHED && path[0] != '\0') {
        /* Simulate the service publishing the finalized WAV in the data area. */
        MockFsAddFile(path, "RIFF synthetic wav");
    }
    return rc;
}

static mos_result_t TestIntentStatus(void* host, mos_intent_result_t* out, uint32_t size) {
    return MockIntentStatus(host, out, size);
}

static mos_result_t TestIntentTake(void* host, uint32_t request_id, mos_intent_t* out,
                                   uint32_t out_size) {
    (void)host;
    ++g_take_calls;
    if (out == NULL || out_size < (uint32_t)sizeof(mos_intent_t) ||
        out->version != MOS_INTENT_VERSION ||
        out->struct_size != (uint32_t)sizeof(mos_intent_t) ||
        out->struct_size != out_size) {
        return MOS_ERR_INVALID;
    }
    if (g_mock_intent_state != MOS_INTENT_STATE_PENDING || request_id != g_mock_intent_id) {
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
    if (g_mock_intent_state != MOS_INTENT_STATE_PENDING || request_id != g_mock_intent_id) {
        return MOS_ERR_INVALID;
    }
    return MockIntentComplete(outcome) ? MOS_OK : MOS_ERR_INVALID;
}

static mos_result_t TestFileRemove(void* host, const char* path) {
    if (g_remove_fail_mode == 1 && path != NULL && strstr(path, ".json") != NULL) {
        return MOS_ERR_IO;
    }
    return MockFileRemove(host, path);
}

static void InstallHandlers(void) {
    MockApi()->audio_mic_start = TestMicStart;
    MockApi()->audio_mic_info = TestMicInfo;
    MockApi()->audio_mic_pause = TestMicPause;
    MockApi()->audio_mic_stop = TestMicStop;
    MockApi()->intent_status = TestIntentStatus;
    MockApi()->intent_take = TestIntentTake;
    MockApi()->intent_finish = TestIntentFinish;
    MockApi()->file_remove = TestFileRemove;
}

static mos_caps_t AllCaps(void) {
    return MOS_CAP_UI | MOS_CAP_CANVAS | MOS_CAP_FONTS | MOS_CAP_TOUCH | MOS_CAP_KEYBOARD |
           MOS_CAP_STORAGE | MOS_CAP_SHARED_FS | MOS_CAP_NOTIFY | MOS_CAP_DIALOGS |
           MOS_CAP_TASKS | MOS_CAP_POWER | MOS_CAP_READING_CONTEXT | MOS_CAP_INTENTS |
           MOS_CAP_AUDIO | MOS_CAP_AUDIO_SESSION | MOS_CAP_LOCAL_TIME |
           MOS_CAP_MICROPHONE | MOS_CAP_AUDIO_QUEUE;
}

static mos_caps_t CapsWithout(mos_caps_t drop) {
    return AllCaps() & ~drop;
}

static void ResetTestState(void) {
    g_mic_start_calls = 0;
    g_mic_start_path[0] = '\0';
    g_mic_start_fail = false;
    g_mic_start_fail_code = MOS_OK;
    g_mic_publish = true;
    g_mic_current_path[0] = '\0';
    g_take_calls = 0;
    g_finish_calls = 0;
    g_finish_id = 0;
    g_finish_outcome = 0;
    g_remove_fail_mode = 0;
}

static void NewHost(int32_t width, int32_t height, mos_caps_t caps) {
    MockInit(width, height, caps, NULL);
    InstallHandlers();
    ResetTestState();
}

static void LaunchApp(void) {
    char* argv[2];
    argv[0] = MockArgv0();
    argv[1] = NULL;
    MockCheck(mos_app_main(1, argv) == 0, "app launches");
}

static void SeedDirs(void) {
    MockFsAddDir("user");
    MockFsAddDir("user/voicenotes");
}

static void SeedFile(const char* path, const char* text) {
    MockFsAddFile(path, text);
}

static void SeedVoice(const char* name, const char* sidecar_json) {
    char path[160];
    snprintf(path, sizeof(path), "user/voicenotes/%s", name);
    MockFsAddFile(path, "RIFF synthetic wav");
    if (sidecar_json != NULL) {
        char json_path[160];
        snprintf(json_path, sizeof(json_path), "user/voicenotes/%s", name);
        char* dot = strrchr(json_path, '.');
        if (dot != NULL) {
            snprintf(dot, sizeof(json_path) - (size_t)(dot - json_path), ".json");
            MockFsAddFile(json_path, sidecar_json);
        }
    }
}

static uint32_t SubmitIntent(const char* path, bool with_source, const char* title,
                             int chapter, const char* quote) {
    mos_intent_t in;
    memset(&in, 0, sizeof(in));
    in.struct_size = (uint32_t)sizeof(in);
    in.version = MOS_INTENT_VERSION;
    in.action = MOS_INTENT_ATTACH_VOICE_NOTE;
    snprintf(in.path, sizeof(in.path), "%s", path);
    if (with_source) {
        in.flags = MOS_INTENT_FLAG_HAS_SOURCE;
        in.source.struct_size = (uint32_t)sizeof(in.source);
        in.source.version = MOS_READING_CONTEXT_VERSION;
        in.source.flags = MOS_READING_CTX_ACTIVE | MOS_READING_CTX_HAS_BOOK_ID |
                          MOS_READING_CTX_HAS_CHAPTER | MOS_READING_CTX_HAS_QUOTE;
        in.source.chapter_index = chapter;
        snprintf(in.source.book_id, sizeof(in.source.book_id), "dune-01");
        snprintf(in.source.title, sizeof(in.source.title), "%s", title != NULL ? title : "");
        snprintf(in.source.chapter_title, sizeof(in.source.chapter_title), "Chapter Four");
        snprintf(in.source.quote, sizeof(in.source.quote), "%s", quote != NULL ? quote : "");
    }
    uint32_t id = 0;
    mos_result_t rc = MockIntentSubmit(NULL, &in, (uint32_t)sizeof(in), &id);
    MockCheck(rc == MOS_OK && id != 0, "intent queued");
    return id;
}

static MockWidget* Widget(void* widget) {
    return (MockWidget*)widget;
}

static const char* TextOf(void* widget) {
    return widget != NULL ? Widget(widget)->text : "";
}

static const char* StatusText(void) {
    return TextOf(g_status_label);
}

static const char* RowText(int index) {
    if (index < 0 || index >= g_mock_row_count) {
        return "";
    }
    return g_mock_rows[index];
}

static bool HasText(const char* text, const char* needle) {
    return text != NULL && needle != NULL && strstr(text, needle) != NULL;
}

static bool StatusHas(const char* needle) {
    return HasText(StatusText(), needle);
}

static bool RowHas(int index, const char* needle) {
    return HasText(RowText(index), needle);
}

static MockFsNode* FileNode(const char* path) {
    return MockFindNode(g_mock_fs, g_mock_fs_count, path);
}

static bool FsExists(const char* path) {
    return FileNode(path) != NULL;
}

static bool FileIs(const char* path, const char* expected) {
    MockFsNode* node = FileNode(path);
    return node != NULL && !node->dir && strcmp(node->data, expected) == 0;
}

static bool AnyTemp(void) {
    for (int32_t i = 0; i < g_mock_fs_count; ++i) {
        if (strstr(g_mock_fs[i].path, ".tmp") != NULL) {
            return true;
        }
    }
    return false;
}

static void Tap(const char* label) {
    MockCheck(MockTap(label), label);
}

static void TapRow(int index) {
    MockCheck(MockTapRow(index), "row tap");
}

static MockFsNode g_saved_fs[MOCK_FS_MAX];
static int32_t g_saved_fs_count;

static void RelaunchHost(void) {
    int32_t width = g_mock_api.width;
    int32_t height = g_mock_api.height;
    mos_caps_t caps = g_mock_api.caps;
    memcpy(g_saved_fs, g_mock_fs, sizeof(g_saved_fs));
    g_saved_fs_count = g_mock_fs_count;
    MockInit(width, height, caps, NULL);
    InstallHandlers();
    ResetTestState();
    memcpy(g_mock_fs, g_saved_fs, sizeof(g_saved_fs));
    g_mock_fs_count = g_saved_fs_count;
    LaunchApp();
}

/* ----------------------------------------------------------------- tests */

static void TestEmptyAndLayouts(void) {
    printf("== empty + record flows at 684x1216 / 800x524 / 800x480\n");
    const int sizes[3][2] = {{684, 1216}, {800, 524}, {800, 480}};
    for (int i = 0; i < 3; ++i) {
        int w = sizes[i][0];
        int h = sizes[i][1];
        NewHost(w, h, 0);
        SeedDirs();
        LaunchApp();
        MockCheck(g_entry_count == 0 && g_ui_rows == 0, "empty list");
        MockCheck(StatusHas("No recordings yet"), "empty state message");
        MockCheck(!Widget(g_context_label)->visible, "no context label on a normal launch");
        MockCheckBounds(w, h, "empty bounds");

        Tap("Record");
        MockCheck(g_mic_start_calls == 1, "record calls audio_mic_start");
        MockCheck(strncmp(g_mic_start_path, "user/voicenotes/", 16) == 0 &&
                      strstr(g_mic_start_path, ".wav") != NULL,
                  "fresh public user/voicenotes path");
        MockCheck(HasText(TextOf(g_elapsed_label), "RECORDING"), "RECORDING state shown");
        MockCheck(HasText(TextOf(g_level_label), "Level ["), "level bar shown");
        MockCheck(HasText(TextOf(g_level_label), "#"), "level bar has a live block");
        MockCheck(StatusHas("Recording"), "recording status visible");
        MockCheckBounds(w, h, "recording bounds");

        Tap("Pause");
        MockCheck(g_mock_mic.state == MOS_MICROPHONE_PAUSED, "pause reaches the service");
        MockCheck(HasText(TextOf(g_elapsed_label), "PAUSED"), "PAUSED state shown");
        MockCheck(MockFindVisible("button", "Resume") != NULL, "Pause becomes Resume");
        Tap("Resume");
        MockCheck(g_mock_mic.state == MOS_MICROPHONE_RECORDING, "resume reaches the service");
        MockCheck(HasText(TextOf(g_elapsed_label), "RECORDING"), "RECORDING again");
        Tap("Refresh");
        MockCheck(HasText(TextOf(g_elapsed_label), "RECORDING"), "refresh keeps the live state");
        for (int r = 0; r < 26; ++r) {
            MockTap("Refresh");
        }
        MockCheck(HasText(TextOf(g_elapsed_label), "0:01"),
                  "elapsed advances with service polls");
        MockCheck(strchr(TextOf(g_level_label), '#') != NULL,
                  "level bar tracks the service level");
        MockCheckBounds(w, h, "recording refresh bounds");

        Tap("Stop");
        MockCheck(g_mock_mic.state == MOS_MICROPHONE_FINISHED, "stop finalizes the capture");
        MockCheck(StatusHas("Saved:"), "saved status");
        MockCheck(HasText(TextOf(g_elapsed_label), "FINISHED"), "FINISHED state shown");
        MockCheck(g_entry_count == 1, "new recording is listed");
        MockCheck(FsExists("user/voicenotes/20251206-054640.wav"), "service WAV is visible");
        MockCheck(FsExists("user/voicenotes/20251206-054640.json"), "sidecar is written");
        MockCheck(!AnyTemp(), "no sidecar temp left behind");
        MockCheckBounds(w, h, "saved bounds");
    }
}

static void TestListAndSidecars(void) {
    printf("== list, sidecars, corrupt/missing entries\n");
    NewHost(684, 1216, 0);
    SeedDirs();
    SeedVoice("20261215-080000.wav", NULL);
    SeedVoice("20261216-093012.wav",
              "{\"version\":1,\"title\":\"Morning idea\",\"duration_ms\":9000,"
              "\"date\":\"2026-12-16\"}");
    SeedVoice("20261217-101112.wav", "{\"title\":");
    SeedVoice("untimed-0002.wav",
              "{\"version\":1,\"title\":\"No clock\",\"duration_ms\":1000,"
              "\"date\":\"2026-12-01\"}");
    SeedVoice("bad.wav", NULL);
    MockFsAddDir("user/voicenotes/dir.wav");
    SeedFile("user/voicenotes/20261218-000000.json",
             "{\"version\":1,\"title\":\"Orphan\"}");
    LaunchApp();
    MockCheck(g_entry_count == 5, "only real WAV files are listed");
    MockCheck(g_ui_rows == 5, "row count matches entries");
    MockCheck(RowHas(0, "20261217-101112") && RowHas(0, "duration unknown"),
              "corrupt sidecar falls back to the stem and unknown duration");
    MockCheck(RowHas(1, "Morning idea") && RowHas(1, "0:09") && RowHas(1, "2026-12-16"),
              "valid sidecar title/duration/date shown");
    MockCheck(RowHas(2, "20261215-080000") && RowHas(2, "duration unknown"),
              "missing sidecar shows unknown duration");
    MockCheck(RowHas(3, "No clock") && RowHas(3, "2026-12-01") && RowHas(3, "0:01"),
              "untimed note uses the sidecar date");
    MockCheck(RowHas(4, "bad") && RowHas(4, "date unknown") &&
                  RowHas(4, "duration unknown"),
              "unrecognised name shows honest unknown date/duration");
    MockCheck(!RowHas(0, "Orphan") && !RowHas(1, "Orphan") && !RowHas(2, "Orphan") &&
                  !RowHas(3, "Orphan") && !RowHas(4, "Orphan"),
              "orphan sidecar is not listed");
    MockCheckBounds(684, 1216, "list bounds");
}

static void TestRecordingNamesAndSidecar(void) {
    printf("== naming, collision suffix and sidecar contents\n");
    NewHost(684, 1216, 0);
    SeedDirs();
    MockSetEpoch(1765000000);
    SeedFile("user/voicenotes/20251206-054640.wav", "existing bytes");
    LaunchApp();
    Tap("Record");
    MockCheck(strcmp(g_mic_start_path, "user/voicenotes/20251206-054640-2.wav") == 0,
              "collision uses the -2 suffix");
    MockCheck(FileIs("user/voicenotes/20251206-054640.wav", "existing bytes"),
              "existing note was not overwritten");
    Tap("Stop");
    MockCheck(FsExists("user/voicenotes/20251206-054640-2.wav"), "collision WAV exists");
    MockFsNode* sidecar = FileNode("user/voicenotes/20251206-054640-2.json");
    MockCheck(sidecar != NULL, "collision sidecar exists");
    voicenotes_sidecar_t sc;
    if (sidecar != NULL) {
        MockCheck(voicenotes_parse_sidecar(sidecar->data, strlen(sidecar->data), &sc),
                  "written sidecar parses");
        MockCheck(sc.version == 1 && sc.has_title && strcmp(sc.title, "Voice note") == 0,
                  "sidecar version/title");
        MockCheck(sc.has_duration && sc.duration_ms > 0, "sidecar duration");
        MockCheck(sc.has_date && strcmp(sc.date, "2025-12-06") == 0, "sidecar local date");
    }
    MockCheck(g_entry_count == 2, "both notes listed");
    MockCheck(RowHas(0, "Voice note"), "new note is first (newest)");
    Tap("Record");
    MockCheck(strcmp(g_mic_start_path, "user/voicenotes/20251206-054640-3.wav") == 0,
              "next collision uses -3");
    Tap("Stop");
    MockCheck(g_entry_count == 3, "third note listed");
    MockCheck(!AnyTemp(), "no temp sidecar left");
}

static void TestRecordingWithoutClock(void) {
    printf("== no local clock fallback\n");
    NewHost(684, 1216, CapsWithout(MOS_CAP_LOCAL_TIME));
    SeedDirs();
    LaunchApp();
    Tap("Record");
    MockCheck(strcmp(g_mic_start_path, "user/voicenotes/untimed-0001.wav") == 0,
              "untimed fallback name");
    Tap("Stop");
    MockCheck(StatusHas("Saved:"), "untimed recording saved");
    MockFsNode* sidecar = FileNode("user/voicenotes/untimed-0001.json");
    MockCheck(sidecar != NULL, "untimed sidecar exists");
    if (sidecar != NULL) {
        voicenotes_sidecar_t sc;
        MockCheck(voicenotes_parse_sidecar(sidecar->data, strlen(sidecar->data), &sc),
                  "untimed sidecar parses");
        MockCheck(!sc.has_date, "no fabricated date");
    }
    MockCheck(g_entry_count == 1, "untimed note listed");
    MockCheck(RowHas(0, "date unknown") && RowHas(0, "Voice note"),
              "untimed note shows unknown date");
}

static void TestMicFailures(void) {
    printf("== microphone/storage failure paths\n");
    NewHost(684, 1216, CapsWithout(MOS_CAP_MICROPHONE));
    SeedDirs();
    LaunchApp();
    Tap("Record");
    MockCheck(g_mic_start_calls == 0, "missing microphone cap never calls start");
    MockCheck(StatusHas("unavailable"), "missing microphone cap is visible");
    MockCheck(HasText(TextOf(g_elapsed_label), "UNAVAILABLE"), "recorder unavailable label");

    NewHost(684, 1216, 0);
    SeedDirs();
    LaunchApp();
    MockApi()->audio_mic_start = NULL;
    Tap("Record");
    MockCheck(g_mic_start_calls == 0, "NULL microphone field is not called");
    MockCheck(StatusHas("unavailable"), "NULL microphone field is visible");

    NewHost(684, 1216, 0);
    SeedDirs();
    g_mic_start_fail = true;
    g_mic_start_fail_code = MOS_ERR_DENIED;
    LaunchApp();
    Tap("Record");
    MockCheck(g_mic_start_calls == 1, "denied start attempted once");
    MockCheck(StatusHas("permission denied"), "permission denial shown");
    MockCheck(FileNode("user/voicenotes/20251206-054640.wav") == NULL,
              "denied start leaves no WAV");

    NewHost(684, 1216, 0);
    SeedDirs();
    g_mic_start_fail = true;
    g_mic_start_fail_code = MOS_ERR_BUSY;
    LaunchApp();
    Tap("Record");
    MockCheck(StatusHas("busy"), "busy microphone shown");

    NewHost(684, 1216, 0);
    SeedDirs();
    g_mic_start_fail = true;
    g_mic_start_fail_code = MOS_ERR_IO;
    LaunchApp();
    Tap("Record");
    MockCheck(StatusHas("storage"), "no-SD/full IO shown");

    NewHost(684, 1216, CapsWithout(MOS_CAP_STORAGE));
    SeedDirs();
    LaunchApp();
    MockCheck(StatusHas("Storage is not available"), "missing storage is visible");
    Tap("Record");
    MockCheck(g_mic_start_calls == 0, "missing storage blocks recording");
    MockCheck(StatusHas("storage is not available") || StatusHas("Storage is not available"),
              "storage blocks recording with a message");

    NewHost(684, 1216, 0);
    SeedDirs();
    g_mic_publish = false;
    LaunchApp();
    Tap("Record");
    Tap("Stop");
    MockCheck(StatusHas("not visible"), "missing finalized WAV is reported honestly");
    MockCheck(!FsExists("user/voicenotes/20251206-054640.json"),
              "no sidecar without a WAV");
    MockCheck(g_entry_count == 0, "missing WAV is not listed");

    NewHost(684, 1216, 0);
    SeedDirs();
    LaunchApp();
    Tap("Record");
    g_mock_mic.active = false;
    g_mock_mic.state = MOS_MICROPHONE_ERROR;
    snprintf(g_mock_mic.error, sizeof(g_mock_mic.error), "storage write failed");
    Tap("Refresh");
    MockCheck(StatusHas("Recording failed: storage write failed"), "interrupted capture shown");
    MockCheck(HasText(TextOf(g_elapsed_label), "ERROR"), "ERROR state shown");
    MockCheck(g_entry_count == 0, "failed capture is not listed");
    MockCheck(!FsExists("user/voicenotes/20251206-054640.json"),
              "failed capture has no sidecar");

    NewHost(684, 1216, 0);
    MockApi()->struct_size = (uint32_t)offsetof(struct mos_api, audio_mic_start);
    SeedDirs();
    LaunchApp();
    MockCheck(!MicReady(), "short table hides microphone fields");
    Tap("Record");
    MockCheck(g_mic_start_calls == 0, "short table never calls start");
    MockCheck(StatusHas("unavailable"), "short table recording fallback");
}

static void TestPlayback(void) {
    printf("== playback states and explicit stop\n");
    NewHost(684, 1216, 0);
    SeedDirs();
    SeedVoice("20261216-093012.wav",
              "{\"version\":1,\"title\":\"Clip\",\"duration_ms\":5000,"
              "\"date\":\"2026-12-16\"}");
    SeedVoice("bad.wav", NULL);
    LaunchApp();
    MockCheck(g_entry_count == 2, "two notes listed");
    TapRow(0);
    MockCheck(g_mock_audio.active.source == MOS_AUDIO_SOURCE_VOICE, "VOICE play requested");
    MockCheck(strcmp(g_mock_audio.active.path, "user/voicenotes/20261216-093012.wav") == 0,
              "row path played");
    MockCheck(StatusHas("starting"), "STARTING observed");
    MockCheckBounds(684, 1216, "play bounds");
    MockAudioDecoderAck();
    Tap("Refresh");
    MockCheck(StatusHas("Playing: Clip"), "PLAYING observed with title");
    MockApi()->audio_pause(MockApi()->host_context);
    Tap("Refresh");
    MockCheck(StatusHas("paused"), "PAUSED observed");
    MockApi()->audio_resume(MockApi()->host_context);
    Tap("Refresh");
    MockCheck(StatusHas("Playing"), "resumed PLAYING observed");
    mos_app_pause(NULL);
    MockCheck(g_mock_audio.active.source == MOS_AUDIO_SOURCE_VOICE &&
                  g_mock_audio.active.state == MOS_AUDIO_PLAYBACK_PLAYING,
              "app pause leaves service-owned playback alone");
    mos_app_resume(NULL);
    MockCheck(StatusHas("Playing"), "resume observes the same playback");
    MockApi()->audio_seek_ms(NULL, UINT32_MAX);
    Tap("Refresh");
    MockCheck(StatusHas("finished"), "ENDED observed");
    TapRow(1);
    MockCheck(StatusHas("Playback error") && StatusHas("bad WAV header"),
              "malformed WAV observed as ERROR with text");
    MockCheck(g_mock_audio.active.source == MOS_AUDIO_SOURCE_VOICE && g_mock_audio.obs_error,
              "malformed WAV is not fake PLAYING");
    Tap("Stop");
    MockCheck(g_mock_audio.active.source == MOS_AUDIO_SOURCE_NONE, "explicit Stop stops VOICE");
    MockApi()->audio_play_session(NULL, "user/music/song.mp3", "Song",
                                  MOS_AUDIO_SOURCE_MUSIC, 0);
    Tap("Stop");
    MockCheck(g_mock_audio.active.source == MOS_AUDIO_SOURCE_MUSIC,
              "Stop does not stop another source");
    MockCheck(StatusHas("No voice note"), "Stop reports no voice note playing");
}

static void TestPlayButton(void) {
    printf("== Play button plays the newest note, hint shown\n");
    NewHost(684, 1216, 0);
    SeedDirs();
    SeedVoice("20261216-093012.wav",
              "{\"version\":1,\"title\":\"Clip\",\"duration_ms\":5000,"
              "\"date\":\"2026-12-16\"}");
    LaunchApp();
    MockCheck(StatusHas("Tap a recording"), "listen hint shown");
    MockCheck(MockFindVisible("button", "Play") != NULL, "Play shown while idle");
    Tap("Play");
    MockCheck(g_mock_audio.active.source == MOS_AUDIO_SOURCE_VOICE &&
                  strcmp(g_mock_audio.active.path, "user/voicenotes/20261216-093012.wav") == 0,
              "Play starts the newest note");
}

static void TestDelete(void) {
    printf("== delete confirmation and cancel\n");
    NewHost(684, 1216, 0);
    SeedDirs();
    SeedVoice("20261216-093012.wav",
              "{\"version\":1,\"title\":\"Clip\",\"duration_ms\":5000,"
              "\"date\":\"2026-12-16\"}");
    SeedVoice("20261215-080000.wav",
              "{\"version\":1,\"title\":\"Older\",\"duration_ms\":3000,"
              "\"date\":\"2026-12-15\"}");
    LaunchApp();
    MockCheck(g_entry_count == 2, "two notes before deleting");
    Tap("Delete");
    MockCheck(StatusHas("Select a recording"), "delete needs a selection");
    MockCheck(!g_confirm_delete, "no confirmation without a selection");
    TapRow(0);
    Tap("Delete");
    MockCheck(g_confirm_delete, "Delete asks for confirmation");
    MockCheck(StatusHas("Delete 20261216-093012.wav?"), "confirmation names the recording");
    MockCheck(MockFindVisible("button", "Confirm") != NULL &&
                  MockFindVisible("button", "Cancel") != NULL,
              "Confirm/Cancel controls");
    Tap("Cancel");
    MockCheck(!g_confirm_delete, "Cancel clears the confirmation");
    MockCheck(FsExists("user/voicenotes/20261216-093012.wav") &&
                  FsExists("user/voicenotes/20261216-093012.json"),
              "Cancel deletes nothing");
    MockCheck(StatusHas("Delete cancelled"), "cancel status");
    MockCheck(MockFindVisible("button", "Delete") != NULL, "Delete label restored");
    Tap("Delete");
    Tap("Confirm");
    MockCheck(!FsExists("user/voicenotes/20261216-093012.wav") &&
                  !FsExists("user/voicenotes/20261216-093012.json"),
              "confirmed delete removes the WAV and sidecar");
    MockCheck(FsExists("user/voicenotes/20261215-080000.wav"), "other note remains");
    MockCheck(g_entry_count == 1 && g_selected == -1, "list and selection updated");
    MockCheck(g_mock_audio.active.source == MOS_AUDIO_SOURCE_NONE,
              "deleting the playing note stops its playback");
    MockCheck(StatusHas("Recording deleted"), "delete success status");
    MockCheck(RowHas(0, "Older"), "remaining note is listed");

    NewHost(684, 1216, 0);
    SeedDirs();
    SeedVoice("20261216-093012.wav", "{\"version\":1,\"title\":\"Clip\"}");
    LaunchApp();
    TapRow(0);
    Tap("Delete");
    g_remove_fail_mode = 1;
    Tap("Confirm");
    MockCheck(StatusHas("sidecar could not be removed"), "sidecar removal failure is reported");
    MockCheck(FsExists("user/voicenotes/20261216-093012.wav") &&
                  FsExists("user/voicenotes/20261216-093012.json"),
              "sidecar failure keeps both files");
    g_remove_fail_mode = 0;

    NewHost(684, 1216, 0);
    SeedDirs();
    LaunchApp();
    Tap("Record");
    Tap("Delete");
    MockCheck(StatusHas("Stop the recording"), "delete blocked while recording");
    MockCheck(!g_confirm_delete, "no confirmation while recording");
}

static void TestRelaunch(void) {
    printf("== relaunch persistence\n");
    NewHost(684, 1216, 0);
    SeedDirs();
    LaunchApp();
    Tap("Record");
    Tap("Stop");
    MockCheck(g_entry_count == 1, "recording listed before relaunch");
    RelaunchHost();
    MockCheck(g_entry_count == 1, "recording listed after relaunch");
    MockCheck(RowHas(0, "Voice note") && RowHas(0, "2025-12-06") && RowHas(0, "0:00"),
              "saved sidecar metadata survives relaunch");
    TapRow(0);
    MockCheck(g_mock_audio.active.source == MOS_AUDIO_SOURCE_VOICE,
              "relaunched note plays");
    Tap("Stop");
}

static void TestIntentFlows(void) {
    printf("== attach-voice-note intent\n");
    const int sizes[2][2] = {{684, 1216}, {800, 480}};
    for (int i = 0; i < 2; ++i) {
        int w = sizes[i][0];
        int h = sizes[i][1];
        NewHost(w, h, 0);
        SeedDirs();
        SubmitIntent("user/notes/2026-12-17.md", true, "Dune", 3, "Selected passage.");
        LaunchApp();
        MockCheck(g_intent_id != 0, "attach intent accepted");
        MockCheck(Widget(g_context_label)->visible && Widget(g_source_label)->visible,
                  "context labels visible");
        MockCheck(HasText(TextOf(g_context_label), "Attach to: user/notes/2026-12-17.md"),
                  "incoming path displayed");
        MockCheck(HasText(TextOf(g_source_label), "Dune") &&
                      HasText(TextOf(g_source_label), "ch. 3") &&
                      HasText(TextOf(g_source_label), "Selected passage"),
                  "reading context displayed");
        MockCheck(StatusHas("Attach request"), "attach request status");
        MockCheck(MockFindVisible("button", "Open") != NULL &&
                      MockFindVisible("button", "Cancel") != NULL,
                  "intent Open/Cancel controls");
        MockCheck(MockFindVisible("button", "Delete") == NULL, "Delete is not offered in intent mode");
        MockCheckBounds(w, h, "intent bounds");
        Tap("Record");
        MockCheck(g_mic_start_calls == 1, "intent recording starts");
        Tap("Stop");
        MockCheck(g_finish_calls == 1 && g_finish_outcome == MOS_INTENT_OUTCOME_OK,
                  "intent finishes OK after a saved recording");
        MockCheck(g_intent_id == 0, "intent state cleared");
        MockCheck(!Widget(g_context_label)->visible && !Widget(g_source_label)->visible,
                  "context labels hidden after finish");
        MockCheck(MockFindVisible("button", "Delete") != NULL, "normal controls restored");
        MockCheck(StatusHas("Saved:"), "saved status after attach");
        MockCheck(g_entry_count == 1, "attached recording listed");
        MockFsNode* sidecar = FileNode("user/voicenotes/20251206-054640.json");
        MockCheck(sidecar != NULL, "attached sidecar exists");
        if (sidecar != NULL) {
            voicenotes_sidecar_t sc;
            MockCheck(voicenotes_parse_sidecar(sidecar->data, strlen(sidecar->data), &sc),
                      "attached sidecar parses");
            MockCheck(sc.version == 1 && sc.has_title && strcmp(sc.title, "Dune") == 0,
                      "attached sidecar title from reading context");
            MockCheck(strcmp(sc.note, "notes/2026-12-17.md") == 0,
                      "sidecar note is user-relative");
            MockCheck(strcmp(sc.book_id, "dune-01") == 0, "sidecar book_id");
            MockCheck(sc.has_chapter && sc.chapter == 3, "sidecar chapter");
            MockCheck(strcmp(sc.quote, "Selected passage.") == 0, "sidecar quote");
        }
    }

    NewHost(684, 1216, 0);
    SeedDirs();
    SubmitIntent("user/notes/2026-12-17.md", false, NULL, -1, NULL);
    LaunchApp();
    MockCheck(HasText(TextOf(g_source_label), "No reading context"),
              "absent source context is shown honestly");
    Tap("Cancel");
    MockCheck(g_finish_calls == 1 && g_finish_outcome == MOS_INTENT_OUTCOME_CANCELLED,
              "cancel finishes CANCELLED");
    MockCheck(g_intent_id == 0 && !Widget(g_context_label)->visible,
              "cancel clears the intent view");

    NewHost(684, 1216, 0);
    SeedDirs();
    SubmitIntent("sd/books/x.epub", false, NULL, -1, NULL);
    LaunchApp();
    MockCheck(g_finish_calls == 1 && g_finish_outcome == MOS_INTENT_OUTCOME_INVALID,
              "invalid public path finishes INVALID");
    MockCheck(StatusHas("malformed"), "invalid intent payload message");
    MockCheck(g_intent_id == 0, "invalid intent not retained");

    NewHost(684, 1216, CapsWithout(MOS_CAP_MICROPHONE));
    SeedDirs();
    SubmitIntent("user/notes/2026-12-17.md", false, NULL, -1, NULL);
    LaunchApp();
    Tap("Record");
    MockCheck(g_finish_calls == 1 && g_finish_outcome == MOS_INTENT_OUTCOME_UNAVAILABLE,
              "missing microphone finishes UNAVAILABLE");
    MockCheck(g_intent_id == 0 && g_mic_start_calls == 0, "no capture attempted");

    NewHost(684, 1216, 0);
    SeedDirs();
    SeedVoice("20261216-093012.wav", "{\"version\":1,\"title\":\"Clip\"}");
    SubmitIntent("user/voicenotes/20261216-093012.wav", false, NULL, -1, NULL);
    LaunchApp();
    Tap("Open");
    MockCheck(g_mock_audio.active.source == MOS_AUDIO_SOURCE_VOICE &&
                  strcmp(g_mock_audio.active.path, "user/voicenotes/20261216-093012.wav") == 0,
              "Open plays an existing voice note at the request path");
    MockCheck(g_intent_id != 0 && g_finish_calls == 0,
              "Open alone keeps the attach request pending");
    Tap("Cancel");
    MockCheck(g_finish_outcome == MOS_INTENT_OUTCOME_CANCELLED, "Open flow can be cancelled");

    NewHost(684, 1216, 0);
    SeedDirs();
    SubmitIntent("user/books/Dune.epub", true, "Dune", 3, "Selected passage.");
    LaunchApp();
    Tap("Record");
    Tap("Stop");
    MockCheck(g_finish_outcome == MOS_INTENT_OUTCOME_OK, "non-note attach target finishes OK");
    MockFsNode* sidecar = FileNode("user/voicenotes/20251206-054640.json");
    MockCheck(sidecar != NULL, "non-note attach sidecar exists");
    if (sidecar != NULL) {
        voicenotes_sidecar_t sc;
        MockCheck(voicenotes_parse_sidecar(sidecar->data, strlen(sidecar->data), &sc),
                  "non-note sidecar parses");
        MockCheck(sc.note[0] == '\0' && strcmp(sc.book_id, "dune-01") == 0 &&
                      sc.has_chapter && sc.chapter == 3 &&
                      strcmp(sc.quote, "Selected passage.") == 0,
                  "non-note target keeps reading context and omits note");
    }
}

static void TestOldApiFallback(void) {
    printf("== old/short API fallbacks\n");
    NewHost(684, 1216, 0);
    SeedDirs();
    SeedVoice("20261216-093012.wav", "{\"version\":1,\"title\":\"Clip\"}");
    MockApi()->struct_size = (uint32_t)offsetof(struct mos_api, audio_mic_start);
    LaunchApp();
    MockCheck(!MicReady(), "short table hides the microphone group");
    Tap("Record");
    MockCheck(g_mic_start_calls == 0 && StatusHas("unavailable"),
              "short table recording is unavailable");
    TapRow(0);
    MockCheck(g_mock_audio.active.source == MOS_AUDIO_SOURCE_VOICE,
              "short table can still play voice");
    Tap("Stop");

    NewHost(684, 1216, 0);
    SeedDirs();
    SeedVoice("20261216-093012.wav", "{\"version\":1,\"title\":\"Clip\"}");
    MockApi()->struct_size = (uint32_t)offsetof(struct mos_api, audio_play_session);
    LaunchApp();
    MockCheck(!AudioReady(), "short table hides the audio session group");
    MockCheck(!MicReady(), "short table also hides the microphone group");
    TapRow(0);
    MockCheck(g_mock_audio.active.source == MOS_AUDIO_SOURCE_NONE,
              "short table does not call audio_play_session");
    MockCheck(StatusHas("not available"), "short table playback fallback");

    NewHost(684, 1216, 0);
    SeedDirs();
    SeedVoice("20261216-093012.wav", "{\"version\":1,\"title\":\"Clip\"}");
    MockApi()->audio_mic_start = NULL;
    MockApi()->audio_play_session = NULL;
    MockApi()->audio_session_info = NULL;
    MockApi()->intent_finish = NULL;
    SubmitIntent("user/notes/2026-12-17.md", false, NULL, -1, NULL);
    LaunchApp();
    MockCheck(!MicReady(), "NULL microphone callback is detected");
    MockCheck(!AudioReady(), "NULL audio callbacks are detected");
    MockCheck(g_intent_id == 0, "NULL intent callbacks disable the handler");
    Tap("Record");
    MockCheck(g_mic_start_calls == 0, "NULL callbacks are never called");
    TapRow(0);
    MockCheck(g_mock_audio.active.source == MOS_AUDIO_SOURCE_NONE,
              "NULL audio callbacks never start playback");
    MockCheck(StatusHas("not available"), "NULL audio callbacks show the fallback");
}

int main(void) {
    TestEmptyAndLayouts();
    TestListAndSidecars();
    TestRecordingNamesAndSidecar();
    TestRecordingWithoutClock();
    TestMicFailures();
    TestPlayback();
    TestPlayButton();
    TestDelete();
    TestRelaunch();
    TestIntentFlows();
    TestOldApiFallback();
    if (MockFailures() != 0) {
        printf("voicenotes_ui: FAIL %d\n", MockFailures());
        return 1;
    }
    printf("voicenotes_ui: PASS\n");
    return 0;
}
