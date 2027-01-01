/*
 * mp3player — folder listing.
 *
 * The library is plain files on the card: user/music (the shared user area, read
 * with the user-read permission) and, when that is absent or empty, the app's
 * own music/ folder. One level of subfolders is listed so albums work without
 * pretending to be a full file manager.
 */
#include "mp3_lib.h"

#include "mp3_util.h"

#define MP3_LIST_BUF 8192

static char g_json[MP3_LIST_BUF];

static bool CiLess(const char* a, const char* b) {
    int32_t i = 0;
    while (a[i] != '\0' && b[i] != '\0') {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z') {
            ca = (char)(ca + 32);
        }
        if (cb >= 'A' && cb <= 'Z') {
            cb = (char)(cb + 32);
        }
        if (ca != cb) {
            return ca < cb;
        }
        ++i;
    }
    return a[i] == '\0' && b[i] != '\0';
}

static bool EntryLess(const mp3_entry_t* a, const mp3_entry_t* b) {
    if (a->kind != b->kind) {
        return a->kind == MP3_ENTRY_DIR;
    }
    if (CiLess(a->name, b->name)) {
        return true;
    }
    if (CiLess(b->name, a->name)) {
        return false;
    }
    return mp3_eq(a->name, b->name) ? false : a->name[0] < b->name[0];
}

static void Sort(mp3_library_t* lib) {
    for (int32_t i = 1; i < lib->count; ++i) {
        mp3_entry_t item = lib->items[i];
        int32_t j = i - 1;
        while (j >= 0 && EntryLess(&item, &lib->items[j])) {
            lib->items[j + 1] = lib->items[j];
            --j;
        }
        lib->items[j + 1] = item;
    }
}

/* Reads one folder. Returns the dir_list result (>=0) or the negative error. */
static int32_t ReadFolder(const struct mos_api* A, void* H, mp3_library_t* lib,
                          const char* folder) {
    static mp3_dirent_t entries[MP3_MAX_ENTRIES + 8];
    bool truncated = false;
    int32_t n;
    int32_t kept = 0;
    bool allow_dirs;

    if (A == NULL || A->dir_list == NULL) {
        lib->error = MOS_ERR_UNSUPPORTED;
        return MOS_ERR_UNSUPPORTED;
    }
    n = A->dir_list(H, folder, g_json, (uint32_t)sizeof(g_json));
    if (n < 0) {
        lib->error = n;
        return n;
    }
    lib->error = MOS_OK;
    lib->count = 0;
    lib->truncated = false;
    mp3_copy(lib->folder, (int32_t)sizeof(lib->folder), folder);
    lib->user_area = mp3_starts_with(folder, MP3_USER_ROOT);

    allow_dirs = mp3_depth(folder) == 0;
    n = mp3_dir_parse(g_json, n, entries, (int32_t)(sizeof(entries) / sizeof(entries[0])),
                      &truncated);
    if (n < 0) {
        lib->error = MOS_ERR_INVALID;
        return n;
    }
    for (int32_t i = 0; i < n; ++i) {
        if (mp3_is_hidden(entries[i].name)) {
            continue;
        }
        if (entries[i].is_dir) {
            if (!allow_dirs) {
                continue;
            }
            if (kept >= MP3_MAX_ENTRIES) {
                lib->truncated = true;
                break;
            }
            mp3_copy(lib->items[kept].name, (int32_t)sizeof(lib->items[kept].name),
                     entries[i].name);
            lib->items[kept].size = 0;
            lib->items[kept].kind = MP3_ENTRY_DIR;
            ++kept;
            continue;
        }
        if (!mp3_is_mp3(entries[i].name)) {
            continue;
        }
        if (kept >= MP3_MAX_ENTRIES) {
            lib->truncated = true;
            break;
        }
        mp3_copy(lib->items[kept].name, (int32_t)sizeof(lib->items[kept].name), entries[i].name);
        lib->items[kept].size = entries[i].size;
        lib->items[kept].kind = MP3_ENTRY_FILE;
        ++kept;
    }
    lib->count = kept;
    if (truncated) {
        lib->truncated = true;
    }
    Sort(lib);
    lib->ok = true;
    return lib->count;
}

