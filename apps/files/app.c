/*
 * Files — archive/card catalogue over the shared user area and read-only
 * shared library.
 *
 * Roots:
 *   user/    public read/write files (list, open, confirm-gated mutations)
 *   shared/  read-only library opened by typed relative path (shared_read_at)
 *
 * Mutations never touch app-private or sd roots, reject traversal/absolute/
 * forbidden paths, refuse existing destinations, never recursively delete
 * folders, and always require the explicit Confirm screen. Folder creation
 * uses the public dir_create(); file rename/move uses file_rename(); file
 * delete uses file_remove(). The SDK file_rename safely replaces existing
 * destinations, so this app checks for destination collisions first; no
 * race-free or power-loss guarantee is claimed.
 *
 * Opening notes/books/audio uses the typed public intent ABI when present and
 * falls back to the in-app text page or explicit handler-unavailable status.
 * A pending/queued request is never reported as success; Refresh or resume
 * polls the owned request id and ignores stale results.
 */
#include "mos_api.h"
#include "files_core.h"

#include <string.h>

#define VIEW_CAP 12288
#define VIEW_CHUNK 4096
#define MAX_LINES 256
#define LINE_BUF 256

static const struct mos_api* api;

static int32_t s_w;
static int32_t s_h;
static mos_rect_t s_content;

static bool s_library;
static bool s_viewer;
static char s_path[192];
static char s_shared_path[128];
static file_entry_t s_entries[FILE_LIST_MAX];
static int32_t s_entry_count;
static bool s_load_ok;
static char s_status[160];

typedef enum {
    SCREEN_BROWSE = 0,
    SCREEN_VIEW,
    SCREEN_ACTIONS,
    SCREEN_EDIT,
    SCREEN_CONFIRM,
} screen_kind_t;

typedef enum {
    MUT_NONE = 0,
    MUT_NEWFOLDER,
    MUT_RENAME,
    MUT_MOVE,
    MUT_DELETE,
} mut_kind_t;

static screen_kind_t s_screen;
static bool s_manage;
static bool s_sel_dir;
static char s_sel_name[FILE_NAME_MAX];
static int64_t s_sel_size;
static mut_kind_t s_mut;
static bool s_mut_from_actions;
static char s_mut_src[FILE_PATH_MAX + 8];
static char s_mut_dest[FILE_PATH_MAX + 8];
static char s_mut_src_rel[FILE_PATH_MAX + 1];
static char s_mut_dest_rel[FILE_PATH_MAX + 1];
static char s_mut_dest_dir[FILE_PATH_MAX + 1];
static char s_mut_name[FILE_NAME_MAX];

static bool s_open_pending;
static uint32_t s_open_req_id;
static uint32_t s_open_action;
static file_open_route_t s_open_route;
static char s_open_path[FILE_PATH_MAX + 1];
static char s_intent_message[200];
static bool s_intent_fresh;

static char s_check_json[4096];
static file_entry_t s_check_entries[FILE_LIST_MAX];

static void* s_title;
static void* s_mode_btn;
static void* s_close_btn;
static void* s_up_btn;
static void* s_newfolder_btn;
static void* s_manage_btn;
static void* s_refresh_btn;
static void* s_path_label;
static void* s_status_label;
static void* s_list;

static void* s_lib_info;
static void* s_lib_path;
static void* s_lib_open;

static void* s_view_title;
static void* s_canvas;
static void* s_view_prev;
static void* s_view_next;
static void* s_view_more;
static void* s_view_back;

static void* s_act_title;
static void* s_act_detail;
static void* s_act_rename;
static void* s_act_move;
static void* s_act_delete;
static void* s_act_back;

static void* s_edit_title;
static void* s_edit_detail;
static void* s_edit_field;
static void* s_edit_ok;
static void* s_edit_cancel;

static void* s_confirm_title;
static void* s_confirm_detail;
static void* s_confirm_ok;
static void* s_confirm_cancel;

static char s_view_path[FILE_PATH_MAX + 8];
static char s_json[8192];
static char s_view[VIEW_CAP];
static int32_t s_view_len;
static bool s_view_binary;
static bool s_view_shared;
static bool s_view_more_avail;
static int32_t s_lines[MAX_LINES];
static int32_t s_line_count;
static int32_t s_page;
static int32_t s_lines_per_page;
static int32_t s_line_h;
static const void* s_font;
static int32_t s_canvas_w;
static int32_t s_canvas_h;

static void UpdatePathLabel(void);
static void UpdateModeButton(void);
static void ApplyVisibility(void);
static void ShowBrowseWidgets(void);
static void GoScreen(screen_kind_t screen);
static void PrepareView(void);
static void DrawViewer(void);
static void LoadDir(void);
static void PollOpenIntent(void);

/* ---------------------------------------------------------------- helpers */

static const char* Tr(const char* en, const char* zh) {
    if (api != NULL && api->language != NULL && api->language[0] == 'z' &&
        api->language[1] == 'h') {
        return zh;
    }
    return en;
}

static void Copy(char* out, size_t cap, const char* text) {
    size_t i = 0;
    if (cap == 0) {
        return;
    }
    if (text == NULL) {
        out[0] = '\0';
        return;
    }
    while (text[i] != '\0' && i + 1 < cap) {
        out[i] = text[i];
        ++i;
    }
    out[i] = '\0';
}

static int32_t Append(char* out, int32_t at, int32_t cap, const char* text) {
    if (cap <= 0) {
        return 0;
    }
    if (at > cap - 1) {
        at = cap - 1;
    }
    while (text != NULL && *text != '\0' && at < cap - 1) {
        out[at++] = *text++;
    }
    out[at] = '\0';
    return at;
}

