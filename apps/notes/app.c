/* Notes — Pocket notebook (mOS core app, ABI 2).
 *
 * Plain Markdown/UTF-8 notes in the public user/notes/ folder, daily notes
 * exactly YYYY-MM-DD.md, quote capture from typed public intents, and
 * relative attachment links with explicit missing states. See README.md for
 * the format, limits, save points and known ABI/simulator gaps.
 */
#include "mos_api.h"
#include "notes_core.h"

#include <string.h>

#define NOTES_SEARCH_MAX 95u
#define NOTES_UI_ROWS_MAX 120
#define NOTES_LIST_MISSING (-100)

enum {
    VIEW_LIST = 0,
    VIEW_EDIT = 1,
    VIEW_CAPTURE = 2,
    VIEW_ANNOT = 3,
};

typedef enum {
    SAVE_OK = 0,
    SAVE_NOTHING,
    SAVE_TOO_LONG,
    SAVE_NO_CLOCK,
    SAVE_STORAGE,
    SAVE_DENIED,
    SAVE_IO,
    SAVE_INVALID,
} save_result_t;

typedef enum {
    READ_OK = 0,
    READ_MISSING,
    READ_DENIED,
    READ_IO,
    READ_TOO_LARGE,
    READ_INVALID,
} read_result_t;

static const struct mos_api* A;
static void* H;
static void* g_root;

/* Widgets are created once and reused (no per-view allocation churn). */
static void* g_header;
static void* g_status_label;
static void* g_list;
static void* g_search;
static void* g_title;
static void* g_body;
static void* g_btn[4];

static int g_view = VIEW_LIST;
static char g_query[NOTES_SEARCH_MAX + 1];
static char g_status[160];
static bool g_suppress_changes;

static char g_note_path[NOTES_PATH_MAX];
static char g_note_name[NOTES_NAME_MAX];
static bool g_dirty;
static bool g_readonly;    /* frontmatter/metadata note: never write it */
static bool g_note_absent; /* targeted note (CREATE_NEW/daily): create only on save */
static bool g_deferred;    /* taken RETURN_TO_ORIGIN edit session still open */

/* Rows added to the list (and tap targets for the notes view). */
static char g_row_paths[NOTES_MAX_NOTES][NOTES_PATH_MAX];
static int g_row_count;
static int g_ui_rows;

/* Intent handling state. */
static mos_intent_t g_intent;
static uint32_t g_intent_id;
static uint32_t g_intent_last_id;
static bool g_intent_source_ok;
static bool g_intent_quote_truncated;
static bool g_capture_has_block;
static size_t g_capture_block_len;
static char g_block_buf[NOTES_MAX_BYTES + 1];

/* Scratch buffers (bounded). */
static char g_list_buf[10240];
static char g_work_buf[NOTES_MAX_BYTES + 1];
static char g_verify_buf[512];
static notes_entry_t g_entries[NOTES_MAX_NOTES];      /* high-level list callers */
static notes_entry_t g_scan_entries[NOTES_MAX_NOTES]; /* nested LoadFile/DirExists scans */

/* Forward declarations for callbacks and view helpers. */
static void OnButton(void* widget, mos_event_t event, void* data, void* context);
static void OnField(void* widget, mos_event_t event, void* data, void* context);
static void OnListClick(void* widget, mos_event_t event, void* data, void* context);
static void ShowView(int view);
static void FinishIntent(uint32_t outcome);
static void PollIntent(void);
static void EditorBack(void);
static void EditorCancel(void);

/* ------------------------------------------------------------- helpers */

static void SetStatus(const char* text) {
    notes_copy_trunc(g_status, sizeof(g_status), text != NULL ? text : "");
    if (g_status_label != NULL) {
        A->set_text(H, g_status_label, g_status);
    }
}

static void SetHeader(const char* text) {
    if (g_header != NULL) {
        A->set_text(H, g_header, text != NULL ? text : "");
    }
}

static void SetFieldText(void* widget, const char* text) {
    if (widget == NULL) {
        return;
    }
    bool old = g_suppress_changes;
    g_suppress_changes = true;
    A->set_text(H, widget, text != NULL ? text : "");
    g_suppress_changes = old;
}

static void Rect(void* widget, int x, int y, int w, int h) {
    if (widget != NULL) {
        mos_rect_t r;
        r.x = x;
        r.y = y;
        r.w = w;
        r.h = h;
        A->set_rect(H, widget, r);
    }
}

static void Show(void* widget, bool visible) {
    if (widget != NULL) {
        A->set_visible(H, widget, visible);
    }
}

static void Label(void* widget, const char* text) {
    if (widget != NULL) {
        A->set_text(H, widget, text != NULL ? text : "");
    }
}

static void RowAddText(const char* text) {
    if (g_list == NULL || g_ui_rows >= NOTES_UI_ROWS_MAX) {
        return;
    }
    char row[NOTES_ROW_TEXT_MAX];
    notes_copy_trunc(row, sizeof(row), text != NULL ? text : "");
    A->list_row_add(H, g_list, row);
    ++g_ui_rows;
}

static void RowsClear(void) {
    if (g_list != NULL) {
        A->clear(H, g_list);
    }
    g_ui_rows = 0;
    g_row_count = 0;
}

static void AddWrappedRows(const char* prefix, const char* text) {
    if (prefix == NULL) {
        prefix = "";
    }
    if (text == NULL) {
        text = "";
    }
    size_t plen = strlen(prefix);
    if (text[0] == '\0') {
        char row[NOTES_ROW_TEXT_MAX];
        notes_sb_t sb;
        notes_sb_init(&sb, row, sizeof(row));
        notes_sb_puts(&sb, prefix);
        RowAddText(row);
        return;
    }
    const char* p = text;
    while (*p != '\0') {
        const char* eol = strchr(p, '\n');
        size_t len = eol != NULL ? (size_t)(eol - p) : strlen(p);
        if (len == 0) {
            char row[NOTES_ROW_TEXT_MAX];
            notes_sb_t sb;
            notes_sb_init(&sb, row, sizeof(row));
            notes_sb_puts(&sb, prefix);
            RowAddText(row);
        }
        size_t off = 0;
        while (off < len) {
            size_t max_chunk = NOTES_ROW_TEXT_MAX - 1;
            if (plen < max_chunk) {
                max_chunk -= plen;
            } else {
                max_chunk = 8;
            }
            if (max_chunk > 60) {
                max_chunk = 60;
            }
            size_t n = len - off;
            if (n > max_chunk) {
                n = max_chunk;
                while (n > 1 && ((unsigned char)p[off + n] & 0xC0u) == 0x80u) {
                    --n;
                }
                size_t sp = n;
                while (sp > 0 && p[off + sp - 1] != ' ') {
                    --sp;
                }
                if (sp > 1 && sp - 1 < n) {
                    n = sp - 1;
                }
            }
            char row[NOTES_ROW_TEXT_MAX];
            notes_sb_t sb;
            notes_sb_init(&sb, row, sizeof(row));
            notes_sb_puts(&sb, prefix);
            notes_sb_putn(&sb, p + off, n);
            RowAddText(row);
            off += n;
            if (off < len && p[off] == ' ') {
                ++off;
            }
        }
        if (eol == NULL) {
            break;
        }
        p = eol + 1;
    }
}

static void NameStem(const char* name, char* out, size_t cap) {
    notes_copy_trunc(out, cap, name != NULL ? name : "");
    size_t n = strlen(out);
    for (size_t i = n; i > 0; --i) {
        if (out[i - 1] == '.') {
            out[i - 1] = '\0';
            break;
        }
    }
}

static bool StorageReady(void) {
    return (A->caps & MOS_CAP_STORAGE) != 0 && A->file_open != NULL &&
           A->file_read != NULL && A->file_write != NULL && A->file_close != NULL &&
           A->file_size != NULL && A->file_rename != NULL && A->dir_list != NULL &&
           A->file_remove != NULL;
}

static bool FieldTerminated(const char* field, size_t size) {
    for (size_t i = 0; i < size; ++i) {
        if (field[i] == '\0') {
            return true;
        }
    }
    return false;
}

static bool LocalNow(notes_datetime_t* out) {
    memset(out, 0, sizeof(*out));
    if ((A->caps & MOS_CAP_LOCAL_TIME) == 0 || !MOS_HAS_FIELD(A, local_time_snapshot) ||
        A->local_time_snapshot == NULL) {
        return false;
    }
    mos_local_time_snapshot_t snap;
    memset(&snap, 0, sizeof(snap));
    snap.struct_size = (uint32_t)sizeof(snap);
    snap.version = MOS_LOCAL_TIME_SNAPSHOT_VERSION;
    if (A->local_time_snapshot(H, &snap, (uint32_t)sizeof(snap)) != MOS_OK || !snap.valid) {
        return false;
    }
    if (snap.year < 1 || snap.year > 9999) {
        return false;
    }
    out->valid = true;
    out->year = snap.year;
    out->month = snap.month;
    out->day = snap.day;
    out->hour = snap.hour;
    out->minute = snap.minute;
    out->second = snap.second;
    return true;
}

