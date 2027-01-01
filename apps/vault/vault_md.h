/*
 * Vault — reading the parts of a Markdown file the index and the browser need:
 * the display title, tags (frontmatter + inline), and internal links.
 *
 * This is deliberately a *reader* of Obsidian's dialect, not a Markdown engine:
 *   - the first ATX heading is the title, else the filename is (Obsidian's rule)
 *   - tags come from YAML frontmatter (`tags:` flow or block list) and from
 *     inline `#tag` outside code fences/spans
 *   - links are `[[target]]`, `[[target#heading]]`, `[[target|alias]]`, and
 *     relative Markdown links to another `.md` file
 * Everything is byte-preserving: nothing here edits the text.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "vault.h"

#define V_MD_MAX_TAGS V_TAGS_PER_NOTE
#define V_MD_MAX_LINKS 48

enum { V_MD_LINK_WIKI = 0, V_MD_LINK_FILE = 1 };

typedef struct {
    int32_t count;
    char items[V_MD_MAX_TAGS][V_TAG_MAX];
} v_md_tags_t;

typedef struct {
    int32_t count;
    char items[V_MD_MAX_LINKS][V_LINK_MAX];
    uint8_t kinds[V_MD_MAX_LINKS];
} v_md_links_t;

/* One pass: title (empty when there is no heading), tags, links. */
void v_md_extract(const char* text, int32_t len, char* title, int32_t title_cap,
                  v_md_tags_t* tags, v_md_links_t* links);

/* Offset of the first body byte (after a YAML frontmatter block, BOM excluded). */
int32_t v_md_body_start(const char* text, int32_t len);

/* Normalizes one tag: '#', quotes and surrounding punctuation stripped,
 * lowercased, at most V_TAG_MAX-1 bytes. Returns false for an empty tag. */
bool v_md_tag(const char* raw, char* out, int32_t cap);