static bool SamePath(const char* a, const char* b) {
    return a != NULL && b != NULL && mp3_eq(a, b);
}

int32_t mp3_lib_scan(const struct mos_api* A, void* H, mp3_library_t* lib, const char* wanted) {
    char base[MP3_FOLDER_MAX];
    const char* candidates[3];
    int32_t candidate_count = 0;
    bool have_base = false;

    if (lib == NULL) {
        return MOS_ERR_INVALID;
    }
    lib->count = 0;
    lib->truncated = false;
    lib->ok = false;
    lib->error = MOS_OK;
    lib->user_area = false;
    lib->folder[0] = '\0';

    have_base = mp3_split_root(wanted, base, (int32_t)sizeof(base));
    if (have_base) {
        candidates[candidate_count++] = wanted;
        if (!SamePath(wanted, base)) {
            candidates[candidate_count++] = base;
        }
        if (!mp3_starts_with(base, MP3_APP_ROOT)) {
            candidates[candidate_count++] = MP3_APP_ROOT;
        } else {
            candidates[candidate_count++] = MP3_USER_ROOT;
        }
    } else {
        candidates[candidate_count++] = MP3_USER_ROOT;
        candidates[candidate_count++] = MP3_APP_ROOT;
    }

    /* First readable folder wins. The user root is special: if it exists but
     * has no music yet, the app's bundled music/ folder is a better start. */
    for (int32_t i = 0; i < candidate_count; ++i) {
        int32_t rc = ReadFolder(A, H, lib, candidates[i]);
        if (rc < 0) {
            continue;
        }
        if (rc > 0) {
            return lib->count;
        }
        /* An empty root falls through to the other music root; an empty album
         * stays an empty album so the user can see where they are. */
        if (mp3_depth(candidates[i]) == 0 && i + 1 < candidate_count) {
            static mp3_library_t probe;
            int32_t other = ReadFolder(A, H, &probe, candidates[i + 1]);
            if (other > 0) {
                *lib = probe;
                return lib->count;
            }
        }
        return lib->count;
    }
    lib->ok = false;
    lib->count = 0;
    /* A fresh install has neither folder. Create the app's own music/ so the
     * user sees the empty state and a place to copy files, not an IO error. */
    if (A != NULL && A->dir_create != NULL && MOS_HAS_FIELD(A, dir_create)) {
        int32_t rc;
        (void)A->dir_create(H, MP3_APP_ROOT);
        rc = ReadFolder(A, H, lib, MP3_APP_ROOT);
        if (rc >= 0) {
            return lib->count;
        }
    }
    if (lib->error == MOS_OK) {
        lib->error = MOS_ERR_IO;
    }
    return lib->error;
}

int32_t mp3_lib_file_count(const mp3_library_t* lib) {
    int32_t n = 0;
    if (lib == NULL) {
        return 0;
    }
    for (int32_t i = 0; i < lib->count; ++i) {
        if (lib->items[i].kind == MP3_ENTRY_FILE) {
            ++n;
        }
    }
    return n;
}

int32_t mp3_lib_file_at(const mp3_library_t* lib, int32_t n) {
    int32_t seen = 0;
    if (lib == NULL || n < 0) {
        return -1;
    }
    for (int32_t i = 0; i < lib->count; ++i) {
        if (lib->items[i].kind != MP3_ENTRY_FILE) {
            continue;
        }
        if (seen == n) {
            return i;
        }
        ++seen;
    }
    return -1;
}

int32_t mp3_lib_file_index(const mp3_library_t* lib, const char* name) {
    int32_t seen = 0;
    if (lib == NULL || name == NULL) {
        return -1;
    }
    for (int32_t i = 0; i < lib->count; ++i) {
        if (lib->items[i].kind != MP3_ENTRY_FILE) {
            continue;
        }
        if (mp3_eq(lib->items[i].name, name)) {
            return seen;
        }
        ++seen;
    }
    return -1;
}

void mp3_lib_path(const mp3_library_t* lib, int32_t index, char* out, int32_t cap) {
    if (out == NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    if (lib == NULL || index < 0 || index >= lib->count) {
        return;
    }
    mp3_join(out, cap, lib->folder, lib->items[index].name);
}