/* ------------------------------------------------------- directory IO */

static int DirExistsDepth(const char* dir, int depth) {
    if (depth > 8 || dir == NULL) {
        return -1;
    }
    if (strcmp(dir, "user") == 0) {
        int32_t rc = A->dir_list(H, "user", g_list_buf, sizeof(g_list_buf));
        return rc >= 0 ? 1 : -1;
    }
    if (strncmp(dir, "user/", 5) != 0) {
        return -1;
    }
    int32_t rc = A->dir_list(H, dir, g_list_buf, sizeof(g_list_buf));
    if (rc >= 0) {
        return 1;
    }
    char parent[NOTES_PATH_MAX];
    notes_dirname(dir, parent, sizeof(parent));
    if (parent[0] == '\0' || strcmp(parent, dir) == 0) {
        return -1;
    }
    int pe = DirExistsDepth(parent, depth + 1);
    if (pe == 0) {
        return 0;
    }
    if (pe < 0) {
        return -1;
    }
    int32_t prc = A->dir_list(H, parent, g_list_buf, sizeof(g_list_buf));
    if (prc < 0) {
        return -1;
    }
    notes_list_parse_t parsed =
        notes_parse_dir_list(g_list_buf, g_scan_entries, NOTES_MAX_NOTES);
    if (parsed.malformed || parsed.skipped) {
        return -1;
    }
    char base[NOTES_NAME_MAX];
    notes_basename(dir, base, sizeof(base));
    for (int i = 0; i < parsed.count; ++i) {
        if (notes_name_same(g_scan_entries[i].name, base)) {
            return 1;
        }
    }
    return 0;
}

/* Returns 0..max entries on success, NOTES_LIST_MISSING when the directory
 * definitely does not exist, or a negative MOS error (DENIED/IO/INVALID). */
static int ListDir(const char* dir, notes_entry_t* out, int max, bool* skipped) {
    if (skipped != NULL) {
        *skipped = false;
    }
    if (!StorageReady()) {
        return MOS_ERR_IO;
    }
    int32_t rc = A->dir_list(H, dir, g_list_buf, sizeof(g_list_buf));
    if (rc >= 0) {
        notes_list_parse_t parsed = notes_parse_dir_list(g_list_buf, out, max);
        if (parsed.malformed) {
            return MOS_ERR_INVALID;
        }
        if (skipped != NULL) {
            *skipped = parsed.skipped;
        }
        return parsed.count;
    }
    if (rc == MOS_ERR_DENIED || rc == MOS_ERR_NOMEM) {
        return (int)rc;
    }
    int exists = DirExistsDepth(dir, 0);
    if (exists == 0) {
        return NOTES_LIST_MISSING;
    }
    return (int)rc;
}

static int EnsureDir(const char* dir) {
    if (dir == NULL || dir[0] == '\0') {
        return MOS_ERR_INVALID;
    }
    if (!MOS_HAS_FIELD(A, dir_create) || A->dir_create == NULL) {
        return MOS_ERR_UNSUPPORTED;
    }
    return A->dir_create(H, dir);
}

static int EnsureNotesDir(void) {
    return EnsureDir("user/notes");
}

static mos_result_t SaveFileAtomic(const char* path, const char* data, size_t len) {
    if (!StorageReady()) {
        return MOS_ERR_IO;
    }
    char dir[NOTES_PATH_MAX];
    char base[NOTES_NAME_MAX];
    char temp[NOTES_PATH_MAX + 8];
    notes_dirname(path, dir, sizeof(dir));
    notes_basename(path, base, sizeof(base));
    if (dir[0] == '\0' || base[0] == '\0') {
        return MOS_ERR_INVALID;
    }
    notes_sb_t sb;
    notes_sb_init(&sb, temp, sizeof(temp));
    notes_sb_puts(&sb, dir);
    notes_sb_putc(&sb, '/');
    notes_sb_putc(&sb, '.');
    notes_sb_puts(&sb, base);
    notes_sb_puts(&sb, ".tmp");
    if (!sb.ok) {
        return MOS_ERR_INVALID;
    }
    void* f = A->file_open(H, temp, MOS_FILE_WRITE | MOS_FILE_CREATE | MOS_FILE_TRUNCATE);
    if (f == NULL) {
        return MOS_ERR_IO;
    }
    int32_t written = A->file_write(H, f, data, (uint32_t)len);
    if (written < 0 || (uint32_t)written != (uint32_t)len) {
        A->file_close(H, f);
        A->file_remove(H, temp);
        return written < 0 ? (mos_result_t)written : MOS_ERR_IO;
    }
    A->file_close(H, f);

    /* Verify the completed temp before it replaces the live file. */
    f = A->file_open(H, temp, MOS_FILE_READ);
    if (f == NULL) {
        A->file_remove(H, temp);
        return MOS_ERR_IO;
    }
    size_t off = 0;
    bool ok = true;
    for (;;) {
        int32_t got = A->file_read(H, f, g_verify_buf, (uint32_t)sizeof(g_verify_buf));
        if (got < 0) {
            ok = false;
            break;
        }
        if (got == 0) {
            break;
        }
        if (off + (size_t)got > len ||
            memcmp(g_verify_buf, data + off, (size_t)got) != 0) {
            ok = false;
            break;
        }
        off += (size_t)got;
    }
    A->file_close(H, f);
    if (!ok || off != len) {
        A->file_remove(H, temp);
        return MOS_ERR_IO;
    }
    mos_result_t rc = A->file_rename(H, temp, path);
    if (rc != MOS_OK) {
        A->file_remove(H, temp);
        return rc;
    }
    return MOS_OK;
}

/* Proving a name is free from a folder listing fails once the folder outgrows
 * the listing (NOTES_MAX_NOTES or the JSON buffer). Exclusive create proves it
 * directly, and FatFS matches names case-insensitively, so "Note.md" cannot
 * claim an existing "note.md". The reserved file is empty and ours: a save
 * renames over it, a failed save removes it. */
typedef enum { RESERVE_OK, RESERVE_EXISTS, RESERVE_FAILED, RESERVE_UNSUPPORTED } reserve_result_t;

static reserve_result_t ReserveNewFile(const char* path) {
    if ((A->caps & MOS_CAP_FILE_EXCLUSIVE) == 0) {
        return RESERVE_UNSUPPORTED;
    }
    void* f = A->file_open(H, path, MOS_FILE_WRITE | MOS_FILE_CREATE | MOS_FILE_EXCLUSIVE);
    if (f != NULL) {
        A->file_close(H, f);
        return RESERVE_OK;
    }
    f = A->file_open(H, path, MOS_FILE_READ);
    if (f != NULL) {
        A->file_close(H, f);
        return RESERVE_EXISTS;
    }
    return RESERVE_FAILED;
}

static mos_result_t SaveReservedFile(const char* path, const char* data, size_t len) {
    mos_result_t rc = SaveFileAtomic(path, data, len);
    if (rc != MOS_OK) {
        A->file_remove(H, path);
    }
    return rc;
}

static bool ListingPartial(int rc, bool skipped) {
    return rc == MOS_ERR_NOMEM || (rc >= 0 && skipped);
}

static void ReadErrorText(read_result_t rr, char* msg, size_t cap) {
    const char* text = "Could not read the note; nothing was changed.";
    switch (rr) {
        case READ_MISSING:
            text = "Note not found.";
            break;
        case READ_DENIED:
            text = "Permission denied reading the note.";
            break;
        case READ_TOO_LARGE:
            text = "The note is too large to edit here (8192 bytes max).";
            break;
        case READ_INVALID:
            text = "The note is not readable UTF-8 text.";
            break;
        case READ_IO:
        default:
            break;
    }
    notes_copy_trunc(msg, cap, text);
}

static void SaveErrorText(save_result_t sr, mos_result_t rc, char* msg, size_t cap) {
    const char* text = "Storage error; the note was kept.";
    switch (sr) {
        case SAVE_DENIED:
            text = "Permission denied; the note was kept.";
            break;
        case SAVE_IO:
            text = rc == MOS_ERR_NOMEM ? "Storage is full; the note was kept."
                                       : "Storage error; the note was kept.";
            break;
        case SAVE_STORAGE:
            text = "The notes folder is unavailable; the note was kept.";
            break;
        case SAVE_INVALID:
            text = "Could not build a safe temporary file; the note was kept.";
            break;
        default:
            break;
    }
    notes_copy_trunc(msg, cap, text);
}

