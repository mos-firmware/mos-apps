/* Contacts — pocket address book for mOS.
 *
 * Public data: user/contacts/contacts.vcf (vCard 3.0, UTF-8, CRLF).
 * Dialog/Phone/Messages are reached only through typed public intents; no
 * imported text is ever sent to a modem or interpreted as a command.
 * Saves are transactional: complete sibling temp, read-back validation, close,
 * then file_rename. The live file is never removed or truncated in place.
 */
#include "mos_api.h"
#include "vcard.h"
#include <string.h>

#define CONTACTS_DIR  "user/contacts"
#define CONTACTS_FILE "user/contacts/contacts.vcf"
#define CONTACTS_TMP  "user/contacts/.contacts.vcf.tmp"

#define UI_MAX_WIDGETS 96
#define EDIT_NAME_INPUT_MAX  127u
#define EDIT_PHONE_INPUT_MAX 95u
#define SEARCH_INPUT_MAX     79u

enum {
    VIEW_LIST = 0,
    VIEW_CARD,
    VIEW_EDIT,
    VIEW_CONFIRM,
};

enum {
    SNAP_OK = 0,
    SNAP_DENIED,
    SNAP_UNAVAILABLE,
    SNAP_IO,
    SNAP_TOO_LARGE,
};

typedef enum {
    SAVE_OK = 0,
    SAVE_STALE,
    SAVE_DENIED,
    SAVE_UNAVAILABLE,
    SAVE_IO,
    SAVE_FULL,
    SAVE_INVALID,
} SaveResult;

static const struct mos_api* A;
static int32_t SW;
static int32_t SH;
static bool g_land;

static VcBook g_book;
static char g_file_buf[VC_MAX_FILE];
static char g_out_buf[VC_MAX_FILE];
static VcCard g_build_card;

static int g_view;
static int g_card_index;
static int g_selected_phone;
static int g_delete_index;

static char g_notice[256];
static char g_search_query[96];
static int g_order[VC_MAX_CONTACTS];
static int g_view_idx[VC_MAX_CONTACTS];
static int g_view_count;

static void* g_widgets[UI_MAX_WIDGETS];
static int g_widget_count;
static void* g_status_w;
static void* g_list_w;
static void* g_empty_w;
static void* g_count_w;
static void* g_search_w;
static void* g_card_list_w;
static void* g_edit_name_w;
static void* g_edit_phone_w[VC_MAX_PHONES];
static bool g_in_build;

static bool g_base_valid;
static bool g_base_existed;
static uint32_t g_base_size;
static uint32_t g_base_hash;

static int g_edit_index;
static int g_edit_row_count;
static char g_edit_name[192];
static char g_edit_phone[VC_MAX_PHONES][128];
static char g_edit_params[VC_MAX_PHONES][VC_MAX_PARAMS + 1];
static int g_edit_focus_row;

static bool g_intent_pending;
static uint32_t g_intent_id;
static bool g_intent_sms;
static char g_intent_number[VC_MAX_TEL + 1];

/* ------------------------------------------------------------- strings */
typedef struct {
    char* p;
    size_t cap;
    size_t len;
} SB;

static void sb_init(SB* b, char* p, size_t cap) {
    b->p = p;
    b->cap = cap;
    b->len = 0;
    if (cap > 0) p[0] = '\0';
}

static void sb_put(SB* b, const char* s, size_t n) {
    if (b->cap == 0) return;
    for (size_t i = 0; i < n && b->len + 1 < b->cap; ++i) b->p[b->len++] = s[i];
    b->p[b->len] = '\0';
}

static void sb_puts(SB* b, const char* s) {
    if (s == NULL) return;
    size_t n = strlen(s);
    sb_put(b, s, n);
}

static void sb_putc(SB* b, char c) { sb_put(b, &c, 1); }

static void sb_uint(SB* b, int value) {
    char tmp[16];
    int n = 0;
    unsigned int v;
    if (value < 0) {
        sb_putc(b, '-');
        v = (unsigned int)(-value);
    } else {
        v = (unsigned int)value;
    }
    if (v == 0) {
        sb_putc(b, '0');
        return;
    }
    while (v > 0 && n < (int)sizeof(tmp)) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0) sb_putc(b, tmp[--n]);
}

static void str_copy(char* dst, size_t cap, const char* src) {
    if (dst == NULL || cap == 0) return;
    size_t i = 0;
    if (src != NULL) {
        while (src[i] != '\0' && i + 1 < cap) {
            dst[i] = src[i];
            ++i;
        }
    }
    dst[i] = '\0';
}

static bool copy_bounded(const char* src, char* dst, size_t cap) {
    if (dst == NULL || cap == 0) return false;
    size_t i = 0;
    if (src != NULL) {
        while (src[i] != '\0') {
            if (i + 1 >= cap) return false;
            dst[i] = src[i];
            ++i;
        }
    }
    dst[i] = '\0';
    return true;
}

static size_t trim_copy(const char* src, char* dst, size_t cap, bool* overflow) {
    if (overflow != NULL) *overflow = false;
    if (dst == NULL || cap == 0) {
        if (overflow != NULL) *overflow = true;
        return 0;
    }
    size_t n = 0;
    if (src != NULL) {
        while (*src == ' ' || *src == '\t') ++src;
        while (src[n] != '\0') ++n;
        while (n > 0 && (src[n - 1] == ' ' || src[n - 1] == '\t')) --n;
        if (n + 1 > cap) {
            if (overflow != NULL) *overflow = true;
            dst[0] = '\0';
            return 0;
        }
        for (size_t i = 0; i < n; ++i) dst[i] = src[i];
    }
    dst[n] = '\0';
    return n;
}

static char lower_ascii(char c) {
    if (c >= 'A' && c <= 'Z') return (char)(c - 'A' + 'a');
    return c;
}

static int ci_cmp(const char* a, const char* b) {
    size_t i = 0;
    while (a[i] != '\0' && b[i] != '\0') {
        char ca = lower_ascii(a[i]);
        char cb = lower_ascii(b[i]);
        if (ca != cb) return (unsigned char)ca < (unsigned char)cb ? -1 : 1;
        ++i;
    }
    return a[i] == '\0' ? (b[i] == '\0' ? 0 : -1) : 1;
}

static bool ci_contains(const char* hay, const char* needle) {
    if (needle == NULL || needle[0] == '\0') return true;
    if (hay == NULL) return false;
    size_t nlen = strlen(needle);
    for (size_t i = 0; hay[i] != '\0'; ++i) {
        size_t k = 0;
        while (k < nlen && hay[i + k] != '\0' &&
               lower_ascii(hay[i + k]) == lower_ascii(needle[k])) {
            ++k;
        }
        if (k == nlen) return true;
    }
    return false;
}

/* --------------------------------------------------------------- ui core */
static void request_refresh(uint32_t mode) {
    if (A == NULL) return;
    if (g_in_build) return;
    if (MOS_HAS_FIELD(A, display_refresh) && A->display_refresh != NULL) {
        A->display_refresh(A->host_context, mode);
    }
}

static void ui_track(void* w) {
    if (w != NULL && g_widget_count < UI_MAX_WIDGETS) {
        g_widgets[g_widget_count++] = w;
    }
}

static void ui_style(void* w, int font_size, mos_align_t align, bool filled) {
    if (w == NULL || A->set_style == NULL) return;
    mos_style_t st;
    st.font_size = font_size;
    st.align = align;
    st.radius = -1;
    st.border = 0;
    st.filled = filled;
    A->set_style(A->host_context, w, &st);
}

