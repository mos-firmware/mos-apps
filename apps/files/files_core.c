/* Directory JSON, sizes, path containment and catalogue helpers. */
#include "files_core.h"

#include <string.h>

static int32_t StrLen(const char* s) {
    int32_t n = 0;
    while (s != NULL && s[n] != '\0') {
        ++n;
    }
    return n;
}

static const char* FindText(const char* start, const char* end, const char* needle) {
    int32_t n = StrLen(needle);
    if (n == 0) {
        return start;
    }
    for (const char* p = start; p + n <= end; ++p) {
        int32_t i = 0;
        while (i < n && p[i] == needle[i]) {
            ++i;
        }
        if (i == n) {
            return p;
        }
    }
    return NULL;
}

static const char* FindChar(const char* start, const char* end, char c) {
    for (const char* p = start; p < end; ++p) {
        if (*p == c) {
            return p;
        }
    }
    return NULL;
}

static const char* SkipSpace(const char* p, const char* end) {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) {
        ++p;
    }
    return p;
}

/* Finds "key" only when it is followed by a colon, so a value like "type":"dir"
 * is not mistaken for a "dir" key. */
static const char* FindKey(const char* start, const char* end, const char* key) {
    int32_t len = StrLen(key);
    const char* p = start;
    while (p < end) {
        p = FindText(p, end, key);
        if (p == NULL) {
            return NULL;
        }
        const char* q = SkipSpace(p + len, end);
        if (q < end && *q == ':') {
            return p;
        }
        p += len;
    }
    return NULL;
}

/* p points at the opening quote; returns the position after the closing quote. */
static const char* ParseStringEx(const char* p, const char* end, char* out, size_t cap,
                                 bool* overflow) {
    if (overflow != NULL) {
        *overflow = false;
    }
    if (p >= end || *p != '"') {
        return NULL;
    }
    ++p;
    size_t at = 0;
    while (p < end && *p != '"') {
        char c = *p++;
        if (c == '\\' && p < end) {
            char esc = *p++;
            switch (esc) {
                case 'n':
                    c = '\n';
                    break;
                case 't':
                    c = '\t';
                    break;
                case 'r':
                    c = '\r';
                    break;
                case 'u':
                    for (int32_t i = 0; i < 4 && p < end; ++i) {
                        ++p;
                    }
                    c = '?';
                    break;
                default:
                    c = esc;
                    break;
            }
        }
        if (out != NULL && at + 1 < cap) {
            out[at++] = c;
        } else if (overflow != NULL) {
            *overflow = true;
        }
    }
    if (p >= end) {
        return NULL;
    }
    if (out != NULL && cap > 0) {
        out[at] = '\0';
    }
    return p + 1;
}

static const char* ParseString(const char* p, const char* end, char* out, size_t cap) {
    return ParseStringEx(p, end, out, cap, NULL);
}

static const char* ParseNumber(const char* p, const char* end, int64_t* out) {
    p = SkipSpace(p, end);
    bool negative = false;
    if (p < end && *p == '-') {
        negative = true;
        ++p;
    }
    int64_t value = 0;
    bool any = false;
    while (p < end && *p >= '0' && *p <= '9') {
        any = true;
        value = value * 10 + (*p - '0');
        ++p;
    }
    if (!any) {
        return NULL;
    }
    *out = negative ? -value : value;
    return p;
}

static const char* ParseBool(const char* p, const char* end, bool* out) {
    p = SkipSpace(p, end);
    if (p + 4 <= end && p[0] == 't' && p[1] == 'r' && p[2] == 'u' && p[3] == 'e') {
        *out = true;
        return p + 4;
    }
    if (p + 5 <= end && p[0] == 'f' && p[1] == 'a' && p[2] == 'l' && p[3] == 's' &&
        p[4] == 'e') {
        *out = false;
        return p + 5;
    }
    return NULL;
}

/* Value after a "key" (the caller passes the position after the closing quote). */
static const char* ValueStart(const char* p, const char* end) {
    p = SkipSpace(p, end);
    if (p < end && *p == ':') {
        ++p;
    }
    return SkipSpace(p, end);
}

