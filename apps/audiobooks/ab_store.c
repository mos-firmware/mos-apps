/* Library scan, book loading and atomic app-private resume stamps. */
#include <string.h>

#include "ab_json.h"
#include "ab_store.h"

typedef struct {
    char name[AB_NAME_MAX + 1];
    bool dir;
} AbDirEntry;

/* Scan/parse scratch kept off the app stack. */
#define AB_ROOT_LIST_MAX 48
static AbDirEntry s_dir[AB_MAX_CHAPTERS];
static AbDirEntry s_roots[AB_ROOT_LIST_MAX];
static char s_json[AB_DIR_JSON_MAX + 1];
static char s_file[AB_BOOK_JSON_MAX + 1];
static AbBook s_scan_book;

static bool ab_path_join(char* out, size_t cap, const char* a, const char* b) {
    out[0] = '\0';
    if (!ab_cat(out, cap, a) || !ab_cat(out, cap, b)) {
        return false;
    }
    return strlen(out) <= AB_PATH_MAX;
}

static void ab_book_json_path(const char* folder, char* out, size_t cap) {
    char path[AB_PATH_MAX + 1];
    path[0] = '\0';
    if (ab_cat(path, sizeof(path), "user/audiobooks/") && ab_cat(path, sizeof(path), folder)) {
        ab_path_join(out, cap, path, "/book.json");
    } else {
        out[0] = '\0';
    }
}

static void ab_folder_path(const char* folder, char* out, size_t cap) {
    char path[AB_PATH_MAX + 1];
    path[0] = '\0';
    if (ab_cat(path, sizeof(path), "user/audiobooks/") && ab_cat(path, sizeof(path), folder)) {
        ab_copy(out, cap, path);
    } else {
        out[0] = '\0';
    }
}

typedef enum {
    AB_READ_OK = 0,
    AB_READ_MISSING,
    AB_READ_TOO_LARGE,
    AB_READ_ERROR,
} AbReadStatus;

static AbReadStatus ab_read_text(const struct mos_api* api, const char* path, char* out,
                                 size_t cap, uint32_t* out_len) {
    if (out != NULL && cap > 0) {
        out[0] = '\0';
    }
    if (out_len != NULL) {
        *out_len = 0;
    }
    if (api == NULL || api->file_open == NULL || api->file_read == NULL ||
        api->file_size == NULL || api->file_close == NULL || path == NULL || path[0] == '\0') {
        return AB_READ_ERROR;
    }
    void* file = api->file_open(api->host_context, path, MOS_FILE_READ);
    if (file == NULL) {
        return AB_READ_MISSING;
    }
    int64_t size = api->file_size(api->host_context, file);
    if (size < 0) {
        api->file_close(api->host_context, file);
        return AB_READ_ERROR;
    }
    if (size >= (int64_t)cap) {
        api->file_close(api->host_context, file);
        return AB_READ_TOO_LARGE;
    }
    uint32_t total = (uint32_t)size;
    uint32_t got = 0;
    while (got < total) {
        int32_t n = api->file_read(api->host_context, file, out + got, total - got);
        if (n <= 0) {
            api->file_close(api->host_context, file);
            return AB_READ_ERROR;
        }
        got += (uint32_t)n;
    }
    api->file_close(api->host_context, file);
    out[got] = '\0';
    if (out_len != NULL) {
        *out_len = got;
    }
    return AB_READ_OK;
}

static bool ab_file_exists(const struct mos_api* api, const char* path) {
    if (api == NULL || api->file_open == NULL || api->file_close == NULL) {
        return false;
    }
    void* file = api->file_open(api->host_context, path, MOS_FILE_READ);
    if (file == NULL) {
        return false;
    }
    api->file_close(api->host_context, file);
    return true;
}

static bool ab_hidden(const char* name) {
    return name[0] == '.' || name[0] == '~';
}

/* Parse a dir_list JSON array. Only wanted entries are kept, so the cap counts
 * folders/files that matter. Overflow reports more than cap wanted entries. */
