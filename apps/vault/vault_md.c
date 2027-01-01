#include "vault_md.h"

#include <stddef.h>

#include "vault_util.h"

/* --------------------------------------------------------------- line scan */

static bool IsFenceLine(const char* line, int32_t len, char ch, int32_t min,
                        int32_t* run_out) {
    int32_t i = 0;
    int32_t n = 0;
    while (i < len && i < 4 && line[i] == ' ') {
        ++i;
    }
    if (i > 3) {
        return false;
    }
    while (i + n < len && line[i + n] == ch) {
        ++n;
    }
    if (n >= min) {
        if (run_out != NULL) {
            *run_out = n;
        }
        return true;
    }
    return false;
}

/* Returns the offset of the next line and its length (without CR/LF). */
static int32_t NextLine(const char* text, int32_t len, int32_t pos, int32_t* line_len) {
    int32_t start = pos;
    while (pos < len && text[pos] != '\n') {
        ++pos;
    }
    int32_t end = pos;
    if (end > start && text[end - 1] == '\r') {
        --end;
    }
    *line_len = end - start;
    return pos < len ? pos + 1 : len;
}

static bool LineIs(const char* text, int32_t start, int32_t len, const char* want) {
    int32_t m = v_len(want);
    int32_t lead = 0;
    while (lead < len && lead < 3 && text[start + lead] == ' ') {
        ++lead;
    }
    if (len - lead < m) {
        return false;
    }
    for (int32_t i = 0; i < m; ++i) {
        if (text[start + lead + i] != want[i]) {
            return false;
        }
    }
    /* Trailing spaces are allowed on a delimiter line. */
    for (int32_t i = lead + m; i < len; ++i) {
        if (text[start + i] != ' ' && text[start + i] != '\t') {
            return false;
        }
    }
    return true;
}

/* --------------------------------------------------------------- tags */

bool v_md_tag(const char* raw, char* out, int32_t cap) {
    int32_t w = 0;
    if (out == NULL || cap <= 0) {
        return false;
    }
    out[0] = '\0';
    if (raw == NULL) {
        return false;
    }
    while (v_is_space(*raw) || *raw == '#' || *raw == '[' || *raw == '"' || *raw == '\'') {
        ++raw;
    }
    while (*raw != '\0' && w < cap - 1) {
        char c = *raw;
        if (c == '#' || v_is_space(c) || c == ',' || c == ']' || c == '[' || c == '"' ||
            c == '\'' || c == '(' || c == ')' || c == ';' || c == ':' || c == '.' ||
            c == '`' || c == '*' || c == '|') {
            break;
        }
        out[w++] = v_lower(c);
        ++raw;
    }
    while (w > 0 && out[w - 1] == '-') {
        --w;
    }
    out[w] = '\0';
    return w > 0;
}

static void AddTag(v_md_tags_t* tags, const char* raw) {
    char tag[V_TAG_MAX];
    if (tags == NULL || tags->count >= V_MD_MAX_TAGS) {
        return;
    }
    if (!v_md_tag(raw, tag, (int32_t)sizeof(tag))) {
        return;
    }
    for (int32_t i = 0; i < tags->count; ++i) {
        if (v_eq(tags->items[i], tag)) {
            return;
        }
    }
    v_copy(tags->items[tags->count], V_TAG_MAX, tag);
    ++tags->count;
}

/* YAML `tags:` value, either [a, b], "a, b" or a bare list. The caller
 * passes only the text after the colon. */
static void YAMLTagValue(v_md_tags_t* tags, const char* value, int32_t len) {
    int32_t i = 0;
    if (len <= 0) {
        return;
    }
    while (i < len && v_is_space(value[i])) {
        ++i;
    }
    if (i < len && value[i] == '[') {
        ++i;
    }
    int32_t start = i;
    for (; i <= len; ++i) {
        if (i == len || value[i] == ',' || value[i] == ']') {
            char item[V_TAG_MAX * 2];
            int32_t n = i - start;
            if (n > (int32_t)sizeof(item) - 1) {
                n = (int32_t)sizeof(item) - 1;
            }
            for (int32_t k = 0; k < n; ++k) {
                item[k] = value[start + k];
            }
            item[n] = '\0';
            AddTag(tags, item);
            start = i + 1;
        }
    }
}

/* --------------------------------------------------------------- links */

