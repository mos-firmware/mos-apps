#include "vault_index.h"

#include <string.h>

#include "vault_md.h"
#include "vault_util.h"

/* Static scratch: this app has no allocator, and none of these are reentrant. */
static char g_dir_json[V_DIR_LIST_MAX];
static char g_scan_buf[V_NOTE_READ_MAX + 1];
static char g_walk_stack[64][V_PATH_MAX];
static uint8_t g_walk_depth[64];
static char g_subdirs[V_MAX_ENTRIES][V_NAME_MAX];
static uint16_t g_tag_slots[8192];          /* tag intern table: index + 1 */
static uint32_t g_word_slots[1024];         /* per-note word dedupe: hash | 1 */
static uint16_t g_back_count[V_MAX_NOTES];
static v_hit_t g_hits[V_MAX_NOTES];

#define V_WALK_DIRS 64
#define V_IO_BUF 4096

/* --------------------------------------------------------------- json bits */

static const char* SkipSpace(const char* p, const char* end) {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) {
        ++p;
    }
    return p;
}

static const char* ReadJsonString(const char* p, const char* end, char* out, int32_t cap) {
    int32_t w = 0;
    if (p >= end || *p != '"') {
        return NULL;
    }
    ++p;
    while (p < end && *p != '"') {
        char c = *p;
        if (c == '\\' && p + 1 < end) {
            ++p;
            switch (*p) {
                case 'n': c = '\n'; break;
                case 't': c = '\t'; break;
                case 'r': c = '\r'; break;
                case 'u':
                    c = '?';
                    if (p + 4 < end) {
                        p += 4;
                    }
                    break;
                default: c = *p; break;
            }
        }
        if (out != NULL && w < cap - 1) {
            out[w++] = c;
        }
        ++p;
    }
    if (p < end) {
        ++p;
    }
    if (out != NULL && cap > 0) {
        out[w] = '\0';
    }
    return p;
}

static const char* FindKeyValue(const char* start, const char* end, const char* key) {
    int32_t klen = v_len(key);
    const char* p = start;
    while (p < end) {
        if (*p != '"') {
            ++p;
            continue;
        }
        const char* key_start = p + 1;
        const char* key_end = key_start;
        while (key_end < end && *key_end != '"') {
            ++key_end;
        }
        if (key_end >= end) {
            return NULL;
        }
        p = key_end + 1;
        if (key_end - key_start == klen) {
            bool same = true;
            for (int32_t i = 0; i < klen; ++i) {
                if (v_lower(key_start[i]) != v_lower(key[i])) {
                    same = false;
                    break;
                }
            }
            if (same) {
                p = SkipSpace(p, end);
                if (p < end && *p == ':') {
                    return SkipSpace(p + 1, end);
                }
            }
        }
        p = SkipSpace(p, end);
        if (p < end && *p == ':') {
            p = SkipSpace(p + 1, end);
            if (p < end && *p == '"') {
                const char* q = ReadJsonString(p, end, NULL, 0);
                p = q != NULL ? q : end;
            } else {
                while (p < end && *p != ',' && *p != '}') {
                    ++p;
                }
            }
        }
    }
    return NULL;
}

static bool JsonKeyString(const char* obj, const char* end, const char* key, char* out, int32_t cap) {
    const char* p = FindKeyValue(obj, end, key);
    if (p == NULL || p >= end || *p != '"') {
        return false;
    }
    return ReadJsonString(p, end, out, cap) != NULL;
}

static int64_t JsonKeyInt(const char* obj, const char* end, const char* key) {
    const char* p = FindKeyValue(obj, end, key);
    int64_t v = 0;
    if (p == NULL) {
        return 0;
    }
    while (p < end && *p >= '0' && *p <= '9') {
        v = v * 10 + (*p - '0');
        ++p;
    }
    return v;
}

static bool JsonKeyBool(const char* obj, const char* end, const char* key, bool* out) {
    const char* p = FindKeyValue(obj, end, key);
    if (p == NULL) {
        return false;
    }
    if (p + 4 <= end && v_ci_has_prefix(p, "true")) {
        *out = true;
        return true;
    }
    if (p + 5 <= end && v_ci_has_prefix(p, "false")) {
        *out = false;
        return true;
    }
    return false;
}

/* ------------------------------------------------------------------ walk */

typedef bool (*v_visit_fn)(void* context, const char* path, uint32_t size);

typedef struct {
    uint64_t hash;
    int32_t files;
    int32_t dirs_failed;
    int32_t dirs_seen;
    bool truncated;
} v_walk_t;

static int32_t MakeChild(char* out, int32_t cap, const char* dir, const char* name) {
    int32_t w = 0;
    if (out == NULL || cap <= 0) {
        return -1;
    }
    out[0] = '\0';
    if (dir != NULL && dir[0] != '\0') {
        v_copy(out, cap, dir);
        v_append_ch(out, cap, '/');
    }
    v_append(out, cap, name);
    w = v_len(out);
    if (w >= cap - 1 || w >= V_PATH_MAX - 1) {
        out[0] = '\0';
        return -1;
    }
    return w;
}

/* Iterative depth-first walk with an explicit stack: no recursion, no heap.
 * Hidden entries and non-.md files are skipped (so .obsidian/ is untouched). */
