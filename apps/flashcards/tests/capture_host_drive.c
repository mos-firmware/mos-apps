/*
 * capture_host_drive.c — Reader capture integration host test for Flashcards
 * (not shipped). Reuses the frozen host_drive.c mock (with its main renamed)
 * and adds a deterministic mock handler for typed intents:
 *   - ABI guard: missing cap, old shorter table, missing/non-NULL hook,
 *     normal launch, DONE/IDLE status
 *   - prefilled editable word/definition + existing/new deck selection,
 *     single-line \n fallback and text_area_ex multiline
 *   - duplicate detection (word/definition/deck), edit-existing or Cancel
 *   - Cancel/no-save, Save/write/relaunch/review, rollback on write, short
 *     write and rename failure (finish OK only after a successful save)
 *   - full/corrupt/unavailable storage, over-limit/malformed/unsupported
 *     drafts, take failure, stale/finish denial, Home/cleanup relaunch
 *
 * Run: sh apps/flashcards/tests/run_capture.sh
 */
#include <stddef.h>

#define main host_drive_original_main
#include "host_drive.c"
#undef main

/* ------------------------------------------------------ intent mock state */

static uint32_t g_cap_state;
static uint32_t g_cap_id;
static uint32_t g_cap_next_id;
static uint32_t g_cap_action;
static uint32_t g_cap_done_outcome;
static bool g_cap_done_valid;
static mos_intent_t g_cap_payload;
static int g_cap_status_calls;
static int g_cap_take_calls;
static int g_cap_finish_calls;
static uint32_t g_cap_last_finish_id;
static uint32_t g_cap_last_finish_outcome;
static mos_result_t g_cap_take_override;
static mos_result_t g_cap_finish_override;
static bool g_cap_fail_write;
static int32_t g_cap_short_write_limit;
static bool g_cap_fail_rename;
static bool g_cap_fail_read;
static uint32_t g_cap_area_flags;

static int32_t Cap_FRead(void* h, void* fp, void* b, uint32_t bytes) {
    if (g_cap_fail_read) {
        return -1;
    }
    return M_FRead(h, fp, b, bytes);
}

static int32_t Cap_FWrite(void* h, void* fp, const void* b, uint32_t bytes) {
    if (g_cap_fail_write) {
        return -1;
    }
    if (g_cap_short_write_limit >= 0) {
        if (g_cap_short_write_limit == 0) {
            return -1;
        }
        if ((uint32_t)g_cap_short_write_limit < bytes) {
            bytes = (uint32_t)g_cap_short_write_limit;
        }
        g_cap_short_write_limit = 0;
    }
    return M_FWrite(h, fp, b, bytes);
}

static mos_result_t Cap_FRename(void* h, const char* from, const char* to) {
    if (g_cap_fail_rename) {
        return MOS_ERR_IO;
    }
    return M_FRename(h, from, to);
}

static mos_result_t Cap_IntentSubmit(void* h, const mos_intent_t* intent, uint32_t size,
                                     uint32_t* id_out) {
    (void)h;
    (void)intent;
    (void)size;
    (void)id_out;
    return MOS_ERR_UNSUPPORTED;
}

static mos_result_t Cap_IntentStatus(void* h, mos_intent_result_t* out, uint32_t out_size) {
    (void)h;
    ++g_cap_status_calls;
    if (out == NULL || out_size < (uint32_t)sizeof(*out)) {
        return MOS_ERR_INVALID;
    }
    if (out->version != MOS_INTENT_VERSION) {
        return MOS_ERR_UNSUPPORTED;
    }
    if (out->struct_size != (uint32_t)sizeof(*out) || out->struct_size != out_size) {
        return MOS_ERR_INVALID;
    }
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(*out);
    out->version = MOS_INTENT_VERSION;
    if (g_cap_state == MOS_INTENT_STATE_PENDING) {
        out->request_id = g_cap_id;
        out->action = g_cap_action;
        out->state = MOS_INTENT_STATE_PENDING;
        out->outcome = MOS_INTENT_OUTCOME_NONE;
    } else if (g_cap_done_valid) {
        out->request_id = g_cap_id;
        out->action = g_cap_action;
        out->state = MOS_INTENT_STATE_DONE;
        out->outcome = g_cap_done_outcome;
    } else {
        out->state = MOS_INTENT_STATE_IDLE;
        out->outcome = MOS_INTENT_OUTCOME_NONE;
    }
    snprintf(out->detail, sizeof(out->detail), "%s",
             g_cap_state == MOS_INTENT_STATE_PENDING ? "pending" : "done");
    return MOS_OK;
}

static mos_result_t Cap_IntentTake(void* h, uint32_t request_id, mos_intent_t* out,
                                   uint32_t out_size) {
    (void)h;
    ++g_cap_take_calls;
    if (g_cap_take_override != MOS_OK) {
        return g_cap_take_override;
    }
    if (out == NULL || out_size < (uint32_t)sizeof(*out)) {
        return MOS_ERR_INVALID;
    }
    if (out->version != MOS_INTENT_VERSION) {
        return MOS_ERR_UNSUPPORTED;
    }
    if (out->struct_size != (uint32_t)sizeof(*out) || out->struct_size != out_size) {
        return MOS_ERR_INVALID;
    }
    if (g_cap_state != MOS_INTENT_STATE_PENDING || request_id != g_cap_id) {
        return MOS_ERR_INVALID;
    }
    *out = g_cap_payload;
    out->struct_size = (uint32_t)sizeof(*out);
    out->version = MOS_INTENT_VERSION;
    return MOS_OK;
}

