#include "fc_store.h"

#include <stddef.h>

#include "fc_sched.h"
#include "fc_text.h"

#define FC_IMPORT_FILE_MAX 49152
#define FC_DIR_JSON_MAX 4096
#define FC_MAX_INBOX 32

static char s_text[FC_IMPORT_FILE_MAX];
static char s_dir_json[FC_DIR_JSON_MAX];
/* One scratch line for load/save/import/export. The app is single-threaded and
 * these paths never nest, so this keeps ~2 KB off the UI thread's stack. */
static char s_line[FC_LINE_MAX];

/* ------------------------------------------------------------------ json */

static const char* SkipWs(const char* p) {
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
        ++p;
    }
    return p;
}

static const char* StrChr(const char* s, char c) {
    while (*s != '\0' && *s != c) {
        ++s;
    }
    return *s == '\0' ? NULL : s;
}

static int32_t HexDigit(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static bool JsonReadString(const char** pp, char* out, int32_t cap) {
    const char* p = *pp;
    int32_t w = 0;
    if (*p != '"') {
        return false;
    }
    ++p;
    if (out != NULL && cap > 0) {
        out[0] = '\0';
    }
    while (*p != '\0' && *p != '"') {
        char c = *p++;
        if (c == '\\') {
            char e = *p;
            if (e == '\0') {
                return false;
            }
            ++p;
            switch (e) {
                case 'n':
                    c = '\n';
                    break;
                case 't':
                    c = '\t';
                    break;
                case 'r':
                    c = '\r';
                    break;
                case 'b':
                    c = '\b';
                    break;
                case 'f':
                    c = '\f';
                    break;
                case '/':
                    c = '/';
                    break;
                case '"':
                    c = '"';
                    break;
                case '\\':
                    c = '\\';
                    break;
                case 'u': {
                    int32_t cp = 0;
                    int32_t k;
                    for (k = 0; k < 4; ++k) {
                        int32_t h = HexDigit(*p);
                        if (h < 0) {
                            return false;
                        }
                        cp = cp * 16 + h;
                        ++p;
                    }
                    if (out != NULL && cap > 0) {
                        if (cp < 0x80) {
                            if (w < cap - 1) {
                                out[w++] = (char)cp;
                            }
                        } else if (cp < 0x800) {
                            if (w + 2 <= cap - 1) {
                                out[w++] = (char)(0xC0 | (cp >> 6));
                                out[w++] = (char)(0x80 | (cp & 0x3F));
                            }
                        } else {
                            if (w + 3 <= cap - 1) {
                                out[w++] = (char)(0xE0 | (cp >> 12));
                                out[w++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                                out[w++] = (char)(0x80 | (cp & 0x3F));
                            }
                        }
                    }
                    continue;
                }
                default:
                    c = e;
                    break;
            }
        }
        if (out != NULL && cap > 0 && w < cap - 1) {
            out[w++] = c;
        }
    }
    if (out != NULL && cap > 0) {
        out[w] = '\0';
    }
    if (*p != '"') {
        return false;
    }
    *pp = p + 1;
    return true;
}

static bool JsonReadInt(const char** pp, int32_t* out) {
    const char* p = *pp;
    bool neg = false;
    bool digits = false;
    int64_t value = 0;
    if (*p == '-') {
        neg = true;
        ++p;
    }
    while (*p >= '0' && *p <= '9') {
        digits = true;
        value = value * 10 + (*p - '0');
        if (value > 2000000000) {
            return false;
        }
        ++p;
    }
    if (!digits) {
        return false;
    }
    *pp = p;
    if (out != NULL) {
        *out = (int32_t)(neg ? -value : value);
    }
    return true;
}

static bool JsonReadBool(const char** pp, bool* out) {
    const char* p = *pp;
    if (p[0] == 't' && p[1] == 'r' && p[2] == 'u' && p[3] == 'e') {
        *out = true;
        *pp = p + 4;
        return true;
    }
    if (p[0] == 'f' && p[1] == 'a' && p[2] == 'l' && p[3] == 's' && p[4] == 'e') {
        *out = false;
        *pp = p + 5;
        return true;
    }
    return false;
}

static int32_t JsonAppendString(char* out, int32_t at, int32_t cap, const char* in) {
    at = fc_append_char(out, at, cap, '"');
    while (in != NULL && *in != '\0' && at < cap - 1) {
        unsigned char c = (unsigned char)*in++;
        if (c == '"' || c == '\\') {
            at = fc_append_char(out, at, cap, '\\');
            at = fc_append_char(out, at, cap, (char)c);
        } else if (c == '\n') {
            at = fc_append_char(out, at, cap, '\\');
            at = fc_append_char(out, at, cap, 'n');
        } else if (c == '\t') {
            at = fc_append_char(out, at, cap, '\\');
            at = fc_append_char(out, at, cap, 't');
        } else if (c == '\r') {
            /* not stored */
        } else if (c < 0x20) {
            (void)c;
        } else {
            at = fc_append_char(out, at, cap, (char)c);
        }
    }
    return fc_append_char(out, at, cap, '"');
}

/* ------------------------------------------------------------- card line */

bool fc_parse_card_line(const char* line, FcCard* out) {
    const char* p;
    bool has_front = false;
    bool has_due = false;
    if (line == NULL || out == NULL) {
        return false;
    }
    for (int32_t i = 0; i < (int32_t)sizeof(*out); ++i) {
        ((char*)out)[i] = 0;
    }
    out->ease = FC_EASE_DEFAULT;
    p = SkipWs(line);
    if (*p != '{') {
        return false;
    }
    ++p;
    for (;;) {
        char key[FC_KEY_MAX];
        p = SkipWs(p);
        if (*p == '}') {
            ++p;
            break;
        }
        if (*p != '"') {
            return false;
        }
        key[0] = '\0';
        if (!JsonReadString(&p, key, (int32_t)sizeof(key))) {
            return false;
        }
        p = SkipWs(p);
        if (*p != ':') {
            return false;
        }
        ++p;
        p = SkipWs(p);
        if (*p == '"') {
            if (fc_same(key, "f")) {
                if (!JsonReadString(&p, out->front, (int32_t)sizeof(out->front))) {
                    return false;
                }
                has_front = true;
            } else if (fc_same(key, "b")) {
                if (!JsonReadString(&p, out->back, (int32_t)sizeof(out->back))) {
                    return false;
                }
            } else if (fc_same(key, "d")) {
                if (!JsonReadString(&p, out->deck, (int32_t)sizeof(out->deck))) {
                    return false;
                }
            } else {
                char scratch[FC_BACK_MAX];
                if (!JsonReadString(&p, scratch, (int32_t)sizeof(scratch))) {
                    return false;
                }
            }
        } else if (*p == '-' || (*p >= '0' && *p <= '9')) {
            int32_t value = 0;
            if (!JsonReadInt(&p, &value)) {
                return false;
            }
            if (fc_same(key, "c")) {
                out->created_day = value;
            } else if (fc_same(key, "due")) {
                out->due_day = value;
                has_due = true;
            } else if (fc_same(key, "iv")) {
                out->interval_days = value;
            } else if (fc_same(key, "ef")) {
                out->ease = value;
            } else if (fc_same(key, "r")) {
                out->reps = value;
            } else if (fc_same(key, "l")) {
                out->lapses = value;
            }
        } else {
            /* An unknown scalar (true/false/object); we never write one. */
            while (*p != '\0' && *p != ',' && *p != '}') {
                ++p;
            }
        }
        p = SkipWs(p);
        if (*p == ',') {
            ++p;
            continue;
        }
        if (*p == '}') {
            ++p;
            break;
        }
        return false;
    }
    if (!has_front) {
        return false;
    }
    fc_trim(out->front);
    fc_trim(out->deck);
    if (out->front[0] == '\0') {
        return false;
    }
    if (out->deck[0] == '\0') {
        fc_copy(out->deck, (int32_t)sizeof(out->deck), "default");
    }
    if (out->ease < 100 || out->ease > 500) {
        out->ease = FC_EASE_DEFAULT;
    }
    if (out->interval_days < 0) {
        out->interval_days = 0;
    }
    if (out->interval_days > FC_INTERVAL_MAX) {
        out->interval_days = FC_INTERVAL_MAX;
    }
    if (out->reps < 0) {
        out->reps = 0;
    }
    if (out->lapses < 0) {
        out->lapses = 0;
    }
    if (out->created_day < 0) {
        out->created_day = 0;
    }
    if (!has_due) {
        out->due_day = out->created_day;
    }
    return true;
}

void fc_format_card_line(const FcCard* card, char* out, int32_t cap) {
    int32_t at = 0;
    if (out == NULL || cap <= 0 || card == NULL) {
        return;
    }
    out[0] = '\0';
    at = fc_append(out, at, cap, "{\"f\":");
    at = JsonAppendString(out, at, cap, card->front);
    at = fc_append(out, at, cap, ",\"b\":");
    at = JsonAppendString(out, at, cap, card->back);
    at = fc_append(out, at, cap, ",\"d\":");
    at = JsonAppendString(out, at, cap, card->deck);
    at = fc_append(out, at, cap, ",\"c\":");
    at = fc_append_int(out, at, cap, card->created_day);
    at = fc_append(out, at, cap, ",\"due\":");
    at = fc_append_int(out, at, cap, card->due_day);
    at = fc_append(out, at, cap, ",\"iv\":");
    at = fc_append_int(out, at, cap, card->interval_days);
    at = fc_append(out, at, cap, ",\"ef\":");
    at = fc_append_int(out, at, cap, card->ease);
    at = fc_append(out, at, cap, ",\"r\":");
    at = fc_append_int(out, at, cap, card->reps);
    at = fc_append(out, at, cap, ",\"l\":");
    at = fc_append_int(out, at, cap, card->lapses);
    (void)fc_append(out, at, cap, "}\n");
}

/* ------------------------------------------------------------------ io */

static void* Host(const struct mos_api* api) {
    return api != NULL ? api->host_context : NULL;
}

static bool HasDirCreate(const struct mos_api* api) {
    return api != NULL && MOS_HAS_FIELD(api, dir_create) && api->dir_create != NULL;
}

static int32_t ReadAll(const struct mos_api* api, const char* path, char* out, int32_t cap) {
    void* file;
    int32_t total = 0;
    if (api == NULL || path == NULL || out == NULL || cap <= 1) {
        return MOS_ERR_INVALID;
    }
    file = api->file_open(Host(api), path, MOS_FILE_READ);
    if (file == NULL) {
        return MOS_ERR_IO;
    }
    while (total < cap - 1) {
        int32_t n = api->file_read(Host(api), file, out + total, (uint32_t)(cap - 1 - total));
        if (n < 0) {
            api->file_close(Host(api), file);
            return MOS_ERR_IO;
        }
        if (n == 0) {
            break;
        }
        total += n;
    }
    out[total] = '\0';
    api->file_close(Host(api), file);
    return total;
}

static bool WriteAll(const struct mos_api* api, void* file, const char* data, int32_t len) {
    int32_t at = 0;
    while (at < len) {
        int32_t n = api->file_write(Host(api), file, data + at, (uint32_t)(len - at));
        if (n <= 0) {
            return false;
        }
        at += n;
    }
    return true;
}

static bool RenameOver(const struct mos_api* api, const char* from, const char* to) {
    /* Never unlink the live destination as a fallback: if the host cannot
     * replace it atomically, fail safely and keep the previous complete file. */
    return api->file_rename(Host(api), from, to) == MOS_OK;
}

void fc_ensure_dirs(const struct mos_api* api) {
    if (HasDirCreate(api)) {
        (void)api->dir_create(Host(api), "inbox");
        (void)api->dir_create(Host(api), "export");
    }
}

/* ------------------------------------------------------------------ load */

bool fc_load(const struct mos_api* api, FcCard* cards, int32_t cap, int32_t* count,
             FcLoadResult* result) {
    void* file;
    char chunk[256];
    int32_t line_len = 0;
    bool over = false;
    if (result != NULL) {
        result->corrupt_lines = 0;
        result->io_error = false;
        result->truncated = false;
        result->overflow = false;
    }
    if (count != NULL) {
        *count = 0;
    }
    if (api == NULL || cards == NULL || count == NULL) {
        return false;
    }
    file = api->file_open(Host(api), "cards.jsonl", MOS_FILE_READ);
    if (file == NULL) {
        return true; /* no deck yet */
    }
    for (;;) {
        int32_t n = api->file_read(Host(api), file, chunk, (uint32_t)sizeof(chunk));
        int32_t i;
        if (n < 0) {
            if (result != NULL) {
                result->io_error = true;
            }
            break;
        }
        if (n == 0) {
            break;
        }
        for (i = 0; i < n; ++i) {
            char c = chunk[i];
            if (c == '\n') {
                if (over) {
                    if (result != NULL) {
                        ++result->corrupt_lines;
                    }
                } else if (line_len > 0) {
                    s_line[line_len] = '\0';
                    if (*count < cap) {
                        if (fc_parse_card_line(s_line, &cards[*count])) {
                            ++(*count);
                        } else if (result != NULL) {
                            ++result->corrupt_lines;
                        }
                    } else if (result != NULL) {
                        ++result->corrupt_lines;
                        result->overflow = true;
                    }
                }
                line_len = 0;
                over = false;
            } else if (c != '\r') {
                if (line_len < (int32_t)sizeof(s_line) - 1) {
                    s_line[line_len++] = c;
                } else {
                    over = true;
                }
            }
        }
    }
    if (line_len > 0 || over) {
        if (over) {
            if (result != NULL) {
                ++result->corrupt_lines;
            }
        } else {
            s_line[line_len] = '\0';
            if (*count < cap) {
                if (fc_parse_card_line(s_line, &cards[*count])) {
                    ++(*count);
                } else if (result != NULL) {
                    ++result->corrupt_lines;
                }
            } else if (result != NULL) {
                ++result->corrupt_lines;
                result->overflow = true;
            }
        }
    }
    api->file_close(Host(api), file);
    if (result != NULL) {
        result->truncated = over;
    }
    return !(result != NULL && result->io_error);
}

/* ------------------------------------------------------------------ save */

bool fc_save(const struct mos_api* api, const FcCard* cards, int32_t count) {
    void* file;
    int32_t i;
    if (api == NULL || cards == NULL || count < 0) {
        return false;
    }
    file = api->file_open(Host(api), "cards.jsonl.tmp", MOS_FILE_WRITE | MOS_FILE_CREATE | MOS_FILE_TRUNCATE);
    if (file == NULL) {
        return false;
    }
    for (i = 0; i < count; ++i) {
        int32_t len;
        fc_format_card_line(&cards[i], s_line, (int32_t)sizeof(s_line));
        len = fc_len(s_line);
        if (!WriteAll(api, file, s_line, len)) {
            api->file_close(Host(api), file);
            (void)api->file_remove(Host(api), "cards.jsonl.tmp");
            return false;
        }
    }
    api->file_close(Host(api), file);
    if (!RenameOver(api, "cards.jsonl.tmp", "cards.jsonl")) {
        (void)api->file_remove(Host(api), "cards.jsonl.tmp");
        return false;
    }
    return true;
}

/* ---------------------------------------------------------------- import */

typedef struct {
    char name[96];
    bool dir;
} FcEntry;

static int32_t ParseEntryList(const char* json, FcEntry* entries, int32_t max) {
    const char* p = json;
    int32_t count = 0;
    while (p != NULL && *p != '\0' && count < max) {
        const char* open = StrChr(p, '{');
        char name[96];
        bool is_dir = false;
        if (open == NULL) {
            break;
        }
        p = open + 1;
        name[0] = '\0';
        for (;;) {
            char key[FC_KEY_MAX];
            p = SkipWs(p);
            if (*p == '\0') {
                return count;
            }
            if (*p == '}') {
                ++p;
                break;
            }
            if (*p != '"') {
                ++p;
                continue;
            }
            key[0] = '\0';
            if (!JsonReadString(&p, key, (int32_t)sizeof(key))) {
                return count;
            }
            p = SkipWs(p);
            if (*p != ':') {
                return count;
            }
            ++p;
            p = SkipWs(p);
            if (*p == '"') {
                char value[96];
                if (!JsonReadString(&p, value, (int32_t)sizeof(value))) {
                    return count;
                }
                if (fc_same(key, "name")) {
                    fc_copy(name, (int32_t)sizeof(name), value);
                } else if (fc_same(key, "type")) {
                    is_dir = fc_same(value, "dir");
                }
            } else if (fc_same(key, "dir")) {
                bool flag = false;
                if (!JsonReadBool(&p, &flag)) {
                    return count;
                }
                is_dir = is_dir || flag;
            } else {
                while (*p != '\0' && *p != ',' && *p != '}') {
                    ++p;
                }
            }
            p = SkipWs(p);
            if (*p == ',') {
                ++p;
                continue;
            }
            if (*p == '}') {
                ++p;
                break;
            }
        }
        if (name[0] != '\0' && !is_dir) {
            fc_copy(entries[count].name, (int32_t)sizeof(entries[count].name), name);
            entries[count].dir = false;
            ++count;
        }
    }
    return count;
}

static int32_t NameCompare(const char* a, const char* b) {
    while (*a != '\0' && *a == *b) {
        ++a;
        ++b;
    }
    return (int32_t)(unsigned char)*a - (int32_t)(unsigned char)*b;
}

static bool EndsWithTsv(const char* name) {
    int32_t n = fc_len(name);
    char a;
    char b;
    char c;
    if (n < 5) {
        return false;
    }
    a = name[n - 3];
    b = name[n - 2];
    c = name[n - 1];
    if (a >= 'A' && a <= 'Z') {
        a = (char)(a - 'A' + 'a');
    }
    if (b >= 'A' && b <= 'Z') {
        b = (char)(b - 'A' + 'a');
    }
    if (c >= 'A' && c <= 'Z') {
        c = (char)(c - 'A' + 'a');
    }
    return name[n - 4] == '.' && a == 't' && b == 's' && c == 'v';
}

static int32_t UnescapeField(const char* in, char* out, int32_t cap, bool* truncated) {
    int32_t w = 0;
    if (out == NULL || cap <= 0) {
        return 0;
    }
    while (*in != '\0') {
        char c = *in++;
        if (c == '\\') {
            char next = *in;
            if (next == 'n') {
                c = '\n';
                ++in;
            } else if (next == 't') {
                c = '\t';
                ++in;
            } else if (next == '\\') {
                c = '\\';
                ++in;
            }
        }
        if (w < cap - 1) {
            out[w++] = c;
        } else if (truncated != NULL) {
            *truncated = true;
        }
    }
    out[w] = '\0';
    return w;
}

static void ArchiveFile(const struct mos_api* api, const char* path) {
    char target[160];
    int32_t at = fc_append(target, 0, (int32_t)sizeof(target), path);
    at = fc_append(target, at, (int32_t)sizeof(target), ".imported");
    if (at < (int32_t)sizeof(target) - 1) {
        if (api->file_rename(Host(api), path, target) != MOS_OK) {
            /* Keep the file if it cannot be moved; duplicates are skipped next time. */
        }
    }
}

static void ImportLine(char* line, FcCard* cards, int32_t cap, int32_t* count, int32_t today,
                       FcImportResult* result, bool* truncated) {
    char* first_tab;
    char* second_tab;
    char front[FC_FRONT_MAX];
    char back[FC_BACK_MAX];
    char deck[FC_DECK_MAX];
    bool cut = false;
    int32_t i;
    fc_trim(line);
    if (line[0] == '\0' || line[0] == '#') {
        return;
    }
    first_tab = (char*)StrChr(line, '\t');
    if (first_tab == NULL) {
        ++result->bad_lines;
        return;
    }
    *first_tab = '\0';
    second_tab = (char*)StrChr(first_tab + 1, '\t');
    if (second_tab != NULL) {
        *second_tab = '\0';
    }
    (void)UnescapeField(line, front, (int32_t)sizeof(front), &cut);
    (void)UnescapeField(first_tab + 1, back, (int32_t)sizeof(back), &cut);
    if (second_tab != NULL) {
        (void)UnescapeField(second_tab + 1, deck, (int32_t)sizeof(deck), &cut);
    } else {
        deck[0] = '\0';
    }
    if (cut) {
        ++result->truncated;
        *truncated = true;
    }
    fc_trim(front);
    fc_trim(deck);
    if (front[0] == '\0') {
        ++result->bad_lines;
        return;
    }
    if (deck[0] == '\0') {
        fc_copy(deck, (int32_t)sizeof(deck), "default");
    }
    for (i = 0; i < *count; ++i) {
        if (fc_same(cards[i].front, front) && fc_same(cards[i].back, back)) {
            ++result->duplicates;
            return;
        }
    }
    if (*count >= cap) {
        result->full = true;
        return;
    }
    fc_copy(cards[*count].front, (int32_t)sizeof(cards[*count].front), front);
    fc_copy(cards[*count].back, (int32_t)sizeof(cards[*count].back), back);
    fc_copy(cards[*count].deck, (int32_t)sizeof(cards[*count].deck), deck);
    fc_new_card(&cards[*count], today);
    ++(*count);
    ++result->added;
}

static void ImportText(const char* text, FcCard* cards, int32_t cap, int32_t* count, int32_t today,
                       FcImportResult* result) {
    int32_t len = 0;
    bool over = false;
    int32_t i = 0;
    for (;;) {
        char c = text[i];
        if (c == '\n' || c == '\0') {
            if (over) {
                ++result->bad_lines;
            } else {
                s_line[len] = '\0';
                ImportLine(s_line, cards, cap, count, today, result, &over);
            }
            len = 0;
            over = false;
            if (c == '\0') {
                break;
            }
        } else if (c == '\r') {
            /* skip */
        } else if (len < (int32_t)sizeof(s_line) - 1) {
            s_line[len++] = c;
        } else {
            over = true;
        }
        ++i;
    }
}

bool fc_import(const struct mos_api* api, FcCard* cards, int32_t cap, int32_t* count, int32_t today,
               FcImportResult* result) {
    FcEntry entries[FC_MAX_INBOX];
    int32_t entry_count;
    int32_t i;
    if (result != NULL) {
        result->files = 0;
        result->added = 0;
        result->duplicates = 0;
        result->bad_lines = 0;
        result->truncated = 0;
        result->full = false;
    }
    if (api == NULL || cards == NULL || count == NULL) {
        return false;
    }
    entry_count = api->dir_list(Host(api), "inbox", s_dir_json, (uint32_t)sizeof(s_dir_json));
    if (entry_count < 0) {
        return false;
    }
    s_dir_json[sizeof(s_dir_json) - 1] = '\0';
    entry_count = ParseEntryList(s_dir_json, entries, FC_MAX_INBOX);
    /* Deterministic order: alphabetical file names. */
    for (i = 1; i < entry_count; ++i) {
        FcEntry keep = entries[i];
        int32_t j = i - 1;
        while (j >= 0 && NameCompare(entries[j].name, keep.name) > 0) {
            entries[j + 1] = entries[j];
            --j;
        }
        entries[j + 1] = keep;
    }
    for (i = 0; i < entry_count; ++i) {
        char path[128];
        int32_t got;
        if (!EndsWithTsv(entries[i].name)) {
            continue;
        }
        if (result->full) {
            break;
        }
        fc_append(path, 0, (int32_t)sizeof(path), "inbox/");
        fc_append(path, fc_len(path), (int32_t)sizeof(path), entries[i].name);
        got = ReadAll(api, path, s_text, (int32_t)sizeof(s_text));
        if (got < 0) {
            ++result->bad_lines;
            continue;
        }
        ++result->files;
        ImportText(s_text, cards, cap, count, today, result);
        if (!result->full) {
            ArchiveFile(api, path);
        }
    }
    return true;
}

/* ---------------------------------------------------------------- export */

int32_t fc_export(const struct mos_api* api, const FcCard* cards, int32_t count, char* name_out,
                  int32_t name_cap) {
    char date[16];
    char path[96];
    char tmp[96];
    void* file;
    int32_t minute;
    int32_t at = 0;
    int32_t i;
    if (name_out != NULL && name_cap > 0) {
        name_out[0] = '\0';
    }
    if (api == NULL || cards == NULL || count < 0) {
        return MOS_ERR_INVALID;
    }
    if (HasDirCreate(api)) {
        (void)api->dir_create(Host(api), "export");
    }
    fc_format_date(fc_day_of(api->time_epoch(Host(api))), date, (int32_t)sizeof(date));
    minute = fc_minute_of(api->time_epoch(Host(api)));
    at = fc_append(path, at, (int32_t)sizeof(path), "export/cards-");
    at = fc_append(path, at, (int32_t)sizeof(path), date);
    at = fc_append_char(path, at, (int32_t)sizeof(path), '-');
    at = fc_append2(path, at, (int32_t)sizeof(path), minute / 60);
    at = fc_append2(path, at, (int32_t)sizeof(path), minute % 60);
    (void)fc_append(path, at, (int32_t)sizeof(path), ".tsv");
    fc_copy(tmp, (int32_t)sizeof(tmp), "export/.cards.tmp");
    file = api->file_open(Host(api), tmp, MOS_FILE_WRITE | MOS_FILE_CREATE | MOS_FILE_TRUNCATE);
    if (file == NULL) {
        return MOS_ERR_IO;
    }
    for (i = 0; i < count; ++i) {
        int32_t len = 0;
        s_line[0] = '\0';
        len = fc_escape_user(cards[i].front, s_line, (int32_t)sizeof(s_line));
        len = fc_append_char(s_line, len, (int32_t)sizeof(s_line), '\t');
        len += fc_escape_user(cards[i].back, s_line + len, (int32_t)sizeof(s_line) - len);
        len = fc_append_char(s_line, len, (int32_t)sizeof(s_line), '\t');
        len += fc_escape_user(cards[i].deck, s_line + len, (int32_t)sizeof(s_line) - len);
        len = fc_append_char(s_line, len, (int32_t)sizeof(s_line), '\n');
        if (!WriteAll(api, file, s_line, len)) {
            api->file_close(Host(api), file);
            (void)api->file_remove(Host(api), tmp);
            return MOS_ERR_IO;
        }
    }
    api->file_close(Host(api), file);
    if (!RenameOver(api, tmp, path)) {
        (void)api->file_remove(Host(api), tmp);
        return MOS_ERR_IO;
    }
    if (name_out != NULL && name_cap > 0) {
        fc_copy(name_out, name_cap, path);
    }
    return count;
}