bool files_parse_list_ex(const char* json, int32_t len, file_entry_t* out, int32_t max,
                         int32_t* count, int32_t* skipped) {
    if (count != NULL) {
        *count = 0;
    }
    if (skipped != NULL) {
        *skipped = 0;
    }
    if (json == NULL || len <= 0 || out == NULL || max <= 0) {
        return false;
    }
    const char* end = json + len;
    const char* open = FindChar(json, end, '[');
    if (open == NULL) {
        return false;
    }
    const char* p = open + 1;
    int32_t stored = 0;
    int32_t bad = 0;
    while (p < end) {
        const char* obj = FindChar(p, end, '{');
        if (obj == NULL) {
            break;
        }
        const char* close = FindChar(obj, end, '}');
        if (close == NULL) {
            ++bad;
            break;
        }
        file_entry_t entry;
        memset(&entry, 0, sizeof(entry));
        bool have_name = false;
        bool overflow = false;

        const char* name_key = FindKey(obj, close, "\"name\"");
        if (name_key != NULL) {
            const char* v = ValueStart(name_key + 6, close);
            if (v < close && *v == '"') {
                const char* after =
                    ParseStringEx(v, close, entry.name, sizeof(entry.name), &overflow);
                if (after != NULL && !overflow && entry.name[0] != '\0') {
                    have_name = true;
                }
            }
        }
        if (!have_name) {
            ++bad;
            p = close + 1;
            continue;
        }

        const char* dir_key = FindKey(obj, close, "\"dir\"");
        if (dir_key != NULL) {
            const char* v = ValueStart(dir_key + 5, close);
            (void)ParseBool(v, close, &entry.dir);
        } else {
            const char* type_key = FindKey(obj, close, "\"type\"");
            if (type_key != NULL) {
                char kind[16];
                const char* v = ValueStart(type_key + 6, close);
                if (ParseString(v, close, kind, sizeof(kind)) != NULL) {
                    entry.dir = strcmp(kind, "dir") == 0 || strcmp(kind, "directory") == 0;
                }
            }
        }

        const char* size_key = FindKey(obj, close, "\"size\"");
        if (size_key != NULL) {
            const char* v = ValueStart(size_key + 6, close);
            int64_t size = 0;
            if (ParseNumber(v, close, &size) != NULL && size >= 0) {
                entry.size = size;
            }
        }

        if (stored < max) {
            out[stored++] = entry;
        } else {
            ++bad; /* A bounded listing is incomplete, not collision-free. */
        }
        p = close + 1;
    }
    if (count != NULL) {
        *count = stored;
    }
    if (skipped != NULL) {
        *skipped = bad;
    }
    return true;
}

bool files_parse_list(const char* json, int32_t len, file_entry_t* out, int32_t max,
                      int32_t* count) {
    return files_parse_list_ex(json, len, out, max, count, NULL);
}