static read_result_t LoadFile(const char* path, char* out, size_t cap, size_t* len_out) {
    if (path == NULL || out == NULL || cap == 0 || !StorageReady()) {
        return READ_IO;
    }
    char dir[NOTES_PATH_MAX];
    char base[NOTES_NAME_MAX];
    notes_dirname(path, dir, sizeof(dir));
    notes_basename(path, base, sizeof(base));
    if (dir[0] == '\0' || base[0] == '\0') {
        return READ_INVALID;
    }
    bool skipped = false;
    int rc = ListDir(dir, g_scan_entries, NOTES_MAX_NOTES, &skipped);
    if (rc == NOTES_LIST_MISSING) {
        return READ_MISSING;
    }
    if (rc == MOS_ERR_DENIED) {
        return READ_DENIED;
    }
    /* A folder larger than the listing (or its buffer) cannot prove absence,
     * but opening never needs to: try the file and treat failure as IO. */
    const bool partial = ListingPartial(rc, skipped);
    if (rc < 0 && !partial) {
        return READ_IO;
    }
    if (!partial) {
        bool found = false;
        for (int i = 0; i < rc; ++i) {
            if (notes_name_same(g_scan_entries[i].name, base)) {
                found = true;
                break;
            }
        }
        if (!found) {
            return READ_MISSING;
        }
    }
    void* f = A->file_open(H, path, MOS_FILE_READ);
    if (f == NULL) {
        return READ_IO;
    }
    int64_t size = A->file_size(H, f);
    if (size < 0) {
        A->file_close(H, f);
        return READ_IO;
    }
    if ((uint64_t)size > (uint64_t)NOTES_MAX_BYTES || (uint64_t)size + 1 > (uint64_t)cap) {
        A->file_close(H, f);
        return READ_TOO_LARGE;
    }
    size_t total = 0;
    while (total < (size_t)size) {
        int32_t got = A->file_read(H, f, out + total, (uint32_t)((size_t)size - total));
        if (got <= 0) {
            A->file_close(H, f);
            return READ_IO;
        }
        total += (size_t)got;
    }
    char probe;
    int32_t extra = A->file_read(H, f, &probe, 1);
    A->file_close(H, f);
    if (extra != 0) {
        /* Negative is a read error; positive means it grew while reading. */
        return READ_IO;
    }
    out[total] = '\0';
    if (!notes_normalize_text(out, &total)) {
        return READ_INVALID;
    }
    *len_out = total;
    return READ_OK;
}

/* ---------------------------------------------------------- note render */

static read_result_t OpenExistingNote(const char* path, char* msg, size_t msgcap) {
    if (!notes_openable_path(path)) {
        notes_copy_trunc(msg, msgcap, "Not a public .md or .txt note.");
        return READ_INVALID;
    }
    size_t len = 0;
    read_result_t rr = LoadFile(path, g_work_buf, sizeof(g_work_buf), &len);
    if (rr != READ_OK) {
        ReadErrorText(rr, msg, msgcap);
        return rr;
    }
    char* title = NULL;
    char* body = NULL;
    bool readonly = notes_has_frontmatter(g_work_buf);
    notes_split_fields(g_work_buf, &title, &body);
    if (strlen(title) > NOTES_TITLE_MAX || strlen(body) > NOTES_BODY_MAX) {
        notes_copy_trunc(msg, msgcap, "The note is too large to edit here.");
        return READ_TOO_LARGE;
    }
    notes_copy(g_note_path, sizeof(g_note_path), path);
    notes_basename(path, g_note_name, sizeof(g_note_name));
    g_dirty = false;
    g_readonly = readonly;
    g_note_absent = false;
    SetFieldText(g_title, title);
    SetFieldText(g_body, body);
    ShowView(VIEW_EDIT);
    return READ_OK;
}

static read_result_t OpenDailyNote(const char* date, char* msg, size_t msgcap) {
    char path[NOTES_PATH_MAX];
    if (!notes_daily_path(date, path, sizeof(path))) {
        notes_copy_trunc(msg, msgcap, "Invalid daily note date.");
        return READ_INVALID;
    }
    size_t existing_len = 0;
    read_result_t rr = LoadFile(path, g_work_buf, sizeof(g_work_buf), &existing_len);
    if (rr == READ_OK) {
        return OpenExistingNote(path, msg, msgcap);
    }
    /* READ_IO also covers a folder too large to list: only an exclusive
     * create can then show today's note is absent. */
    bool reserved = false;
    if (rr == READ_IO) {
        reserved = ReserveNewFile(path) == RESERVE_OK;
    }
    if (rr != READ_MISSING && !reserved) {
        ReadErrorText(rr, msg, msgcap);
        return rr;
    }
    int rc = reserved ? MOS_OK : EnsureNotesDir();
    if (rc != MOS_OK) {
        notes_copy_trunc(msg, msgcap, "The notes folder could not be created.");
        return rc == MOS_ERR_DENIED ? READ_DENIED : READ_IO;
    }
    notes_sb_t sb;
    notes_sb_init(&sb, g_work_buf, sizeof(g_work_buf));
    notes_sb_puts(&sb, date);
    notes_sb_putc(&sb, '\n');
    if (!sb.ok) {
        if (reserved) {
            A->file_remove(H, path);
        }
        notes_copy_trunc(msg, msgcap, "Could not prepare the daily note.");
        return READ_IO;
    }
    mos_result_t sc = reserved ? SaveReservedFile(path, g_work_buf, sb.len)
                               : SaveFileAtomic(path, g_work_buf, sb.len);
    if (sc != MOS_OK) {
        notes_copy_trunc(msg, msgcap, "Could not create the daily note; storage unchanged.");
        return sc == MOS_ERR_DENIED ? READ_DENIED : READ_IO;
    }
    return OpenExistingNote(path, msg, msgcap);
}

/* Prepare a targeted note whose file does not exist yet. Nothing is written
 * until the user saves real content; Cancel or Back leaves no file. */
static void StartTargetNote(const char* path, const char* title, const char* status) {
    notes_copy(g_note_path, sizeof(g_note_path), path);
    notes_basename(path, g_note_name, sizeof(g_note_name));
    g_dirty = false;
    g_readonly = false;
    g_note_absent = true;
    SetFieldText(g_title, title != NULL ? title : "");
    SetFieldText(g_body, "");
    ShowView(VIEW_EDIT);
    SetStatus(status != NULL ? status : "New note - Save writes it.");
    if (g_title != NULL) {
        A->focus(H, g_title);
        A->show_keyboard(H, g_title, true);
    }
}

/* Open an existing edit target, or prepare a new one for CREATE_NEW/daily.
 * Existing files are always opened in place; never copied or truncated. */
static read_result_t OpenEditTarget(const char* path, bool create_new, const char* new_title,
                                    char* msg, size_t msgcap) {
    size_t existing_len = 0;
    read_result_t rr = LoadFile(path, g_work_buf, sizeof(g_work_buf), &existing_len);
    if (rr == READ_OK) {
        return OpenExistingNote(path, msg, msgcap);
    }
    if (rr == READ_MISSING) {
        if (create_new) {
            StartTargetNote(path, new_title, "New note - Save writes it.");
            return READ_OK;
        }
        notes_copy_trunc(msg, msgcap, "Note not found.");
        return READ_MISSING;
    }
    ReadErrorText(rr, msg, msgcap);
    return rr;
}

static void SetEditorStatus(const char* normal) {
    SetStatus(g_readonly ? "Read-only: frontmatter/metadata is not editable here." : normal);
}

/* ------------------------------------------------------------- saving */

