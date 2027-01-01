/*
 * Vault — an Obsidian-style notes reader for Mos.
 *
 * The folder is the model: plain Markdown with [[wiki links]], #tags,
 * backlinks and full-text search, all offline on the SD card. The index and
 * the "recently opened" list live outside the vault (index/, state/), so the
 * vault can be copied to a PC and opened in Obsidian unchanged.
 *
 * Screens
 *   browse   folders, recent notes, tags, search, daily note
 *   note     paginated Markdown subset, link taps, page turns
 *   links    outgoing links and backlinks for one note
 *   info     what the vault is and its limits
 *
 * E-ink: one canvas clear/commit per page turn (FULL on a new view, FAST on a
 * turn, CLEAN every ten), one commit per scan-progress step. No timers, no
 * animation, no network. v1 never writes inside vault/.
 */
#include "mos_api.h"

#include <string.h>
#include <stdio.h>

#include "vault.h"
#include "vault_index.h"
#include "vault_md.h"
#include "vault_render.h"
#include "vault_state.h"
#include "vault_util.h"

#define MARGIN 28
#define FONT_TITLE 34
#define FONT_UI 22
#define FONT_SMALL 16
#define FONT_MICRO 14

#define HEADER_H 92
#define FOOTER_H 126
#define CANVAS_FOOT 26
#define BROWSE_MODES_Y 82
#define BROWSE_LIST_Y 142
#define BROWSE_FOOTER_H 78
#define CLEAN_EVERY 10
#define MAX_WIDGETS 200
#define MAX_ROWS 240
#define HISTORY_MAX 12

enum { SCR_BROWSE = 0, SCR_SEARCH, SCR_NOTE, SCR_LINKS, SCR_INFO, SCR_MESSAGE, SCR_LEGACY };
enum { MODE_FOLDERS = 0, MODE_RECENT, MODE_TAGS, MODE_TAG };
enum { VAULT_OK = 0, VAULT_NO_STORAGE, VAULT_MISSING };

enum { ROW_NONE = 0, ROW_NOTE, ROW_DIR, ROW_UP, ROW_TAG, ROW_BROKEN, ROW_HEADER };

typedef struct {
    uint8_t kind;
    uint8_t extra;      /* search match field: 0 body, 1 tag, 2 title */
    int32_t note;       /* note id, or tag id for ROW_TAG */
    char arg[V_PATH_MAX];   /* folder path, missing target, or header text */
} v_row_t;

typedef struct {
    uint16_t note;
    uint16_t page;
} v_hist_t;

static const struct mos_api* A;
static void* H;
static void* ROOT;
static int32_t W;
static int32_t HGT;

static v_fonts_t g_fonts;
static const void* g_font_small;   /* 16 px, canvas footer text */

static void* g_widgets[MAX_WIDGETS];
static int32_t g_widget_count;
static void* g_canvas;
static void* g_search_list;
static void* g_search_status;
static void* g_progress_canvas;

static v_index_t g_index;
static v_doc_t g_doc;
static v_layout_t g_layout;
static char g_note_buf[V_NOTE_BODY_MAX + 1];

static int32_t g_vault_state = VAULT_OK;
static int32_t g_screen = SCR_BROWSE;
static int32_t g_mode = MODE_FOLDERS;
static int32_t g_note = -1;
static uint32_t g_intent_request = 0;
static bool g_intent_pending = false;
static int32_t g_page;
static int32_t g_turns;
static int32_t g_sel_tag = -1;
static char g_dir[V_PATH_MAX];
static char g_query[128];
static char g_recent[V_RECENT_MAX][V_PATH_MAX];
static int32_t g_recent_count;
static v_hit_t g_search_hits[200];
static int32_t g_hit_count;

static v_row_t g_rows[MAX_ROWS];
static int32_t g_row_count;

static v_hist_t g_history[HISTORY_MAX];
static int32_t g_history_count;

static char g_msg_title[64];
static char g_msg_lines[6][160];
static int32_t g_msg_count;

static char g_subdirs[64][V_NAME_MAX];

/* ------------------------------------------------------------- plumbing */

static void Track(void* widget) {
    if (widget != NULL && g_widget_count < MAX_WIDGETS) {
        g_widgets[g_widget_count++] = widget;
    }
}

static void DestroyWidgets(void) {
    if (A != NULL && A->destroy != NULL) {
        for (int32_t i = g_widget_count - 1; i >= 0; --i) {
            A->destroy(H, g_widgets[i]);
        }
    }
    g_widget_count = 0;
    g_canvas = NULL;
    g_search_list = NULL;
    g_search_status = NULL;
}

static void Refresh(uint32_t mode) {
    if (A != NULL && MOS_HAS_FIELD(A, display_refresh) && A->display_refresh != NULL) {
        A->display_refresh(H, mode);
    }
}

static void Toast(const char* text) {
    if (A != NULL && A->toast != NULL && text != NULL) {
        A->toast(H, text);
    }
}

static void StyleText(void* widget, int32_t size, mos_align_t align, bool filled) {
    mos_style_t style;
    if (widget == NULL || A == NULL || A->set_style == NULL) {
        return;
    }
    style.font_size = size;
    style.align = align;
    style.radius = -1;
    style.border = 0;
    style.filled = filled;
    A->set_style(H, widget, &style);
}

static void* LabelAt(int32_t x, int32_t y, int32_t w, int32_t h, const char* text, int32_t font) {
    mos_rect_t rect = {x, y, w, h};
    void* label = A->label != NULL ? A->label(H, ROOT, rect, text) : NULL;
    StyleText(label, font, MOS_ALIGN_LEFT, false);
    Track(label);
    return label;
}

static void* ButtonAt(int32_t x, int32_t y, int32_t w, int32_t h, const char* text, mos_event_cb cb,
                      bool filled) {
    mos_rect_t rect = {x, y, w, h};
    void* button = A->button != NULL ? A->button(H, ROOT, rect, text, cb, NULL) : NULL;
    StyleText(button, FONT_UI, MOS_ALIGN_CENTER, filled);
    Track(button);
    return button;
}

static void TextAt(int32_t y, const char* text, int32_t font) {
    LabelAt(MARGIN, y, W - 2 * MARGIN, font + 8, text, font);
}

static int32_t BodyWidth(void) {
    return W - 2 * MARGIN;
}

static int32_t CanvasHeight(void) {
    return HGT - HEADER_H - FOOTER_H;
}

static int32_t BodyHeight(void) {
    int32_t h = CanvasHeight() - CANVAS_FOOT;
    return h > 40 ? h : 40;
}

/* --------------------------------------------------------------- fonts */

static bool FindMonoFamily(char* out, int32_t cap) {
    if (A->font_count == NULL || A->font_name == NULL) {
        return false;
    }
    int32_t count = A->font_count(H);
    for (int32_t i = 0; i < count; ++i) {
        const char* name = A->font_name(H, i);
        if (name != NULL && (v_ci_contains(name, "mono") || v_ci_contains(name, "courier") ||
                             v_ci_contains(name, "code"))) {
            v_copy(out, cap, name);
            return true;
        }
    }
    return false;
}

static void LoadFonts(void) {
    char mono[48];
    mono[0] = '\0';
    if (A->font_load == NULL) {
        return;
    }
    g_fonts.f[V_FONT_H1] = A->font_load(H, NULL, 46);
    g_fonts.f[V_FONT_H2] = A->font_load(H, NULL, 38);
    g_fonts.f[V_FONT_H3] = A->font_load(H, NULL, 32);
    g_fonts.f[V_FONT_BODY] = A->font_load(H, NULL, 30);
    g_fonts.f[V_FONT_SMALL] = A->font_load(H, NULL, 22);
    if (FindMonoFamily(mono, (int32_t)sizeof(mono))) {
        g_fonts.f[V_FONT_MONO] = A->font_load(H, mono, 22);
    }
    if (g_fonts.f[V_FONT_MONO] == NULL) {
        g_fonts.f[V_FONT_MONO] = A->font_load(H, NULL, 22);
    }
    g_font_small = A->font_load(H, NULL, FONT_SMALL);
}

/* --------------------------------------------------------------- index */

