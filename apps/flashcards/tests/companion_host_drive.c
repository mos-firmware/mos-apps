/*
 * companion_host_drive.c — additional host coverage for the Flashcards visual
 * pass (not shipped). Reuses the frozen host_drive.c mock by including it with
 * its own main renamed, then adds checks for:
 *   - canvas card-stack plate, segmented progress rail and coalesced commits
 *   - preview/flow.script tap coordinates at simulator 684x1216 (drawable
 *     684x1172 + 44 status) and 800x524 (drawable 800x480 + 44 status)
 *   - 800x480 and direct 800x524 layout bounds across every screen
 *   - optional ABI 2.2 text_area_ex multiline back fallback
 *   - deck chips, write failure, short/truncated/full storage, relaunch
 *   - canvas-less host fallback
 *
 * Run: sh apps/flashcards/tests/run_companion.sh
 */
#define main host_drive_original_main
#include "host_drive.c"
#undef main

static int g_canvas_commits;
static int g_canvas_rects;
static bool g_fail_write;

static void C_CRect(void* h, void* c, mos_rect_t r, uint8_t l, int32_t t, bool f) {
    ++g_canvas_rects;
    M_CRect(h, c, r, l, t, f);
}

static void C_CCommit(void* h, void* c) {
    ++g_canvas_commits;
    M_CCommit(h, c);
}

static int32_t C_FWrite(void* h, void* fp, const void* b, uint32_t bytes) {
    if (g_fail_write) {
        return -1;
    }
    return M_FWrite(h, fp, b, bytes);
}

static void* C_TextAreaEx(void* h, void* p, mos_rect_t r, const char* t, uint32_t max_bytes,
                          uint32_t flags, mos_event_cb cb, void* c) {
    TW* w;
    (void)h;
    (void)p;
    (void)max_bytes;
    (void)flags;
    w = T_New("text_area", r, t, cb, c);
    if (g_area_n < 8) {
        g_area[g_area_n++] = w;
    }
    return w;
}

static void C_Reset(void) {
    ResetDevice();
    g_canvas_commits = 0;
    g_canvas_rects = 0;
    g_fail_write = false;
    g_api.width = 684;
    g_api.height = 1216;
    g_api.canvas_rect = C_CRect;
    g_api.canvas_commit = C_CCommit;
    g_api.file_write = C_FWrite;
    g_api.text_area_ex = NULL;
}

static void CheckScreenCenter(TW* w, int32_t x, int32_t screen_y, const char* what) {
    int32_t cx = -1;
    int32_t cy = -1;
    if (w != NULL) {
        cx = w->rect.x + w->rect.w / 2;
        cy = w->rect.y + w->rect.h / 2 + 44; /* simulator status bar offset */
    }
    if (w == NULL || cx != x || cy != screen_y) {
        printf("  screen center mismatch for \"%s\": got (%d,%d), want (%d,%d)\n", what,
               (int)cx, (int)cy, (int)x, (int)screen_y);
    }
    Check(w != NULL && cx == x && cy == screen_y, what);
}

static const char* AreaText(int index) {
    if (index < 0 || index >= g_area_n || g_area[index] == NULL) {
        return "";
    }
    return ((TW*)g_area[index])->text;
}

