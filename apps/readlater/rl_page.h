/*
 * Read later — pagination. One article body, real font metrics, pages of
 * whole lines. The layout is built once per open; turning a page only reads
 * the page's line range, so turns are O(lines on the page), not O(article).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "mos_api.h"

#define RL_MAX_LINES 8192
#define RL_MAX_PAGES 1024
#define RL_LINE_MAX 512

typedef struct {
    int32_t* line_off;    /* caller array of RL_MAX_LINES byte offsets */
    int32_t line_count;
    int32_t page_line[RL_MAX_PAGES + 1];   /* first line of each page + end */
    int32_t page_count;
    bool wrapped_by_host;                  /* false = internal greedy fallback */
} rl_layout_t;

/* Builds the layout. `width` is the text column, `line_h` the row pitch and
 * `body_h` the visible height. Falls back to an internal wrapper when the
 * host has no text_wrap (or returns nothing), which keeps the app usable on a
 * stub harness and on a host with a crude wrap. */
int32_t rl_layout_build(const struct mos_api* api, void* host, const void* font,
                        const char* text, int32_t len, int32_t width, int32_t line_h,
                        int32_t body_h, rl_layout_t* layout, int32_t* line_scratch,
                        int32_t max_lines);

/* Page index containing a byte offset (last page when past the end). */
int32_t rl_page_of_offset(const rl_layout_t* layout, int32_t offset);

/* Byte offset of the first line of a page. */
int32_t rl_page_offset(const rl_layout_t* layout, int32_t page);