static void ProgressPaint(int32_t done, int32_t total, const char* line, uint32_t mode) {
    char count[64];
    if (g_progress_canvas == NULL || A->canvas_clear == NULL || A->canvas_text == NULL) {
        return;
    }
    A->canvas_clear(H, g_progress_canvas, 255);
    A->canvas_text(H, g_progress_canvas, g_fonts.f[V_FONT_H2], MARGIN, 180, "Indexing vault", 0);
    A->canvas_text(H, g_progress_canvas, g_fonts.f[V_FONT_SMALL], MARGIN, 250, line, 0);
    count[0] = '\0';
    v_append_uint(count, (int32_t)sizeof(count), done > 0 ? (uint32_t)done : 0);
    if (total > 0) {
        v_append(count, (int32_t)sizeof(count), " / ");
        v_append_uint(count, (int32_t)sizeof(count), (uint32_t)total);
    }
    v_append(count, (int32_t)sizeof(count), " notes");
    A->canvas_text(H, g_progress_canvas, g_font_small, MARGIN, 310, count, 0);

    int32_t bar_w = W - 2 * MARGIN;
    mos_rect_t frame = {MARGIN, 356, bar_w, 10};
    if (A->canvas_rect != NULL) {
        A->canvas_rect(H, g_progress_canvas, frame, 0, 1, false);
        int32_t fill = total > 0 ? (bar_w * done) / total : 0;
        if (fill > 2) {
            mos_rect_t bar = {MARGIN + 1, 357, fill - 2, 8};
            A->canvas_rect(H, g_progress_canvas, bar, 0, 0, true);
        }
    }
    A->canvas_text(H, g_progress_canvas, g_font_small, MARGIN, 400,
                   "The vault stays untouched; only index/vault.idx is written.", 0);
    A->canvas_text(H, g_progress_canvas, g_font_small, MARGIN, 432,
                   "This reads each .md file once. No network, no background task.", 0);
    Refresh(mode);
    if (A->canvas_commit != NULL) {
        A->canvas_commit(H, g_progress_canvas);
    }
}

static void ProgressCb(void* context, int32_t done, int32_t total) {
    char line[80];
    (void)context;
    line[0] = '\0';
    v_append(line, (int32_t)sizeof(line), "Reading notes");
    ProgressPaint(done, total, line, MOS_REFRESH_FAST);
}

static void VaultScan(uint64_t hash, int32_t files) {
    bool progress = (A->caps & MOS_CAP_CANVAS) != 0 && A->canvas != NULL && A->canvas_clear != NULL &&
                    A->canvas_text != NULL && A->canvas_commit != NULL;
    if (progress) {
        mos_rect_t rect = {0, 0, W, HGT};
        g_progress_canvas = A->canvas(H, ROOT, rect, NULL, NULL);
        ProgressPaint(0, files, "Reading folder listing", MOS_REFRESH_FULL);
    }
    int32_t rc = v_index_scan(A, H, &g_index, hash, progress ? ProgressCb : NULL, NULL, files);
    if (g_progress_canvas != NULL) {
        A->destroy(H, g_progress_canvas);
        g_progress_canvas = NULL;
    }
    if (rc == MOS_OK) {
        (void)v_index_save(A, H, &g_index);
    } else if (rc == MOS_ERR_UNSUPPORTED) {
        g_vault_state = VAULT_NO_STORAGE;
    } else {
        g_vault_state = VAULT_MISSING;
    }
}

static void VaultRescan(bool force) {
    uint64_t hash = 0;
    int32_t files = 0;
    bool truncated = false;
    g_vault_state = VAULT_OK;
    if (A->dir_list == NULL || (A->caps & MOS_CAP_STORAGE) == 0) {
        g_vault_state = VAULT_NO_STORAGE;
        memset(&g_index, 0, sizeof(g_index));
        return;
    }
    int32_t rc = v_index_fingerprint(A, H, &hash, &files, &truncated);
    if (rc != MOS_OK) {
        g_vault_state = rc == MOS_ERR_UNSUPPORTED ? VAULT_NO_STORAGE : VAULT_MISSING;
        memset(&g_index, 0, sizeof(g_index));
        return;
    }
    if (!force && v_index_load(A, H, &g_index) == MOS_OK && g_index.listing_hash == hash) {
        return;
    }
    VaultScan(hash, files);
}

static void ReloadRecent(void) {
    g_recent_count = v_state_recent_load(A, H, g_recent, V_RECENT_MAX);
}

/* --------------------------------------------------------------- rows */

static void AddRow(uint8_t kind, int32_t note, const char* arg, uint8_t extra) {
    v_row_t* row;
    if (g_row_count >= MAX_ROWS) {
        return;
    }
    row = &g_rows[g_row_count++];
    memset(row, 0, sizeof(*row));
    row->kind = kind;
    row->note = note;
    row->extra = extra;
    if (arg != NULL) {
        v_copy(row->arg, V_PATH_MAX, arg);
    }
}

static void AddNoteRows(int32_t* ids, int32_t count) {
    /* ids already sorted by title by the caller */
    for (int32_t i = 0; i < count && g_row_count < MAX_ROWS; ++i) {
        AddRow(ROW_NOTE, ids[i], NULL, 0);
    }
}

static void SortNoteIds(int32_t* ids, int32_t count) {
    for (int32_t a = 1; a < count; ++a) {
        int32_t hold = ids[a];
        int32_t b = a - 1;
        while (b >= 0) {
            int32_t cmp = v_ci_cmp(g_index.notes[ids[b]].title, g_index.notes[hold].title);
            if (cmp == 0) {
                cmp = v_ci_cmp(g_index.notes[ids[b]].path, g_index.notes[hold].path);
            }
            if (cmp <= 0) {
                break;
            }
            ids[b + 1] = ids[b];
            --b;
        }
        ids[b + 1] = hold;
    }
}

static bool NoteInDir(const v_note_t* note, const char* dir) {
    char parent[V_PATH_MAX];
    v_dirname(note->path, parent, (int32_t)sizeof(parent));
    if (dir == NULL || dir[0] == '\0') {
        return parent[0] == '\0';
    }
    return v_ci_cmp(parent, dir) == 0;
}

static int32_t CountNotesUnder(const char* dir) {
    int32_t count = 0;
    int32_t dl = v_len(dir);
    for (int32_t i = 0; i < g_index.note_count; ++i) {
        if (dl == 0) {
            ++count;
        } else if (v_ci_cmp(g_index.notes[i].path, dir) != 0) {
            const char* p = g_index.notes[i].path;
            if (v_ci_has_prefix(p, dir) && p[dl] == '/') {
                ++count;
            }
        }
    }
    return count;
}

static void BuildFolderRows(const char* dir) {
    static int32_t ids[256];
    int32_t count = 0;
    int32_t sub_count = 0;

    g_row_count = 0;
    if (dir[0] != '\0') {
        AddRow(ROW_UP, -1, NULL, 0);
    }
    /* subfolders, unique first segment */
    int32_t prefix = v_len(dir);
    for (int32_t i = 0; i < g_index.note_count; ++i) {
        const char* path = g_index.notes[i].path;
        if (prefix > 0) {
            if (!v_ci_has_prefix(path, dir) || path[prefix] != '/') {
                continue;
            }
        }
        const char* rest = path + (prefix > 0 ? prefix + 1 : 0);
        const char* slash = NULL;
        for (const char* p = rest; *p != '\0'; ++p) {
            if (*p == '/') {
                slash = p;
                break;
            }
        }
        if (slash == NULL) {
            continue;
        }
        int32_t n = (int32_t)(slash - rest);
        if (n <= 0 || n >= V_NAME_MAX) {
            continue;
        }
        char name[V_NAME_MAX];
        for (int32_t k = 0; k < n; ++k) {
            name[k] = rest[k];
        }
        name[n] = '\0';
        bool seen = false;
        for (int32_t k = 0; k < sub_count; ++k) {
            if (v_ci_cmp(g_subdirs[k], name) == 0) {
                seen = true;
                break;
            }
        }
        if (!seen && sub_count < 64) {
            v_copy(g_subdirs[sub_count++], V_NAME_MAX, name);
        }
    }
    for (int32_t a = 1; a < sub_count; ++a) {
        char hold[V_NAME_MAX];
        int32_t b = a - 1;
        v_copy(hold, V_NAME_MAX, g_subdirs[a]);
        while (b >= 0 && v_ci_cmp(g_subdirs[b], hold) > 0) {
            v_copy(g_subdirs[b + 1], V_NAME_MAX, g_subdirs[b]);
            --b;
        }
        v_copy(g_subdirs[b + 1], V_NAME_MAX, hold);
    }
    for (int32_t i = 0; i < sub_count; ++i) {
        char child[V_PATH_MAX];
        v_copy(child, (int32_t)sizeof(child), dir);
        v_append(child, (int32_t)sizeof(child), dir[0] != '\0' ? "/" : "");
        v_append(child, (int32_t)sizeof(child), g_subdirs[i]);
        AddRow(ROW_DIR, -1, child, 0);
    }

    for (int32_t i = 0; i < g_index.note_count && count < 256; ++i) {
        if (NoteInDir(&g_index.notes[i], dir)) {
            ids[count++] = i;
        }
    }
    SortNoteIds(ids, count);
    AddNoteRows(ids, count);
}

static void BuildRecentRows(void) {
    static int32_t ids[256];
    int32_t count = 0;
    bool seen[V_MAX_NOTES];
    memset(seen, 0, sizeof(seen));

    g_row_count = 0;
    for (int32_t i = 0; i < g_recent_count; ++i) {
        int32_t id = v_index_find_path(&g_index, g_recent[i]);
        if (id >= 0 && !seen[id]) {
            seen[id] = true;
            AddRow(ROW_NOTE, id, NULL, 0);
        }
    }
    for (int32_t i = 0; i < g_index.note_count && count < 256; ++i) {
        if (!seen[i]) {
            ids[count++] = i;
        }
    }
    SortNoteIds(ids, count);
    AddNoteRows(ids, count);
}