static bool ab_parse_dirlist(const char* text, size_t len, bool want_dirs, AbDirEntry* out,
                             int32_t cap, int32_t* count, bool* overflow) {
    *count = 0;
    *overflow = false;
    AbJson j;
    ab_json_init(&j, text, len);
    if (!ab_json_expect(&j, '[')) {
        return false;
    }
    ab_json_ws(&j);
    if (j.p < j.end && *j.p == ']') {
        ++j.p;
        return ab_json_done(&j);
    }
    while (true) {
        if (!ab_json_expect(&j, '{')) {
            return false;
        }
        char name[AB_NAME_MAX + 2];
        name[0] = '\0';
        bool have_name = false;
        bool name_over = false;
        bool is_dir = false;
        bool have_dir = false;
        ab_json_ws(&j);
        if (j.p < j.end && *j.p == '}') {
            ++j.p;
        } else {
            while (true) {
                char key[24];
                bool key_over = false;
                if (!ab_json_string(&j, key, sizeof(key), &key_over) || !ab_json_expect(&j, ':')) {
                    return false;
                }
                if (!key_over && strcmp(key, "name") == 0) {
                    if (!ab_json_string(&j, name, sizeof(name), &name_over)) {
                        return false;
                    }
                    have_name = true;
                } else if (!key_over && strcmp(key, "dir") == 0) {
                    bool v = false;
                    if (!ab_json_bool(&j, &v)) {
                        return false;
                    }
                    is_dir = v;
                    have_dir = true;
                } else if (!key_over && strcmp(key, "type") == 0) {
                    char type[12];
                    bool over = false;
                    if (!ab_json_string(&j, type, sizeof(type), &over)) {
                        return false;
                    }
                    is_dir = !over && strcmp(type, "dir") == 0;
                    have_dir = true;
                } else if (!ab_json_skip_value(&j)) {
                    return false;
                }
                ab_json_ws(&j);
                if (j.p < j.end && *j.p == ',') {
                    ++j.p;
                    continue;
                }
                if (j.p < j.end && *j.p == '}') {
                    ++j.p;
                    break;
                }
                return false;
            }
        }
        if (have_name && !name_over && name[0] != '\0' && !ab_hidden(name) &&
            have_dir && is_dir == want_dirs) {
            bool is_mp3 = ab_ends_with_ci(name, ".mp3");
            if (want_dirs || is_mp3) {
                if (*count < cap) {
                    ab_copy(out[*count].name, sizeof(out[*count].name), name);
                    out[*count].dir = is_dir;
                } else {
                    *overflow = true;
                }
                ++*count;
            }
        }
        ab_json_ws(&j);
        if (j.p < j.end && *j.p == ',') {
            ++j.p;
            continue;
        }
        if (j.p < j.end && *j.p == ']') {
            ++j.p;
            break;
        }
        return false;
    }
    return ab_json_done(&j);
}

static bool ab_list(const struct mos_api* api, const char* path, bool want_dirs, AbDirEntry* out,
                    int32_t cap, int32_t* count, bool* overflow) {
    if (api == NULL || api->dir_list == NULL) {
        return false;
    }
    int32_t n = api->dir_list(api->host_context, path, s_json, (uint32_t)(sizeof(s_json) - 1));
    if (n < 0) {
        return false;
    }
    if ((size_t)n >= sizeof(s_json)) {
        return false;
    }
    s_json[n] = '\0';
    return ab_parse_dirlist(s_json, (size_t)n, want_dirs, out, cap, count, overflow);
}

/* Add folder MP3 chapters in natural filename order (audio-only fallback). */
static bool ab_folder_fallback(const struct mos_api* api, AbBook* book, const char* folder) {
    char folder_path[AB_PATH_MAX + 1];
    ab_folder_path(folder, folder_path, sizeof(folder_path));
    int32_t count = 0;
    bool overflow = false;
    if (folder_path[0] == '\0' ||
        !ab_list(api, folder_path, false, s_dir, AB_MAX_CHAPTERS, &count, &overflow)) {
        ab_book_add_warn(book, "cannot list book folder");
        return false;
    }
    int32_t stored = count > AB_MAX_CHAPTERS ? AB_MAX_CHAPTERS : count;
    book->chapter_count = 0;
    for (int32_t i = 0; i < stored; ++i) {
        AbChapter* chapter = &book->chapters[book->chapter_count];
        memset(chapter, 0, sizeof(*chapter));
        ab_copy(chapter->audio, sizeof(chapter->audio), s_dir[i].name);
        ab_chapter_default_title(chapter);
        ++book->chapter_count;
    }
    ab_sort_chapters(book);
    if (overflow || count > AB_MAX_CHAPTERS) {
        ab_book_add_warn(book, "too many MP3 files; only the first 128 are shown");
    }
    if (book->chapter_count == 0) {
        ab_book_add_warn(book, "no MP3 files in folder");
    }
    return true;
}

