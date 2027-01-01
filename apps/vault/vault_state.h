/*
 * Vault — device-local state that is NOT part of the vault: the notes opened
 * on this device (for the Recent list). Stored at state/recent.txt, outside
 * the user's folder, so copying vault/ to a PC stays clean.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "mos_api.h"
#include "vault.h"

/* Fills `out` (cap entries of V_PATH_MAX) newest first; returns the count. */
int32_t v_state_recent_load(const struct mos_api* api, void* host, char out[][V_PATH_MAX], int32_t cap);

/* Moves `path` to the front and rewrites the file. Returns false on I/O error. */
bool v_state_recent_add(const struct mos_api* api, void* host, const char* path);

/* ABI gap probe: the ABI has no file mtime, so Recent is "opened here", not
 * "modified". Kept as a compile-time note for v2 (editing will want both). */
#define V_STATE_RECENT_IS_OPENED "recent = opened on this device (no mtime in ABI 2.1)"