void files_format_size(int64_t bytes, char* out, size_t cap) {
    if (out == NULL || cap == 0) {
        return;
    }
    if (bytes < 0) {
        bytes = 0;
    }
    int64_t divisor = 1;
    const char* unit = "B";
    if (bytes >= 1000000000LL) {
        divisor = 1000000000LL;
        unit = "GB";
    } else if (bytes >= 1000000LL) {
        divisor = 1000000LL;
        unit = "MB";
    } else if (bytes >= 1000LL) {
        divisor = 1000LL;
        unit = "KB";
    }
    int64_t whole = bytes / divisor;
    int64_t tenth = divisor > 1 ? (bytes % divisor) * 10 / divisor : 0;
    char digits[24];
    int32_t n = 0;
    int64_t v = whole;
    do {
        digits[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v > 0 && n < (int32_t)sizeof(digits));

    size_t at = 0;
    while (n > 0 && at + 1 < cap) {
        out[at++] = digits[--n];
    }
    if (tenth > 0 && at + 2 < cap) {
        out[at++] = '.';
        out[at++] = (char)('0' + tenth);
    }
    if (at + 1 < cap) {
        out[at++] = ' ';
    }
    const char* u = unit;
    while (*u != '\0' && at + 1 < cap) {
        out[at++] = *u++;
    }
    out[at] = '\0';
}

bool files_looks_binary(const uint8_t* data, int32_t len) {
    if (data == NULL || len <= 0) {
        return false;
    }
    int32_t sample = len < 512 ? len : 512;
    int32_t control = 0;
    for (int32_t i = 0; i < sample; ++i) {
        uint8_t c = data[i];
        if (c == 0) {
            return true;
        }
        if (c < 9 || (c > 13 && c < 32)) {
            ++control;
        }
    }
    return control * 10 > sample * 3;
}

static bool HasParentSegment(const char* name) {
    for (const char* p = name; p[0] != '\0' && p[1] != '\0'; ++p) {
        if (p[0] == '.' && p[1] == '.') {
            return true;
        }
    }
    return false;
}

bool files_path_join(char* out, size_t cap, const char* dir, const char* name) {
    if (out == NULL || cap == 0 || name == NULL || name[0] == '\0') {
        return false;
    }
    if (name[0] == '/' || HasParentSegment(name)) {
        return false;
    }
    size_t at = 0;
    out[0] = '\0';
    if (dir != NULL && dir[0] != '\0') {
        while (dir[at] != '\0' && at + 1 < cap) {
            out[at] = dir[at];
            ++at;
        }
        if (at + 1 < cap) {
            out[at++] = '/';
        }
    }
    size_t i = 0;
    while (name[i] != '\0' && at + 1 < cap) {
        out[at++] = name[i++];
    }
    out[at] = '\0';
    return true;
}

void files_path_parent(char* path) {
    if (path == NULL) {
        return;
    }
    int32_t len = StrLen(path);
    while (len > 0 && path[len - 1] != '/') {
        --len;
    }
    if (len > 0) {
        path[len - 1] = '\0';
    } else {
        path[0] = '\0';
    }
}

static int32_t CompareNames(const char* a, const char* b) {
    int32_t i = 0;
    while (a[i] != '\0' && a[i] == b[i]) {
        ++i;
    }
    return (uint8_t)a[i] - (uint8_t)b[i];
}

static bool Before(const file_entry_t* a, const file_entry_t* b) {
    if (a->dir != b->dir) {
        return a->dir;
    }
    return CompareNames(a->name, b->name) < 0;
}

void files_sort_entries(file_entry_t* entries, int32_t count) {
    if (entries == NULL) {
        return;
    }
    for (int32_t i = 1; i < count; ++i) {
        file_entry_t key = entries[i];
        int32_t j = i - 1;
        while (j >= 0 && Before(&key, &entries[j])) {
            entries[j + 1] = entries[j];
            --j;
        }
        entries[j + 1] = key;
    }
}

/* ------------------------------------------------------------- UTF-8 */

bool files_valid_utf8(const char* text) {
    if (text == NULL) {
        return false;
    }
    const unsigned char* p = (const unsigned char*)text;
    while (*p != 0) {
        unsigned char c = *p;
        if (c < 0x80) {
            ++p;
            continue;
        }
        int extra;
        unsigned char lo = 0x80;
        unsigned char hi = 0xbf;
        if (c >= 0xc2 && c <= 0xdf) {
            extra = 1;
        } else if (c == 0xe0) {
            extra = 2;
            lo = 0xa0;
        } else if (c >= 0xe1 && c <= 0xec) {
            extra = 2;
        } else if (c == 0xed) {
            extra = 2;
            hi = 0x9f;
        } else if (c >= 0xee && c <= 0xef) {
            extra = 2;
        } else if (c == 0xf0) {
            extra = 3;
            lo = 0x90;
        } else if (c >= 0xf1 && c <= 0xf3) {
            extra = 3;
        } else if (c == 0xf4) {
            extra = 3;
            hi = 0x8f;
        } else {
            return false;
        }
        if (p[1] < lo || p[1] > hi) {
            return false;
        }
        for (int k = 2; k <= extra; ++k) {
            if (p[k] < 0x80 || p[k] > 0xbf) {
                return false;
            }
        }
        p += extra + 1;
    }
    return true;
}

/* ---------------------------------------------------------- containment */

static bool EndsWithCi(const char* name, const char* suffix) {
    size_t n = strlen(name);
    size_t s = strlen(suffix);
    if (s > n) {
        return false;
    }
    for (size_t i = 0; i < s; ++i) {
        char a = name[n - s + i];
        char b = suffix[i];
        if (a >= 'A' && a <= 'Z') {
            a = (char)(a - 'A' + 'a');
        }
        if (b >= 'A' && b <= 'Z') {
            b = (char)(b - 'A' + 'a');
        }
        if (a != b) {
            return false;
        }
    }
    return true;
}

static bool ContainsText(const char* haystack, const char* needle) {
    if (haystack == NULL) {
        return false;
    }
    int32_t n = StrLen(haystack);
    return FindText(haystack, haystack + n, needle) != NULL;
}

static bool ArtifactName(const char* name) {
    if (name == NULL) {
        return true;
    }
    if (ContainsText(name, ".mosrep.")) {
        return true;
    }
    return EndsWithCi(name, ".tmp") || EndsWithCi(name, ".part");
}

bool files_name_valid(const char* name, bool allow_hidden) {
    if (name == NULL) {
        return false;
    }
    size_t len = strlen(name);
    if (len == 0 || len >= (size_t)FILE_NAME_MAX) {
        return false;
    }
    if (!files_valid_utf8(name)) {
        return false;
    }
    /* FAT may normalize these aliases onto an existing destination. */
    if (name[len - 1] == '.' || name[len - 1] == ' ') {
        return false;
    }
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
        return false;
    }
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)name[i];
        if (c < 0x20 || c == 0x7f || c == '/' || c == '\\' || c == ':' || c == '*' ||
            c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
            return false;
        }
    }
    if (!allow_hidden) {
        if (name[0] == '.' || ArtifactName(name)) {
            return false;
        }
    }
    return true;
}

