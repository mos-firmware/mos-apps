/* dict_serial.c — the inflated payload of a mosdict entry.
 *
 * Payload layout (little-endian):
 *   u8 version (1)
 *   u8 meaning_count
 *   per meaning: u8 pos_len, pos bytes, u8 def_count,
 *                per def: u16 def_len, def bytes, u16 example_len, example bytes
 */
#include "dict_serial.h"

#include "dict_util.h"

static bool ReadU8(const uint8_t* data, int len, int* at, int* out) {
    if (*at + 1 > len) {
        return false;
    }
    *out = data[(*at)++];
    return true;
}

static bool ReadU16(const uint8_t* data, int len, int* at, int* out) {
    if (*at + 2 > len) {
        return false;
    }
    *out = (int)data[*at] | ((int)data[*at + 1] << 8);
    (*at) += 2;
    return true;
}

static bool CopyBytes(const uint8_t* data, int len, int* at, int n, char* out, int cap) {
    int i;
    if (n < 0 || *at + n > len || n >= cap) {
        return false;
    }
    for (i = 0; i < n; ++i) {
        out[i] = (char)data[*at + i];
    }
    out[n] = '\0';
    (*at) += n;
    return true;
}

bool dict_serial_decode(const uint8_t* data, int len, const char* headword, dict_result_t* out) {
    int at = 0;
    int version = 0;
    int meanings = 0;
    int m;

    if (out == NULL) {
        return false;
    }
    {
        unsigned i;
        for (i = 0; i < sizeof(*out); ++i) {
            ((char*)out)[i] = 0;
        }
    }
    if (data == NULL || len < 2 || !ReadU8(data, len, &at, &version) || version != 1) {
        return false;
    }
    if (!ReadU8(data, len, &at, &meanings) || meanings <= 0 || meanings > DICT_MAX_MEANINGS) {
        return false;
    }
    out->count = 1;
    dict_copy(out->entries[0].word, DICT_WORD_CAP, headword != NULL ? headword : "");
    for (m = 0; m < meanings; ++m) {
        dict_meaning_t* meaning = &out->entries[0].meanings[m];
        int pos_len;
        int defs;
        int d;

        if (!ReadU8(data, len, &at, &pos_len) || pos_len <= 0 || pos_len >= DICT_POS_CAP) {
            return false;
        }
        if (!CopyBytes(data, len, &at, pos_len, meaning->pos, DICT_POS_CAP)) {
            return false;
        }
        if (!ReadU8(data, len, &at, &defs) || defs <= 0 || defs > DICT_MAX_DEFS) {
            return false;
        }
        for (d = 0; d < defs; ++d) {
            int def_len;
            int ex_len;
            if (!ReadU16(data, len, &at, &def_len) || def_len <= 0 || def_len >= DICT_DEF_CAP) {
                return false;
            }
            if (!CopyBytes(data, len, &at, def_len, meaning->defs[d].text, DICT_DEF_CAP)) {
                return false;
            }
            if (!ReadU16(data, len, &at, &ex_len) || ex_len >= DICT_EXAMPLE_CAP) {
                return false;
            }
            if (!CopyBytes(data, len, &at, ex_len, meaning->defs[d].example, DICT_EXAMPLE_CAP)) {
                return false;
            }
        }
        meaning->def_count = defs;
    }
    out->entries[0].meaning_count = meanings;
    return true;
}
