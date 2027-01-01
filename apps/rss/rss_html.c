/* rss_html.c - tolerant tag stripping and entity decoding.
 *
 * Not an HTML parser: a single forward scan that removes markup, drops the
 * content of script/style/nav/footer/aside/head, turns block tags into
 * paragraph breaks and decodes the entities feeds and pages actually use.
 * Inline markup inside <p> simply disappears, which is all a 1-bit text
 * reader needs.
 */
#include "rss_html.h"

#include <stdint.h>
#include <string.h>

typedef struct {
    const char* name;
    uint32_t cp; /* 0 = emit nothing */
} Entity;

static const Entity kEntities[] = {
    {"amp", '&'},      {"lt", '<'},        {"gt", '>'},       {"quot", '"'},
    {"apos", '\''},    {"nbsp", ' '},      {"mdash", 0x2014}, {"ndash", 0x2013},
    {"hellip", 0x2026}, {"rsquo", 0x2019}, {"lsquo", 0x2018}, {"rdquo", 0x201D},
    {"ldquo", 0x201C}, {"bull", 0x2022},   {"middot", 0x00B7}, {"deg", 0x00B0},
    {"copy", 0x00A9},  {"reg", 0x00AE},    {"trade", 0x2122}, {"euro", 0x20AC},
    {"pound", 0x00A3}, {"times", 0x00D7},  {"divide", 0x00F7}, {"laquo", 0x00AB},
    {"raquo", 0x00BB}, {"cent", 0x00A2},   {"sect", 0x00A7},  {"para", 0x00B6},
    {"dagger", 0x2020}, {"permil", 0x2030}, {"prime", 0x2032}, {"frac12", 0x00BD},
    {"frac14", 0x00BC}, {"frac34", 0x00BE}, {"ensp", ' '},    {"emsp", ' '},
    {"thinsp", ' '},   {"shy", 0},         {"zwnj", 0},       {"zwj", 0},
};