static void AddLink(v_md_links_t* links, const char* target_raw, int32_t len, uint8_t kind) {
    int32_t a = 0;
    int32_t b = len;
    char out[V_LINK_MAX];
    if (links == NULL || links->count >= V_MD_MAX_LINKS) {
        return;
    }
    while (a < b && v_is_space(target_raw[a])) {
        ++a;
    }
    while (b > a && v_is_space(target_raw[b - 1])) {
        --b;
    }
    bool bracketed = false;
    if (a < b && (target_raw[a] == '<') && target_raw[b - 1] == '>') {
        ++a;
        --b;
        bracketed = true;
    }
    if (a >= b) {
        return;
    }
    /* Markdown link targets may carry a "title" after the path; wiki targets
     * may contain spaces ("[[Notes/Second note]]") and must keep them. */
    int32_t cut = b;
    if (kind == V_MD_LINK_FILE && !bracketed) {
        for (int32_t i = a; i < b; ++i) {
            if (target_raw[i] == ' ' || target_raw[i] == '\t') {
                cut = i;
                break;
            }
        }
    }
    if (kind == V_MD_LINK_FILE) {
        /* A heading/block anchor is not part of the file path. */
        for (int32_t i = a; i < cut; ++i) {
            if (target_raw[i] == '#') {
                cut = i;
                break;
            }
        }
    }
    int32_t n = 0;
    for (int32_t i = a; i < cut && n < (int32_t)sizeof(out) - 1; ++i) {
        char c = target_raw[i];
        if (c == '%' && i + 2 < cut && target_raw[i + 1] == '2' && target_raw[i + 2] == '0') {
            c = ' ';
            i += 2;
        }
        out[n++] = c;
    }
    while (n > 0 && (out[n - 1] == ')' || out[n - 1] == '.' || out[n - 1] == ',')) {
        --n;
    }
    out[n] = '\0';
    if (n == 0) {
        return;
    }
    for (int32_t i = 0; i < links->count; ++i) {
        if (v_eq(links->items[i], out)) {
            return;
        }
    }
    v_copy(links->items[links->count], V_LINK_MAX, out);
    links->kinds[links->count] = kind;
    ++links->count;
}

/* Returns the index just past a backtick code span starting at i (line start
 * relative), or i+1 when there is no matching run. */
static int32_t SkipCodeSpan(const char* line, int32_t len, int32_t i) {
    int32_t run = 0;
    int32_t k = i;
    while (k < len && line[k] == '`') {
        ++k;
        ++run;
    }
    for (int32_t j = k; j < len; ++j) {
        if (line[j] != '`') {
            continue;
        }
        int32_t close = 0;
        int32_t c = j;
        while (c < len && line[c] == '`') {
            ++c;
            ++close;
        }
        if (close == run) {
            return c;
        }
        j = c - 1;
    }
    return i + 1;
}

static void ScanLineTags(const char* line, int32_t len, v_md_tags_t* tags) {
    for (int32_t i = 0; i < len; ++i) {
        char c = line[i];
        if (c == '`') {
            i = SkipCodeSpan(line, len, i) - 1;
            continue;
        }
        if (c != '#') {
            continue;
        }
        bool boundary = (i == 0) || v_is_space(line[i - 1]) || line[i - 1] == '(' ||
                        line[i - 1] == '[' || line[i - 1] == '{' || line[i - 1] == ',';
        if (!boundary) {
            continue;
        }
        int32_t j = i + 1;
        if (j >= len) {
            continue;
        }
        unsigned char first = (unsigned char)line[j];
        bool tag_start = (first >= 'a' && first <= 'z') || (first >= 'A' && first <= 'Z') ||
                         (first >= '0' && first <= '9') || first >= 0x80 || first == '_';
        if (!tag_start) {
            continue;
        }
        char item[V_TAG_MAX * 2];
        int32_t n = 0;
        while (j < len && n < (int32_t)sizeof(item) - 1) {
            char t = line[j];
            if (v_is_space(t) || t == '#' || t == ',' || t == '.' || t == ';' || t == ':' ||
                t == '!' || t == '?' || t == ')' || t == ']' || t == '`' || t == '*' ||
                t == '|') {
                break;
            }
            item[n++] = t;
            ++j;
        }
        item[n] = '\0';
        AddTag(tags, item);
        i = j - 1;
    }
}