static void BuildTagRows(void) {
    static int32_t tags[256];
    int32_t count = v_index_tags_sorted(&g_index, tags, 256);
    g_row_count = 0;
    for (int32_t i = 0; i < count; ++i) {
        AddRow(ROW_TAG, tags[i], NULL, 0);
    }
}

static bool NoteHasTagId(int32_t note, int32_t tag) {
    const v_note_t* n = &g_index.notes[note];
    for (int32_t i = 0; i < n->tag_count && i < V_TAGS_PER_NOTE; ++i) {
        if (g_index.note_tags[note][i] == (uint16_t)tag) {
            return true;
        }
    }
    return false;
}

static void BuildTagNoteRows(int32_t tag) {
    static int32_t ids[256];
    int32_t count = 0;
    g_row_count = 0;
    for (int32_t i = 0; i < g_index.note_count && count < 256; ++i) {
        if (NoteHasTagId(i, tag)) {
            ids[count++] = i;
        }
    }
    SortNoteIds(ids, count);
    AddNoteRows(ids, count);
}

static void NoteSubtitle(int32_t id, char* out, int32_t cap) {
    const v_note_t* note = &g_index.notes[id];
    char size[16];
    char dir[V_PATH_MAX];
    out[0] = '\0';
    v_dirname(note->path, dir, (int32_t)sizeof(dir));
    if (dir[0] != '\0') {
        v_append(out, cap, dir);
        v_append(out, cap, " - ");
    }
    v_format_size(note->bytes, size, (int32_t)sizeof(size));
    v_append(out, cap, size);
    if ((note->flags & V_NOTE_UNREADABLE) != 0) {
        v_append(out, cap, " - unreadable");
    } else if ((note->flags & V_NOTE_LARGE) != 0) {
        v_append(out, cap, " - too large to index");
    }
    if (note->tag_count > 0) {
        v_append(out, cap, " - #");
        v_append(out, cap, g_index.tags[g_index.note_tags[id][0]]);
        if (note->tag_count > 1) {
            v_append(out, cap, " +");
            v_append_int(out, cap, note->tag_count - 1);
        }
    }
}

static void RowText(int32_t index, char* out, int32_t cap) {
    v_row_t* row;
    char title[96];
    if (index < 0 || index >= g_row_count) {
        out[0] = '\0';
        return;
    }
    row = &g_rows[index];
    out[0] = '\0';
    switch (row->kind) {
        case ROW_NOTE: {
            const v_note_t* note = &g_index.notes[row->note];
            v_clip(note->title, title, (int32_t)sizeof(title), 42);
            v_append(out, cap, title);
            v_append(out, cap, "\n");
            if (g_screen == SCR_SEARCH) {
                v_append(out, cap, row->extra == 2 ? "title match - " : row->extra == 1 ? "tag match - "
                                                                                       : "text match - ");
            }
            NoteSubtitle(row->note, title, (int32_t)sizeof(title));
            v_append(out, cap, title);
            break;
        }
        case ROW_DIR: {
            const char* name = v_basename(row->arg);
            int32_t count = CountNotesUnder(row->arg);
            v_append(out, cap, name);
            v_append(out, cap, "/\n");
            v_append_int(out, cap, count);
            v_append(out, cap, count == 1 ? " note" : " notes");
            break;
        }
        case ROW_UP:
            v_append(out, cap, "..\nUp one folder");
            break;
        case ROW_TAG:
            v_append(out, cap, "#");
            v_append(out, cap, g_index.tags[row->note]);
            v_append(out, cap, "\n");
            v_append_int(out, cap, g_index.tag_use[row->note]);
            v_append(out, cap, g_index.tag_use[row->note] == 1 ? " note" : " notes");
            break;
        case ROW_BROKEN:
            v_append(out, cap, "Missing note\n");
            v_clip(row->arg, title, (int32_t)sizeof(title), 40);
            v_append(out, cap, title);
            break;
        case ROW_HEADER:
            v_append(out, cap, row->arg);
            break;
        default:
            break;
    }
}

/* ----------------------------------------------------------- navigation */

static void ShowBrowse(void);
static void ShowSearch(void);
static void ShowNoteScreen(void);
static void ShowLinks(void);
static void ShowInfo(void);
static void ShowMessageScreen(void);
static void OpenNoteAt(int32_t id, int32_t page, bool reset_history);

static void OnListClick(void* widget, mos_event_t event, void* data, void* context) {
    int32_t index;
    v_row_t* row;
    (void)widget;
    (void)context;
    if (event != MOS_EVENT_CLICK || data == NULL) {
        return;
    }
    index = *(const int32_t*)data;
    if (index < 0 || index >= g_row_count) {
        return;
    }
    row = &g_rows[index];
    switch (row->kind) {
        case ROW_NOTE:
            if (g_screen == SCR_LINKS && g_note >= 0 && g_history_count < HISTORY_MAX) {
                g_history[g_history_count].note = (uint16_t)g_note;
                g_history[g_history_count].page = (uint16_t)g_page;
                ++g_history_count;
            }
            OpenNoteAt(row->note, 0, g_screen != SCR_LINKS);
            break;
        case ROW_DIR:
            v_copy(g_dir, (int32_t)sizeof(g_dir), row->arg);
            g_mode = MODE_FOLDERS;
            ShowBrowse();
            break;
        case ROW_UP: {
            int32_t n = v_len(g_dir);
            while (n > 0 && g_dir[n - 1] != '/') {
                --n;
            }
            if (n > 0) {
                --n;
            }
            g_dir[n] = '\0';
            g_mode = MODE_FOLDERS;
            ShowBrowse();
            break;
        }
        case ROW_TAG:
            g_sel_tag = row->note;
            g_mode = MODE_TAG;
            ShowBrowse();
            break;
        case ROW_BROKEN:
            Toast("That note does not exist yet");
            break;
        default:
            break;
    }
}

/* --------------------------------------------------------------- browse */

static void OnModeFolders(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        g_mode = MODE_FOLDERS;
        ShowBrowse();
    }
}

static void OnModeRecent(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        g_mode = MODE_RECENT;
        ShowBrowse();
    }
}

static void OnModeTags(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        g_mode = MODE_TAGS;
        ShowBrowse();
    }
}

static bool GetLocalDateStrings(char* date, int32_t datecap, char* compact, int32_t compactcap,
                               int* hh, int* mm, int* ss) {
    if (date != NULL && datecap > 0) {
        date[0] = '\0';
    }
    if (compact != NULL && compactcap > 0) {
        compact[0] = '\0';
    }
    if (hh != NULL) {
        *hh = 0;
    }
    if (mm != NULL) {
        *mm = 0;
    }
    if (ss != NULL) {
        *ss = 0;
    }

    if (A != NULL && MOS_HAS_FIELD(A, local_time_snapshot) && A->local_time_snapshot != NULL &&
        (A->caps & MOS_CAP_LOCAL_TIME) != 0) {
        mos_local_time_snapshot_t snap;
        memset(&snap, 0, sizeof(snap));
        snap.struct_size = (uint32_t)sizeof(snap);
        snap.version = MOS_LOCAL_TIME_SNAPSHOT_VERSION;
        if (A->local_time_snapshot(H, &snap, (uint32_t)sizeof(snap)) == MOS_OK && snap.valid) {
            if (date != NULL && datecap > 0) {
                v_append_int(date, datecap, snap.year);
                v_append(date, datecap, "-");
                if (snap.month < 10) {
                    v_append(date, datecap, "0");
                }
                v_append_int(date, datecap, snap.month);
                v_append(date, datecap, "-");
                if (snap.day < 10) {
                    v_append(date, datecap, "0");
                }
                v_append_int(date, datecap, snap.day);
            }
            if (compact != NULL && compactcap > 0) {
                v_append_int(compact, compactcap, snap.year);
                if (snap.month < 10) {
                    v_append(compact, compactcap, "0");
                }
                v_append_int(compact, compactcap, snap.month);
                if (snap.day < 10) {
                    v_append(compact, compactcap, "0");
                }
                v_append_int(compact, compactcap, snap.day);
            }
            if (hh != NULL) {
                *hh = snap.hour;
            }
            if (mm != NULL) {
                *mm = snap.minute;
            }
            if (ss != NULL) {
                *ss = snap.second;
            }
            return true;
        }
        return false;
    }

    /* old-host fallback */
    int64_t now = A != NULL && A->time_epoch != NULL ? A->time_epoch(H) : 0;
    char d[16];
    d[0] = '\0';
    v_format_date(now, d, (int32_t)sizeof(d));
    if (d[0] == '\0') {
        return false;
    }
    if (date != NULL && datecap > 0) {
        v_copy(date, datecap, d);
    }
    if (compact != NULL && compactcap > 0) {
        for (int i = 0; d[i] != '\0'; ++i) {
            if (d[i] != '-') {
                size_t l = strlen(compact);
                if (l + 1 < (size_t)compactcap) {
                    compact[l] = d[i];
                    compact[l + 1] = '\0';
                }
            }
        }
    }
    int rem = (int)(now % 86400);
    if (rem < 0) {
        rem += 86400;
    }
    if (hh != NULL) {
        *hh = rem / 3600;
    }
    if (mm != NULL) {
        *mm = (rem % 3600) / 60;
    }
    if (ss != NULL) {
        *ss = rem % 60;
    }
    return true;
}

