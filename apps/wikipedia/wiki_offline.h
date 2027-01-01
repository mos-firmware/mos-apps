#pragma once
/*
 * Read-only offline Wikipedia packs (.moswiki) stored on the SD card under
 * sd/wikipedia/, i.e. /wikipedia/ on the card root. Needs the "sd-read"
 * permission. See wiki_offline.c and tools/make_offline_pack.py.
 */
#include <stdbool.h>
#include <stdint.h>

#include "mos_api.h"
#include "wiki_links.h"
#include "wiki_types.h"

#define WIKI_PACK_MAX 8

typedef struct {
    char lang[WIKI_LANG_MAX];
    char name[64];
    char path[96];
    uint32_t version; /* 1 or 2 (v2 adds per-article link spans) */
    uint32_t articles;
    uint32_t lemmas;
    uint64_t meta_off;
    uint64_t titles_off;
    uint64_t title_idx_off;
    uint64_t lemmas_off;
    uint64_t lemma_idx_off;
    uint64_t hash_idx_off;
    uint64_t postings_off;
    uint64_t link_idx_off;
    uint64_t links_off;
    uint64_t file_size;
} WikiPack;

/* Discover valid packs once at app startup (never touches the network). */
void wo_init(const struct mos_api* api, void* host);
int wo_pack_count(void);
const WikiPack* wo_pack_for_lang(const char* lang);
bool wo_available(const char* lang);

/* Offline search (title prefix + full-text index). Returns false only when no
 * usable pack exists for that edition; otherwise out->count is 0..10. */
bool wo_search(const char* lang, const char* query, WikiSearch* out);

/* Open an article by exact title from the pack. Returns 0 found, 1 title not
 * in pack, -1 no pack / unreadable pack. Text is NUL-terminated. */
int wo_open_article(const char* lang, const char* title, WikiArticle* article,
                    char* text, int text_cap);

/* Load the in-article link spans stored in a v2 pack for `title`. Returns the
 * number of links (0 for v1 packs or articles without links), -1 when there is
 * no pack or the record is unreadable. */
int wo_article_links(const char* lang, const char* title, WikiLinkSet* out);

/* Pick a pseudo-random readable article for the home card. Same seed -> same
 * article; callers advance the seed for the next suggestion. */
bool wo_suggest(const char* lang, uint32_t seed, char* title, int title_cap, char* desc,
                int desc_cap);