static save_result_t SaveCurrent(char* msg, size_t msgcap) {
    const char* title = g_title != NULL ? A->get_text(H, g_title) : "";
    const char* body = g_body != NULL ? A->get_text(H, g_body) : "";
    if (title == NULL) {
        title = "";
    }
    if (body == NULL) {
        body = "";
    }
    size_t title_len = strlen(title);
    size_t body_len = strlen(body);
    if (title_len > NOTES_TITLE_MAX || body_len > NOTES_BODY_MAX) {
        notes_copy_trunc(msg, msgcap, "The note is too long for Notes (title 120, text 8000 bytes).");
        return SAVE_TOO_LONG;
    }
    if (g_readonly) {
        notes_copy_trunc(msg, msgcap,
                         "This note has frontmatter/metadata; Notes cannot edit it safely.");
        return SAVE_INVALID;
    }
    bool is_new = g_note_path[0] == '\0';
    if ((is_new || g_note_absent) && !notes_has_content(title) && !notes_has_content(body)) {
        notes_copy_trunc(msg, msgcap, "Nothing to save.");
        return SAVE_NOTHING;
    }
    size_t len = notes_serialize_fields(title, body, g_work_buf, sizeof(g_work_buf));
    if (len == 0) {
        notes_copy_trunc(msg, msgcap, "The note is too long (8192 bytes max).");
        return SAVE_TOO_LONG;
    }
    if (g_note_absent) {
        /* Targeted creation: create parent folders and the file only now. */
        char dir[NOTES_PATH_MAX];
        char base[NOTES_NAME_MAX];
        notes_dirname(g_note_path, dir, sizeof(dir));
        notes_basename(g_note_path, base, sizeof(base));
        if (dir[0] == '\0' || base[0] == '\0') {
            notes_copy_trunc(msg, msgcap, "Could not build the note path.");
            return SAVE_INVALID;
        }
        int drc = EnsureDir(dir);
        if (drc != MOS_OK) {
            notes_copy_trunc(msg, msgcap, "The notes folder is unavailable; the note was not saved.");
            return drc == MOS_ERR_DENIED ? SAVE_DENIED : SAVE_STORAGE;
        }
        bool skipped_target = false;
        int count_target = ListDir(dir, g_entries, NOTES_MAX_NOTES, &skipped_target);
        bool reserved = false;
        if (count_target == NOTES_LIST_MISSING) {
            count_target = 0;
        } else if (ListingPartial(count_target, skipped_target)) {
            reserve_result_t res = ReserveNewFile(g_note_path);
            if (res == RESERVE_EXISTS) {
                notes_copy_trunc(msg, msgcap, "The note already exists; it was not overwritten.");
                return SAVE_IO;
            }
            if (res != RESERVE_OK) {
                notes_copy_trunc(msg, msgcap,
                                 "Could not list the notes folder safely; the note was not saved.");
                return SAVE_STORAGE;
            }
            reserved = true;
            count_target = 0;
        } else if (count_target < 0) {
            notes_copy_trunc(msg, msgcap,
                             "Could not list the notes folder safely; the note was not saved.");
            return SAVE_STORAGE;
        }
        for (int i = 0; i < count_target; ++i) {
            if (notes_name_same(g_entries[i].name, base)) {
                notes_copy_trunc(msg, msgcap, "The note already exists; it was not overwritten.");
                return SAVE_IO;
            }
        }
        mos_result_t rc = reserved ? SaveReservedFile(g_note_path, g_work_buf, len)
                                   : SaveFileAtomic(g_note_path, g_work_buf, len);
        if (rc != MOS_OK) {
            save_result_t sr = rc == MOS_ERR_DENIED ? SAVE_DENIED
                               : rc == MOS_ERR_INVALID ? SAVE_INVALID : SAVE_IO;
            SaveErrorText(sr, rc, msg, msgcap);
            return sr;
        }
        g_note_absent = false;
        g_dirty = false;
        return SAVE_OK;
    }
    if (!is_new) {
        mos_result_t rc = SaveFileAtomic(g_note_path, g_work_buf, len);
        if (rc != MOS_OK) {
            save_result_t sr = rc == MOS_ERR_DENIED ? SAVE_DENIED
                               : rc == MOS_ERR_INVALID ? SAVE_INVALID : SAVE_IO;
            SaveErrorText(sr, rc, msg, msgcap);
            return sr;
        }
        g_dirty = false;
        return SAVE_OK;
    }

    notes_datetime_t now;
    if (!LocalNow(&now)) {
        notes_copy_trunc(msg, msgcap, "Clock unavailable; the note was not saved.");
        return SAVE_NO_CLOCK;
    }
    int drc = EnsureNotesDir();
    if (drc != MOS_OK) {
        notes_copy_trunc(msg, msgcap, "The notes folder is unavailable; the note was not saved.");
        return drc == MOS_ERR_DENIED ? SAVE_DENIED : SAVE_STORAGE;
    }
    bool skipped = false;
    int count = ListDir("user/notes", g_entries, NOTES_MAX_NOTES, &skipped);
    const bool partial = ListingPartial(count, skipped);
    if (count == NOTES_LIST_MISSING) {
        count = 0;
    } else if (partial) {
        if ((A->caps & MOS_CAP_FILE_EXCLUSIVE) == 0) {
            notes_copy_trunc(msg, msgcap,
                             "Could not list the notes folder safely; the note was not saved.");
            return SAVE_STORAGE;
        }
        count = 0; /* each candidate name is reserved below instead */
    } else if (count < 0) {
        notes_copy_trunc(msg, msgcap, "Could not list the notes folder safely; the note was not saved.");
        return SAVE_STORAGE;
    }
    char name[NOTES_NAME_MAX];
    char path[NOTES_PATH_MAX];
    bool free_name = false;
    for (unsigned seq = 1; seq <= 99u; ++seq) {
        if (!notes_quick_name(&now, seq, name, sizeof(name))) {
            notes_copy_trunc(msg, msgcap, "The clock date is not usable; the note was not saved.");
            return SAVE_NO_CLOCK;
        }
        bool taken = false;
        for (int i = 0; i < count; ++i) {
            if (notes_name_same(g_entries[i].name, name)) {
                taken = true;
                break;
            }
        }
        if (taken) {
            continue;
        }
        if (!notes_join(path, sizeof(path), "user/notes", name)) {
            notes_copy_trunc(msg, msgcap, "Could not build the note path.");
            return SAVE_INVALID;
        }
        if (partial) {
            reserve_result_t res = ReserveNewFile(path);
            if (res == RESERVE_EXISTS) {
                continue;
            }
            if (res != RESERVE_OK) {
                notes_copy_trunc(msg, msgcap,
                                 "Could not list the notes folder safely; the note was not saved.");
                return SAVE_STORAGE;
            }
        }
        free_name = true;
        break;
    }
    if (!free_name) {
        notes_copy_trunc(msg, msgcap, "No free note name is left; the note was not saved.");
        return SAVE_STORAGE;
    }
    mos_result_t rc = partial ? SaveReservedFile(path, g_work_buf, len)
                              : SaveFileAtomic(path, g_work_buf, len);
    if (rc != MOS_OK) {
        save_result_t sr = rc == MOS_ERR_DENIED ? SAVE_DENIED
                           : rc == MOS_ERR_INVALID ? SAVE_INVALID : SAVE_IO;
        SaveErrorText(sr, rc, msg, msgcap);
        return sr;
    }
    notes_copy(g_note_path, sizeof(g_note_path), path);
    notes_copy(g_note_name, sizeof(g_note_name), name);
    SetHeader(name);
    g_dirty = false;
    return SAVE_OK;
}

/* -------------------------------------------------- list / search rows */

static void AddNoteRow(const char* text, const char* path) {
    if (g_row_count >= NOTES_MAX_NOTES) {
        return;
    }
    notes_copy(g_row_paths[g_row_count], sizeof(g_row_paths[g_row_count]), path);
    RowAddText(text);
    ++g_row_count;
}

static void RefreshList(const char* query) {
    RowsClear();
    bool skipped = false;
    int count = ListDir("user/notes", g_entries, NOTES_MAX_NOTES, &skipped);
    if (count == NOTES_LIST_MISSING) {
        RowAddText("No notes yet. Tap New to write one.");
        SetStatus("0 notes");
        return;
    }
    if (count < 0) {
        RowAddText("Notes could not be loaded.");
        SetStatus(count == MOS_ERR_DENIED ? "Permission denied reading the notes folder."
                                          : "Storage error reading the notes folder.");
        return;
    }
    notes_sort_entries(g_entries, count);
    bool searching = query != NULL && query[0] != '\0';
    int shown = 0;
    int unreadable = 0;
    for (int i = 0; i < count; ++i) {
        notes_entry_t* entry = &g_entries[i];
        if (entry->is_dir || !notes_name_is_note(entry->name)) {
            continue;
        }
        char path[NOTES_PATH_MAX];
        if (!notes_join(path, sizeof(path), "user/notes", entry->name)) {
            continue;
        }
        size_t len = 0;
        read_result_t rr = LoadFile(path, g_work_buf, sizeof(g_work_buf), &len);
        if (rr != READ_OK) {
            ++unreadable;
            if (searching) {
                continue;
            }
            char row[NOTES_ROW_TEXT_MAX];
            notes_sb_t bad;
            notes_sb_init(&bad, row, sizeof(row));
            notes_sb_puts(&bad, entry->name);
            notes_sb_puts(&bad, " (unreadable)");
            AddNoteRow(row, path);
            ++shown;
            continue;
        }
        char* title = NULL;
        char* body = NULL;
        notes_split_fields(g_work_buf, &title, &body);
        char stem[NOTES_NAME_MAX];
        NameStem(entry->name, stem, sizeof(stem));
        char display[NOTES_NAME_MAX];
        notes_display_title(title, stem, display, sizeof(display));
        if (searching && !notes_text_contains(title, query) &&
            !notes_text_contains(body, query)) {
            continue;
        }
        char row[NOTES_ROW_TEXT_MAX];
        notes_sb_t sb;
        notes_sb_init(&sb, row, sizeof(row));
        notes_sb_puts(&sb, display);
        if (strcmp(display, stem) != 0) {
            notes_sb_puts(&sb, "  -  ");
            notes_sb_puts(&sb, entry->name);
        }
        AddNoteRow(sb.ok ? row : display, path);
        ++shown;
    }
    if (shown == 0) {
        RowAddText(searching ? "No matches." : "No notes yet. Tap New to write one.");
    }
    char status[160];
    notes_sb_t sb;
    notes_sb_init(&sb, status, sizeof(status));
    notes_sb_putu(&sb, (uint32_t)shown);
    if (searching) {
        notes_sb_puts(&sb, shown == 1 ? " match" : " matches");
    } else {
        notes_sb_puts(&sb, shown == 1 ? " note" : " notes");
    }
    if (unreadable > 0) {
        notes_sb_puts(&sb, " - ");
        notes_sb_putu(&sb, (uint32_t)unreadable);
        notes_sb_puts(&sb, searching ? " not searched" : " unreadable");
    }
    if (skipped) {
        notes_sb_puts(&sb, " - list truncated");
    }
    SetStatus(sb.ok ? status : "");
}