static void* ui_label(mos_rect_t r, const char* text, int font_size, bool filled) {
    if (A->label == NULL) return NULL;
    void* w = A->label(A->host_context, A->root(A->host_context), r, text != NULL ? text : "");
    ui_track(w);
    if (font_size > 0 || filled) ui_style(w, font_size, MOS_ALIGN_LEFT, filled);
    return w;
}

static void* ui_button(mos_rect_t r, const char* text, mos_event_cb cb, void* ctx,
                       int font_size, bool filled) {
    if (A->button == NULL) return NULL;
    void* w = A->button(A->host_context, A->root(A->host_context), r, text, cb, ctx);
    ui_track(w);
    if (font_size > 0 || filled) ui_style(w, font_size, MOS_ALIGN_CENTER, filled);
    return w;
}

static void* ui_text(mos_rect_t r, const char* text, uint32_t max_bytes, mos_event_cb cb,
                     void* ctx) {
    if (A->text_area == NULL) return NULL;
    void* w = A->text_area(A->host_context, A->root(A->host_context), r,
                           text != NULL ? text : "", max_bytes, cb, ctx);
    ui_track(w);
    return w;
}

static void* ui_list(mos_rect_t r, mos_event_cb cb, void* ctx) {
    if (A->list == NULL) return NULL;
    void* w = A->list(A->host_context, A->root(A->host_context), r, cb, ctx);
    ui_track(w);
    return w;
}

static void ui_clear_widgets(void) {
    if (A != NULL && A->destroy != NULL) {
        for (int i = 0; i < g_widget_count; ++i) {
            if (g_widgets[i] != NULL) A->destroy(A->host_context, g_widgets[i]);
        }
    }
    g_widget_count = 0;
    g_status_w = NULL;
    g_list_w = NULL;
    g_empty_w = NULL;
    g_count_w = NULL;
    g_search_w = NULL;
    g_card_list_w = NULL;
    g_edit_name_w = NULL;
    for (int i = 0; i < VC_MAX_PHONES; ++i) g_edit_phone_w[i] = NULL;
}

static void copy_notice(const char* text) {
    str_copy(g_notice, sizeof(g_notice), text != NULL ? text : "");
}

static void set_notice(const char* text) {
    copy_notice(text);
    if (g_status_w != NULL && A->set_text != NULL) {
        A->set_text(A->host_context, g_status_w, g_notice);
    }
    request_refresh(MOS_REFRESH_PARTIAL);
}

static void list_add_row(void* list, const char* text) {
    if (list == NULL || A->list_row_add == NULL) return;
    A->list_row_add(A->host_context, list, text != NULL ? text : "");
}

/* --------------------------------------------------------- storage layer */
static bool storage_api_ok(void) {
    if (A == NULL) return false;
    if ((A->caps & MOS_CAP_STORAGE) == 0) return false;
    return A->file_open != NULL && A->file_read != NULL && A->file_close != NULL &&
           A->dir_list != NULL;
}

static int32_t list_dir_into(const char* path, char* buf, size_t cap) {
    if (A == NULL || A->dir_list == NULL || buf == NULL || cap == 0) return MOS_ERR_UNSUPPORTED;
    int32_t r = A->dir_list(A->host_context, path, buf, (uint32_t)cap);
    buf[cap - 1] = '\0';
    return r;
}

static int probe_absent_file(void) {
    /* An open failure alone is ambiguous. The runtime also returns IO for
     * a missing directory. Ensure that directory exists and retry the same
     * listing, never substitute a readable parent or private app root. */
    static char list[4096];
    int32_t r = list_dir_into(CONTACTS_DIR, list, sizeof(list));
    if (r == MOS_ERR_IO && MOS_HAS_FIELD(A, dir_create) && A->dir_create) {
        r = A->dir_create(A->host_context, CONTACTS_DIR);
        if (r == MOS_OK) r = list_dir_into(CONTACTS_DIR, list, sizeof(list));
    }
    if (r == MOS_ERR_DENIED) return SNAP_DENIED;
    if (r < 2 || (size_t)r >= sizeof(list) - 1 || list[0] != '[' ||
        list[r - 1] != ']' || list[r] != '\0' || strlen(list) != (size_t)r)
        return SNAP_IO;
    /* FAT names are case insensitive. Refuse ambiguous escaped names. */
    if (ci_contains(list, "\"contacts.vcf\"") || strchr(list, '\\')) return SNAP_IO;
    return SNAP_OK;
}

static uint32_t hash_bytes(const char* data, size_t len) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; ++i) {
        h ^= (unsigned char)data[i];
        h *= 16777619u;
    }
    return h;
}

static int read_snapshot(char* buf, size_t cap, size_t* out_len, bool* existed) {
    if (out_len != NULL) *out_len = 0;
    if (existed != NULL) *existed = false;
    if (!storage_api_ok()) return SNAP_UNAVAILABLE;
    void* f = A->file_open(A->host_context, CONTACTS_FILE, MOS_FILE_READ);
    if (f == NULL) return probe_absent_file();
    if (existed != NULL) *existed = true;
    size_t total = 0;
    while (total < cap) {
        int32_t n = A->file_read(A->host_context, f, buf + total, (uint32_t)(cap - total));
        if (n < 0) {
            A->file_close(A->host_context, f);
            return SNAP_IO;
        }
        if (n == 0) break;
        total += (size_t)n;
    }
    if (total == cap) {
        char extra = 0;
        int32_t n = A->file_read(A->host_context, f, &extra, 1);
        if (n < 0) {
            A->file_close(A->host_context, f);
            return SNAP_IO;
        }
        if (n > 0) {
            A->file_close(A->host_context, f);
            return SNAP_TOO_LARGE;
        }
    }
    A->file_close(A->host_context, f);
    if (out_len != NULL) *out_len = total;
    return SNAP_OK;
}

static void book_set_error(const char* msg) {
    vc_book_clear(&g_book);
    g_book.read_only = true;
    g_book.parse_failed = true;
    vc_book_warning(&g_book, msg);
}

static bool load_from_disk(void) {
    size_t len = 0;
    bool existed = false;
    g_base_valid = false;
    int rc = read_snapshot(g_file_buf, sizeof(g_file_buf), &len, &existed);
    if (rc == SNAP_OK) {
        g_base_valid = true;
        g_base_existed = existed;
        g_base_size = (uint32_t)len;
        g_base_hash = hash_bytes(g_file_buf, len);
        vc_parse((const uint8_t*)g_file_buf, len, &g_book);
        if (g_book.read_only) copy_notice(g_book.warning);
        else copy_notice("");
        return !g_book.read_only;
    }
    if (rc == SNAP_TOO_LARGE) {
        book_set_error("Address book is too large to edit safely (read-only).");
    } else if (rc == SNAP_DENIED) {
        book_set_error("Permission denied: contacts is read-only.");
    } else if (rc == SNAP_UNAVAILABLE) {
        book_set_error("Storage unavailable: contacts is read-only.");
    } else {
        book_set_error("Could not read contacts file (read-only).");
    }
    copy_notice(g_book.warning);
    return false;
}

static bool write_api_ok(void) {
    if (!storage_api_ok()) return false;
    return A->file_write != NULL && A->file_rename != NULL;
}

static void cleanup_temp(void) {
    if (A != NULL && A->file_remove != NULL && (A->caps & MOS_CAP_STORAGE) != 0) {
        (void)A->file_remove(A->host_context, CONTACTS_TMP);
    }
}