bool files_ui_name_ok(const char* name) {
    return files_name_valid(name, false);
}

static bool SegmentsValid(const char* path, bool allow_hidden) {
    if (path == NULL) {
        return false;
    }
    const char* p = path;
    for (;;) {
        const char* slash = strchr(p, '/');
        size_t len = slash != NULL ? (size_t)(slash - p) : strlen(p);
        if (len == 0 || len >= (size_t)FILE_NAME_MAX) {
            return false;
        }
        char seg[FILE_NAME_MAX];
        memcpy(seg, p, len);
        seg[len] = '\0';
        if (!files_name_valid(seg, allow_hidden)) {
            return false;
        }
        if (slash == NULL) {
            break;
        }
        p = slash + 1;
        if (*p == '\0') {
            return false; /* trailing slash */
        }
    }
    return true;
}

bool files_user_path_valid(const char* path, bool allow_hidden) {
    if (path == NULL) {
        return false;
    }
    size_t len = strlen(path);
    if (len <= 5 || len > (size_t)FILE_PATH_MAX) {
        return false;
    }
    if (strncmp(path, "user/", 5) != 0) {
        return false;
    }
    const char* rest = path + 5;
    if (rest[0] == '\0' || rest[0] == '/' || rest[strlen(rest) - 1] == '/') {
        return false;
    }
    return SegmentsValid(rest, allow_hidden);
}

bool files_shared_path_valid(const char* path, bool allow_hidden) {
    if (path == NULL) {
        return false;
    }
    size_t len = strlen(path);
    if (len == 0 || len > (size_t)FILE_PATH_MAX) {
        return false;
    }
    if (path[0] == '/' || path[len - 1] == '/') {
        return false;
    }
    return SegmentsValid(path, allow_hidden);
}

bool files_dir_rel_valid(const char* rel, bool allow_hidden) {
    if (rel == NULL) {
        return false;
    }
    size_t len = strlen(rel);
    if (len == 0) {
        return true;
    }
    if (len > (size_t)FILE_PATH_MAX || rel[0] == '/' || rel[len - 1] == '/') {
        return false;
    }
    return SegmentsValid(rel, allow_hidden);
}

static bool AppendPart(char* out, size_t cap, size_t* at, const char* text) {
    if (text == NULL) {
        return true;
    }
    size_t len = strlen(text);
    if (*at + len + 1 > cap) {
        return false;
    }
    memcpy(out + *at, text, len);
    *at += len;
    out[*at] = '\0';
    return true;
}

bool files_user_join(char* out, size_t cap, const char* dir_rel, const char* name) {
    if (out == NULL || cap == 0 || name == NULL) {
        return false;
    }
    if (dir_rel == NULL) {
        dir_rel = "";
    }
    if (dir_rel[0] != '\0' && !files_dir_rel_valid(dir_rel, false)) {
        return false;
    }
    if (!files_name_valid(name, false)) {
        return false;
    }
    size_t at = 0;
    out[0] = '\0';
    if (!AppendPart(out, cap, &at, "user/")) {
        return false;
    }
    if (dir_rel[0] != '\0') {
        if (!AppendPart(out, cap, &at, dir_rel) || !AppendPart(out, cap, &at, "/")) {
            return false;
        }
    }
    if (!AppendPart(out, cap, &at, name)) {
        return false;
    }
    if (strlen(out) > (size_t)FILE_PATH_MAX) {
        out[0] = '\0';
        return false;
    }
    return files_user_path_valid(out, false);
}

