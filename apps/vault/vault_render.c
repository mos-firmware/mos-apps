#include "vault_render.h"

#include <string.h>

#include "vault_util.h"

static int32_t g_wrap_off[V_MAX_LINES];
static char g_seg[640];

/* ------------------------------------------------------------- line helper */

static bool NextLine(const char* text, int32_t len, int32_t* pos, int32_t* start, int32_t* out_len) {
    int32_t p = *pos;
    int32_t s = p;
    if (p >= len) {
        return false;
    }
    while (p < len && text[p] != '\n') {
        ++p;
    }
    int32_t e = p;
    if (e > s && text[e - 1] == '\r') {
        --e;
    }
    *start = s;
    *out_len = e - s;
    *pos = p < len ? p + 1 : len;
    return true;
}

static bool BlankLine(const char* line, int32_t len) {
    for (int32_t i = 0; i < len; ++i) {
        if (!v_is_space(line[i])) {
            return false;
        }
    }
    return true;
}

static int32_t TrimRight(const char* s, int32_t len) {
    while (len > 0 && v_is_space(s[len - 1])) {
        --len;
    }
    return len;
}

static bool FenceLine(const char* line, int32_t len, char* ch_out, int32_t* run_out) {
    int32_t i = 0;
    int32_t n = 0;
    while (i < len && i < 4 && line[i] == ' ') {
        ++i;
    }
    if (i > 3) {
        return false;
    }
    char c = line[i];
    if (c != '`' && c != '~') {
        return false;
    }
    while (i + n < len && line[i + n] == c) {
        ++n;
    }
    if (n < 3) {
        return false;
    }
    if (ch_out != NULL) {
        *ch_out = c;
    }
    if (run_out != NULL) {
        *run_out = n;
    }
    return true;
}

static bool AtxHeading(const char* line, int32_t len, int32_t* level, int32_t* text_at, int32_t* text_len) {
    int32_t i = 0;
    int32_t hashes = 0;
    while (i < len && i < 3 && line[i] == ' ') {
        ++i;
    }
    while (i + hashes < len && line[i + hashes] == '#') {
        ++hashes;
    }
    if (hashes < 1 || hashes > 6) {
        return false;
    }
    int32_t a = i + hashes;
    if (a < len && line[a] != ' ' && line[a] != '\t') {
        return false;
    }
    while (a < len && v_is_space(line[a])) {
        ++a;
    }
    int32_t b = len;
    while (b > a && v_is_space(line[b - 1])) {
        --b;
    }
    while (b > a && line[b - 1] == '#') {
        --b;
        while (b > a && v_is_space(line[b - 1])) {
            --b;
        }
    }
    *level = hashes;
    *text_at = a;
    *text_len = b - a;
    return true;
}

static bool IsRuleLine(const char* line, int32_t len) {
    int32_t i = 0;
    char ch = 0;
    int32_t count = 0;
    while (i < len && i < 3 && line[i] == ' ') {
        ++i;
    }
    for (; i < len; ++i) {
        char c = line[i];
        if (c == ' ' || c == '\t') {
            continue;
        }
        if (c != '-' && c != '*' && c != '_') {
            return false;
        }
        if (ch == 0) {
            ch = c;
        } else if (c != ch) {
            return false;
        }
        ++count;
    }
    return count >= 3;
}

static int32_t SetextLevel(const char* line, int32_t len) {
    int32_t i = 0;
    char ch = 0;
    int32_t count = 0;
    while (i < len && v_is_space(line[i])) {
        ++i;
    }
    for (; i < len; ++i) {
        char c = line[i];
        if (c == ' ' || c == '\t') {
            continue;
        }
        if (c != '=' && c != '-') {
            return 0;
        }
        if (ch == 0) {
            ch = c;
        } else if (c != ch) {
            return 0;
        }
        ++count;
    }
    if (count < 1) {
        return 0;
    }
    return ch == '=' ? 1 : 2;
}

static bool QuoteStart(const char* line, int32_t len, int32_t* text_at) {
    int32_t i = 0;
    while (i < len && i < 3 && line[i] == ' ') {
        ++i;
    }
    if (i >= len || line[i] != '>') {
        return false;
    }
    ++i;
    if (i < len && line[i] == ' ') {
        ++i;
    }
    *text_at = i;
    return true;
}

static bool ListStart(const char* line, int32_t len, int32_t* depth, uint8_t* item, uint16_t* number,
                      int32_t* text_at) {
    int32_t i = 0;
    int32_t spaces = 0;
    while (i < len && (line[i] == ' ' || line[i] == '\t')) {
        spaces += line[i] == '\t' ? 4 : 1;
        ++i;
    }
    if (i >= len) {
        return false;
    }
    uint8_t kind = V_ITEM_NONE;
    uint16_t num = 0;
    if ((line[i] == '-' || line[i] == '*' || line[i] == '+') && i + 1 < len &&
        (line[i + 1] == ' ' || line[i + 1] == '\t')) {
        kind = V_ITEM_BULLET;
        ++i;
    } else if (line[i] >= '0' && line[i] <= '9') {
        int32_t digits = 0;
        uint32_t value = 0;
        while (i < len && line[i] >= '0' && line[i] <= '9' && digits < 4) {
            value = value * 10 + (uint32_t)(line[i] - '0');
            ++i;
            ++digits;
        }
        if (i < len && (line[i] == '.' || line[i] == ')') && i + 1 < len &&
            (line[i + 1] == ' ' || line[i + 1] == '\t')) {
            kind = V_ITEM_ORDERED;
            num = (uint16_t)(value > 999 ? 999 : value);
            ++i;
        } else {
            return false;
        }
    } else {
        return false;
    }
    while (i < len && (line[i] == ' ' || line[i] == '\t')) {
        ++i;
    }
    if (kind == V_ITEM_BULLET && i + 2 < len && line[i] == '[' && line[i + 2] == ']' &&
        (line[i + 1] == ' ' || line[i + 1] == 'x' || line[i + 1] == 'X')) {
        kind = line[i + 1] == ' ' ? V_ITEM_TODO : V_ITEM_DONE;
        i += 3;
        while (i < len && (line[i] == ' ' || line[i] == '\t')) {
            ++i;
        }
    }
    *depth = spaces / 2;
    if (*depth > 3) {
        *depth = 3;
    }
    *item = kind;
    *number = num;
    *text_at = i;
    return true;
}

