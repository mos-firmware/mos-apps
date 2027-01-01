/* wiki_page.c - see wiki_page.h. */
#include "wiki_page.h"

#include <string.h>

static WikiPage g_scratch;

void wp_layout(WikiLayout* layout, const struct mos_api* api, void* host, const void* body_font,
               const void* head_font, int32_t width, int32_t top, int32_t bottom) {
    if (layout == NULL) {
        return;
    }
    memset(layout, 0, sizeof(*layout));
    layout->api = api;
    layout->host = host;
    layout->body_font = body_font;
    layout->head_font = head_font;
    layout->width = width;
    layout->body_top = top;
    layout->body_bottom = bottom;

    int32_t w = 0;
    int32_t h = 0;
    if (api != NULL && api->text_measure != NULL) {
        api->text_measure(host, body_font, "Ag", width, &w, &h);
    }
    layout->line_h = (h > 0) ? h : 32;
    h = 0;
    if (api != NULL && api->text_measure != NULL) {
        api->text_measure(host, head_font, "Ag", width, &w, &h);
    }
    layout->head_h = (h > 0) ? h : layout->line_h + 6;
    if (layout->head_h < layout->line_h) {
        layout->head_h = layout->line_h;
    }
    layout->para_gap = layout->line_h / 2;
    layout->head_before = layout->line_h / 2;
    layout->head_after = layout->line_h / 3;
    if (layout->body_bottom <= layout->body_top) {
        layout->body_bottom = layout->body_top + layout->line_h * 4;
    }
}

/* Greedy fallback for a host whose text_wrap is missing or useless. */
static int32_t WrapByMeasure(WikiLayout* layout, const void* font, const char* text, int32_t max_lines) {
    int len = (int)strlen(text);
    int lines = 0;
    int start = 0;
    while (start < len && lines < max_lines) {
        int last_space = -1;
        int best = start;
        for (int i = start; i < len; ++i) {
            if (text[i] == ' ') {
                last_space = i;
            }
            int32_t w = 0;
            int32_t h = 0;
            char saved = text[i + 1];
            ((char*)text)[i + 1] = '\0';
            layout->api->text_measure(layout->host, font, text + start, 0, &w, &h);
            ((char*)text)[i + 1] = saved;
            if (w > layout->width) {
                break;
            }
            best = i;
            if (i == len - 1) {
                break;
            }
        }
        int brk = best + 1;
        if (brk < len && text[brk - 1] != ' ') {
            if (last_space > start) {
                brk = last_space;
            } else if (brk <= start) {
                brk = start + 1;
            }
        }
        layout->wrap_off[lines++] = start;
        start = brk;
        while (start < len && text[start] == ' ') {
            ++start;
        }
    }
    if (lines == 0) {
        layout->wrap_off[0] = 0;
        lines = 1;
    }
    return lines;
}

static int32_t Wrap(WikiLayout* layout, const void* font, const char* text, int32_t max_lines) {
    layout->wrap_off[0] = 0;
    if (layout->api != NULL && layout->api->text_wrap != NULL) {
        int32_t n = layout->api->text_wrap(layout->host, font, text, layout->width, layout->wrap_off, max_lines);
        if (n > 0) {
            if (n > max_lines) {
                n = max_lines;
            }
            return n;
        }
    }
    if (layout->api != NULL && layout->api->text_measure != NULL) {
        return WrapByMeasure(layout, font, text, max_lines);
    }
    layout->wrap_off[0] = 0;
    return 1;
}

static void AddLine(WikiPage* pg, int32_t off, int32_t len, uint8_t kind) {
    if (pg->count >= WIKI_MAX_LINES) {
        return;
    }
    WikiLine* l = &pg->lines[pg->count++];
    l->off = off;
    l->len = len;
    l->kind = kind;
    l->gap = 0;
}

static void AddGap(WikiPage* pg, int32_t height) {
    if (pg->count >= WIKI_MAX_LINES || height <= 0) {
        return;
    }
    WikiLine* l = &pg->lines[pg->count++];
    l->off = 0;
    l->len = 0;
    l->kind = 2;
    l->gap = (int16_t)height;
}