static bool IsRelativeMdTarget(const char* target, int32_t len) {
    if (len >= 2 && target[0] == '<' && target[len - 1] == '>') {
        ++target;
        len -= 2;
    }
    if (len <= 0) {
        return false;
    }
    for (int32_t i = 0; i + 2 < len; ++i) {
        if (target[i] == ':' && target[i + 1] == '/' && target[i + 2] == '/') {
            return false;   /* http://, https://, obsidian:// */
        }
    }
    int32_t end = len;
    for (int32_t i = 0; i < len; ++i) {
        if (target[i] == '#') {
            end = i;
            break;
        }
    }
    if (end <= 0) {
        return false;
    }
    if (end >= 3 && target[end - 3] == '.' && v_lower(target[end - 2]) == 'm' &&
        v_lower(target[end - 1]) == 'd') {
        return true;
    }
    return false;
}

static void ScanLineLinks(const char* line, int32_t len, v_md_links_t* links) {
    for (int32_t i = 0; i < len; ++i) {
        char c = line[i];
        if (c == '`') {
            i = SkipCodeSpan(line, len, i) - 1;
            continue;
        }
        if (c == '[') {
            if (i + 1 < len && line[i + 1] == '[') {
                int32_t close = -1;
                for (int32_t j = i + 2; j + 1 < len; ++j) {
                    if (line[j] == ']' && line[j + 1] == ']') {
                        close = j;
                        break;
                    }
                }
                if (close < 0) {
                    continue;
                }
                int32_t a = i + 2;
                int32_t b = close;
                /* target ends at '|' (alias), '#' (heading) or '^' (block). */
                for (int32_t k = a; k < b; ++k) {
                    if (line[k] == '|' || line[k] == '#' || line[k] == '^') {
                        b = k;
                        break;
                    }
                }
                AddLink(links, line + a, b - a, V_MD_LINK_WIKI);
                i = close + 1;
                continue;
            }
            /* [text](target.md) — only internal Markdown file links matter. */
            int32_t text_end = -1;
            for (int32_t j = i + 1; j < len; ++j) {
                if (line[j] == ']') {
                    text_end = j;
                    break;
                }
                if (line[j] == '[') {
                    break;
                }
            }
            if (text_end < 0 || text_end + 1 >= len || line[text_end + 1] != '(') {
                continue;
            }
            int32_t close = -1;
            int32_t depth = 0;
            for (int32_t j = text_end + 2; j < len; ++j) {
                if (line[j] == '(') {
                    ++depth;
                } else if (line[j] == ')') {
                    if (depth == 0) {
                        close = j;
                        break;
                    }
                    --depth;
                }
            }
            if (close < 0) {
                continue;
            }
            int32_t a = text_end + 2;
            int32_t b = close;
            if (i > 0 && line[i - 1] == '!') {
                i = close;
                continue;   /* images are not notes */
            }
            if (IsRelativeMdTarget(line + a, b - a)) {
                AddLink(links, line + a, b - a, V_MD_LINK_FILE);
            }
            i = close;
            continue;
        }
    }
}

/* ------------------------------------------------------------ frontmatter */

static int32_t FrontmatterEnd(const char* text, int32_t len) {
    int32_t pos = 0;
    int32_t line_len = 0;
    if (len >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB &&
        (unsigned char)text[2] == 0xBF) {
        pos = 3;
        while (pos < len && text[pos] != '\n') {
            ++pos;
        }
        if (pos < len) {
            ++pos;
        }
    }
    if (pos >= len) {
        return 0;
    }
    int32_t p = pos;
    int32_t start = p;
    p = NextLine(text, len, p, &line_len);
    if (!LineIs(text, start, line_len, "---") && !LineIs(text, start, line_len, "+++")) {
        return 0;
    }
    const char* close = text[start] == '+' ? "+++" : "---";
    while (p < len) {
        start = p;
        p = NextLine(text, len, p, &line_len);
        if (LineIs(text, start, line_len, close)) {
            return p;
        }
    }
    return 0;
}

