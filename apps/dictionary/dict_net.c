/* dict_net.c — one GET and a body sink.
 *
 * Prefers http_request_ex (status + timeout). Falls back to http_request on a
 * 2.0-shaped host, where a 0 return is treated as 200 (the harness convention
 * already used by apps/opencode).*/
#include "dict_net.h"

#include "dict_util.h"

#define DICT_TIMEOUT_MS 12000u
#define DICT_URL_CAP 256

bool dict_has_network(const struct mos_api* api) {
    if (api == NULL || (api->caps & MOS_CAP_NET) == 0) {
        return false;
    }
    return api->http_request != NULL ||
           (MOS_HAS_FIELD(api, http_request_ex) && api->http_request_ex != NULL);
}

void dict_sink_init(dict_sink_t* sink, char* buf, int cap) {
    sink->buf = buf;
    sink->cap = cap;
    sink->len = 0;
    sink->overflow = false;
    if (buf != NULL && cap > 0) {
        buf[0] = '\0';
    }
}

static void SinkChunk(void* ctx, const uint8_t* data, uint32_t len) {
    dict_sink_t* sink = (dict_sink_t*)ctx;
    uint32_t room;
    uint32_t take;
    uint32_t i;

    if (sink == NULL || data == NULL) {
        return;
    }
    room = (sink->len + 1 < sink->cap) ? (uint32_t)(sink->cap - 1 - sink->len) : 0u;
    take = (len < room) ? len : room;
    for (i = 0; i < take; ++i) {
        sink->buf[sink->len + (int)i] = (char)data[i];
    }
    sink->len += (int)take;
    sink->buf[sink->len] = '\0';
    if (take < len) {
        sink->overflow = true;
    }
}

static void AddHeader(char* headers, int cap, const char* name, const char* value) {
    dict_append(headers, cap, name);
    dict_append(headers, cap, ": ");
    dict_append(headers, cap, value);
    dict_append(headers, cap, "\n");
}

int dict_http_lookup(const struct mos_api* api, const char* word, dict_sink_t* sink) {
    static char url[DICT_URL_CAP];
    static char headers[192];
    uint32_t body_len = 0;

    dict_sink_init(sink, sink->buf, sink->cap);
    if (api == NULL || word == NULL || word[0] == '\0') {
        return MOS_ERR_INVALID;
    }
    if (!dict_has_network(api)) {
        return MOS_ERR_UNSUPPORTED;
    }
    dict_copy(url, (int)sizeof(url), "https://api.dictionaryapi.dev/api/v2/entries/en/");
    dict_append(url, (int)sizeof(url), word);
    dict_copy(headers, (int)sizeof(headers), "");
    AddHeader(headers, (int)sizeof(headers), "Accept", "application/json");
    AddHeader(headers, (int)sizeof(headers), "User-Agent", "mos-dictionary/0.1");

    if (MOS_HAS_FIELD(api, http_request_ex) && api->http_request_ex != NULL) {
        int32_t status = 0;
        int32_t transport = api->http_request_ex(api->host_context, "GET", url, headers, NULL,
                                                 body_len, DICT_TIMEOUT_MS, &status, SinkChunk,
                                                 sink);
        if (transport < 0) {
            return transport;
        }
        if (status >= 100) {
            return status;
        }
        return 200;
    }
    if (api->http_request != NULL) {
        int32_t rc = api->http_request(api->host_context, "GET", url, headers, NULL, body_len,
                                       SinkChunk, sink);
        if (rc == 0) {
            rc = 200;
        }
        return rc;
    }
    return MOS_ERR_UNSUPPORTED;
}