/* --------------------------------------------------------------- document */

static void Emit(v_doc_t* doc, v_block_t* block, const char* s, int32_t len, uint8_t style,
                 uint16_t link) {
    if (len <= 0 || doc->truncated) {
        return;
    }
    if (doc->text_len + len >= V_DOC_TEXT_MAX) {
        doc->truncated = true;
        return;
    }
    int32_t last = block->first_run + block->run_count - 1;
    if (block->run_count > 0 && last < doc->run_count) {
        v_run_t* run = &doc->runs[last];
        if (run->style == style && run->link == link && run->start + run->len == doc->text_len) {
            run->len += len;
            for (int32_t i = 0; i < len; ++i) {
                doc->text[doc->text_len++] = s[i];
            }
            doc->text[doc->text_len] = '\0';
            return;
        }
    }
    if (doc->run_count >= V_MAX_RUNS) {
        /* Degrade to the previous style rather than losing the words. */
        if (doc->run_count > 0) {
            v_run_t* run = &doc->runs[doc->run_count - 1];
            run->len += len;
        }
        for (int32_t i = 0; i < len; ++i) {
            doc->text[doc->text_len++] = s[i];
        }
        doc->text[doc->text_len] = '\0';
        doc->truncated = true;
        return;
    }
    v_run_t* run = &doc->runs[doc->run_count++];
    run->start = doc->text_len;
    run->len = len;
    run->style = style;
    run->link = link;
    for (int32_t i = 0; i < len; ++i) {
        doc->text[doc->text_len++] = s[i];
    }
    doc->text[doc->text_len] = '\0';
}

static v_block_t* NewBlock(v_doc_t* doc, uint8_t kind) {
    v_block_t* block;
    if (doc->block_count >= V_MAX_BLOCKS) {
        doc->truncated = true;
        return NULL;
    }
    block = &doc->blocks[doc->block_count++];
    memset(block, 0, sizeof(*block));
    block->kind = kind;
    block->first_run = (uint16_t)doc->run_count;
    block->start = doc->text_len;
    if (doc->text_len < V_DOC_TEXT_MAX) {
        doc->text[doc->text_len] = '\0';
    }
    return block;
}

static void EndBlock(v_doc_t* doc, v_block_t* block) {
    if (block == NULL) {
        return;
    }
    if (doc->text_len >= V_DOC_TEXT_MAX - 1) {
        doc->truncated = true;
        block->len = doc->text_len - block->start;
        return;
    }
    block->len = doc->text_len - block->start;
    doc->text[doc->text_len++] = '\0';
    block->run_count = (uint16_t)(doc->run_count - block->first_run);
}

static void ReopenBlock(v_doc_t* doc, v_block_t* block) {
    if (block == NULL) {
        return;
    }
    if (doc->text_len > 0 && doc->text[doc->text_len - 1] == '\0') {
        --doc->text_len;
    }
    block->len = doc->text_len - block->start;
    block->run_count = (uint16_t)(doc->run_count - block->first_run);
}

static uint16_t AddDocLink(v_doc_t* doc, const char* target, uint8_t kind, bool external) {
    for (int32_t i = 0; i < doc->link_count; ++i) {
        if (doc->links[i].kind == kind && doc->links[i].external == (external ? 1u : 0u) &&
            v_eq(doc->links[i].target, target)) {
            return (uint16_t)(i + 1);
        }
    }
    if (doc->link_count >= V_DOC_LINKS) {
        return 0;
    }
    v_doc_link_t* link = &doc->links[doc->link_count];
    v_copy(link->target, V_LINK_MAX, target);
    link->kind = kind;
    link->external = external ? 1u : 0u;
    return (uint16_t)(++doc->link_count);
}

static bool IsExternalTarget(const char* target) {
    if (v_ci_has_prefix(target, "http://") || v_ci_has_prefix(target, "https://") ||
        v_ci_has_prefix(target, "mailto:") || v_ci_has_prefix(target, "www.")) {
        return true;
    }
    for (const char* p = target; *p != '\0'; ++p) {
        if (p[0] == ':' && p[1] == '/' && p[2] == '/') {
            return true;
        }
    }
    return false;
}

/* --------------------------------------------------------------- inline */

static int32_t FindBacktickClose(const char* s, int32_t from, int32_t len, int32_t run) {
    for (int32_t i = from; i < len; ++i) {
        if (s[i] != '`') {
            continue;
        }
        int32_t n = 0;
        while (i + n < len && s[i + n] == '`') {
            ++n;
        }
        if (n == run) {
            return i;
        }
        i += n - 1;
    }
    return -1;
}

