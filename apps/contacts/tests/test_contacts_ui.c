/*
 * P2-21 Contacts UI callback companion suite.
 *
 * Includes ../app.c textually and drives the real callbacks through the shared
 * scripted mock host: alphabetic list, search, card with multiple numbers,
 * new/edit/cancel, multi-phone add/remove, transactional save (sibling temp
 * write + read-back + rename), duplicate/empty/oversize validation, injected
 * denied/IO/full failures that preserve the live file, missing/corrupt/readonly
 * import recovery, Dial/Message intents (OK/unavailable/busy/denied/stale/
 * timeout), permission and short-API paths, and both 684x1216 and 800x524
 * layouts. All IO is the scripted mock host; nothing touches a real file.
 */
#include "../../../mos/sdk/host/mock_host.h"

#include "../app.c"

static const char kZoeCard[] =
    "BEGIN:VCARD\r\n"
    "VERSION:3.0\r\n"
    "FN:Zoe Zero\r\n"
    "N:Zero;Zoe;;;\r\n"
    "END:VCARD\r\n";

static const char kAliceCard[] =
    "BEGIN:VCARD\r\n"
    "VERSION:3.0\r\n"
    "FN:alice adams\r\n"
    "N:Adams;Alice;;;\r\n"
    "TEL;TYPE=CELL:+15550100\r\n"
    "END:VCARD\r\n";

static const char kBobCard[] =
    "BEGIN:VCARD\r\n"
    "VERSION:3.0\r\n"
    "FN:Bob Brown\r\n"
    "N:Brown;Bob;;;\r\n"
    "TEL;TYPE=CELL:5550101\r\n"
    "TEL;TYPE=HOME:5550102\r\n"
    "END:VCARD\r\n";

static const char kBobLayoutCard[] =
    "BEGIN:VCARD\r\n"
    "VERSION:3.0\r\n"
    "FN:Bob Layout\r\n"
    "N:Bob Layout;;;;\r\n"
    "TEL;TYPE=CELL:5550199\r\n"
    "TEL;TYPE=HOME:5550102\r\n"
    "END:VCARD\r\n";

static const char kBobRecoveredCard[] =
    "BEGIN:VCARD\r\n"
    "VERSION:3.0\r\n"
    "FN:Bob Recovered\r\n"
    "N:Bob Recovered;;;;\r\n"
    "TEL;TYPE=CELL:5550101\r\n"
    "TEL;TYPE=HOME:5550102\r\n"
    "END:VCARD\r\n";

static const char kDanaCard[] =
    "BEGIN:VCARD\r\n"
    "VERSION:3.0\r\n"
    "FN:Dana Decimal\r\n"
    "N:Dana Decimal;;;;\r\n"
    "TEL;TYPE=CELL:+1 555 010.25\r\n"
    "TEL;TYPE=CELL:5550002\r\n"
    "END:VCARD\r\n";

static const char kFirstCard[] =
    "BEGIN:VCARD\r\n"
    "VERSION:3.0\r\n"
    "FN:First Contact\r\n"
    "N:First Contact;;;;\r\n"
    "TEL;TYPE=CELL:5550199\r\n"
    "END:VCARD\r\n";

static const char kEmileParam[] =
    "BEGIN:VCARD\r\n"
    "VERSION:3.0\r\n"
    "FN;LANGUAGE=fr:Emile\r\n"
    "N;LANGUAGE=fr:Dupont;Emile;;;\r\n"
    "END:VCARD\r\n";

static const char kEmileRepaired[] =
    "BEGIN:VCARD\r\n"
    "VERSION:3.0\r\n"
    "FN:Emile\r\n"
    "N:Emile;;;;\r\n"
    "END:VCARD\r\n";

static void BuildFixture(char* out, size_t cap) {
    snprintf(out, cap, "%s%s%s", kZoeCard, kAliceCard, kBobCard);
}

static void BuildTwoAfterDelete(char* out, size_t cap) {
    snprintf(out, cap, "%s%s", kZoeCard, kAliceCard);
}

/* ------------------------------------------------------- status/text helpers */

static const char* Status(void) {
    return g_notice;
}

static const char* WidgetText(void* widget) {
    return widget != NULL ? ((MockWidget*)widget)->text : "";
}

static bool StatusIs(const char* expected) {
    bool ok = strcmp(Status(), expected) == 0;
    if (!ok) printf("    expected status \"%s\", got \"%s\"\n", expected, Status());
    return ok;
}

static bool StatusHas(const char* part) {
    bool ok = strstr(Status(), part) != NULL;
    if (!ok) printf("    expected status to contain \"%s\", got \"%s\"\n", part, Status());
    return ok;
}

static void SearchFor(const char* query) {
    MockWidget* field = (MockWidget*)g_search_w;
    MockCheck(field != NULL, "search field present");
    if (field == NULL) return;
    MockSetText(field, query);
    field->cb(field, MOS_EVENT_CHANGED, NULL, field->context);
}

static void SetEditName(const char* text) {
    MockSetText((MockWidget*)g_edit_name_w, text);
}

static void SetEditPhone(int row, const char* text) {
    if (row < 0 || row >= VC_MAX_PHONES) return;
    MockSetText((MockWidget*)g_edit_phone_w[row], text);
}

static bool TapRemoveRow(int row) {
    void* ctx = (void*)(uintptr_t)(row + 1);
    for (int32_t i = g_mock_widget_count - 1; i >= 0; --i) {
        MockWidget* w = &g_mock_widgets[i];
        if (w->visible && strcmp(w->kind, "button") == 0 &&
            strcmp(w->text, "Remove") == 0 && w->context == ctx) {
            w->cb(w, MOS_EVENT_CLICK, NULL, w->context);
            return true;
        }
    }
    printf("    Remove button for row %d not found\n", row);
    return false;
}

/* ------------------------------------------------------------- file helpers */

static MockFsNode* LiveNode(void) {
    return MockFindNode(g_mock_fs, g_mock_fs_count, CONTACTS_FILE);
}

static const char* LiveText(void) {
    MockFsNode* node = LiveNode();
    return node != NULL ? node->data : "";
}

static bool FileIs(const char* expected) {
    MockFsNode* node = LiveNode();
    bool ok = node != NULL && strcmp(node->data, expected) == 0;
    if (!ok) {
        printf("    expected file \"%s\"\n    got file      \"%s\"\n", expected,
               node != NULL ? node->data : "(missing)");
    }
    return ok;
}

static bool TempExists(void) {
    return MockFindNode(g_mock_fs, g_mock_fs_count, CONTACTS_TMP) != NULL;
}

static void CheckVcardBytes(const char* text, const char* label) {
    size_t n = strlen(text);
    bool ok = n > 0 && strncmp(text, "BEGIN:VCARD\r\nVERSION:3.0\r\n", 26) == 0 &&
              strcmp(text + n - 11, "END:VCARD\r\n") == 0;
    if (n >= 3 && (unsigned char)text[0] == 0xef && (unsigned char)text[1] == 0xbb &&
        (unsigned char)text[2] == 0xbf) {
        ok = false;
    }
    for (size_t i = 0; i < n; ++i) {
        if (text[i] == '\n' && (i == 0 || text[i - 1] != '\r')) ok = false;
        if (text[i] == '\r' && (i + 1 >= n || text[i + 1] != '\n')) ok = false;
    }
    if (!vc_utf8_valid(text, n, true)) ok = false;
    MockCheck(ok, label);
}

