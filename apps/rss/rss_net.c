/* rss_net.c - one request at a time, no retries, no background work. */
#include "rss_net.h"

#include "rss_types.h"
#include "rss_util.h"

typedef struct {
    char* buf;
    int cap;
    int len;
    bool truncated;
} Sink;

static void SinkChunk(void* ctx, const uint8_t* data, uint32_t len) {
    Sink* s = (Sink*)ctx;
    if (s == NULL || data == NULL || len == 0) {
        return;
    }
    int room = s->cap - 1 - s->len;
    if (room < 0) {
        room = 0;
    }
    int take = (int)len < room ? (int)len : room;
    for (int i = 0; i < take; ++i) {
        s->buf[s->len + i] = (char)data[i];
    }
    s->len += take;
    s->buf[s->len] = '\0';
    if ((uint32_t)take < len) {
        s->truncated = true;
    }
}

int rss_http_get(const struct mos_api* A, void* H, const char* url, int kind, char* buf, int cap,
                 int* body_len, int32_t* status_out, bool* truncated) {
    if (body_len != NULL) {
        *body_len = 0;
    }
    if (status_out != NULL) {
        *status_out = 0;
    }
    if (truncated != NULL) {
        *truncated = false;
    }
    if (buf == NULL || cap <= 1) {
        return MOS_ERR_INVALID;
    }
    buf[0] = '\0';
    if (A == NULL || url == NULL || url[0] == '\0') {
        return MOS_ERR_INVALID;
    }
    Sink sink = {buf, cap, 0, false};
    char headers[256];
    int n = 0;
    n = ru_append(headers, (int)sizeof(headers), n, "User-Agent: " RSS_UA "\n");
    n = ru_append(headers, (int)sizeof(headers), n,
                  kind == RSS_GET_FEED
                      ? "Accept: application/rss+xml, application/atom+xml, application/xml, text/xml;q=0.9, */*;q=0.5\n"
                      : "Accept: text/html, application/xhtml+xml;q=0.9, text/plain;q=0.8\n");
    (void)ru_append(headers, (int)sizeof(headers), n, "Accept-Encoding: identity\n");

    int rc;
    if (MOS_HAS_FIELD(A, http_request_ex) && A->http_request_ex != NULL) {
        int32_t status = 0;
        int32_t transport = A->http_request_ex(H, "GET", url, headers, NULL, 0, RSS_TIMEOUT_MS, &status,
                                               SinkChunk, &sink);
        if (status_out != NULL) {
            *status_out = status;
        }
        if (transport < 0) {
            rc = (int)transport;
        } else if (status >= 100) {
            rc = (status >= 200 && status < 300) ? 0 : (int)status;
        } else {
            rc = 0; /* transport fine, host did not say */
        }
    } else if (A->http_request != NULL) {
        int32_t transport = A->http_request(H, "GET", url, headers, NULL, 0, SinkChunk, &sink);
        if (transport < 0) {
            rc = (int)transport;
        } else if (transport >= 100) {
            rc = (transport >= 200 && transport < 300) ? 0 : (int)transport;
        } else {
            rc = 0;
        }
    } else {
        rc = MOS_ERR_UNSUPPORTED;
    }

    if (body_len != NULL) {
        *body_len = sink.len;
    }
    if (truncated != NULL) {
        *truncated = sink.truncated;
    }
    return rc;
}

void rss_http_reason(int rc, char* out, int cap) {
    if (out == NULL || cap <= 0) {
        return;
    }
    out[0] = '\0';
    if (rc == 0) {
        ru_copy(out, cap, "ok");
        return;
    }
    if (rc > 0) {
        int n = ru_append(out, cap, 0, "HTTP ");
        n = ru_append_int(out, cap, n, rc);
        if (rc == 401 || rc == 403) {
            (void)ru_append(out, cap, n, " - access denied");
        } else if (rc == 404) {
            (void)ru_append(out, cap, n, " - not found");
        } else if (rc == 429) {
            (void)ru_append(out, cap, n, " - rate limited");
        } else if (rc >= 500) {
            (void)ru_append(out, cap, n, " - server error");
        }
        return;
    }
    switch (rc) {
        case MOS_ERR_TIMEOUT:
            ru_copy(out, cap, "timed out");
            break;
        case MOS_ERR_UNSUPPORTED:
            ru_copy(out, cap, "networking unavailable");
            break;
        case MOS_ERR_DENIED:
            ru_copy(out, cap, "network denied");
            break;
        case MOS_ERR_IO:
            ru_copy(out, cap, "network error");
            break;
        case MOS_ERR_NOMEM:
            ru_copy(out, cap, "out of memory");
            break;
        case MOS_ERR_BUSY:
            ru_copy(out, cap, "host busy");
            break;
        default:
            ru_copy(out, cap, "no response");
            break;
    }
}