static int32_t FindEmphasisClose(const char* s, int32_t from, int32_t len, char ch, int32_t mark) {
    for (int32_t i = from; i < len; ++i) {
        if (s[i] == '\\') {
            ++i;
            continue;
        }
        if (s[i] != ch) {
            continue;
        }
        int32_t n = 0;
        while (i + n < len && s[i + n] == ch) {
            ++n;
        }
        bool ok = mark == 2 ? n >= 2 : (n == 1);
        if (ok && ch == '_') {
            /* closing underscore must end a word */
            if (i + n < len) {
                unsigned char after = (unsigned char)s[i + n];
                if ((after >= 'a' && after <= 'z') || (after >= 'A' && after <= 'Z') ||
                    (after >= '0' && after <= '9')) {
                    ok = false;
                }
            }
        }
        if (ok) {
            /* content must not end with a space */
            if (i > from && !v_is_space(s[i - 1])) {
                return i;
            }
        }
        i += n - 1;
    }
    return -1;
}

static int32_t FindBracket(const char* s, int32_t from, int32_t len, char open, char close) {
    int32_t depth = 0;
    for (int32_t i = from; i < len; ++i) {
        if (s[i] == '\\') {
            ++i;
            continue;
        }
        if (s[i] == open) {
            ++depth;
        } else if (s[i] == close) {
            if (depth == 0) {
                return i;
            }
            --depth;
        }
    }
    return -1;
}

static void Inline(v_doc_t* doc, v_block_t* block, const char* s, int32_t len, uint8_t style,
                   v_resolve_fn resolve, void* context, int32_t depth);

static void EmitText(v_doc_t* doc, v_block_t* block, const char* s, int32_t len, uint8_t style,
                     uint16_t link) {
    Emit(doc, block, s, len, style, link);
}

/* [[target|alias]], [[target#heading]] or [[#heading]] (a self-link). */
static void WikiLink(v_doc_t* doc, v_block_t* block, const char* s, int32_t len, int32_t at,
                     uint8_t style, v_resolve_fn resolve, void* context) {
    int32_t close = -1;
    for (int32_t i = at + 2; i + 1 < len; ++i) {
        if (s[i] == ']' && s[i + 1] == ']') {
            close = i;
            break;
        }
    }
    if (close < 0) {
        EmitText(doc, block, s + at, 2, style, 0);
        return;
    }
    int32_t a = at + 2;
    int32_t b = close;
    int32_t target_end = b;
    int32_t alias_at = -1;
    for (int32_t i = a; i < b; ++i) {
        if (s[i] == '|' && alias_at < 0) {
            alias_at = i;
        }
        if ((s[i] == '|' || s[i] == '#' || s[i] == '^') && i < target_end) {
            target_end = i;
        }
    }
    int32_t target_len = TrimRight(s + a, target_end - a);
    char target[V_LINK_MAX];
    int32_t n = target_len < (int32_t)sizeof(target) - 1 ? target_len : (int32_t)sizeof(target) - 1;
    for (int32_t i = 0; i < n; ++i) {
        target[i] = s[a + i];
    }
    target[n] = '\0';
    if (n == 0) {
        /* [[#heading]] — a jump inside this note; not a note link. */
        EmitText(doc, block, s + at, close + 2 - at, style, 0);
        return;
    }
    int32_t display_at = alias_at >= 0 ? alias_at + 1 : a;
    int32_t display_len = close - display_at;
    while (display_len > 0 && v_is_space(s[display_at])) {
        ++display_at;
        --display_len;
    }
    display_len = TrimRight(s + display_at, display_len);
    if (display_len <= 0) {
        display_at = a;
        display_len = target_len;
    }
    bool resolved = resolve != NULL && resolve(context, target, V_LINK_WIKI) >= 0;
    if (resolved) {
        uint16_t link = AddDocLink(doc, target, V_LINK_WIKI, false);
        EmitText(doc, block, s + display_at, display_len, (uint8_t)(style | V_FMT_LINK), link);
    } else {
        /* Unresolved: plain text in brackets is the marker. */
        EmitText(doc, block, "[", 1, style, 0);
        EmitText(doc, block, s + display_at, display_len, style, 0);
        EmitText(doc, block, "]", 1, style, 0);
    }
}