static int32_t AppendInt(char* out, int32_t at, int32_t cap, int32_t value) {
    char digits[12];
    int32_t n = 0;
    int32_t v = value;
    if (v < 0) {
        if (at < cap - 1) {
            out[at++] = '-';
        }
        v = -v;
    }
    do {
        digits[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v > 0 && n < (int32_t)sizeof(digits));
    while (n > 0) {
        if (at >= cap - 1) {
            break;
        }
        out[at++] = digits[--n];
    }
    if (cap > 0) {
        out[at < cap ? at : cap - 1] = '\0';
    }
    return at;
}

static void RequestRefresh(uint32_t mode) {
    if (api != NULL && MOS_HAS_FIELD(api, display_refresh) && api->display_refresh != NULL) {
        api->display_refresh(api->host_context, mode);
    }
}

static void SetStatus(const char* text) {
    Copy(s_status, sizeof(s_status), text != NULL ? text : "");
    if (api != NULL && s_status_label != NULL && api->set_text != NULL) {
        api->set_text(api->host_context, s_status_label, s_status);
    }
}

static void SetStatusMessage(const char* msg, bool fresh) {
    if (fresh) {
        Copy(s_intent_message, sizeof(s_intent_message), msg);
        s_intent_fresh = true;
    }
    SetStatus(msg);
}

static void UserRelDisplay(const char* rel, char* out, size_t cap) {
    int32_t at = 0;
    if (cap == 0) {
        return;
    }
    out[0] = '\0';
    at = Append(out, at, (int32_t)cap, "user:/");
    (void)Append(out, at, (int32_t)cap, rel != NULL ? rel : "");
}

static void FormatPathMessage(char* out, size_t cap, const char* prefix,
                              const char* public_path, const char* suffix) {
    char loc[80];
    if (public_path != NULL && strncmp(public_path, "user/", 5) == 0) {
        files_breadcrumb(loc, sizeof(loc), "user:/", public_path + 5);
    } else {
        files_breadcrumb(loc, sizeof(loc), "shared:/", public_path != NULL ? public_path : "");
    }
    int32_t at = 0;
    out[0] = '\0';
    at = Append(out, at, (int32_t)cap, prefix);
    at = Append(out, at, (int32_t)cap, loc);
    (void)Append(out, at, (int32_t)cap, suffix);
}

static void SetPathMessage(const char* prefix, const char* public_path, const char* suffix,
                           bool fresh) {
    char msg[200];
    FormatPathMessage(msg, sizeof(msg), prefix, public_path, suffix);
    SetStatusMessage(msg, fresh);
}

static void HideEditKeyboard(void) {
    if (api != NULL && s_edit_field != NULL && api->show_keyboard != NULL) {
        api->show_keyboard(api->host_context, s_edit_field, false);
    }
}

/* ------------------------------------------------------------- UI state */

static void UpdateModeButton(void) {
    if (api == NULL || s_mode_btn == NULL || api->set_text == NULL) {
        return;
    }
    api->set_text(api->host_context, s_mode_btn,
                  s_library ? Tr("User files", "用户文件") : Tr("Library", "资料库"));
}

static void ApplyVisibility(void) {
    if (api == NULL || api->set_visible == NULL) {
        return;
    }
    void* host = api->host_context;
    bool browse = s_screen == SCREEN_BROWSE;
    bool lib = browse && s_library;
    bool view = s_screen == SCREEN_VIEW;
    bool act = s_screen == SCREEN_ACTIONS;
    bool edit = s_screen == SCREEN_EDIT;
    bool conf = s_screen == SCREEN_CONFIRM;

    api->set_visible(host, s_title, true);
    api->set_visible(host, s_mode_btn, true);
    api->set_visible(host, s_close_btn, true);
    api->set_visible(host, s_path_label, true);
    api->set_visible(host, s_status_label, true);

    api->set_visible(host, s_up_btn, browse);
    api->set_visible(host, s_refresh_btn, browse);
    api->set_visible(host, s_newfolder_btn, browse && !s_library);
    api->set_visible(host, s_manage_btn, browse && !s_library);
    api->set_visible(host, s_list, browse && !s_library);

    api->set_visible(host, s_lib_info, lib);
    api->set_visible(host, s_lib_path, lib);
    api->set_visible(host, s_lib_open, lib);

    api->set_visible(host, s_view_title, view);
    api->set_visible(host, s_canvas, view);
    api->set_visible(host, s_view_prev, view);
    api->set_visible(host, s_view_next, view);
    api->set_visible(host, s_view_more, view && s_view_shared && s_view_more_avail);
    api->set_visible(host, s_view_back, view);

    api->set_visible(host, s_act_title, act);
    api->set_visible(host, s_act_detail, act);
    api->set_visible(host, s_act_rename, act);
    api->set_visible(host, s_act_move, act);
    api->set_visible(host, s_act_delete, act);
    api->set_visible(host, s_act_back, act);

    api->set_visible(host, s_edit_title, edit);
    api->set_visible(host, s_edit_detail, edit);
    api->set_visible(host, s_edit_field, edit);
    api->set_visible(host, s_edit_ok, edit);
    api->set_visible(host, s_edit_cancel, edit);

    api->set_visible(host, s_confirm_title, conf);
    api->set_visible(host, s_confirm_detail, conf);
    api->set_visible(host, s_confirm_ok, conf);
    api->set_visible(host, s_confirm_cancel, conf);
}

static void GoScreen(screen_kind_t screen) {
    s_screen = screen;
    s_viewer = (screen == SCREEN_VIEW);
    ApplyVisibility();
}

static void ShowBrowseWidgets(void) {
    GoScreen(SCREEN_BROWSE);
}

static void UpdatePathLabel(void) {
    if (api == NULL || s_path_label == NULL || api->set_text == NULL) {
        return;
    }
    char text[120];
    if (s_library) {
        files_breadcrumb(text, sizeof(text), "shared:/", s_shared_path);
    } else {
        files_breadcrumb(text, sizeof(text), "user:/", s_path);
    }
    api->set_text(api->host_context, s_path_label, text);
}

/* ------------------------------------------------------------- browser */

static int32_t ListDirPath(char* out, size_t cap, const char* rel) {
    int32_t at = 0;
    if (cap == 0) {
        return 0;
    }
    out[0] = '\0';
    at = Append(out, at, (int32_t)cap, "user");
    if (rel != NULL && rel[0] != '\0') {
        at = Append(out, at, (int32_t)cap, "/");
        (void)Append(out, at, (int32_t)cap, rel);
    }
    return at;
}

/* Checks a destination folder's real listing for a name collision (exact or
 * ASCII case-insensitive, matching common FAT collisions). */
static bool DirHasName(const char* dir_rel, const char* name, bool* found, mos_result_t* err) {
    if (found != NULL) {
        *found = false;
    }
    if (err != NULL) {
        *err = MOS_OK;
    }
    if (dir_rel == NULL || name == NULL || !files_dir_rel_valid(dir_rel, false) ||
        !files_name_valid(name, true)) {
        if (err != NULL) {
            *err = MOS_ERR_INVALID;
        }
        return false;
    }
    if (api == NULL || api->dir_list == NULL) {
        if (err != NULL) {
            *err = MOS_ERR_UNSUPPORTED;
        }
        return false;
    }
    char dir_path[FILE_PATH_MAX + 16];
    (void)ListDirPath(dir_path, sizeof(dir_path), dir_rel);
    int32_t len = api->dir_list(api->host_context, dir_path, s_check_json, sizeof(s_check_json));
    if (len < 0) {
        if (err != NULL) {
            *err = (mos_result_t)len;
        }
        return false;
    }
    if ((uint32_t)len >= sizeof(s_check_json)) {
        if (err != NULL) {
            *err = MOS_ERR_NOMEM;
        }
        return false;
    }
    int32_t count = 0;
    int32_t skipped = 0;
    if (!files_parse_list_ex(s_check_json, len, s_check_entries, FILE_LIST_MAX, &count,
                             &skipped) || skipped != 0 || count >= FILE_LIST_MAX) {
        /* Refuse mutation if the bounded collision scan is incomplete. */
        if (err != NULL) {
            *err = MOS_ERR_INVALID;
        }
        return false;
    }
    for (int32_t i = 0; i < count; ++i) {
        if (files_name_ci_equal(s_check_entries[i].name, name)) {
            if (found != NULL) {
                *found = true;
            }
            break;
        }
    }
    return true;
}

static void RowText(const file_entry_t* entry, char* out, size_t cap) {
    char safe[60];
    char stamp[8];
    files_ellipsize_utf8(entry->name, safe, sizeof(safe), 48);
    files_type_stamp(entry->name, entry->dir, stamp, sizeof(stamp));
    int32_t at = 0;
    out[0] = '\0';
    at = Append(out, at, (int32_t)cap, safe);
    if (entry->dir) {
        at = Append(out, at, (int32_t)cap, "/");
    }
    at = Append(out, at, (int32_t)cap, "   [");
    at = Append(out, at, (int32_t)cap, stamp);
    at = Append(out, at, (int32_t)cap, "]");
    if (!entry->dir) {
        char size[24];
        files_format_size(entry->size, size, sizeof(size));
        at = Append(out, at, (int32_t)cap, "   ");
        (void)Append(out, at, (int32_t)cap, size);
    }
}

static void CountStatus(int32_t count, int32_t skipped) {
    char text[96];
    int32_t at = 0;
    text[0] = '\0';
    if (count == 0) {
        at = Append(text, at, (int32_t)sizeof(text), Tr("Empty folder.", "空文件夹。"));
        if (skipped > 0) {
            at = Append(text, at, (int32_t)sizeof(text), " ");
            at = AppendInt(text, at, (int32_t)sizeof(text), skipped);
            (void)Append(text, at, (int32_t)sizeof(text), Tr(" skipped.", " 项已跳过。"));
        }
    } else if (count >= FILE_LIST_MAX) {
        at = Append(text, at, (int32_t)sizeof(text),
                    Tr("Showing the first entries only.", "仅显示前若干项。"));
        if (skipped > 0) {
            at = Append(text, at, (int32_t)sizeof(text), " ");
            at = AppendInt(text, at, (int32_t)sizeof(text), skipped);
            (void)Append(text, at, (int32_t)sizeof(text), Tr(" skipped.", " 项已跳过。"));
        }
    } else {
        at = AppendInt(text, at, (int32_t)sizeof(text), count);
        at = Append(text, at, (int32_t)sizeof(text), Tr(" items", " 项"));
        if (skipped > 0) {
            at = Append(text, at, (int32_t)sizeof(text), " - ");
            at = AppendInt(text, at, (int32_t)sizeof(text), skipped);
            (void)Append(text, at, (int32_t)sizeof(text), Tr(" skipped", " 项已跳过"));
        }
    }
    if (at >= 0) {
        text[sizeof(text) - 1] = '\0';
    }
    SetStatus(text);
}

static void LoadDir(void) {
    void* host = api->host_context;
    s_entry_count = 0;
    s_load_ok = false;
    if (api->clear != NULL) {
        api->clear(host, s_list);
    }

    if ((api->caps & MOS_CAP_STORAGE) == 0) {
        SetStatus(Tr("Storage is not available on this device.", "此设备没有可用存储。"));
        RequestRefresh(MOS_REFRESH_FULL);
        return;
    }
    if (api->dir_list == NULL) {
        SetStatus(Tr("Could not read the folder.", "无法读取文件夹。"));
        RequestRefresh(MOS_REFRESH_FULL);
        return;
    }

    char dir_path[FILE_PATH_MAX + 16];
    (void)ListDirPath(dir_path, sizeof(dir_path), s_path);

    int32_t length = api->dir_list(host, dir_path, s_json, sizeof(s_json));
    if (length == MOS_ERR_IO && s_path[0] == '\0' &&
        MOS_HAS_FIELD(api, dir_create) && api->dir_create != NULL) {
        /* The firmware creates user/ at runtime; the simulator/preview may not
         * have it yet. Creating the canonical root is the only implicit write. */
        int32_t mk = api->dir_create(host, "user");
        if (mk == MOS_OK) {
            length = api->dir_list(host, dir_path, s_json, sizeof(s_json));
        } else if (mk == MOS_ERR_DENIED) {
            SetStatus(Tr("Permission denied for user files.", "用户文件访问被拒绝。"));
            RequestRefresh(MOS_REFRESH_FULL);
            return;
        }
    }
    if (length < 0) {
        if (length == MOS_ERR_IO) {
            SetStatus(Tr("SD card not found or not mounted.", "未找到 SD 卡或未挂载。"));
        } else if (length == MOS_ERR_NOMEM) {
            SetStatus(Tr("This folder is too large to list.", "文件夹过大，无法列出。"));
        } else if (length == MOS_ERR_DENIED) {
            SetStatus(Tr("Permission denied for user files.", "用户文件访问被拒绝。"));
        } else {
            SetStatus(Tr("Could not read the folder.", "无法读取文件夹。"));
        }
        RequestRefresh(MOS_REFRESH_FULL);
        return;
    }
    if ((uint32_t)length >= (uint32_t)sizeof(s_json)) {
        SetStatus(Tr("This folder is too large to list.", "文件夹过大，无法列出。"));
        RequestRefresh(MOS_REFRESH_FULL);
        return;
    }

    int32_t parsed = 0;
    int32_t skipped = 0;
    if (!files_parse_list_ex(s_json, length, s_entries, FILE_LIST_MAX, &parsed, &skipped)) {
        SetStatus(Tr("Bad folder listing from the host.", "主机返回的目录数据无效。"));
        RequestRefresh(MOS_REFRESH_FULL);
        return;
    }
    files_sort_entries(s_entries, parsed);
    int32_t visible = 0;
    for (int32_t i = 0; i < parsed; ++i) {
        if (files_ui_name_ok(s_entries[i].name)) {
            if (visible != i) {
                s_entries[visible] = s_entries[i];
            }
            ++visible;
        } else {
            ++skipped;
        }
    }
    s_entry_count = visible;
    for (int32_t i = 0; i < visible; ++i) {
        char row[160];
        RowText(&s_entries[i], row, sizeof(row));
        if (api->list_row_add != NULL) {
            (void)api->list_row_add(host, s_list, row);
        }
    }
    s_load_ok = true;
    CountStatus(visible, skipped);
    RequestRefresh(MOS_REFRESH_PARTIAL);
}

/* ---------------------------------------------------------------- viewer */

static void ComputePages(void) {
    if (s_line_count <= 0) {
        s_lines_per_page = 1;
        s_page = 0;
        return;
    }
    if (s_line_h <= 0) {
        s_line_h = 20;
    }
    int32_t usable = s_canvas_h - 16;
    int32_t per = usable / s_line_h;
    if (per < 1) {
        per = 1;
    }
    s_lines_per_page = per;
    if (s_line_count <= per) {
        s_page = 0;
    }
}

static int32_t PageCount(void) {
    if (s_line_count <= 0 || s_lines_per_page <= 0) {
        return 1;
    }
    return (s_line_count + s_lines_per_page - 1) / s_lines_per_page;
}

static void UpdatePageChrome(void) {
    void* host = api->host_context;
    char loc[80];
    char stamp[8];
    files_type_stamp(s_view_path, false, stamp, sizeof(stamp));
    if (s_view_shared) {
        files_breadcrumb(loc, sizeof(loc), "shared:/", s_view_path);
    } else if (strncmp(s_view_path, "user/", 5) == 0) {
        files_breadcrumb(loc, sizeof(loc), "user:/", s_view_path + 5);
    } else {
        files_breadcrumb(loc, sizeof(loc), "user:/", s_view_path);
    }
    char text[160];
    int32_t at = 0;
    text[0] = '\0';
    at = Append(text, at, (int32_t)sizeof(text), stamp);
    at = Append(text, at, (int32_t)sizeof(text), "  ");
    at = Append(text, at, (int32_t)sizeof(text), loc);
    if (s_view_len > 0) {
        char size[24];
        files_format_size(s_view_len, size, sizeof(size));
        at = Append(text, at, (int32_t)sizeof(text), "  ");
        at = Append(text, at, (int32_t)sizeof(text), size);
        if (s_view_more_avail) {
            (void)Append(text, at, (int32_t)sizeof(text), "+");
        }
    }
    if (api->set_text != NULL) {
        api->set_text(host, s_view_title, text);
    }

    char page[48];
    at = 0;
    page[0] = '\0';
    if (s_view_binary) {
        at = Append(page, at, (int32_t)sizeof(page), Tr("Binary file", "二进制文件"));
    } else if (s_line_count == 0) {
        at = Append(page, at, (int32_t)sizeof(page), Tr("Empty file", "空文件"));
    } else {
        at = Append(page, at, (int32_t)sizeof(page), Tr("Page ", "第 "));
        at = AppendInt(page, at, (int32_t)sizeof(page), s_page + 1);
        at = Append(page, at, (int32_t)sizeof(page), " / ");
        (void)AppendInt(page, at, (int32_t)sizeof(page), PageCount());
    }
    if (at >= 0) {
        page[sizeof(page) - 1] = '\0';
    }
    SetStatus(page);
}

static void DrawViewer(void) {
    void* host = api->host_context;
    if (api->canvas_clear != NULL) {
        api->canvas_clear(host, s_canvas, 255);
    }

    if (s_view_binary) {
        char text[64];
        int32_t at = 0;
        text[0] = '\0';
        at = Append(text, at, (int32_t)sizeof(text),
                    Tr("Binary file - preview not available", "二进制文件"));
        if (api->canvas_text != NULL) {
            api->canvas_text(host, s_canvas, s_font, 16, 16, text, 0);
        }
    } else if (s_line_count == 0) {
        if (api->canvas_text != NULL) {
            api->canvas_text(host, s_canvas, s_font, 16, 16, Tr("Empty file", "空文件"), 0);
        }
    } else {
        int32_t first = s_page * s_lines_per_page;
        int32_t top = 8;
        for (int32_t i = 0; i < s_lines_per_page; ++i) {
            int32_t line = first + i;
            if (line >= s_line_count) {
                break;
            }
            int32_t start = s_lines[line];
            int32_t end = (line + 1 < s_line_count) ? s_lines[line + 1] : s_view_len;
            if (start < 0) {
                start = 0;
            }
            if (end > s_view_len) {
                end = s_view_len;
            }
            char line_buf[LINE_BUF];
            int32_t at = 0;
            for (int32_t p = start; p < end && at < LINE_BUF - 1; ++p) {
                char c = s_view[p];
                if (c == '\n' || c == '\r') {
                    break;
                }
                line_buf[at++] = c;
            }
            line_buf[at] = '\0';
            if (api->canvas_text != NULL) {
                api->canvas_text(host, s_canvas, s_font, 12, top + i * s_line_h, line_buf, 0);
            }
        }
    }
    if (api->canvas_commit != NULL) {
        api->canvas_commit(host, s_canvas);
    }

    if (api->set_enabled != NULL) {
        api->set_enabled(host, s_view_prev, s_page > 0);
        api->set_enabled(host, s_view_next, s_page + 1 < PageCount());
    }
    if (api->set_visible != NULL) {
        api->set_visible(host, s_view_more, s_view_shared && s_view_more_avail);
    }
    UpdatePageChrome();
}

static void PrepareView(void) {
    void* host = api->host_context;
    s_view_binary = files_looks_binary((const uint8_t*)s_view, s_view_len);
    s_line_count = 0;
    s_page = 0;
    if (!s_view_binary) {
        int32_t width = s_canvas_w - 24;
        if (width < 40) {
            width = 40;
        }
        if (MOS_HAS_FIELD(api, text_wrap) && api->text_wrap != NULL) {
            s_line_count = api->text_wrap(host, s_font, s_view, width, s_lines, MAX_LINES);
            if (s_line_count < 0) {
                s_line_count = 0;
            }
        } else if (s_view_len > 0) {
            s_lines[0] = 0;
            s_line_count = 1;
        }
    }
    int32_t text_w = 0;
    int32_t text_h = 0;
    if (api->text_measure != NULL) {
        api->text_measure(host, s_font, "Ag", 0, &text_w, &text_h);
    }
    (void)text_w;
    s_line_h = text_h > 0 ? text_h + 4 : 24;
    ComputePages();

    GoScreen(SCREEN_VIEW);
    DrawViewer();
    RequestRefresh(MOS_REFRESH_FULL);
}

static void OpenUserTextPath(const char* public_path) {
    void* host = api->host_context;
    if ((api->caps & MOS_CAP_STORAGE) == 0) {
        SetStatus(Tr("Storage is not available on this device.", "此设备没有可用存储。"));
        return;
    }
    if (!files_user_path_valid(public_path, false)) {
        SetStatus(Tr("Invalid file path.", "文件路径无效。"));
        return;
    }
    if (api->file_open == NULL) {
        SetStatus(Tr("Opening files is not supported by this host.", "此主机不支持打开文件。"));
        return;
    }
    void* file = api->file_open(host, public_path, MOS_FILE_READ);
    if (file == NULL) {
        SetStatus(Tr("Could not open the file.", "无法打开文件。"));
        return;
    }
    int64_t size = 0;
    if (MOS_HAS_FIELD(api, file_size) && api->file_size != NULL) {
        size = api->file_size(host, file);
    }
    int32_t length = 0;
    bool read_err = false;
    while (length < VIEW_CAP - 1) {
        int32_t chunk = VIEW_CAP - 1 - length;
        if (chunk > VIEW_CHUNK) {
            chunk = VIEW_CHUNK;
        }
        int32_t got = -1;
        if (api->file_read != NULL) {
            got = api->file_read(host, file, s_view + length, (uint32_t)chunk);
        }
        if (got < 0) {
            read_err = true;
            break;
        }
        if (got == 0) {
            break;
        }
        length += got;
        if (got < chunk) {
            break;
        }
    }
    if (api->file_close != NULL) {
        api->file_close(host, file);
    }
    s_view[length] = '\0';
    s_view_len = length;
    s_view_shared = false;
    s_view_more_avail = size > (int64_t)length;
    Copy(s_view_path, sizeof(s_view_path), public_path);
    PrepareView();
    if (read_err) {
        SetStatus(Tr("Read error - preview may be incomplete.", "读取错误，预览可能不完整。"));
        RequestRefresh(MOS_REFRESH_PARTIAL);
    }
}

/* ------------------------------------------------------- typed intents */

static void IntentUnavailableFallback(file_open_route_t route, const char* public_path,
                                      const char* prefix, bool fresh) {
    char stamp[8];
    files_type_stamp(public_path, false, stamp, sizeof(stamp));
    if (route == FILE_OPEN_NOTE || (route == FILE_OPEN_BOOK && strcmp(stamp, "TXT") == 0)) {
        OpenUserTextPath(public_path);
        return;
    }
    SetPathMessage(prefix != NULL ? prefix : Tr("No handler available for ", "无可用应用打开 "),
                   public_path, ".", fresh);
    RequestRefresh(MOS_REFRESH_PARTIAL);
}

static void TryIntentOpen(const char* public_path, file_open_route_t route) {
    if (!files_user_path_valid(public_path, false) ||
        strlen(public_path) > (size_t)MOS_INTENT_PATH_MAX) {
        SetStatus(Tr("Invalid open path.", "打开路径无效。"));
        return;
    }
    if ((api->caps & MOS_CAP_INTENTS) == 0 || !MOS_HAS_FIELD(api, intent_submit) ||
        !MOS_HAS_FIELD(api, intent_status) || api->intent_submit == NULL ||
        api->intent_status == NULL) {
        IntentUnavailableFallback(route, public_path,
                                  Tr("No handler available for ", "无可用应用打开 "), false);
        return;
    }
    mos_intent_t intent;
    memset(&intent, 0, sizeof(intent));
    intent.struct_size = (uint32_t)sizeof(intent);
    intent.version = MOS_INTENT_VERSION;
    intent.action = route == FILE_OPEN_NOTE
                        ? (uint32_t)MOS_INTENT_OPEN_PATH
                        : (route == FILE_OPEN_BOOK ? (uint32_t)MOS_INTENT_OPEN_BOOK
                                                   : (uint32_t)MOS_INTENT_OPEN_FILE);
    intent.flags = 0;
    intent.chapter_index = -1;
    intent.page = -1;
    intent.reserved0 = 0;
    Copy(intent.path, sizeof(intent.path), public_path);

    uint32_t req = 0;
    mos_result_t rc = api->intent_submit(api->host_context, &intent, (uint32_t)sizeof(intent),
                                         &req);
    if (rc == MOS_OK && req != 0) {
        s_open_pending = true;
        s_open_req_id = req;
        s_open_action = intent.action;
        s_open_route = route;
        Copy(s_open_path, sizeof(s_open_path), public_path);
        SetPathMessage(Tr("Opening ", "正在打开 "), public_path,
                       Tr(" - Refresh to check.", " - 刷新查看。"), false);
        RequestRefresh(MOS_REFRESH_PARTIAL);
        return;
    }
    if (rc == MOS_ERR_BUSY) {
        SetPathMessage(Tr("Open request busy for ", "打开请求忙："), public_path, ".", false);
        RequestRefresh(MOS_REFRESH_PARTIAL);
        return;
    }
    if (rc == MOS_ERR_DENIED) {
        IntentUnavailableFallback(route, public_path,
                                  Tr("Permission denied for ", "无权限打开 "), false);
        return;
    }
    IntentUnavailableFallback(route, public_path,
                              Tr("No handler available for ", "无可用应用打开 "), false);
}

static void PollOpenIntent(void) {
    if (!s_open_pending || api == NULL) {
        return;
    }
    if (!MOS_HAS_FIELD(api, intent_status) || api->intent_status == NULL) {
        file_open_route_t route = s_open_route;
        char path[FILE_PATH_MAX + 1];
        Copy(path, sizeof(path), s_open_path);
        s_open_pending = false;
        s_open_req_id = 0;
        s_open_action = 0;
        IntentUnavailableFallback(route, path, Tr("No handler available for ", "无可用应用打开 "),
                                  true);
        return;
    }
    mos_intent_result_t res;
    memset(&res, 0, sizeof(res));
    res.struct_size = (uint32_t)sizeof(res);
    res.version = MOS_INTENT_VERSION;
    mos_result_t rc = api->intent_status(api->host_context, &res, (uint32_t)sizeof(res));
    if (rc != MOS_OK) {
        if (rc == MOS_ERR_UNSUPPORTED || rc == MOS_ERR_DENIED) {
            file_open_route_t route = s_open_route;
            char path[FILE_PATH_MAX + 1];
            Copy(path, sizeof(path), s_open_path);
            s_open_pending = false;
            s_open_req_id = 0;
            s_open_action = 0;
            IntentUnavailableFallback(route, path,
                                      Tr("No handler available for ", "无可用应用打开 "), true);
        }
        return;
    }
    if (res.request_id != s_open_req_id || res.action != s_open_action) {
        return; /* stale/foreign completion: ignore */
    }
    if (res.state == MOS_INTENT_STATE_PENDING) {
        SetPathMessage(Tr("Still waiting for handler: ", "仍在等待处理程序："), s_open_path, ".",
                       true);
        return;
    }
    if (res.state == MOS_INTENT_STATE_IDLE) {
        return;
    }
    if (res.state != MOS_INTENT_STATE_DONE) {
        return;
    }
    uint32_t outcome = res.outcome;
    file_open_route_t route = s_open_route;
    char path[FILE_PATH_MAX + 1];
    Copy(path, sizeof(path), s_open_path);
    s_open_pending = false;
    s_open_req_id = 0;
    s_open_action = 0;
    if (outcome == MOS_INTENT_OUTCOME_OK) {
        SetPathMessage(Tr("Opened in another app: ", "已在其他应用打开："), path, ".", true);
    } else if (outcome == MOS_INTENT_OUTCOME_CANCELLED) {
        SetStatusMessage(Tr("Open cancelled.", "已取消打开。"), true);
    } else {
        IntentUnavailableFallback(route, path, Tr("No handler available for ", "无可用应用打开 "),
                                  true);
    }
}

static void OpenLibraryPath(void) {
    void* host = api->host_context;
    const char* typed = api->get_text != NULL ? api->get_text(host, s_lib_path) : NULL;
    Copy(s_shared_path, sizeof(s_shared_path), typed != NULL ? typed : "");
    if (s_shared_path[0] == '\0') {
        SetStatus(Tr("Type a library path first.", "请先输入资料库路径。"));
        return;
    }
    if ((api->caps & MOS_CAP_SHARED_FS) == 0 || !MOS_HAS_FIELD(api, shared_read_at) ||
        api->shared_read_at == NULL) {
        SetStatus(Tr("The shared library is not available.", "共享资料库不可用。"));
        UpdatePathLabel();
        return;
    }
    if (!files_shared_path_valid(s_shared_path, false)) {
        SetStatus(Tr("Invalid library path.", "资料库路径无效。"));
        UpdatePathLabel();
        return;
    }
    uint32_t read = 0;
    int32_t rc = api->shared_read_at(host, s_shared_path, 0, s_view, VIEW_CHUNK, &read);
    if (rc != MOS_OK) {
        if (rc == MOS_ERR_DENIED) {
            SetStatus(Tr("Permission denied for the shared library.", "共享资料库访问被拒绝。"));
        } else if (rc == MOS_ERR_IO) {
            SetStatus(Tr("No such file in the shared library.", "共享资料库中没有该文件。"));
        } else {
            SetStatus(Tr("Could not open that path.", "无法打开该路径。"));
        }
        return;
    }
    if (read > (uint32_t)VIEW_CHUNK) {
        read = (uint32_t)VIEW_CHUNK;
    }
    s_view_len = (int32_t)read;
    s_view[s_view_len] = '\0';
    s_view_shared = true;
    s_view_more_avail = read == (uint32_t)VIEW_CHUNK;
    Copy(s_view_path, sizeof(s_view_path), s_shared_path);
    PrepareView();
}

static void OpenAppFile(const char* name) {
    char public_path[FILE_PATH_MAX + 8];
    if (!files_user_join(public_path, sizeof(public_path), s_path, name)) {
        SetStatus(Tr("Invalid file name.", "文件名无效。"));
        return;
    }
    file_open_route_t route = files_open_route(public_path);
    if (route == FILE_OPEN_TEXT) {
        OpenUserTextPath(public_path);
        return;
    }
    TryIntentOpen(public_path, route);
}

/* --------------------------------------------------- selection / mutation */

static void SelRelPath(char* out, size_t cap) {
    if (!files_rel_join(out, cap, s_path, s_sel_name)) {
        Copy(out, cap, s_sel_name);
    }
}

static void BuildActDetail(void) {
    char rel[FILE_PATH_MAX + 1];
    char disp[FILE_PATH_MAX + 8];
    char stamp[8];
    SelRelPath(rel, sizeof(rel));
    UserRelDisplay(rel, disp, sizeof(disp));
    files_type_stamp(s_sel_name, s_sel_dir, stamp, sizeof(stamp));
    char text[360];
    int32_t at = 0;
    text[0] = '\0';
    at = Append(text, at, (int32_t)sizeof(text), "[");
    at = Append(text, at, (int32_t)sizeof(text), stamp);
    at = Append(text, at, (int32_t)sizeof(text), "]  ");
    at = Append(text, at, (int32_t)sizeof(text), disp);
    if (!s_sel_dir) {
        char size[24];
        files_format_size(s_sel_size, size, sizeof(size));
        at = Append(text, at, (int32_t)sizeof(text), "\n");
        (void)Append(text, at, (int32_t)sizeof(text), size);
    }
    if (api->set_text != NULL) {
        api->set_text(api->host_context, s_act_detail, text);
    }
}

static void OpenActionsForSelected(void) {
    s_manage = false;
    s_mut_from_actions = true;
    if (api->set_text != NULL) {
        api->set_text(api->host_context, s_act_title,
                      Tr("Selected item", "所选项目"));
    }
    BuildActDetail();
    GoScreen(SCREEN_ACTIONS);
    UpdatePathLabel();
    SetStatus(Tr("Choose an action for this item.", "请选择操作。"));
    RequestRefresh(MOS_REFRESH_FULL);
}

static void BeginEdit(mut_kind_t kind) {
    s_mut = kind;
    s_mut_from_actions = (kind == MUT_RENAME || kind == MUT_MOVE);
    char src_disp[FILE_PATH_MAX + 8];
    char text[400];
    int32_t at = 0;
    text[0] = '\0';
    const char* title = "";
    if (kind == MUT_NEWFOLDER) {
        title = Tr("New folder", "新建文件夹");
        char folder_disp[FILE_PATH_MAX + 8];
        UserRelDisplay(s_path, folder_disp, sizeof(folder_disp));
        at = Append(text, at, (int32_t)sizeof(text),
                    Tr("Create a new folder in ", "新建文件夹于 "));
        at = Append(text, at, (int32_t)sizeof(text), folder_disp);
        (void)Append(text, at, (int32_t)sizeof(text), Tr("\nEnter a folder name:", "\n输入文件夹名称："));
    } else if (kind == MUT_RENAME) {
        title = Tr("Rename file", "重命名文件");
        UserRelDisplay(s_mut_src_rel, src_disp, sizeof(src_disp));
        at = Append(text, at, (int32_t)sizeof(text), Tr("Rename ", "重命名 "));
        at = Append(text, at, (int32_t)sizeof(text), src_disp);
        (void)Append(text, at, (int32_t)sizeof(text), Tr("\nEnter the new name:", "\n输入新名称："));
    } else {
        title = Tr("Move file", "移动文件");
        UserRelDisplay(s_mut_src_rel, src_disp, sizeof(src_disp));
        at = Append(text, at, (int32_t)sizeof(text), Tr("Move ", "移动 "));
        at = Append(text, at, (int32_t)sizeof(text), src_disp);
        (void)Append(text, at, (int32_t)sizeof(text),
                     Tr("\nDestination under user/ (archive, user/archive; empty = root):",
                        "\n目标文件夹（相对 user/，留空为根目录）："));
    }
    if (api->set_text != NULL) {
        api->set_text(api->host_context, s_edit_title, title);
        api->set_text(api->host_context, s_edit_detail, text);
        api->set_text(api->host_context, s_edit_field, "");
    }
    if (api->set_cursor != NULL) {
        api->set_cursor(api->host_context, s_edit_field, 0);
    }
    if (api->focus != NULL) {
        api->focus(api->host_context, s_edit_field);
    }
    if (api->show_keyboard != NULL) {
        api->show_keyboard(api->host_context, s_edit_field, true);
    }
    GoScreen(SCREEN_EDIT);
    UpdatePathLabel();
    SetStatus(Tr("Enter a value, then Continue.", "输入后继续。"));
    RequestRefresh(MOS_REFRESH_FULL);
}

static void SetConfirmScreen(void) {
    char title[40];
    char src_disp[FILE_PATH_MAX + 8];
    char dest_disp[FILE_PATH_MAX + 8];
    char text[520];
    int32_t at = 0;
    text[0] = '\0';
    title[0] = '\0';
    if (s_mut == MUT_NEWFOLDER) {
        Copy(title, sizeof(title), Tr("Confirm new folder", "确认新建文件夹"));
        UserRelDisplay(s_mut_dest_rel, dest_disp, sizeof(dest_disp));
        at = Append(text, at, (int32_t)sizeof(text), Tr("Create folder\n", "新建文件夹\n"));
        (void)Append(text, at, (int32_t)sizeof(text), dest_disp);
    } else if (s_mut == MUT_RENAME) {
        Copy(title, sizeof(title), Tr("Confirm rename", "确认重命名"));
        UserRelDisplay(s_mut_src_rel, src_disp, sizeof(src_disp));
        UserRelDisplay(s_mut_dest_rel, dest_disp, sizeof(dest_disp));
        at = Append(text, at, (int32_t)sizeof(text), Tr("Rename\n", "重命名\n"));
        at = Append(text, at, (int32_t)sizeof(text), src_disp);
        at = Append(text, at, (int32_t)sizeof(text), "\nto\n");
        (void)Append(text, at, (int32_t)sizeof(text), dest_disp);
    } else if (s_mut == MUT_MOVE) {
        Copy(title, sizeof(title), Tr("Confirm move", "确认移动"));
        UserRelDisplay(s_mut_src_rel, src_disp, sizeof(src_disp));
        UserRelDisplay(s_mut_dest_rel, dest_disp, sizeof(dest_disp));
        at = Append(text, at, (int32_t)sizeof(text), Tr("Move\n", "移动\n"));
        at = Append(text, at, (int32_t)sizeof(text), src_disp);
        at = Append(text, at, (int32_t)sizeof(text), "\nto\n");
        (void)Append(text, at, (int32_t)sizeof(text), dest_disp);
    } else if (s_mut == MUT_DELETE) {
        Copy(title, sizeof(title), Tr("Confirm delete", "确认删除"));
        UserRelDisplay(s_mut_src_rel, src_disp, sizeof(src_disp));
        at = Append(text, at, (int32_t)sizeof(text), Tr("Delete file\n", "删除文件\n"));
        at = Append(text, at, (int32_t)sizeof(text), src_disp);
        (void)Append(text, at, (int32_t)sizeof(text),
                     Tr("\nThis cannot be undone.", "\n此操作无法撤销。"));
    }
    if (api->set_text != NULL) {
        api->set_text(api->host_context, s_confirm_title, title);
        api->set_text(api->host_context, s_confirm_detail, text);
    }
    GoScreen(SCREEN_CONFIRM);
    UpdatePathLabel();
    SetStatus(Tr("Confirm or Cancel. Nothing changed yet.", "请确认或取消，尚未更改。"));
    RequestRefresh(MOS_REFRESH_FULL);
}

static void FinishMutation(const char* message) {
    s_mut = MUT_NONE;
    s_mut_from_actions = false;
    s_manage = false;
    s_sel_name[0] = '\0';
    s_sel_dir = false;
    s_sel_size = 0;
    ShowBrowseWidgets();
    UpdatePathLabel();
    LoadDir();
    if (s_load_ok && message != NULL) {
        SetStatus(message);
        RequestRefresh(MOS_REFRESH_PARTIAL);
    }
}

static void MapDirErrStatus(mos_result_t err) {
    if (err == MOS_ERR_DENIED) {
        SetStatus(Tr("Permission denied.", "权限被拒绝。"));
    } else if (err == MOS_ERR_IO) {
        SetStatus(Tr("Destination folder not found or unreadable.",
                     "目标文件夹不存在或无法读取。"));
    } else if (err == MOS_ERR_NOMEM) {
        SetStatus(Tr("Destination folder is too large to check.",
                     "目标文件夹过大，无法检查。"));
    } else {
        SetStatus(Tr("Could not check destination.", "无法检查目标位置。"));
    }
}

/* ---------------------------------------------------------------- input */

static void OnListRow(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if (event != MOS_EVENT_CLICK || s_library || s_screen != SCREEN_BROWSE || data == NULL) {
        /* A list-level click carries no row index. Do not treat it as row 0. */
        return;
    }
    int32_t index = *(const int32_t*)data;
    if (index < 0 || index >= s_entry_count) {
        return;
    }
    const file_entry_t* entry = &s_entries[index];
    if (s_manage) {
        Copy(s_sel_name, sizeof(s_sel_name), entry->name);
        s_sel_dir = entry->dir;
        s_sel_size = entry->size;
        OpenActionsForSelected();
        return;
    }
    if (entry->dir) {
        char next[192];
        if (!files_rel_join(next, sizeof(next), s_path, entry->name)) {
            SetStatus(Tr("Invalid folder name.", "文件夹名称无效。"));
            return;
        }
        Copy(s_path, sizeof(s_path), next);
        UpdatePathLabel();
        LoadDir();
        return;
    }
    OpenAppFile(entry->name);
}

static void OnMode(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK || api == NULL) {
        return;
    }
    s_library = !s_library;
    s_manage = false;
    HideEditKeyboard();
    s_mut = MUT_NONE;
    s_viewer = false;
    s_screen = SCREEN_BROWSE;
    UpdateModeButton();
    UpdatePathLabel();
    ApplyVisibility();
    if (!s_library) {
        LoadDir();
    } else {
        SetStatus(Tr("Read-only shared library - type a path and Open.",
                     "只读共享资料库，请输入路径后打开。"));
        RequestRefresh(MOS_REFRESH_FULL);
    }
}