static void FrontmatterTags(const char* text, int32_t start, int32_t end, v_md_tags_t* tags) {
    int32_t pos = start;
    bool in_list = false;
    while (pos < end) {
        int32_t line_len = 0;
        int32_t line_start = pos;
        pos = NextLine(text, end, pos, &line_len);
        const char* line = text + line_start;
        int32_t i = 0;
        while (i < line_len && (line[i] == ' ' || line[i] == '\t')) {
            ++i;
        }
        if (in_list) {
            if (i + 1 < line_len && line[i] == '-' && (line[i + 1] == ' ' || line[i + 1] == '\t')) {
                AddTag(tags, line + i + 2);
                continue;
            }
            if (i >= line_len) {
                continue;
            }
            in_list = false;
        }
        bool is_tags = false;
        if (line_len - i >= 5 && v_ci_has_prefix(line + i, "tags:") ) {
            i += 5;
            is_tags = true;
        } else if (line_len - i >= 4 && v_ci_has_prefix(line + i, "tag:")) {
            i += 4;
            is_tags = true;
        }
        if (!is_tags) {
            continue;
        }
        int32_t value_len = line_len - i;
        bool only_space = true;
        for (int32_t k = i; k < line_len; ++k) {
            if (!v_is_space(line[k]) && line[k] != '[' && line[k] != ']') {
                only_space = false;
                break;
            }
        }
        if (only_space) {
            in_list = true;
        } else {
            YAMLTagValue(tags, line + i, value_len);
        }
    }
}

int32_t v_md_body_start(const char* text, int32_t len) {
    int32_t pos = FrontmatterEnd(text, len);
    if (pos > 0) {
        return pos;
    }
    if (len >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB &&
        (unsigned char)text[2] == 0xBF) {
        return 3;
    }
    return 0;
}

/* ------------------------------------------------------------------ main */

void v_md_extract(const char* text, int32_t len, char* title, int32_t title_cap,
                  v_md_tags_t* tags, v_md_links_t* links) {
    int32_t pos = 0;
    bool in_fence = false;
    char fence_ch = '`';
    int32_t fence_run = 3;
    bool have_title = false;

    if (title != NULL && title_cap > 0) {
        title[0] = '\0';
    }
    if (tags != NULL) {
        tags->count = 0;
    }
    if (links != NULL) {
        links->count = 0;
    }
    if (text == NULL || len <= 0) {
        return;
    }
    if (len >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB &&
        (unsigned char)text[2] == 0xBF) {
        pos = 3;
    }

    /* Frontmatter: tags only; the body starts after it. */
    int32_t body = FrontmatterEnd(text, len);
    if (body > 0) {
        if (tags != NULL) {
            FrontmatterTags(text, pos, body, tags);
        }
        pos = body;
    }

    while (pos < len) {
        int32_t line_len = 0;
        int32_t line_start = pos;
        pos = NextLine(text, len, pos, &line_len);
        const char* line = text + line_start;
        if (line_len == 0) {
            continue;
        }
        if (in_fence) {
            int32_t run = 0;
            if (IsFenceLine(line, line_len, fence_ch, fence_run, &run)) {
                in_fence = false;
            }
            continue;
        }
        int32_t run = 0;
        if (IsFenceLine(line, line_len, '`', 3, &run) ||
            IsFenceLine(line, line_len, '~', 3, &run)) {
            in_fence = true;
            fence_ch = IsFenceLine(line, line_len, '`', 3, NULL) ? '`' : '~';
            fence_run = run;
            continue;
        }

        if (!have_title) {
            int32_t i = 0;
            while (i < line_len && i < 3 && line[i] == ' ') {
                ++i;
            }
            int32_t hashes = 0;
            while (i + hashes < line_len && line[i + hashes] == '#') {
                ++hashes;
            }
            if (hashes >= 1 && hashes <= 6 &&
                (i + hashes >= line_len || v_is_space(line[i + hashes]))) {
                int32_t a = i + hashes;
                while (a < line_len && v_is_space(line[a])) {
                    ++a;
                }
                int32_t b = line_len;
                while (b > a && v_is_space(line[b - 1])) {
                    --b;
                }
                /* Drop a closing # run. */
                while (b > a && line[b - 1] == '#') {
                    --b;
                    while (b > a && v_is_space(line[b - 1])) {
                        --b;
                    }
                }
                char raw[V_TITLE_MAX * 2];
                int32_t n = b - a;
                if (n > (int32_t)sizeof(raw) - 1) {
                    n = (int32_t)sizeof(raw) - 1;
                }
                for (int32_t k = 0; k < n; ++k) {
                    raw[k] = line[a + k];
                }
                raw[n] = '\0';
                if (title != NULL) {
                    v_clean_name(raw, title, title_cap);
                    if (title[0] != '\0') {
                        have_title = true;
                    }
                } else {
                    have_title = true;
                }
            }
        }

        if (tags != NULL) {
            ScanLineTags(line, line_len, tags);
        }
        if (links != NULL) {
            ScanLineLinks(line, line_len, links);
        }
    }
}