static void OnOpenDaily(void* widget, mos_event_t event, void* data, void* context) {
    char date[16];
    int32_t id;
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    int hh = 0;
    int mm = 0;
    int ss = 0;
    if (!GetLocalDateStrings(date, (int32_t)sizeof(date), NULL, 0, &hh, &mm, &ss)) {
        date[0] = '\0';
    }
    g_msg_count = 0;
    if (date[0] == '\0') {
        v_copy(g_msg_title, (int32_t)sizeof(g_msg_title), "Clock not set");
        v_copy(g_msg_lines[g_msg_count++], (int32_t)sizeof(g_msg_lines[0]),
               "The device clock has no time yet, so today's");
        v_copy(g_msg_lines[g_msg_count++], (int32_t)sizeof(g_msg_lines[0]),
               "note name cannot be worked out.");
        v_copy(g_msg_lines[g_msg_count++], (int32_t)sizeof(g_msg_lines[0]),
               "Set the time in Settings, then try again.");
        ShowMessageScreen();
        return;
    }
    id = v_index_find_basename(&g_index, date);
    if (id < 0) {
        char expected[V_PATH_MAX];
        v_copy(g_msg_title, (int32_t)sizeof(g_msg_title), "No daily note yet");
        expected[0] = '\0';
        v_append(expected, (int32_t)sizeof(expected), "user/notes/");
        v_append(expected, (int32_t)sizeof(expected), date);
        v_append(expected, (int32_t)sizeof(expected), ".md");
        v_copy(g_msg_lines[g_msg_count++], (int32_t)sizeof(g_msg_lines[0]), "Expected file:");
        v_copy(g_msg_lines[g_msg_count++], (int32_t)sizeof(g_msg_lines[0]), expected);
        v_copy(g_msg_lines[g_msg_count++], (int32_t)sizeof(g_msg_lines[0]),
               "Create it on a computer with Obsidian, or copy it");
        v_copy(g_msg_lines[g_msg_count++], (int32_t)sizeof(g_msg_lines[0]),
               "into vault/. This reader never creates notes.");
        ShowMessageScreen();
        return;
    }
    OpenNoteAt(id, 0, true);
}

static bool IntentApiReady(void) {
    return A != NULL && (A->caps & MOS_CAP_INTENTS) != 0 && MOS_HAS_FIELD(A, intent_submit) &&
           A->intent_submit != NULL && MOS_HAS_FIELD(A, intent_status) && A->intent_status != NULL;
}

static bool NoteHandoffReady(void) {
    return IntentApiReady() && (A->caps & MOS_CAP_INTENT_NOTE_HANDOFF) != 0;
}

static void SubmitEditNotePath(const char* path, bool create_new) {
    char msg[160];
    if (!NoteHandoffReady()) {
        Toast("Edit unavailable: UNAVAILABLE (Notes is missing or old)");
        return;
    }
    if (g_intent_pending) {
        Toast("Edit pending: BUSY");
        return;
    }
    mos_intent_t intent;
    memset(&intent, 0, sizeof(intent));
    intent.struct_size = (uint32_t)sizeof(intent);
    intent.version = MOS_INTENT_VERSION;
    intent.action = MOS_INTENT_EDIT_NOTE;
    intent.flags = MOS_INTENT_FLAG_RETURN_TO_ORIGIN;
    if (create_new) {
        intent.flags |= MOS_INTENT_FLAG_CREATE_NEW;
    }
    intent.chapter_index = -1;
    intent.page = -1;
    if (path != NULL) {
        v_copy(intent.path, (int32_t)sizeof(intent.path), path);
    }
    uint32_t request = 0;
    mos_result_t rc = A->intent_submit(H, &intent, (uint32_t)sizeof(intent), &request);
    if (rc == MOS_OK && request != 0) {
        g_intent_request = request;
        g_intent_pending = true;
        Toast(create_new ? "New note request sent" : "Edit request sent");
        return;
    }
    msg[0] = '\0';
    if (rc == MOS_ERR_BUSY) {
        v_copy(msg, (int32_t)sizeof(msg), "Edit unavailable: BUSY");
    } else if (rc == MOS_ERR_DENIED) {
        v_copy(msg, (int32_t)sizeof(msg), "Edit unavailable: DENIED");
    } else if (rc == MOS_ERR_INVALID) {
        v_copy(msg, (int32_t)sizeof(msg), "Edit unavailable: INVALID");
    } else if (rc == MOS_ERR_UNSUPPORTED) {
        v_copy(msg, (int32_t)sizeof(msg), "Edit unavailable: UNAVAILABLE");
    } else {
        v_copy(msg, (int32_t)sizeof(msg), "Edit unavailable: failed");
    }
    Toast(msg);
}

static void SubmitEditDailyDate(const char* date) {
    char msg[160];
    if (!NoteHandoffReady()) {
        Toast("Today unavailable: UNAVAILABLE (Notes is missing or old)");
        return;
    }
    if (g_intent_pending) {
        Toast("Today pending: BUSY");
        return;
    }
    if (date == NULL || date[0] == '\0') {
        Toast("Today unavailable: INVALID (no clock)");
        return;
    }
    mos_intent_t intent;
    memset(&intent, 0, sizeof(intent));
    intent.struct_size = (uint32_t)sizeof(intent);
    intent.version = MOS_INTENT_VERSION;
    intent.action = MOS_INTENT_EDIT_DAILY_NOTE;
    intent.flags = MOS_INTENT_FLAG_RETURN_TO_ORIGIN;
    intent.chapter_index = -1;
    intent.page = -1;
    v_copy(intent.date, (int32_t)sizeof(intent.date), date);
    uint32_t request = 0;
    mos_result_t rc = A->intent_submit(H, &intent, (uint32_t)sizeof(intent), &request);
    if (rc == MOS_OK && request != 0) {
        g_intent_request = request;
        g_intent_pending = true;
        Toast("Today request sent");
        return;
    }
    msg[0] = '\0';
    if (rc == MOS_ERR_BUSY) {
        v_copy(msg, (int32_t)sizeof(msg), "Today unavailable: BUSY");
    } else if (rc == MOS_ERR_DENIED) {
        v_copy(msg, (int32_t)sizeof(msg), "Today unavailable: DENIED");
    } else if (rc == MOS_ERR_INVALID) {
        v_copy(msg, (int32_t)sizeof(msg), "Today unavailable: INVALID");
    } else if (rc == MOS_ERR_UNSUPPORTED) {
        v_copy(msg, (int32_t)sizeof(msg), "Today unavailable: UNAVAILABLE");
    } else {
        v_copy(msg, (int32_t)sizeof(msg), "Today unavailable: failed");
    }
    Toast(msg);
}

static void OnEditCurrent(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (g_note < 0 || g_note >= g_index.note_count) {
        Toast("Edit unavailable: INVALID");
        return;
    }
    char path[V_PATH_MAX];
    path[0] = '\0';
    v_append(path, (int32_t)sizeof(path), "user/notes/");
    v_append(path, (int32_t)sizeof(path), g_index.notes[g_note].path);
    SubmitEditNotePath(path, false);
}

static void OnNewNote(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    char date[16];
    char compact[16];
    int hh = 0;
    int mm = 0;
    int ss = 0;
    date[0] = '\0';
    compact[0] = '\0';
    if (!GetLocalDateStrings(date, (int32_t)sizeof(date), compact, (int32_t)sizeof(compact), &hh, &mm, &ss)) {
        Toast("New unavailable: INVALID (no clock)");
        return;
    }
    char base[V_PATH_MAX];
    base[0] = '\0';
    v_append(base, (int32_t)sizeof(base), "user/notes/note-");
    v_append(base, (int32_t)sizeof(base), compact);
    char timepart[16];
    int ti = 0;
    timepart[ti++] = '-';
    timepart[ti++] = (char)('0' + hh / 10);
    timepart[ti++] = (char)('0' + hh % 10);
    timepart[ti++] = (char)('0' + mm / 10);
    timepart[ti++] = (char)('0' + mm % 10);
    timepart[ti++] = (char)('0' + ss / 10);
    timepart[ti++] = (char)('0' + ss % 10);
    timepart[ti] = '\0';
    v_append(base, (int32_t)sizeof(base), timepart);
    char path[V_PATH_MAX];
    int suffix = 1;
    for (;;) {
        path[0] = '\0';
        v_append(path, (int32_t)sizeof(path), base);
        if (suffix > 1) {
            char s[2] = "-";
            v_append(path, (int32_t)sizeof(path), s);
            v_append_int(path, (int32_t)sizeof(path), suffix);
        }
        v_append(path, (int32_t)sizeof(path), ".md");
        if (v_index_find_path(&g_index, path + strlen("user/notes/")) < 0) {
            break;
        }
        ++suffix;
        if (suffix > 99) {
            break;
        }
    }
    SubmitEditNotePath(path, true);
}

