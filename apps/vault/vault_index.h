/*
 * Vault — the index: walk the vault, read Markdown metadata, resolve links,
 * build backlinks, persist to app data, and search.
 *
 * The index lives OUTSIDE the vault folder (index/vault.idx) so the vault stays
 * a plain Obsidian folder. Rescans are triggered by a listing fingerprint (an
 * order-independent hash of every .md path and size), not by file timestamps:
 * ABI 2 has no mtime, and mtime would be wrong after a PC copy anyway.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "mos_api.h"
#include "vault.h"

typedef void (*v_progress_fn)(void* context, int32_t done, int32_t total);

typedef struct {
    int32_t note;
    uint16_t score;
    uint8_t where;   /* 0 body, 1 tag, 2 title — the strongest field that matched */
} v_hit_t;

/* Walk-only fingerprint: hash of (path,size) for every visible .md file.
 * `files` counts them (capped only by the walk limits). */
int32_t v_index_fingerprint(const struct mos_api* api, void* host, uint64_t* hash, int32_t* files,
                            bool* truncated);

/* Full scan. `hash` should be the fingerprint taken just before, so the saved
 * index answers the next launch without a rescan. Returns a mos_result_t. */
int32_t v_index_scan(const struct mos_api* api, void* host, v_index_t* index, uint64_t hash,
                     v_progress_fn progress, void* context, int32_t total_hint);

int32_t v_index_load(const struct mos_api* api, void* host, v_index_t* index);
int32_t v_index_save(const struct mos_api* api, void* host, const v_index_t* index);

int32_t v_index_find_path(const v_index_t* index, const char* path);
int32_t v_index_find_basename(const v_index_t* index, const char* stem);   /* "2026-12-14" */
int32_t v_index_resolve(const v_index_t* index, const char* target);       /* wiki-link target */

/* Resolve a link as written in `from_path`: wiki targets by filename, Markdown
 * targets relative to the source note's folder. */
int32_t v_index_resolve_link(const v_index_t* index, const char* from_path, const char* target,
                             uint8_t kind);

/* Full-text-ish search: every term must match the title, a tag or a word.
 * Returns the hit count written (<= cap), ranked title > tag > body. */
int32_t v_index_search(const v_index_t* index, const char* query, v_hit_t* hits, int32_t cap);

/* Tag screen: indices into index->tags, sorted by use desc then name asc. */
int32_t v_index_tags_sorted(const v_index_t* index, int32_t* out, int32_t cap);

/* Backlinks of a note, as note ids. */
int32_t v_index_backlinks(const v_index_t* index, int32_t note, int32_t* out, int32_t cap);

/* Explicit, non-destructive import of legacy private vault/ Markdown into
 * user/notes/imported/, preserving relative paths. Returns MOS_OK; sets counts. */
int32_t v_legacy_import(const struct mos_api* api, void* host, int32_t* copied, int32_t* skipped);