static void SeedFixture(void) {
    MockFsAddDir("user/contacts");
    char fixture[2048];
    BuildFixture(fixture, sizeof(fixture));
    MockFsAddFile(CONTACTS_FILE, fixture);
}

/* ---------------------------------------------------------------- spy hooks */

static int32_t s_rename_calls;
static int32_t s_dir_create_calls;
static int32_t s_tmp_writes;
static int32_t s_live_writes;
static int32_t s_write_calls;
static char s_last_from[128];
static char s_last_to[128];
static mos_result_t s_submit_result;

static void ResetSpies(void) {
    s_rename_calls = 0;
    s_dir_create_calls = 0;
    s_tmp_writes = 0;
    s_live_writes = 0;
    s_write_calls = 0;
    s_last_from[0] = '\0';
    s_last_to[0] = '\0';
}

static mos_result_t SpyRename(void* host, const char* from, const char* to) {
    ++s_rename_calls;
    snprintf(s_last_from, sizeof(s_last_from), "%s", from != NULL ? from : "");
    snprintf(s_last_to, sizeof(s_last_to), "%s", to != NULL ? to : "");
    return MockFileRename(host, from, to);
}

static mos_result_t DenyRename(void* host, const char* from, const char* to) {
    (void)host;
    (void)from;
    (void)to;
    ++s_rename_calls;
    return MOS_ERR_DENIED;
}

static mos_result_t FailRenameIO(void* host, const char* from, const char* to) {
    (void)host;
    (void)from;
    (void)to;
    ++s_rename_calls;
    return MOS_ERR_IO;
}

static int32_t SpyDirCreate(void* host, const char* path) {
    ++s_dir_create_calls;
    return MockDirCreate(host, path);
}

static int32_t DenyDirCreate(void* host, const char* path) {
    (void)host;
    (void)path;
    ++s_dir_create_calls;
    return MOS_ERR_DENIED;
}

static int32_t SpyFileWrite(void* host, void* file, const void* buffer, uint32_t bytes) {
    ++s_write_calls;
    MockHandle* h = (MockHandle*)file;
    if (h != NULL && h->used) {
        const char* path = g_mock_fs[h->node].path;
        if (strcmp(path, CONTACTS_TMP) == 0) ++s_tmp_writes;
        if (strcmp(path, CONTACTS_FILE) == 0) ++s_live_writes;
    }
    return MockFileWrite(host, file, buffer, bytes);
}

/* Reports a short write, like a storage-full host that cannot finish the temp. */
static int32_t ShortWrite(void* host, void* file, const void* buffer, uint32_t bytes) {
    (void)host;
    (void)file;
    (void)buffer;
    ++s_write_calls;
    if (bytes == 0) return 0;
    return (int32_t)(bytes - 1);
}

static void* TempFailOpen(void* host, const char* path, uint32_t flags) {
    if (path != NULL && strcmp(path, CONTACTS_TMP) == 0) return NULL;
    return MockFileOpen(host, path, flags);
}

static int32_t DeniedDirList(void* host, const char* path, void* out, uint32_t max_bytes) {
    (void)host;
    (void)path;
    (void)out;
    (void)max_bytes;
    return MOS_ERR_DENIED;
}

static mos_result_t CustomSubmit(void* host, const mos_intent_t* intent, uint32_t intent_size,
                                 uint32_t* request_id_out) {
    (void)host;
    (void)intent;
    (void)intent_size;
    (void)request_id_out;
    return s_submit_result;
}

static mos_result_t TimeoutStatus(void* host, mos_intent_result_t* out, uint32_t out_size) {
    (void)host;
    (void)out;
    (void)out_size;
    return MOS_ERR_TIMEOUT;
}

static mos_result_t DeniedStatus(void* host, mos_intent_result_t* out, uint32_t out_size) {
    (void)host;
    (void)out;
    (void)out_size;
    return MOS_ERR_DENIED;
}

static void InstallSpies(void) {
    ResetSpies();
    g_mock_api.file_rename = SpyRename;
    g_mock_api.dir_create = SpyDirCreate;
    g_mock_api.file_write = SpyFileWrite;
}

/* ------------------------------------------- virtual large-book host hooks */

static char s_virt[VC_MAX_FILE + 64];
static size_t s_virt_len;
static size_t s_virt_pos;
static int s_virt_handle;

static void* VirtOpen(void* host, const char* path, uint32_t flags) {
    if (path != NULL && strcmp(path, CONTACTS_FILE) == 0 &&
        (flags & MOS_FILE_READ) != 0 && (flags & MOS_FILE_WRITE) == 0) {
        s_virt_pos = 0;
        return &s_virt_handle;
    }
    return MockFileOpen(host, path, flags);
}

static int32_t VirtRead(void* host, void* file, void* buffer, uint32_t bytes) {
    if (file == &s_virt_handle) {
        size_t left = s_virt_len > s_virt_pos ? s_virt_len - s_virt_pos : 0;
        size_t take = left < bytes ? left : bytes;
        memcpy(buffer, s_virt + s_virt_pos, take);
        s_virt_pos += take;
        return (int32_t)take;
    }
    return MockFileRead(host, file, buffer, bytes);
}

static void VirtClose(void* host, void* file) {
    if (file == &s_virt_handle) return;
    MockFileClose(host, file);
}

static void InstallVirtualFile(void) {
    s_virt_len = 0;
    s_virt_pos = 0;
    g_mock_api.file_open = VirtOpen;
    g_mock_api.file_read = VirtRead;
    g_mock_api.file_close = VirtClose;
}

static bool BuildBigBook(size_t* out_len) {
    char name[81];
    char tel[49];
    memset(name, 'N', sizeof(name) - 1);
    name[sizeof(name) - 1] = '\0';
    memset(tel, '1', sizeof(tel) - 1);
    tel[sizeof(tel) - 1] = '\0';
    size_t n = 0;
    for (int card = 0; card < 55; ++card) {
        int w = snprintf(s_virt + n, sizeof(s_virt) - n,
                         "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:%s\r\nN:%s;;;;\r\n", name,
                         name);
        if (w < 0 || (size_t)w >= sizeof(s_virt) - n) return false;
        n += (size_t)w;
        for (int p = 0; p < 6; ++p) {
            w = snprintf(s_virt + n, sizeof(s_virt) - n, "TEL;TYPE=CELL:%s\r\n", tel);
            if (w < 0 || (size_t)w >= sizeof(s_virt) - n) return false;
            n += (size_t)w;
        }
        w = snprintf(s_virt + n, sizeof(s_virt) - n, "END:VCARD\r\n");
        if (w < 0 || (size_t)w >= sizeof(s_virt) - n) return false;
        n += (size_t)w;
    }
    *out_len = n;
    return n <= VC_MAX_FILE;
}

/* ------------------------------------------------------------- list/search */