static void OnTodayEdit(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    char date[16];
    date[0] = '\0';
    if (!GetLocalDateStrings(date, (int32_t)sizeof(date), NULL, 0, NULL, NULL, NULL)) {
        Toast("Today unavailable: INVALID (no clock)");
        return;
    }
    SubmitEditDailyDate(date);
}

static int32_t g_legacy_copied;
static int32_t g_legacy_skipped;
static bool g_legacy_done;
static void OnLegacyImport(void* widget, mos_event_t event, void* data, void* context);
static void OnLegacyBack(void* widget, mos_event_t event, void* data, void* context);

static void ShowLegacyScreen(void) {
    DestroyWidgets();
    g_screen = SCR_LEGACY;
    TextAt(14, "Legacy vault", FONT_TITLE);
    TextAt(60, "Old private vault/ folder (read-only source).", FONT_SMALL);
    TextAt(84, "Import copies Markdown into user/notes/imported/.", FONT_SMALL);
    char line[120];
    line[0] = '\0';
    if (g_legacy_done) {
        v_append(line, (int32_t)sizeof(line), "Last import: copied ");
        v_append_int(line, (int32_t)sizeof(line), g_legacy_copied);
        v_append(line, (int32_t)sizeof(line), ", skipped ");
        v_append_int(line, (int32_t)sizeof(line), g_legacy_skipped);
        TextAt(120, line, FONT_SMALL);
    } else {
        TextAt(120, "No import run yet. Source is never moved or deleted.", FONT_SMALL);
    }
    int32_t y = HGT - BROWSE_FOOTER_H + 12;
    int32_t fw = BodyWidth();
    ButtonAt(MARGIN, y, fw, 52, "Import legacy", OnLegacyImport, true);
    ButtonAt(MARGIN, y + 60, fw, 52, "Back", OnLegacyBack, false);
    Refresh(MOS_REFRESH_FULL);
}

static void OnLegacy(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    g_legacy_done = false;
    ShowLegacyScreen();
}

static void OnLegacyImport(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    int32_t copied = 0;
    int32_t skipped = 0;
    if (v_legacy_import(A, H, &copied, &skipped) != MOS_OK) {
        Toast("Safe import requires newer firmware.");
        return;
    }
    g_legacy_copied = copied;
    g_legacy_skipped = skipped;
    g_legacy_done = true;
    VaultRescan(true);
    ShowLegacyScreen();
    char msg[80];
    msg[0] = '\0';
    v_append(msg, (int32_t)sizeof(msg), "Imported ");
    v_append_int(msg, (int32_t)sizeof(msg), copied);
    v_append(msg, (int32_t)sizeof(msg), ", skipped ");
    v_append_int(msg, (int32_t)sizeof(msg), skipped);
    Toast(msg);
}

static void OnLegacyBack(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        ShowBrowse();
    }
}

static void OnSearchMode(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        ShowSearch();
    }
}

static void OnRescan(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    DestroyWidgets();
    VaultRescan(true);
    ReloadRecent();
    ShowBrowse();
}

static void OnInfo(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        ShowInfo();
    }
}

static void OnCreateVault(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (A->dir_create == NULL || !MOS_HAS_FIELD(A, dir_create)) {
        Toast("This host cannot create folders");
        return;
    }
    int32_t rc = A->dir_create(H, V_VAULT_DIR);
    if (rc != MOS_OK && rc != MOS_ERR_BUSY) {
        Toast("Could not create the vault folder");
        return;
    }
    DestroyWidgets();
    VaultRescan(true);
    ShowBrowse();
}

static void ShowBrowse(void) {
    char subtitle[120];
    char built[16];
    int32_t y;
    int32_t list_bottom = HGT - BROWSE_FOOTER_H;
    DestroyWidgets();
    g_screen = SCR_BROWSE;
    g_search_list = NULL;
    g_search_status = NULL;

    if (g_vault_state == VAULT_NO_STORAGE) {
        TextAt(14, "Vault", FONT_TITLE);
        TextAt(76, "This device has no app storage, so there", FONT_UI);
        TextAt(110, "is no vault folder to read.", FONT_UI);
        TextAt(160, "Insert the SD card and open Vault again.", FONT_SMALL);
        ButtonAt(MARGIN, HGT - BROWSE_FOOTER_H - 8, BodyWidth(), 52, "Info", OnInfo, false);
        Refresh(MOS_REFRESH_FULL);
        return;
    }
    if (g_vault_state == VAULT_MISSING) {
        TextAt(14, "Vault", FONT_TITLE);
        TextAt(70, "No vault folder yet", FONT_UI);
        TextAt(112, "The reader looks for vault/ in the app's data.", FONT_SMALL);
        TextAt(140, "On the SD card that is:", FONT_SMALL);
        TextAt(164, V_VAULT_HINT, FONT_MICRO);
        TextAt(206, "Create the folder here, then copy your .md files", FONT_SMALL);
        TextAt(230, "in from a computer. The folder is a plain", FONT_SMALL);
        TextAt(254, "Obsidian vault: no changes, no hidden files.", FONT_SMALL);
        ButtonAt(MARGIN, HGT - BROWSE_FOOTER_H - 8, (BodyWidth() - 10) / 2, 52, "Create folder",
                 OnCreateVault, true);
        ButtonAt(MARGIN + (BodyWidth() - 10) / 2 + 10, HGT - BROWSE_FOOTER_H - 8,
                 (BodyWidth() - 10) / 2, 52, "Info", OnInfo, false);
        Refresh(MOS_REFRESH_FULL);
        return;
    }

    TextAt(10, "Vault", FONT_TITLE);
    subtitle[0] = '\0';
    v_append_int(subtitle, (int32_t)sizeof(subtitle), g_index.note_count);
    v_append(subtitle, (int32_t)sizeof(subtitle), g_index.note_count == 1 ? " note - " : " notes - ");
    v_append_int(subtitle, (int32_t)sizeof(subtitle), g_index.tag_count);
    v_append(subtitle, (int32_t)sizeof(subtitle), g_index.tag_count == 1 ? " tag" : " tags");
    built[0] = '\0';
    v_format_date(g_index.built_epoch, built, (int32_t)sizeof(built));
    if (built[0] != '\0') {
        v_append(subtitle, (int32_t)sizeof(subtitle), " - indexed ");
        v_append(subtitle, (int32_t)sizeof(subtitle), built);
    }
    TextAt(54, subtitle, FONT_SMALL);

    /* mode row */
    y = BROWSE_MODES_Y;
    int32_t gap = 8;
    int32_t bw = (BodyWidth() - 4 * gap) / 5;
    ButtonAt(MARGIN, y, bw, 46, "Folders", OnModeFolders, g_mode == MODE_FOLDERS);
    ButtonAt(MARGIN + (bw + gap), y, bw, 46, "Recent", OnModeRecent, g_mode == MODE_RECENT);
    ButtonAt(MARGIN + (bw + gap) * 2, y, bw, 46, "Tags", OnModeTags, g_mode == MODE_TAGS);
    ButtonAt(MARGIN + (bw + gap) * 3, y, bw, 46, "Search", OnSearchMode, false);
    ButtonAt(MARGIN + (bw + gap) * 4, y, bw, 46, "Daily", OnOpenDaily, false);

    if (g_mode == MODE_FOLDERS) {
        BuildFolderRows(g_dir);
    } else if (g_mode == MODE_RECENT) {
        BuildRecentRows();
    } else if (g_mode == MODE_TAGS) {
        BuildTagRows();
    } else {
        BuildTagNoteRows(g_sel_tag >= 0 ? g_sel_tag : 0);
    }

    /* context line under the mode row */
    char context[160];
    context[0] = '\0';
    if (g_mode == MODE_FOLDERS) {
        v_append(context, (int32_t)sizeof(context), "/");
        if (g_dir[0] != '\0') {
            v_append(context, (int32_t)sizeof(context), g_dir);
        }
    } else if (g_mode == MODE_RECENT) {
        v_append(context, (int32_t)sizeof(context), "opened here first, then the rest");
    } else if (g_mode == MODE_TAGS) {
        v_append(context, (int32_t)sizeof(context), "tags in this vault");
    } else {
        v_append(context, (int32_t)sizeof(context), "#");
        if (g_sel_tag >= 0 && g_sel_tag < g_index.tag_count) {
            v_append(context, (int32_t)sizeof(context), g_index.tags[g_sel_tag]);
        }
        v_append(context, (int32_t)sizeof(context), " - press Tags to go back");
    }
    LabelAt(MARGIN, 134, BodyWidth(), 22, context, FONT_MICRO);

    if (g_index.note_count == 0) {
        TextAt(BROWSE_LIST_Y + 30, "The vault is empty", FONT_UI);
        TextAt(BROWSE_LIST_Y + 76, "Copy .md files into vault/ on the SD card:", FONT_SMALL);
        TextAt(BROWSE_LIST_Y + 102, V_VAULT_HINT, FONT_MICRO);
        TextAt(BROWSE_LIST_Y + 146, "Then press Rescan. Notes stay plain Markdown;", FONT_SMALL);
        TextAt(BROWSE_LIST_Y + 170, "this app never writes inside the folder.", FONT_SMALL);
    } else if (g_row_count == 0) {
        TextAt(BROWSE_LIST_Y + 30, "Nothing here", FONT_UI);
        TextAt(BROWSE_LIST_Y + 76, "This folder has no notes. Use .. to go up.", FONT_SMALL);
    } else {
        mos_rect_t list_rect = {MARGIN, BROWSE_LIST_Y, BodyWidth(), list_bottom - BROWSE_LIST_Y};
        void* list = A->list != NULL ? A->list(H, ROOT, list_rect, OnListClick, NULL) : NULL;
        Track(list);
        char text[420];
        for (int32_t i = 0; i < g_row_count; ++i) {
            RowText(i, text, (int32_t)sizeof(text));
            if (A->list_row_add != NULL && text[0] != '\0') {
                A->list_row_add(H, list, text);
            }
        }
    }

    int32_t fw = (BodyWidth() - 40) / 5;
    int32_t fy = HGT - BROWSE_FOOTER_H + 12;
    ButtonAt(MARGIN, fy, fw, 52, "Rescan", OnRescan, false);
    ButtonAt(MARGIN + fw + 10, fy, fw, 52, "Info", OnInfo, false);
    ButtonAt(MARGIN + (fw + 10) * 2, fy, fw, 52, "New", OnNewNote, false);
    ButtonAt(MARGIN + (fw + 10) * 3, fy, fw, 52, "Today", OnTodayEdit, false);
    ButtonAt(MARGIN + (fw + 10) * 4, fy, fw, 52, "Legacy", OnLegacy, false);
    Refresh(MOS_REFRESH_FULL);
}