static SaveResult write_atomic(const char* bytes, size_t len, char* err, size_t errcap) {
    if (err != NULL && errcap > 0) err[0] = '\0';
    if (!storage_api_ok() || !write_api_ok()) {
        str_copy(err, errcap, "Storage unavailable for saving.");
        return SAVE_UNAVAILABLE;
    }
    if (!g_base_valid) {
        str_copy(err, errcap, "Address book is read-only.");
        return SAVE_STALE;
    }

    /* Re-read disk to reject stale changes between load and save. */
    size_t cur_len = 0;
    bool cur_existed = false;
    int src = read_snapshot(g_file_buf, sizeof(g_file_buf), &cur_len, &cur_existed);
    if (src == SNAP_DENIED) {
        str_copy(err, errcap, "Permission denied checking address book.");
        return SAVE_DENIED;
    }
    if (src == SNAP_UNAVAILABLE) {
        str_copy(err, errcap, "Storage unavailable: address book was not saved.");
        return SAVE_UNAVAILABLE;
    }
    if (src == SNAP_TOO_LARGE) {
        str_copy(err, errcap, "Address book changed on disk. Reload before saving.");
        return SAVE_STALE;
    }
    if (src != SNAP_OK) {
        str_copy(err, errcap, "Could not check address book on disk; not saved.");
        return SAVE_IO;
    }
    uint32_t cur_hash = hash_bytes(g_file_buf, cur_len);
    if (cur_existed != g_base_existed || cur_len != (size_t)g_base_size ||
        cur_hash != g_base_hash) {
        str_copy(err, errcap, "Address book changed on disk. Reload before saving.");
        return SAVE_STALE;
    }

    if (!MOS_HAS_FIELD(A, dir_create) || A->dir_create == NULL) {
        str_copy(err, errcap, "Cannot create contacts folder on this host; not saved.");
        return SAVE_UNAVAILABLE;
    }
    int32_t dr = A->dir_create(A->host_context, CONTACTS_DIR);
    if (dr == MOS_ERR_DENIED) {
        str_copy(err, errcap, "Permission denied: cannot create contacts folder.");
        return SAVE_DENIED;
    }
    if (dr != MOS_OK) {
        str_copy(err, errcap, "Storage unavailable: cannot create contacts folder.");
        return SAVE_UNAVAILABLE;
    }

    void* f = A->file_open(A->host_context, CONTACTS_TMP,
                           MOS_FILE_WRITE | MOS_FILE_CREATE | MOS_FILE_TRUNCATE);
    if (f == NULL) {
        str_copy(err, errcap, "Could not create temporary file; not saved.");
        return SAVE_IO;
    }
    if (len > 0) {
        int32_t wn = A->file_write(A->host_context, f, bytes, (uint32_t)len);
        if (wn != (int32_t)len) {
            A->file_close(A->host_context, f);
            cleanup_temp();
            str_copy(err, errcap, "Write failed; previous address book was kept.");
            return SAVE_IO;
        }
    }
    /* file_close is void in ABI 2; validate the completed sibling temp by
     * reopening and comparing all bytes before publishing it. */
    A->file_close(A->host_context, f);

    void* vf = A->file_open(A->host_context, CONTACTS_TMP, MOS_FILE_READ);
    if (vf == NULL) {
        cleanup_temp();
        str_copy(err, errcap, "Could not verify temporary file; not saved.");
        return SAVE_IO;
    }
    size_t got = 0;
    bool verify_ok = true;
    while (got < len) {
        int32_t rn = A->file_read(A->host_context, vf, g_file_buf + got, (uint32_t)(len - got));
        if (rn <= 0) {
            verify_ok = false;
            break;
        }
        got += (size_t)rn;
    }
    if (verify_ok) {
        char extra = 0;
        int32_t rn = A->file_read(A->host_context, vf, &extra, 1);
        if (rn != 0) verify_ok = false;
    }
    A->file_close(A->host_context, vf);
    if (!verify_ok || got != len || (len > 0 && memcmp(g_file_buf, bytes, len) != 0)) {
        cleanup_temp();
        str_copy(err, errcap, "Temporary file verification failed; not saved.");
        return SAVE_IO;
    }

    mos_result_t rr = A->file_rename(A->host_context, CONTACTS_TMP, CONTACTS_FILE);
    if (rr != MOS_OK) {
        cleanup_temp();
        if (rr == MOS_ERR_DENIED) {
            str_copy(err, errcap, "Permission denied saving address book.");
            return SAVE_DENIED;
        }
        str_copy(err, errcap, "Could not replace address book; previous file was kept.");
        return SAVE_IO;
    }
    g_base_valid = true;
    g_base_existed = true;
    g_base_size = (uint32_t)len;
    g_base_hash = hash_bytes(bytes, len);
    return SAVE_OK;
}

/* ------------------------------------------------------------ intent layer */
static void format_missing_handler(char* out, size_t cap, bool sms, const char* number) {
    SB b;
    sb_init(&b, out, cap);
    sb_puts(&b, sms ? "Messages app is not installed on this device." :
                      "Phone app is not installed on this device.");
    if (number != NULL && number[0] != '\0') {
        sb_puts(&b, " Number: ");
        sb_puts(&b, number);
    }
}

static void format_outcome(char* out, size_t cap, uint32_t outcome) {
    SB b;
    sb_init(&b, out, cap);
    const char* app = g_intent_sms ? "Messages" : "Phone";
    switch (outcome) {
        case MOS_INTENT_OUTCOME_OK:
            sb_puts(&b, app);
            sb_puts(&b, " accepted the request.");
            break;
        case MOS_INTENT_OUTCOME_UNAVAILABLE:
            format_missing_handler(out, cap, g_intent_sms, NULL);
            break;
        case MOS_INTENT_OUTCOME_UNSUPPORTED:
            sb_puts(&b, app);
            sb_puts(&b, " app is not supported on this device.");
            break;
        case MOS_INTENT_OUTCOME_CANCELLED:
            sb_puts(&b, "Request cancelled in ");
            sb_puts(&b, app);
            sb_putc(&b, '.');
            break;
        case MOS_INTENT_OUTCOME_BUSY:
            sb_puts(&b, app);
            sb_puts(&b, " app is busy.");
            break;
        case MOS_INTENT_OUTCOME_DENIED:
            sb_puts(&b, "Permission denied by the host.");
            break;
        case MOS_INTENT_OUTCOME_INVALID:
            sb_puts(&b, app);
            sb_puts(&b, " rejected the stored TEL text; it was kept unchanged.");
            break;
        case MOS_INTENT_OUTCOME_FAILED:
            sb_puts(&b, app);
            sb_puts(&b, " app failed to open.");
            break;
        default:
            sb_puts(&b, app);
            sb_puts(&b, " app did not respond.");
            break;
    }
}

/* Returns true when a pending request reached a terminal state (message in out)
 * or the host has no status capability; clears g_intent_pending in that case. */