static void MarkdownLink(v_doc_t* doc, v_block_t* block, const char* s, int32_t len, int32_t at,
                         uint8_t style, v_resolve_fn resolve, void* context, bool image) {
    int32_t text_at = at + (image ? 2 : 1);
    int32_t text_end = FindBracket(s, text_at, len, '[', ']');
    if (text_end < 0 || text_end + 1 >= len || s[text_end + 1] != '(') {
        EmitText(doc, block, s + at, 1, style, 0);
        return;
    }
    int32_t close = FindBracket(s, text_end + 2, len, '(', ')');
    if (close < 0) {
        EmitText(doc, block, s + at, 1, style, 0);
        return;
    }
    int32_t target_at = text_end + 2;
    int32_t target_len = TrimRight(s + target_at, close - target_at);
    while (target_len > 0 && v_is_space(s[target_at])) {
        ++target_at;
        --target_len;
    }
    bool bracketed = false;
    if (target_len >= 2 && s[target_at] == '<' && s[target_at + target_len - 1] == '>') {
        ++target_at;
        target_len -= 2;
        bracketed = true;
    }
    if (!bracketed) {
        /* Drop a "title" after the path. */
        for (int32_t i = 0; i < target_len; ++i) {
            if (v_is_space(s[target_at + i])) {
                target_len = i;
                break;
            }
        }
    }
    char target[V_LINK_MAX];
    int32_t tn = 0;
    for (int32_t i = 0; i < target_len && tn < (int32_t)sizeof(target) - 1; ++i) {
        char c = s[target_at + i];
        if (c == '%' && i + 2 < target_len && s[target_at + i + 1] == '2' &&
            s[target_at + i + 2] == '0') {
            c = ' ';
            i += 2;
        }
        target[tn++] = c;
    }
    target[tn] = '\0';

    int32_t display_len = text_end - text_at;
    if (image) {
        EmitText(doc, block, "[image] ", 8, style, 0);
        EmitText(doc, block, s + text_at, display_len, style, 0);
        return;
    }
    if (display_len <= 0) {
        EmitText(doc, block, s + target_at, target_len, style, 0);
        return;
    }
    bool external = IsExternalTarget(target);
    char resolve_target[V_LINK_MAX];
    v_copy(resolve_target, (int32_t)sizeof(resolve_target), target);
    for (int32_t i = 0; resolve_target[i] != '\0'; ++i) {
        if (resolve_target[i] == '#') {
            resolve_target[i] = '\0';
            break;
        }
    }
    bool internal_md = v_ci_has_suffix(resolve_target, ".md");
    if (external) {
        uint16_t link = AddDocLink(doc, target, V_LINK_WIKI, true);
        EmitText(doc, block, s + text_at, display_len, (uint8_t)(style | V_FMT_LINK), link);
        return;
    }
    if (internal_md) {
        bool resolved = resolve != NULL && resolve(context, resolve_target, V_LINK_MD) >= 0;
        if (resolved) {
            uint16_t link = AddDocLink(doc, resolve_target, V_LINK_MD, false);
            EmitText(doc, block, s + text_at, display_len, (uint8_t)(style | V_FMT_LINK), link);
            return;
        }
        EmitText(doc, block, s + text_at, display_len, style, 0);
        EmitText(doc, block, " [missing]", 10, style, 0);
        return;
    }
    EmitText(doc, block, s + text_at, display_len, style, 0);
}

static void Inline(v_doc_t* doc, v_block_t* block, const char* s, int32_t len, uint8_t style,
                   v_resolve_fn resolve, void* context, int32_t depth) {
    int32_t i = 0;
    while (i < len && !doc->truncated) {
        char c = s[i];
        if (c == '\\' && i + 1 < len) {
            EmitText(doc, block, s + i + 1, 1, style, 0);
            i += 2;
            continue;
        }
        if (c == '`') {
            int32_t run = 1;
            while (i + run < len && s[i + run] == '`') {
                ++run;
            }
            int32_t close = FindBacktickClose(s, i + run, len, run);
            if (close > i + run) {
                int32_t a = i + run;
                int32_t b = close;
                if (b - a >= 2 && s[a] == ' ' && s[b - 1] == ' ') {
                    ++a;
                    --b;
                }
                EmitText(doc, block, s + a, b - a, (uint8_t)(style | V_FMT_CODE), 0);
                i = close + run;
                continue;
            }
            EmitText(doc, block, s + i, run, style, 0);
            i += run;
            continue;
        }
        if (c == '[' && i + 1 < len && s[i + 1] == '[') {
            WikiLink(doc, block, s, len, i, style, resolve, context);
            int32_t close = i + 2;
            while (close + 1 < len && !(s[close] == ']' && s[close + 1] == ']')) {
                ++close;
            }
            i = close + 1 < len ? close + 2 : len;
            continue;
        }
        if (c == '!' && i + 1 < len && s[i + 1] == '[') {
            MarkdownLink(doc, block, s, len, i, style, resolve, context, true);
            int32_t close = FindBracket(s, i + 2, len, '[', ']');
            if (close >= 0 && close + 1 < len && s[close + 1] == '(') {
                int32_t p = FindBracket(s, close + 2, len, '(', ')');
                i = p >= 0 ? p + 1 : close + 1;
            } else {
                i += 1;
            }
            continue;
        }
        if (c == '[') {
            MarkdownLink(doc, block, s, len, i, style, resolve, context, false);
            int32_t close = FindBracket(s, i + 1, len, '[', ']');
            if (close >= 0 && close + 1 < len && s[close + 1] == '(') {
                int32_t p = FindBracket(s, close + 2, len, '(', ')');
                i = p >= 0 ? p + 1 : close + 1;
            } else {
                i += 1;
            }
            continue;
        }
        if (c == '*' || c == '_') {
            int32_t mark = (i + 1 < len && s[i + 1] == c) ? 2 : 1;
            bool boundary = true;
            if (c == '_' && i > 0) {
                unsigned char prev = (unsigned char)s[i - 1];
                if ((prev >= 'a' && prev <= 'z') || (prev >= 'A' && prev <= 'Z') ||
                    (prev >= '0' && prev <= '9')) {
                    boundary = false;
                }
            }
            if (boundary && depth < 3) {
                int32_t close = FindEmphasisClose(s, i + mark, len, c, mark);
                if (close >= 0) {
                    Inline(doc, block, s + i + mark, close - (i + mark),
                           (uint8_t)(style | (mark == 2 ? V_FMT_BOLD : V_FMT_ITALIC)), resolve, context,
                           depth + 1);
                    i = close + mark;
                    continue;
                }
            }
            EmitText(doc, block, s + i, 1, style, 0);
            ++i;
            continue;
        }
        int32_t start = i;
        while (i < len) {
            char t = s[i];
            if (t == '\\' || t == '`' || t == '*' || t == '_' || t == '[' || t == '!') {
                break;
            }
            ++i;
        }
        EmitText(doc, block, s + start, i - start, style, 0);
    }
}

/* ------------------------------------------------------------- blocks */

static uint8_t KindForHeading(int32_t level) {
    switch (level) {
        case 1: return V_BLK_H1;
        case 2: return V_BLK_H2;
        case 3: return V_BLK_H3;
        default: return V_BLK_H4;
    }
}