static int EmitCp(uint32_t cp, char* out, int cap, int n) {
    if (out == NULL || n + 1 >= cap) {
        return n;
    }
    if (cp < 0x80u) {
        out[n++] = (char)cp;
    } else if (cp < 0x800u) {
        if (n + 2 >= cap) {
            return n;
        }
        out[n++] = (char)(0xC0u | (cp >> 6));
        out[n++] = (char)(0x80u | (cp & 0x3Fu));
    } else if (cp < 0x10000u) {
        if (n + 3 >= cap) {
            return n;
        }
        out[n++] = (char)(0xE0u | (cp >> 12));
        out[n++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[n++] = (char)(0x80u | (cp & 0x3Fu));
    } else if (cp <= 0x10FFFFu) {
        if (n + 4 >= cap) {
            return n;
        }
        out[n++] = (char)(0xF0u | (cp >> 18));
        out[n++] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        out[n++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[n++] = (char)(0x80u | (cp & 0x3Fu));
    }
    if (out != NULL) {
        out[n] = '\0';
    }
    return n;
}

/* s points just after '&'. Returns the number of source bytes consumed and
 * writes the decoded character(s). *ok is false when this is not an entity. */
static int DecodeEntity(const char* s, char* out, int cap, int n, bool* ok) {
    *ok = false;
    int semi = -1;
    for (int i = 0; i < 12 && s[i] != '\0'; ++i) {
        if (s[i] == ';') {
            semi = i;
            break;
        }
        if (s[i] == ' ' || s[i] == '<' || s[i] == '&') {
            return 0;
        }
    }
    if (semi <= 0) {
        return 0;
    }
    *ok = true;
    if (s[0] == '#') {
        uint32_t cp = 0;
        int i = 1;
        bool hex = false;
        if (s[i] == 'x' || s[i] == 'X') {
            hex = true;
            ++i;
        }
        if (i >= semi) {
            return semi + 1;
        }
        for (; i < semi; ++i) {
            uint32_t d;
            char c = s[i];
            if (c >= '0' && c <= '9') {
                d = (uint32_t)(c - '0');
            } else if (hex && c >= 'a' && c <= 'f') {
                d = (uint32_t)(c - 'a' + 10);
            } else if (hex && c >= 'A' && c <= 'F') {
                d = (uint32_t)(c - 'A' + 10);
            } else {
                return semi + 1; /* malformed: drop it */
            }
            cp = cp * (hex ? 16u : 10u) + d;
            if (cp > 0x10FFFFu) {
                cp = 0xFFFDu;
            }
        }
        if (cp >= 0xD800u && cp <= 0xDFFFu) {
            return semi + 1;
        }
        EmitCp(cp, out, cap, n);
        return semi + 1;
    }
    for (int i = 0; i < (int)(sizeof(kEntities) / sizeof(kEntities[0])); ++i) {
        int len = (int)strlen(kEntities[i].name);
        if (len != semi) {
            continue;
        }
        int j = 0;
        while (j < len && s[j] == kEntities[i].name[j]) {
            ++j;
        }
        if (j == len) {
            if (kEntities[i].cp != 0) {
                EmitCp(kEntities[i].cp, out, cap, n);
            }
            return semi + 1;
        }
    }
    return semi + 1; /* unknown entity: drop it rather than print &foo; */
}

void rh_decode_entities(const char* src, char* dst, int cap) {
    if (dst == NULL || cap <= 0) {
        return;
    }
    dst[0] = '\0';
    if (src == NULL) {
        return;
    }
    int n = 0;
    for (int i = 0; src[i] != '\0' && n + 1 < cap; ++i) {
        if (src[i] == '&') {
            bool ok = false;
            int used = DecodeEntity(src + i + 1, dst, cap, n, &ok);
            if (ok) {
                /* recompute where the write ended: EmitCp wrote at n already */
                int before = n;
                /* EmitCp was called with n, so the buffer is up to date; find
                 * the new length by scanning back from the terminator. */
                n = (int)strlen(dst);
                if (n < before) {
                    n = before;
                }
                i += used;
                continue;
            }
        }
        dst[n++] = src[i];
        dst[n] = '\0';
    }
}

static const char* LocalName(const char* name) {
    const char* colon = strchr(name, ':');
    return colon != NULL ? colon + 1 : name;
}

static bool IsName(const char* name, const char* want) {
    while (*name != '\0' && *want != '\0') {
        char a = *name;
        char b = *want;
        if (a >= 'A' && a <= 'Z') {
            a = (char)(a - 'A' + 'a');
        }
        if (b >= 'A' && b <= 'Z') {
            b = (char)(b - 'A' + 'a');
        }
        if (a != b) {
            return false;
        }
        ++name;
        ++want;
    }
    return *name == '\0' && *want == '\0';
}

static bool InList(const char* name, const char* const* list, int count) {    for (int i = 0; i < count; ++i) {
        if (IsName(name, list[i])) {
            return true;
        }
    }
    return false;
}

static const char* const kSkipTags[] = {"script", "style", "head", "nav",  "footer", "aside",
                                        "form",   "noscript", "svg", "iframe", "template", "button"};
static const char* const kBlockTags[] = {"p",   "div",  "br",   "li",    "tr",    "h1",    "h2",
                                         "h3",  "h4",   "h5",   "h6",    "blockquote", "pre",
                                         "section", "article", "table", "ul", "ol", "figure",
                                         "figcaption", "hr", "td", "th", "main", "dl", "dt", "dd"};

static int ParagraphBreak(char* out, int cap, int n) {
    if (out == NULL || cap <= 1) {
        return n;
    }
    if (n == 0) {
        return 0;
    }
    /* at most one blank line */
    int k = n;
    while (k > 0 && out[k - 1] == ' ') {
        --k;
    }
    if (k > 0 && out[k - 1] == '\n') {
        if (k >= 2 && out[k - 2] == '\n') {
            return k;
        }
        if (k + 1 < cap) {
            out[k++] = '\n';
            out[k] = '\0';
        }
        return k;
    }
    if (k + 2 < cap) {
        out[k++] = '\n';
        out[k++] = '\n';
        out[k] = '\0';
        return k;
    }
    return k;
}

int rh_html_to_text(const char* in, int len, char* out, int cap, bool* truncated) {
    if (truncated != NULL) {
        *truncated = false;
    }
    if (out == NULL || cap <= 0) {
        return 0;
    }
    out[0] = '\0';
    if (in == NULL || len <= 0) {
        return 0;
    }
    int n = 0;
    bool space_pending = false;
    char skip_name[16];
    skip_name[0] = '\0';
    int skip_depth = 0;

    for (int i = 0; i < len;) {
        char c = in[i];
        if (c == '<') {
            if (i + 3 < len && in[i + 1] == '!' && in[i + 2] == '-' && in[i + 3] == '-') {
                i += 4;
                while (i + 2 < len && !(in[i] == '-' && in[i + 1] == '-' && in[i + 2] == '>')) {
                    ++i;
                }
                i += 3;
                continue;
            }
            if (i + 1 < len && in[i + 1] == '!') {
                while (i < len && in[i] != '>') {
                    ++i;
                }
                ++i;
                continue;
            }
            bool closing = (i + 1 < len && in[i + 1] == '/');
            int j = i + (closing ? 2 : 1);
            int name_start = j;
            while (j < len && in[j] != '>' && in[j] != '/' && in[j] != ' ' && in[j] != '\t' &&
                   in[j] != '\r' && in[j] != '\n') {
                ++j;
            }
            int name_len = j - name_start;
            if (name_len <= 0 || name_len >= (int)sizeof(skip_name)) {
                /* not a tag we understand; drop the '<' and keep going */
                if (n + 1 < cap) {
                    out[n++] = c;
                    out[n] = '\0';
                }
                ++i;
                continue;
            }
            char name[24];
            for (int k = 0; k < name_len; ++k) {
                char ch = in[name_start + k];
                if (ch >= 'A' && ch <= 'Z') {
                    ch = (char)(ch - 'A' + 'a');
                }
                name[k] = ch;
            }
            name[name_len] = '\0';
            /* find the end of the tag */
            while (i < len && in[i] != '>') {
                ++i;
            }
            ++i;
            const char* local = LocalName(name);

            if (skip_depth > 0) {
                if (IsName(name, skip_name) || IsName(local, skip_name)) {
                    if (closing) {
                        --skip_depth;
                    } else {
                        ++skip_depth;
                    }
                }
                continue;
            }
            if (!closing && InList(local, kSkipTags, (int)(sizeof(kSkipTags) / sizeof(kSkipTags[0])))) {
                /* self-closing SVG/iframe etc. still ends at the tag */
                bool self = (i >= 2 && in[i - 2] == '/');
                if (!self) {
                    skip_name[0] = '\0';
                    int copy = 0;
                    for (int k = 0; local[k] != '\0' && copy + 1 < (int)sizeof(skip_name); ++k) {
                        skip_name[copy++] = local[k];
                    }
                    skip_name[copy] = '\0';
                    skip_depth = 1;
                }
                continue;
            }
            if (closing) {
                continue;
            }
            bool self_closing = (i >= 2 && in[i - 2] == '/');
            if (IsName(local, "br")) {
                if (n > 0 && out[n - 1] != '\n' && n + 1 < cap) {
                    out[n++] = '\n';
                    out[n] = '\0';
                }
                space_pending = false;
                continue;
            }
            if (InList(local, kBlockTags, (int)(sizeof(kBlockTags) / sizeof(kBlockTags[0])))) {
                if (IsName(local, "li")) {
                    n = ParagraphBreak(out, cap, n);
                    if (n + 2 < cap) {
                        out[n++] = '-';
                        out[n++] = ' ';
                        out[n] = '\0';
                    }
                } else if (!self_closing) {
                    n = ParagraphBreak(out, cap, n);
                }
                space_pending = false;
                continue;
            }
            continue;
        }

        ++i;
        if (skip_depth > 0) {
            continue;
        }
        if (c == '&') {
            int used = 0;
            if (i < len) {
                char tmp[8];
                tmp[0] = '\0';
                bool ok = false;
                used = DecodeEntity(in + i, tmp, (int)sizeof(tmp), 0, &ok);
                if (ok) {
                    bool entity_space = (tmp[0] == ' ' && tmp[1] == '\0');
                    if (space_pending && !entity_space && n > 0) {
                        char last = out[n - 1];
                        if (last != ' ' && last != '\n' && n + 1 < cap) {
                            out[n++] = ' ';
                            out[n] = '\0';
                        }
                    }
                    space_pending = false;
                    for (int k = 0; tmp[k] != '\0' && n + 1 < cap; ++k) {
                        out[n++] = tmp[k];
                    }
                    out[n] = '\0';
                    i += used;
                    char last = n > 0 ? out[n - 1] : '\0';
                    space_pending = (last == ' ' || last == '\n');
                    continue;
                }
            }
            (void)used;
            if (n + 1 < cap) {
                out[n++] = '&';
                out[n] = '\0';
            }
            continue;
        }
        if (c == '\r') {
            continue;
        }
        if (c == '\n' || c == '\t' || c == ' ') {
            space_pending = (n > 0);
            continue;
        }
        if (space_pending) {
            char last = n > 0 ? out[n - 1] : '\0';
            if (last != ' ' && last != '\n' && n + 1 < cap) {
                out[n++] = ' ';
                out[n] = '\0';
            }
            space_pending = false;
        }
        if (n + 1 < cap) {
            out[n++] = c;
            out[n] = '\0';
        } else {
            if (truncated != NULL) {
                *truncated = true;
            }
            /* stop cleanly at a word boundary if possible */
            while (n > 0 && out[n - 1] != ' ' && out[n - 1] != '\n') {
                --n;
            }
            while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '\n')) {
                --n;
            }
            out[n] = '\0';
            break;
        }
    }

    /* trailing whitespace and bare line ends */
    while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '\t')) {
        --n;
    }
    while (n > 0 && out[n - 1] == '\n') {
        --n;
    }
    out[n] = '\0';
    return n;
}