/* --------------------------------------------------------------- search */

static void RunSearch(void) {
    char status[64];
    g_hit_count = v_index_search(&g_index, g_query, g_search_hits, 200);
    g_row_count = 0;
    for (int32_t i = 0; i < g_hit_count; ++i) {
        AddRow(ROW_NOTE, g_search_hits[i].note, NULL, g_search_hits[i].where);
    }
    if (g_search_list != NULL) {
        if (A->clear != NULL) {
            A->clear(H, g_search_list);
        }
        char text[420];
        for (int32_t i = 0; i < g_row_count; ++i) {
            RowText(i, text, (int32_t)sizeof(text));
            if (A->list_row_add != NULL) {
                A->list_row_add(H, g_search_list, text);
            }
        }
    }
    status[0] = '\0';
    if (g_query[0] == '\0') {
        v_append(status, (int32_t)sizeof(status), "Type words, then Find.");
    } else {
        v_append_int(status, (int32_t)sizeof(status), g_hit_count);
        v_append(status, (int32_t)sizeof(status), g_hit_count == 1 ? " match" : " matches");
        v_append(status, (int32_t)sizeof(status), " - title, tag, then text");
    }
    if (g_search_status != NULL && A->set_text != NULL) {
        A->set_text(H, g_search_status, status);
    }
    if (A->invalidate != NULL) {
        A->invalidate(H, ROOT);
    }
}

static void OnSearchEvent(void* widget, mos_event_t event, void* data, void* context) {
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CHANGED && widget != NULL && A->get_text != NULL) {
        const char* text = A->get_text(H, widget);
        v_copy(g_query, (int32_t)sizeof(g_query), text != NULL ? text : "");
    } else if (event == MOS_EVENT_SUBMIT) {
        RunSearch();
    }
}

static void OnFind(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        RunSearch();
    }
}

static void OnSearchBack(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        ShowBrowse();
    }
}

static void ShowSearch(void) {
    DestroyWidgets();
    g_screen = SCR_SEARCH;
    g_hit_count = 0;
    g_row_count = 0;

    TextAt(10, "Search", FONT_TITLE);
    TextAt(56, "Titles, tags and indexed words. Every word must match.", FONT_SMALL);

    int32_t by = 92;
    int32_t field_w = BodyWidth() - 110;
    mos_rect_t ta_rect = {MARGIN, by, field_w, 52};
    void* ta = A->text_area != NULL ? A->text_area(H, ROOT, ta_rect, g_query, 127, OnSearchEvent, NULL) : NULL;
    StyleText(ta, FONT_UI, MOS_ALIGN_LEFT, false);
    Track(ta);
    ButtonAt(MARGIN + field_w + 10, by, 100, 52, "Find", OnFind, true);

    g_search_status = LabelAt(MARGIN, 152, BodyWidth(), 24, "Type words, then Find.", FONT_MICRO);
    mos_rect_t list_rect = {MARGIN, 186, BodyWidth(), HGT - 186 - BROWSE_FOOTER_H};
    g_search_list = A->list != NULL ? A->list(H, ROOT, list_rect, OnListClick, NULL) : NULL;
    Track(g_search_list);

    ButtonAt(MARGIN, HGT - BROWSE_FOOTER_H + 12, BodyWidth(), 52, "Back", OnSearchBack, false);

    if (ta != NULL) {
        if (A->focus != NULL) {
            A->focus(H, ta);
        }
        if (A->show_keyboard != NULL) {
            A->show_keyboard(H, ta, true);
        }
    }
    Refresh(MOS_REFRESH_FULL);
}

/* ----------------------------------------------------------------- note */

typedef struct {
    const v_index_t* index;
    const char* from_path;
} v_note_ctx_t;

static int32_t NoteResolve(void* context, const char* target, uint8_t kind) {
    v_note_ctx_t* ctx = (v_note_ctx_t*)context;
    if (ctx == NULL) {
        return -1;
    }
    return v_index_resolve_link(ctx->index, ctx->from_path, target, kind);
}

static bool LoadNote(int32_t id) {
    v_note_ctx_t ctx;
    int32_t got = 0;
    if (id < 0 || id >= g_index.note_count) {
        return false;
    }
    if ((g_index.notes[id].flags & V_NOTE_UNREADABLE) != 0) {
        return false;
    }
    char app_path[V_PATH_MAX];
    v_copy(app_path, (int32_t)sizeof(app_path), V_VAULT_DIR);
    v_append_ch(app_path, (int32_t)sizeof(app_path), '/');
    v_append(app_path, (int32_t)sizeof(app_path), g_index.notes[id].path);
    void* file = A->file_open != NULL ? A->file_open(H, app_path, MOS_FILE_READ) : NULL;
    if (file == NULL) {
        return false;
    }
    while (got < V_NOTE_BODY_MAX) {
        int32_t want = V_NOTE_BODY_MAX - got;
        if (want > 16384) {
            want = 16384;
        }
        int32_t n = A->file_read != NULL ? A->file_read(H, file, g_note_buf + got, (uint32_t)want) : -1;
        if (n <= 0) {
            break;
        }
        got += n;
    }
    A->file_close(H, file);
    if (got <= 0 && g_index.notes[id].bytes > 0) {
        return false;
    }
    g_note_buf[got] = '\0';
    ctx.index = &g_index;
    ctx.from_path = g_index.notes[id].path;
    v_doc_parse(&g_doc, g_note_buf, got, NoteResolve, &ctx);
    v_layout_build(A, H, &g_doc, &g_fonts, &g_layout, BodyWidth(), BodyHeight());
    return true;
}

static void DrawPage(uint32_t mode) {
    char footer[96];
    if (g_canvas == NULL || A->canvas_clear == NULL || g_note < 0 || g_note >= g_index.note_count) {
        return;
    }
    A->canvas_clear(H, g_canvas, 255);
    if (g_layout.page_count == 0) {
        if (A->canvas_text != NULL) {
            A->canvas_text(H, g_canvas, g_fonts.f[V_FONT_BODY], MARGIN, 40, "This note is empty.", 0);
            A->canvas_text(H, g_canvas, g_font_small, MARGIN, 84,
                           "A Markdown file with only frontmatter looks like this.", 0);
        }
    } else {
        v_layout_draw(A, H, g_canvas, &g_doc, &g_layout, &g_fonts, g_page, MARGIN);
        if (g_doc.truncated && A->canvas_text != NULL && g_page == g_layout.page_count - 1) {
            A->canvas_text(H, g_canvas, g_font_small, MARGIN, BodyHeight() - 52,
                           "Note cut at 128 KB or 3000 lines.", 0);
        }
    }
    if (A->canvas_line != NULL) {
        A->canvas_line(H, g_canvas, 0, BodyHeight() + 2, W, BodyHeight() + 2, 0);
    }
    if (A->canvas_text != NULL) {
        char path[V_PATH_MAX];
        v_clip(g_index.notes[g_note].path, path, (int32_t)sizeof(path), 44);
        A->canvas_text(H, g_canvas, g_font_small, MARGIN, BodyHeight() + 5, path, 0);
        footer[0] = '\0';
        v_append_int(footer, (int32_t)sizeof(footer), g_layout.page_count > 0 ? g_page + 1 : 0);
        v_append(footer, (int32_t)sizeof(footer), " / ");
        v_append_int(footer, (int32_t)sizeof(footer), g_layout.page_count);
        int32_t fw = 0;
        int32_t fh = 0;
        if (A->text_measure != NULL) {
            A->text_measure(H, g_font_small, footer, 0, &fw, &fh);
        }
        A->canvas_text(H, g_canvas, g_font_small, W - MARGIN - fw, BodyHeight() + 5, footer, 0);
    }
    Refresh(mode);
    if (A->canvas_commit != NULL) {
        A->canvas_commit(H, g_canvas);
    }
}