static int32_t CodeBlock(v_doc_t* doc, const char* text, int32_t len, int32_t pos, char fence_ch,
                         int32_t fence_run) {
    v_block_t* block = NewBlock(doc, V_BLK_CODE);
    int32_t p = pos;
    bool first = true;
    while (p < len) {
        int32_t start = 0;
        int32_t line_len = 0;
        int32_t before = p;
        if (!NextLine(text, len, &p, &start, &line_len)) {
            break;
        }
        int32_t close_run = 0;
        char close_ch = 0;
        if (FenceLine(text + start, line_len, &close_ch, &close_run) && close_ch == fence_ch &&
            close_run >= fence_run) {
            break;
        }
        if (block != NULL) {
            if (!first) {
                Emit(doc, block, "\n", 1, V_FMT_CODE, 0);
            }
            Emit(doc, block, text + start, line_len, V_FMT_CODE, 0);
        }
        first = false;
        (void)before;
    }
    EndBlock(doc, block);
    return p;
}

void v_doc_parse(v_doc_t* doc, const char* text, int32_t len, v_resolve_fn resolve, void* context) {
    int32_t pos = 0;
    v_block_t* quote = NULL;
    v_block_t* para = NULL;
    v_block_t* list = NULL;

    if (doc == NULL) {
        return;
    }
    memset(doc, 0, sizeof(*doc));
    if (text == NULL || len <= 0) {
        return;
    }
    pos = v_md_body_start(text, len);

    while (pos < len && !doc->truncated) {
        int32_t start = 0;
        int32_t line_len = 0;
        if (!NextLine(text, len, &pos, &start, &line_len)) {
            break;
        }
        const char* line = text + start;
        if (BlankLine(line, line_len)) {
            quote = NULL;
            para = NULL;
            list = NULL;
            continue;
        }

        char fence_ch = 0;
        int32_t fence_run = 0;
        if (FenceLine(line, line_len, &fence_ch, &fence_run)) {
            pos = CodeBlock(doc, text, len, pos, fence_ch, fence_run);
            quote = NULL;
            para = NULL;
            list = NULL;
            continue;
        }

        int32_t level = 0;
        int32_t text_at = 0;
        int32_t text_len = 0;
        if (AtxHeading(line, line_len, &level, &text_at, &text_len)) {
            v_block_t* block = NewBlock(doc, KindForHeading(level));
            if (block != NULL) {
                Inline(doc, block, line + text_at, text_len, 0, resolve, context, 0);
                EndBlock(doc, block);
            }
            quote = NULL;
            para = NULL;
            list = NULL;
            continue;
        }

        if (IsRuleLine(line, line_len)) {
            v_block_t* block = NewBlock(doc, V_BLK_HR);
            EndBlock(doc, block);
            quote = NULL;
            para = NULL;
            list = NULL;
            continue;
        }

        int32_t quote_at = 0;
        if (QuoteStart(line, line_len, &quote_at)) {
            if (quote == NULL) {
                quote = NewBlock(doc, V_BLK_QUOTE);
            } else {
                ReopenBlock(doc, quote);
                Emit(doc, quote, "\n", 1, 0, 0);
            }
            if (quote != NULL) {
                Inline(doc, quote, line + quote_at, line_len - quote_at, 0, resolve, context, 0);
                EndBlock(doc, quote);
            }
            para = NULL;
            list = NULL;
            continue;
        }
        quote = NULL;

        int32_t depth = 0;
        uint8_t item = V_ITEM_NONE;
        uint16_t number = 0;
        int32_t list_at = 0;
        if (ListStart(line, line_len, &depth, &item, &number, &list_at)) {
            v_block_t* block = NewBlock(doc, V_BLK_LIST);
            if (block != NULL) {
                block->item = item;
                block->depth = (uint8_t)depth;
                block->number = number;
                Inline(doc, block, line + list_at, line_len - list_at, 0, resolve, context, 0);
                EndBlock(doc, block);
            }
            list = block;
            para = NULL;
            continue;
        }

        /* Continuation of the previous list item (indented). */
        int32_t lead = 0;
        while (lead < line_len && (line[lead] == ' ' || line[lead] == '\t')) {
            ++lead;
        }
        if (list != NULL && lead >= 2) {
            ReopenBlock(doc, list);
            Emit(doc, list, "\n", 1, 0, 0);
            Inline(doc, list, line + lead, line_len - lead, 0, resolve, context, 0);
            EndBlock(doc, list);
            para = NULL;
            continue;
        }
        list = NULL;

        /* Setext heading: a text line followed by === or ---. */
        int32_t peek = pos;
        int32_t peek_start = 0;
        int32_t peek_len = 0;
        if (peek < len && NextLine(text, len, &peek, &peek_start, &peek_len)) {
            int32_t setext = SetextLevel(text + peek_start, peek_len);
            if (setext > 0) {
                v_block_t* block = NewBlock(doc, KindForHeading(setext));
                if (block != NULL) {
                    Inline(doc, block, line, TrimRight(line, line_len), 0, resolve, context, 0);
                    EndBlock(doc, block);
                }
                pos = peek;
                para = NULL;
                continue;
            }
        }

        if (para == NULL) {
            para = NewBlock(doc, V_BLK_PARA);
        } else {
            ReopenBlock(doc, para);
            Emit(doc, para, " ", 1, 0, 0);
        }
        if (para != NULL) {
            Inline(doc, para, line, TrimRight(line, line_len), 0, resolve, context, 0);
            EndBlock(doc, para);
        }
    }
}

/* --------------------------------------------------------------- layout */