static int32_t WalkVault(const struct mos_api* api, void* host, v_visit_fn visit, void* context,
                         v_walk_t* walk) {
    int32_t sp = 0;
    bool stop = false;
    if (api == NULL || api->dir_list == NULL) {
        return MOS_ERR_UNSUPPORTED;
    }
    memset(walk, 0, sizeof(*walk));
    memset(g_walk_stack, 0, sizeof(g_walk_stack));
    v_copy(g_walk_stack[sp], V_PATH_MAX, V_VAULT_DIR);
    g_walk_depth[sp] = 0;
    ++sp;

    while (sp > 0 && !stop) {
        --sp;
        char dir[V_PATH_MAX];
        int32_t depth = g_walk_depth[sp];
        v_copy(dir, V_PATH_MAX, g_walk_stack[sp]);
        if (++walk->dirs_seen > V_MAX_DIRS) {
            walk->truncated = true;
            break;
        }
        int32_t n = api->dir_list(host, dir, g_dir_json, (uint32_t)sizeof(g_dir_json) - 1);
        if (n < 0) {
            if (v_eq(dir, V_VAULT_DIR)) {
                return n;
            }
            ++walk->dirs_failed;
            continue;
        }
        if (n >= (int32_t)sizeof(g_dir_json) - 1) {
            walk->truncated = true;
            n = (int32_t)sizeof(g_dir_json) - 1;
        }
        g_dir_json[n] = '\0';

        int32_t sub_count = 0;
        int32_t entries = 0;
        const char* p = g_dir_json;
        const char* end = g_dir_json + n;
        while (p < end) {
            p = SkipSpace(p, end);
            if (p >= end) {
                break;
            }
            if (*p != '{') {
                if (*p == '"') {
                    const char* q = ReadJsonString(p, end, NULL, 0);
                    p = q != NULL ? q : p + 1;
                } else {
                    ++p;
                }
                continue;
            }
            const char* obj = p;
            const char* obj_end = p;
            int32_t braces = 0;
            bool in_string = false;
            while (obj_end < end) {
                char c = *obj_end;
                if (in_string) {
                    if (c == '\\' && obj_end + 1 < end) {
                        obj_end += 2;
                        continue;
                    }
                    if (c == '"') {
                        in_string = false;
                    }
                } else if (c == '"') {
                    in_string = true;
                } else if (c == '{') {
                    ++braces;
                } else if (c == '}') {
                    --braces;
                    if (braces == 0) {
                        ++obj_end;
                        break;
                    }
                }
                ++obj_end;
            }
            if (++entries > V_MAX_ENTRIES) {
                walk->truncated = true;
                break;
            }

            char name[V_NAME_MAX];
            name[0] = '\0';
            if (!JsonKeyString(obj, obj_end, "name", name, (int32_t)sizeof(name))) {
                p = obj_end;
                continue;
            }
            const char* base = v_basename(name);
            int64_t size = JsonKeyInt(obj, obj_end, "size");
            bool is_dir = false;
            if (!JsonKeyBool(obj, obj_end, "dir", &is_dir)) {
                char type[16];
                type[0] = '\0';
                if (JsonKeyString(obj, obj_end, "type", type, (int32_t)sizeof(type))) {
                    is_dir = v_ci_has_prefix(type, "dir");
                }
            }
            bool hidden = v_is_hidden(base);
            if (!hidden) {
                if (is_dir) {
                    if (depth + 1 >= V_MAX_DIR_DEPTH || sp >= V_WALK_DIRS) {
                        walk->truncated = true;
                    } else if (sub_count < V_MAX_ENTRIES) {
                        v_copy(g_subdirs[sub_count], V_NAME_MAX, base);
                        ++sub_count;
                    } else {
                        walk->truncated = true;
                    }
                } else if (v_is_md_name(base)) {
                    char path[V_PATH_MAX];
                    if (MakeChild(path, (int32_t)sizeof(path), dir, base) > 0) {
                        /* The index stores vault-relative paths ("Notes/x.md"), not
                         * app paths ("vault/Notes/x.md"): that is what the UI shows
                         * and what link resolution compares. */
                        const char* rel = path;
                        int32_t root_len = v_len(V_VAULT_DIR);
                        if (v_has_prefix(path, V_VAULT_DIR) && path[root_len] == '/') {
                            rel = path + root_len + 1;
                        }
                        uint64_t h = v_hash64(rel);
                        h ^= (uint64_t)(size > 0 ? size : 0) * 0x9e3779b97f4a7c15ull;
                        walk->hash = v_hash_mix(walk->hash, h);
                        ++walk->files;
                        if (visit != NULL && !visit(context, rel, size > 0 ? (uint32_t)size : 0)) {
                            stop = true;
                        }
                    }
                }
            }
            p = obj_end;
            if (stop) {
                break;
            }
        }

        /* Push subfolders after the files were visited (stack = LIFO). */
        for (int32_t i = sub_count - 1; i >= 0 && !stop; --i) {
            char child[V_PATH_MAX];
            if (MakeChild(child, (int32_t)sizeof(child), dir, g_subdirs[i]) <= 0) {
                walk->truncated = true;
                continue;
            }
            if (sp >= V_WALK_DIRS) {
                walk->truncated = true;
                continue;
            }
            v_copy(g_walk_stack[sp], V_PATH_MAX, child);
            g_walk_depth[sp] = (uint8_t)(depth + 1);
            ++sp;
        }
    }
    return MOS_OK;
}

int32_t v_index_fingerprint(const struct mos_api* api, void* host, uint64_t* hash, int32_t* files,
                            bool* truncated) {
    v_walk_t walk;
    int32_t rc = WalkVault(api, host, NULL, NULL, &walk);
    if (hash != NULL) {
        *hash = walk.hash;
    }
    if (files != NULL) {
        *files = walk.files;
    }
    if (truncated != NULL) {
        *truncated = walk.truncated;
    }
    return rc;
}

/* ----------------------------------------------------------------- words */

typedef struct {
    v_index_t* index;
    int32_t added;
    bool full;
} v_words_t;

static bool IsWordChar(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c >= 0x80 || c == '_';
}

static void AddWord(v_words_t* w, const char* raw, int32_t len) {
    char word[V_WORD_MAX + 1];
    int32_t n = 0;
    if (w->full || len < 2) {
        return;
    }
    for (int32_t i = 0; i < len && n < V_WORD_MAX; ++i) {
        word[n++] = v_lower(raw[i]);
    }
    word[n] = '\0';
    n = v_utf8_trim(word);
    if (n < 2) {
        return;
    }
    uint32_t h = (uint32_t)v_hash64(word) | 1u;
    uint32_t slot = h & 1023u;
    for (int32_t probe = 0; probe < 1024; ++probe) {
        if (g_word_slots[slot] == 0) {
            break;
        }
        if (g_word_slots[slot] == h) {
            return;
        }
        slot = (slot + 1) & 1023u;
    }
    if (w->added >= V_WORDS_PER_NOTE) {
        w->full = true;
        return;
    }
    if (w->index->word_used + (uint32_t)n + 1 > V_WORD_POOL_MAX) {
        w->index->words_truncated = true;
        w->full = true;
        return;
    }
    for (int32_t i = 0; i < n; ++i) {
        w->index->words[w->index->word_used++] = word[i];
    }
    w->index->words[w->index->word_used++] = '\n';
    g_word_slots[slot] = h;
    ++w->added;
}

static void AddTextWords(v_words_t* w, const char* text, int32_t len) {
    int32_t i = 0;
    while (i < len) {
        if (!IsWordChar((unsigned char)text[i])) {
            ++i;
            continue;
        }
        int32_t start = i;
        while (i < len && IsWordChar((unsigned char)text[i])) {
            ++i;
        }
        AddWord(w, text + start, i - start);
    }
}

/* ------------------------------------------------------------- tag intern */

static int32_t InternTag(v_index_t* index, const char* tag) {
    uint32_t slot = (uint32_t)v_hash64(tag) & 8191u;
    for (int32_t probe = 0; probe < 8192; ++probe) {
        uint16_t v = g_tag_slots[slot];
        if (v == 0) {
            break;
        }
        if (v_eq(index->tags[v - 1], tag)) {
            return (int32_t)v - 1;
        }
        slot = (slot + 1) & 8191u;
    }
    if (index->tag_count >= V_MAX_TAGS) {
        return -1;
    }
    int32_t id = index->tag_count++;
    v_copy(index->tags[id], V_TAG_MAX, tag);
    index->tag_use[id] = 0;
    slot = (uint32_t)v_hash64(tag) & 8191u;
    while (g_tag_slots[slot] != 0) {
        slot = (slot + 1) & 8191u;
    }
    g_tag_slots[slot] = (uint16_t)(id + 1);
    return id;
}