static void ListSearchAndCard(int32_t width, int32_t height) {
    printf("== list/search/card at %dx%d\n", width, height);
    MockInit(width, height, 0, "en-US");
    SeedFixture();
    InstallSpies();
    char* argv[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "list app starts");
    MockCheckBounds(width, height, "list widgets fit");
    MockCheck(g_book.card_count == 3 && !g_book.read_only && g_base_valid,
              "fixture loaded editable");
    MockCheck(StatusIs(""), "no startup notice");

    MockCheck(g_mock_row_count == 3, "three visible rows");
    MockCheck(strstr(g_mock_rows[0], "alice adams") != NULL &&
                  strstr(g_mock_rows[0], "+15550100") != NULL,
              "alphabetic row 0 is alice with number");
    MockCheck(strstr(g_mock_rows[1], "Bob Brown") != NULL &&
                  strstr(g_mock_rows[1], "5550101") != NULL,
              "row 1 is Bob");
    MockCheck(strstr(g_mock_rows[2], "Zoe Zero") != NULL &&
                  strstr(g_mock_rows[2], " - ") == NULL,
              "row 2 is number-less Zoe");
    MockCheck(strcmp(WidgetText(g_count_w), "3 contacts") == 0, "count label three");
    MockCheck(((MockWidget*)g_empty_w)->visible == false, "empty hint hidden");

    /* Search matches a second phone number, then a name, then no match. */
    SearchFor("0102");
    MockCheck(g_mock_row_count == 1 && strstr(g_mock_rows[0], "Bob Brown") != NULL,
              "search matches second phone");
    MockCheck(strcmp(WidgetText(g_count_w), "1 of 3 contacts") == 0, "search count label");
    SearchFor("ALICE");
    MockCheck(g_mock_row_count == 1 && strstr(g_mock_rows[0], "alice adams") != NULL,
              "search is case-insensitive");
    SearchFor("zzzz");
    MockCheck(g_mock_row_count == 0, "search no match empty list");
    MockCheck(strcmp(WidgetText(g_empty_w), "No matches.") == 0, "no-match hint shown");
    MockCheck(((MockWidget*)g_empty_w)->visible == true, "no-match hint visible");
    MockCheck(strcmp(WidgetText(g_count_w), "0 of 3 contacts") == 0, "no-match count");
    SearchFor("");
    MockCheck(g_mock_row_count == 3 && strcmp(WidgetText(g_count_w), "3 contacts") == 0,
              "clearing search restores list");
    MockCheck(StatusIs(""), "searching does not change status");

    /* Open a card from a filtered row and return with the query cleared. */
    SearchFor("alice");
    MockCheck(MockTapRow(0), "tap filtered row");
    MockCheck(g_view == VIEW_CARD && g_book.cards[g_card_index].fn[0] != '\0' &&
                  strcmp(g_book.cards[g_card_index].fn, "alice adams") == 0,
              "filtered row opens card");
    MockCheck(g_mock_row_count == 1 && strstr(g_mock_rows[0], "Mobile") != NULL &&
                  strstr(g_mock_rows[0], "+15550100") != NULL,
              "card lists its phone with label");
    MockCheck(g_selected_phone == 0, "first phone selected");
    MockTap("Back");
    MockCheck(g_view == VIEW_LIST && g_search_query[0] == '\0' && g_mock_row_count == 3,
              "Back reloads unfiltered list");
}

/* --------------------------------------------------- layout callback checks */

static void LayoutAt(int32_t width, int32_t height) {
    printf("== layout callbacks at %dx%d\n", width, height);
    MockInit(width, height, 0, "en-US");
    SeedFixture();
    InstallSpies();
    char* argv[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "layout app starts");
    MockCheckBounds(width, height, "list widgets fit");

    SearchFor("5550102");
    MockCheckBounds(width, height, "filtered list widgets fit");
    SearchFor("");
    MockCheckBounds(width, height, "restored list widgets fit");

    MockCheck(MockTapRow(1), "open Bob");
    MockCheck(g_view == VIEW_CARD && g_card_index == 2, "Bob card open");
    MockCheckBounds(width, height, "card widgets fit");
    MockCheck(g_mock_row_count == 2 && strstr(g_mock_rows[0], "Mobile") != NULL &&
                  strstr(g_mock_rows[1], "Home") != NULL,
              "card shows two labelled numbers");
    MockCheck(MockTapRow(1), "select second phone");
    MockCheck(g_selected_phone == 1 && strstr(g_mock_rows[1], "> Home") != NULL,
              "phone row selection drives card list");
    MockTap("Edit");
    MockCheck(g_view == VIEW_EDIT && g_edit_index == 2 && g_edit_row_count == 2,
              "edit form prefilled");
    MockCheckBounds(width, height, "edit widgets fit");
    MockCheck(strcmp(WidgetText(g_edit_name_w), "Bob Brown") == 0 &&
                  strcmp(WidgetText(g_edit_phone_w[1]), "5550102") == 0,
              "edit fields hold card data");
    SetEditName("Bob Layout");
    SetEditPhone(0, "5550199");
    MockTap("Save");
    char expected[2048];
    snprintf(expected, sizeof(expected), "%s%s%s", kZoeCard, kAliceCard, kBobLayoutCard);
    MockCheck(g_view == VIEW_CARD && StatusIs("Saved.") && g_book.card_count == 3,
              "save returns to card");
    MockCheckBounds(width, height, "saved card widgets fit");
    MockCheck(FileIs(expected), "saved edit wrote the exact vCard bytes");
    MockCheck(s_rename_calls == 1 && strcmp(s_last_from, CONTACTS_TMP) == 0 &&
                  strcmp(s_last_to, CONTACTS_FILE) == 0,
              "save used sibling temp rename");
    CheckVcardBytes(LiveText(), "save bytes are UTF-8 vCard 3.0 CRLF");

    /* Delete confirmation: Cancel writes nothing, then Delete executes. */
    MockTap("Delete");
    MockCheck(g_view == VIEW_CONFIRM && g_delete_index == 2, "delete confirmation opens");
    MockCheckBounds(width, height, "confirm widgets fit");
    MockTap("Cancel");
    MockCheck(g_view == VIEW_CARD && g_book.card_count == 3 && s_rename_calls == 1 &&
                  FileIs(expected),
              "delete cancel keeps file and card");
    MockCheckBounds(width, height, "card after delete cancel fits");
    MockTap("Delete");
    MockCheck(g_view == VIEW_CONFIRM, "second delete confirmation opens");
    MockTap("Delete");
    char after[2048];
    BuildTwoAfterDelete(after, sizeof(after));
    MockCheck(g_view == VIEW_LIST && StatusIs("Contact deleted.") && g_book.card_count == 2,
              "delete returns to list");
    MockCheckBounds(width, height, "list after delete fits");
    MockCheck(FileIs(after), "delete wrote the remaining cards");
    MockCheck(s_rename_calls == 2 && !TempExists(), "delete used temp rename and cleaned it");
    CheckVcardBytes(LiveText(), "delete bytes are UTF-8 vCard 3.0 CRLF");

    MockTap("Exit");
    MockCheck(g_mock_exit_code == 0, "Exit closes the app");
}