/* Parse book.json (if any); fall back to folder MP3s with a bounded warning. */
static bool ab_load_model(const struct mos_api* api, const char* folder, AbBook* book,
                          AbReadStatus* json_status) {
    ab_book_init(book, folder);
    char json_path[AB_PATH_MAX + 1];
    ab_book_json_path(folder, json_path, sizeof(json_path));
    *json_status = AB_READ_MISSING;
    if (json_path[0] == '\0') {
        ab_book_add_warn(book, "book.json path too long; using folder MP3s, audio only");
        return false;
    }
    uint32_t len = 0;
    AbReadStatus status = ab_read_text(api, json_path, s_file, sizeof(s_file), &len);
    *json_status = status;
    if (status == AB_READ_OK) {
        if (len == 0) {
            ab_book_add_warn(book, "book.json is empty; using folder MP3s, audio only");
            return false;
        }
        /* On failure the parser resets `book` to folder defaults and leaves
         * the reason in book->warn. */
        if (ab_parse_book_json(s_file, len, book)) {
            return true;
        }
        ab_book_add_warn(book, "using folder MP3s, audio only");
        return false;
    }
    if (status == AB_READ_TOO_LARGE) {
        ab_book_add_warn(book, "book.json too large; using folder MP3s, audio only");
    } else if (status == AB_READ_MISSING) {
        ab_book_add_warn(book, "book.json missing; using folder MP3s, audio only");
    } else {
        ab_book_add_warn(book, "book.json unreadable; using folder MP3s, audio only");
    }
    return false;
}

const AbLibraryEntry* ab_library_find(const AbLibrary* lib, const char* folder) {
    if (lib == NULL || folder == NULL) {
        return NULL;
    }
    for (int32_t i = 0; i < lib->count; ++i) {
        if (ab_eq(lib->entries[i].folder, folder)) {
            return &lib->entries[i];
        }
    }
    return NULL;
}

void ab_library_clear(AbLibrary* lib) {
    memset(lib, 0, sizeof(*lib));
    lib->storage_ok = true;
    lib->area_found = false;
}

static void ab_lib_sort(AbLibrary* lib) {
    for (int32_t i = 1; i < lib->count; ++i) {
        AbLibraryEntry key = lib->entries[i];
        int32_t j = i - 1;
        while (j >= 0 && ab_natural_cmp(lib->entries[j].folder, key.folder) > 0) {
            lib->entries[j + 1] = lib->entries[j];
            --j;
        }
        lib->entries[j + 1] = key;
    }
}