/* --------------------------------------------------------------- scanning */

typedef struct {
    v_index_t* index;
    v_progress_fn progress;
    void* context;
    int32_t total;
    int32_t done;
} v_scan_t;

static void SetTitleFromFile(v_note_t* note) {
    char stem[V_TITLE_MAX];
    v_stem(v_basename(note->path), stem, (int32_t)sizeof(stem));
    v_clean_name(stem, note->title, V_TITLE_MAX);
    note->flags |= V_NOTE_NO_TITLE;
}

static void ScanOneNote(v_scan_t* scan, const struct mos_api* api, void* host, const char* path,
                        uint32_t size) {
    v_index_t* index = scan->index;
    v_note_t* note;
    char title[V_TITLE_MAX * 2];
    v_md_tags_t tags;
    v_md_links_t links;
    v_words_t words;
    uint32_t word_start;
    int32_t got = 0;

    if (index->note_count >= V_MAX_NOTES) {
        index->notes_truncated = true;
        return;
    }
    note = &index->notes[index->note_count];
    memset(note, 0, sizeof(*note));
    v_copy(note->path, V_PATH_MAX, path);
    SetTitleFromFile(note);
    note->bytes = size;

    if (size > V_NOTE_SKIP_BYTES) {
        note->flags = (uint8_t)(V_NOTE_LARGE | V_NOTE_NO_TITLE);
        ++index->skipped_large;
        ++index->note_count;
        ++scan->done;
        return;
    }

    char app_path[V_PATH_MAX];
    v_copy(app_path, (int32_t)sizeof(app_path), V_VAULT_DIR);
    v_append_ch(app_path, (int32_t)sizeof(app_path), '/');
    v_append(app_path, (int32_t)sizeof(app_path), path);
    void* file = api->file_open != NULL ? api->file_open(host, app_path, MOS_FILE_READ) : NULL;
    if (file == NULL) {
        note->flags = (uint8_t)(V_NOTE_UNREADABLE | V_NOTE_NO_TITLE);
        ++index->unreadable;
        ++index->note_count;
        ++scan->done;
        return;
    }
    while (got < V_NOTE_READ_MAX) {
        int32_t want = V_NOTE_READ_MAX - got;
        if (want > V_SCAN_CHUNK) {
            want = V_SCAN_CHUNK;
        }
        int32_t n = api->file_read != NULL ? api->file_read(host, file, g_scan_buf + got, (uint32_t)want) : -1;
        if (n <= 0) {
            break;
        }
        got += n;
    }
    int64_t real_size = api->file_size != NULL ? api->file_size(host, file) : 0;
    api->file_close(host, file);
    if (got <= 0 && real_size > 0) {
        note->flags = (uint8_t)(V_NOTE_UNREADABLE | V_NOTE_NO_TITLE);
        ++index->unreadable;
        ++index->note_count;
        ++scan->done;
        return;
    }
    g_scan_buf[got] = '\0';
    if (real_size > got) {
        note->flags |= V_NOTE_TRUNCATED;
    }
    if (real_size > 0 && real_size < 0x7FFFFFFF) {
        note->bytes = (uint32_t)real_size;
    }

    v_md_extract(g_scan_buf, got, title, (int32_t)sizeof(title), &tags, &links);
    if (title[0] != '\0') {
        v_copy(note->title, V_TITLE_MAX, title);
        note->flags &= (uint8_t)~V_NOTE_NO_TITLE;
    }

    words.index = index;
    words.added = 0;
    words.full = false;
    memset(g_word_slots, 0, sizeof(g_word_slots));
    word_start = index->word_used;
    AddTextWords(&words, note->title, v_len(note->title));
    for (int32_t i = 0; i < tags.count; ++i) {
        AddTextWords(&words, tags.items[i], v_len(tags.items[i]));
    }
    AddTextWords(&words, g_scan_buf, got);
    note->word_start = word_start;
    note->word_end = index->word_used;

    for (int32_t i = 0; i < tags.count; ++i) {
        int32_t id = InternTag(index, tags.items[i]);
        if (id >= 0 && note->tag_count < V_TAGS_PER_NOTE) {
            index->note_tags[index->note_count][note->tag_count] = (uint16_t)id;
            ++note->tag_count;
            if (index->tag_use[id] < 0xFFFF) {
                ++index->tag_use[id];
            }
        }
    }

    note->link_start = (uint16_t)index->link_count;
    for (int32_t i = 0; i < links.count; ++i) {
        if (index->link_count >= V_MAX_LINKS) {
            break;
        }
        v_link_t* link = &index->links[index->link_count];
        memset(link, 0, sizeof(*link));
        v_copy(link->target, V_LINK_MAX, links.items[i]);
        link->kind = links.kinds[i] == V_MD_LINK_FILE ? V_LINK_MD : V_LINK_WIKI;
        ++index->link_count;
        ++note->link_count;
    }

    ++index->note_count;
    ++scan->done;
    if (scan->progress != NULL && (scan->done % 100 == 0)) {
        scan->progress(scan->context, scan->done, scan->total);
    }
}

/* Link resolution ---------------------------------------------------------- */

static bool CiEqualN(const char* a, const char* b, int32_t n) {
    for (int32_t i = 0; i < n; ++i) {
        if (v_lower(a[i]) != v_lower(b[i])) {
            return false;
        }
    }
    return true;
}

/* Length of a path with its ".md" suffix removed (no copy). */
static int32_t PathBodyLen(const char* path) {
    int32_t n = v_len(path);
    if (n >= 3 && path[n - 3] == '.' && v_lower(path[n - 2]) == 'm' && v_lower(path[n - 1]) == 'd') {
        return n - 3;
    }
    return n;
}

static bool TargetEndsWithMd(const char* target) {
    int32_t n = v_len(target);
    return n >= 3 && target[n - 3] == '.' && v_lower(target[n - 2]) == 'm' &&
           v_lower(target[n - 1]) == 'd';
}

/* Wiki links resolve by filename anywhere in the vault (Obsidian's rule), or
 * by a path suffix when written with folders. Ambiguity is counted; the
 * lexicographically first path wins so the result is stable. */
static int32_t ResolveWiki(const v_index_t* index, const char* target, uint16_t* matches) {
    char want[V_LINK_MAX];
    int32_t want_len = 0;
    int32_t best = -1;
    uint16_t count = 0;
    bool has_slash = false;
    v_copy(want, (int32_t)sizeof(want), target);
    if (TargetEndsWithMd(want)) {
        want[v_len(want) - 3] = '\0';
    }
    want_len = v_len(want);
    for (int32_t i = 0; i < want_len; ++i) {
        if (want[i] == '/') {
            has_slash = true;
            break;
        }
    }
    if (want_len == 0) {
        if (matches != NULL) {
            *matches = 0;
        }
        return -1;
    }
    for (int32_t i = 0; i < index->note_count; ++i) {
        const char* path = index->notes[i].path;
        int32_t body = PathBodyLen(path);
        bool hit = false;
        if (has_slash) {
            if (body == want_len) {
                hit = CiEqualN(path, want, want_len);
            } else if (body > want_len && path[body - want_len - 1] == '/') {
                hit = CiEqualN(path + body - want_len, want, want_len);
            }
        } else {
            int32_t base = body;
            while (base > 0 && path[base - 1] != '/') {
                --base;
            }
            hit = (body - base == want_len) && CiEqualN(path + base, want, want_len);
        }
        if (hit) {
            ++count;
            if (best < 0 || v_ci_cmp(index->notes[i].path, index->notes[best].path) < 0) {
                best = i;
            }
        }
    }
    if (matches != NULL) {
        *matches = count;
    }
    return best;
}