static void OnUp(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK || api == NULL) {
        return;
    }
    if (s_screen != SCREEN_BROWSE) {
        if (s_screen == SCREEN_VIEW) {
            ShowBrowseWidgets();
            UpdatePathLabel();
            if (s_library) {
                SetStatus(Tr("Read-only shared library - type a path and Open.",
                             "只读共享资料库，请输入路径后打开。"));
                RequestRefresh(MOS_REFRESH_FULL);
            } else {
                LoadDir();
            }
        }
        return;
    }
    if (s_library) {
        SetStatus(Tr("Nothing above the library root.", "已到资料库根目录。"));
        return;
    }
    if (s_path[0] == '\0') {
        SetStatus(Tr("Already at the top of the user folder.", "已在用户文件根目录。"));
        return;
    }
    files_path_parent(s_path);
    UpdatePathLabel();
    LoadDir();
}

static void OnRefresh(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK || api == NULL) {
        return;
    }
    if (s_screen == SCREEN_VIEW) {
        DrawViewer();
        RequestRefresh(MOS_REFRESH_PARTIAL);
        return;
    }
    if (s_screen != SCREEN_BROWSE) {
        return;
    }
    if (s_library) {
        SetStatus(Tr("Type a path below, then Open.", "在下方输入路径后打开。"));
        return;
    }
    PollOpenIntent();
    bool fresh = s_intent_fresh;
    char saved[sizeof(s_intent_message)];
    saved[0] = '\0';
    if (fresh) {
        Copy(saved, sizeof(saved), s_intent_message);
        s_intent_fresh = false;
    }
    if (s_screen == SCREEN_VIEW) {
        return;
    }
    LoadDir();
    if (fresh && s_load_ok) {
        SetStatus(saved);
        RequestRefresh(MOS_REFRESH_PARTIAL);
    }
}

