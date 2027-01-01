/*
 * Read later — pagination. See rl_page.h.
 *
 * The host's text_wrap is the authority: it knows the font. The fallback
 * exists because (a) the stub harness answers "one line" to everything and
 * (b) a host without text_wrap must not make the reader unusable. It wraps
 * greedily on a measured average character width, breaking at spaces and,
 * when a single token is longer than the column, inside the token.
 */
#include "rl_page.h"

static int32_t U8Len(unsigned char c) {
    if (c < 0x80) {
        return 1;
    }
    if ((c & 0xE0) == 0xC0) {
        return 2;
    }
    if ((c & 0xF0) == 0xE0) {
        return 3;
    }
    if ((c & 0xF8) == 0xF0) {
        return 4;
    }
    return 1;
}

static int32_t U8Step(const char* s, int32_t at, int32_t len) {
    int32_t n = U8Len((unsigned char)s[at]);
    if (at + n > len) {
        return len - at;
    }
    return n;
}

static int32_t FallbackWrap(const struct mos_api* api, void* host, const void* font,
                            const char* text, int32_t len, int32_t width, int32_t* line_off,
                            int32_t max_lines) {
    int32_t char_w = 8;
    int32_t max_chars;
    int32_t n = 0;
    int32_t pos = 0;
    int32_t line_start = 0;
    int32_t col = 0;
    int32_t last_space = -1;

    if (max_lines <= 0) {
        return 0;
    }
    if (api != NULL && api->text_measure != NULL) {
        int32_t w = 0;
        int32_t h = 0;
        api->text_measure(host, font, "n", 0, &w, &h);
        if (w > 0) {
            char_w = w;
        }
    }
    max_chars = width / char_w;
    if (max_chars < 4) {
        max_chars = 4;
    }

    line_off[n++] = 0;
    while (pos < len && n < max_lines) {
        char c = text[pos];
        if (c == '\n') {
            ++pos;
            line_start = pos;
            col = 0;
            last_space = -1;
            if (pos < len && n < max_lines) {
                line_off[n++] = pos;
            }
            continue;
        }
        if (c == ' ') {
            last_space = pos;
        }
        pos += U8Step(text, pos, len);
        ++col;
        if (col >= max_chars && pos < len) {
            int32_t brk = (last_space > line_start) ? last_space : pos;
            if (brk <= line_start) {
                brk = pos;
            }
            line_start = brk;
            while (line_start < len && text[line_start] == ' ') {
                ++line_start;
            }
            pos = line_start;
            col = 0;
            last_space = -1;
            if (n < max_lines) {
                line_off[n++] = line_start;
            }
        }
    }
    return n;
}

int32_t rl_layout_build(const struct mos_api* api, void* host, const void* font,
                        const char* text, int32_t len, int32_t width, int32_t line_h,
                        int32_t body_h, rl_layout_t* layout, int32_t* line_scratch,
                        int32_t max_lines) {
    int32_t lines_fit;
    int32_t lines = 0;
    int32_t pages;

    if (layout == NULL || line_scratch == NULL || max_lines <= 0) {
        return 0;
    }
    layout->line_off = line_scratch;
    layout->line_count = 0;
    layout->page_count = 1;
    layout->page_line[0] = 0;
    layout->page_line[1] = 0;
    layout->wrapped_by_host = false;

    if (line_h <= 0) {
        line_h = 32;
    }
    lines_fit = body_h / line_h;
    if (lines_fit < 1) {
        lines_fit = 1;
    }
    if (lines_fit > 200) {
        lines_fit = 200;
    }

    if (len > 0 && text != NULL) {
        if (api != NULL && api->text_wrap != NULL) {
            int32_t need = api->text_wrap(host, font, text, width, NULL, 0);
            if (need > 0) {
                if (need > max_lines) {
                    need = max_lines;
                }
                int32_t got = api->text_wrap(host, font, text, width, line_scratch, need);
                if (got > 0) {
                    lines = got > max_lines ? max_lines : got;
                    layout->wrapped_by_host = true;
                }
            }
        }
        if (lines <= 0) {
            lines = FallbackWrap(api, host, font, text, len, width, line_scratch, max_lines);
        }
    }

    layout->line_count = lines;
    pages = lines > 0 ? (lines + lines_fit - 1) / lines_fit : 1;
    if (pages > RL_MAX_PAGES) {
        pages = RL_MAX_PAGES;
    }
    layout->page_count = pages;
    for (int32_t p = 0; p <= pages; ++p) {
        int32_t line = p * lines_fit;
        layout->page_line[p] = line < lines ? line : lines;
    }
    return pages;
}

int32_t rl_page_of_offset(const rl_layout_t* layout, int32_t offset) {
    if (layout == NULL || layout->page_count <= 0 || layout->line_count <= 0) {
        return 0;
    }
    if (offset <= 0) {
        return 0;
    }
    for (int32_t p = layout->page_count - 1; p > 0; --p) {
        int32_t line = layout->page_line[p];
        if (line < layout->line_count && layout->line_off[line] <= offset) {
            return p;
        }
    }
    return 0;
}

int32_t rl_page_offset(const rl_layout_t* layout, int32_t page) {
    if (layout == NULL || layout->line_count <= 0) {
        return 0;
    }
    if (page < 0) {
        page = 0;
    }
    if (page >= layout->page_count) {
        page = layout->page_count - 1;
    }
    int32_t line = layout->page_line[page];
    if (line >= layout->line_count) {
        line = layout->line_count - 1;
    }
    return layout->line_off[line];
}