static bool poll_intent_msg(char* out, size_t cap) {
    if (!g_intent_pending) return false;
    if ((A->caps & MOS_CAP_INTENTS) == 0 || !MOS_HAS_FIELD(A, intent_status) ||
        A->intent_status == NULL) {
        g_intent_pending = false;
        format_missing_handler(out, cap, g_intent_sms, g_intent_number);
        return true;
    }
    mos_intent_result_t res;
    memset(&res, 0, sizeof(res));
    res.struct_size = (uint32_t)sizeof(res);
    res.version = MOS_INTENT_VERSION;
    mos_result_t rc = A->intent_status(A->host_context, &res, (uint32_t)sizeof(res));
    if (rc != MOS_OK) {
        g_intent_pending = false;
        if (rc == MOS_ERR_DENIED) {
            str_copy(out, cap, "Permission denied by the host.");
        } else {
            format_missing_handler(out, cap, g_intent_sms, g_intent_number);
        }
        return true;
    }
    if (res.state == MOS_INTENT_STATE_PENDING) return false;
    g_intent_pending = false;
    if (res.state == MOS_INTENT_STATE_DONE && res.request_id == g_intent_id) {
        format_outcome(out, cap, res.outcome);
        return true;
    }
    if (res.state == MOS_INTENT_STATE_DONE) {
        str_copy(out, cap, "The app did not confirm this request.");
        return true;
    }
    format_missing_handler(out, cap, g_intent_sms, g_intent_number);
    return true;
}

static void poll_intent_update(bool update_widget) {
    char msg[220];
    if (poll_intent_msg(msg, sizeof(msg))) {
        copy_notice(msg);
        if (update_widget && g_status_w != NULL && A->set_text != NULL) {
            A->set_text(A->host_context, g_status_w, g_notice);
            request_refresh(MOS_REFRESH_PARTIAL);
        }
    }
}

static void handle_intent(bool sms) {
    if (g_view != VIEW_CARD || g_card_index < 0 || g_card_index >= g_book.card_count) return;
    const VcCard* card = &g_book.cards[g_card_index];
    if (card->phone_count == 0) {
        set_notice("This contact has no phone number.");
        return;
    }
    if (g_selected_phone < 0 || g_selected_phone >= (int)card->phone_count) g_selected_phone = 0;
    const char* number = card->phones[g_selected_phone].value;

    char msg[220];
    if (poll_intent_msg(msg, sizeof(msg))) {
        set_notice(msg);
        return;
    }
    if (g_intent_pending) {
        SB b;
        sb_init(&b, msg, sizeof(msg));
        sb_puts(&b, "Request is still waiting for ");
        sb_puts(&b, sms ? "Messages" : "Phone");
        sb_putc(&b, '.');
        set_notice(msg);
        return;
    }
    if ((A->caps & MOS_CAP_INTENTS) == 0 || !MOS_HAS_FIELD(A, intent_submit) ||
        A->intent_submit == NULL || !MOS_HAS_FIELD(A, intent_status) ||
        A->intent_status == NULL) {
        format_missing_handler(msg, sizeof(msg), sms, number);
        set_notice(msg);
        return;
    }
    size_t nlen = strlen(number);
    if (nlen > MOS_INTENT_PHONE_MAX) {
        set_notice("Stored TEL text is longer than 32 bytes; request not sent.");
        return;
    }
    mos_intent_t in;
    memset(&in, 0, sizeof(in));
    in.struct_size = (uint32_t)sizeof(in);
    in.version = MOS_INTENT_VERSION;
    in.action = sms ? MOS_INTENT_OPEN_SMS_THREAD : MOS_INTENT_DIAL;
    in.chapter_index = -1;
    in.page = -1;
    for (size_t i = 0; i < nlen; ++i) in.number[i] = number[i];
    in.number[nlen] = '\0';

    uint32_t req = 0;
    mos_result_t rc = A->intent_submit(A->host_context, &in, (uint32_t)sizeof(in), &req);
    if (rc == MOS_OK && req != 0) {
        g_intent_pending = true;
        g_intent_id = req;
        g_intent_sms = sms;
        str_copy(g_intent_number, sizeof(g_intent_number), number);
        SB b;
        sb_init(&b, msg, sizeof(msg));
        sb_puts(&b, "Opening ");
        sb_puts(&b, sms ? "Messages" : "Phone");
        sb_puts(&b, "... Tap again to check status.");
        set_notice(msg);
        return;
    }
    if (rc == MOS_ERR_BUSY) {
        set_notice("Another Phone/Messages request is already in progress.");
    } else if (rc == MOS_ERR_DENIED) {
        set_notice("Permission denied for Phone request.");
    } else if (rc == MOS_ERR_UNSUPPORTED) {
        format_missing_handler(msg, sizeof(msg), sms, number);
        set_notice(msg);
    } else if (rc == MOS_ERR_INVALID) {
        set_notice(sms ? "Messages rejected the stored TEL text; it was kept unchanged."
                       : "Phone rejected the stored TEL text; it was kept unchanged.");
    } else {
        set_notice(sms ? "Could not open Messages app." : "Could not open Phone app.");
    }
}

/* ------------------------------------------------------------ edit helpers */
static void sync_edit_widgets(void) {
    if (g_edit_name_w != NULL && A->get_text != NULL) {
        const char* s = A->get_text(A->host_context, g_edit_name_w);
        if (s != NULL && !copy_bounded(s, g_edit_name, sizeof(g_edit_name))) {
            /* keep the bounded prefix; save validation will reject overlong input */
        }
    }
    for (int i = 0; i < g_edit_row_count && i < VC_MAX_PHONES; ++i) {
        if (g_edit_phone_w[i] != NULL && A->get_text != NULL) {
            const char* s = A->get_text(A->host_context, g_edit_phone_w[i]);
            if (s != NULL) (void)copy_bounded(s, g_edit_phone[i], sizeof(g_edit_phone[i]));
        }
    }
}

static bool gather_edit_card(VcCard* card, char* err, size_t errcap) {
    unsigned char* p = (unsigned char*)card;
    for (size_t i = 0; i < sizeof(*card); ++i) p[i] = 0;
    char raw[256];
    char trimmed[256];
    const char* s;

    s = (g_edit_name_w != NULL && A->get_text != NULL)
            ? A->get_text(A->host_context, g_edit_name_w) : "";
    if (s == NULL) s = "";
    if (!copy_bounded(s, raw, sizeof(raw))) {
        str_copy(err, errcap, "Name is too long (max 80 bytes).");
        return false;
    }
    bool over = false;
    size_t n = trim_copy(raw, trimmed, sizeof(trimmed), &over);
    if (over || n > VC_MAX_FN) {
        str_copy(err, errcap, "Name is too long (max 80 bytes).");
        return false;
    }
    if (n == 0) {
        str_copy(err, errcap, "Name is required.");
        return false;
    }
    if (!vc_utf8_valid(trimmed, n, true)) {
        str_copy(err, errcap, "Name has invalid characters.");
        return false;
    }
    for (size_t i = 0; i <= n; ++i) card->fn[i] = trimmed[i];

    for (int i = 0; i < g_edit_row_count && i < VC_MAX_PHONES; ++i) {
        s = (g_edit_phone_w[i] != NULL && A->get_text != NULL)
                ? A->get_text(A->host_context, g_edit_phone_w[i]) : "";
        if (s == NULL) s = "";
        if (!copy_bounded(s, raw, sizeof(raw))) {
            str_copy(err, errcap, "Number is too long (max 48 bytes).");
            return false;
        }
        over = false;
        size_t plen = trim_copy(raw, trimmed, sizeof(trimmed), &over);
        if (over || plen > VC_MAX_TEL) {
            str_copy(err, errcap, "Number is too long (max 48 bytes).");
            return false;
        }
        if (plen == 0) continue; /* blank row ignored on save */
        if (!vc_utf8_valid(trimmed, plen, true)) {
            str_copy(err, errcap, "Number has invalid characters.");
            return false;
        }
        for (int k = 0; k < (int)card->phone_count; ++k) {
            if (strcmp(card->phones[k].value, trimmed) == 0) {
                str_copy(err, errcap, "Duplicate phone number.");
                return false;
            }
        }
        if (card->phone_count >= VC_MAX_PHONES) {
            str_copy(err, errcap, "Too many phone numbers (max 6).");
            return false;
        }
        VcPhone* ph = &card->phones[card->phone_count];
        for (size_t k = 0; k <= plen; ++k) ph->value[k] = trimmed[k];
        str_copy(ph->params, sizeof(ph->params), g_edit_params[i]);
        card->phone_count++;
    }

    if (g_edit_index >= 0 && g_edit_index < g_book.card_count &&
        strcmp(card->fn, g_book.cards[g_edit_index].fn) == 0) {
        str_copy(card->n_raw, sizeof(card->n_raw), g_book.cards[g_edit_index].n_raw);
    }
    return true;
}