bool wp_build(WikiLayout* layout, char* text, int32_t len, int32_t start, WikiPage* pg) {
    if (pg == NULL) {
        return false;
    }
    pg->start = start;
    pg->end = start;
    pg->count = 0;
    if (layout == NULL || text == NULL || start < 0 || start >= len) {
        return false;
    }
    int32_t cap = layout->body_bottom - layout->body_top;
    if (cap < layout->line_h) {
        cap = layout->line_h;
    }
    int32_t y = 0;
    int32_t pos = start;
    bool last_gap = false;

    while (pos < len) {
        int32_t eol = pos;
        while (eol < len && text[eol] != '\n') {
            ++eol;
        }
        int32_t p = pos;
        int32_t q = eol;
        while (p < q && (text[p] == ' ' || text[p] == '\t')) {
            ++p;
        }
        while (q > p && (text[q - 1] == '\r' || text[q - 1] == ' ' || text[q - 1] == '\t')) {
            --q;
        }

        if (p >= q) {
            if (pg->count > 0 && !last_gap) {
                if (y + layout->para_gap > cap) {
                    pg->end = pos;
                    goto done;
                }
                AddGap(pg, layout->para_gap);
                y += layout->para_gap;
                last_gap = true;
            }
            pos = eol + 1;
            continue;
        }

        int32_t lead = 0;
        while (p + lead < q && text[p + lead] == '=') {
            ++lead;
        }
        int32_t trail = 0;
        while (q - trail > p + lead && text[q - 1 - trail] == '=') {
            ++trail;
        }
        bool heading = (lead >= 2 && trail >= 1);
        int32_t hs = heading ? p + lead : p;
        int32_t he = heading ? q - trail : q;
        while (hs < he && (text[hs] == ' ' || text[hs] == '\t')) {
            ++hs;
        }
        while (he > hs && (text[he - 1] == ' ' || text[he - 1] == '\t')) {
            --he;
        }
        if (hs >= he) {
            pos = eol + 1;
            continue;
        }

        const void* font = heading ? layout->head_font : layout->body_font;
        char saved = text[he];
        text[he] = '\0';
        int32_t n = Wrap(layout, font, text + hs, WIKI_MAX_LINES + 1);
        text[he] = saved;

        if (heading) {
            /* Keep the heading (and at least one body line) together. */
            int32_t before = (pg->count > 0) ? layout->head_before : 0;
            int32_t need = before + n * layout->head_h + layout->head_after + layout->line_h;
            if (pg->count > 0 && y + need > cap) {
                pg->end = pos;
                goto done;
            }
            if (pg->count > 0 && layout->head_before > 0) {
                AddGap(pg, layout->head_before);
                y += layout->head_before;
            }
            int32_t para_len = he - hs;
            for (int32_t i = 0; i < n; ++i) {
                int32_t lo = (i == 0) ? 0 : layout->wrap_off[i];
                int32_t hi = (i + 1 < n) ? layout->wrap_off[i + 1] : para_len;
                if (lo < 0) {
                    lo = 0;
                }
                if (lo > para_len) {
                    lo = para_len;
                }
                if (hi < lo) {
                    hi = lo;
                }
                if (hi > para_len) {
                    hi = para_len;
                }
                while (lo < hi && text[hs + lo] == ' ') {
                    ++lo;
                }
                while (hi > lo && text[hs + hi - 1] == ' ') {
                    --hi;
                }
                if (y + layout->head_h > cap && pg->count > 0) {
                    pg->end = (i == 0) ? hs : hs + lo;
                    goto done;
                }
                AddLine(pg, hs + lo, hi - lo, 1);
                y += layout->head_h;
            }
            if (y + layout->head_after <= cap) {
                AddGap(pg, layout->head_after);
                y += layout->head_after;
            }
            last_gap = true;
            pos = eol + 1;
            continue;
        }

        int32_t para_len = he - hs;
        for (int32_t i = 0; i < n; ++i) {
            int32_t lo = (i == 0) ? 0 : layout->wrap_off[i];
            int32_t hi = (i + 1 < n) ? layout->wrap_off[i + 1] : para_len;
            if (lo < 0) {
                lo = 0;
            }
            if (lo > para_len) {
                lo = para_len;
            }
            if (hi < lo) {
                hi = lo;
            }
            if (hi > para_len) {
                hi = para_len;
            }
            while (lo < hi && text[hs + lo] == ' ') {
                ++lo;
            }
            while (hi > lo && text[hs + hi - 1] == ' ') {
                --hi;
            }
            if (y + layout->line_h > cap && pg->count > 0) {
                pg->end = hs + lo; /* next page re-wraps from this exact line */
                goto done;
            }
            AddLine(pg, hs + lo, hi - lo, 0);
            y += layout->line_h;
        }
        last_gap = false;
        pos = eol + 1;
    }
    pg->end = len;

done:
    if (pg->end <= pg->start) {
        pg->end = pg->start + 1;
    }
    if (pg->end > len) {
        pg->end = len;
    }
    return pg->count > 0;
}

int wp_index(WikiLayout* layout, char* text, int32_t len, int32_t* starts, int max_pages) {
    if (layout == NULL || text == NULL || starts == NULL || max_pages <= 0 || len <= 0) {
        return 0;
    }
    int n = 0;
    int32_t at = 0;
    while (at < len && n < max_pages) {
        starts[n++] = at;
        if (!wp_build(layout, text, len, at, &g_scratch)) {
            break;
        }
        if (g_scratch.end <= at) {
            break;
        }
        at = g_scratch.end;
    }
    return n;
}

int32_t wp_page_at(const int32_t* starts, int count, int32_t offset) {
    if (starts == NULL || count <= 0) {
        return 0;
    }
    int lo = 0;
    int hi = count - 1;
    int best = 0;
    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        if (starts[mid] <= offset) {
            best = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return best;
}