static mos_result_t Cap_IntentFinish(void* h, uint32_t request_id, uint32_t outcome) {
    (void)h;
    ++g_cap_finish_calls;
    g_cap_last_finish_id = request_id;
    g_cap_last_finish_outcome = outcome;
    if (g_cap_finish_override != MOS_OK) {
        return g_cap_finish_override;
    }
    if (outcome == MOS_INTENT_OUTCOME_NONE || outcome > MOS_INTENT_OUTCOME_FAILED) {
        return MOS_ERR_INVALID;
    }
    if (g_cap_state != MOS_INTENT_STATE_PENDING || request_id != g_cap_id) {
        return MOS_ERR_INVALID;
    }
    g_cap_state = MOS_INTENT_STATE_DONE;
    g_cap_done_valid = true;
    g_cap_done_outcome = outcome;
    return MOS_OK;
}

static void* Cap_TextAreaEx(void* h, void* p, mos_rect_t r, const char* t, uint32_t max_bytes,
                            uint32_t flags, mos_event_cb cb, void* c) {
    (void)h;
    (void)p;
    (void)max_bytes;
    g_cap_area_flags = flags;
    TW* w = T_New("text_area", r, t, cb, c);
    if (g_area_n < 8) {
        g_area[g_area_n++] = w;
    }
    return w;
}

/* ------------------------------------------------------------- test setup */

static void Cap_Api(void) {
    g_api.abi_version = MOS_ABI_VERSION;
    g_api.struct_size = (uint32_t)sizeof(struct mos_api);
    g_api.width = 684;
    g_api.height = 1216;
    g_api.caps = MOS_CAP_UI | MOS_CAP_CANVAS | MOS_CAP_FONTS | MOS_CAP_TOUCH |
                 MOS_CAP_KEYBOARD | MOS_CAP_STORAGE | MOS_CAP_NOTIFY | MOS_CAP_DIALOGS |
                 MOS_CAP_INTENTS;
    g_api.file_read = Cap_FRead;
    g_api.file_write = Cap_FWrite;
    g_api.file_rename = Cap_FRename;
    g_api.text_area_ex = NULL;
    g_api.intent_submit = Cap_IntentSubmit;
    g_api.intent_status = Cap_IntentStatus;
    g_api.intent_take = Cap_IntentTake;
    g_api.intent_finish = Cap_IntentFinish;
    g_cap_state = MOS_INTENT_STATE_IDLE;
    g_cap_id = 0;
    g_cap_next_id = 0;
    g_cap_action = 0;
    g_cap_done_outcome = 0;
    g_cap_done_valid = false;
    memset(&g_cap_payload, 0, sizeof(g_cap_payload));
    g_cap_payload.struct_size = (uint32_t)sizeof(g_cap_payload);
    g_cap_payload.version = MOS_INTENT_VERSION;
    g_cap_status_calls = 0;
    g_cap_take_calls = 0;
    g_cap_finish_calls = 0;
    g_cap_last_finish_id = 0;
    g_cap_last_finish_outcome = 0;
    g_cap_take_override = MOS_OK;
    g_cap_finish_override = MOS_OK;
    g_cap_fail_write = false;
    g_cap_short_write_limit = -1;
    g_cap_fail_rename = false;
    g_cap_fail_read = false;
    g_cap_area_flags = 0;
}

static void Cap_Setup(void) {
    ResetDevice();
    Cap_Api();
}

static void Cap_SeedDraft(const char* word, const char* definition, const char* deck) {
    memset(&g_cap_payload, 0, sizeof(g_cap_payload));
    g_cap_payload.struct_size = (uint32_t)sizeof(g_cap_payload);
    g_cap_payload.version = MOS_INTENT_VERSION;
    g_cap_payload.action = MOS_INTENT_CREATE_FLASHCARD;
    snprintf(g_cap_payload.word, sizeof(g_cap_payload.word), "%s", word != NULL ? word : "");
    snprintf(g_cap_payload.definition, sizeof(g_cap_payload.definition), "%s",
             definition != NULL ? definition : "");
    snprintf(g_cap_payload.deck, sizeof(g_cap_payload.deck), "%s", deck != NULL ? deck : "");
    ++g_cap_next_id;
    if (g_cap_next_id == 0) {
        g_cap_next_id = 1;
    }
    g_cap_id = g_cap_next_id;
    g_cap_action = MOS_INTENT_CREATE_FLASHCARD;
    g_cap_state = MOS_INTENT_STATE_PENDING;
    g_cap_done_valid = false;
    g_cap_done_outcome = MOS_INTENT_OUTCOME_NONE;
}

static void Cap_Snapshot(const char* path, char* out, size_t cap) {
    const char* t = FileText(path);
    if (t == NULL) {
        out[0] = '\0';
    } else {
        snprintf(out, cap, "%s", t);
    }
}