/* ------------------------------------------------------------- callbacks */
static void on_list_row_click(void* widget, mos_event_t event, void* data, void* ctx);
static void on_search_changed(void* widget, mos_event_t event, void* data, void* ctx);
static void on_new(void* widget, mos_event_t event, void* data, void* ctx);
static void on_refresh(void* widget, mos_event_t event, void* data, void* ctx);
static void on_exit(void* widget, mos_event_t event, void* data, void* ctx);
static void on_card_back(void* widget, mos_event_t event, void* data, void* ctx);
static void on_phone_row_click(void* widget, mos_event_t event, void* data, void* ctx);
static void on_dial(void* widget, mos_event_t event, void* data, void* ctx);
static void on_message(void* widget, mos_event_t event, void* data, void* ctx);
static void on_edit(void* widget, mos_event_t event, void* data, void* ctx);
static void on_delete_card(void* widget, mos_event_t event, void* data, void* ctx);
static void on_add_phone(void* widget, mos_event_t event, void* data, void* ctx);
static void on_remove_phone(void* widget, mos_event_t event, void* data, void* ctx);
static void on_cancel_edit(void* widget, mos_event_t event, void* data, void* ctx);
static void on_save_edit(void* widget, mos_event_t event, void* data, void* ctx);
static void on_cancel_delete(void* widget, mos_event_t event, void* data, void* ctx);
static void on_confirm_delete(void* widget, mos_event_t event, void* data, void* ctx);

/* --------------------------------------------------------------- screens */
static void populate_list_rows(void) {
    if (g_list_w == NULL) return;
    int total = g_book.card_count;
    for (int i = 0; i < total; ++i) g_order[i] = i;
    /* alphabetical, case-insensitive insertion sort; stable on ties */
    for (int i = 1; i < total; ++i) {
        int key = g_order[i];
        int j = i - 1;
        while (j >= 0) {
            int cmp = ci_cmp(g_book.cards[g_order[j]].fn, g_book.cards[key].fn);
            if (cmp <= 0) break;
            g_order[j + 1] = g_order[j];
            --j;
        }
        g_order[j + 1] = key;
    }
    g_view_count = 0;
    for (int i = 0; i < total; ++i) {
        int idx = g_order[i];
        const VcCard* c = &g_book.cards[idx];
        bool match = true;
        if (g_search_query[0] != '\0') {
            match = ci_contains(c->fn, g_search_query);
            for (int p = 0; !match && p < (int)c->phone_count; ++p) {
                if (ci_contains(c->phones[p].value, g_search_query)) match = true;
            }
        }
        if (match) g_view_idx[g_view_count++] = idx;
    }
    if (A->clear != NULL) A->clear(A->host_context, g_list_w);
    char row[200];
    for (int r = 0; r < g_view_count; ++r) {
        const VcCard* c = &g_book.cards[g_view_idx[r]];
        SB b;
        sb_init(&b, row, sizeof(row));
        sb_puts(&b, c->fn);
        if (c->phone_count > 0) {
            sb_puts(&b, " - ");
            sb_puts(&b, c->phones[0].value);
        }
        list_add_row(g_list_w, row);
    }
    if (g_empty_w != NULL) {
        if (g_view_count == 0) {
            if (A->set_text != NULL) {
                A->set_text(A->host_context, g_empty_w,
                            g_search_query[0] != '\0' ? "No matches."
                                                      : "No contacts yet. Tap New to add one.");
            }
            if (A->set_visible != NULL) A->set_visible(A->host_context, g_empty_w, true);
        } else if (A->set_visible != NULL) {
            A->set_visible(A->host_context, g_empty_w, false);
        }
    }
    if (g_count_w != NULL && A->set_text != NULL) {
        char cnt[128];
        SB b;
        sb_init(&b, cnt, sizeof(cnt));
        if (g_search_query[0] != '\0') {
            sb_uint(&b, g_view_count);
            sb_puts(&b, " of ");
            sb_uint(&b, total);
            sb_puts(&b, " contacts");
        } else {
            sb_uint(&b, total);
            sb_puts(&b, total == 1 ? " contact" : " contacts");
        }
        if (g_book.read_only) sb_puts(&b, " - read-only");
        A->set_text(A->host_context, g_count_w, cnt);
    }
    request_refresh(MOS_REFRESH_PARTIAL);
}

static void populate_card_phones(void) {
    if (g_card_list_w == NULL) return;
    if (A->clear != NULL) A->clear(A->host_context, g_card_list_w);
    if (g_card_index < 0 || g_card_index >= g_book.card_count) return;
    const VcCard* c = &g_book.cards[g_card_index];
    if (c->phone_count == 0) {
        g_selected_phone = 0;
        return;
    }
    if (g_selected_phone < 0 || g_selected_phone >= (int)c->phone_count) g_selected_phone = 0;
    for (int i = 0; i < (int)c->phone_count; ++i) {
        char label[16];
        vc_phone_label(c->phones[i].params, label, sizeof(label));
        char row[160];
        SB b;
        sb_init(&b, row, sizeof(row));
        sb_puts(&b, i == g_selected_phone ? "> " : "  ");
        sb_puts(&b, label);
        sb_puts(&b, "  ");
        sb_puts(&b, c->phones[i].value);
        list_add_row(g_card_list_w, row);
    }
    request_refresh(MOS_REFRESH_PARTIAL);
}