static int32_t ResolveMarkdown(const v_index_t* index, const v_note_t* from, const char* target,
                               uint16_t* matches) {
    char dir[V_PATH_MAX];
    char full[V_PATH_MAX];
    int32_t want_len;
    int32_t best = -1;
    uint16_t count = 0;
    v_dirname(from->path, dir, (int32_t)sizeof(dir));
    if (!v_path_join(dir, target, full, (int32_t)sizeof(full))) {
        if (matches != NULL) {
            *matches = 0;
        }
        return -1;
    }
    want_len = PathBodyLen(full);
    for (int32_t i = 0; i < index->note_count; ++i) {
        const char* path = index->notes[i].path;
        if (PathBodyLen(path) == want_len && CiEqualN(path, full, want_len)) {
            ++count;
            if (best < 0) {
                best = i;
            }
        }
    }
    if (matches != NULL) {
        *matches = count;
    }
    return best;
}

/* One backlink per source note, even when it links twice with different
 * spellings ([[Note]] and [text](Note.md) both count once). */
static bool LinkAlreadyCounted(const v_index_t* index, const v_note_t* note, int32_t k) {
    uint16_t target = index->links[note->link_start + k].note;
    if (target == 0) {
        return true;
    }
    for (int32_t j = 0; j < k; ++j) {
        if (index->links[note->link_start + j].note == target) {
            return true;
        }
    }
    return false;
}

static void ResolveLinks(v_index_t* index) {
    memset(g_back_count, 0, sizeof(g_back_count));
    index->backlink_count = 0;

    for (int32_t i = 0; i < index->note_count; ++i) {
        v_note_t* note = &index->notes[i];
        for (int32_t k = 0; k < note->link_count; ++k) {
            v_link_t* link = &index->links[note->link_start + k];
            uint16_t matches = 0;
            int32_t target = link->kind == V_LINK_MD ? ResolveMarkdown(index, note, link->target, &matches)
                                                     : ResolveWiki(index, link->target, &matches);
            link->note = target >= 0 ? (uint16_t)(target + 1) : 0;
            link->ambiguous = matches;
        }
    }

    for (int32_t i = 0; i < index->note_count; ++i) {
        const v_note_t* note = &index->notes[i];
        for (int32_t k = 0; k < note->link_count; ++k) {
            int32_t target;
            if (LinkAlreadyCounted(index, note, k)) {
                continue;
            }
            target = (int32_t)index->links[note->link_start + k].note - 1;
            if (target != i && g_back_count[target] < 0xFFFF) {
                ++g_back_count[target];
            }
        }
    }

    for (int32_t i = 0; i < index->note_count; ++i) {
        v_note_t* note = &index->notes[i];
        uint32_t start = (uint32_t)index->backlink_count;
        uint32_t want = g_back_count[i];
        if (start + want > V_MAX_BACKLINKS) {
            want = start < V_MAX_BACKLINKS ? V_MAX_BACKLINKS - start : 0;
        }
        note->back_start = (uint16_t)start;
        note->back_count = (uint16_t)want;
        index->backlink_count = (int32_t)(start + want);
    }
    /* Fill with a cursor per target. */
    static uint16_t cursor[V_MAX_NOTES];
    for (int32_t i = 0; i < index->note_count; ++i) {
        cursor[i] = index->notes[i].back_start;
    }
    for (int32_t i = 0; i < index->note_count; ++i) {
        const v_note_t* note = &index->notes[i];
        for (int32_t k = 0; k < note->link_count; ++k) {
            int32_t target;
            if (LinkAlreadyCounted(index, note, k)) {
                continue;
            }
            target = (int32_t)index->links[note->link_start + k].note - 1;
            if (target == i ||
                cursor[target] >= index->notes[target].back_start + index->notes[target].back_count) {
                continue;
            }
            index->backlinks[cursor[target]++] = (uint16_t)i;
        }
    }
}

/* -------------------------------------------------------------------- scan */

typedef struct {
    v_scan_t* scan;
    const struct mos_api* api;
    void* host;
} v_scan_visit_t;

static bool ScanVisitor(void* context, const char* path, uint32_t size) {
    v_scan_visit_t* visit = (v_scan_visit_t*)context;
    ScanOneNote(visit->scan, visit->api, visit->host, path, size);
    return true;
}

int32_t v_index_scan(const struct mos_api* api, void* host, v_index_t* index, uint64_t hash,
                     v_progress_fn progress, void* context, int32_t total_hint) {
    v_scan_t scan;
    v_scan_visit_t visit;
    v_walk_t walk;
    int32_t rc;

    if (api == NULL || index == NULL) {
        return MOS_ERR_INVALID;
    }
    memset(index, 0, sizeof(*index));
    memset(g_tag_slots, 0, sizeof(g_tag_slots));
    index->listing_hash = hash;
    index->built_epoch = api->time_epoch != NULL ? api->time_epoch(host) : 0;

    scan.index = index;
    scan.progress = progress;
    scan.context = context;
    scan.total = total_hint > 0 ? total_hint : 0;
    scan.done = 0;
    visit.scan = &scan;
    visit.api = api;
    visit.host = host;

    if (progress != NULL) {
        progress(context, 0, scan.total);
    }
    rc = WalkVault(api, host, ScanVisitor, &visit, &walk);
    if (rc != MOS_OK) {
        return rc;
    }
    index->dirs_failed = walk.dirs_failed;
    if (walk.truncated) {
        index->dirs_truncated = true;
    }
    ResolveLinks(index);
    if (progress != NULL) {
        progress(context, index->note_count, index->note_count);
    }
    return MOS_OK;
}

/* ------------------------------------------------------------- persistence */

typedef struct {
    const struct mos_api* api;
    void* host;
    void* file;
    uint8_t buf[V_IO_BUF];
    int32_t used;
    bool error;
} v_writer_t;

static void WFlush(v_writer_t* w) {
    if (w->used <= 0 || w->error) {
        return;
    }
    if (w->api->file_write == NULL || w->api->file_write(w->host, w->file, w->buf, (uint32_t)w->used) != w->used) {
        w->error = true;
    }
    w->used = 0;
}

