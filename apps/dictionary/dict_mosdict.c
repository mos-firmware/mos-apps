/* dict_mosdict.c — see dict_mosdict.h. */
#include "dict_mosdict.h"

#include <stddef.h>

#include "dict_inflate.h"
#include "dict_serial.h"
#include "dict_util.h"

#define MOSDICT_HEADER 44
#define MOSDICT_MAGIC "MOSDICT1"
#define MOSDICT_MAX_FILE (64u * 1024u * 1024u)

typedef struct {
    uint32_t key;
    uint32_t index_offset;
} BlockEntry;

static const struct mos_api* g_api;
static void* g_host;

static BlockEntry g_blocks[DICT_BLOCKS_MAX];
static uint8_t g_block_index[DICT_BLOCK_INDEX_CAP];
static uint8_t g_data[DICT_OFFLINE_DATA_CAP];
static uint8_t g_raw[DICT_OFFLINE_RAW_CAP];

static const char* const kSharedPaths[] = {
    "dictionary/mosdict.bin",
    "dictionary/dictionary.mosdict",
    "dictionary/wordnet.mosdict",
};
static const char* const kSeedPaths[] = {
    "assets/seed.mosdict",
    "seed.mosdict",
};

static uint16_t Le16(const uint8_t* p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t Le32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

void dict_mosdict_init(const struct mos_api* api, void* host) {
    g_api = api;
    g_host = host;
}

static bool ReadAt(dict_offline_t* dict, uint32_t offset, void* buffer, uint32_t bytes) {
    if (bytes == 0) {
        return true;
    }
    if (dict->shared) {
        uint32_t got = 0;
        if (g_api == NULL || !MOS_HAS_FIELD(g_api, shared_read_at) ||
            g_api->shared_read_at == NULL) {
            return false;
        }
        if (g_api->shared_read_at(g_host, dict->path, (int64_t)offset, buffer, bytes, &got) !=
            MOS_OK) {
            return false;
        }
        return got == bytes;
    }
    if (dict->file == NULL || g_api == NULL || g_api->file_seek == NULL ||
        g_api->file_read == NULL) {
        return false;
    }
    if (g_api->file_seek(g_host, dict->file, (int64_t)offset, 0) < 0) {
        return false;
    }
    {
        int32_t got = g_api->file_read(g_host, dict->file, buffer, bytes);
        return got == (int32_t)bytes;
    }
}

static bool HeaderValid(dict_offline_t* dict, const uint8_t* h) {
    uint32_t block_table;
    uint32_t index_size;
    int i;

    for (i = 0; i < 8; ++i) {
        if ((char)h[i] != MOSDICT_MAGIC[i]) {
            return false;
        }
    }
    if (Le16(h + 8) != 1) {
        return false;
    }
    dict->format_source = h[10];
    if (dict->format_source != 1 && dict->format_source != 2) {
        return false;
    }
    dict->count = Le32(h + 12);
    dict->block_count = Le32(h + 16);
    block_table = Le32(h + 20);
    dict->index_offset = Le32(h + 24);
    index_size = Le32(h + 28);
    dict->data_offset = Le32(h + 32);
    dict->file_size = Le32(h + 36);
    dict->stride = Le16(h + 40);

    if (dict->count == 0 || dict->count > 300000u) {
        return false;
    }
    if (dict->stride == 0 || dict->stride > 1024u) {
        return false;
    }
    if (dict->block_count != (dict->count + dict->stride - 1u) / dict->stride) {
        return false;
    }
    if (dict->block_count == 0 || dict->block_count > DICT_BLOCKS_MAX) {
        return false;
    }
    if (block_table < MOSDICT_HEADER || dict->index_offset < block_table + dict->block_count * 8u) {
        return false;
    }
    if (index_size == 0 || dict->data_offset != dict->index_offset + index_size) {
        return false;
    }
    if (dict->file_size <= dict->data_offset || dict->file_size > MOSDICT_MAX_FILE) {
        return false;
    }
    if (dict->data_offset >= dict->file_size) {
        return false;
    }

    if (!ReadAt(dict, block_table, g_blocks, dict->block_count * 8u)) {
        return false;
    }
    for (i = 0; i < (int)dict->block_count; ++i) {
        if (g_blocks[i].index_offset < dict->index_offset ||
            g_blocks[i].index_offset >= dict->data_offset) {
            return false;
        }
        if (i > 0) {
            if (g_blocks[i].index_offset <= g_blocks[i - 1].index_offset) {
                return false;
            }
            if (g_blocks[i].key < g_blocks[i - 1].key) {
                return false;
            }
        }
    }
    if (g_blocks[0].index_offset != dict->index_offset) {
        return false;
    }
    return true;
}

static void Reset(dict_offline_t* dict) {
    dict->open = false;
    dict->source = DICT_OFFLINE_NONE;
    dict->format_source = 0;
    dict->count = 0;
    dict->block_count = 0;
    dict->stride = 0;
    dict->index_offset = 0;
    dict->data_offset = 0;
    dict->file_size = 0;
    dict->shared = false;
    dict->file = NULL;
    dict->path = NULL;
    dict->sd_invalid = false;
    dict->seed_invalid = false;
}

void dict_mosdict_close(dict_offline_t* dict) {
    if (dict == NULL) {
        return;
    }
    if (dict->file != NULL && g_api != NULL && g_api->file_close != NULL) {
        g_api->file_close(g_host, dict->file);
    }
    Reset(dict);
}

static bool TryShared(dict_offline_t* dict, const char* path) {
    uint8_t header[MOSDICT_HEADER];
    dict->shared = true;
    dict->file = NULL;
    dict->path = path;
    if (!ReadAt(dict, 0, header, sizeof(header))) {
        return false;
    }
    if (!HeaderValid(dict, header)) {
        dict->sd_invalid = true;
        return false;
    }
    return true;
}

static bool TrySeed(dict_offline_t* dict, const char* path) {
    uint8_t header[MOSDICT_HEADER];
    void* file;
    if (g_api == NULL || g_api->file_open == NULL) {
        return false;
    }
    file = g_api->file_open(g_host, path, MOS_FILE_READ);
    if (file == NULL) {
        return false;
    }
    dict->shared = false;
    dict->file = file;
    dict->path = path;
    if (!ReadAt(dict, 0, header, sizeof(header)) || !HeaderValid(dict, header)) {
        dict->seed_invalid = true;
        g_api->file_close(g_host, file);
        dict->file = NULL;
        return false;
    }
    return true;
}

bool dict_mosdict_open(dict_offline_t* dict) {
    int i;
    if (dict == NULL) {
        return false;
    }
    if (dict->open) {
        dict_mosdict_close(dict);
    }
    Reset(dict);

    if (g_api != NULL && (g_api->caps & MOS_CAP_SHARED_FS) != 0 &&
        MOS_HAS_FIELD(g_api, shared_read_at) && g_api->shared_read_at != NULL) {
        for (i = 0; i < (int)(sizeof(kSharedPaths) / sizeof(kSharedPaths[0])); ++i) {
            if (TryShared(dict, kSharedPaths[i])) {
                dict->open = true;
                dict->source = DICT_OFFLINE_SD;
                return true;
            }
            if (dict->sd_invalid) {
                break; /* a present but invalid file: do not try more names */
            }
        }
    }
    if (g_api != NULL && (g_api->caps & MOS_CAP_STORAGE) != 0) {
        for (i = 0; i < (int)(sizeof(kSeedPaths) / sizeof(kSeedPaths[0])); ++i) {
            if (TrySeed(dict, kSeedPaths[i])) {
                dict->open = true;
                dict->source = DICT_OFFLINE_SEED;
                return true;
            }
        }
    }
    return false;
}

static bool ReadEntry(dict_offline_t* dict, uint32_t record_offset, const char* word,
                      dict_result_t* out) {
    uint8_t header[12];
    uint32_t codec;
    uint32_t raw_len;
    uint32_t data_len;
    const uint8_t* payload;
    int payload_len;

    if (record_offset > dict->file_size || dict->file_size - record_offset < 12u) {
        return false;
    }
    if (!ReadAt(dict, record_offset, header, sizeof(header))) {
        return false;
    }
    codec = Le16(header);
    raw_len = Le32(header + 4);
    data_len = Le32(header + 8);
    if (codec > 1 || raw_len == 0 || raw_len > DICT_OFFLINE_RAW_CAP ||
        data_len > DICT_OFFLINE_DATA_CAP) {
        return false;
    }
    if (record_offset + 12u + data_len > dict->file_size) {
        return false;
    }
    if (!ReadAt(dict, record_offset + 12u, g_data, data_len)) {
        return false;
    }
    if (codec == 0) {
        if (data_len != raw_len) {
            return false;
        }
        payload = g_data;
        payload_len = (int)data_len;
    } else {
        int n = dict_inflate(g_data, (int)data_len, g_raw, (int)raw_len);
        if (n != (int)raw_len) {
            return false;
        }
        payload = g_raw;
        payload_len = n;
    }
    return dict_serial_decode(payload, payload_len, word, out);
}

static bool ScanBuffer(dict_offline_t* dict, const uint8_t* buf, uint32_t len, uint32_t entries,
                       const char* word, dict_result_t* out) {
    const uint8_t* p = buf;
    const uint8_t* end = buf + len;
    char prev[64];
    int prev_len = 0;
    uint32_t n;

    prev[0] = '\0';
    for (n = 0; n < entries; ++n) {
        uint8_t shared;
        uint8_t suffix_len;
        uint32_t record_offset;
        if (p + 6 > end) {
            break;
        }
        shared = p[0];
        suffix_len = p[1];
        record_offset = Le32(p + 2);
        p += 6;
        if (shared > prev_len || shared + suffix_len >= (int)sizeof(prev) ||
            (uint32_t)(end - p) < suffix_len) {
            break;
        }
        {
            uint8_t i;
            for (i = 0; i < suffix_len; ++i) {
                prev[shared + i] = (char)p[i];
            }
        }
        prev[shared + suffix_len] = '\0';
        prev_len = shared + suffix_len;
        p += suffix_len;
        if (dict_eq(prev, word)) {
            return ReadEntry(dict, record_offset, word, out);
        }
    }
    return false;
}

static bool ScanStream(dict_offline_t* dict, uint32_t at, uint32_t end, uint32_t entries,
                       const char* word, dict_result_t* out) {
    char prev[64];
    int prev_len = 0;
    uint32_t n;

    prev[0] = '\0';
    for (n = 0; n < entries && at + 6 <= end; ++n) {
        uint8_t header[6];
        uint8_t suffix_len;
        uint8_t shared;
        uint32_t record_offset;
        char suffix[64];
        uint8_t i;
        if (!ReadAt(dict, at, header, 6)) {
            break;
        }
        shared = header[0];
        suffix_len = header[1];
        record_offset = Le32(header + 2);
        at += 6;
        if (shared > prev_len || shared + suffix_len >= (int)sizeof(prev) || at + suffix_len > end) {
            break;
        }
        if (!ReadAt(dict, at, suffix, suffix_len)) {
            break;
        }
        at += suffix_len;
        for (i = 0; i < suffix_len; ++i) {
            prev[shared + i] = suffix[i];
        }
        prev[shared + suffix_len] = '\0';
        prev_len = shared + suffix_len;
        if (dict_eq(prev, word)) {
            return ReadEntry(dict, record_offset, word, out);
        }
    }
    return false;
}

static bool ScanBlock(dict_offline_t* dict, uint32_t block, const char* word,
                      dict_result_t* out) {
    uint32_t first = block * dict->stride;
    uint32_t entries = dict->count - first;
    uint32_t start = g_blocks[block].index_offset;
    uint32_t end = (block + 1 < dict->block_count) ? g_blocks[block + 1].index_offset
                                                  : dict->data_offset;
    uint32_t len;

    if (entries > dict->stride) {
        entries = dict->stride;
    }
    if (end <= start) {
        return false;
    }
    len = end - start;
    if (len <= DICT_BLOCK_INDEX_CAP) {
        if (!ReadAt(dict, start, g_block_index, len)) {
            return false;
        }
        return ScanBuffer(dict, g_block_index, len, entries, word, out);
    }
    return ScanStream(dict, start, end, entries, word, out);
}

static uint32_t QueryKey(const char* word) {
    uint32_t key = 0;
    int i;
    for (i = 0; i < 4; ++i) {
        uint8_t c = (word != NULL && word[i] != '\0') ? (uint8_t)word[i] : 0;
        key |= (uint32_t)c << (24 - 8 * i);
    }
    return key;
}

bool dict_mosdict_lookup(dict_offline_t* dict, const char* word, dict_result_t* out) {
    uint32_t key;
    uint32_t lo = 0;
    uint32_t hi;
    uint32_t start;
    uint32_t i;

    if (dict == NULL || !dict->open || word == NULL || word[0] == '\0' || out == NULL) {
        return false;
    }
    key = QueryKey(word);
    hi = dict->block_count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (g_blocks[mid].key < key) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    start = lo;
    if (lo == 0) {
        start = 0;
    } else if (lo >= dict->block_count) {
        start = dict->block_count - 1;
    } else {
        /* A 4-byte key collision means the word can be in the previous block
         * even when lower_bound points at the next one, so scan both. */
        start = lo - 1;
    }
    for (i = start; i < dict->block_count; ++i) {
        if (i > start && g_blocks[i].key > key) {
            break;
        }
        if (ScanBlock(dict, i, word, out)) {
            return true;
        }
    }
    return false;
}

const char* dict_mosdict_source_label(const dict_offline_t* dict) {
    if (dict == NULL) {
        return "none";
    }
    if (dict->source == DICT_OFFLINE_SD) {
        return "SD full";
    }
    if (dict->source == DICT_OFFLINE_SEED) {
        return "bundled seed";
    }
    return "not installed";
}

const char* dict_mosdict_attribution(const dict_offline_t* dict) {
    if (dict == NULL) {
        return "";
    }
    if (dict->format_source == 2) {
        return "Wiktionary (CC BY-SA 3.0)";
    }
    if (dict->format_source == 1) {
        return "WordNet 3.1";
    }
    return "";
}