static bool Cap_FileEquals(const char* path, const char* snap) {
    const char* t = FileText(path);
    return t != NULL && strcmp(t, snap) == 0;
}

static bool Cap_AreaIs(int index, const char* want) {
    if (index < 0 || index >= g_area_n || g_area[index] == NULL) {
        return false;
    }
    return strcmp(((TW*)g_area[index])->text, want) == 0;
}

static bool Cap_AreaContains(int index, const char* needle) {
    if (index < 0 || index >= g_area_n || g_area[index] == NULL) {
        return false;
    }
    return strstr(((TW*)g_area[index])->text, needle) != NULL;
}

static void Cap_ExpectErrorCancel(const char* needle, const char* what) {
    printf("\n-- capture error: %s --\n", what);
    Check(Boot() == 0, "error draft boots");
    Check(s_capture_active && s_capture_mode == CAP_ERROR, "capture error state active");
    Check(s_screen == SC_CAPTURE_NOTICE, "notice screen shown");
    Check(FindWidget("label", needle, true) != NULL, "useful error text shown");
    Check(FindWidget("button", "Cancel", true) != NULL, "Cancel offered on error");
    Check(FindWidget("button", "Save", true) == NULL, "Save hidden on error");
    Check(g_cap_finish_calls == 0, "no finish before Cancel");
    Check(Tap("Cancel"), "tap Cancel on error");
    Check(g_cap_finish_calls == 1 && g_cap_last_finish_id == g_cap_id &&
              g_cap_last_finish_outcome == MOS_INTENT_OUTCOME_CANCELLED,
          "Cancel finishes CANCELLED with matching id");
    Check(!s_capture_active && s_screen == SC_HOME, "Cancel returns home and clears capture");
}

/* -------------------------------------------------------------------- main */