static void ApplySearch(void) {
    const char* text = g_search != NULL ? A->get_text(H, g_search) : "";
    notes_copy_trunc(g_query, sizeof(g_query), text != NULL ? text : "");
    RefreshList(g_query);
}

/* ----------------------------------------------------------- annotation */

static void ShowAnnot(void) {
    const char* title = g_title != NULL ? A->get_text(H, g_title) : "";
    const char* body = g_body != NULL ? A->get_text(H, g_body) : "";
    if (title == NULL) {
        title = "";
    }
    if (body == NULL) {
        body = "";
    }
    RowsClear();
    notes_sb_t all;
    notes_sb_init(&all, g_work_buf, sizeof(g_work_buf));
    notes_sb_puts(&all, title);
    notes_sb_putc(&all, '\n');
    notes_sb_puts(&all, body);
    if (!all.ok) {
        RowAddText("The note is too long to analyse here.");
        ShowView(VIEW_ANNOT);
        SetStatus("Quotes and attachment links");
        return;
    }
    notes_quote_view_t quotes[NOTES_MAX_QUOTES];
    bool qtrunc = false;
    int nq = notes_parse_quotes(g_work_buf, quotes, NOTES_MAX_QUOTES, &qtrunc);
    notes_link_t links[NOTES_MAX_LINKS];
    bool ltrunc = false;
    int nl = notes_parse_links(g_note_path[0] != '\0' ? g_note_path : "user/notes/note.md",
                               g_work_buf, links, NOTES_MAX_LINKS, &ltrunc);
    if (nq > 0) {
        RowAddText("Quotes");
        for (int i = 0; i < nq; ++i) {
            AddWrappedRows("  ", quotes[i].text);
            if (quotes[i].meta[0] != '\0') {
                notes_sb_t meta;
                char row[NOTES_ROW_TEXT_MAX];
                notes_sb_init(&meta, row, sizeof(row));
                notes_sb_puts(&meta, "  metadata: ");
                notes_sb_puts(&meta, quotes[i].meta);
                RowAddText(meta.ok ? row : "  metadata: (too long)");
            }
        }
    }
    if (nl > 0) {
        RowAddText("Attachment links");
        for (int i = 0; i < nl; ++i) {
            notes_link_t* link = &links[i];
            AddWrappedRows("  ", link->text[0] != '\0' ? link->text : "(no text)");
            const char* state = "invalid link";
            if (link->valid) {
                char dir[NOTES_PATH_MAX];
                char base[NOTES_NAME_MAX];
                notes_dirname(link->resolved, dir, sizeof(dir));
                notes_basename(link->resolved, base, sizeof(base));
                bool skipped = false;
                int rc = ListDir(dir, g_entries, NOTES_MAX_NOTES, &skipped);
                if (rc == NOTES_LIST_MISSING) {
                    state = "missing";
                } else if (rc < 0) {
                    state = "unchecked (storage error)";
                } else if (skipped) {
                    state = "unchecked (folder too large)";
                } else {
                    bool found = false;
                    for (int k = 0; k < rc; ++k) {
                        if (notes_name_same(g_entries[k].name, base)) {
                            found = true;
                            break;
                        }
                    }
                    state = found ? "found" : "missing";
                }
            }
            char row[NOTES_ROW_TEXT_MAX];
            notes_sb_t sb;
            notes_sb_init(&sb, row, sizeof(row));
            notes_sb_puts(&sb, "  -> ");
            notes_sb_puts(&sb, link->target);
            notes_sb_puts(&sb, "  [");
            notes_sb_puts(&sb, state);
            notes_sb_puts(&sb, "]");
            RowAddText(sb.ok ? row : "  -> (too long)");
            if (link->valid && link->resolved[0] != '\0') {
                AddWrappedRows("     ", link->resolved);
            }
        }
    }
    if (nq == 0 && nl == 0) {
        RowAddText("No quotes or links in this note.");
    }
    if (qtrunc || ltrunc) {
        RowAddText("More items exist than this view shows.");
    }
    ShowView(VIEW_ANNOT);
    SetStatus("Quotes and attachment links");
}

/* ------------------------------------------------------------- capture */

static void BuildCaptureRows(void) {
    RowsClear();
    const mos_reading_context_t* src = &g_intent.source;
    bool any = false;
    if (g_intent_source_ok) {
        if (src->title[0] != '\0') {
            notes_sb_t sb;
            char row[NOTES_ROW_TEXT_MAX];
            notes_sb_init(&sb, row, sizeof(row));
            notes_sb_puts(&sb, "Book: ");
            notes_sb_puts(&sb, src->title);
            RowAddText(sb.ok ? row : "Book: (title)");
            any = true;
        }
        if (src->author[0] != '\0') {
            notes_sb_t sb;
            char row[NOTES_ROW_TEXT_MAX];
            notes_sb_init(&sb, row, sizeof(row));
            notes_sb_puts(&sb, "Author: ");
            notes_sb_puts(&sb, src->author);
            RowAddText(sb.ok ? row : "Author: (too long)");
            any = true;
        }
        if ((src->flags & MOS_READING_CTX_HAS_CHAPTER) != 0 && src->chapter_index >= 0) {
            notes_sb_t sb;
            char row[NOTES_ROW_TEXT_MAX];
            notes_sb_init(&sb, row, sizeof(row));
            notes_sb_puts(&sb, "Chapter: ");
            notes_sb_putu(&sb, (uint32_t)src->chapter_index);
            if (src->chapter_title[0] != '\0') {
                notes_sb_puts(&sb, " - ");
                notes_sb_puts(&sb, src->chapter_title);
            }
            RowAddText(sb.ok ? row : "Chapter");
            any = true;
        }
        if ((src->flags & MOS_READING_CTX_HAS_PAGE) != 0 && src->page >= 1) {
            notes_sb_t sb;
            char row[NOTES_ROW_TEXT_MAX];
            notes_sb_init(&sb, row, sizeof(row));
            notes_sb_puts(&sb, "Page: ");
            notes_sb_putu(&sb, (uint32_t)src->page);
            RowAddText(row);
            any = true;
        }
        if ((src->flags & MOS_READING_CTX_HAS_BOOK_ID) != 0 && src->book_id[0] != '\0' &&
            notes_book_id_valid(src->book_id)) {
            notes_sb_t sb;
            char row[NOTES_ROW_TEXT_MAX];
            notes_sb_init(&sb, row, sizeof(row));
            notes_sb_puts(&sb, "Book ID: ");
            notes_sb_puts(&sb, src->book_id);
            RowAddText(sb.ok ? row : "Book ID");
            any = true;
        }
    }
    if (!any) {
        RowAddText("(no book metadata)");
    }
    const char* quote = g_intent.quote;
    if (quote[0] == '\0' && g_intent_source_ok &&
        (src->flags & MOS_READING_CTX_HAS_QUOTE) != 0 && src->quote[0] != '\0') {
        quote = src->quote;
    }
    if (quote[0] != '\0') {
        RowAddText("Quote:");
        AddWrappedRows("  ", quote);
    } else {
        RowAddText("(no quote text)");
    }
    if (g_intent_quote_truncated) {
        RowAddText("Warning: the reader truncated this quote.");
        RowAddText("Nothing was inserted; choose Cancel.");
    } else if (g_intent_source_ok &&
               (src->flags & MOS_READING_CTX_TRUNCATED) != 0) {
        RowAddText("Warning: reader metadata was truncated.");
    }
    if (!g_capture_has_block && !g_intent_quote_truncated) {
        RowAddText("Nothing can be inserted from this request.");
    }
}