static void SixRowEditAt(int32_t width, int32_t height) {
    printf("== six-row edit layout at %dx%d\n", width, height);
    MockInit(width, height, 0, "en-US");
    SeedFixture();
    InstallSpies();
    char* argv[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "six-row app starts");
    MockTap("New");
    MockCheck(g_view == VIEW_EDIT && g_edit_row_count == 1, "new form one row");
    MockCheckBounds(width, height, "one-row edit widgets fit");
    SetEditName("Layout Person");
    for (int i = 1; i < VC_MAX_PHONES; ++i) {
        MockTap("Add number");
        SetEditPhone(i, "5550000");
    }
    MockCheck(g_edit_row_count == 6, "six phone rows added");
    MockCheckBounds(width, height, "six-row edit widgets fit");
    MockTap("Add number");
    MockCheck(StatusIs("Maximum 6 phone numbers.") && g_edit_row_count == 6,
              "seventh number refused");
    MockCheckBounds(width, height, "six-row edit stays in bounds");
    MockTap("Cancel");
    MockCheck(g_view == VIEW_LIST && g_book.card_count == 3 && !TempExists(),
              "six-row new cancel returns to list");
    MockCheck(s_rename_calls == 0 && s_write_calls == 0, "no IO before save");
}

/* ------------------------------------------- new/edit/cancel/validation */

static void NewValidationAndLimits(void) {
    printf("== new contact validation and limits\n");
    MockInit(684, 1216, 0, "en-US");
    SeedFixture();
    InstallSpies();
    char* argv[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "validation app starts");
    char fixture[2048];
    BuildFixture(fixture, sizeof(fixture));

    MockTap("New");
    MockCheck(g_view == VIEW_EDIT && g_edit_index < 0 && g_edit_row_count == 1,
              "new form opens with one blank row");
    MockCheck(strcmp(WidgetText(g_edit_name_w), "") == 0 &&
                  strcmp(WidgetText(g_edit_phone_w[0]), "") == 0,
              "new fields start empty");

    SetEditPhone(0, "5550000");
    MockTap("Save");
    MockCheck(StatusIs("Name is required.") && g_view == VIEW_EDIT, "empty name refused");
    SetEditName("   ");
    MockTap("Save");
    MockCheck(StatusIs("Name is required."), "whitespace name refused");

    char longname[100];
    memset(longname, 'A', 81);
    longname[81] = '\0';
    SetEditName(longname);
    MockTap("Save");
    MockCheck(StatusIs("Name is too long (max 80 bytes)."), "oversize name refused");

    SetEditName("Big Number");
    char longnum[60];
    memset(longnum, '1', 49);
    longnum[49] = '\0';
    SetEditPhone(0, longnum);
    MockTap("Save");
    MockCheck(StatusIs("Number is too long (max 48 bytes)."), "oversize number refused");
    MockCheck(FileIs(fixture) && s_rename_calls == 0 && s_write_calls == 0,
              "invalid input performed no IO");

    /* Duplicate numbers within one contact are refused before any write. */
    SetEditName("Dup");
    SetEditPhone(0, "5550101");
    MockTap("Add number");
    MockCheck(g_edit_row_count == 2, "second row added");
    SetEditPhone(1, "5550101");
    MockTap("Save");
    MockCheck(StatusIs("Duplicate phone number.") && g_view == VIEW_EDIT &&
                  g_book.card_count == 3,
              "duplicate phone refused");
    MockCheck(FileIs(fixture) && s_rename_calls == 0, "duplicate performed no IO");

    /* Removing the first duplicate leaves the second; then fill to six rows. */
    MockCheck(TapRemoveRow(0), "remove row 0");
    MockCheck(g_edit_row_count == 1 && strcmp(WidgetText(g_edit_phone_w[0]), "5550101") == 0,
              "remove shifts the remaining row");
    for (int i = 1; i < VC_MAX_PHONES; ++i) {
        MockTap("Add number");
        SetEditPhone(i, "5550101");
    }
    MockCheck(g_edit_row_count == 6, "six rows reached");
    MockTap("Add number");
    MockCheck(StatusIs("Maximum 6 phone numbers.") && g_edit_row_count == 6,
              "seventh number refused");
    MockTap("Cancel");
    MockCheck(g_view == VIEW_LIST && g_search_query[0] == '\0' && g_book.card_count == 3,
              "new cancel returns to list");
    MockCheck(FileIs(fixture) && s_rename_calls == 0 && s_tmp_writes == 0,
              "new cancel left the live file untouched");
}

/* ------------------------------------- multi-phone save, reload, decimal */

static void SaveRelaunchAndDecimal(void) {
    printf("== multi-phone add/remove, save, relaunch, decimal input\n");
    MockInit(684, 1216, 0, "en-US");
    SeedFixture();
    InstallSpies();
    char* argv[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "save app starts");

    MockTap("New");
    SetEditName("Dana Decimal");
    SetEditPhone(0, "+1 555 010.25");
    MockTap("Add number");
    SetEditPhone(1, "5550001");
    MockTap("Add number");
    SetEditPhone(2, "5550002");
    MockCheck(g_edit_row_count == 3, "three number rows");
    MockCheck(TapRemoveRow(1), "remove middle row");
    MockCheck(g_edit_row_count == 2 &&
                  strcmp(WidgetText(g_edit_phone_w[0]), "+1 555 010.25") == 0 &&
                  strcmp(WidgetText(g_edit_phone_w[1]), "5550002") == 0,
              "middle removal keeps surrounding order");
    MockTap("Save");

    char expected[2048];
    snprintf(expected, sizeof(expected), "%s%s%s%s", kZoeCard, kAliceCard, kBobCard, kDanaCard);
    MockCheck(g_view == VIEW_CARD && StatusIs("Saved.") && g_book.card_count == 4 &&
                  g_card_index == 3 && g_selected_phone == 0,
              "new save opens the appended card");
    MockCheck(FileIs(expected), "new contact saved exact vCard bytes");
    MockCheck(s_rename_calls == 1 && s_tmp_writes > 0 && s_live_writes == 0 &&
                  !TempExists(),
              "save wrote temp, never the live file, then renamed");
    MockCheck(strcmp(s_last_from, CONTACTS_TMP) == 0 &&
                  strcmp(s_last_to, CONTACTS_FILE) == 0,
              "temp rename targets the public path");
    CheckVcardBytes(LiveText(), "saved bytes are plain UTF-8 vCard 3.0 CRLF");

    char saved[2048];
    snprintf(saved, sizeof(saved), "%s", LiveText());
    MockCheck(strstr(saved, "TEL;TYPE=CELL:+1 555 010.25\r\n") != NULL,
              "decimal number preserved exactly");
    MockCheck(strstr(saved, "TEL;TYPE=CELL:5550001\r\n") == NULL,
              "removed number absent from file");

    /* Relaunch from the persisted bytes in a fresh mock host. */
    MockInit(684, 1216, 0, "en-US");
    MockFsAddDir("user/contacts");
    MockFsAddFile(CONTACTS_FILE, saved);
    InstallSpies();
    argv[0] = MockArgv0();
    MockCheck(mos_app_main(1, argv) == 0, "relaunch app starts");
    MockCheck(g_book.card_count == 4 && g_mock_row_count == 4 &&
                  strstr(g_mock_rows[0], "alice adams") != NULL &&
                  strstr(g_mock_rows[1], "Bob Brown") != NULL &&
                  strstr(g_mock_rows[2], "Dana Decimal") != NULL &&
                  strstr(g_mock_rows[3], "Zoe Zero") != NULL,
              "relaunch lists the saved book alphabetically");

    MockCheck(MockTapRow(2), "open saved Dana card");
    MockCheck(g_view == VIEW_CARD && g_book.cards[g_card_index].phone_count == 2 &&
                  strcmp(g_book.cards[g_card_index].phones[0].value, "+1 555 010.25") == 0,
              "relaunch card keeps both numbers");
    MockTap("Dial");
    const mos_intent_t* payload = MockIntentLastPayload();
    MockCheck(payload->action == MOS_INTENT_DIAL &&
                  strcmp(payload->number, "+1 555 010.25") == 0,
              "dial payload preserves decimal number text");
    MockCheck(FileIs(saved) && s_rename_calls == 0, "relaunch dial does not write");
}

