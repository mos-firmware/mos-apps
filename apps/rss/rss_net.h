#pragma once
/* HTTP GET with a Mos User-Agent, streaming into a fixed buffer. */
#include <stdbool.h>
#include <stdint.h>

#include "mos_api.h"

enum {
    RSS_GET_FEED = 0,
    RSS_GET_PAGE = 1,
};

/* Returns 0 on a 2xx (or when the host does not report a status), a positive
 * HTTP status on an HTTP error, or a negative MOS_ERR_*. The body is always
 * NUL-terminated and *body_len receives the bytes stored. */
int rss_http_get(const struct mos_api* A, void* H, const char* url, int kind, char* buf, int cap,
                 int* body_len, int32_t* status_out, bool* truncated);

/* Human wording for the result of rss_http_get, for the per-feed error line. */
void rss_http_reason(int rc, char* out, int cap);
