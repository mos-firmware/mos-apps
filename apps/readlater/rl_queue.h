/*
 * Read later — the queue on disk.
 *
 * The inbox is a plain folder of .txt/.md files. Scanning reads each file's
 * header for the title/source/saved line and counts words while streaming, so
 * a 50-article queue never needs the articles in memory. Newest first is by
 * the file's `saved:` epoch, then by file name (the uploader prefixes UTC
 * timestamps, so plain names still sort newest first).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "mos_api.h"
#include "rl_text.h"

#define RL_MAX_ITEMS 64

#define RL_INBOX_DIR "inbox"
#define RL_ARCHIVE_DIR "archive"

typedef struct {
    char name[RL_NAME_MAX];
    char title[RL_TITLE_MAX];
    char source[RL_SOURCE_MAX];
    char host[RL_HOST_MAX];
    int64_t saved;
    int32_t bytes;
    int32_t words;
    int32_t minutes;
} rl_item_t;

typedef struct {
    rl_item_t items[RL_MAX_ITEMS];
    int32_t count;
    bool truncated;      /* more files than RL_MAX_ITEMS */
    int32_t error;       /* MOS_OK, MOS_ERR_IO (no inbox), other negative */
} rl_queue_t;

/* Scans inbox/ (relative to the app root), reads each header and estimates
 * reading time from the first chunk, then sorts newest first. Returns the
 * item count, or the negative error also stored in queue->error. */
int32_t rl_queue_load(const struct mos_api* api, void* host, rl_queue_t* queue);

/* The same scan over another app-relative directory. Used for the read-only
 * Done/archive ledger; file formats, ordering and limits are unchanged. */
int32_t rl_queue_load_dir(const struct mos_api* api, void* host, rl_queue_t* queue,
                          const char* dir);

/* Moves inbox/<name> to archive/<name> (creating archive/). Falls back to a
 * copy + remove when the host cannot rename across folders. */
int32_t rl_queue_done(const struct mos_api* api, void* host, const char* name);

/* Removes inbox/<name>. */
int32_t rl_queue_delete(const struct mos_api* api, void* host, const char* name);

/* dir + "/" + name, clamped. */
void rl_queue_path(char* out, int32_t cap, const char* dir, const char* name);