static void WBytes(v_writer_t* w, const void* data, int32_t n) {
    const uint8_t* p = (const uint8_t*)data;
    while (n > 0 && !w->error) {
        int32_t room = (int32_t)sizeof(w->buf) - w->used;
        int32_t take = n < room ? n : room;
        for (int32_t i = 0; i < take; ++i) {
            w->buf[w->used + i] = p[i];
        }
        w->used += take;
        p += take;
        n -= take;
        if (w->used == (int32_t)sizeof(w->buf)) {
            WFlush(w);
        }
    }
}

static void WU8(v_writer_t* w, uint8_t v) {
    WBytes(w, &v, 1);
}

static void WU16(v_writer_t* w, uint16_t v) {
    uint8_t b[2] = {(uint8_t)(v & 0xFF), (uint8_t)(v >> 8)};
    WBytes(w, b, 2);
}

static void WU32(v_writer_t* w, uint32_t v) {
    uint8_t b[4] = {(uint8_t)(v & 0xFF), (uint8_t)((v >> 8) & 0xFF), (uint8_t)((v >> 16) & 0xFF),
                    (uint8_t)((v >> 24) & 0xFF)};
    WBytes(w, b, 4);
}

static void WU64(v_writer_t* w, uint64_t v) {
    WU32(w, (uint32_t)(v & 0xFFFFFFFFu));
    WU32(w, (uint32_t)(v >> 32));
}

static void WStr(v_writer_t* w, const char* s) {
    int32_t n = v_len(s);
    if (n > 0xFFFF) {
        n = 0xFFFF;
    }
    WU16(w, (uint16_t)n);
    WBytes(w, s, n);
}

typedef struct {
    const struct mos_api* api;
    void* host;
    void* file;
    uint8_t buf[V_IO_BUF];
    int32_t pos;
    int32_t len;
    bool error;
} v_reader_t;

static bool RFill(v_reader_t* r) {
    if (r->pos < r->len || r->error) {
        return !r->error;
    }
    if (r->api->file_read == NULL) {
        r->error = true;
        return false;
    }
    int32_t n = r->api->file_read(r->host, r->file, r->buf, (uint32_t)sizeof(r->buf));
    if (n <= 0) {
        r->error = true;
        return false;
    }
    r->pos = 0;
    r->len = n;
    return true;
}

static bool RBytes(v_reader_t* r, void* out, int32_t n) {
    uint8_t* p = (uint8_t*)out;
    while (n > 0) {
        if (!RFill(r)) {
            return false;
        }
        int32_t avail = r->len - r->pos;
        int32_t take = n < avail ? n : avail;
        for (int32_t i = 0; i < take; ++i) {
            p[i] = r->buf[r->pos + i];
        }
        r->pos += take;
        p += take;
        n -= take;
    }
    return true;
}

static bool RU8(v_reader_t* r, uint8_t* v) {
    return RBytes(r, v, 1);
}

static bool RU16(v_reader_t* r, uint16_t* v) {
    uint8_t b[2];
    if (!RBytes(r, b, 2)) {
        return false;
    }
    *v = (uint16_t)(b[0] | ((uint16_t)b[1] << 8));
    return true;
}