int main(void) {
    printf("flashcards companion host test: ABI %d\n", MOS_ABI_VERSION);

    /* ---------------------------------------------- portrait preview flow */
    {
        int commit_boot;
        int commit_after;
        printf("\n-- portrait simulator 684x1216 (drawable 684x1172 + 44 status): preview coords --\n");
        C_Reset();
        g_api.height = 1172;
        Check(Boot() == 0, "portrait boots empty");
        Check(s_canvas, "canvas capability detected");
        Check(FindWidget("canvas", NULL, true) != NULL, "home card-stack plate is visible");
        Check(g_canvas_commits > 0, "home plate committed on boot");
        Check(g_canvas_rects >= 12, "home plate draws card stack and segmented rail");
        CheckScreenCenter(FindWidget("button", "Add card", true), 179, 752,
                          "portrait preview: Add card screen (179,752)");
        CheckScreenCenter(FindWidget("button", "Import TSV", true), 503, 752,
                          "portrait preview: Import TSV screen (503,752)");
        Check(FindWidget("button", "Review", true) == NULL, "Review still hidden when empty");

        commit_boot = g_canvas_commits;
        RenderHome();
        Check(g_canvas_commits == commit_boot, "unchanged home render skips canvas commit");
        Check(VisibleLabel("No cards yet"), "empty state label preserved");

        Check(Tap("Add card"), "tap Add card");
        Check(s_screen == SC_EDIT, "editor opens");
        Check(!s_multiline_back, "single-line fallback without text_area_ex");
        Check(VisibleLabel("Use \\n for a line break"), "single-line hint shown");
        CheckScreenCenter((TW*)g_area[0], 342, 208,
                          "portrait preview: Front field screen (342,208)");
        CheckScreenCenter((TW*)g_area[1], 342, 512,
                          "portrait preview: Back field screen (342,512)");
        CheckScreenCenter((TW*)g_area[2], 342, 816,
                          "portrait preview: Deck field screen (342,816)");
        CheckScreenCenter(FindWidget("button", "default", true), 99, 886,
                          "portrait preview: default chip screen (99,886)");
        CheckScreenCenter(FindWidget("button", "Save", true), 151, 1154,
                          "portrait preview: Save screen (151,1154)");
        CheckScreenCenter(FindWidget("button", "Cancel", true), 386, 1154,
                          "portrait preview: Cancel screen (386,1154)");
        SetArea(0, "capital of France");
        SetArea(1, "Paris");
        SetArea(2, "geo");
        Check(Tap("Save"), "save first card");
        Check(s_count == 1 && fc_same(s_cards[0].deck, "geo"), "first card saved with geo deck");
        CheckScreenCenter(FindWidget("button", "Review", true), 342, 652,
                          "portrait preview: Review screen (342,652)");
        CheckScreenCenter(FindWidget("button", "Cards", true), 179, 861,
                          "portrait preview: Cards screen (179,861)");
        CheckScreenCenter(FindWidget("button", "Statistics", true), 342, 970,
                          "portrait preview: Statistics screen (342,970)");
        Check(VisibleLabel("0 due") && VisibleLabel("1 new"), "home counters split due/new");

        Check(Tap("Add card"), "open second editor");
        SetArea(0, "2 + 2");
        SetArea(1, "4");
        CheckScreenCenter(FindWidget("button", "geo", true), 260, 886,
                          "portrait preview: geo deck chip screen (260,886)");
        Check(Tap("geo"), "tap geo deck chip");
        Check(fc_same(AreaText(2), "geo"), "deck chip fills deck field");
        Check(Tap("Save"), "save second card");
        Check(s_count == 2 && fc_same(s_cards[1].deck, "geo"), "second card uses chip deck");

        Check(Tap("Review"), "start review");
        Check(s_screen == SC_REVIEW, "review screen active");
        Check(FindWidget("canvas", NULL, true) != NULL, "review card plate is visible");
        Check(VisibleLabel("FRONT"), "front state tag shown");
        Check(FindWidget("label", "Paris", true) == NULL, "back hidden before reveal");
        CheckScreenCenter(FindWidget("button", "Show answer", true), 342, 1150,
                          "portrait preview: Show answer screen (342,1150)");
        commit_boot = g_canvas_commits;
        Check(Tap("Show answer"), "reveal answer");
        Check(g_last_mode == MOS_REFRESH_PARTIAL, "reveal uses partial refresh");
        Check(VisibleLabel("ANSWER"), "answer state tag shown");
        Check(VisibleLabel("Paris"), "back visible after reveal");
        Check(g_canvas_commits > commit_boot, "reveal redraws card plate divider");
        commit_after = g_canvas_commits;
        RenderReview();
        Check(g_canvas_commits == commit_after, "unchanged review render skips canvas commit");
        CheckScreenCenter(FindWidget("button", "Good", true), 422, 1150,
                          "portrait preview: Good screen (422,1150)");
        Check(Tap("Good"), "grade first card Good");

        Check(Tap("Show answer"), "reveal second card");
        Check(Tap("Good"), "grade second card Good");
        Check(VisibleLabel("Done for today"), "session complete");
        Check(VisibleLabel("DONE"), "done state tag shown");
        CheckScreenCenter(FindWidget("button", "Back", true), 342, 1150,
                          "portrait preview: session Back screen (342,1150)");
        Check(Tap("Back"), "leave review");
        Check(s_screen == SC_HOME, "back on home");
        Check(VisibleLabel("0 due") && VisibleLabel("0 new"), "home counters after session");
        Check(Tap("Cards"), "open card list");
        Check(RowHas("capital of France") && RowHas("geo"), "list rows keep front/deck");
        CheckScreenCenter(FindWidget("button", "Back", true), 342, 1156,
                          "portrait preview: list Back screen (342,1156)");
        Check(Tap("Back"), "leave list");
        Check(Tap("Statistics"), "open statistics");
        CheckScreenCenter(FindWidget("button", "Back", true), 342, 1156,
                          "portrait preview: stats Back screen (342,1156)");
        Check(Tap("Back"), "leave statistics");
        CheckBounds(684, 1172, "portrait widgets fit drawable 684x1172");
    }

    /* -------------------------------- landscape simulator 800x524 flow */
    {
        printf("\n-- landscape simulator 800x524 (drawable 800x480 + 44 status): preview coords --\n");
        C_Reset();
        g_api.width = 800;
        g_api.height = 480;
        Check(Boot() == 0, "800x524 simulator boots empty");
        CheckBounds(800, 480, "empty home fits drawable 800x480");
        CheckScreenCenter(FindWidget("button", "Add card", true), 525, 208,
                          "landscape preview: Add card screen (525,208)");
        CheckScreenCenter(FindWidget("button", "Import TSV", true), 699, 208,
                          "landscape preview: Import TSV screen (699,208)");
        Check(Tap("Add card"), "open editor in 800x480");
        CheckBounds(800, 480, "editor fits drawable 800x480");
        CheckScreenCenter((TW*)g_area[0], 400, 155,
                          "landscape preview: Front screen (400,155)");
        CheckScreenCenter((TW*)g_area[1], 400, 253,
                          "landscape preview: Back screen (400,253)");
        CheckScreenCenter((TW*)g_area[2], 400, 351,
                          "landscape preview: Deck screen (400,351)");
        CheckScreenCenter(FindWidget("button", "default", true), 110, 399,
                          "landscape preview: default chip screen (110,399)");
        CheckScreenCenter(FindWidget("button", "Save", true), 170, 482,
                          "landscape preview: Save screen (170,482)");
        CheckScreenCenter(FindWidget("button", "Cancel", true), 443, 482,
                          "landscape preview: Cancel screen (443,482)");
        Check(FindWidget("button", "Delete", true) == NULL, "new-card editor hides Delete");
        SetArea(0, "capital of France");
        SetArea(1, "Paris");
        SetArea(2, "geo");
        Check(Tap("Save"), "save first card in 800x480");
        CheckScreenCenter(FindWidget("button", "Review", true), 612, 137,
                          "landscape preview: Review screen (612,137)");
        CheckScreenCenter(FindWidget("button", "Cards", true), 525, 294,
                          "landscape preview: Cards screen (525,294)");
        CheckScreenCenter(FindWidget("button", "Statistics", true), 612, 380,
                          "landscape preview: Statistics screen (612,380)");
        Check(Tap("Add card"), "open second editor in 800x480");
        SetArea(0, "2 + 2");
        SetArea(1, "4");
        CheckScreenCenter(FindWidget("button", "geo", true), 303, 399,
                          "landscape preview: geo chip screen (303,399)");
        Check(Tap("geo"), "tap geo chip in 800x480");
        Check(fc_same(AreaText(2), "geo"), "landscape chip fills deck");
        Check(Tap("Save"), "save second card in 800x480");
        CheckBounds(800, 480, "two-card home fits drawable 800x480");
        Check(Tap("Review"), "start review in 800x480");
        CheckBounds(800, 480, "review front fits drawable 800x480");
        CheckScreenCenter(FindWidget("button", "Show answer", true), 400, 481,
                          "landscape preview: Show answer screen (400,481)");
        Check(Tap("Show answer"), "reveal in 800x480");
        CheckBounds(800, 480, "review revealed fits drawable 800x480");
        CheckScreenCenter(FindWidget("button", "Good", true), 496, 481,
                          "landscape preview: Good screen (496,481)");
        Check(Tap("Good"), "grade Good in 800x480");
        Check(Tap("Show answer") && Tap("Good"), "finish session in 800x480");
        Check(VisibleLabel("Done for today"), "landscape session complete");
        CheckBounds(800, 480, "review complete fits drawable 800x480");
        CheckScreenCenter(FindWidget("button", "Back", true), 399, 481,
                          "landscape preview: session Back screen (399,481)");
        Check(Tap("Back"), "leave review in 800x480");
        Check(Tap("Cards"), "open list in 800x480");
        CheckBounds(800, 480, "card list fits drawable 800x480");
        CheckScreenCenter(FindWidget("button", "Back", true), 400, 483,
                          "landscape preview: list Back screen (400,483)");
        Check(Tap("Back"), "leave list in 800x480");
        Check(Tap("Statistics"), "open stats in 800x480");
        CheckBounds(800, 480, "statistics fits drawable 800x480");
        CheckScreenCenter(FindWidget("button", "Back", true), 400, 483,
                          "landscape preview: stats Back screen (400,483)");
        Check(Tap("Back"), "leave stats in 800x480");
    }

    /* --------------------------------------------- 800x524 host layout */
    {
        printf("\n-- direct 800x524 layout bounds --\n");
        C_Reset();
        g_api.width = 800;
        g_api.height = 524;
        PutDeck(2);
        Check(Boot() == 0, "800x524 boots");
        CheckBounds(800, 524, "800x524 home fits");
        Check(Tap("Review"), "800x524 review opens");
        CheckBounds(800, 524, "800x524 review fits");
        Check(Tap("Show answer"), "800x524 reveal");
        CheckBounds(800, 524, "800x524 revealed review fits");
        Check(Tap("Exit"), "800x524 exit review");
        Check(Tap("Add card"), "800x524 editor opens");
        CheckBounds(800, 524, "800x524 editor fits");
        Check(Tap("Cancel"), "800x524 cancel editor");
        Check(Tap("Statistics"), "800x524 stats opens");
        CheckBounds(800, 524, "800x524 stats fits");
        Check(Tap("Back"), "800x524 leave stats");
    }

    /* ------------------------------------------------- multiline ABI 2.2 */
    {
        printf("\n-- optional text_area_ex multiline back --\n");
        C_Reset();
        g_api.text_area_ex = C_TextAreaEx;
        Check(Boot() == 0 && Tap("Add card"), "editor with text_area_ex");
        Check(s_multiline_back, "multiline back used when text_area_ex exists");
        Check(VisibleLabel("Line breaks allowed"), "multiline hint shown");
        SetArea(0, "word");
        SetArea(1, "line one\nline two\\nliteral");
        SetArea(2, "deck/one");
        Check(Tap("Save"), "save multiline card");
        Check(s_count == 1, "multiline card stored");
        Check(fc_same(s_cards[0].back, "line one\nline two\\nliteral"),
              "multiline back keeps real newline and literal backslash-n");
        Check(Tap("Cards") && TapRow(0), "reopen multiline card");
        Check(fc_same(AreaText(1), "line one\nline two\\nliteral"),
              "multiline editor renders raw newlines");
        Check(Tap("Cancel") && Tap("Back"), "leave editor and list");
        g_api.text_area_ex = NULL;
    }

    /* --------------------------------------------- short/corrupt storage */
    {
        FcCard c;
        char line[FC_LINE_MAX];
        char all[FC_LINE_MAX * 2];
        size_t len;
        printf("\n-- short and corrupt deck lines --\n");
        C_Reset();
        memset(&c, 0, sizeof(c));
        snprintf(c.front, sizeof(c.front), "short line card");
        snprintf(c.back, sizeof(c.back), "ok");
        snprintf(c.deck, sizeof(c.deck), "d");
        fc_new_card(&c, (int32_t)(g_now / 86400));
        fc_format_card_line(&c, line, (int32_t)sizeof(line));
        len = strlen(line);
        if (len > 0 && line[len - 1] == '\n') {
            line[len - 1] = '\0';
        }
        T_PutFile("cards.jsonl", line);
        Check(Boot() == 0, "deck with no final newline boots");
        Check(s_count == 1 && s_corrupt == 0, "valid final line without newline loads");
        Check(FileText("cards.jsonl") != NULL && strchr(FileText("cards.jsonl"), '\n') == NULL,
              "load leaves short file untouched");
        fc_format_card_line(&c, line, (int32_t)sizeof(line));
        snprintf(all, sizeof(all), "%s{\"f\":\"cut", line);
        T_PutFile("cards.jsonl", all);
        Check(Boot() == 0, "deck with truncated tail boots");
        Check(s_count == 1 && s_corrupt == 1, "truncated line skipped and counted");
        Check(FileText("cards.jsonl") != NULL && strstr(FileText("cards.jsonl"), "cut") != NULL,
              "damaged deck not rewritten at load");
        Check(strstr(g_toast, "damaged") != NULL, "damage toast shown");
    }

    /* ----------------------------------------------------- write failure */
    {
        char before[2048];
        printf("\n-- write failure keeps saved deck --\n");
        C_Reset();
        PutDeck(1);
        Check(Boot() == 0, "write-failure deck boots");
        fc_copy(before, (int32_t)sizeof(before), FileText("cards.jsonl"));
        Check(Tap("Add card"), "open editor before write failure");
        SetArea(0, "will fail");
        SetArea(1, "x");
        SetArea(2, "d");
        g_fail_write = true;
        Check(Tap("Save"), "attempt save with failing writes");
        g_fail_write = false;
        Check(strstr(g_toast, "Could not save cards") != NULL, "write failure reports toast");
        Check(FileText("cards.jsonl") != NULL && strcmp(FileText("cards.jsonl"), before) == 0,
              "failed save preserves cards.jsonl");
        Check(T_Node("cards.jsonl.tmp") == NULL, "failed save removes temp file");
        Check(s_count == 2 && s_screen == SC_HOME, "failed save keeps existing behavior");
        Check(Boot() == 0 && s_count == 1, "relaunch after failed save loads previous deck");
    }

    /* ------------------------------------------------------- full deck */
    {
        printf("\n-- full deck --\n");
        C_Reset();
        PutDeck(FC_MAX_CARDS);
        Check(Boot() == 0, "400-card deck boots");
        Check(s_count == FC_MAX_CARDS, "400 cards loaded");
        Check(Tap("Add card"), "open editor at full deck");
        SetArea(0, "overflow");
        SetArea(1, "x");
        SetArea(2, "d");
        Check(Tap("Save"), "try saving 401st card");
        Check(s_count == FC_MAX_CARDS, "full deck refuses new card");
        Check(strstr(g_toast, "Deck is full") != NULL, "full deck toast shown");
        Check(s_screen == SC_EDIT, "full deck save stays in editor");
        Check(Tap("Cancel"), "cancel full editor");
    }

    /* --------------------------------------------------- relaunch keeps data */
    {
        printf("\n-- relaunch persistence --\n");
        C_Reset();
        PutDeck(2);
        Check(Boot() == 0, "persistence deck boots");
        Check(Tap("Review") && Tap("Show answer") && Tap("Good"), "grade one card");
        Check(s_cards[0].reps == 1 && s_cards[0].interval_days == 1, "grade applied in memory");
        Check(Tap("Exit"), "exit mid-session");
        Check(s_screen == SC_HOME, "exit returns home");
        Check(Boot() == 0, "relaunch boots");
        Check(s_screen == SC_HOME, "relaunch lands home");
        Check(s_count == 2, "relaunch keeps deck");
        Check(s_cards[0].reps == 1 && s_cards[0].interval_days == 1 &&
                  s_cards[0].due_day == s_today + 1,
              "schedule persists across relaunch");
        Check(s_new_done == 2, "daily new-card counter persists across relaunch");
        Check(!s_revealed && s_queue_len == 0, "review state resets on relaunch");
    }

    /* -------------------------------------------------- no-canvas fallback */
    {
        printf("\n-- canvas-less host fallback --\n");
        C_Reset();
        PutDeck(2);
        g_api.caps &= ~MOS_CAP_CANVAS;
        Check(Boot() == 0, "boots without canvas capability");
        Check(!s_canvas, "canvas marked unavailable");
        Check(FindWidget("canvas", NULL, true) == NULL, "no canvas widgets created");
        CheckBounds(684, 1216, "canvas-less home fits");
        Check(Tap("Review"), "review opens without canvas");
        CheckBounds(684, 1216, "canvas-less review fits");
        Check(Tap("Show answer"), "reveal works without canvas");
        CheckBounds(684, 1216, "canvas-less revealed card fits");
        Check(Tap("Exit") && s_screen == SC_HOME, "exit works without canvas");
        g_api.caps |= MOS_CAP_CANVAS;
    }

    /* -------------------------------------------------- storage unavailable */
    {
        printf("\n-- storage permission off --\n");
        C_Reset();
        g_api.caps &= ~MOS_CAP_STORAGE;
        Check(Boot() == 0, "boots with storage denied");
        Check(VisibleLabel("Storage unavailable"), "denied storage state explicit");
        g_api.caps |= MOS_CAP_STORAGE;
    }

    printf("\n%s (%d failure%s)\n", g_failures == 0 ? "ALL PASS" : "FAILURES", g_failures,
           g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