/* ------------------------------------------------------- edit cancel paths */

static void EditCancelNoIO(void) {
    printf("== edit cancel leaves card and file untouched\n");
    MockInit(684, 1216, 0, "en-US");
    SeedFixture();
    InstallSpies();
    char* argv[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "edit-cancel app starts");
    char fixture[2048];
    BuildFixture(fixture, sizeof(fixture));
    MockTapRow(1);
    MockCheck(g_view == VIEW_CARD && g_book.cards[g_card_index].fn[0] != '\0',
              "Bob card open");
    MockTap("Edit");
    SetEditName("Discarded");
    SetEditPhone(0, "5550000");
    MockTap("Cancel");
    MockCheck(g_view == VIEW_CARD && StatusIs("") && g_book.card_count == 3, "cancel back to card");
    MockCheck(FileIs(fixture) && s_rename_calls == 0 && s_write_calls == 0,
              "edit cancel makes zero IO");
    MockTap("Back");
    MockCheck(g_view == VIEW_LIST && g_mock_row_count == 3 &&
                  strstr(g_mock_rows[1], "Bob Brown") != NULL,
              "discarded edit never reached the model");
}

/* ---------------------------------------------------------- intent flows */

static void IntentOutcomes(void) {
    printf("== Dial/Message intents and outcomes\n");
    MockInit(684, 1216, 0, "en-US");
    SeedFixture();
    InstallSpies();
    char* argv[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "intent app starts");
    char fixture[2048];
    BuildFixture(fixture, sizeof(fixture));

    /* No-number contact refuses without submitting anything. */
    MockCheck(MockTapRow(2), "open Zoe");
    MockCheck(g_view == VIEW_CARD && g_book.cards[g_card_index].phone_count == 0,
              "no-number card open");
    uint32_t before = g_mock_intent_next_id;
    MockTap("Dial");
    MockCheck(StatusIs("This contact has no phone number.") &&
                  g_mock_intent_next_id == before && !g_intent_pending,
              "no-number Dial refused");
    MockTap("Back");
    MockCheck(g_view == VIEW_LIST, "back from no-number card");
    MockCheck(MockTapRow(1), "open Bob");
    MockCheck(g_view == VIEW_CARD && g_book.cards[g_card_index].phone_count == 2,
              "Bob card open");

    /* First phone dial: pending, then still-waiting, then denied outcome. */
    MockTap("Dial");
    const mos_intent_t* payload = MockIntentLastPayload();
    MockCheck(payload->action == MOS_INTENT_DIAL &&
                  strcmp(payload->number, "5550101") == 0 &&
                  payload->struct_size == sizeof(mos_intent_t) &&
                  payload->version == MOS_INTENT_VERSION && payload->flags == 0 &&
                  payload->chapter_index == -1 && payload->page == -1 &&
                  payload->reserved0 == 0,
              "dial payload is DIAL with stored number and clean optional fields");
    MockCheck(g_intent_pending && !g_intent_sms && g_intent_id == g_mock_intent_id &&
                  StatusHas("Opening Phone") && StatusHas("Tap again"),
              "dial queues a pending request");
    MockTap("Dial");
    MockCheck(StatusIs("Request is still waiting for Phone.") && g_intent_pending,
              "pending request reports still waiting");
    MockIntentComplete(MOS_INTENT_OUTCOME_DENIED);
    MockTap("Dial");
    MockCheck(StatusIs("Permission denied by the host.") && !g_intent_pending,
              "denied outcome is reported");

    /* Message submit and OK outcome. */
    MockTap("Message");
    payload = MockIntentLastPayload();
    MockCheck(payload->action == MOS_INTENT_OPEN_SMS_THREAD &&
                  strcmp(payload->number, "5550101") == 0 && g_intent_sms,
              "message payload uses OPEN_SMS_THREAD");
    MockCheck(StatusHas("Opening Messages"), "message pending notice");
    MockIntentComplete(MOS_INTENT_OUTCOME_OK);
    MockTap("Message");
    MockCheck(StatusIs("Messages accepted the request.") && !g_intent_pending,
              "message OK outcome");

    /* Select the second number, then unavailable/busy/invalid/failed/cancel. */
    MockCheck(MockTapRow(1), "select second phone");
    MockCheck(g_selected_phone == 1 && strstr(g_mock_rows[1], "> Home") != NULL,
              "second phone selected");
    MockTap("Dial");
    payload = MockIntentLastPayload();
    MockCheck(strcmp(payload->number, "5550102") == 0, "dial uses selected number");
    MockIntentComplete(MOS_INTENT_OUTCOME_UNAVAILABLE);
    MockTap("Dial");
    MockCheck(StatusIs("Phone app is not installed on this device.") && !g_intent_pending,
              "unavailable handler fallback");

    MockTap("Message");
    MockIntentComplete(MOS_INTENT_OUTCOME_BUSY);
    MockTap("Message");
    MockCheck(StatusIs("Messages app is busy.") && !g_intent_pending, "busy outcome");

    MockTap("Dial");
    MockIntentComplete(MOS_INTENT_OUTCOME_INVALID);
    MockTap("Dial");
    MockCheck(StatusIs("Phone rejected the stored TEL text; it was kept unchanged."),
              "invalid outcome keeps TEL text");

    MockTap("Dial");
    MockIntentComplete(MOS_INTENT_OUTCOME_FAILED);
    MockTap("Dial");
    MockCheck(StatusIs("Phone app failed to open."), "failed outcome");

    MockTap("Message");
    MockIntentComplete(MOS_INTENT_OUTCOME_CANCELLED);
    MockTap("Message");
    MockCheck(StatusIs("Request cancelled in Messages."), "cancelled outcome");

    MockTap("Dial");
    MockIntentComplete(MOS_INTENT_OUTCOME_UNSUPPORTED);
    MockTap("Dial");
    MockCheck(StatusIs("Phone app is not supported on this device."),
              "unsupported outcome");

    /* Stale completion: a different request id must not report success. */
    MockTap("Dial");
    uint32_t req = g_mock_intent_id;
    MockCheck(g_intent_pending && req != 0, "new request pending");
    MockIntentComplete(MOS_INTENT_OUTCOME_OK);
    g_mock_intent_last_id = req + 77;
    MockTap("Dial");
    MockCheck(StatusIs("The app did not confirm this request.") && !g_intent_pending,
              "stale completion id ignored");
    MockCheck(FileIs(fixture) && s_rename_calls == 0 && s_write_calls == 0,
              "intent handling never writes contacts");
}