static void build_list(void) {
    g_search_query[0] = '\0';
    char count_text[64];
    SB cb;
    sb_init(&cb, count_text, sizeof(count_text));
    sb_uint(&cb, g_book.card_count);
    sb_puts(&cb, g_book.card_count == 1 ? " contact" : " contacts");
    if (g_book.read_only) sb_puts(&cb, " - read-only");

    if (!g_land) {
        ui_label((mos_rect_t){20, 12, SW - 40, 60}, "Contacts - Pocket Address Book", 30, true);
        g_count_w = ui_label((mos_rect_t){20, 80, SW - 40, 28}, count_text, 18, false);
        ui_label((mos_rect_t){20, 126, 96, 44}, "Search", 20, false);
        g_status_w = ui_label((mos_rect_t){20, 182, SW - 40, 44}, g_notice, 16, false);
        g_list_w = ui_list((mos_rect_t){20, 230, SW - 40, SH - 330}, on_list_row_click, NULL);
        g_empty_w = ui_label((mos_rect_t){36, 246, SW - 72, 60}, "", 22, false);
        int bw = (SW - 40 - 24) / 3;
        int by = SH - 20 - 68;
        ui_button((mos_rect_t){20, by, bw, 68}, "New", on_new, NULL, 24, true);
        ui_button((mos_rect_t){20 + bw + 12, by, bw, 68}, "Refresh", on_refresh, NULL, 22, false);
        ui_button((mos_rect_t){20 + 2 * (bw + 12), by, SW - 20 - (20 + 2 * (bw + 12)), 68},
                  "Exit", on_exit, NULL, 22, false);
    } else {
        ui_label((mos_rect_t){16, 8, 420, 52}, "Contacts - Pocket Address Book", 24, true);
        g_count_w = ui_label((mos_rect_t){16, 62, 420, 24}, count_text, 16, false);
        ui_label((mos_rect_t){16, 92, 70, 44}, "Search", 18, false);
        g_status_w = ui_label((mos_rect_t){16, 142, SW - 32, 38}, g_notice, 16, false);
        g_list_w = ui_list((mos_rect_t){16, 184, SW - 32, SH - 196}, on_list_row_click, NULL);
        g_empty_w = ui_label((mos_rect_t){32, 200, SW - 64, 50}, "", 20, false);
        ui_button((mos_rect_t){436, 86, 108, 52}, "New", on_new, NULL, 20, true);
        ui_button((mos_rect_t){552, 86, 116, 52}, "Refresh", on_refresh, NULL, 18, false);
        ui_button((mos_rect_t){676, 86, 108, 52}, "Exit", on_exit, NULL, 18, false);
    }
    if (!g_land) {
        g_search_w = ui_text((mos_rect_t){124, 116, SW - 144, 56}, "", SEARCH_INPUT_MAX,
                             on_search_changed, NULL);
    } else {
        g_search_w = ui_text((mos_rect_t){88, 86, 336, 52}, "", SEARCH_INPUT_MAX,
                             on_search_changed, NULL);
    }
    populate_list_rows();
}

static void build_card(void) {
    if (g_card_index < 0 || g_card_index >= g_book.card_count) {
        if (g_book.card_count > 0) g_card_index = 0;
        else {
            g_view = VIEW_LIST;
            build_list();
            return;
        }
    }
    const VcCard* c = &g_book.cards[g_card_index];
    char sub[80];
    SB sb;
    sb_init(&sb, sub, sizeof(sub));
    sb_uint(&sb, (int)c->phone_count);
    sb_puts(&sb, c->phone_count == 1 ? " number" : " numbers");
    if (g_book.read_only) sb_puts(&sb, " - read-only");

    if (!g_land) {
        ui_button((mos_rect_t){20, 16, 120, 60}, "Back", on_card_back, NULL, 20, false);
        ui_label((mos_rect_t){154, 12, SW - 174, 50}, c->fn, 30, false);
        ui_label((mos_rect_t){154, 62, SW - 174, 28}, sub, 16, false);
        int row2_y = SH - 20 - 68;
        int row1_y = row2_y - 12 - 68;
        int status_y = row1_y - 8 - 44;
        int list_h = status_y - 8 - 96;
        g_card_list_w = ui_list((mos_rect_t){20, 96, SW - 40, list_h}, on_phone_row_click, NULL);
        g_status_w = ui_label((mos_rect_t){20, status_y, SW - 40, 44}, g_notice, 16, false);
        int bw = (SW - 40 - 12) / 2;
        ui_button((mos_rect_t){20, row1_y, bw, 68}, "Dial", on_dial, NULL, 24, true);
        ui_button((mos_rect_t){20 + bw + 12, row1_y, SW - 20 - (20 + bw + 12), 68}, "Message",
                  on_message, NULL, 22, true);
        ui_button((mos_rect_t){20, row2_y, bw, 68}, "Edit", on_edit, NULL, 22, false);
        ui_button((mos_rect_t){20 + bw + 12, row2_y, SW - 20 - (20 + bw + 12), 68}, "Delete",
                  on_delete_card, NULL, 22, false);
    } else {
        ui_button((mos_rect_t){16, 8, 110, 52}, "Back", on_card_back, NULL, 20, false);
        ui_label((mos_rect_t){136, 8, 320, 40}, c->fn, 26, false);
        ui_label((mos_rect_t){136, 46, 320, 22}, sub, 16, false);
        g_card_list_w = ui_list((mos_rect_t){16, 80, 440, SH - 96}, on_phone_row_click, NULL);
        ui_button((mos_rect_t){472, 8, 152, 68}, "Dial", on_dial, NULL, 22, true);
        ui_button((mos_rect_t){632, 8, 152, 68}, "Message", on_message, NULL, 20, true);
        ui_button((mos_rect_t){472, 84, 152, 68}, "Edit", on_edit, NULL, 22, false);
        ui_button((mos_rect_t){632, 84, 152, 68}, "Delete", on_delete_card, NULL, 22, false);
        g_status_w = ui_label((mos_rect_t){472, 160, 312, SH - 172}, g_notice, 18, false);
    }
    populate_card_phones();
}

static void build_edit(void) {
    const char* title = g_edit_index < 0 ? "New Contact" : "Edit Contact";
    if (!g_land) {
        ui_label((mos_rect_t){20, 12, SW - 40, 56}, title, 28, true);
        ui_label((mos_rect_t){20, 86, 100, 40}, "Name", 20, false);
        g_edit_name_w = ui_text((mos_rect_t){130, 80, SW - 150, 60}, g_edit_name,
                                EDIT_NAME_INPUT_MAX, NULL, NULL);
        ui_label((mos_rect_t){20, 156, SW - 40, 30}, "Numbers (up to 6)", 18, false);
        int row_w = SW - 40 - 12 - 112;
        for (int i = 0; i < g_edit_row_count; ++i) {
            int y = 196 + i * 78;
            g_edit_phone_w[i] = ui_text((mos_rect_t){20, y, row_w, 68}, g_edit_phone[i],
                                        EDIT_PHONE_INPUT_MAX, NULL, NULL);
            ui_button((mos_rect_t){20 + row_w + 12, y, 112, 68}, "Remove", on_remove_phone,
                      (void*)(uintptr_t)(i + 1), 20, false);
        }
        int rows_end = 196 + (g_edit_row_count == 0 ? 0 : g_edit_row_count * 78 - 10);
        int add_y = rows_end + 14;
        ui_button((mos_rect_t){20, add_y, 260, 64}, "Add number", on_add_phone, NULL, 20, false);
        int status_y = add_y + 64 + 14;
        int avail = (SH - 100) - status_y;
        if (avail > 200) avail = 200;
        if (avail < 40) avail = 40;
        g_status_w = ui_label((mos_rect_t){20, status_y, SW - 40, avail}, g_notice, 18, false);
        ui_button((mos_rect_t){20, SH - 88, 316, 68}, "Save", on_save_edit, NULL, 24, true);
        ui_button((mos_rect_t){20 + 316 + 12, SH - 88, SW - 20 - (20 + 316 + 12), 68}, "Cancel",
                  on_cancel_edit, NULL, 22, false);
    } else {
        ui_button((mos_rect_t){16, 6, 120, 50}, "Cancel", on_cancel_edit, NULL, 20, false);
        ui_label((mos_rect_t){148, 6, 300, 50}, title, 26, false);
        ui_button((mos_rect_t){SW - 16 - 120, 6, 120, 50}, "Save", on_save_edit, NULL, 22, true);
        ui_label((mos_rect_t){16, 70, 64, 40}, "Name", 18, false);
        g_edit_name_w = ui_text((mos_rect_t){84, 62, 500, 56}, g_edit_name,
                                EDIT_NAME_INPUT_MAX, NULL, NULL);
        ui_button((mos_rect_t){596, 62, SW - 16 - 596, 56}, "Add number", on_add_phone, NULL,
                  18, false);
        for (int i = 0; i < g_edit_row_count; ++i) {
            int y = 122 + i * 50;
            g_edit_phone_w[i] = ui_text((mos_rect_t){16, y, 660, 48}, g_edit_phone[i],
                                        EDIT_PHONE_INPUT_MAX, NULL, NULL);
            ui_button((mos_rect_t){684, y, 100, 48}, "Remove", on_remove_phone,
                      (void*)(uintptr_t)(i + 1), 18, false);
        }
        g_status_w = ui_label((mos_rect_t){16, 424, SW - 32, 48}, g_notice, 16, false);
    }
    void* target = NULL;
    if (g_edit_focus_row >= 0 && g_edit_focus_row < g_edit_row_count) {
        target = g_edit_phone_w[g_edit_focus_row];
    } else {
        target = g_edit_name_w;
    }
    if (target != NULL) {
        if (A->focus != NULL) A->focus(A->host_context, target);
        if (A->show_keyboard != NULL) A->show_keyboard(A->host_context, target, true);
    }
}