static void PrepareCapture(const mos_intent_t* in) {
    g_intent = *in;
    g_intent_source_ok = false;
    if ((in->flags & MOS_INTENT_FLAG_HAS_SOURCE) != 0) {
        const mos_reading_context_t* src = &in->source;
        if (src->version == MOS_READING_CONTEXT_VERSION &&
            src->struct_size == (uint32_t)sizeof(mos_reading_context_t) &&
            FieldTerminated(src->book_id, sizeof(src->book_id)) &&
            FieldTerminated(src->title, sizeof(src->title)) &&
            FieldTerminated(src->author, sizeof(src->author)) &&
            FieldTerminated(src->chapter_title, sizeof(src->chapter_title)) &&
            FieldTerminated(src->quote, sizeof(src->quote))) {
            g_intent_source_ok = true;
        }
    }
    g_intent_quote_truncated = false;
    const char* quote = g_intent.quote;
    if (quote[0] == '\0' && g_intent_source_ok &&
        (g_intent.source.flags & MOS_READING_CTX_HAS_QUOTE) != 0 &&
        g_intent.source.quote[0] != '\0') {
        quote = g_intent.source.quote;
        if ((g_intent.source.flags & MOS_READING_CTX_TRUNCATED) != 0) {
            g_intent_quote_truncated = true;
        }
    }
    notes_quote_source_t qs;
    memset(&qs, 0, sizeof(qs));
    qs.quote = quote;
    qs.chapter_index = -1;
    qs.page = -1;
    if (g_intent_source_ok) {
        const mos_reading_context_t* src = &g_intent.source;
        qs.title = src->title;
        qs.author = src->author;
        qs.chapter_title = src->chapter_title;
        qs.book_id = src->book_id;
        qs.has_book_id = (src->flags & MOS_READING_CTX_HAS_BOOK_ID) != 0;
        qs.has_chapter = (src->flags & MOS_READING_CTX_HAS_CHAPTER) != 0;
        qs.has_page = (src->flags & MOS_READING_CTX_HAS_PAGE) != 0;
        qs.chapter_index = qs.has_chapter ? src->chapter_index : -1;
        qs.page = qs.has_page ? src->page : -1;
        qs.truncated = (src->flags & MOS_READING_CTX_TRUNCATED) != 0;
        qs.quote_truncated = g_intent_quote_truncated;
    }
    g_capture_has_block = false;
    g_capture_block_len = 0;
    if (!g_intent_quote_truncated &&
        notes_build_blockquote(&qs, g_block_buf, sizeof(g_block_buf), &g_capture_block_len)) {
        g_capture_has_block = true;
    }
    BuildCaptureRows();
    ShowView(VIEW_CAPTURE);
    SetStatus(g_intent_quote_truncated ? "Quote truncated by the reader; nothing inserted."
                                       : "Choose Insert or Cancel.");
}

static void CaptureInsert(void) {
    if (!g_capture_has_block) {
        SetStatus("Nothing to insert.");
        return;
    }
    const char* body = g_body != NULL ? A->get_text(H, g_body) : "";
    if (!notes_copy(g_work_buf, sizeof(g_work_buf), body != NULL ? body : "")) {
        SetStatus("The note text is too long to add a quote.");
        return;
    }
    if (!notes_append_block(g_work_buf, sizeof(g_work_buf), g_block_buf, NULL)) {
        SetStatus("The note is too long for this quote; nothing was inserted.");
        return;
    }
    SetFieldText(g_body, g_work_buf);
    g_dirty = true;
    char msg[160];
    save_result_t sr = SaveCurrent(msg, sizeof(msg));
    ShowView(VIEW_EDIT);
    if (sr == SAVE_OK) {
        SetStatus("Quote inserted and saved.");
        FinishIntent(MOS_INTENT_OUTCOME_OK);
    } else {
        SetStatus(msg);
        FinishIntent(MOS_INTENT_OUTCOME_FAILED);
    }
}

static void CaptureCancel(void) {
    FinishIntent(MOS_INTENT_OUTCOME_CANCELLED);
    ShowView(VIEW_EDIT);
    SetStatus("Quote not inserted.");
}

/* -------------------------------------------------------------- intents */

static bool IntentsReady(void) {
    return (A->caps & MOS_CAP_INTENTS) != 0 && MOS_HAS_FIELD(A, intent_finish) &&
           A->intent_status != NULL && A->intent_take != NULL && A->intent_finish != NULL;
}

static void FinishIntent(uint32_t outcome) {
    if (g_intent_id != 0) {
        if (IntentsReady()) {
            A->intent_finish(H, g_intent_id, outcome);
        }
        g_intent_id = 0;
    }
    g_deferred = false;
}

static uint32_t OutcomeForRead(read_result_t rr) {
    switch (rr) {
        case READ_OK:
            return MOS_INTENT_OUTCOME_OK;
        case READ_DENIED:
            return MOS_INTENT_OUTCOME_DENIED;
        case READ_INVALID:
            return MOS_INTENT_OUTCOME_INVALID;
        default:
            return MOS_INTENT_OUTCOME_FAILED;
    }
}

static void HandleIntent(const mos_intent_t* in) {
    if (in->version != MOS_INTENT_VERSION || in->struct_size != (uint32_t)sizeof(mos_intent_t)) {
        FinishIntent(MOS_INTENT_OUTCOME_INVALID);
        return;
    }
    if (!FieldTerminated(in->date, sizeof(in->date)) ||
        !FieldTerminated(in->path, sizeof(in->path)) ||
        !FieldTerminated(in->quote, sizeof(in->quote))) {
        SetStatus("The intent payload is malformed.");
        FinishIntent(MOS_INTENT_OUTCOME_INVALID);
        return;
    }
    bool wants_capture = in->quote[0] != '\0' ||
                         (in->flags & MOS_INTENT_FLAG_HAS_SOURCE) != 0;
    bool edit_note = in->action == MOS_INTENT_EDIT_NOTE;
    bool edit_daily = in->action == MOS_INTENT_EDIT_DAILY_NOTE;
    uint32_t allowed_flags = MOS_INTENT_FLAG_HAS_SOURCE;
    if (edit_note) {
        allowed_flags |= MOS_INTENT_FLAG_CREATE_NEW | MOS_INTENT_FLAG_RETURN_TO_ORIGIN;
    } else if (edit_daily) {
        allowed_flags |= MOS_INTENT_FLAG_RETURN_TO_ORIGIN;
    }
    if ((in->flags & ~allowed_flags) != 0) {
        SetStatus("The intent flags are not valid for this action.");
        FinishIntent(MOS_INTENT_OUTCOME_INVALID);
        return;
    }
    if (in->action == MOS_INTENT_OPEN_DAILY_NOTE) {
        if (!notes_date_valid(in->date)) {
            SetStatus("Invalid daily note date in the request.");
            FinishIntent(MOS_INTENT_OUTCOME_INVALID);
            return;
        }
        char msg[160];
        read_result_t rr = OpenDailyNote(in->date, msg, sizeof(msg));
        if (rr != READ_OK) {
            SetStatus(msg);
            FinishIntent(OutcomeForRead(rr));
            return;
        }
        if (wants_capture) {
            PrepareCapture(in);
            return;
        }
        SetEditorStatus("Daily note opened.");
        FinishIntent(MOS_INTENT_OUTCOME_OK);
        return;
    }
    if (in->action == MOS_INTENT_OPEN_PATH) {
        if (!notes_openable_path(in->path)) {
            SetStatus("The requested path is not a public .md or .txt note.");
            FinishIntent(MOS_INTENT_OUTCOME_INVALID);
            return;
        }
        char msg[160];
        read_result_t rr = OpenExistingNote(in->path, msg, sizeof(msg));
        if (rr != READ_OK) {
            SetStatus(msg);
            FinishIntent(OutcomeForRead(rr));
            return;
        }
        if (wants_capture) {
            PrepareCapture(in);
            return;
        }
        SetEditorStatus("Note opened.");
        FinishIntent(MOS_INTENT_OUTCOME_OK);
        return;
    }
    if (edit_note || edit_daily) {
        if ((A->caps & MOS_CAP_INTENT_NOTE_HANDOFF) == 0) {
            SetStatus("This host cannot edit shared notes; nothing was changed.");
            FinishIntent(MOS_INTENT_OUTCOME_UNSUPPORTED);
            return;
        }
        bool return_mode = (in->flags & MOS_INTENT_FLAG_RETURN_TO_ORIGIN) != 0;
        char path[NOTES_PATH_MAX];
        bool create_new = false;
        const char* new_title = "";
        if (edit_note) {
            if (!notes_notebook_path(in->path)) {
                SetStatus("The requested path is not a shared notebook .md note.");
                FinishIntent(MOS_INTENT_OUTCOME_INVALID);
                return;
            }
            notes_copy(path, sizeof(path), in->path);
            create_new = (in->flags & MOS_INTENT_FLAG_CREATE_NEW) != 0;
        } else {
            if (!notes_daily_path(in->date, path, sizeof(path))) {
                SetStatus("Invalid daily note date in the request.");
                FinishIntent(MOS_INTENT_OUTCOME_INVALID);
                return;
            }
            create_new = true;
            new_title = in->date;
        }
        if (return_mode) {
            g_deferred = true;
        }
        char msg[160];
        read_result_t rr = OpenEditTarget(path, create_new, new_title, msg, sizeof(msg));
        if (rr != READ_OK) {
            SetStatus(msg);
            if (return_mode) {
                FinishIntent(MOS_INTENT_OUTCOME_FAILED);
            } else {
                FinishIntent(rr == READ_DENIED ? MOS_INTENT_OUTCOME_DENIED
                             : rr == READ_INVALID ? MOS_INTENT_OUTCOME_INVALID
                             : MOS_INTENT_OUTCOME_FAILED);
            }
            return;
        }
        if (wants_capture) {
            if (g_readonly) {
                SetEditorStatus("Read-only note. Nothing inserted.");
                FinishIntent(MOS_INTENT_OUTCOME_FAILED);
            } else {
                PrepareCapture(in);
            }
            return;
        }
        if (!return_mode) {
            SetEditorStatus(edit_daily ? "Daily note open." : "Note open.");
            FinishIntent(MOS_INTENT_OUTCOME_OK);
        } else if (g_readonly) {
            SetEditorStatus("Editing.");
        } else if (g_note_absent) {
            SetStatus("New note - Save writes it.");
        } else {
            SetStatus("Editing.");
        }
        return;
    }
    FinishIntent(MOS_INTENT_OUTCOME_UNSUPPORTED);
}