static void IntentSubmitAndShortApi(void) {
    printf("== submit failures, status timeout and missing intents\n");
    MockInit(684, 1216, 0, "en-US");
    SeedFixture();
    InstallSpies();
    char* argv[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "submit-failure app starts");
    MockCheck(MockTapRow(1), "open Bob");
    char fixture[2048];
    BuildFixture(fixture, sizeof(fixture));

    s_submit_result = MOS_ERR_BUSY;
    g_mock_api.intent_submit = CustomSubmit;
    MockTap("Dial");
    MockCheck(StatusIs("Another Phone/Messages request is already in progress."),
              "busy submit is explicit");
    s_submit_result = MOS_ERR_DENIED;
    MockTap("Dial");
    MockCheck(StatusIs("Permission denied for Phone request."), "denied submit is explicit");
    s_submit_result = MOS_ERR_UNSUPPORTED;
    MockTap("Dial");
    MockCheck(StatusIs("Phone app is not installed on this device. Number: 5550101"),
              "unsupported submit falls back with number");
    s_submit_result = MOS_ERR_INVALID;
    MockTap("Message");
    MockCheck(StatusIs("Messages rejected the stored TEL text; it was kept unchanged."),
              "invalid submit keeps TEL text");
    s_submit_result = MOS_ERR_TIMEOUT;
    MockTap("Dial");
    MockCheck(StatusIs("Could not open Phone app.") && !g_intent_pending,
              "timeout submit is honest");
    MockCheck(FileIs(fixture), "failed submits do not write");

    /* Restore the mock submit and test status errors after a queued request. */
    g_mock_api.intent_submit = MockIntentSubmit;
    g_mock_api.intent_status = TimeoutStatus;
    MockTap("Dial");
    MockCheck(g_intent_pending, "queued request before timeout status");
    MockTap("Dial");
    MockCheck(StatusIs("Phone app is not installed on this device. Number: 5550101") &&
                  !g_intent_pending,
              "status timeout falls back with number");
    MockCheck(MockIntentComplete(MOS_INTENT_OUTCOME_FAILED),
              "host-side request settles after app timeout");
    g_mock_api.intent_status = DeniedStatus;
    MockTap("Dial");
    MockCheck(g_intent_pending, "queued request before denied status");
    MockTap("Dial");
    MockCheck(StatusIs("Permission denied by the host.") && !g_intent_pending,
              "status denied is explicit");
    g_mock_api.intent_status = MockIntentStatus;

    /* Missing INTENTS capability: no cellular/handler units still behave. */
    MockInit(684, 1216, MOS_CAP_UI | MOS_CAP_FONTS | MOS_CAP_STORAGE, "en-US");
    SeedFixture();
    argv[0] = MockArgv0();
    MockCheck(mos_app_main(1, argv) == 0, "no-intents app starts");
    MockCheck(MockTapRow(1), "open Bob without intents");
    uint32_t before = g_mock_intent_next_id;
    MockTap("Dial");
    MockCheck(StatusIs("Phone app is not installed on this device. Number: 5550101") &&
                  g_mock_intent_next_id == before,
              "missing INTENTS cap falls back without submitting");

    /* Missing hook but capability present. */
    MockInit(684, 1216, 0, "en-US");
    SeedFixture();
    g_mock_api.intent_submit = NULL;
    argv[0] = MockArgv0();
    MockCheck(mos_app_main(1, argv) == 0, "missing-hook app starts");
    MockCheck(MockTapRow(1), "open Bob with missing hook");
    MockTap("Message");
    MockCheck(StatusIs("Messages app is not installed on this device. Number: 5550101"),
              "missing submit hook falls back");

    /* Short API table: intent fields absent even with the caps bit. */
    MockInit(684, 1216, 0, "en-US");
    SeedFixture();
    g_mock_api.struct_size = (uint32_t)offsetof(struct mos_api, intent_submit);
    argv[0] = MockArgv0();
    MockCheck(mos_app_main(1, argv) == 0, "short-intent-API app starts");
    MockCheck(MockTapRow(1), "open Bob with short intent API");
    MockTap("Dial");
    MockCheck(StatusIs("Phone app is not installed on this device. Number: 5550101") &&
                  g_mock_intent_next_id == 0,
              "short API hides intent fields and falls back");
}

/* --------------------------------------------- storage/permission failures */

static void SaveFailureFlows(void) {
    printf("== denied/IO/full save failures preserve the live file\n");
    MockInit(684, 1216, 0, "en-US");
    SeedFixture();
    InstallSpies();
    char* argv[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "failure app starts");
    char fixture[2048];
    BuildFixture(fixture, sizeof(fixture));
    MockCheck(MockTapRow(1), "open Bob");
    MockTap("Edit");
    MockCheck(g_view == VIEW_EDIT && g_edit_row_count == 2, "edit open");

    g_mock_api.dir_create = DenyDirCreate;
    SetEditName("Bob Denied");
    MockTap("Save");
    MockCheck(StatusIs("Permission denied: cannot create contacts folder.") &&
                  g_view == VIEW_EDIT && FileIs(fixture),
              "dir_create denied keeps edit and file");
    g_mock_api.dir_create = SpyDirCreate;

    g_mock_api.file_rename = DenyRename;
    SetEditName("Bob DenyRename");
    MockTap("Save");
    MockCheck(StatusIs("Permission denied saving address book.") &&
                  g_view == VIEW_EDIT && FileIs(fixture) && !TempExists(),
              "rename denied keeps file and cleans temp");
    g_mock_api.file_rename = FailRenameIO;
    SetEditName("Bob RenameIO");
    MockTap("Save");
    MockCheck(StatusIs("Could not replace address book; previous file was kept.") &&
                  g_view == VIEW_EDIT && FileIs(fixture) && !TempExists(),
              "rename IO keeps file and cleans temp");
    g_mock_api.file_rename = SpyRename;

    g_mock_api.file_write = ShortWrite;
    SetEditName("Bob ShortWrite");
    MockTap("Save");
    MockCheck(StatusIs("Write failed; previous address book was kept.") &&
                  g_view == VIEW_EDIT && FileIs(fixture) && !TempExists(),
              "short/full write keeps file and cleans temp");
    g_mock_api.file_write = SpyFileWrite;

    g_mock_api.file_open = TempFailOpen;
    SetEditName("Bob NoTemp");
    MockTap("Save");
    MockCheck(StatusIs("Could not create temporary file; not saved.") &&
                  g_view == VIEW_EDIT && FileIs(fixture) && !TempExists(),
              "temp open failure keeps file");
    g_mock_api.file_open = MockFileOpen;

    g_mock_api.file_rename = NULL;
    SetEditName("Bob NoRename");
    MockTap("Save");
    MockCheck(StatusIs("Storage unavailable for saving.") && g_view == VIEW_EDIT &&
                  FileIs(fixture) && !TempExists(),
              "missing rename hook keeps file");
    g_mock_api.file_rename = SpyRename;

    ResetSpies();
    SetEditName("Bob Recovered");
    MockTap("Save");
    char expected[2048];
    snprintf(expected, sizeof(expected), "%s%s%s", kZoeCard, kAliceCard, kBobRecoveredCard);
    MockCheck(g_view == VIEW_CARD && StatusIs("Saved.") && FileIs(expected),
              "save succeeds after failure injection");
    MockCheck(s_rename_calls == 1 && strcmp(s_last_from, CONTACTS_TMP) == 0 &&
                  strcmp(s_last_to, CONTACTS_FILE) == 0 && s_tmp_writes > 0 &&
                  s_live_writes == 0 && !TempExists(),
              "recovered save used temp write and rename");
}