static int32_t FontForBlock(uint8_t kind) {
    switch (kind) {
        case V_BLK_H1: return V_FONT_H1;
        case V_BLK_H2: return V_FONT_H2;
        case V_BLK_H3: return V_FONT_H3;
        case V_BLK_CODE: return V_FONT_MONO;
        default: return V_FONT_BODY;
    }
}

static int32_t MeasureW(const struct mos_api* api, void* host, const void* font, const char* s,
                        int32_t len) {
    int32_t w = 0;
    int32_t h = 0;
    int32_t n = len < (int32_t)sizeof(g_seg) - 1 ? len : (int32_t)sizeof(g_seg) - 1;
    for (int32_t i = 0; i < n; ++i) {
        g_seg[i] = s[i];
    }
    g_seg[n] = '\0';
    if (api->text_measure != NULL) {
        api->text_measure(host, font, g_seg, 0, &w, &h);
    }
    if (w <= 0) {
        w = n * 8;
    }
    return w;
}

static int32_t FallbackWrap(const struct mos_api* api, void* host, const void* font,
                            const char* text, int32_t len, int32_t width, int32_t avg_w,
                            int32_t* offs, int32_t max) {
    int32_t lines = 0;
    int32_t at = 0;
    int32_t max_chars = avg_w > 0 ? width / avg_w : width / 8;
    if (max_chars < 8) {
        max_chars = 8;
    }
    if (max_chars > 240) {
        max_chars = 240;
    }
    (void)api;
    (void)host;
    (void)font;
    while (at < len && lines < max) {
        offs[lines++] = at;
        int32_t remaining = len - at;
        if (remaining <= max_chars) {
            at = len;
            break;
        }
        /* hard newline first */
        int32_t nl = -1;
        int32_t take = max_chars;
        for (int32_t i = 0; i < take; ++i) {
            if (text[at + i] == '\n') {
                nl = i;
                break;
            }
        }
        if (nl >= 0) {
            at += nl + 1;
            continue;
        }
        /* break at the last space, else at a UTF-8 boundary */
        int32_t brk = -1;
        for (int32_t i = take; i > 0; --i) {
            if (text[at + i] == ' ' || text[at + i] == '\t') {
                brk = i;
                break;
            }
        }
        if (brk > 0) {
            at += brk + 1;
        } else {
            int32_t n = take;
            while (n > 1 && (((unsigned char)text[at + n]) & 0xC0) == 0x80) {
                --n;
            }
            at += n;
        }
    }
    if (at < len && lines >= max) {
        return max;
    }
    return lines > 0 ? lines : 1;
}

static void AddLine(v_layout_t* layout, int32_t off, int32_t len, int32_t run_start, int32_t run_count,
                    int32_t x, int32_t y, int32_t h, int32_t font, uint8_t kind, uint8_t item,
                    bool first, uint8_t depth, uint16_t number) {
    v_line_t* line;
    if (layout->line_count >= V_MAX_LINES) {
        layout->truncated = true;
        return;
    }
    line = &layout->lines[layout->line_count++];
    line->off = off;
    line->len = len;
    line->run_start = (uint16_t)run_start;
    line->run_count = (uint16_t)run_count;
    line->number = number;
    line->x = (uint16_t)(x > 65000 ? 65000 : x);
    line->y = (uint16_t)(y > 65000 ? 65000 : y);
    line->h = (uint16_t)h;
    line->font = (uint8_t)font;
    line->kind = kind;
    line->item = item;
    line->first = first ? 1u : 0u;
    line->depth = depth;
}