void ab_library_scan(const struct mos_api* api, AbLibrary* lib) {
    ab_library_clear(lib);
    if (api == NULL || (api->caps & MOS_CAP_STORAGE) == 0 || api->dir_list == NULL) {
        lib->storage_ok = false;
        return;
    }
    int32_t dir_count = 0;
    bool overflow = false;
    bool listed = ab_list(api, "user/audiobooks", true, s_roots, AB_ROOT_LIST_MAX, &dir_count,
                          &overflow);
    if (!listed) {
        /* A missing user/audiobooks is an empty library; a missing user area is
         * storage unavailable. Never create the folder (user-read only). */
        char buf[4];
        if (api->dir_list(api->host_context, "user", buf, (uint32_t)sizeof(buf)) < 0) {
            lib->storage_ok = false;
            return;
        }
        lib->area_found = false;
        return;
    }
    lib->area_found = true;
    int32_t stored = dir_count > AB_ROOT_LIST_MAX ? AB_ROOT_LIST_MAX : dir_count;
    if (overflow || dir_count > AB_ROOT_LIST_MAX) {
        lib->truncated = true;
        ab_warn_add(lib->warn, sizeof(lib->warn), "too many folders; only part of the library is scanned");
    }
    /* Natural folder order before applying the 32-book bound. Folder scans use
     * s_dir, so the root names live in s_roots. */
    for (int32_t i = 0; i < stored; ++i) {
        AbDirEntry tmp = s_roots[i];
        int32_t j = i - 1;
        while (j >= 0 && ab_natural_cmp(s_roots[j].name, tmp.name) > 0) {
            s_roots[j + 1] = s_roots[j];
            --j;
        }
        s_roots[j + 1] = tmp;
    }
    for (int32_t i = 0; i < stored && lib->count < AB_MAX_BOOKS; ++i) {
        const char* folder = s_roots[i].name;
        if (strlen(folder) > AB_NAME_MAX || !ab_valid_rel_path(folder, false)) {
            ab_warn_add(lib->warn, sizeof(lib->warn), "skipped an invalid folder name");
            continue;
        }
        AbLibraryEntry* entry = &lib->entries[lib->count];
        memset(entry, 0, sizeof(*entry));
        ab_copy(entry->folder, sizeof(entry->folder), folder);
        AbReadStatus status = AB_READ_MISSING;
        bool json_ok = ab_load_model(api, folder, &s_scan_book, &status);
        if (json_ok) {
            ab_copy(entry->title, sizeof(entry->title), s_scan_book.title);
            ab_copy(entry->author, sizeof(entry->author), s_scan_book.author);
            ab_copy(entry->book_id, sizeof(entry->book_id), s_scan_book.book_id);
            entry->has_id = s_scan_book.has_id;
            entry->from_json = true;
            entry->chapter_count = s_scan_book.chapter_count;
            ab_copy(entry->warn, sizeof(entry->warn), s_scan_book.warn);
        } else {
            ab_copy(entry->title, sizeof(entry->title), folder);
            ab_copy(entry->warn, sizeof(entry->warn), s_scan_book.warn);
            entry->from_json = false;
            /* Folder fallback must be listed for the chapter count. */
            char folder_path[AB_PATH_MAX + 1];
            ab_folder_path(folder, folder_path, sizeof(folder_path));
            int32_t files = 0;
            bool over = false;
            if (folder_path[0] != '\0' &&
                ab_list(api, folder_path, false, s_dir, AB_MAX_CHAPTERS, &files, &over)) {
                entry->chapter_count = files > AB_MAX_CHAPTERS ? AB_MAX_CHAPTERS : files;
                if (over || files > AB_MAX_CHAPTERS) {
                    ab_warn_add(entry->warn, sizeof(entry->warn),
                                "too many MP3 files; only the first 128 are shown");
                }
                if (entry->chapter_count == 0) {
                    ab_warn_add(entry->warn, sizeof(entry->warn), "no MP3 files in folder");
                }
            } else {
                entry->chapter_count = 0;
                ab_warn_add(entry->warn, sizeof(entry->warn), "cannot list book folder");
            }
        }
        entry->warn_flag = entry->warn[0] != '\0' || !entry->from_json ||
                           entry->chapter_count == 0;
        ++lib->count;
    }
    if (dir_count > AB_MAX_BOOKS && stored > AB_MAX_BOOKS) {
        lib->truncated = true;
        ab_warn_add(lib->warn, sizeof(lib->warn), "more than 32 books; only the first 32 are listed");
    }
    /* Duplicate book IDs: warn and disable automatic association for each. */
    for (int32_t i = 0; i < lib->count; ++i) {
        for (int32_t k = i + 1; k < lib->count; ++k) {
            AbLibraryEntry* a = &lib->entries[i];
            AbLibraryEntry* b = &lib->entries[k];
            if (!a->has_id || !b->has_id || !ab_eq(a->book_id, b->book_id)) {
                continue;
            }
            char msg[AB_WARN_MAX];
            msg[0] = '\0';
            ab_cat(msg, sizeof(msg), "duplicate book_id '");
            ab_cat(msg, sizeof(msg), a->book_id);
            ab_cat(msg, sizeof(msg), "'; read-along off");
            a->id_conflict = true;
            b->id_conflict = true;
            a->warn_flag = true;
            b->warn_flag = true;
            ab_warn_add(a->warn, sizeof(a->warn), msg);
            ab_warn_add(b->warn, sizeof(b->warn), msg);
        }
    }
    ab_lib_sort(lib);
}

