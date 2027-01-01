/*
 * Vault — turn a note's Markdown into a display model, then into pages.
 *
 * Two stages, deliberately:
 *   parse   Markdown blocks + inline emphasis/links -> plain text + styled runs
 *   layout  wrap with the host's real text metrics -> lines -> pages
 *
 * The source text is never modified. Keeping runs as byte spans of a plain
 * buffer is what will let v2's editor put a caret back on the original bytes.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "mos_api.h"
#include "vault.h"
#include "vault_md.h"

#define V_DOC_TEXT_MAX (128 * 1024)
#define V_MAX_BLOCKS 2048
#define V_MAX_RUNS 6000
#define V_MAX_LINES 3000
#define V_MAX_PAGES 320
#define V_DOC_LINKS 256

enum { V_BLK_PARA = 0, V_BLK_H1, V_BLK_H2, V_BLK_H3, V_BLK_H4, V_BLK_QUOTE, V_BLK_CODE, V_BLK_HR, V_BLK_LIST };
enum { V_ITEM_NONE = 0, V_ITEM_BULLET, V_ITEM_ORDERED, V_ITEM_TODO, V_ITEM_DONE };

enum { V_FMT_BOLD = 1, V_FMT_ITALIC = 2, V_FMT_CODE = 4, V_FMT_LINK = 8 };

enum { V_FONT_H1 = 0, V_FONT_H2, V_FONT_H3, V_FONT_BODY, V_FONT_SMALL, V_FONT_MONO, V_FONT_COUNT };

typedef struct {
    const void* f[V_FONT_COUNT];
} v_fonts_t;

typedef struct {
    int32_t start;      /* byte offset into v_doc_t.text */
    int32_t len;
    uint16_t link;      /* index into doc->links + 1, 0 = plain */
    uint8_t style;
} v_run_t;

typedef struct {
    int32_t start;      /* text offset; the block's bytes end with a NUL */
    int32_t len;
    uint16_t first_run;
    uint16_t run_count;
    uint16_t number;    /* ordered-list number */
    uint8_t kind;
    uint8_t item;
    uint8_t depth;
} v_block_t;

typedef struct {
    char target[V_LINK_MAX];
    uint8_t kind;       /* V_LINK_WIKI / V_LINK_MD */
    uint8_t external;   /* web / mailto link: shown, never opened here */
} v_doc_link_t;

typedef struct {
    char text[V_DOC_TEXT_MAX];
    int32_t text_len;
    v_run_t runs[V_MAX_RUNS];
    int32_t run_count;
    v_block_t blocks[V_MAX_BLOCKS];
    int32_t block_count;
    v_doc_link_t links[V_DOC_LINKS];
    int32_t link_count;
    bool truncated;
} v_doc_t;

typedef struct {
    int32_t off;        /* absolute offset into doc->text */
    int32_t len;
    uint16_t run_start;
    uint16_t run_count;
    uint16_t number;    /* ordered-list marker number */
    uint16_t x;         /* indent from the text column */
    uint16_t y;         /* relative to the page's content top */
    uint16_t h;
    uint8_t font;       /* V_FONT_* */
    uint8_t kind;       /* V_BLK_*, for quote/code/rule decoration */
    uint8_t item;       /* marker drawn on the first line of a list item */
    uint8_t first;
    uint8_t depth;
} v_line_t;

typedef struct {
    v_line_t lines[V_MAX_LINES];
    int32_t line_count;
    int32_t page_line[V_MAX_PAGES + 1];
    int32_t page_count;
    int32_t width;
    int32_t height;
    uint16_t font_h[V_FONT_COUNT];
    uint16_t line_h[V_FONT_COUNT];
    bool truncated;
} v_layout_t;

/* Resolve one link while parsing. Returns a note id, or -1 when unresolved. */
typedef int32_t (*v_resolve_fn)(void* context, const char* target, uint8_t kind);

void v_doc_parse(v_doc_t* doc, const char* text, int32_t len, v_resolve_fn resolve, void* context);

void v_layout_build(const struct mos_api* api, void* host, const v_doc_t* doc, const v_fonts_t* fonts,
                    v_layout_t* layout, int32_t width, int32_t height);

/* origin_x is the left inset of the text column on the canvas. */
void v_layout_draw(const struct mos_api* api, void* host, void* canvas, const v_doc_t* doc,
                   const v_layout_t* layout, const v_fonts_t* fonts, int32_t page, int32_t origin_x);

/* Canvas-relative coordinates. Returns a doc->links index, or -1. */
int32_t v_layout_hit_link(const struct mos_api* api, void* host, const v_doc_t* doc,
                          const v_layout_t* layout, const v_fonts_t* fonts, int32_t page,
                          int32_t x, int32_t y, int32_t origin_x);