static int list_fault;
static int32_t FaultList(void* host, const char* path, void* out, uint32_t cap);
static void ReadPermissionAndStorageAvailability(void) {
    printf("== missing/corrupt/readonly import recovery\n");
    /* Native missing directory: create it, then require a complete listing. */
    MockInit(684, 1216, 0, "en-US");
    list_fault = 3;
    g_mock_api.dir_list = FaultList;
    InstallSpies();
    char* argv[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "missing-file app starts");
    MockCheck(g_book.card_count == 0 && !g_book.read_only && g_base_valid &&
                  !g_base_existed,
              "missing file is an empty editable book");
    MockCheck(g_mock_row_count == 0 &&
                  strcmp(WidgetText(g_count_w), "0 contacts") == 0 &&
                  strcmp(WidgetText(g_empty_w),
                         "No contacts yet. Tap New to add one.") == 0,
              "missing file shows empty hint");
    MockTap("New");
    SetEditName("First Contact");
    SetEditPhone(0, "5550199");
    MockTap("Save");
    MockCheck(FileIs(kFirstCard) && g_view == VIEW_CARD && StatusIs("Saved."),
              "first save creates the public file");
    MockCheck(s_dir_create_calls >= 1 && s_rename_calls == 1 && !TempExists(),
              "first save creates folder via public dir_create");

    /* Corrupt file: read-only with warning, no overwrite, repair + Refresh. */
    MockInit(684, 1216, 0, "en-US");
    MockFsAddDir("user/contacts");
    static const char kCorrupt[] =
        "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:Broken\r\n";
    MockFsAddFile(CONTACTS_FILE, kCorrupt);
    InstallSpies();
    argv[0] = MockArgv0();
    MockCheck(mos_app_main(1, argv) == 0, "corrupt app starts");
    MockCheck(g_book.read_only && g_book.card_count == 0 &&
                  StatusIs("Address book is malformed or unsupported (read-only)."),
              "corrupt file opens read-only with warning");
    MockTap("New");
    MockCheck(g_view == VIEW_LIST && StatusHas("read-only") && s_rename_calls == 0 &&
                  s_write_calls == 0,
              "corrupt book refuses New without IO");
    MockCheck(FileIs(kCorrupt), "corrupt bytes retained");
    MockFsAddFile(CONTACTS_FILE, kEmileRepaired);
    MockTap("Refresh");
    MockCheck(!g_book.read_only && g_book.card_count == 1 &&
                  StatusIs("Address book refreshed.") && g_mock_row_count == 1,
              "corrupt import recovers after external repair and Refresh");

    /* Read-only parameter import: visible card, edit/delete refused, repair. */
    MockInit(684, 1216, 0, "en-US");
    MockFsAddDir("user/contacts");
    MockFsAddFile(CONTACTS_FILE, kEmileParam);
    InstallSpies();
    argv[0] = MockArgv0();
    MockCheck(mos_app_main(1, argv) == 0, "readonly-import app starts");
    MockCheck(g_book.read_only && g_book.card_count == 1 &&
                  StatusIs("Some property parameters cannot be preserved (read-only)."),
              "parameter import is listed read-only with warning");
    MockCheck(strcmp(WidgetText(g_count_w), "1 contact - read-only") == 0,
              "count shows read-only");
    MockCheck(MockTapRow(0), "open read-only card");
    MockTap("Edit");
    MockCheck(g_view == VIEW_CARD && StatusHas("read-only") && s_rename_calls == 0,
              "read-only import refuses edit");
    MockTap("Delete");
    MockCheck(g_view == VIEW_CARD && StatusHas("read-only") && s_write_calls == 0,
              "read-only import refuses delete");
    MockTap("Back");
    MockTap("New");
    MockCheck(g_view == VIEW_LIST && StatusHas("read-only") && s_write_calls == 0,
              "read-only import refuses new");
    MockCheck(FileIs(kEmileParam), "read-only import bytes retained");
    MockFsAddFile(CONTACTS_FILE, kEmileRepaired);
    MockTap("Refresh");
    MockCheck(!g_book.read_only && g_book.card_count == 1,
              "read-only import recovers after external repair and Refresh");
    MockCheck(MockTapRow(0), "open repaired card");
    MockTap("Edit");
    MockCheck(g_view == VIEW_EDIT && g_edit_row_count == 0, "repaired card is editable");

    /* Denied read: explicit read-only, then recovery after permission returns. */
    MockInit(684, 1216, 0, "en-US");
    g_mock_api.dir_list = DeniedDirList;
    InstallSpies();
    argv[0] = MockArgv0();
    MockCheck(mos_app_main(1, argv) == 0, "denied-read app starts");
    MockCheck(g_book.read_only && !g_base_valid &&
                  StatusIs("Permission denied: contacts is read-only."),
              "denied read is explicit read-only");
    MockTap("New");
    MockCheck(g_view == VIEW_LIST && StatusIs("Permission denied: contacts is read-only.") &&
                  s_write_calls == 0,
              "denied read refuses new");
    g_mock_api.dir_list = MockDirList;
    MockTap("Refresh");
    MockCheck(!g_book.read_only && g_book.card_count == 0 &&
                  StatusIs("Address book refreshed."),
              "denied read recovers after Refresh");

    /* Storage capability absent: honest read-only, no crash. */
    MockInit(684, 1216, MOS_CAP_UI | MOS_CAP_FONTS, "en-US");
    argv[0] = MockArgv0();
    MockCheck(mos_app_main(1, argv) == 0, "no-storage app starts");
    MockCheck(g_book.read_only && !g_base_valid &&
                  StatusIs("Storage unavailable: contacts is read-only."),
              "missing storage capability is explicit");
    MockTap("New");
    MockCheck(g_view == VIEW_LIST && StatusIs("Storage unavailable: contacts is read-only."),
              "missing storage refuses editing");

    /* Missing UI/FONTS and bad argument counts are rejected at entry. */
    MockInit(684, 1216, MOS_CAP_UI, "en-US");
    argv[0] = MockArgv0();
    MockCheck(mos_app_main(1, argv) == 2, "missing FONTS cap rejects startup");
    MockInit(684, 1216, 0, "en-US");
    MockCheck(mos_app_main(0, argv) == 1, "bad argc rejects startup");
}