bool files_rel_join(char* out, size_t cap, const char* dir_rel, const char* name) {
    if (out == NULL || cap == 0 || name == NULL) {
        return false;
    }
    if (dir_rel == NULL) {
        dir_rel = "";
    }
    if (dir_rel[0] != '\0' && !files_dir_rel_valid(dir_rel, false)) {
        return false;
    }
    if (!files_name_valid(name, false)) {
        return false;
    }
    size_t at = 0;
    out[0] = '\0';
    if (dir_rel[0] != '\0') {
        if (!AppendPart(out, cap, &at, dir_rel) || !AppendPart(out, cap, &at, "/")) {
            return false;
        }
    }
    if (!AppendPart(out, cap, &at, name)) {
        return false;
    }
    if (strlen(out) > (size_t)FILE_PATH_MAX) {
        out[0] = '\0';
        return false;
    }
    return true;
}

bool files_normalize_user_dir(const char* text, char* out, size_t cap) {
    if (text == NULL || out == NULL || cap == 0) {
        return false;
    }
    const char* p = text;
    if (strcmp(p, "user") == 0 || strcmp(p, "user/") == 0) {
        p = "";
    } else if (strncmp(p, "user/", 5) == 0) {
        p += 5;
    }
    if (p[0] == '\0') {
        out[0] = '\0';
        return true;
    }
    if (!files_dir_rel_valid(p, false)) {
        return false;
    }
    size_t len = strlen(p);
    if (len > (size_t)FILE_PATH_MAX || len >= cap) {
        return false;
    }
    memcpy(out, p, len + 1);
    return true;
}

