#include "vault_state.h"

#include "vault_util.h"

#define V_RECENT_BUF 8192

static char g_buf[V_RECENT_BUF];
static char g_scratch[V_RECENT_MAX][V_PATH_MAX];

int32_t v_state_recent_load(const struct mos_api* api, void* host, char out[][V_PATH_MAX], int32_t cap) {
    int32_t count = 0;
    int32_t len = 0;
    if (api == NULL || out == NULL || cap <= 0 || api->file_open == NULL || api->file_read == NULL) {
        return 0;
    }
    void* file = api->file_open(host, V_RECENT_PATH, MOS_FILE_READ);
    if (file == NULL) {
        return 0;
    }
    while (len < (int32_t)sizeof(g_buf) - 1) {
        int32_t n = api->file_read(host, file, g_buf + len, (uint32_t)(sizeof(g_buf) - 1 - (uint32_t)len));
        if (n <= 0) {
            break;
        }
        len += n;
    }
    api->file_close(host, file);
    g_buf[len] = '\0';

    int32_t at = 0;
    while (at < len && count < cap) {
        int32_t end = at;
        int32_t n = 0;
        while (end < len && g_buf[end] != '\n') {
            ++end;
        }
        n = end - at;
        while (n > 0 && (g_buf[at + n - 1] == '\r' || g_buf[at + n - 1] == ' ')) {
            --n;
        }
        if (n > 0 && n < V_PATH_MAX) {
            char path[V_PATH_MAX];
            for (int32_t i = 0; i < n; ++i) {
                path[i] = g_buf[at + i];
            }
            path[n] = '\0';
            if (v_is_md_name(path)) {
                v_copy(out[count], V_PATH_MAX, path);
                ++count;
            }
        }
        at = end < len ? end + 1 : len;
    }
    return count;
}

bool v_state_recent_add(const struct mos_api* api, void* host, const char* path) {
    int32_t count;
    if (api == NULL || path == NULL || path[0] == '\0' || api->file_open == NULL || api->file_write == NULL) {
        return false;
    }
    count = v_state_recent_load(api, host, g_scratch, V_RECENT_MAX);
    if (api->dir_create != NULL && MOS_HAS_FIELD(api, dir_create)) {
        (void)api->dir_create(host, V_STATE_DIR);
    }
    void* file = api->file_open(host, "state/recent.tmp", MOS_FILE_WRITE | MOS_FILE_CREATE | MOS_FILE_TRUNCATE);
    if (file == NULL) {
        return false;
    }
    bool ok = true;
    int32_t n = v_len(path);
    if (api->file_write(host, file, path, (uint32_t)n) != n ||
        api->file_write(host, file, "\n", 1) != 1) {
        ok = false;
    }
    for (int32_t i = 0; i < count && ok; ++i) {
        if (v_ci_cmp(g_scratch[i], path) == 0) {
            continue;
        }
        n = v_len(g_scratch[i]);
        if (api->file_write(host, file, g_scratch[i], (uint32_t)n) != n ||
            api->file_write(host, file, "\n", 1) != 1) {
            ok = false;
        }
    }
    api->file_close(host, file);
    if (!ok) {
        if (api->file_remove != NULL) {
            (void)api->file_remove(host, "state/recent.tmp");
        }
        return false;
    }
    /* USER-AREA-CONTRACT 3: never remove the previous file to make a rename
     * succeed; keep it and report failure. */
    if (api->file_rename != NULL && api->file_rename(host, "state/recent.tmp", V_RECENT_PATH) == MOS_OK) {
        return true;
    }
    if (api->file_remove != NULL) {
        (void)api->file_remove(host, "state/recent.tmp");
    }
    return false;
}