static void OnOpenLibrary(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event == MOS_EVENT_CLICK) {
        OpenLibraryPath();
    }
}

static void OnNewFolder(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (s_library) {
        SetStatus(Tr("The shared library is read-only.", "共享资料库只读。"));
        return;
    }
    if ((api->caps & MOS_CAP_STORAGE) == 0) {
        SetStatus(Tr("Storage is not available on this device.", "此设备没有可用存储。"));
        return;
    }
    if (!MOS_HAS_FIELD(api, dir_create) || api->dir_create == NULL) {
        SetStatus(Tr("This host cannot create folders.", "此主机无法新建文件夹。"));
        return;
    }
    BeginEdit(MUT_NEWFOLDER);
}

static void OnManage(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (s_library) {
        SetStatus(Tr("The shared library is read-only.", "共享资料库只读。"));
        return;
    }
    s_manage = !s_manage;
    SetStatus(s_manage ? Tr("Select an item to manage.", "选择要管理的项目。")
                       : Tr("Browse mode.", "浏览模式。"));
    RequestRefresh(MOS_REFRESH_PARTIAL);
}

static void OnClose(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK) {
        return;
    }
    if (api != NULL && api->exit != NULL) {
        api->exit(api->host_context, 0);
    }
}

static void OnViewPrev(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK || s_screen != SCREEN_VIEW || s_page <= 0) {
        return;
    }
    --s_page;
    DrawViewer();
    RequestRefresh(MOS_REFRESH_PARTIAL);
}