static bool RU32(v_reader_t* r, uint32_t* v) {
    uint8_t b[4];
    if (!RBytes(r, b, 4)) {
        return false;
    }
    *v = (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
    return true;
}

static bool RU64(v_reader_t* r, uint64_t* v) {
    uint32_t lo = 0;
    uint32_t hi = 0;
    if (!RU32(r, &lo) || !RU32(r, &hi)) {
        return false;
    }
    *v = (uint64_t)lo | ((uint64_t)hi << 32);
    return true;
}

static bool RStr(v_reader_t* r, char* out, int32_t cap) {
    uint16_t n = 0;
    if (!RU16(r, &n)) {
        return false;
    }
    int32_t w = 0;
    while (n > 0) {
        char chunk[64];
        int32_t take = n < (int32_t)sizeof(chunk) ? n : (int32_t)sizeof(chunk);
        if (!RBytes(r, chunk, take)) {
            return false;
        }
        for (int32_t i = 0; i < take; ++i) {
            if (out != NULL && w < cap - 1) {
                out[w++] = chunk[i];
            }
        }
        n = (uint16_t)(n - take);
    }
    if (out != NULL && cap > 0) {
        out[w] = '\0';
    }
    return true;
}

static void RecomputeTagUse(v_index_t* index) {
    memset(index->tag_use, 0, sizeof(index->tag_use));
    for (int32_t i = 0; i < index->note_count; ++i) {
        const v_note_t* note = &index->notes[i];
        for (int32_t k = 0; k < note->tag_count && k < V_TAGS_PER_NOTE; ++k) {
            uint16_t id = index->note_tags[i][k];
            if (id < index->tag_count && index->tag_use[id] < 0xFFFF) {
                ++index->tag_use[id];
            }
        }
    }
}

int32_t v_index_save(const struct mos_api* api, void* host, const v_index_t* index) {
    v_writer_t w;
    if (api == NULL || index == NULL || api->file_open == NULL || api->file_write == NULL) {
        return MOS_ERR_UNSUPPORTED;
    }
    if (api->dir_create != NULL && MOS_HAS_FIELD(api, dir_create)) {
        (void)api->dir_create(host, V_INDEX_DIR);
    }
    void* file = api->file_open(host, V_INDEX_TMP, MOS_FILE_WRITE | MOS_FILE_CREATE | MOS_FILE_TRUNCATE);
    if (file == NULL) {
        return MOS_ERR_IO;
    }
    memset(&w, 0, sizeof(w));
    w.api = api;
    w.host = host;
    w.file = file;

    WBytes(&w, "MOSVAULT", 8);
    WU16(&w, 1);
    WU16(&w, (uint16_t)((index->notes_truncated ? 1u : 0u) | (index->words_truncated ? 2u : 0u) |
                        (index->dirs_truncated ? 4u : 0u)));
    WU32(&w, (uint32_t)index->note_count);
    WU32(&w, (uint32_t)index->tag_count);
    WU32(&w, (uint32_t)index->link_count);
    WU32(&w, (uint32_t)index->backlink_count);
    WU64(&w, index->listing_hash);
    WU64(&w, (uint64_t)index->built_epoch);
    WU32(&w, (uint32_t)index->skipped_large);
    WU32(&w, (uint32_t)index->unreadable);
    WU32(&w, (uint32_t)index->dirs_failed);
    WU32(&w, index->word_used);
    WBytes(&w, index->words, (int32_t)index->word_used);

    for (int32_t i = 0; i < index->note_count; ++i) {
        const v_note_t* note = &index->notes[i];
        WStr(&w, note->path);
        WStr(&w, note->title);
        WU32(&w, note->bytes);
        WU32(&w, note->word_start);
        WU32(&w, note->word_end);
        WU16(&w, note->tag_count);
        WU16(&w, note->link_start);
        WU16(&w, note->link_count);
        WU16(&w, note->back_start);
        WU16(&w, note->back_count);
        WU8(&w, note->flags);
        for (int32_t k = 0; k < note->tag_count && k < V_TAGS_PER_NOTE; ++k) {
            WU16(&w, index->note_tags[i][k]);
        }
    }
    for (int32_t i = 0; i < index->tag_count; ++i) {
        WStr(&w, index->tags[i]);
    }
    for (int32_t i = 0; i < index->link_count; ++i) {
        const v_link_t* link = &index->links[i];
        WStr(&w, link->target);
        WU16(&w, link->note);
        WU16(&w, link->ambiguous);
        WU8(&w, link->kind);
    }
    for (int32_t i = 0; i < index->backlink_count; ++i) {
        WU16(&w, index->backlinks[i]);
    }
    WFlush(&w);
    api->file_close(host, file);
    if (w.error) {
        (void)api->file_remove(host, V_INDEX_TMP);
        return MOS_ERR_IO;
    }
    if (api->file_rename != NULL) {
        /* Keep the previous index on failure (USER-AREA-CONTRACT 3). */
        mos_result_t rc = api->file_rename(host, V_INDEX_TMP, V_INDEX_PATH);
        if (rc != MOS_OK) {
            (void)api->file_remove(host, V_INDEX_TMP);
            return MOS_ERR_IO;
        }
        return MOS_OK;
    }
    return MOS_ERR_UNSUPPORTED;
}

int32_t v_index_load(const struct mos_api* api, void* host, v_index_t* index) {
    v_reader_t r;
    char magic[8];
    uint16_t version = 0;
    uint16_t flags = 0;
    uint32_t note_count = 0;
    uint32_t tag_count = 0;
    uint32_t link_count = 0;
    uint32_t back_count = 0;
    uint32_t word_len = 0;
    uint64_t built_epoch = 0;
    uint32_t skipped = 0;
    uint32_t unreadable = 0;
    uint32_t dirs_failed = 0;

    if (api == NULL || index == NULL || api->file_open == NULL || api->file_read == NULL) {
        return MOS_ERR_UNSUPPORTED;
    }
    void* file = api->file_open(host, V_INDEX_PATH, MOS_FILE_READ);
    if (file == NULL) {
        return MOS_ERR_IO;
    }
    memset(&r, 0, sizeof(r));
    r.api = api;
    r.host = host;
    r.file = file;

    bool ok = RBytes(&r, magic, 8) && v_eq(magic, "MOSVAULT") && RU16(&r, &version) &&
              version == 1 && RU16(&r, &flags) && RU32(&r, &note_count) &&
              note_count <= V_MAX_NOTES && RU32(&r, &tag_count) && tag_count <= V_MAX_TAGS &&
              RU32(&r, &link_count) && link_count <= V_MAX_LINKS && RU32(&r, &back_count) &&
              back_count <= V_MAX_BACKLINKS && RU64(&r, &index->listing_hash) &&
              RU64(&r, &built_epoch) && RU32(&r, &skipped) && RU32(&r, &unreadable) &&
              RU32(&r, &dirs_failed) && RU32(&r, &word_len) && word_len <= V_WORD_POOL_MAX;

    if (ok) {
        memset(index->notes, 0, sizeof(index->notes));
        memset(index->note_tags, 0, sizeof(index->note_tags));
        memset(index->links, 0, sizeof(index->links));
        memset(index->backlinks, 0, sizeof(index->backlinks));
        memset(index->tags, 0, sizeof(index->tags));
        memset(index->tag_use, 0, sizeof(index->tag_use));
        index->note_count = (int32_t)note_count;
        index->tag_count = (int32_t)tag_count;
        index->link_count = (int32_t)link_count;
        index->backlink_count = (int32_t)back_count;
        index->word_used = word_len;
        index->built_epoch = (int64_t)built_epoch;
        index->skipped_large = skipped > 0x7FFFFFFF ? 0x7FFFFFFF : (int32_t)skipped;
        index->unreadable = unreadable > 0x7FFFFFFF ? 0x7FFFFFFF : (int32_t)unreadable;
        index->dirs_failed = dirs_failed > 0x7FFFFFFF ? 0x7FFFFFFF : (int32_t)dirs_failed;
        index->notes_truncated = (flags & 1u) != 0;
        index->words_truncated = (flags & 2u) != 0;
        index->dirs_truncated = (flags & 4u) != 0;
        ok = RBytes(&r, index->words, (int32_t)word_len);
    }

    for (uint32_t i = 0; ok && i < note_count; ++i) {
        v_note_t* note = &index->notes[i];
        uint16_t tag_c = 0;
        ok = RStr(&r, note->path, V_PATH_MAX) && RStr(&r, note->title, V_TITLE_MAX) &&
             RU32(&r, &note->bytes) && RU32(&r, &note->word_start) && RU32(&r, &note->word_end) &&
             RU16(&r, &tag_c) && tag_c <= V_TAGS_PER_NOTE && RU16(&r, &note->link_start) &&
             RU16(&r, &note->link_count) && RU16(&r, &note->back_start) &&
             RU16(&r, &note->back_count) && RU8(&r, &note->flags);
        if (!ok) {
            break;
        }
        note->tag_count = tag_c;
        for (uint16_t k = 0; ok && k < tag_c; ++k) {
            ok = RU16(&r, &index->note_tags[i][k]);
            if (ok && index->note_tags[i][k] >= tag_count) {
                ok = false;
            }
        }
        if (ok) {
            if (note->word_end > word_len || note->word_start > note->word_end ||
                note->link_start > link_count || note->link_count > link_count - note->link_start ||
                note->back_start > back_count || note->back_count > back_count - note->back_start) {
                ok = false;
            }
        }
    }
    for (uint32_t i = 0; ok && i < tag_count; ++i) {
        ok = RStr(&r, index->tags[i], V_TAG_MAX);
    }
    for (uint32_t i = 0; ok && i < link_count; ++i) {
        v_link_t* link = &index->links[i];
        ok = RStr(&r, link->target, V_LINK_MAX) && RU16(&r, &link->note) &&
             RU16(&r, &link->ambiguous) && RU8(&r, &link->kind);
    }
    for (uint32_t i = 0; ok && i < back_count; ++i) {
        ok = RU16(&r, &index->backlinks[i]);
        if (ok && index->backlinks[i] >= note_count) {
            ok = false;
        }
    }
    api->file_close(host, file);
    if (!ok) {
        index->note_count = 0;
        return MOS_ERR_INVALID;
    }
    RecomputeTagUse(index);
    return MOS_OK;
}

/* ----------------------------------------------------------------- queries */

int32_t v_index_find_path(const v_index_t* index, const char* path) {
    char ep[V_PATH_MAX];
    if (index == NULL || path == NULL) {
        return -1;
    }
    if (!v_path_join("", path, ep, (int32_t)sizeof(ep))) {
        return -1;
    }
    for (int32_t i = 0; i < index->note_count; ++i) {
        if (v_ci_cmp(index->notes[i].path, ep) == 0) {
            return i;
        }
    }
    return -1;
}

int32_t v_index_find_basename(const v_index_t* index, const char* stem) {
    if (index == NULL || stem == NULL || stem[0] == '\0') {
        return -1;
    }
    for (int32_t i = 0; i < index->note_count; ++i) {
        char name[V_TITLE_MAX];
        v_stem(v_basename(index->notes[i].path), name, (int32_t)sizeof(name));
        if (v_ci_cmp(name, stem) == 0) {
            return i;
        }
    }
    return -1;
}

int32_t v_index_resolve(const v_index_t* index, const char* target) {
    uint16_t matches = 0;
    if (index == NULL || target == NULL) {
        return -1;
    }
    return ResolveWiki(index, target, &matches);
}

int32_t v_index_resolve_link(const v_index_t* index, const char* from_path, const char* target,
                             uint8_t kind) {
    uint16_t matches = 0;
    v_note_t from;
    if (index == NULL || from_path == NULL || target == NULL) {
        return -1;
    }
    if (kind == V_LINK_MD) {
        memset(&from, 0, sizeof(from));
        v_copy(from.path, V_PATH_MAX, from_path);
        return ResolveMarkdown(index, &from, target, &matches);
    }
    return ResolveWiki(index, target, &matches);
}

int32_t v_index_backlinks(const v_index_t* index, int32_t note, int32_t* out, int32_t cap) {
    const v_note_t* n;
    int32_t count = 0;
    if (index == NULL || out == NULL || cap <= 0 || note < 0 || note >= index->note_count) {
        return 0;
    }
    n = &index->notes[note];
    for (int32_t i = 0; i < n->back_count && count < cap; ++i) {
        out[count++] = index->backlinks[n->back_start + i];
    }
    return count;
}

static bool WordMatches(const char* token, int32_t len, const char* term, int32_t term_len) {
    if (len < term_len) {
        return false;
    }
    if (term_len < 3 && len != term_len) {
        return false;
    }
    for (int32_t i = 0; i < term_len; ++i) {
        if (v_lower(token[i]) != term[i]) {
            return false;
        }
    }
    return true;
}

static bool NoteHasWord(const v_index_t* index, const v_note_t* note, const char* term,
                        int32_t term_len) {
    uint32_t at = note->word_start;
    while (at < note->word_end && at < index->word_used) {
        uint32_t start = at;
        while (at < note->word_end && index->words[at] != '\n') {
            ++at;
        }
        if (WordMatches(index->words + start, (int32_t)(at - start), term, term_len)) {
            return true;
        }
        ++at;
    }
    return false;
}

static bool NoteHasTag(const v_index_t* index, int32_t note_id, const char* term) {
    const v_note_t* note = &index->notes[note_id];
    for (int32_t i = 0; i < note->tag_count && i < V_TAGS_PER_NOTE; ++i) {
        uint16_t id = index->note_tags[note_id][i];
        if (id < (uint16_t)index->tag_count && v_ci_contains(index->tags[id], term)) {
            return true;
        }
    }
    return false;
}

typedef struct {
    const char* text;
    int32_t len;
} v_term_t;

int32_t v_index_search(const v_index_t* index, const char* query, v_hit_t* hits, int32_t cap) {
    v_term_t terms[8];
    int32_t term_count = 0;
    int32_t count = 0;
    char norm[128];

    if (index == NULL || query == NULL || hits == NULL || cap <= 0) {
        return 0;
    }
    v_lower_copy(norm, (int32_t)sizeof(norm), query);
    int32_t i = 0;
    while (norm[i] != '\0' && term_count < 8) {
        while (norm[i] != '\0' && v_is_space(norm[i])) {
            ++i;
        }
        if (norm[i] == '\0') {
            break;
        }
        if (norm[i] == '#') {
            ++i;
        }
        int32_t start = i;
        while (norm[i] != '\0' && !v_is_space(norm[i])) {
            ++i;
        }
        if (i - start >= 2) {
            terms[term_count].text = norm + start;
            terms[term_count].len = i - start;
            ++term_count;
        }
    }
    if (term_count == 0) {
        return 0;
    }

    for (int32_t n = 0; n < index->note_count; ++n) {
        const v_note_t* note = &index->notes[n];
        int32_t total = 0;
        int32_t where = 0;
        bool all = true;
        for (int32_t t = 0; t < term_count; ++t) {
            char term[128];
            int32_t len = terms[t].len;
            for (int32_t k = 0; k < len; ++k) {
                term[k] = terms[t].text[k];
            }
            term[len] = '\0';
            int32_t score = 0;
            int32_t field = 0;
            if (v_ci_contains(note->title, term)) {
                score = 3;
                field = 2;
            } else if (NoteHasTag(index, n, term)) {
                score = 2;
                field = 1;
            } else if (NoteHasWord(index, note, term, len)) {
                score = 1;
                field = 0;
            }
            if (score == 0) {
                all = false;
                break;
            }
            total += score;
            if (field > where) {
                where = field;
            }
        }
        if (!all) {
            continue;
        }
        g_hits[count].note = n;
        g_hits[count].score = (uint16_t)total;
        g_hits[count].where = (uint8_t)where;
        ++count;
    }

    for (int32_t a = 1; a < count; ++a) {
        v_hit_t hold = g_hits[a];
        int32_t b = a - 1;
        while (b >= 0) {
            const v_hit_t* prev = &g_hits[b];
            bool before;
            if (prev->score != hold.score) {
                before = prev->score > hold.score;
            } else {
                int32_t cmp = v_ci_cmp(index->notes[prev->note].title, index->notes[hold.note].title);
                if (cmp != 0) {
                    before = cmp < 0;
                } else {
                    before = v_ci_cmp(index->notes[prev->note].path, index->notes[hold.note].path) < 0;
                }
            }
            if (before) {
                break;
            }
            g_hits[b + 1] = *prev;
            --b;
        }
        g_hits[b + 1] = hold;
    }

    int32_t out = count < cap ? count : cap;
    for (int32_t k = 0; k < out; ++k) {
        hits[k] = g_hits[k];
    }
    return out;
}

int32_t v_index_tags_sorted(const v_index_t* index, int32_t* out, int32_t cap) {
    int32_t count = 0;
    if (index == NULL || out == NULL || cap <= 0) {
        return 0;
    }
    for (int32_t i = 0; i < index->tag_count && count < cap; ++i) {
        out[count++] = i;
    }
    for (int32_t a = 1; a < count; ++a) {
        int32_t hold = out[a];
        int32_t b = a - 1;
        while (b >= 0) {
            int32_t prev = out[b];
            bool before;
            if (index->tag_use[prev] != index->tag_use[hold]) {
                before = index->tag_use[prev] > index->tag_use[hold];
            } else {
                before = v_ci_cmp(index->tags[prev], index->tags[hold]) < 0;
            }
            if (before) {
                break;
            }
            out[b + 1] = prev;
            --b;
        }
        out[b + 1] = hold;
    }
    return count;
}

/* --- legacy import --- */
static const char* FindStr(const char* hay, const char* needle, const char* end) {
    size_t nl = strlen(needle);
    if (nl == 0) {
        return hay;
    }
    for (const char* p = hay; p + nl <= end; ++p) {
        if (strncmp(p, needle, nl) == 0) {
            return p;
        }
    }
    return NULL;
}

static bool LegacyIsMd(const char* name) {
    size_t l = strlen(name);
    return l > 3 && strcmp(name + l - 3, ".md") == 0;
}

static int32_t LegacyCopyFile(const struct mos_api* api, void* host, const char* src, const char* dst) {
    void* sf = api->file_open != NULL ? api->file_open(host, src, MOS_FILE_READ) : NULL;
    if (sf == NULL) {
        return MOS_ERR_IO;
    }
    void* df = api->file_open(host, dst, MOS_FILE_WRITE | MOS_FILE_CREATE | MOS_FILE_EXCLUSIVE);
    if (df == NULL) {
        if (api->file_close != NULL) api->file_close(host, sf);
        return MOS_ERR_IO;
    }
    char buf[512];
    bool failed = false;
    for (;;) {
        int32_t r = api->file_read != NULL ? api->file_read(host, sf, buf, (uint32_t)sizeof(buf)) : 0;
        if (r < 0) {
            failed = true;
            break;
        }
        if (r == 0) {
            break;
        }
        int32_t w = 0;
        if (api->file_write != NULL) {
            w = api->file_write(host, df, buf, (uint32_t)r);
        }
        if (w != r) {
            failed = true;
            break;
        }
    }
    if (api->file_close != NULL) api->file_close(host, sf);
    if (api->file_close != NULL) api->file_close(host, df);
    if (failed) {
        if (api != NULL && MOS_HAS_FIELD(api, file_remove) && api->file_remove != NULL) {
            api->file_remove(host, dst);
        }
        return MOS_ERR_IO;
    }
    return MOS_OK;
}

static int32_t LegacyImportDir(const struct mos_api* api, void* host, const char* src_dir, const char* dst_dir,
                              int32_t* copied, int32_t* skipped, int depth) {
    if (depth > V_MAX_DIR_DEPTH || api == NULL || api->dir_list == NULL) {
        return MOS_OK;
    }
    char json[V_DIR_LIST_MAX];
    int32_t n = api->dir_list(host, src_dir, json, (uint32_t)sizeof(json) - 1);
    if (n < 0) {
        return n;
    }
    if (n >= (int32_t)sizeof(json) - 1) {
        n = (int32_t)sizeof(json) - 2;
    }
    json[n] = '\0';
    json[n + 1] = '\0';

    const char* p = json;
    const char* end = json + n;
    while (p < end) {
        while (p < end && *p != '{') {
            ++p;
        }
        if (p >= end) {
            break;
        }
        const char* obj = p;
        const char* obj_end = p;
        int32_t braces = 0;
        bool in_string = false;
        while (obj_end < end) {
            char c = *obj_end;
            if (in_string) {
                if (c == '\\' && obj_end + 1 < end) {
                    obj_end += 2;
                    continue;
                }
                if (c == '"') {
                    in_string = false;
                }
            } else if (c == '"') {
                in_string = true;
            } else if (c == '{') {
                ++braces;
            } else if (c == '}') {
                --braces;
                if (braces == 0) {
                    ++obj_end;
                    break;
                }
            }
            ++obj_end;
        }
        if (obj_end > end) {
            obj_end = end;
        }

        char name[V_NAME_MAX];
        name[0] = '\0';
        /* extract name */
        const char* key = FindStr(obj, "\"name\"", obj_end);
        if (key != NULL && key < obj_end) {
            const char* colon = strchr(key, ':');
            if (colon != NULL && colon < obj_end) {
                const char* q = colon + 1;
                while (q < obj_end && (*q == ' ' || *q == '\t')) {
                    ++q;
                }
                if (q < obj_end && *q == '"') {
                    ++q;
                    size_t k = 0;
                    while (q < obj_end && *q != '"' && k + 1 < sizeof(name)) {
                        name[k++] = *q++;
                    }
                    name[k] = '\0';
                }
            }
        }

        bool is_dir = false;
        const char* tkey = FindStr(obj, "\"type\"", obj_end);
        if (tkey != NULL && tkey < obj_end) {
            const char* colon = strchr(tkey, ':');
            if (colon != NULL && colon < obj_end) {
                const char* q = colon + 1;
                while (q < obj_end && (*q == ' ' || *q == '\t')) {
                    ++q;
                }
                if (q < obj_end && *q == '"') {
                    ++q;
                    char type[16];
                    size_t k = 0;
                    while (q < obj_end && *q != '"' && k + 1 < sizeof(type)) {
                        type[k++] = *q++;
                    }
                    type[k] = '\0';
                    if (v_ci_has_prefix(type, "dir")) {
                        is_dir = true;
                    }
                }
            }
        }
        const char* dkey = FindStr(obj, "\"dir\"", obj_end);
        if (dkey != NULL && dkey < obj_end) {
            const char* colon = strchr(dkey, ':');
            if (colon != NULL && colon < obj_end) {
                const char* q = colon + 1;
                while (q < obj_end && (*q == ' ' || *q == '\t')) {
                    ++q;
                }
                if (q < obj_end && (strncmp(q, "true", 4) == 0)) {
                    is_dir = true;
                }
            }
        }

        if (name[0] != '\0' && !v_is_hidden(v_basename(name))) {
            char src_child[V_PATH_MAX];
            char dst_child[V_PATH_MAX];
            src_child[0] = '\0';
            dst_child[0] = '\0';
            v_append(src_child, (int32_t)sizeof(src_child), src_dir);
            v_append(src_child, (int32_t)sizeof(src_child), "/");
            v_append(src_child, (int32_t)sizeof(src_child), name);
            v_append(dst_child, (int32_t)sizeof(dst_child), dst_dir);
            v_append(dst_child, (int32_t)sizeof(dst_child), "/");
            v_append(dst_child, (int32_t)sizeof(dst_child), name);

            if (is_dir) {
                if (api->dir_create != NULL) {
                    api->dir_create(host, dst_child);
                }
                LegacyImportDir(api, host, src_child, dst_child, copied, skipped, depth + 1);
            } else if (LegacyIsMd(name)) {
                int32_t rc = LegacyCopyFile(api, host, src_child, dst_child);
                if (rc == MOS_OK) {
                    if (copied) ++*copied;
                } else if (skipped) {
                    ++*skipped;
                }
            }
        }

        p = obj_end;
    }
    return MOS_OK;
}

int32_t v_legacy_import(const struct mos_api* api, void* host, int32_t* copied, int32_t* skipped) {
    if (copied != NULL) {
        *copied = 0;
    }
    if (skipped != NULL) {
        *skipped = 0;
    }
    if (api == NULL) {
        return MOS_ERR_INVALID;
    }
    if (!(api->caps & MOS_CAP_FILE_EXCLUSIVE)) return MOS_ERR_UNSUPPORTED;
    if (api->dir_create != NULL) {
        api->dir_create(host, "user/notes");
        api->dir_create(host, "user/notes/imported");
    }
    LegacyImportDir(api, host, "vault", "user/notes/imported", copied, skipped, 0);
    return MOS_OK;
}
