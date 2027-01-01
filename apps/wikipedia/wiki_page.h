#pragma once
/* wiki_page - paragraph pagination with text_wrap/text_measure.
 *
 * The host decides line breaks and line height; nothing here guesses glyph
 * widths. A page is a list of byte ranges into the article buffer, so
 * re-paginating from a page start is idempotent and a saved byte offset
 * survives an edition/font change. "== Section ==" lines from the Action API
 * become heading lines (kind 1), blank lines become explicit gaps. */
#include "wiki_types.h"

typedef struct {
    int32_t off;   /* byte offset into the article buffer */
    int32_t len;
    uint8_t kind;  /* 0 body, 1 heading, 2 gap */
    int16_t gap;   /* > 0 for kind 2 */
} WikiLine;

typedef struct {
    int32_t start;
    int32_t end;   /* where the next page starts */
    int16_t count;
    WikiLine lines[WIKI_MAX_LINES];
} WikiPage;

typedef struct {
    const struct mos_api* api;
    void* host;
    const void* body_font;
    const void* head_font;
    int32_t width;       /* column width */
    int32_t body_top;
    int32_t body_bottom;
    int32_t line_h;
    int32_t head_h;
    int32_t para_gap;
    int32_t head_before;
    int32_t head_after;
    int32_t wrap_off[WIKI_MAX_LINES + 2];
} WikiLayout;

void wp_layout(WikiLayout* layout, const struct mos_api* api, void* host, const void* body_font,
               const void* head_font, int32_t width, int32_t top, int32_t bottom);

/* Fills `pg` with the page starting at `start`. Returns false when there are
 * no lines (empty tail); pg->end always advances by at least one byte. */
bool wp_build(WikiLayout* layout, char* text, int32_t len, int32_t start, WikiPage* pg);

/* Page starts for the whole text (lazy enough: the text is already in RAM).
 * Returns the number written (<= max_pages). */
int wp_index(WikiLayout* layout, char* text, int32_t len, int32_t* starts, int max_pages);

/* Last page whose start is <= offset. */
int32_t wp_page_at(const int32_t* starts, int count, int32_t offset);