static void OnViewNext(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK || s_screen != SCREEN_VIEW || s_page + 1 >= PageCount()) {
        return;
    }
    ++s_page;
    DrawViewer();
    RequestRefresh(MOS_REFRESH_PARTIAL);
}

static void OnViewMore(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK || s_screen != SCREEN_VIEW || !s_view_shared ||
        !s_view_more_avail) {
        return;
    }
    if (s_view_len >= VIEW_CAP - 1) {
        SetStatus(Tr("Buffer full; open a smaller file.", "缓冲区已满。"));
        return;
    }
    if (!MOS_HAS_FIELD(api, shared_read_at) || api->shared_read_at == NULL) {
        s_view_more_avail = false;
        SetStatus(Tr("The shared library is not available.", "共享资料库不可用。"));
        return;
    }
    uint32_t read = 0;
    int32_t room = VIEW_CAP - 1 - s_view_len;
    uint32_t want = room < VIEW_CHUNK ? (uint32_t)room : (uint32_t)VIEW_CHUNK;
    int32_t rc = api->shared_read_at(api->host_context, s_view_path, s_view_len,
                                     s_view + s_view_len, want, &read);
    if (rc != MOS_OK || read == 0) {
        s_view_more_avail = false;
        SetStatus(rc == MOS_OK ? Tr("No more data.", "没有更多数据。")
                               : Tr("Could not load more data.", "无法加载更多数据。"));
        DrawViewer();
        return;
    }
    if (read > want) {
        read = want;
    }
    s_view_len += (int32_t)read;
    s_view[s_view_len] = '\0';
    s_view_more_avail = read == want;
    int32_t page = s_page;
    PrepareView();
    s_page = page;
    if (s_page >= PageCount()) {
        s_page = PageCount() - 1;
    }
    DrawViewer();
    RequestRefresh(MOS_REFRESH_PARTIAL);
}