static void PollIntent(void) {
    if (g_intent_id != 0 || !IntentsReady()) {
        return;
    }
    mos_intent_result_t res;
    memset(&res, 0, sizeof(res));
    res.struct_size = (uint32_t)sizeof(res);
    res.version = MOS_INTENT_VERSION;
    if (A->intent_status(H, &res, (uint32_t)sizeof(res)) != MOS_OK) {
        return;
    }
    if (res.state != MOS_INTENT_STATE_PENDING || res.request_id == 0 ||
        res.request_id == g_intent_last_id) {
        return;
    }
    bool is_edit_action = res.action == MOS_INTENT_EDIT_NOTE ||
                          res.action == MOS_INTENT_EDIT_DAILY_NOTE;
    if (res.action != MOS_INTENT_OPEN_DAILY_NOTE && res.action != MOS_INTENT_OPEN_PATH &&
        !is_edit_action) {
        return;
    }
    if (is_edit_action && (A->caps & MOS_CAP_INTENT_NOTE_HANDOFF) == 0) {
        return; /* old host: no notebook handoff; do not take the request */
    }
    mos_intent_t payload;
    memset(&payload, 0, sizeof(payload));
    payload.struct_size = (uint32_t)sizeof(payload);
    payload.version = MOS_INTENT_VERSION;
    mos_result_t rc = A->intent_take(H, res.request_id, &payload, (uint32_t)sizeof(payload));
    if (rc != MOS_OK) {
        if (rc == MOS_ERR_DENIED || rc == MOS_ERR_INVALID || rc == MOS_ERR_UNSUPPORTED) {
            g_intent_last_id = res.request_id; /* stale/foreign: never retry this request */
        }
        return;
    }
    g_intent_last_id = res.request_id;
    g_intent_id = res.request_id;
    HandleIntent(&payload);
}

/* ------------------------------------------------------- views/layout */

static void GoList(void) {
    notes_copy(g_note_path, sizeof(g_note_path), "");
    notes_copy(g_note_name, sizeof(g_note_name), "");
    g_dirty = false;
    g_readonly = false;
    g_note_absent = false;
    notes_copy(g_query, sizeof(g_query), "");
    if (g_search != NULL) {
        SetFieldText(g_search, "");
    }
    ShowView(VIEW_LIST);
    RefreshList("");
}

static void StartNewNote(void) {
    notes_copy(g_note_path, sizeof(g_note_path), "");
    notes_copy(g_note_name, sizeof(g_note_name), "");
    g_dirty = false;
    g_readonly = false;
    g_note_absent = false;
    SetFieldText(g_title, "");
    SetFieldText(g_body, "");
    ShowView(VIEW_EDIT);
    SetStatus("New note - Save or Back writes it.");
    if (g_title != NULL) {
        A->focus(H, g_title);
        A->show_keyboard(H, g_title, true);
    }
}

static void OpenToday(void) {
    notes_datetime_t now;
    if (!LocalNow(&now)) {
        SetStatus("Clock not set or local time unavailable; today's note is unavailable.");
        return;
    }
    char date[11];
    notes_sb_t sb;
    notes_sb_init(&sb, date, sizeof(date));
    notes_sb_pad4(&sb, now.year);
    notes_sb_putc(&sb, '-');
    notes_sb_pad2(&sb, now.month);
    notes_sb_putc(&sb, '-');
    notes_sb_pad2(&sb, now.day);
    if (!sb.ok) {
        SetStatus("The local date is not usable.");
        return;
    }
    char msg[160];
    read_result_t rr = OpenDailyNote(date, msg, sizeof(msg));
    if (rr != READ_OK) {
        SetStatus(msg);
        return;
    }
    SetEditorStatus("Daily note open.");
}

static void EditorBack(void) {
    if (g_dirty) {
        char msg[160];
        save_result_t sr = SaveCurrent(msg, sizeof(msg));
        if (sr != SAVE_OK && sr != SAVE_NOTHING) {
            SetStatus(msg);
            if (g_deferred) {
                FinishIntent(MOS_INTENT_OUTCOME_FAILED);
            }
            return;
        }
    }
    if (g_deferred) {
        FinishIntent(MOS_INTENT_OUTCOME_OK);
    }
    GoList();
}

static void EditorCancel(void) {
    if (g_deferred) {
        FinishIntent(MOS_INTENT_OUTCOME_CANCELLED);
    }
    GoList();
}

static void OnButton(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    int index = (int)(intptr_t)context;
    if (g_view == VIEW_LIST) {
        if (index == 0) {
            StartNewNote();
        } else if (index == 1) {
            OpenToday();
        } else if (index == 2) {
            ApplySearch();
        }
    } else if (g_view == VIEW_EDIT) {
        if (index == 0) {
            EditorBack();
        } else if (index == 1) {
            char msg[160];
            save_result_t sr = SaveCurrent(msg, sizeof(msg));
            SetStatus(sr == SAVE_OK ? "Saved" : msg);
            if (g_deferred && sr != SAVE_NOTHING) {
                FinishIntent(sr == SAVE_OK ? MOS_INTENT_OUTCOME_OK
                                           : MOS_INTENT_OUTCOME_FAILED);
            }
        } else if (index == 2) {
            EditorCancel();
        } else if (index == 3) {
            ShowAnnot();
        }
    } else if (g_view == VIEW_CAPTURE) {
        if (index == 0) {
            CaptureInsert();
        } else if (index == 1) {
            CaptureCancel();
        }
    } else if (g_view == VIEW_ANNOT) {
        if (index == 0) {
            ShowView(VIEW_EDIT);
            SetStatus(g_dirty ? "Unsaved changes" : "Editing");
        }
    }
}

static void OnField(void* widget, mos_event_t event, void* data, void* context) {
    (void)data;
    (void)context;
    if (widget == g_search) {
        if (event == MOS_EVENT_SUBMIT) {
            ApplySearch();
        }
        return;
    }
    if (widget != g_title && widget != g_body) {
        return;
    }
    if (g_view != VIEW_EDIT || g_suppress_changes) {
        return;
    }
    if (event == MOS_EVENT_CHANGED) {
        if (!g_dirty) {
            g_dirty = true;
            SetStatus("Unsaved changes");
        }
    } else if (event == MOS_EVENT_SUBMIT) {
        char msg[160];
        save_result_t sr = SaveCurrent(msg, sizeof(msg));
        SetStatus(sr == SAVE_OK ? "Saved" : msg);
        if (g_deferred && sr != SAVE_NOTHING) {
            FinishIntent(sr == SAVE_OK ? MOS_INTENT_OUTCOME_OK
                                       : MOS_INTENT_OUTCOME_FAILED);
        }
    }
}