void v_layout_build(const struct mos_api* api, void* host, const v_doc_t* doc, const v_fonts_t* fonts,
                    v_layout_t* layout, int32_t width, int32_t height) {
    int32_t avg_w = 8;
    int32_t y = 0;
    int32_t page_start = 0;

    if (layout == NULL) {
        return;
    }
    memset(layout, 0, sizeof(*layout));
    layout->width = width;
    layout->height = height;
    if (api == NULL || doc == NULL || fonts == NULL) {
        return;
    }
    static const int32_t leading[V_FONT_COUNT] = {10, 8, 6, 6, 4, 3};
    static const int32_t fallback_h[V_FONT_COUNT] = {56, 48, 40, 38, 28, 26};
    for (int32_t f = 0; f < V_FONT_COUNT; ++f) {
        int32_t w = 0;
        int32_t h = 0;
        if (api->text_measure != NULL && fonts->f[f] != NULL) {
            api->text_measure(host, fonts->f[f], "Ag", 0, &w, &h);
        }
        if (h <= 0) {
            h = fallback_h[f];
        }
        layout->font_h[f] = (uint16_t)h;
        layout->line_h[f] = (uint16_t)(h + leading[f]);
    }
    avg_w = MeasureW(api, host, fonts->f[V_FONT_BODY], "abcdefghij", 10) / 10;
    if (avg_w < 4) {
        avg_w = 8;
    }
    layout->page_line[0] = 0;

    for (int32_t b = 0; b < doc->block_count && !layout->truncated; ++b) {
        const v_block_t* block = &doc->blocks[b];
        int32_t font = FontForBlock(block->kind);
        int32_t before = 0;
        int32_t after = 0;
        int32_t indent = 0;
        int32_t marker_w = 0;

        switch (block->kind) {
            case V_BLK_H1: before = 20; after = 8; break;
            case V_BLK_H2: before = 16; after = 6; break;
            case V_BLK_H3:
            case V_BLK_H4: before = 12; after = 4; break;
            case V_BLK_QUOTE: before = 8; after = 4; break;
            case V_BLK_CODE: before = 10; after = 10; break;
            case V_BLK_LIST: before = 2; after = 0; break;
            default: before = 8; break;
        }

        if (block->kind == V_BLK_HR) {
            if (y > 0) {
                y += 8;
            }
            if (y + 16 > height && layout->line_count > page_start + 1) {
                if (layout->page_count + 1 >= V_MAX_PAGES) {
                    layout->truncated = true;
                    break;
                }
                layout->page_line[++layout->page_count] = layout->line_count;
                page_start = layout->line_count;
                y = 0;
            }
            AddLine(layout, block->start, 0, block->first_run, 0, 0, y, 16, font, V_BLK_HR,
                    V_ITEM_NONE, true, 0, 0);
            y += 16 + 8;
            continue;
        }

        if (block->kind == V_BLK_LIST) {
            indent = block->depth * 18;
            if (block->item == V_ITEM_ORDERED) {
                int32_t digits = block->number >= 100 ? 3 : block->number >= 10 ? 2 : 1;
                marker_w = 20 + digits * 15;
            } else if (block->item == V_ITEM_TODO || block->item == V_ITEM_DONE) {
                marker_w = 26;
            } else {
                marker_w = 20;
            }
            indent += marker_w;
        } else if (block->kind == V_BLK_QUOTE) {
            indent = 18;
        } else if (block->kind == V_BLK_CODE) {
            indent = 14;
        }

        int32_t wrap_w = width - indent;
        if (wrap_w < 40) {
            wrap_w = 40;
        }
        if (before > 0 && y > 0) {
            y += before;
        }
        if (y + layout->line_h[font] > height && layout->line_count > page_start) {
            if (layout->page_count + 1 >= V_MAX_PAGES) {
                layout->truncated = true;
                break;
            }
            layout->page_line[++layout->page_count] = layout->line_count;
            page_start = layout->line_count;
            y = 0;
        }
        int32_t max_lines = V_MAX_LINES - layout->line_count;
        if (max_lines <= 0) {
            layout->truncated = true;
            break;
        }
        int32_t n = 0;
        if (api->text_wrap != NULL && block->len > 0) {
            n = api->text_wrap(host, fonts->f[font], doc->text + block->start, wrap_w, g_wrap_off,
                               max_lines);
            /* A host without usable metrics may answer without filling the
             * table (the minimal harness does); fall back rather than draw
             * one overflowing line. */
            bool valid = n > 0 && n <= max_lines && g_wrap_off[0] == 0;
            for (int32_t k = 1; valid && k < n; ++k) {
                if (g_wrap_off[k] <= g_wrap_off[k - 1]) {
                    valid = false;
                }
            }
            if (valid && n == 1 && block->len > 1) {
                int32_t w = MeasureW(api, host, fonts->f[font], doc->text + block->start, block->len);
                if (w > wrap_w) {
                    valid = false;
                }
            }
            if (!valid) {
                n = 0;
            }
        }
        if (n <= 0) {
            n = FallbackWrap(api, host, fonts->f[font], doc->text + block->start, block->len, wrap_w,
                             avg_w, g_wrap_off, max_lines);
        }
        if (n <= 0) {
            continue;
        }
        bool first = true;
        int32_t laid = 0;
        for (int32_t i = 0; i < n && !layout->truncated; ++i) {
            int32_t a = g_wrap_off[i];
            int32_t bb = (i + 1 < n) ? g_wrap_off[i + 1] : block->len;
            if (a < 0) {
                a = 0;
            }
            if (bb < a) {
                bb = a;
            }
            if (bb > block->len) {
                bb = block->len;
            }
            while (bb > a && (doc->text[block->start + bb - 1] == '\n' ||
                              doc->text[block->start + bb - 1] == '\r')) {
                --bb;
            }
            int32_t abs = block->start + a;
            int32_t l = bb - a;
            int32_t rs = 0;
            int32_t rc = 0;
            for (int32_t r = block->first_run; r < block->first_run + block->run_count; ++r) {
                const v_run_t* run = &doc->runs[r];
                if (run->start + run->len <= abs) {
                    continue;
                }
                if (run->start >= abs + l) {
                    break;
                }
                if (rc == 0) {
                    rs = r;
                }
                ++rc;
            }
            int32_t h = layout->line_h[font];
            if (y + h > height && layout->line_count > page_start) {
                if (layout->page_count + 1 >= V_MAX_PAGES) {
                    layout->truncated = true;
                    break;
                }
                layout->page_line[++layout->page_count] = layout->line_count;
                page_start = layout->line_count;
                y = 0;
            }
            AddLine(layout, abs, l, rs, rc, indent, y, h, font, block->kind, block->item, first,
                    block->depth, block->number);
            first = false;
            laid = i + 1;
            y += h;
        }
        if (!layout->truncated && n == max_lines && laid == n && block->len > 0) {
            /* The wrapper used every line it was allowed: the block continues. */
            layout->truncated = true;
        }
        y += after;
    }

    if (layout->line_count == 0) {
        layout->page_count = 0;
        layout->page_line[0] = 0;
    } else {
        /* page_count is the last page index during the loop; the app wants a
         * page count, and page_line[pages] closes the last page. */
        layout->page_line[layout->page_count + 1] = layout->line_count;
        layout->page_count += 1;
    }
}

/* -------------------------------------------------------------- drawing */