static void OnViewBack(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK || s_screen != SCREEN_VIEW) {
        return;
    }
    ShowBrowseWidgets();
    UpdatePathLabel();
    if (s_library) {
        SetStatus(Tr("Read-only shared library - type a path and Open.",
                     "只读共享资料库，请输入路径后打开。"));
        RequestRefresh(MOS_REFRESH_FULL);
    } else {
        LoadDir();
    }
}

static void OnCanvasTouch(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if (event != MOS_EVENT_TOUCH || data == NULL || s_screen != SCREEN_VIEW) {
        return;
    }
    const mos_touch_event_t* touch = (const mos_touch_event_t*)data;
    if (touch->phase != MOS_TOUCH_UP) {
        return;
    }
    int hit = files_page_hit(touch->x, touch->y, s_canvas_w, s_canvas_h);
    if (hit == 0) {
        return;
    }
    if (hit > 0) {
        if (s_page + 1 >= PageCount()) {
            return;
        }
        ++s_page;
    } else {
        if (s_page <= 0) {
            return;
        }
        --s_page;
    }
    DrawViewer();
    RequestRefresh(MOS_REFRESH_PARTIAL);
}

static void OnActRename(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK || s_screen != SCREEN_ACTIONS) {
        return;
    }
    if (s_library) {
        SetStatus(Tr("The shared library is read-only.", "共享资料库只读。"));
        return;
    }
    if (s_sel_name[0] == '\0') {
        return;
    }
    if (s_sel_dir) {
        SetStatus(Tr("Folders cannot be renamed here.", "此处不可重命名文件夹。"));
        return;
    }
    if (!files_rel_join(s_mut_src_rel, sizeof(s_mut_src_rel), s_path, s_sel_name) ||
        !files_user_join(s_mut_src, sizeof(s_mut_src), s_path, s_sel_name)) {
        SetStatus(Tr("Invalid file path.", "文件路径无效。"));
        return;
    }
    s_mut_dest[0] = '\0';
    s_mut_dest_rel[0] = '\0';
    s_mut_dest_dir[0] = '\0';
    s_mut_name[0] = '\0';
    BeginEdit(MUT_RENAME);
}

static void OnActMove(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK || s_screen != SCREEN_ACTIONS) {
        return;
    }
    if (s_library) {
        SetStatus(Tr("The shared library is read-only.", "共享资料库只读。"));
        return;
    }
    if (s_sel_name[0] == '\0') {
        return;
    }
    if (s_sel_dir) {
        SetStatus(Tr("Only files can be moved.", "只能移动文件。"));
        return;
    }
    if (!files_rel_join(s_mut_src_rel, sizeof(s_mut_src_rel), s_path, s_sel_name) ||
        !files_user_join(s_mut_src, sizeof(s_mut_src), s_path, s_sel_name)) {
        SetStatus(Tr("Invalid file path.", "文件路径无效。"));
        return;
    }
    s_mut_dest[0] = '\0';
    s_mut_dest_rel[0] = '\0';
    s_mut_dest_dir[0] = '\0';
    s_mut_name[0] = '\0';
    BeginEdit(MUT_MOVE);
}

static void OnActDelete(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK || s_screen != SCREEN_ACTIONS) {
        return;
    }
    if (s_library) {
        SetStatus(Tr("The shared library is read-only.", "共享资料库只读。"));
        return;
    }
    if (s_sel_name[0] == '\0') {
        return;
    }
    if (s_sel_dir) {
        SetStatus(Tr("Folders cannot be deleted (no recursive delete).",
                     "不递归删除文件夹。"));
        return;
    }
    if (!files_rel_join(s_mut_src_rel, sizeof(s_mut_src_rel), s_path, s_sel_name) ||
        !files_user_join(s_mut_src, sizeof(s_mut_src), s_path, s_sel_name)) {
        SetStatus(Tr("Invalid file path.", "文件路径无效。"));
        return;
    }
    s_mut = MUT_DELETE;
    s_mut_from_actions = true;
    SetConfirmScreen();
}

static void OnActBack(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK || s_screen != SCREEN_ACTIONS) {
        return;
    }
    s_sel_name[0] = '\0';
    s_sel_dir = false;
    s_sel_size = 0;
    s_mut_from_actions = false;
    s_mut = MUT_NONE;
    ShowBrowseWidgets();
    UpdatePathLabel();
    LoadDir();
}

static void OnEditOk(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK || s_screen != SCREEN_EDIT) {
        return;
    }
    if (s_library) {
        SetStatus(Tr("The shared library is read-only.", "共享资料库只读。"));
        return;
    }
    const char* typed = api->get_text != NULL ? api->get_text(api->host_context, s_edit_field)
                                               : NULL;
    char input[144];
    Copy(input, sizeof(input), typed != NULL ? typed : "");
    if (s_mut == MUT_NEWFOLDER) {
        if (!files_name_valid(input, false)) {
            SetStatus(Tr("Invalid folder name.", "文件夹名称无效。"));
            return;
        }
        if (!files_user_join(s_mut_dest, sizeof(s_mut_dest), s_path, input) ||
            !files_rel_join(s_mut_dest_rel, sizeof(s_mut_dest_rel), s_path, input)) {
            SetStatus(Tr("Invalid folder path.", "文件夹路径无效。"));
            return;
        }
        bool found = false;
        mos_result_t err = MOS_OK;
        if (!DirHasName(s_path, input, &found, &err)) {
            MapDirErrStatus(err);
            return;
        }
        if (found) {
            SetStatus(Tr("That name already exists.", "该名称已存在。"));
            return;
        }
        Copy(s_mut_dest_dir, sizeof(s_mut_dest_dir), s_path);
        Copy(s_mut_name, sizeof(s_mut_name), input);
        s_mut_from_actions = false;
        SetConfirmScreen();
        return;
    }
    if (s_mut == MUT_RENAME) {
        if (!files_name_valid(input, false)) {
            SetStatus(Tr("Invalid file name.", "文件名无效。"));
            return;
        }
        if (strcmp(input, s_sel_name) == 0) {
            SetStatus(Tr("Name unchanged.", "名称未更改。"));
            return;
        }
        if (!files_user_join(s_mut_dest, sizeof(s_mut_dest), s_path, input) ||
            !files_rel_join(s_mut_dest_rel, sizeof(s_mut_dest_rel), s_path, input)) {
            SetStatus(Tr("Invalid file path.", "文件路径无效。"));
            return;
        }
        bool found = false;
        mos_result_t err = MOS_OK;
        if (!DirHasName(s_path, input, &found, &err)) {
            MapDirErrStatus(err);
            return;
        }
        if (found) {
            SetStatus(Tr("That name already exists.", "该名称已存在。"));
            return;
        }
        Copy(s_mut_dest_dir, sizeof(s_mut_dest_dir), s_path);
        Copy(s_mut_name, sizeof(s_mut_name), input);
        SetConfirmScreen();
        return;
    }
    if (s_mut == MUT_MOVE) {
        char dest_dir[FILE_PATH_MAX + 1];
        if (!files_normalize_user_dir(input, dest_dir, sizeof(dest_dir))) {
            SetStatus(Tr("Invalid destination path.", "目标路径无效。"));
            return;
        }
        if (!files_user_join(s_mut_dest, sizeof(s_mut_dest), dest_dir, s_sel_name) ||
            !files_rel_join(s_mut_dest_rel, sizeof(s_mut_dest_rel), dest_dir, s_sel_name)) {
            SetStatus(Tr("Invalid destination path.", "目标路径无效。"));
            return;
        }
        if (strcmp(s_mut_dest_rel, s_mut_src_rel) == 0) {
            SetStatus(Tr("Source and destination are the same.", "源与目标相同。"));
            return;
        }
        bool found = false;
        mos_result_t err = MOS_OK;
        if (!DirHasName(dest_dir, s_sel_name, &found, &err)) {
            MapDirErrStatus(err);
            return;
        }
        if (found) {
            SetStatus(Tr("Destination already has that name.", "目标处已有同名文件。"));
            return;
        }
        Copy(s_mut_dest_dir, sizeof(s_mut_dest_dir), dest_dir);
        Copy(s_mut_name, sizeof(s_mut_name), s_sel_name);
        SetConfirmScreen();
        return;
    }
}

static void OnEditCancel(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK || s_screen != SCREEN_EDIT) {
        return;
    }
    HideEditKeyboard();
    s_mut = MUT_NONE;
    if (s_mut_from_actions) {
        BuildActDetail();
        GoScreen(SCREEN_ACTIONS);
        SetStatus(Tr("Cancelled. Nothing changed.", "已取消，未做更改。"));
        RequestRefresh(MOS_REFRESH_PARTIAL);
    } else {
        s_mut_from_actions = false;
        ShowBrowseWidgets();
        UpdatePathLabel();
        SetStatus(Tr("Cancelled. Nothing changed.", "已取消，未做更改。"));
        RequestRefresh(MOS_REFRESH_PARTIAL);
    }
}

static void OnConfirmCancel(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK || s_screen != SCREEN_CONFIRM) {
        return;
    }
    HideEditKeyboard();
    s_mut = MUT_NONE;
    if (s_mut_from_actions) {
        BuildActDetail();
        GoScreen(SCREEN_ACTIONS);
        SetStatus(Tr("Cancelled. Nothing changed.", "已取消，未做更改。"));
        RequestRefresh(MOS_REFRESH_PARTIAL);
    } else {
        s_mut_from_actions = false;
        ShowBrowseWidgets();
        UpdatePathLabel();
        SetStatus(Tr("Cancelled. Nothing changed.", "已取消，未做更改。"));
        RequestRefresh(MOS_REFRESH_PARTIAL);
    }
}