void rh_strip_tags(const char* in, int len, char* out, int cap) {
    if (out == NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    if (in == NULL || len <= 0) {
        return;
    }
    int n = 0;
    bool space = false;
    for (int i = 0; i < len;) {
        if (in[i] == '<') {
            while (i < len && in[i] != '>') {
                ++i;
            }
            ++i;
            continue;
        }
        if (in[i] == '&') {
            char tmp[8];
            tmp[0] = '\0';
            bool ok = false;
            int used = DecodeEntity(in + i + 1, tmp, (int)sizeof(tmp), 0, &ok);
            if (ok) {
                if (space && n > 0 && n + 1 < cap) {
                    out[n++] = ' ';
                }
                space = false;
                for (int k = 0; tmp[k] != '\0' && n + 1 < cap; ++k) {
                    out[n++] = tmp[k];
                }
                i += used + 1;
                continue;
            }
        }
        char c = in[i++];
        if (c == '\r' || c == '\n' || c == '\t' || c == ' ') {
            space = (n > 0);
            continue;
        }
        if (space && n + 1 < cap) {
            out[n++] = ' ';
            space = false;
        } else if (space) {
            space = false;
        }
        if (n + 1 < cap) {
            out[n++] = c;
        }
    }
    out[n] = '\0';
}