static void OnListClick(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if (event != MOS_EVENT_CLICK || data == NULL || g_view != VIEW_LIST) {
        return;
    }
    int32_t row = *(const int32_t*)data;
    if (row < 0 || row >= g_row_count || row >= NOTES_MAX_NOTES) {
        return;
    }
    char msg[160];
    read_result_t rr = OpenExistingNote(g_row_paths[row], msg, sizeof(msg));
    if (rr != READ_OK) {
        SetStatus(msg);
    } else {
        SetEditorStatus("Editing.");
    }
}

static void ShowView(int view) {
    g_view = view;
    int w = A->width;
    int h = A->height;
    int m = 16;
    int gap = 12;
    int safe_w = w - 2 * m;
    if (safe_w < 40) {
        safe_w = 40;
    }
    /* Every widget (including hidden ones) keeps a valid rectangle. */
    Rect(g_header, m, m, safe_w, 30);
    Rect(g_status_label, m, m + 34, safe_w, 22);
    Rect(g_list, m, m + 64, safe_w, 60);
    Rect(g_search, m, m + 64, safe_w, 48);
    Rect(g_title, m, m + 64, safe_w, 48);
    Rect(g_body, m, m + 120, safe_w, 60);
    for (int i = 0; i < 4; ++i) {
        Rect(g_btn[i], m, m + 120, 40 < safe_w ? 40 : safe_w, 52);
    }

    Show(g_header, true);
    Show(g_status_label, true);
    if (view == VIEW_LIST) {
        int y = m;
        Rect(g_header, m, y, safe_w, 32);
        y += 32 + 4;
        Rect(g_status_label, m, y, safe_w, 22);
        y += 22 + 6;
        const int search_btn_w = 104;
        Rect(g_search, m, y, safe_w - search_btn_w - gap, 48);
        Rect(g_btn[2], w - m - search_btn_w, y, search_btn_w, 48);
        y += 48 + gap;
        int half = (safe_w - gap) / 2;
        Rect(g_btn[0], m, y, half, 52);
        Rect(g_btn[1], m + half + gap, y, half, 52);
        y += 52 + gap;
        int list_h = h - m - y;
        if (list_h < 40) {
            list_h = 40;
        }
        Rect(g_list, m, y, safe_w, list_h);
        Show(g_list, true);
        Show(g_search, true);
        Show(g_title, false);
        Show(g_body, false);
        Show(g_btn[0], true);
        Show(g_btn[1], true);
        Show(g_btn[2], true);
        Show(g_btn[3], false);
        Label(g_header, "Notes");
        Label(g_btn[0], "New");
        Label(g_btn[1], "Today");
        Label(g_btn[2], "Search");
    } else if (view == VIEW_EDIT) {
        int y = m;
        Rect(g_header, m, y, safe_w, 30);
        y += 30 + 4;
        Rect(g_status_label, m, y, safe_w, 22);
        y += 22 + 6;
        Rect(g_title, m, y, safe_w, 48);
        y += 48 + gap;
        int by = h - m - 52;
        int body_h = by - gap - y;
        if (body_h < 40) {
            body_h = 40;
        }
        Rect(g_body, m, y, safe_w, body_h);
        int bw = (safe_w - 3 * gap) / 4;
        Rect(g_btn[0], m, by, bw, 52);
        Rect(g_btn[1], m + (bw + gap), by, bw, 52);
        Rect(g_btn[2], m + 2 * (bw + gap), by, bw, 52);
        Rect(g_btn[3], m + 3 * (bw + gap), by, bw, 52);
        Show(g_list, false);
        Show(g_search, false);
        Show(g_title, true);
        Show(g_body, true);
        Show(g_btn[0], true);
        Show(g_btn[1], true);
        Show(g_btn[2], true);
        Show(g_btn[3], true);
        Label(g_header, g_note_name[0] != '\0' ? g_note_name : "New note");
        Label(g_btn[0], "Back");
        Label(g_btn[1], "Save");
        Label(g_btn[2], "Cancel");
        Label(g_btn[3], "Links");
    } else if (view == VIEW_CAPTURE || view == VIEW_ANNOT) {
        int y = m;
        Rect(g_header, m, y, safe_w, 30);
        y += 30 + 4;
        Rect(g_status_label, m, y, safe_w, 22);
        y += 22 + 6;
        int by = h - m - 52;
        int list_h = by - gap - y;
        if (list_h < 40) {
            list_h = 40;
        }
        Rect(g_list, m, y, safe_w, list_h);
        int bw = (safe_w - gap) / 2;
        Rect(g_btn[0], m, by, bw, 52);
        Rect(g_btn[1], m + bw + gap, by, bw, 52);
        Show(g_list, true);
        Show(g_search, false);
        Show(g_title, false);
        Show(g_body, false);
        Show(g_btn[0], true);
        Show(g_btn[1], view == VIEW_CAPTURE);
        Show(g_btn[2], false);
        Show(g_btn[3], false);
        if (view == VIEW_CAPTURE) {
            Label(g_header, "Quote");
            Label(g_btn[0], "Insert");
            Label(g_btn[1], "Cancel");
        } else {
            Label(g_header, "Quotes & links");
            Label(g_btn[0], "Back");
        }
    }
}

static void CreateUi(void) {
    g_root = A->root(H);
    mos_rect_t r;
    r.x = 0;
    r.y = 0;
    r.w = 10;
    r.h = 10;

    mos_style_t header_style;
    memset(&header_style, 0, sizeof(header_style));
    header_style.font_size = 28;
    header_style.radius = -1;
    mos_style_t status_style;
    memset(&status_style, 0, sizeof(status_style));
    status_style.font_size = 16;
    status_style.radius = -1;
    mos_style_t text_style;
    memset(&text_style, 0, sizeof(text_style));
    text_style.font_size = 24;
    text_style.radius = -1;

    g_header = A->label(H, g_root, r, "Notes");
    if (g_header != NULL) {
        A->set_style(H, g_header, &header_style);
    }
    g_status_label = A->label(H, g_root, r, "");
    if (g_status_label != NULL) {
        A->set_style(H, g_status_label, &status_style);
    }
    g_list = A->list(H, g_root, r, OnListClick, NULL);
    g_search = A->text_area(H, g_root, r, "", NOTES_SEARCH_MAX, OnField, NULL);
    g_title = A->text_area(H, g_root, r, "", NOTES_TITLE_MAX, OnField, NULL);
    if (g_search != NULL) {
        A->set_style(H, g_search, &text_style);
    }
    if (g_title != NULL) {
        A->set_style(H, g_title, &text_style);
    }
    g_body = NULL;
    if (MOS_HAS_FIELD(A, text_area_ex) && A->text_area_ex != NULL) {
        g_body = A->text_area_ex(H, g_root, r, "", NOTES_BODY_MAX,
                                 MOS_TEXT_MULTILINE | MOS_TEXT_WRAP, OnField, NULL);
    }
    if (g_body == NULL) {
        g_body = A->text_area(H, g_root, r, "", NOTES_BODY_MAX, OnField, NULL);
    }
    if (g_body != NULL) {
        A->set_style(H, g_body, &text_style);
    }
    for (int i = 0; i < 4; ++i) {
        g_btn[i] = A->button(H, g_root, r, "", OnButton, (void*)(intptr_t)i);
    }
}

/* ----------------------------------------------------------- lifecycle */

int mos_app_main(int argc, char** argv) {
    if (argc != 1 || argv == NULL || argv[0] == NULL) {
        return 1;
    }
    A = (const struct mos_api*)argv[0];
    if (A->abi_version != 2 ||
        (A->caps & (MOS_CAP_UI | MOS_CAP_FONTS)) != (MOS_CAP_UI | MOS_CAP_FONTS)) {
        return 2;
    }
    H = A->host_context;
    CreateUi();
    ShowView(VIEW_LIST);
    if (!StorageReady()) {
        RowsClear();
        RowAddText("Storage is not available on this host.");
        SetStatus("Storage unavailable.");
    } else {
        RefreshList("");
        PollIntent();
    }
    return 0;
}

void mos_app_pause(void* host) {
    (void)host;
    if (A == NULL) {
        return;
    }
    if ((g_view == VIEW_EDIT || g_view == VIEW_ANNOT) && g_dirty) {
        char msg[160];
        save_result_t sr = SaveCurrent(msg, sizeof(msg));
        if (sr == SAVE_OK) {
            SetStatus("Saved");
        } else {
            SetStatus(msg);
        }
        if (g_deferred) {
            FinishIntent(sr == SAVE_OK ? MOS_INTENT_OUTCOME_OK
                                       : MOS_INTENT_OUTCOME_FAILED);
        }
    } else if (g_deferred) {
        FinishIntent(MOS_INTENT_OUTCOME_CANCELLED);
    }
}

void mos_app_resume(void* host) {
    (void)host;
    if (A == NULL) {
        return;
    }
    PollIntent();
}