static void TurnPage(int32_t delta) {
    int32_t target = g_page + delta;
    uint32_t mode = MOS_REFRESH_FAST;
    if (g_layout.page_count <= 0) {
        return;
    }
    if (target < 0) {
        Toast("First page");
        return;
    }
    if (target >= g_layout.page_count) {
        Toast("End of note");
        return;
    }
    g_page = target;
    if (++g_turns >= CLEAN_EVERY) {
        g_turns = 0;
        mode = MOS_REFRESH_CLEAN;
    }
    DrawPage(mode);
}

static void FollowDocLink(int32_t link_index) {
    v_doc_link_t* link;
    int32_t id;
    if (g_note < 0 || link_index < 0 || link_index >= g_doc.link_count) {
        return;
    }
    link = &g_doc.links[link_index];
    if (link->external) {
        Toast("Web links open on a computer, not here");
        return;
    }
    id = v_index_resolve_link(&g_index, g_index.notes[g_note].path, link->target, link->kind);
    if (id < 0) {
        Toast("That note does not exist yet");
        return;
    }
    if (id == g_note) {
        return;
    }
    if (g_history_count < HISTORY_MAX) {
        g_history[g_history_count].note = (uint16_t)g_note;
        g_history[g_history_count].page = (uint16_t)g_page;
        ++g_history_count;
    }
    OpenNoteAt(id, 0, false);
}

static void OnNoteKey(const mos_key_event_t* key) {
    if (key == NULL) {
        return;
    }
    switch (key->key) {
        case MOS_KEY_LEFT:
        case MOS_KEY_UP:
        case MOS_KEY_PAGEUP:
            TurnPage(-1);
            break;
        case MOS_KEY_RIGHT:
        case MOS_KEY_DOWN:
        case MOS_KEY_PAGEDOWN:
            TurnPage(1);
            break;
        case MOS_KEY_HOME:
            g_page = 0;
            DrawPage(MOS_REFRESH_FULL);
            break;
        case MOS_KEY_END:
            if (g_layout.page_count > 0) {
                g_page = g_layout.page_count - 1;
                DrawPage(MOS_REFRESH_FULL);
            }
            break;
        case MOS_KEY_ESC: {
            if (g_history_count > 0) {
                --g_history_count;
                OpenNoteAt(g_history[g_history_count].note, g_history[g_history_count].page, false);
            } else {
                ShowBrowse();
            }
            break;
        }
        default:
            break;
    }
}

static void OnNoteTouch(const mos_touch_event_t* touch) {
    int32_t link;
    if (touch == NULL || touch->phase != MOS_TOUCH_UP) {
        return;
    }
    link = v_layout_hit_link(A, H, &g_doc, &g_layout, &g_fonts, g_page, touch->x, touch->y, MARGIN);
    if (link >= 0) {
        FollowDocLink(link);
        return;
    }
    if (touch->x < (W * 27) / 100) {
        TurnPage(-1);
    } else if (touch->x > (W * 73) / 100) {
        TurnPage(1);
    } else {
        char text[40];
        text[0] = '\0';
        v_append(text, (int32_t)sizeof(text), "Page ");
        v_append_int(text, (int32_t)sizeof(text), g_page + 1);
        v_append(text, (int32_t)sizeof(text), " of ");
        v_append_int(text, (int32_t)sizeof(text), g_layout.page_count);
        Toast(text);
    }
}

static void OnNoteEvent(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if (event == MOS_EVENT_KEY) {
        OnNoteKey((const mos_key_event_t*)data);
    } else if (event == MOS_EVENT_TOUCH) {
        OnNoteTouch((const mos_touch_event_t*)data);
    }
}

static void OnNoteBack(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (g_history_count > 0) {
        --g_history_count;
        OpenNoteAt(g_history[g_history_count].note, g_history[g_history_count].page, false);
    } else {
        ShowBrowse();
    }
}

static void OnNoteLinks(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        ShowLinks();
    }
}

static void OnPrev(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        TurnPage(-1);
    }
}

static void OnNext(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        TurnPage(1);
    }
}

static void BuildNoteWidgets(void) {
    const v_note_t* note = &g_index.notes[g_note];
    char title[120];
    char meta[240];
    char size[16];

    v_clip(note->title[0] != '\0' ? note->title : "Note", title, (int32_t)sizeof(title), 46);
    LabelAt(MARGIN, 8, BodyWidth(), 44, title, FONT_TITLE);

    meta[0] = '\0';
    v_clip(note->path, size, (int32_t)sizeof(size), 52);
    v_append(meta, (int32_t)sizeof(meta), size);
    v_append(meta, (int32_t)sizeof(meta), " - ");
    v_format_size(note->bytes, size, (int32_t)sizeof(size));
    v_append(meta, (int32_t)sizeof(meta), size);
    if (note->tag_count > 0) {
        v_append(meta, (int32_t)sizeof(meta), " - #");
        v_append(meta, (int32_t)sizeof(meta), g_index.tags[g_index.note_tags[g_note][0]]);
    }
    LabelAt(MARGIN, 52, BodyWidth(), 24, meta, FONT_SMALL);

    mos_rect_t canvas_rect = {0, HEADER_H, W, CanvasHeight()};
    g_canvas = A->canvas != NULL ? A->canvas(H, ROOT, canvas_rect, OnNoteEvent, NULL) : NULL;
    Track(g_canvas);
    if (g_canvas != NULL && A->focus != NULL) {
        A->focus(H, g_canvas);
    }

    int32_t gap = 8;
    int32_t bw = (BodyWidth() - 3 * gap) / 4;
    int32_t row1 = HGT - FOOTER_H + 8;
    int32_t row2 = row1 + 56;
    char label[32];

    ButtonAt(MARGIN, row1, bw, 48, "Back", OnNoteBack, false);
    label[0] = '\0';
    v_append(label, (int32_t)sizeof(label), "Links ");
    v_append_int(label, (int32_t)sizeof(label), note->link_count);
    ButtonAt(MARGIN + bw + gap, row1, bw, 48, label, OnNoteLinks, false);
    label[0] = '\0';
    v_append(label, (int32_t)sizeof(label), "Backlinks ");
    v_append_int(label, (int32_t)sizeof(label), note->back_count);
    ButtonAt(MARGIN + (bw + gap) * 2, row1, bw, 48, label, OnNoteLinks, false);
    ButtonAt(MARGIN + (bw + gap) * 3, row1, bw, 48, "Edit", OnEditCurrent, false);

    int32_t half = (BodyWidth() - 10) / 2;
    ButtonAt(MARGIN, row2, half, 48, "Prev page", OnPrev, false);
    ButtonAt(MARGIN + half + 10, row2, half, 48, "Next page", OnNext, true);
}

static void ShowNoteScreen(void) {
    g_screen = SCR_NOTE;
    DestroyWidgets();
    BuildNoteWidgets();
    if (g_page >= g_layout.page_count) {
        g_page = g_layout.page_count > 0 ? g_layout.page_count - 1 : 0;
    }
    DrawPage(MOS_REFRESH_FULL);
}

static void OpenNoteAt(int32_t id, int32_t page, bool reset_history) {
    if (reset_history) {
        g_history_count = 0;
    }
    if (id < 0 || id >= g_index.note_count) {
        Toast("Note not found");
        return;
    }
    if (!LoadNote(id)) {
        v_copy(g_msg_title, (int32_t)sizeof(g_msg_title), "Could not read this note");
        g_msg_count = 0;
        v_copy(g_msg_lines[g_msg_count++], (int32_t)sizeof(g_msg_lines[0]), g_index.notes[id].path);
        v_copy(g_msg_lines[g_msg_count++], (int32_t)sizeof(g_msg_lines[0]),
               "The file could not be opened. It may have been");
        v_copy(g_msg_lines[g_msg_count++], (int32_t)sizeof(g_msg_lines[0]),
               "removed or the SD card was taken out.");
        v_copy(g_msg_lines[g_msg_count++], (int32_t)sizeof(g_msg_lines[0]),
               "Press Rescan on the vault screen after a change.");
        ShowMessageScreen();
        return;
    }
    g_note = id;
    g_page = page;
    g_turns = 0;
    if (g_page >= g_layout.page_count) {
        g_page = g_layout.page_count > 0 ? g_layout.page_count - 1 : 0;
    }
    g_recent_count = v_state_recent_load(A, H, g_recent, V_RECENT_MAX);
    (void)v_state_recent_add(A, H, g_index.notes[id].path);
    g_recent_count = v_state_recent_load(A, H, g_recent, V_RECENT_MAX);
    ShowNoteScreen();
}