bool files_name_ci_equal(const char* a, const char* b) {
    if (a == NULL || b == NULL) {
        return false;
    }
    while (*a != '\0' && *b != '\0') {
        char ca = *a;
        char cb = *b;
        if (ca >= 'A' && ca <= 'Z') {
            ca = (char)(ca - 'A' + 'a');
        }
        if (cb >= 'A' && cb <= 'Z') {
            cb = (char)(cb - 'A' + 'a');
        }
        if (ca != cb) {
            return false;
        }
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

/* ------------------------------------------------------- catalogue/display */

static bool ExtIs(const char* base, const char* ext) {
    size_t n = strlen(base);
    size_t e = strlen(ext);
    if (e > n) {
        return false;
    }
    const char* tail = base + n - e;
    for (size_t i = 0; i < e; ++i) {
        char a = tail[i];
        char b = ext[i];
        if (a >= 'A' && a <= 'Z') {
            a = (char)(a - 'A' + 'a');
        }
        if (b >= 'A' && b <= 'Z') {
            b = (char)(b - 'A' + 'a');
        }
        if (a != b) {
            return false;
        }
    }
    return true;
}

static const char* BaseName(const char* path) {
    if (path == NULL) {
        return "";
    }
    const char* base = path;
    for (const char* p = path; *p != '\0'; ++p) {
        if (*p == '/') {
            base = p + 1;
        }
    }
    return base;
}

void files_type_stamp(const char* name, bool dir, char* out, size_t cap) {
    if (out == NULL || cap == 0) {
        return;
    }
    const char* stamp = "FILE";
    if (dir) {
        stamp = "DIR";
    } else {
        const char* base = BaseName(name);
        if (ExtIs(base, ".md") || ExtIs(base, ".markdown")) {
            stamp = "NOTE";
        } else if (ExtIs(base, ".txt")) {
            stamp = "TXT";
        } else if (ExtIs(base, ".epub")) {
            stamp = "BOOK";
        } else if (ExtIs(base, ".mp3")) {
            stamp = "AUDIO";
        } else if (ExtIs(base, ".wav")) {
            stamp = "VOICE";
        } else if (ExtIs(base, ".json")) {
            stamp = "JSON";
        } else if (ExtIs(base, ".vcf")) {
            stamp = "CARD";
        } else if (ExtIs(base, ".csv") || ExtIs(base, ".tsv")) {
            stamp = "DATA";
        } else if (ExtIs(base, ".pdf")) {
            stamp = "PDF";
        }
    }
    size_t i = 0;
    while (stamp[i] != '\0' && i + 1 < cap) {
        out[i] = stamp[i];
        ++i;
    }
    out[i] = '\0';
}

void files_ellipsize_utf8(const char* in, char* out, size_t cap, size_t max_bytes) {
    if (out == NULL || cap == 0) {
        return;
    }
    if (in == NULL) {
        out[0] = '\0';
        return;
    }
    if (max_bytes >= cap) {
        max_bytes = cap - 1;
    }
    size_t len = strlen(in);
    if (len <= max_bytes) {
        size_t copy = len < cap - 1 ? len : cap - 1;
        memcpy(out, in, copy);
        out[copy] = '\0';
        return;
    }
    size_t keep = max_bytes > (size_t)3 ? max_bytes - 3 : max_bytes;
    while (keep > 0 && (((unsigned char)in[keep]) & 0xc0) == 0x80) {
        --keep;
    }
    if (keep >= cap) {
        keep = cap - 1;
    }
    memcpy(out, in, keep);
    size_t at = keep;
    if (at + 3 < cap && max_bytes > (size_t)3) {
        out[at++] = '.';
        out[at++] = '.';
        out[at++] = '.';
    }
    out[at] = '\0';
}

void files_breadcrumb(char* out, size_t cap, const char* root, const char* rel) {
    if (out == NULL || cap == 0) {
        return;
    }
    if (root == NULL) {
        root = "";
    }
    if (rel == NULL) {
        rel = "";
    }
    size_t max_len = cap - 1;
    if (max_len > (size_t)64) {
        max_len = 64;
    }
    size_t root_len = strlen(root);
    size_t rel_len = strlen(rel);
    if (root_len + rel_len <= max_len && root_len + rel_len + 1 <= cap) {
        memcpy(out, root, root_len);
        memcpy(out + root_len, rel, rel_len);
        out[root_len + rel_len] = '\0';
        return;
    }
    size_t at = 0;
    out[0] = '\0';
    if (root_len + (size_t)5 >= max_len || root_len + (size_t)5 >= cap) {
        files_ellipsize_utf8(rel, out, cap, max_len);
        return;
    }
    memcpy(out, root, root_len);
    at = root_len;
    out[at++] = '.';
    out[at++] = '.';
    out[at++] = '.';
    out[at++] = '/';
    out[at] = '\0';
    size_t budget = max_len - at;
    const char* tail = rel;
    while (strlen(tail) > budget) {
        const char* slash = strchr(tail, '/');
        if (slash == NULL) {
            break;
        }
        tail = slash + 1;
    }
    size_t tail_len = strlen(tail);
    if (tail_len <= budget && at + tail_len + 1 <= cap) {
        memcpy(out + at, tail, tail_len);
        out[at + tail_len] = '\0';
    } else {
        char small[80];
        files_ellipsize_utf8(tail, small, sizeof(small), budget);
        size_t small_len = strlen(small);
        if (at + small_len + 1 <= cap) {
            memcpy(out + at, small, small_len);
            out[at + small_len] = '\0';
        } else {
            out[at] = '\0';
        }
    }
}

int files_page_hit(int32_t x, int32_t y, int32_t w, int32_t h) {
    if (w <= 0 || h <= 0 || x < 0 || y < 0 || x >= w || y >= h) {
        return 0;
    }
    return x < w / 2 ? -1 : 1;
}

file_open_route_t files_open_route(const char* public_path) {
    const char* base = BaseName(public_path);
    if (ExtIs(base, ".md") || ExtIs(base, ".markdown")) {
        return FILE_OPEN_NOTE;
    }
    if (ExtIs(base, ".mp3") || ExtIs(base, ".wav")) {
        return FILE_OPEN_AUDIO;
    }
    if (ExtIs(base, ".epub")) {
        return FILE_OPEN_BOOK;
    }
    if (ExtIs(base, ".txt") && public_path != NULL &&
        ContainsText(public_path, "/books/")) {
        return FILE_OPEN_BOOK;
    }
    return FILE_OPEN_TEXT;
}