static void build_confirm(void) {
    const char* name = "this contact";
    if (g_delete_index >= 0 && g_delete_index < g_book.card_count) {
        name = g_book.cards[g_delete_index].fn;
    }
    char msg[220];
    SB b;
    sb_init(&b, msg, sizeof(msg));
    sb_puts(&b, "Delete ");
    sb_puts(&b, name);
    sb_puts(&b, "? This cannot be undone.");
    if (!g_land) {
        ui_label((mos_rect_t){20, 12, SW - 40, 56}, "Delete Contact?", 28, true);
        ui_label((mos_rect_t){20, 110, SW - 40, 220}, msg, 26, false);
        g_status_w = ui_label((mos_rect_t){20, 360, SW - 40, 160}, g_notice, 18, false);
        ui_button((mos_rect_t){20, SH - 88, 316, 68}, "Delete", on_confirm_delete, NULL, 24, true);
        ui_button((mos_rect_t){348, SH - 88, SW - 20 - 348, 68}, "Cancel", on_cancel_delete,
                  NULL, 22, false);
    } else {
        ui_label((mos_rect_t){16, 8, 400, 52}, "Delete Contact?", 24, true);
        ui_label((mos_rect_t){16, 76, SW - 32, 180}, msg, 22, false);
        g_status_w = ui_label((mos_rect_t){16, 268, SW - 32, 110}, g_notice, 18, false);
        ui_button((mos_rect_t){16, SH - 16 - 60, 376, 60}, "Cancel", on_cancel_delete, NULL,
                  22, false);
        ui_button((mos_rect_t){408, SH - 16 - 60, SW - 16 - 408, 60}, "Delete",
                  on_confirm_delete, NULL, 22, true);
    }
}

static void build_current(void) {
    g_in_build = true;
    ui_clear_widgets();
    poll_intent_update(false);
    switch (g_view) {
        case VIEW_CARD:
            build_card();
            break;
        case VIEW_EDIT:
            build_edit();
            break;
        case VIEW_CONFIRM:
            build_confirm();
            break;
        case VIEW_LIST:
        default:
            build_list();
            break;
    }
    g_in_build = false;
    request_refresh(MOS_REFRESH_FULL);
}

static void go_list_reload(void) {
    g_view = VIEW_LIST;
    g_search_query[0] = '\0';
    load_from_disk();
    build_current();
}

static void readonly_notice(void) {
    if (g_book.warning[0] != '\0') set_notice(g_book.warning);
    else set_notice("Address book is read-only.");
}

/* ------------------------------------------------------------- callbacks */
static void on_list_row_click(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget; (void)ctx;
    if (event != MOS_EVENT_CLICK || data == NULL) return;
    int32_t row = *(const int32_t*)data;
    if (row < 0 || row >= g_view_count) return;
    g_card_index = g_view_idx[row];
    g_selected_phone = 0;
    copy_notice("");
    g_view = VIEW_CARD;
    build_current();
}

static void on_search_changed(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)data; (void)ctx;
    if (event != MOS_EVENT_CHANGED && event != MOS_EVENT_SUBMIT) return;
    const char* s = (widget != NULL && A->get_text != NULL)
                        ? A->get_text(A->host_context, widget) : "";
    if (s == NULL) s = "";
    (void)copy_bounded(s, g_search_query, sizeof(g_search_query));
    populate_list_rows();
}

static void on_new(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget; (void)data; (void)ctx;
    if (event != MOS_EVENT_CLICK) return;
    if (g_book.read_only || !g_base_valid) {
        readonly_notice();
        return;
    }
    g_edit_index = -1;
    g_edit_row_count = 1;
    g_edit_name[0] = '\0';
    g_edit_phone[0][0] = '\0';
    str_copy(g_edit_params[0], sizeof(g_edit_params[0]), "TYPE=CELL");
    g_edit_focus_row = -1;
    copy_notice("");
    g_view = VIEW_EDIT;
    build_current();
}

static void on_refresh(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget; (void)data; (void)ctx;
    if (event != MOS_EVENT_CLICK) return;
    g_view = VIEW_LIST;
    g_search_query[0] = '\0';
    bool ok = load_from_disk();
    if (ok) copy_notice("Address book refreshed.");
    build_current();
}

static void on_exit(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget; (void)data; (void)ctx;
    if (event != MOS_EVENT_CLICK) return;
    ui_clear_widgets();
    if (A->exit != NULL) A->exit(A->host_context, 0);
}

static void on_card_back(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget; (void)data; (void)ctx;
    if (event != MOS_EVENT_CLICK) return;
    go_list_reload();
}

static void on_phone_row_click(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget; (void)ctx;
    if (event != MOS_EVENT_CLICK || data == NULL) return;
    int32_t row = *(const int32_t*)data;
    if (g_card_index < 0 || g_card_index >= g_book.card_count) return;
    if (row < 0 || row >= (int)g_book.cards[g_card_index].phone_count) return;
    g_selected_phone = row;
    populate_card_phones();
}

static void on_dial(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget; (void)data; (void)ctx;
    if (event != MOS_EVENT_CLICK) return;
    handle_intent(false);
}

static void on_message(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget; (void)data; (void)ctx;
    if (event != MOS_EVENT_CLICK) return;
    handle_intent(true);
}

static void on_edit(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget; (void)data; (void)ctx;
    if (event != MOS_EVENT_CLICK) return;
    if (g_book.read_only || !g_base_valid) {
        readonly_notice();
        return;
    }
    if (g_card_index < 0 || g_card_index >= g_book.card_count) return;
    const VcCard* c = &g_book.cards[g_card_index];
    g_edit_index = g_card_index;
    g_edit_row_count = c->phone_count;
    str_copy(g_edit_name, sizeof(g_edit_name), c->fn);
    for (int i = 0; i < g_edit_row_count; ++i) {
        str_copy(g_edit_phone[i], sizeof(g_edit_phone[i]), c->phones[i].value);
        str_copy(g_edit_params[i], sizeof(g_edit_params[i]), c->phones[i].params);
    }
    g_edit_focus_row = -1;
    copy_notice("");
    g_view = VIEW_EDIT;
    build_current();
}