static void OnConfirmOk(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)data;
    (void)context;
    if (event != MOS_EVENT_CLICK || s_screen != SCREEN_CONFIRM) {
        return;
    }
    if (s_library) {
        SetStatus(Tr("The shared library is read-only.", "共享资料库只读。"));
        return;
    }
    if (s_mut == MUT_NONE) {
        ShowBrowseWidgets();
        return;
    }
    if ((api->caps & MOS_CAP_STORAGE) == 0) {
        FinishMutation(Tr("Storage is not available on this device.", "此设备没有可用存储。"));
        return;
    }
    const char* done = NULL;
    if (s_mut == MUT_NEWFOLDER) {
        if (!MOS_HAS_FIELD(api, dir_create) || api->dir_create == NULL) {
            FinishMutation(Tr("This host cannot create folders.", "此主机无法新建文件夹。"));
            return;
        }
        if (!files_user_path_valid(s_mut_dest, false) ||
            !files_name_valid(s_mut_name, false)) {
            FinishMutation(Tr("Invalid folder path.", "文件夹路径无效。"));
            return;
        }
        bool found = false;
        mos_result_t err = MOS_OK;
        if (!DirHasName(s_mut_dest_dir, s_mut_name, &found, &err)) {
            FinishMutation(Tr("Could not check destination.", "无法检查目标位置。"));
            return;
        }
        if (found) {
            FinishMutation(Tr("That name already exists. Nothing changed.",
                              "该名称已存在，未做更改。"));
            return;
        }
        int32_t rc = api->dir_create(api->host_context, s_mut_dest);
        if (rc == MOS_OK) {
            done = Tr("Folder created.", "文件夹已创建。");
        } else if (rc == MOS_ERR_DENIED) {
            done = Tr("Permission denied. Nothing changed.", "权限被拒绝，未做更改。");
        } else if (rc == MOS_ERR_UNSUPPORTED) {
            done = Tr("This host cannot create folders.", "此主机无法新建文件夹。");
        } else {
            done = Tr("Could not create folder. Nothing changed.",
                      "无法创建文件夹，未做更改。");
        }
        FinishMutation(done);
        return;
    }
    if (s_mut == MUT_RENAME || s_mut == MUT_MOVE) {
        if (!files_user_path_valid(s_mut_src, false) ||
            !files_user_path_valid(s_mut_dest, false)) {
            FinishMutation(Tr("Invalid file path.", "文件路径无效。"));
            return;
        }
        if (api->file_rename == NULL) {
            FinishMutation(Tr("This host cannot rename or move files.",
                              "此主机无法重命名或移动文件。"));
            return;
        }
        bool found = false;
        mos_result_t err = MOS_OK;
        if (!DirHasName(s_mut_dest_dir, s_mut_name, &found, &err)) {
            FinishMutation(Tr("Could not check destination.", "无法检查目标位置。"));
            return;
        }
        if (found) {
            FinishMutation(Tr("Destination already exists. Nothing changed.",
                              "目标已存在，未做更改。"));
            return;
        }
        mos_result_t rc = api->file_rename(api->host_context, s_mut_src, s_mut_dest);
        if (rc == MOS_OK) {
            done = s_mut == MUT_MOVE ? Tr("Moved.", "已移动。") : Tr("Renamed.", "已重命名。");
        } else if (rc == MOS_ERR_DENIED) {
            done = Tr("Permission denied. Nothing changed.", "权限被拒绝，未做更改。");
        } else if (rc == MOS_ERR_UNSUPPORTED) {
            done = Tr("Destination exists or is not a file. Nothing changed.",
                      "目标已存在或不是文件，未做更改。");
        } else {
            done = Tr("Rename failed. Original kept.", "重命名失败，原文件保留。");
        }
        FinishMutation(done);
        return;
    }
    if (s_mut == MUT_DELETE) {
        if (!files_user_path_valid(s_mut_src, false)) {
            FinishMutation(Tr("Invalid file path.", "文件路径无效。"));
            return;
        }
        if (api->file_remove == NULL) {
            FinishMutation(Tr("This host cannot delete files.", "此主机无法删除文件。"));
            return;
        }
        mos_result_t rc = api->file_remove(api->host_context, s_mut_src);
        if (rc == MOS_OK) {
            done = Tr("Deleted.", "已删除。");
        } else if (rc == MOS_ERR_DENIED) {
            done = Tr("Permission denied. Nothing deleted.", "权限被拒绝，未删除。");
        } else {
            done = Tr("Delete failed. File kept.", "删除失败，文件保留。");
        }
        FinishMutation(done);
    }
}

/* ---------------------------------------------------------------- layout */

