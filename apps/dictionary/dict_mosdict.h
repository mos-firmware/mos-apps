#pragma once
/* Blocked, streamable offline dictionary reader (.mosdict).
 *
 * RAM: a block table of at most DICT_BLOCKS_MAX × 8 bytes, a 4 KB index-block
 * buffer, and 6 KB + 6 KB entry buffers. The full WordNet build (82,559
 * entries, 323 blocks) uses ~22.5 KB here; nothing is loaded whole.
 *
 * Sources, in order:
 *   1. shared SD file  metalio/e-ink/shared/dictionary/mosdict.bin
 *      (also dictionary/dictionary.mosdict and dictionary/wordnet.mosdict)
 *   2. the seed shipped inside the package: assets/seed.mosdict (or
 *      seed.mosdict when assets are flattened)
 */
#include <stdbool.h>
#include <stdint.h>

#include "dict_types.h"
#include "mos_api.h"

#define DICT_BLOCKS_MAX 768
#define DICT_BLOCK_INDEX_CAP 4096
#define DICT_OFFLINE_DATA_CAP 6144
#define DICT_OFFLINE_RAW_CAP 6144

typedef enum {
    DICT_OFFLINE_NONE = 0,
    DICT_OFFLINE_SEED,
    DICT_OFFLINE_SD,
} dict_offline_source_t;

typedef struct {
    bool open;
    dict_offline_source_t source;
    uint8_t format_source; /* 1 = WordNet 3.1, 2 = Wiktionary */
    uint32_t count;
    uint32_t block_count;
    uint32_t stride;
    uint32_t index_offset;
    uint32_t data_offset;
    uint32_t file_size;
    bool shared;
    void* file; /* app-storage handle when shared == false */
    const char* path;
    bool sd_invalid;
    bool seed_invalid;
} dict_offline_t;

void dict_mosdict_init(const struct mos_api* api, void* host);

/* Opens the SD file if present and valid, else the bundled seed. Closes any
 * previous handle. Returns true when one is usable. */
bool dict_mosdict_open(dict_offline_t* dict);
void dict_mosdict_close(dict_offline_t* dict);

/* One lookup: block index binary search, sequential scan in the block, then
 * inflate that record. Returns false for a miss or a malformed record. */
bool dict_mosdict_lookup(dict_offline_t* dict, const char* word, dict_result_t* out);

const char* dict_mosdict_source_label(const dict_offline_t* dict);
const char* dict_mosdict_attribution(const dict_offline_t* dict);