static void on_delete_card(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget; (void)data; (void)ctx;
    if (event != MOS_EVENT_CLICK) return;
    if (g_book.read_only || !g_base_valid) {
        readonly_notice();
        return;
    }
    if (g_card_index < 0 || g_card_index >= g_book.card_count) return;
    g_delete_index = g_card_index;
    copy_notice("");
    g_view = VIEW_CONFIRM;
    build_current();
}

static void on_add_phone(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget; (void)data; (void)ctx;
    if (event != MOS_EVENT_CLICK) return;
    sync_edit_widgets();
    if (g_edit_row_count >= VC_MAX_PHONES) {
        set_notice("Maximum 6 phone numbers.");
        return;
    }
    int i = g_edit_row_count;
    g_edit_phone[i][0] = '\0';
    str_copy(g_edit_params[i], sizeof(g_edit_params[i]), "TYPE=CELL");
    g_edit_row_count++;
    g_edit_focus_row = i;
    copy_notice("");
    build_current();
}

static void on_remove_phone(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget; (void)data;
    if (event != MOS_EVENT_CLICK) return;
    int idx = (int)(uintptr_t)ctx - 1;
    sync_edit_widgets();
    if (idx < 0 || idx >= g_edit_row_count) return;
    for (int i = idx; i + 1 < g_edit_row_count; ++i) {
        str_copy(g_edit_phone[i], sizeof(g_edit_phone[i]), g_edit_phone[i + 1]);
        str_copy(g_edit_params[i], sizeof(g_edit_params[i]), g_edit_params[i + 1]);
    }
    g_edit_row_count--;
    if (g_edit_row_count < 0) g_edit_row_count = 0;
    if (g_edit_row_count < VC_MAX_PHONES) {
        g_edit_phone[g_edit_row_count][0] = '\0';
        g_edit_params[g_edit_row_count][0] = '\0';
    }
    g_edit_focus_row = g_edit_row_count > 0 ? (idx < g_edit_row_count ? idx : g_edit_row_count - 1) : -1;
    copy_notice("");
    build_current();
}

static void on_cancel_edit(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget; (void)data; (void)ctx;
    if (event != MOS_EVENT_CLICK) return;
    copy_notice("");
    if (g_edit_index >= 0 && g_edit_index < g_book.card_count) {
        g_card_index = g_edit_index;
        g_view = VIEW_CARD;
        build_current();
    } else {
        g_view = VIEW_LIST;
        g_search_query[0] = '\0';
        build_current();
    }
}

static void on_save_edit(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget; (void)data; (void)ctx;
    if (event != MOS_EVENT_CLICK) return;
    if (g_book.read_only || !g_base_valid) {
        readonly_notice();
        return;
    }
    char err[160];
    err[0] = '\0';
    if (!gather_edit_card(&g_build_card, err, sizeof(err))) {
        set_notice(err);
        return;
    }
    bool is_new = g_edit_index < 0;
    if (is_new && g_book.card_count >= VC_MAX_CONTACTS) {
        set_notice("Address book is full (64 contacts max).");
        return;
    }
    size_t out_len = 0;
    VcWriteResult wr = vc_write_book(&g_book, -1, is_new ? -1 : g_edit_index,
                                     &g_build_card, is_new, g_out_buf, sizeof(g_out_buf),
                                     &out_len);
    if (wr == VC_WRITE_FULL) {
        set_notice("Address book is full; not saved.");
        return;
    }
    if (wr != VC_WRITE_OK) {
        set_notice("Entry is too long or invalid; not saved.");
        return;
    }
    SaveResult sr = write_atomic(g_out_buf, out_len, err, sizeof(err));
    if (sr != SAVE_OK) {
        set_notice(err);
        return; /* remains in edit; model and live file untouched */
    }
    int target = is_new ? g_edit_index : g_edit_index;
    bool loaded = load_from_disk();
    if (loaded) {
        target = is_new ? g_book.card_count - 1 : g_edit_index;
        if (target < 0) target = 0;
        if (target >= g_book.card_count) target = g_book.card_count - 1;
        g_card_index = target;
        g_selected_phone = 0;
        copy_notice("Saved.");
        g_view = VIEW_CARD;
        build_current();
    } else {
        g_view = VIEW_LIST;
        build_current();
    }
}

static void on_cancel_delete(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget; (void)data; (void)ctx;
    if (event != MOS_EVENT_CLICK) return;
    copy_notice("");
    g_view = VIEW_CARD;
    if (g_book.card_count == 0) g_view = VIEW_LIST;
    build_current();
}

static void on_confirm_delete(void* widget, mos_event_t event, void* data, void* ctx) {
    (void)widget; (void)data; (void)ctx;
    if (event != MOS_EVENT_CLICK) return;
    if (g_book.read_only || !g_base_valid) {
        readonly_notice();
        return;
    }
    if (g_delete_index < 0 || g_delete_index >= g_book.card_count) return;
    size_t out_len = 0;
    VcWriteResult wr = vc_write_book(&g_book, g_delete_index, -1, NULL, false,
                                     g_out_buf, sizeof(g_out_buf), &out_len);
    if (wr != VC_WRITE_OK) {
        set_notice(wr == VC_WRITE_FULL ? "Address book is full; not saved."
                                       : "Address book could not be written.");
        return;
    }
    char err[160];
    err[0] = '\0';
    SaveResult sr = write_atomic(g_out_buf, out_len, err, sizeof(err));
    if (sr != SAVE_OK) {
        set_notice(err);
        return; /* stays on confirmation; model and file untouched */
    }
    bool loaded = load_from_disk();
    if (loaded) copy_notice("Contact deleted.");
    g_card_index = 0;
    g_selected_phone = 0;
    g_view = VIEW_LIST;
    g_search_query[0] = '\0';
    build_current();
}

/* ------------------------------------------------------------- lifecycle */
int mos_app_main(int argc, char** argv) {
    if (argc != 1 || argv == NULL || argv[0] == NULL) return 1;
    A = (const struct mos_api*)argv[0];
    if (A->abi_version != MOS_ABI_VERSION ||
        (A->caps & (MOS_CAP_UI | MOS_CAP_FONTS)) != (MOS_CAP_UI | MOS_CAP_FONTS)) {
        return 2;
    }
    SW = A->width;
    SH = A->height;
    if (SW <= 0 || SH <= 0) return 2;
    g_land = SW > SH;

    ui_clear_widgets();
    g_view = VIEW_LIST;
    g_card_index = 0;
    g_selected_phone = 0;
    g_delete_index = 0;
    g_notice[0] = '\0';
    g_search_query[0] = '\0';
    g_view_count = 0;
    g_in_build = false;
    g_base_valid = false;
    g_base_existed = false;
    g_base_size = 0;
    g_base_hash = 0;
    g_edit_index = -1;
    g_edit_row_count = 0;
    g_edit_focus_row = -1;
    g_edit_name[0] = '\0';
    for (int i = 0; i < VC_MAX_PHONES; ++i) {
        g_edit_phone[i][0] = '\0';
        g_edit_params[i][0] = '\0';
    }
    g_intent_pending = false;
    g_intent_id = 0;
    g_intent_sms = false;
    g_intent_number[0] = '\0';
    vc_book_clear(&g_book);

    load_from_disk();
    g_view = VIEW_LIST;
    build_current();
    return 0;
}

void mos_app_pause(void* host) {
    (void)host;
}

void mos_app_resume(void* host) {
    (void)host;
    if (A == NULL) return;
    if (g_view == VIEW_LIST) {
        g_search_query[0] = '\0';
        load_from_disk();
        build_current();
    } else {
        poll_intent_update(true);
    }
}
