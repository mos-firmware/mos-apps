/* mp3player — thin feature-checked wrapper around the ABI 2.3 legacy audio
 * group, the appended service-owned audio session (P1-03a) and its bounded
 * queue (P1-03c). */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "mp3_types.h"

/* Probes MOS_CAP_AUDIO, MOS_CAP_AUDIO_SESSION and every audio pointer used by
 * the app. Never calls an audio function; a host without the group leaves
 * `reason` set. */
void mp3_audio_probe(mp3_audio_t* out, const struct mos_api* api);

int32_t mp3_audio_play(const struct mos_api* api, void* host, const char* path);
int32_t mp3_audio_pause(const struct mos_api* api, void* host);
int32_t mp3_audio_resume(const struct mos_api* api, void* host);
int32_t mp3_audio_stop(const struct mos_api* api, void* host);
int32_t mp3_audio_seek(const struct mos_api* api, void* host, uint32_t position_ms);
int32_t mp3_audio_volume(const struct mos_api* api, void* host, int32_t percent);
int32_t mp3_audio_route(const struct mos_api* api, void* host, uint32_t route);

/* Fills `out`; false when this host has no audio_info or the call fails. */
bool mp3_audio_info(const struct mos_api* api, void* host, mp3_snapshot_t* out);

/* Service-owned session hooks (P1-03a). Each checks the capability, field
 * presence and non-NULL pointer. They never fall back silently: the caller
 * decides when a legacy host makes the session unavailable. */
int32_t mp3_audio_session_play(const struct mos_api* api, void* host, const char* path,
                               const char* title, uint32_t source, uint32_t flags);
bool mp3_audio_session_info(const struct mos_api* api, void* host, mp3_session_t* out);
int32_t mp3_audio_restore_music(const struct mos_api* api, void* host);

/* Service-owned queue hooks (P1-03c). Each checks the capabilities, field
 * presence and non-NULL pointer. A host without the complete queue contract
 * returns MOS_ERR_UNSUPPORTED / false; the caller keeps the open-album
 * fallback instead of pretending a queue exists. */
int32_t mp3_audio_queue_set(const struct mos_api* api, void* host,
                            const mos_audio_queue_t* queue, uint32_t queue_size,
                            uint32_t source);
int32_t mp3_audio_queue_start(const struct mos_api* api, void* host, uint32_t source,
                              uint32_t index);
bool mp3_audio_queue_info(const struct mos_api* api, void* host, mp3_queue_info_t* out);
int32_t mp3_audio_next(const struct mos_api* api, void* host);
int32_t mp3_audio_prev(const struct mos_api* api, void* host);

/* Human-readable text for a negative mos_result_t / audio return code. */
const char* mp3_audio_error_text(int32_t rc);