/* ---------------------------------------------------------------- links */

static void OnLinksBack(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        ShowNoteScreen();
    }
}

static void ShowLinks(void) {
    char header[120];
    int32_t i;
    if (g_note < 0) {
        return;
    }
    const v_note_t* note = &g_index.notes[g_note];
    DestroyWidgets();
    g_screen = SCR_LINKS;
    g_row_count = 0;

    v_clip(note->title, header, (int32_t)sizeof(header), 42);
    LabelAt(MARGIN, 8, BodyWidth(), 40, header, FONT_TITLE);
    LabelAt(MARGIN, 50, BodyWidth(), 24, note->path, FONT_SMALL);

    AddRow(ROW_HEADER, -1, "Links from this note", 0);
    for (i = 0; i < note->link_count; ++i) {
        const v_link_t* link = &g_index.links[note->link_start + i];
        bool duplicate = false;
        for (int32_t k = 0; k < i; ++k) {
            if (g_index.links[note->link_start + k].note == link->note && link->note != 0) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            continue;
        }
        if (link->note == 0) {
            AddRow(ROW_BROKEN, -1, link->target, 0);
        } else {
            AddRow(ROW_NOTE, link->note - 1, NULL, 3);
        }
    }
    AddRow(ROW_HEADER, -1, "Backlinks: notes that link here", 0);
    for (i = 0; i < note->back_count; ++i) {
        AddRow(ROW_NOTE, g_index.backlinks[note->back_start + i], NULL, 4);
    }
    if (note->link_count == 0 && note->back_count == 0) {
        AddRow(ROW_HEADER, -1, "No links either way in this note", 0);
    }

    int32_t list_h = HGT - 168 - 70;
    mos_rect_t list_rect = {MARGIN, 96, BodyWidth(), list_h};
    void* list = A->list != NULL ? A->list(H, ROOT, list_rect, OnListClick, NULL) : NULL;
    Track(list);
    char text[420];
    for (i = 0; i < g_row_count; ++i) {
        if (g_rows[i].kind == ROW_HEADER) {
            text[0] = '\0';
            v_append(text, (int32_t)sizeof(text), "-- ");
            v_append(text, (int32_t)sizeof(text), g_rows[i].arg);
            v_append(text, (int32_t)sizeof(text), " --");
        } else {
            RowText(i, text, (int32_t)sizeof(text));
        }
        if (A->list_row_add != NULL && text[0] != '\0') {
            A->list_row_add(H, list, text);
        }
    }
    ButtonAt(MARGIN, HGT - 70 + 8, BodyWidth(), 52, "Back to the note", OnLinksBack, true);
    Refresh(MOS_REFRESH_FULL);
}

/* ---------------------------------------------------------------- info */

static void OnInfoBack(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        ShowBrowse();
    }
}

static void ShowInfo(void) {
    char line[200];
    DestroyWidgets();
    g_screen = SCR_INFO;

    TextAt(10, "About the vault", FONT_TITLE);
    int32_t y = 66;
    TextAt(y, "The vault is a plain Obsidian folder.", FONT_UI);
    y += 34;
    TextAt(y, "Copy this whole folder to a computer and open it", FONT_SMALL);
    y += 24;
    TextAt(y, "in Obsidian. Nothing here depends on this device.", FONT_SMALL);
    y += 44;
    TextAt(y, "Folder:  vault/", FONT_UI);
    y += 30;
    TextAt(y, "On the SD card:", FONT_SMALL);
    y += 22;
    TextAt(y, V_VAULT_HINT, FONT_MICRO);
    y += 40;
    line[0] = '\0';
    v_append_int(line, (int32_t)sizeof(line), g_index.note_count);
    v_append(line, (int32_t)sizeof(line), " notes, ");
    v_append_int(line, (int32_t)sizeof(line), g_index.tag_count);
    v_append(line, (int32_t)sizeof(line), " tags, ");
    v_append_int(line, (int32_t)sizeof(line), g_index.link_count);
    v_append(line, (int32_t)sizeof(line), " links, ");
    v_append_int(line, (int32_t)sizeof(line), g_index.backlink_count);
    v_append(line, (int32_t)sizeof(line), " backlinks");
    TextAt(y, line, FONT_UI);
    y += 30;
    char built[16];
    v_format_date(g_index.built_epoch, built, (int32_t)sizeof(built));
    line[0] = '\0';
    v_append(line, (int32_t)sizeof(line), "Index: index/vault.idx");
    if (built[0] != '\0') {
        v_append(line, (int32_t)sizeof(line), " - built ");
        v_append(line, (int32_t)sizeof(line), built);
    }
    TextAt(y, line, FONT_SMALL);
    y += 34;
    TextAt(y, "The index and the recent list live outside vault/;", FONT_SMALL);
    y += 22;
    TextAt(y, "the folder only ever holds your own files.", FONT_SMALL);
    y += 34;
    TextAt(y, "Limits: 2000 notes, 256 KB per note for the index,", FONT_SMALL);
    y += 22;
    TextAt(y, "128 KB or 3000 lines shown, 16 folders deep.", FONT_SMALL);
    y += 34;
    TextAt(y, "Reading only in v1. Editing needs the multi-line", FONT_SMALL);
    y += 22;
    TextAt(y, "text area (ABI 2.2) and will save one file at a time.", FONT_SMALL);
    y += 34;
    TextAt(y, "No network calls: syncing is your computer's job.", FONT_SMALL);

    if (g_index.skipped_large > 0 || g_index.unreadable > 0 || g_index.dirs_failed > 0 ||
        g_index.notes_truncated) {
        y += 34;
        line[0] = '\0';
        v_append(line, (int32_t)sizeof(line), "Skipped ");
        v_append_int(line, (int32_t)sizeof(line), g_index.skipped_large);
        v_append(line, (int32_t)sizeof(line), " large, ");
        v_append_int(line, (int32_t)sizeof(line), g_index.unreadable);
        v_append(line, (int32_t)sizeof(line), " unreadable, ");
        v_append_int(line, (int32_t)sizeof(line), g_index.dirs_failed);
        v_append(line, (int32_t)sizeof(line), " folders failed");
        TextAt(y, line, FONT_SMALL);
    }
    if (g_index.notes_truncated) {
        TextAt(y + 22, "The scan stopped at 2000 notes.", FONT_SMALL);
    }

    ButtonAt(MARGIN, HGT - 70, BodyWidth(), 52, "Back", OnInfoBack, true);
    Refresh(MOS_REFRESH_FULL);
}

/* ------------------------------------------------------------- messages */

static void OnMessageBack(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        ShowBrowse();
    }
}

static void ShowMessageScreen(void) {
    DestroyWidgets();
    g_screen = SCR_MESSAGE;
    TextAt(10, g_msg_title, FONT_TITLE);
    int32_t y = 84;
    for (int32_t i = 0; i < g_msg_count; ++i) {
        TextAt(y, g_msg_lines[i], i == 0 ? FONT_UI : FONT_SMALL);
        y += i == 0 ? 34 : 24;
    }
    ButtonAt(MARGIN, HGT - 70, BodyWidth(), 52, "Back to the vault", OnMessageBack, true);
    Refresh(MOS_REFRESH_FULL);
}

/* ------------------------------------------------------------------ app */

static bool StorageReady(void) {
    if (A->dir_list == NULL || A->file_open == NULL || A->file_read == NULL ||
        (A->caps & MOS_CAP_STORAGE) == 0) {
        g_vault_state = VAULT_NO_STORAGE;
        return false;
    }
    return true;
}

int mos_app_main(int argc, char** argv) {
    if (argc != 1 || argv == NULL || argv[0] == NULL) {
        return 1;
    }
    A = (const struct mos_api*)argv[0];
    if (A->abi_version != MOS_ABI_VERSION || !MOS_HAS_FIELD(A, text_wrap) ||
        (A->caps & (MOS_CAP_UI | MOS_CAP_FONTS)) != (MOS_CAP_UI | MOS_CAP_FONTS)) {
        return 2;
    }
    H = A->host_context;
    ROOT = A->root(H);
    W = A->width;
    HGT = A->height;
    if (W < 200 || HGT < 300) {
        return 2;
    }

    LoadFonts();
    g_dir[0] = '\0';
    g_query[0] = '\0';
    g_history_count = 0;
    g_note = -1;
    g_intent_pending = false;
    g_intent_request = 0;

    StorageReady();
    if (g_vault_state == VAULT_OK) {
        VaultRescan(false);
        ReloadRecent();
    }
    ShowBrowse();
    return 0;
}

void mos_app_pause(void* host) {
    (void)host;
}

void mos_app_resume(void* host) {
    (void)host;
}
