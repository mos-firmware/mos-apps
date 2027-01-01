/* Feature-checked public audio/session/queue/reading-context access. */
#pragma once

#include <stdbool.h>

#include "mos_api.h"

typedef struct {
    bool audio;         /* base audio group + MOS_CAP_AUDIO */
    bool seek;
    bool route;
    bool volume;
    bool info;
    bool session;       /* audio + MOS_CAP_AUDIO_SESSION + play_session/session_info */
    bool queue;         /* session + MOS_CAP_AUDIO_QUEUE + queue/next/prev fields */
    bool restore_music;
    bool reading;       /* MOS_CAP_READING_CONTEXT + reading_context_get */
    bool tasks;         /* task_spawn + sleep_ms for the coalesced ticker */
} AbAudioCaps;

void ab_audio_detect(const struct mos_api* api, AbAudioCaps* caps);
mos_result_t ab_audio_session_snapshot(const struct mos_api* api, const AbAudioCaps* caps,
                                       mos_audio_session_t* out);
mos_result_t ab_audio_legacy_snapshot(const struct mos_api* api, const AbAudioCaps* caps,
                                      mos_audio_info_t* out);
mos_result_t ab_audio_queue_snapshot(const struct mos_api* api, const AbAudioCaps* caps,
                                     mos_audio_queue_info_t* out);
bool ab_audio_reading_snapshot(const struct mos_api* api, const AbAudioCaps* caps,
                               mos_reading_context_t* out);
