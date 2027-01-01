#pragma once
/* HTTP access for the dictionary. */
#include <stdbool.h>
#include <stdint.h>

#include "mos_api.h"

typedef struct {
    char* buf;
    int cap;
    int len;
    bool overflow;
} dict_sink_t;

void dict_sink_init(dict_sink_t* sink, char* buf, int cap);

/* GET https://api.dictionaryapi.dev/api/v2/entries/en/<word>.
 * Returns an HTTP status (>= 100) or a negative MOS_ERR_* code. No key is
 * needed. The body is collected into sink (NUL-terminated, truncation flagged).
 *
 * The `headers` string format ("Name: value\n" per line) is an assumption:
 * mos_api.h does not document it, but both the host harness and the ABI 2.1
 * note in apps/opencode use that shape. */
int dict_http_lookup(const struct mos_api* api, const char* word, dict_sink_t* sink);

bool dict_has_network(const struct mos_api* api);