/* -------------------------------------------- short API for save/storage */

static void ShortApiSave(void) {
    printf("== short API save/dir_create path\n");
    MockInit(684, 1216, 0, "en-US");
    SeedFixture();
    InstallSpies();
    g_mock_api.struct_size = (uint32_t)offsetof(struct mos_api, dir_create);
    char* argv[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "short-save app starts");
    char fixture[2048];
    BuildFixture(fixture, sizeof(fixture));
    MockTap("New");
    SetEditName("Short API");
    SetEditPhone(0, "5550123");
    MockTap("Save");
    MockCheck(StatusIs("Cannot create contacts folder on this host; not saved.") &&
                  g_view == VIEW_EDIT && FileIs(fixture) && s_rename_calls == 0 &&
                  !TempExists(),
              "short API refuses save without dir_create");
    MockTap("Cancel");
    MockCheck(g_view == VIEW_LIST && FileIs(fixture), "short API cancel keeps file");
    MockCheck(MockTapRow(1), "open Bob on short API");
    MockTap("Dial");
    MockCheck(StatusIs("Phone app is not installed on this device. Number: 5550101") &&
                  g_mock_intent_next_id == 0,
              "short API intent fields fall back");
}

/* ------------------------------------------------------- full/oversize */

static void FullAndOversizeFiles(void) {
    printf("== full book and oversized import\n");
    MockInit(684, 1216, 0, "en-US");
    InstallSpies();
    InstallVirtualFile();
    size_t big_len = 0;
    MockCheck(BuildBigBook(&big_len), "generated 55-card book fits the parser cap");
    MockCheck(big_len <= VC_MAX_FILE, "generated input is within VC_MAX_FILE");
    s_virt_len = big_len;
    char* argv[1] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "full-book app starts");
    MockCheck(g_book.card_count == 55 && !g_book.read_only && g_base_valid,
              "55-card book is editable");
    MockCheck(g_mock_row_count == 55, "55 rows listed");
    MockTap("New");
    SetEditName("Overflow");
    SetEditPhone(0, "5550000");
    MockTap("Save");
    MockCheck(StatusIs("Address book is full; not saved.") && g_view == VIEW_EDIT &&
                  g_book.card_count == 55,
              "serialization full refuses save");
    MockCheck(s_virt_len == big_len && s_virt[0] == 'B' && TempExists() == false,
              "full refusal leaves the previous file untouched");
    MockCheck(s_rename_calls == 0, "full refusal never renames");

    /* Oversized non-empty file: explicit read-only, then recover on repair. */
    MockInit(684, 1216, 0, "en-US");
    InstallSpies();
    InstallVirtualFile();
    memset(s_virt, 'A', VC_MAX_FILE + 1);
    s_virt_len = VC_MAX_FILE + 1;
    argv[0] = MockArgv0();
    MockCheck(mos_app_main(1, argv) == 0, "oversize app starts");
    MockCheck(g_book.read_only && !g_base_valid &&
                  StatusIs("Address book is too large to edit safely (read-only)."),
              "oversized import is explicit read-only");
    MockTap("New");
    MockCheck(g_view == VIEW_LIST && StatusHas("too large") && s_write_calls == 0,
              "oversized import refuses new");
    snprintf(s_virt, sizeof(s_virt), "%s", kEmileRepaired);
    s_virt_len = strlen(s_virt);
    MockTap("Refresh");
    MockCheck(!g_book.read_only && g_book.card_count == 1 &&
                  StatusIs("Address book refreshed."),
              "oversized import recovers after external repair");
}

static void* FailLiveRead(void* host, const char* path, uint32_t flags) {
    if (flags == MOS_FILE_READ && strcmp(path, CONTACTS_FILE) == 0) return NULL;
    return MockFileOpen(host, path, flags);
}

static int32_t FaultList(void* host, const char* path, void* out, uint32_t cap) {
    if (strcmp(path, CONTACTS_DIR) != 0) return MockDirList(host, path, out, cap);
    if (list_fault == 3) {
        list_fault = 0;
        return MOS_ERR_IO; /* native opendir before first directory creation */
    }
    if (list_fault < 0) return list_fault;
    if (list_fault == 1) {
        memcpy(out, "[{", 3);
        return 2;
    }
    if (list_fault == 2) return (int32_t)cap;
    return MockDirList(host, path, out, cap);
}

static void AmbiguousReads(void) {
    const int faults[] = {MOS_ERR_NOMEM, MOS_ERR_IO, MOS_ERR_DENIED, 1, 2, 0};
    char fixture[2048];
    BuildFixture(fixture, sizeof(fixture));
    for (size_t i = 0; i < sizeof(faults) / sizeof(faults[0]); ++i) {
        MockInit(684, 1216, 0, "en-US");
        SeedFixture();
        InstallSpies();
        g_mock_api.file_open = FailLiveRead;
        g_mock_api.dir_list = FaultList;
        list_fault = faults[i];
        char* argv[] = {MockArgv0()};
        MockCheck(mos_app_main(1, argv) == 0 && g_book.read_only && !g_base_valid,
                  "unreadable live book never opens as editable");
        MockTap("New");
        MockCheck(g_view == VIEW_LIST && FileIs(fixture) && !s_write_calls && !s_rename_calls,
                  "ambiguous read blocks edits and preserves all bytes");
    }
    MockInit(684, 1216, 0, "en-US");
    InstallSpies();
    char* argv[] = {MockArgv0()};
    MockCheck(mos_app_main(1, argv) == 0, "start with genuinely missing book");
    MockTap("New");
    SetEditName("Replacement");
    SetEditPhone(0, "5551234");
    SeedFixture();
    list_fault = MOS_ERR_NOMEM;
    g_mock_api.dir_list = FaultList;
    g_mock_api.file_open = FailLiveRead;
    MockTap("Save");
    MockCheck(FileIs(fixture) && !s_write_calls && !s_rename_calls && g_view == VIEW_EDIT,
              "ambiguous preflight cannot replace newly arrived book");
}

int main(void) {
    AmbiguousReads();
    printf("contacts UI callback companion suite\n");
    ListSearchAndCard(684, 1216);
    ListSearchAndCard(800, 524);
    LayoutAt(684, 1216);
    LayoutAt(800, 524);
    SixRowEditAt(684, 1216);
    SixRowEditAt(800, 524);
    NewValidationAndLimits();
    SaveRelaunchAndDecimal();
    EditCancelNoIO();
    IntentOutcomes();
    IntentSubmitAndShortApi();
    SaveFailureFlows();
    ReadPermissionAndStorageAvailability();
    ShortApiSave();
    FullAndOversizeFiles();
    printf("\n%s (%d failures)\n", MockFailures() == 0 ? "PASS" : "FAIL", MockFailures());
    return MockFailures() == 0 ? 0 : 1;
}