static void BuildUi(void) {
    void* host = api->host_context;
    void* root = api->root(host);
    int32_t pad = s_w / 28;
    if (pad < 12) {
        pad = 12;
    }
    if (pad > 24) {
        pad = 24;
    }
    int32_t gap = pad / 2;
    int32_t title_h = s_h / 24;
    if (title_h < 44) {
        title_h = 44;
    }
    if (title_h > 48) {
        title_h = 48;
    }
    int32_t button_h = s_h / 20;
    if (button_h < 44) {
        button_h = 44;
    }
    if (button_h > 56) {
        button_h = 56;
    }
    int32_t path_h = s_h / 44;
    if (path_h < 22) {
        path_h = 22;
    }
    if (path_h > 30) {
        path_h = 30;
    }
    int32_t status_h = s_h / 32;
    if (status_h < 34) {
        status_h = 34;
    }
    if (status_h > 44) {
        status_h = 44;
    }

    int32_t close_w = s_w / 6;
    if (close_w < 88) {
        close_w = 88;
    }
    if (close_w > 120) {
        close_w = 120;
    }
    int32_t mode_w = s_w / 4;
    if (mode_w < 132) {
        mode_w = 132;
    }
    if (mode_w > 180) {
        mode_w = 180;
    }
    int32_t close_x = s_w - pad - close_w;
    int32_t mode_x = close_x - gap - mode_w;
    int32_t title_w = mode_x - gap - pad;

    s_title = api->label(host, root, (mos_rect_t){pad, pad, title_w, title_h},
                         Tr("Files", "文件"));
    mos_style_t title_style = {title_h * 3 / 4, MOS_ALIGN_LEFT, 8, 0, false};
    api->set_style(host, s_title, &title_style);

    s_mode_btn = api->button(host, root, (mos_rect_t){mode_x, pad, mode_w, title_h},
                             Tr("Library", "资料库"), OnMode, NULL);
    mos_style_t header_btn_style = {title_h / 2, MOS_ALIGN_CENTER, 8, 1, false};
    api->set_style(host, s_mode_btn, &header_btn_style);

    s_close_btn = api->button(host, root, (mos_rect_t){close_x, pad, close_w, title_h},
                              Tr("Close", "关闭"), OnClose, NULL);
    api->set_style(host, s_close_btn, &header_btn_style);

    int32_t ty = pad + title_h + gap;
    int32_t tb_w = (s_w - 2 * pad - 3 * gap) / 4;
    int32_t btn_font = button_h * 2 / 5;
    if (btn_font < 14) {
        btn_font = 14;
    }
    if (btn_font > 22) {
        btn_font = 22;
    }
    mos_style_t btn_style = {btn_font, MOS_ALIGN_CENTER, 8, 1, false};
    s_up_btn = api->button(host, root, (mos_rect_t){pad, ty, tb_w, button_h},
                           Tr("Up", "上一级"), OnUp, NULL);
    s_newfolder_btn = api->button(host, root,
                                  (mos_rect_t){pad + tb_w + gap, ty, tb_w, button_h},
                                  Tr("New folder", "新建文件夹"), OnNewFolder, NULL);
    s_manage_btn = api->button(host, root,
                               (mos_rect_t){pad + 2 * (tb_w + gap), ty, tb_w, button_h},
                               Tr("Manage", "管理"), OnManage, NULL);
    s_refresh_btn = api->button(host, root,
                                (mos_rect_t){pad + 3 * (tb_w + gap), ty, tb_w, button_h},
                                Tr("Refresh", "刷新"), OnRefresh, NULL);
    api->set_style(host, s_up_btn, &btn_style);
    api->set_style(host, s_newfolder_btn, &btn_style);
    api->set_style(host, s_manage_btn, &btn_style);
    api->set_style(host, s_refresh_btn, &btn_style);

    int32_t py = ty + button_h + gap;
    s_path_label = api->label(host, root, (mos_rect_t){pad, py, s_w - 2 * pad, path_h},
                              "user:/");
    int32_t path_font = path_h * 2 / 3;
    if (path_font < 13) {
        path_font = 13;
    }
    if (path_font > 17) {
        path_font = 17;
    }
    mos_style_t path_style = {path_font, MOS_ALIGN_LEFT, 8, 0, false};
    api->set_style(host, s_path_label, &path_style);

    int32_t sy = py + path_h + 2;
    s_status_label = api->label(host, root, (mos_rect_t){pad, sy, s_w - 2 * pad, status_h},
                                "");
    mos_style_t status_style = {path_font, MOS_ALIGN_LEFT, 8, 0, false};
    api->set_style(host, s_status_label, &status_style);

    s_content.x = pad;
    s_content.y = sy + status_h + gap;
    s_content.w = s_w - 2 * pad;
    s_content.h = s_h - s_content.y - pad;
    if (s_content.h < 80) {
        s_content.h = 80;
    }

    s_list = api->list(host, root, s_content, OnListRow, NULL);

    /* Library panel (read-only typed path). */
    int32_t info_h = s_content.h / 3;
    if (info_h < 60) {
        info_h = 60;
    }
    if (info_h > 120) {
        info_h = 120;
    }
    s_lib_info = api->label(host, root,
                            (mos_rect_t){s_content.x, s_content.y, s_content.w, info_h},
                            Tr("Read-only shared library.\n"
                               "Type a path relative to shared/, e.g. books/welcome.txt.",
                               "只读共享资料库。\n输入相对 shared/ 的路径，例如 books/welcome.txt。"));
    mos_style_t info_style = {path_font, MOS_ALIGN_LEFT, 8, 1, false};
    api->set_style(host, s_lib_info, &info_style);

    int32_t open_w = s_content.w / 4;
    if (open_w < 96) {
        open_w = 96;
    }
    if (open_w > 140) {
        open_w = 140;
    }
    int32_t field_y = s_content.y + info_h + gap;
    s_lib_path = api->text_area(host, root,
                                (mos_rect_t){s_content.x, field_y,
                                             s_content.w - open_w - gap, button_h},
                                "books/welcome.txt", 128, NULL, NULL);
    int32_t field_font = button_h / 2;
    if (field_font < 15) {
        field_font = 15;
    }
    if (field_font > 22) {
        field_font = 22;
    }
    mos_style_t field_style = {field_font, MOS_ALIGN_LEFT, 8, 1, false};
    api->set_style(host, s_lib_path, &field_style);
    s_lib_open = api->button(host, root,
                             (mos_rect_t){s_content.x + s_content.w - open_w, field_y,
                                          open_w, button_h},
                             Tr("Open", "打开"), OnOpenLibrary, NULL);
    mos_style_t primary_style = {btn_font, MOS_ALIGN_CENTER, 8, 1, true};
    api->set_style(host, s_lib_open, &primary_style);

    /* Viewer. */
    int32_t view_title_h = path_h + 4;
    s_view_title = api->label(host, root,
                              (mos_rect_t){s_content.x, s_content.y, s_content.w,
                                           view_title_h},
                              "");
    api->set_style(host, s_view_title, &path_style);
    int32_t canvas_y = s_content.y + view_title_h + 2;
    int32_t nav_y = s_content.y + s_content.h - button_h;
    int32_t canvas_h = nav_y - canvas_y - gap;
    if (canvas_h < 60) {
        canvas_h = 60;
    }
    s_canvas = api->canvas(host, root,
                           (mos_rect_t){s_content.x, canvas_y, s_content.w, canvas_h},
                           OnCanvasTouch, NULL);
    s_canvas_w = s_content.w;
    s_canvas_h = canvas_h;

    int32_t nav_w = (s_content.w - 3 * gap) / 4;
    int32_t nav_font = button_h * 2 / 5;
    if (nav_font < 14) {
        nav_font = 14;
    }
    if (nav_font > 22) {
        nav_font = 22;
    }
    mos_style_t nav_style = {nav_font, MOS_ALIGN_CENTER, 8, 1, false};
    s_view_prev = api->button(host, root,
                              (mos_rect_t){s_content.x, nav_y, nav_w, button_h},
                              Tr("< Prev", "< 上一页"), OnViewPrev, NULL);
    s_view_next = api->button(host, root,
                              (mos_rect_t){s_content.x + nav_w + gap, nav_y, nav_w,
                                           button_h},
                              Tr("Next >", "下一页 >"), OnViewNext, NULL);
    s_view_more = api->button(host, root,
                              (mos_rect_t){s_content.x + 2 * (nav_w + gap), nav_y, nav_w,
                                           button_h},
                              Tr("Load more", "加载更多"), OnViewMore, NULL);
    s_view_back = api->button(host, root,
                              (mos_rect_t){s_content.x + 3 * (nav_w + gap), nav_y, nav_w,
                                           button_h},
                              Tr("Back", "返回"), OnViewBack, NULL);
    api->set_style(host, s_view_prev, &nav_style);
    api->set_style(host, s_view_next, &nav_style);
    api->set_style(host, s_view_more, &nav_style);
    api->set_style(host, s_view_back, &nav_style);

    /* Selected-item actions card. */
    s_act_title = api->label(host, root,
                             (mos_rect_t){s_content.x, s_content.y, s_content.w,
                                          view_title_h},
                             "");
    api->set_style(host, s_act_title, &path_style);
    int32_t act_detail_y = s_content.y + view_title_h + 2;
    int32_t act_detail_h = nav_y - act_detail_y - gap;
    if (act_detail_h < 40) {
        act_detail_h = 40;
    }
    s_act_detail = api->label(host, root,
                              (mos_rect_t){s_content.x, act_detail_y, s_content.w,
                                           act_detail_h},
                              "");
    api->set_style(host, s_act_detail, &path_style);
    s_act_rename = api->button(host, root,
                               (mos_rect_t){s_content.x, nav_y, nav_w, button_h},
                               Tr("Rename", "重命名"), OnActRename, NULL);
    s_act_move = api->button(host, root,
                             (mos_rect_t){s_content.x + nav_w + gap, nav_y, nav_w,
                                          button_h},
                             Tr("Move", "移动"), OnActMove, NULL);
    s_act_delete = api->button(host, root,
                               (mos_rect_t){s_content.x + 2 * (nav_w + gap), nav_y,
                                            nav_w, button_h},
                               Tr("Delete", "删除"), OnActDelete, NULL);
    s_act_back = api->button(host, root,
                             (mos_rect_t){s_content.x + 3 * (nav_w + gap), nav_y, nav_w,
                                          button_h},
                             Tr("Back", "返回"), OnActBack, NULL);
    api->set_style(host, s_act_rename, &nav_style);
    api->set_style(host, s_act_move, &nav_style);
    api->set_style(host, s_act_delete, &nav_style);
    api->set_style(host, s_act_back, &nav_style);

    /* Mutation text form. */
    s_edit_title = api->label(host, root,
                              (mos_rect_t){s_content.x, s_content.y, s_content.w,
                                           view_title_h},
                              "");
    api->set_style(host, s_edit_title, &path_style);
    int32_t edit_detail_y = s_content.y + view_title_h + 2;
    int32_t edit_detail_h = s_content.h / 4;
    if (edit_detail_h < 50) {
        edit_detail_h = 50;
    }
    if (edit_detail_h > 100) {
        edit_detail_h = 100;
    }
    int32_t max_detail = nav_y - edit_detail_y - gap - button_h - gap;
    if (edit_detail_h > max_detail) {
        edit_detail_h = max_detail;
    }
    if (edit_detail_h < 30) {
        edit_detail_h = 30;
    }
    s_edit_detail = api->label(host, root,
                               (mos_rect_t){s_content.x, edit_detail_y, s_content.w,
                                            edit_detail_h},
                               "");
    api->set_style(host, s_edit_detail, &path_style);
    int32_t edit_field_y = edit_detail_y + edit_detail_h + gap;
    s_edit_field = api->text_area(host, root,
                                  (mos_rect_t){s_content.x, edit_field_y, s_content.w,
                                               button_h},
                                  "", 128, NULL, NULL);
    api->set_style(host, s_edit_field, &field_style);
    int32_t half_w = (s_content.w - gap) / 2;
    s_edit_ok = api->button(host, root,
                            (mos_rect_t){s_content.x, nav_y, half_w, button_h},
                            Tr("Continue", "继续"), OnEditOk, NULL);
    s_edit_cancel = api->button(host, root,
                                (mos_rect_t){s_content.x + half_w + gap, nav_y, half_w,
                                             button_h},
                                Tr("Cancel", "取消"), OnEditCancel, NULL);
    api->set_style(host, s_edit_ok, &primary_style);
    api->set_style(host, s_edit_cancel, &nav_style);

    /* Confirmation card (exact action and path). */
    s_confirm_title = api->label(host, root,
                                 (mos_rect_t){s_content.x, s_content.y, s_content.w,
                                              view_title_h},
                                 "");
    api->set_style(host, s_confirm_title, &path_style);
    int32_t confirm_detail_y = s_content.y + view_title_h + 2;
    int32_t confirm_detail_h = nav_y - confirm_detail_y - gap;
    if (confirm_detail_h < 40) {
        confirm_detail_h = 40;
    }
    s_confirm_detail = api->label(host, root,
                                  (mos_rect_t){s_content.x, confirm_detail_y,
                                               s_content.w, confirm_detail_h},
                                  "");
    mos_style_t confirm_style = {nav_font, MOS_ALIGN_LEFT, 8, 0, false};
    api->set_style(host, s_confirm_detail, &confirm_style);
    s_confirm_ok = api->button(host, root,
                               (mos_rect_t){s_content.x, nav_y, half_w, button_h},
                               Tr("Confirm", "确认"), OnConfirmOk, NULL);
    s_confirm_cancel = api->button(host, root,
                                   (mos_rect_t){s_content.x + half_w + gap, nav_y, half_w,
                                                button_h},
                                   Tr("Cancel", "取消"), OnConfirmCancel, NULL);
    api->set_style(host, s_confirm_ok, &primary_style);
    api->set_style(host, s_confirm_cancel, &nav_style);

    ShowBrowseWidgets();
    UpdateModeButton();
}

/* ------------------------------------------------------------------ app */

static bool AbiUsable(void) {
    if (api == NULL) {
        return false;
    }
    if (api->abi_version != MOS_ABI_VERSION || api->width <= 0 || api->height <= 0) {
        return false;
    }
    if (!MOS_HAS_FIELD(api, list_row_add) || !MOS_HAS_FIELD(api, dir_list) ||
        !MOS_HAS_FIELD(api, canvas_text)) {
        return false;
    }
    if ((api->caps & MOS_CAP_UI) == 0) {
        return false;
    }
    return true;
}

void mos_app_resume(void* host) {
    (void)host;
    if (api == NULL || s_open_pending == false) {
        return;
    }
    PollOpenIntent();
    if (s_intent_fresh) {
        s_intent_fresh = false;
        if (s_screen != SCREEN_VIEW) {
            SetStatus(s_intent_message);
            RequestRefresh(MOS_REFRESH_PARTIAL);
        }
    }
}

int mos_app_main(int argc, char** argv) {
    if (argc != 1 || argv == NULL || argv[0] == NULL) {
        return 1;
    }
    api = (const struct mos_api*)argv[0];
    if (!AbiUsable()) {
        return 2;
    }
    s_w = api->width;
    s_h = api->height;
    s_library = false;
    s_viewer = false;
    s_screen = SCREEN_BROWSE;
    s_path[0] = '\0';
    s_shared_path[0] = '\0';
    s_entry_count = 0;
    s_load_ok = false;
    s_view_len = 0;
    s_view[0] = '\0';
    s_line_count = 0;
    s_page = 0;
    s_status[0] = '\0';
    s_manage = false;
    s_sel_name[0] = '\0';
    s_sel_dir = false;
    s_sel_size = 0;
    s_mut = MUT_NONE;
    s_mut_from_actions = false;
    s_open_pending = false;
    s_open_req_id = 0;
    s_open_action = 0;
    s_open_route = FILE_OPEN_TEXT;
    s_open_path[0] = '\0';
    s_intent_message[0] = '\0';
    s_intent_fresh = false;

    BuildUi();
    s_font = api->font_load(api->host_context, NULL, 20);
    UpdatePathLabel();
    LoadDir();
    return 0;
}
