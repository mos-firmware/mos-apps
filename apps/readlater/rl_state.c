/*
 * Read later — reading positions. See rl_state.h.
 *
 * Reads the whole file once per page turn (a few hundred bytes; turns are
 * human-paced) and rewrites it through positions.tmp + rename, so a power loss
 * never leaves a half-written file. The rewrite streams line by line: no large
 * stack buffers, which matters because this runs on the UI thread.
 */
#include "rl_state.h"

#include "rl_queue.h"
#include "rl_text.h"

#define RL_POS_MAX 8192

static char g_lines[RL_POS_MAX];

static bool LoadLines(const struct mos_api* api, void* host) {
    g_lines[0] = '\0';
    if (api->file_open == NULL) {
        return false;
    }
    void* file = api->file_open(host, RL_POS_PATH, MOS_FILE_READ);
    if (file == NULL) {
        return false;
    }
    int32_t n = api->file_read(host, file, g_lines, (uint32_t)sizeof(g_lines) - 1);
    api->file_close(host, file);
    if (n < 0) {
        n = 0;
    }
    g_lines[n] = '\0';
    return true;
}

/* True when the line starting at `at` names `name` in its first field. */
static bool LineNames(int32_t at, const char* name) {
    int32_t name_len = rl_strlen(name);
    int32_t tab = at;
    while (g_lines[tab] != '\0' && g_lines[tab] != '\t' && g_lines[tab] != '\n') {
        ++tab;
    }
    if (g_lines[tab] != '\t' || tab - at != name_len) {
        return false;
    }
    for (int32_t i = 0; i < name_len; ++i) {
        if (g_lines[at + i] != name[i]) {
            return false;
        }
    }
    return true;
}

static int32_t OffsetOfLine(int32_t at) {
    int32_t v = 0;
    while (g_lines[at] != '\0' && g_lines[at] != '\t' && g_lines[at] != '\n') {
        ++at;
    }
    if (g_lines[at] != '\t') {
        return 0;
    }
    ++at;
    while (g_lines[at] >= '0' && g_lines[at] <= '9') {
        v = v * 10 + (g_lines[at] - '0');
        ++at;
    }
    return v;
}

int32_t rl_pos_get(const struct mos_api* api, void* host, const char* name) {
    int32_t at = 0;
    if (api == NULL || name == NULL || name[0] == '\0') {
        return 0;
    }
    if (!LoadLines(api, host)) {
        return 0;
    }
    while (g_lines[at] != '\0') {
        if (LineNames(at, name)) {
            return OffsetOfLine(at);
        }
        while (g_lines[at] != '\0' && g_lines[at] != '\n') {
            ++at;
        }
        if (g_lines[at] == '\n') {
            ++at;
        }
    }
    return 0;
}

static bool HasEntry(const char* name) {
    int32_t at = 0;
    while (g_lines[at] != '\0') {
        if (LineNames(at, name)) {
            return true;
        }
        while (g_lines[at] != '\0' && g_lines[at] != '\n') {
            ++at;
        }
        if (g_lines[at] == '\n') {
            ++at;
        }
    }
    return false;
}

static int32_t Store(const struct mos_api* api, void* host, const char* skip_name,
                     const char* add_line) {
    if (api->dir_create != NULL && MOS_HAS_FIELD(api, dir_create)) {
        (void)api->dir_create(host, "state");
    }
    void* file = api->file_open(host, "state/positions.tmp",
                                MOS_FILE_WRITE | MOS_FILE_CREATE | MOS_FILE_TRUNCATE);
    if (file == NULL) {
        return MOS_ERR_IO;
    }

    int32_t at = 0;
    int32_t rc = MOS_OK;
    while (g_lines[at] != '\0') {
        int32_t start = at;
        while (g_lines[at] != '\0' && g_lines[at] != '\n') {
            ++at;
        }
        if (g_lines[at] == '\n') {
            ++at;
        }
        if (skip_name != NULL && LineNames(start, skip_name)) {
            continue;
        }
        int32_t len = at - start;
        if (api->file_write(host, file, g_lines + start, (uint32_t)len) != len) {
            rc = MOS_ERR_IO;
            break;
        }
    }
    if (rc == MOS_OK && add_line != NULL) {
        int32_t len = rl_strlen(add_line);
        if (api->file_write(host, file, add_line, (uint32_t)len) != len) {
            rc = MOS_ERR_IO;
        }
    }
    api->file_close(host, file);
    if (rc != MOS_OK) {
        if (api->file_remove != NULL) {
            (void)api->file_remove(host, "state/positions.tmp");
        }
        return rc;
    }
    if (api->file_rename == NULL) {
        return MOS_ERR_UNSUPPORTED;
    }
    rc = api->file_rename(host, "state/positions.tmp", RL_POS_PATH);
    if (rc != MOS_OK && api->file_remove != NULL) {
        (void)api->file_remove(host, "state/positions.tmp");
    }
    return rc;
}

int32_t rl_pos_set(const struct mos_api* api, void* host, const char* name, int32_t offset) {
    char line[RL_NAME_MAX + 24];
    if (api == NULL || name == NULL || name[0] == '\0' || api->file_open == NULL) {
        return MOS_ERR_INVALID;
    }
    if (offset < 0) {
        offset = 0;
    }
    LoadLines(api, host); /* missing file = no entries: fine */

    line[0] = '\0';
    rl_copy(line, (int32_t)sizeof(line), name);
    rl_append_ch(line, (int32_t)sizeof(line), '\t');
    rl_append_int(line, (int32_t)sizeof(line), offset);
    rl_append_ch(line, (int32_t)sizeof(line), '\n');
    return Store(api, host, name, line);
}

int32_t rl_pos_remove(const struct mos_api* api, void* host, const char* name) {
    if (api == NULL || name == NULL || name[0] == '\0') {
        return MOS_ERR_INVALID;
    }
    if (!LoadLines(api, host)) {
        return MOS_OK; /* no file, no entry */
    }
    if (!HasEntry(name)) {
        return MOS_OK;
    }
    return Store(api, host, name, NULL);
}