bool ab_book_open(const struct mos_api* api, const char* folder, bool id_conflict, AbBook* book) {
    if (api == NULL || folder == NULL || book == NULL ||
        strlen(folder) > AB_NAME_MAX || !ab_valid_rel_path(folder, false)) {
        return false;
    }
    AbReadStatus status = AB_READ_MISSING;
    bool parsed = ab_load_model(api, folder, book, &status);
    if (!parsed) {
        if (!ab_folder_fallback(api, book, folder)) {
            book->chapter_count = 0;
            ab_finish_mapping(book);
            return false;
        }
        book->from_json = false;
    } else {
        /* Skip chapters whose audio file is gone; report it once. */
        int32_t kept = 0;
        int32_t missing = 0;
        for (int32_t i = 0; i < book->chapter_count; ++i) {
            char full[AB_PATH_MAX + 1];
            char prefix[AB_PATH_MAX + 1];
            prefix[0] = '\0';
            full[0] = '\0';
            if (!ab_cat(prefix, sizeof(prefix), "user/audiobooks/") ||
                !ab_cat(prefix, sizeof(prefix), folder) || !ab_cat(prefix, sizeof(prefix), "/") ||
                !ab_cat(full, sizeof(full), prefix) ||
                !ab_cat(full, sizeof(full), book->chapters[i].audio) ||
                strlen(full) > AB_PATH_MAX || !ab_file_exists(api, full)) {
                ++missing;
                continue;
            }
            if (kept != i) {
                book->chapters[kept] = book->chapters[i];
            }
            ++kept;
        }
        book->chapter_count = kept;
        if (missing > 0) {
            char digits[16];
            ab_u32_buf((uint32_t)missing, digits, sizeof(digits));
            char msg[AB_WARN_MAX];
            msg[0] = '\0';
            ab_cat(msg, sizeof(msg), "skipped ");
            ab_cat(msg, sizeof(msg), digits);
            ab_cat(msg, sizeof(msg), " missing chapter file(s)");
            ab_book_add_warn(book, msg);
        }
        if (book->chapter_count == 0) {
            ab_book_add_warn(book, "no playable chapters");
        }
    }
    book->id_conflict = id_conflict;
    if (id_conflict) {
        ab_book_add_warn(book, "duplicate book_id; read-along off");
    }
    /* Paired text existence and identity (path match) for read-along. */
    book->text_exists = false;
    book->text_identity_ok = false;
    if (book->epub[0] != '\0' && book->text_kind != AB_TEXT_NONE) {
        char text_path[AB_PATH_MAX + 1];
        text_path[0] = '\0';
        if (!ab_cat(text_path, sizeof(text_path), "user/") ||
            !ab_cat(text_path, sizeof(text_path), book->epub) ||
            strlen(text_path) > AB_PATH_MAX || !ab_file_exists(api, text_path)) {
            ab_book_add_warn(book, "paired text file missing; audio only");
        } else {
            book->text_exists = true;
            char sidecar[AB_PATH_MAX + 1];
            sidecar[0] = '\0';
            if (!ab_cat(sidecar, sizeof(sidecar), text_path) ||
                !ab_cat(sidecar, sizeof(sidecar), ".book.json") ||
                strlen(sidecar) > AB_PATH_MAX) {
                ab_book_add_warn(book, "paired text identity path too long; audio only");
            } else {
                uint32_t len = 0;
                AbReadStatus st = ab_read_text(api, sidecar, s_file, sizeof(s_file), &len);
                if (st == AB_READ_OK) {
                    char id[AB_BOOK_ID_MAX + 1];
                    if (ab_parse_text_identity(s_file, len, id, sizeof(id))) {
                        if (book->has_id && ab_eq(id, book->book_id)) {
                            book->text_identity_ok = true;
                        } else {
                            ab_book_add_warn(book, "paired text book_id conflict; audio only");
                        }
                    } else {
                        ab_book_add_warn(book, "paired text identity unreadable; audio only");
                    }
                } else if (st == AB_READ_MISSING) {
                    ab_book_add_warn(book, "paired text has no book.json identity; audio only");
                } else {
                    ab_book_add_warn(book, "paired text identity unreadable; audio only");
                }
            }
        }
    }
    ab_finish_mapping(book);
    return true;
}

/* ------------------------------------------------------------- resume stamps */

static void ab_hex8(uint32_t value, char* out) {
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 8; ++i) {
        out[i] = hex[(value >> (28 - i * 4)) & 0xFu];
    }
    out[8] = '\0';
}