static bool NextSegment(const v_doc_t* doc, const v_line_t* line, int32_t* index, const char** text,
                        int32_t* len, const v_run_t** out_run) {
    int32_t span_a = line->off;
    int32_t span_b = line->off + line->len;
    while (*index < line->run_start + line->run_count) {
        const v_run_t* run = &doc->runs[*index];
        int32_t rs = run->start;
        int32_t re = run->start + run->len;
        ++*index;
        if (re <= span_a) {
            continue;
        }
        if (rs >= span_b) {
            break;
        }
        int32_t a = rs > span_a ? rs : span_a;
        int32_t b = re < span_b ? re : span_b;
        if (a >= b) {
            continue;
        }
        *text = doc->text + a;
        *len = b - a;
        *out_run = run;
        return true;
    }
    return false;
}

void v_layout_draw(const struct mos_api* api, void* host, void* canvas, const v_doc_t* doc,
                   const v_layout_t* layout, const v_fonts_t* fonts, int32_t page, int32_t origin_x) {
    int32_t first;
    int32_t last;
    if (api == NULL || doc == NULL || layout == NULL || fonts == NULL || canvas == NULL) {
        return;
    }
    if (page < 0 || page >= layout->page_count) {
        return;
    }
    first = layout->page_line[page];
    last = layout->page_line[page + 1];

    for (int32_t i = first; i < last; ++i) {
        const v_line_t* line = &layout->lines[i];
        const void* font = fonts->f[line->font];
        int32_t y = line->y;
        if (line->kind == V_BLK_HR) {
            if (api->canvas_line != NULL) {
                api->canvas_line(host, canvas, origin_x + 8, y + 8, origin_x + layout->width - 8,
                                 y + 8, 0);
            }
            continue;
        }
        if (line->kind == V_BLK_QUOTE && api->canvas_rect != NULL) {
            mos_rect_t bar = {origin_x, y + 2, 3, (int32_t)line->h - 4};
            api->canvas_rect(host, canvas, bar, 0, 0, true);
        }
        if (line->kind == V_BLK_CODE && api->canvas_rect != NULL) {
            mos_rect_t bar = {origin_x, y, 2, (int32_t)line->h};
            api->canvas_rect(host, canvas, bar, 0, 0, true);
        }
        if (line->kind == V_BLK_LIST && line->first && api->canvas_rect != NULL) {
            int32_t mx = origin_x + line->depth * 18;
            if (line->item == V_ITEM_BULLET) {
                mos_rect_t dot = {mx + 7, y + (int32_t)line->h / 2 - 2, 5, 5};
                api->canvas_rect(host, canvas, dot, 0, 0, true);
            } else if (line->item == V_ITEM_TODO || line->item == V_ITEM_DONE) {
                mos_rect_t box = {mx + 3, y + ((int32_t)line->h - 15) / 2, 15, 15};
                api->canvas_rect(host, canvas, box, 0, 1, false);
                if (line->item == V_ITEM_DONE && api->canvas_line != NULL) {
                    api->canvas_line(host, canvas, box.x + 3, box.y + 8, box.x + 6, box.y + 12, 0);
                    api->canvas_line(host, canvas, box.x + 6, box.y + 12, box.x + 12, box.y + 3, 0);
                }
            } else if (line->item == V_ITEM_ORDERED && api->canvas_text != NULL) {
                char num[8];
                num[0] = '\0';
                v_append_uint(num, (int32_t)sizeof(num), line->number);
                v_append_ch(num, (int32_t)sizeof(num), '.');
                api->canvas_text(host, canvas, fonts->f[V_FONT_BODY], mx + 2, y, num, 0);
            }
        }

        int32_t x = origin_x + line->x;
        int32_t index = line->run_start;
        const char* seg = NULL;
        int32_t seg_len = 0;
        const v_run_t* run = NULL;
        while (NextSegment(doc, line, &index, &seg, &seg_len, &run)) {
            const void* use = (run->style & V_FMT_CODE) ? fonts->f[V_FONT_MONO] : font;
            int32_t w = MeasureW(api, host, use, seg, seg_len);
            if (api->canvas_text != NULL && seg_len > 0) {
                api->canvas_text(host, canvas, use, x, y, g_seg, 0);
                if ((run->style & V_FMT_BOLD) != 0) {
                    api->canvas_text(host, canvas, use, x + 1, y, g_seg, 0);
                }
            }
            if ((run->style & V_FMT_LINK) != 0 && api->canvas_line != NULL) {
                int32_t uy = y + (int32_t)line->h - 4;
                api->canvas_line(host, canvas, x, uy, x + w, uy, 0);
            }
            x += w;
        }
    }
}

int32_t v_layout_hit_link(const struct mos_api* api, void* host, const v_doc_t* doc,
                          const v_layout_t* layout, const v_fonts_t* fonts, int32_t page, int32_t x,
                          int32_t y, int32_t origin_x) {
    int32_t first;
    int32_t last;
    if (api == NULL || doc == NULL || layout == NULL || fonts == NULL) {
        return -1;
    }
    if (page < 0 || page >= layout->page_count) {
        return -1;
    }
    first = layout->page_line[page];
    last = layout->page_line[page + 1];
    for (int32_t i = first; i < last; ++i) {
        const v_line_t* line = &layout->lines[i];
        if (y < line->y || y >= line->y + line->h) {
            continue;
        }
        int32_t cx = origin_x + line->x;
        int32_t index = line->run_start;
        const char* seg = NULL;
        int32_t seg_len = 0;
        const v_run_t* run = NULL;
        while (NextSegment(doc, line, &index, &seg, &seg_len, &run)) {
            const void* use = (run->style & V_FMT_CODE) ? fonts->f[V_FONT_MONO] : fonts->f[line->font];
            int32_t w = MeasureW(api, host, use, seg, seg_len);
            if (run->link != 0 && x >= cx - 2 && x <= cx + w + 2) {
                return (int32_t)run->link - 1;
            }
            cx += w;
        }
        return -1;
    }
    return -1;
}