int main(void) {
    printf("flashcards capture host test: ABI %d\n", MOS_ABI_VERSION);

    /* ------------------------------------------------------ ABI fallbacks */
    {
        char snap[2048];
        printf("\n-- ABI fallbacks and normal launch --\n");
        Cap_Setup();
        Check(Boot() == 0, "normal launch boots");
        Check(s_screen == SC_HOME && !s_capture_active, "normal launch stays standalone home");
        Check(VisibleLabel("No cards yet"), "normal empty state preserved");
        Check(g_cap_take_calls == 0 && g_cap_finish_calls == 0, "no intent calls without pending");

        Cap_Setup();
        Cap_SeedDraft("blocked", "cap", "test");
        g_api.caps &= ~MOS_CAP_INTENTS;
        Check(Boot() == 0, "missing CAP_INTENTS boots");
        Check(s_screen == SC_HOME && !s_capture_active, "missing cap keeps standalone UI");
        Check(g_cap_take_calls == 0 && g_cap_finish_calls == 0, "missing cap touches no intent");

        Cap_Setup();
        Cap_SeedDraft("blocked", "old table", "test");
        g_api.struct_size = (uint32_t)offsetof(struct mos_api, intent_submit);
        Check(Boot() == 0, "old shorter table boots");
        Check(s_screen == SC_HOME && !s_capture_active, "shorter table keeps standalone UI");
        Check(g_cap_take_calls == 0 && g_cap_finish_calls == 0, "shorter table touches no intent");

        for (int hook = 0; hook < 4; ++hook) {
            Cap_Setup();
            Cap_SeedDraft("blocked", "null hook", "test");
            if (hook == 0) g_api.intent_status = NULL;
            if (hook == 1) g_api.intent_take = NULL;
            if (hook == 2) g_api.intent_finish = NULL;
            if (hook == 3) g_api.intent_submit = NULL;
            Check(Boot() == 0, "NULL hook boots");
            Check(s_screen == SC_HOME && !s_capture_active, "NULL hook keeps standalone UI");
            Check(g_cap_take_calls == 0 && g_cap_finish_calls == 0, "NULL hook touches no intent");
        }

        Cap_Setup();
        Cap_SeedDraft("done draft", "already handled", "test");
        g_cap_state = MOS_INTENT_STATE_DONE;
        g_cap_done_valid = true;
        g_cap_done_outcome = MOS_INTENT_OUTCOME_CANCELLED;
        Check(Boot() == 0, "DONE status boots");
        Check(s_screen == SC_HOME && !s_capture_active, "DONE status keeps normal standalone UI");
        Check(g_cap_take_calls == 0 && g_cap_finish_calls == 0, "DONE status not re-consumed");
        Cap_Snapshot("cards.jsonl", snap, sizeof(snap));
        Check(T_Node("cards.jsonl") == NULL, "no card file created on fallbacks");
    }

    /* ------------------------------------- prefill, edit, save, relaunch */
    {
        char snap[2048];
        uint32_t seed_id;
        printf("\n-- prefilled editable capture, save, relaunch, review --\n");
        Cap_Setup();
        PutDeck(1); /* existing deck "test" and card "front 0" */
        Cap_SeedDraft("serendipity", "finding something\ngood by chance", "reading");
        seed_id = g_cap_id;
        Check(Boot() == 0, "capture draft boots");
        Check(s_capture_active && s_capture_mode == CAP_EDIT, "capture editor opens");
        Check(s_screen == SC_EDIT && s_edit_index == -1, "new card editor prefilled");
        Check(g_cap_take_calls == 1 && g_cap_status_calls >= 1, "status identified and take consumed");
        Check(g_cap_finish_calls == 0, "no finish before user saves");
        Check(VisibleLabel("New card"), "capture editor title");
        Check(Cap_AreaIs(0, "serendipity"), "front prefilled from word");
        Check(Cap_AreaIs(1, "finding something\\ngood by chance"),
              "single-line fallback prefill escapes real newline");
        Check(Cap_AreaIs(2, "reading"), "deck prefilled from draft");
        Check(FindWidget("button", "default", true) != NULL, "default deck chip visible");
        Check(FindWidget("button", "reading", true) != NULL, "new draft deck chip visible");
        Check(FindWidget("button", "test", true) != NULL, "existing deck chip visible");
        Check(VisibleLabel("Use \\n for a line break"), "single-line hint preserved");
        Check(T_Node("cards.jsonl") != NULL, "existing card file still present");
        Cap_Snapshot("cards.jsonl", snap, sizeof(snap));

        SetArea(0, "serendipity edited");
        SetArea(1, "line one\\nline two");
        SetArea(2, "geo");
        Check(Tap("Save"), "save edited capture draft");
        Check(g_cap_finish_calls == 1 && g_cap_last_finish_id == seed_id &&
                  g_cap_last_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "Save finishes OK with matching request");
        Check(!s_capture_active && s_screen == SC_HOME, "saved capture returns home");
        Check(s_count == 2, "new card appended");
        Check(fc_same(s_cards[1].front, "serendipity edited"), "edited front saved");
        Check(fc_same(s_cards[1].back, "line one\nline two"), "real newline saved");
        Check(fc_same(s_cards[1].deck, "geo"), "edited deck saved");
        Check(s_cards[1].interval_days == 0 && s_cards[1].reps == 0 && s_cards[1].lapses == 0 &&
                  s_cards[1].ease == FC_EASE_DEFAULT && s_cards[1].due_day == s_today,
              "captured card is a new due-today card");
        Check(T_Node("cards.jsonl.tmp") == NULL, "no temp file left after save");
        Check(FileText("cards.jsonl") != NULL && strstr(FileText("cards.jsonl"), "serendipity edited") != NULL &&
                  strstr(FileText("cards.jsonl"), "line one\\nline two") != NULL,
              "cards.jsonl contains JSON-escaped capture card");
        Check(strstr(FileText("cards.jsonl"), "front 0") != NULL, "previous cards preserved");

        Check(Boot() == 0, "relaunch after capture save");
        Check(s_screen == SC_HOME && !s_capture_active, "relaunch with DONE status is standalone");
        Check(s_count == 2, "relaunch keeps both cards");
        Check(g_cap_take_calls == 1 && g_cap_finish_calls == 1, "relaunch does not reuse request");
        Check(Tap("Review"), "open review after relaunch");
        Check(s_screen == SC_REVIEW && s_queue_len == 2, "both new cards queued");
        Check(VisibleLabel("front 0"), "existing card first in queue");
        Check(Tap("Show answer") && Tap("Good"), "grade existing card");
        Check(VisibleLabel("serendipity edited"), "captured card appears in review");
        Check(Tap("Show answer"), "reveal captured card");
        Check(FindWidget("label", "line one\nline two", true) != NULL,
              "captured multiline back shown in review");
        Check(Tap("Good"), "grade captured card");
        Check(VisibleLabel("Done for today"), "review session completes");
        Check(Tap("Back") && s_screen == SC_HOME, "leave review to home");
        Check(T_Node("cards.jsonl.tmp") == NULL && FileText("cards.jsonl") != NULL,
              "deck file remains intact after review saves");
    }

    /* ------------------------------- multiline text_area_ex + deck chip */
    {
        printf("\n-- text_area_ex multiline capture and existing deck chip --\n");
        Cap_Setup();
        PutDeck(1);
        g_api.text_area_ex = Cap_TextAreaEx;
        Cap_SeedDraft("mitochondria", "cell power plant\nwith newline", "biology");
        Check(Boot() == 0, "multiline capture boots");
        Check(s_capture_active && s_multiline_back, "multiline back used when text_area_ex present");
        Check((g_cap_area_flags & MOS_TEXT_MULTILINE) != 0 &&
                  (g_cap_area_flags & MOS_TEXT_WRAP) != 0,
              "text_area_ex requested multiline and wrap");
        Check(Cap_AreaIs(1, "cell power plant\nwith newline"), "raw newline prefilled in multiline back");
        Check(VisibleLabel("Line breaks allowed"), "multiline hint shown");
        Check(FindWidget("button", "biology", true) != NULL, "draft deck chip listed");
        Check(Tap("test"), "select existing deck chip");
        Check(Cap_AreaIs(2, "test"), "existing deck chip fills deck field");
        SetArea(0, "mitochondria edited");
        SetArea(1, "line A\nline B\\nliteral");
        Check(Tap("Save"), "save multiline capture");
        Check(g_cap_finish_calls == 1 &&
                  g_cap_last_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "multiline capture finishes OK");
        Check(s_count == 2 && fc_same(s_cards[1].deck, "test"), "existing deck selected on save");
        Check(fc_same(s_cards[1].back, "line A\nline B\\nliteral"),
              "real newline and literal backslash-n preserved");
        Check(T_Node("cards.jsonl.tmp") == NULL, "multiline save leaves no temp");
        g_api.text_area_ex = NULL;
    }

    /* --------------------------------------------- duplicate handling */
    {
        char snap[2048];
        printf("\n-- duplicate edit-existing path --\n");
        Cap_Setup();
        PutDeck(1);
        Cap_SeedDraft("front 0", "back 0", "test");
        Check(Boot() == 0, "duplicate draft boots");
        Check(s_capture_active && s_screen == SC_EDIT, "duplicate draft prefilled in editor");
        Cap_Snapshot("cards.jsonl", snap, sizeof(snap));
        Check(Tap("Save"), "attempt duplicate save");
        Check(s_capture_mode == CAP_DUP && s_screen == SC_CAPTURE_NOTICE,
              "duplicate opens notice instead of saving");
        Check(s_count == 1 && g_cap_finish_calls == 0, "no card added and no finish yet");
        Check(Cap_FileEquals("cards.jsonl", snap) && T_Node("cards.jsonl.tmp") == NULL,
              "duplicate attempt leaves file untouched");
        Check(FindWidget("label", "already exists", true) != NULL, "duplicate is explained");
        Check(FindWidget("button", "Edit existing", true) != NULL, "Edit existing offered");
        Check(FindWidget("button", "Cancel", true) != NULL, "Cancel offered on duplicate");
        Check(Tap("Edit existing"), "tap Edit existing");
        Check(s_screen == SC_EDIT && s_edit_index == 0 && s_capture_mode == CAP_EDIT,
              "existing card editor opens in capture");
        Check(VisibleLabel("Edit card"), "existing editor title");
        Check(FindWidget("button", "Delete", true) == NULL, "Delete hidden during capture edit");
        Check(Cap_AreaIs(0, "front 0") && Cap_AreaIs(1, "back 0") && Cap_AreaIs(2, "test"),
              "existing card fields loaded");
        s_cards[0].interval_days = 7;
        s_cards[0].due_day = s_today + 3;
        s_cards[0].reps = 2;
        s_cards[0].ease = 270;
        SetArea(0, "front 0 edited");
        Check(Tap("Save"), "save edit of existing duplicate card");
        Check(s_count == 1, "editing existing does not add a card");
        Check(fc_same(s_cards[0].front, "front 0 edited"), "existing card updated");
        Check(s_cards[0].interval_days == 7 && s_cards[0].due_day == s_today + 3 &&
                  s_cards[0].reps == 2 && s_cards[0].ease == 270,
              "existing scheduling preserved by capture edit");
        Check(g_cap_finish_calls == 1 &&
                  g_cap_last_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "edit-existing Save finishes OK");
        Check(FileText("cards.jsonl") != NULL && strstr(FileText("cards.jsonl"), "front 0 edited") != NULL,
              "edit persisted to cards.jsonl");

        printf("\n-- duplicate cancel path --\n");
        Cap_Setup();
        PutDeck(1);
        Cap_SeedDraft("front 0", "back 0", "test");
        Check(Boot() == 0 && Tap("Save"), "duplicate again");
        Cap_Snapshot("cards.jsonl", snap, sizeof(snap));
        Check(Tap("Cancel"), "Cancel duplicate notice");
        Check(g_cap_finish_calls == 1 &&
                  g_cap_last_finish_outcome == MOS_INTENT_OUTCOME_CANCELLED,
              "duplicate Cancel finishes CANCELLED");
        Check(s_count == 1 && Cap_FileEquals("cards.jsonl", snap) && !s_capture_active,
              "duplicate Cancel changes nothing");

        printf("\n-- same word/definition in a different deck is not duplicate --\n");
        Cap_Setup();
        PutDeck(1);
        Cap_SeedDraft("front 0", "back 0", "other");
        Check(Boot() == 0 && Tap("Save"), "save distinct deck draft");
        Check(s_count == 2 && fc_same(s_cards[1].deck, "other"), "different deck creates card");
        Check(g_cap_finish_calls == 1 &&
                  g_cap_last_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "distinct deck finishes OK");
    }

    /* ------------------------------------------------ Cancel and cleanup */
    {
        char snap[2048];
        printf("\n-- cancel no-save and relaunch cleanup --\n");
        Cap_Setup();
        PutDeck(1);
        Cap_SeedDraft("cancel me", "nothing saved", "test");
        Check(Boot() == 0 && s_capture_active, "capture editor before cancel");
        Check(Cap_AreaIs(0, "cancel me") && Cap_AreaIs(1, "nothing saved"), "draft prefilled");
        Cap_Snapshot("cards.jsonl", snap, sizeof(snap));
        SetArea(0, "cancel edited");
        Check(Tap("Cancel"), "tap editor Cancel");
        Check(g_cap_finish_calls == 1 &&
                  g_cap_last_finish_outcome == MOS_INTENT_OUTCOME_CANCELLED,
              "editor Cancel finishes CANCELLED");
        Check(!s_capture_active && s_screen == SC_HOME, "Cancel returns home");
        Check(s_count == 1 && Cap_FileEquals("cards.jsonl", snap), "Cancel does not change cards file");
        Check(T_Node("cards.jsonl.tmp") == NULL, "Cancel writes no temp");
        Check(Boot() == 0, "relaunch after cancel");
        Check(s_screen == SC_HOME && !s_capture_active && s_count == 1, "relaunch is standalone");
        Check(g_cap_take_calls == 1 && g_cap_finish_calls == 1, "stale done request not replayed");

        printf("\n-- Home/close during capture ends CANCELLED --\n");
        Cap_Setup();
        PutDeck(1);
        Cap_SeedDraft("home closes", "draft", "test");
        Check(Boot() == 0 && s_capture_active, "capture active before simulated Home");
        Cap_Snapshot("cards.jsonl", snap, sizeof(snap));
        g_cap_state = MOS_INTENT_STATE_DONE;
        g_cap_done_valid = true;
        g_cap_done_outcome = MOS_INTENT_OUTCOME_CANCELLED;
        Check(Boot() == 0, "relaunch after close-without-finish");
        Check(s_screen == SC_HOME && !s_capture_active, "closed capture leaves standalone home");
        Check(s_count == 1 && Cap_FileEquals("cards.jsonl", snap), "close without save preserves deck");
        Check(g_cap_finish_calls == 0 && g_cap_take_calls == 1,
              "close without finish loses nothing and new launch does not replay request");
    }

    /* -------------------------------------- storage full / corrupt / off */
    {
        char snap[65536];
        printf("\n-- full deck capture error --\n");
        Cap_Setup();
        PutDeck(FC_MAX_CARDS);
        Cap_SeedDraft("one too many", "no room", "test");
        Cap_Snapshot("cards.jsonl", snap, sizeof(snap));
        Cap_ExpectErrorCancel("full", "full deck");
        Check(s_count == FC_MAX_CARDS && Cap_FileEquals("cards.jsonl", snap),
              "full deck error changes nothing");
        Check(g_cap_take_calls == 1, "full deck still consumed owned draft copy");

        printf("\n-- corrupt deck capture error --\n");
        Cap_Setup();
        T_PutFile("cards.jsonl", "{garbage not json\n");
        Cap_SeedDraft("keep corrupt", "untouched", "test");
        Cap_ExpectErrorCancel("damaged", "corrupt deck");
        Check(FileText("cards.jsonl") != NULL && strstr(FileText("cards.jsonl"), "garbage") != NULL,
              "corrupt deck bytes preserved on Cancel");
        Check(T_Node("cards.jsonl.tmp") == NULL, "corrupt deck no temp");

        printf("\n-- storage unavailable capture error --\n");
        Cap_Setup();
        g_api.caps &= ~MOS_CAP_STORAGE;
        Cap_SeedDraft("no storage", "draft", "test");
        Cap_ExpectErrorCancel("Storage unavailable", "storage cap off");
        Check(s_count == 0 && T_Node("cards.jsonl") == NULL, "no cards written without storage");

        printf("\n-- unreadable deck capture error --\n");
        Cap_Setup();
        PutDeck(1);
        Cap_SeedDraft("read fail", "draft", "test");
        Cap_Snapshot("cards.jsonl", snap, sizeof(snap));
        g_cap_fail_read = true;
        Cap_ExpectErrorCancel("Could not read cards", "deck read error");
        g_cap_fail_read = false;
        Check(s_count == 0 && Cap_FileEquals("cards.jsonl", snap),
              "unreadable deck left untouched");
    }

    /* ------------------------------ malformed / over-limit / unsupported */
    {
        printf("\n-- malformed draft: whitespace word --\n");
        Cap_Setup();
        Cap_SeedDraft("   ", "definition", "test");
        Cap_ExpectErrorCancel("invalid", "whitespace word");
        Check(T_Node("cards.jsonl") == NULL, "no file written for invalid draft");

        printf("\n-- malformed draft: empty definition --\n");
        Cap_Setup();
        Cap_SeedDraft("word", "", "test");
        Cap_ExpectErrorCancel("invalid", "empty definition");

        printf("\n-- malformed draft: invalid UTF-8 --\n");
        Cap_Setup();
        Cap_SeedDraft("word", "definition", "test");
        g_cap_payload.word[0] = (char)0xFF;
        g_cap_payload.word[1] = '\0';
        Cap_ExpectErrorCancel("invalid", "invalid UTF-8");

        printf("\n-- malformed draft: unterminated word --\n");
        Cap_Setup();
        Cap_SeedDraft("word", "definition", "test");
        memset(g_cap_payload.word, 'a', sizeof(g_cap_payload.word));
        Cap_ExpectErrorCancel("invalid", "unterminated word");

        printf("\n-- malformed draft: bad source context --\n");
        Cap_Setup();
        Cap_SeedDraft("word", "definition", "test");
        g_cap_payload.flags = MOS_INTENT_FLAG_HAS_SOURCE;
        Cap_ExpectErrorCancel("invalid", "malformed source");

        printf("\n-- valid optional source context accepted --\n");
        Cap_Setup();
        Cap_SeedDraft("with source", "definition", "test");
        g_cap_payload.flags = MOS_INTENT_FLAG_HAS_SOURCE;
        g_cap_payload.source.struct_size = (uint32_t)sizeof(mos_reading_context_t);
        g_cap_payload.source.version = MOS_READING_CONTEXT_VERSION;
        g_cap_payload.source.flags = MOS_READING_CTX_ACTIVE | MOS_READING_CTX_HAS_BOOK_ID |
                                     MOS_READING_CTX_HAS_CHAPTER | MOS_READING_CTX_HAS_PAGE;
        snprintf(g_cap_payload.source.book_id, sizeof(g_cap_payload.source.book_id), "book-1");
        snprintf(g_cap_payload.source.title, sizeof(g_cap_payload.source.title), "A Book");
        g_cap_payload.source.chapter_index = 2;
        g_cap_payload.source.page = 7;
        Check(Boot() == 0 && s_capture_active && s_screen == SC_EDIT,
              "valid source context still opens capture editor");
        Check(Tap("Cancel") && g_cap_last_finish_outcome == MOS_INTENT_OUTCOME_CANCELLED,
              "source draft cancels cleanly");

        printf("\n-- over-limit draft: definition --\n");
        Cap_Setup();
        Cap_SeedDraft("word", "definition", "test");
        memset(g_cap_payload.definition, 'd', 320);
        g_cap_payload.definition[320] = '\0';
        Cap_ExpectErrorCancel("too long", "definition over card limit");

        printf("\n-- over-limit draft: deck --\n");
        Cap_Setup();
        Cap_SeedDraft("word", "definition", "test");
        memset(g_cap_payload.deck, 'k', 24);
        g_cap_payload.deck[24] = '\0';
        Cap_ExpectErrorCancel("too long", "deck over card limit");

        printf("\n-- unsupported action --\n");
        Cap_Setup();
        Cap_SeedDraft("word", "definition", "test");
        g_cap_payload.action = MOS_INTENT_LOOKUP_WORD;
        g_cap_action = MOS_INTENT_LOOKUP_WORD;
        Cap_ExpectErrorCancel("Unsupported", "unsupported action");
        Check(g_cap_take_calls == 0, "unsupported action payload not taken");

        printf("\n-- take failure --\n");
        Cap_Setup();
        Cap_SeedDraft("word", "definition", "test");
        g_cap_take_override = MOS_ERR_DENIED;
        Cap_ExpectErrorCancel("Could not read", "take denied");
        Check(g_cap_take_calls == 1, "take was attempted once");
    }

    /* ------------------------- write/short-write/rename failure rollback */
    {
        char snap[2048];
        printf("\n-- capture save failure rollback and ordering --\n");
        Cap_Setup();
        PutDeck(1);
        Cap_SeedDraft("draft word", "draft def", "test");
        Check(Boot() == 0 && s_capture_active, "capture editor for failure tests");
        Cap_Snapshot("cards.jsonl", snap, sizeof(snap));
        SetArea(0, "edited capture");
        SetArea(1, "edited back");
        SetArea(2, "test");

        g_cap_short_write_limit = 5;
        Check(Tap("Save"), "attempt short-write save");
        Check(s_capture_active && s_screen == SC_EDIT, "short write keeps capture editor");
        Check(s_count == 1, "short write rolls back candidate card");
        Check(Cap_FileEquals("cards.jsonl", snap), "short write preserves complete previous file");
        Check(T_Node("cards.jsonl.tmp") == NULL, "short write removes temp");
        Check(g_cap_finish_calls == 0, "short write never finishes OK");
        Check(strstr(g_toast, "Could not save cards") != NULL, "short write failure toast");
        Check(Cap_AreaIs(0, "edited capture") && Cap_AreaIs(1, "edited back") &&
                  Cap_AreaIs(2, "test"),
              "draft editor remains usable after short write");
        g_cap_short_write_limit = -1;

        g_cap_fail_write = true;
        Check(Tap("Save"), "attempt failing-write save");
        Check(s_capture_active && s_screen == SC_EDIT && s_count == 1,
              "write failure keeps editor and rolls back");
        Check(Cap_FileEquals("cards.jsonl", snap), "write failure preserves file bytes");
        Check(g_cap_finish_calls == 0 && T_Node("cards.jsonl.tmp") == NULL,
              "write failure no finish and no temp");
        g_cap_fail_write = false;

        Check(Tap("Save"), "retry same draft after write failure");
        Check(g_cap_finish_calls == 1 &&
                  g_cap_last_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "successful retry finishes OK after save");
        Check(s_count == 2 && fc_same(s_cards[1].front, "edited capture"), "retry saved draft");
        Check(FileText("cards.jsonl") != NULL && strstr(FileText("cards.jsonl"), "edited capture") != NULL,
              "retry persisted to file");

        printf("\n-- rename failure preserves previous file bytes --\n");
        Cap_Setup();
        PutDeck(1);
        Cap_SeedDraft("rename draft", "rename back", "test");
        Check(Boot() == 0 && s_capture_active, "capture editor before rename failure");
        Cap_Snapshot("cards.jsonl", snap, sizeof(snap));
        g_cap_fail_rename = true;
        Check(Tap("Save"), "attempt rename-failing save");
        Check(s_capture_active && s_screen == SC_EDIT && s_count == 1,
              "rename failure keeps editor and rollback");
        Check(Cap_FileEquals("cards.jsonl", snap), "rename failure preserves live cards.jsonl");
        Check(T_Node("cards.jsonl.tmp") == NULL, "rename failure removes temp only");
        Check(g_cap_finish_calls == 0, "rename failure never finishes OK");
        Check(strstr(g_toast, "Could not save cards") != NULL, "rename failure toast");
        Check(Cap_AreaIs(0, "rename draft") && Cap_AreaIs(1, "rename back"),
              "draft usable after rename failure");
        g_cap_fail_rename = false;
        Check(Tap("Save"), "retry save after rename failure");
        Check(g_cap_finish_calls == 1 &&
                  g_cap_last_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "rename retry finishes OK");
        Check(s_count == 2 && FileText("cards.jsonl") != NULL &&
                  strstr(FileText("cards.jsonl"), "rename draft") != NULL,
              "rename retry persisted");
    }

    /* ----------------------------------------- finish denial / stale IDs */
    {
        char snap[2048];
        printf("\n-- finish denial on save --\n");
        Cap_Setup();
        PutDeck(1);
        Cap_SeedDraft("finish denied", "back", "test");
        Check(Boot() == 0 && s_capture_active, "capture before finish denial");
        Cap_Snapshot("cards.jsonl", snap, sizeof(snap));
        SetArea(0, "finish denied saved");
        g_cap_finish_override = MOS_ERR_DENIED;
        Check(Tap("Save"), "save with finish denial");
        Check(g_cap_finish_calls == 1 && g_cap_last_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "finish OK attempt made only after save");
        Check(s_count == 2 && FileText("cards.jsonl") != NULL &&
                  strstr(FileText("cards.jsonl"), "finish denied saved") != NULL,
              "card is durably saved even if finish denied");
        Check(!s_capture_active && s_screen == SC_HOME, "denied finish leaves usable standalone home");
        Check(strstr(g_toast, "could not return") != NULL, "denied finish reported");
        g_cap_finish_override = MOS_OK;

        printf("\n-- stale cancel request --\n");
        Cap_Setup();
        PutDeck(1);
        Cap_SeedDraft("stale", "draft", "test");
        Check(Boot() == 0 && s_capture_active, "capture before stale cancel");
        Cap_Snapshot("cards.jsonl", snap, sizeof(snap));
        g_cap_state = MOS_INTENT_STATE_DONE;
        g_cap_done_valid = true;
        g_cap_done_outcome = MOS_INTENT_OUTCOME_CANCELLED;
        Check(Tap("Cancel"), "cancel stale request");
        Check(g_cap_finish_calls == 1 && g_cap_last_finish_id == g_cap_id &&
                  g_cap_last_finish_outcome == MOS_INTENT_OUTCOME_CANCELLED,
              "stale Cancel still submits CANCELLED id");
        Check(!s_capture_active && s_screen == SC_HOME && s_count == 1 &&
                  Cap_FileEquals("cards.jsonl", snap),
              "stale Cancel keeps deck and returns home");
        Check(strstr(g_toast, "Could not return") != NULL, "stale finish denial surfaced");
    }

    /* ------------------------------------------- portrait/landscape bounds */
    {
        printf("\n-- capture screens fit portrait and landscape --\n");
        Cap_Setup();
        Cap_SeedDraft("bounds", "line\nbreak", "test");
        Check(Boot() == 0 && s_capture_active, "portrait capture notice/editor boots");
        CheckBounds(684, 1216, "portrait capture editor and notice widgets fit");
        Check(Tap("Save"), "portrait capture save");
        Check(s_count == 1 && g_cap_last_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "portrait capture saved");

        Cap_Setup();
        g_api.width = 800;
        g_api.height = 524;
        Cap_SeedDraft("bounds land", "line\nbreak", "test");
        Check(Boot() == 0 && s_capture_active, "landscape capture boots");
        CheckBounds(800, 524, "landscape capture editor and notice widgets fit");
        Check(Tap("Save"), "landscape capture save");
        Check(s_count == 1 && g_cap_last_finish_outcome == MOS_INTENT_OUTCOME_OK,
              "landscape capture saved");

        Cap_Setup();
        g_api.width = 800;
        g_api.height = 524;
        PutDeck(1);
        Cap_SeedDraft("front 0", "back 0", "test");
        Check(Boot() == 0 && s_capture_active, "landscape duplicate capture boots");
        Check(Tap("Save") && s_capture_mode == CAP_DUP, "landscape duplicate notice");
        CheckBounds(800, 524, "landscape duplicate notice fits");
        Check(Tap("Cancel") &&
                  g_cap_last_finish_outcome == MOS_INTENT_OUTCOME_CANCELLED,
              "landscape duplicate cancel");
    }

    printf("\n%s (%d failure%s)\n", g_failures == 0 ? "ALL PASS" : "FAILURES", g_failures,
           g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