static void ab_stamp_path(const char* folder, bool tmp, char* out, size_t cap) {
    char hex[9];
    ab_hex8(ab_hash(folder), hex);
    char name[40];
    name[0] = '\0';
    ab_cat(name, sizeof(name), "resume-");
    ab_cat(name, sizeof(name), hex);
    ab_cat(name, sizeof(name), tmp ? ".tmp" : ".dat");
    ab_copy(out, cap, name);
}

static bool ab_stamp_parse(const char* text, int32_t* chapter, uint32_t* position) {
    if (text == NULL || text[0] != 'v' || text[1] != '1' || text[2] != '\n') {
        return false;
    }
    const char* p = text + 3;
    int64_t ch = 0;
    int digits = 0;
    while (*p >= '0' && *p <= '9' && digits < 8) {
        ch = ch * 10 + (*p - '0');
        ++p;
        ++digits;
    }
    if (digits == 0 || *p != '\n') {
        return false;
    }
    ++p;
    int64_t pos = 0;
    int pdigits = 0;
    while (*p >= '0' && *p <= '9' && pdigits < 10) {
        pos = pos * 10 + (*p - '0');
        ++p;
        ++pdigits;
    }
    if (pdigits == 0 || (*p != '\n' && *p != '\0')) {
        return false;
    }
    if (ch < 0 || ch > AB_MAX_CHAPTERS || pos < 0 || pos > 0x7fffffff) {
        return false;
    }
    *chapter = (int32_t)ch;
    *position = (uint32_t)pos;
    return true;
}

bool ab_stamp_load(const struct mos_api* api, const char* folder, int32_t* chapter,
                   uint32_t* position_ms) {
    if (chapter != NULL) {
        *chapter = -1;
    }
    if (position_ms != NULL) {
        *position_ms = 0;
    }
    if (api == NULL || folder == NULL || chapter == NULL || position_ms == NULL) {
        return false;
    }
    char path[40];
    ab_stamp_path(folder, false, path, sizeof(path));
    char text[48];
    uint32_t len = 0;
    if (ab_read_text(api, path, text, sizeof(text), &len) != AB_READ_OK) {
        return false;
    }
    int32_t ch = -1;
    uint32_t pos = 0;
    if (!ab_stamp_parse(text, &ch, &pos)) {
        return false;
    }
    *chapter = ch;
    *position_ms = pos;
    return true;
}

bool ab_stamp_save(const struct mos_api* api, const char* folder, int32_t chapter,
                   uint32_t position_ms) {
    if (api == NULL || folder == NULL || api->file_open == NULL || api->file_write == NULL ||
        api->file_close == NULL || api->file_rename == NULL) {
        return false;
    }
    if (chapter < 0 || chapter > AB_MAX_CHAPTERS) {
        return false;
    }
    char data[48];
    data[0] = '\0';
    char digits[16];
    ab_u32_buf((uint32_t)chapter, digits, sizeof(digits));
    ab_cat(data, sizeof(data), "v1\n");
    ab_cat(data, sizeof(data), digits);
    ab_cat(data, sizeof(data), "\n");
    ab_u32_buf(position_ms, digits, sizeof(digits));
    ab_cat(data, sizeof(data), digits);
    ab_cat(data, sizeof(data), "\n");
    size_t len = strlen(data);
    char tmp[40];
    char final[40];
    ab_stamp_path(folder, true, tmp, sizeof(tmp));
    ab_stamp_path(folder, false, final, sizeof(final));
    void* file = api->file_open(api->host_context, tmp,
                                MOS_FILE_WRITE | MOS_FILE_CREATE | MOS_FILE_TRUNCATE);
    if (file == NULL) {
        return false;
    }
    int32_t written = api->file_write(api->host_context, file, data, (uint32_t)len);
    api->file_close(api->host_context, file);
    if (written != (int32_t)len) {
        if (api->file_remove != NULL) {
            (void)api->file_remove(api->host_context, tmp);
        }
        return false;
    }
    mos_result_t rc = api->file_rename(api->host_context, tmp, final);
    if (rc != MOS_OK) {
        if (api->file_remove != NULL) {
            (void)api->file_remove(api->host_context, tmp);
        }
        return false;
    }
    return true;
}
