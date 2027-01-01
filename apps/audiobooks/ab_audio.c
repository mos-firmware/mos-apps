/* Every appended field is checked with MOS_HAS_FIELD, its capability bit and a
 * non-NULL pointer before the first call (old/short host tables degrade). */
#include <string.h>

#include "ab_audio.h"

void ab_audio_detect(const struct mos_api* api, AbAudioCaps* caps) {
    memset(caps, 0, sizeof(*caps));
    if (api == NULL) {
        return;
    }
    caps->audio = (api->caps & MOS_CAP_AUDIO) != 0 && api->audio_play != NULL &&
                  api->audio_pause != NULL && api->audio_resume != NULL &&
                  api->audio_stop != NULL;
    caps->seek = caps->audio && api->audio_seek_ms != NULL;
    caps->route = caps->audio && api->audio_route != NULL;
    caps->volume = caps->audio && api->audio_volume != NULL;
    caps->info = caps->audio && api->audio_info != NULL;
    caps->session = caps->audio && (api->caps & MOS_CAP_AUDIO_SESSION) != 0 &&
                    MOS_HAS_FIELD(api, audio_play_session) &&
                    MOS_HAS_FIELD(api, audio_session_info) &&
                    api->audio_play_session != NULL && api->audio_session_info != NULL &&
                    api->audio_pause != NULL && api->audio_resume != NULL &&
                    api->audio_stop != NULL;
    caps->queue = caps->session && (api->caps & MOS_CAP_AUDIO_QUEUE) != 0 &&
                  MOS_HAS_FIELD(api, audio_queue_set) &&
                  MOS_HAS_FIELD(api, audio_queue_start) &&
                  MOS_HAS_FIELD(api, audio_queue_info) &&
                  MOS_HAS_FIELD(api, audio_next) && MOS_HAS_FIELD(api, audio_prev) &&
                  api->audio_queue_set != NULL && api->audio_queue_start != NULL &&
                  api->audio_queue_info != NULL && api->audio_next != NULL &&
                  api->audio_prev != NULL;
    caps->restore_music = caps->session && MOS_HAS_FIELD(api, audio_restore_music) &&
                          api->audio_restore_music != NULL;
    caps->reading = (api->caps & MOS_CAP_READING_CONTEXT) != 0 &&
                    MOS_HAS_FIELD(api, reading_context_get) &&
                    api->reading_context_get != NULL;
    caps->tasks = (api->caps & MOS_CAP_TASKS) != 0 && api->task_spawn != NULL &&
                  api->sleep_ms != NULL;
}

mos_result_t ab_audio_session_snapshot(const struct mos_api* api, const AbAudioCaps* caps,
                                       mos_audio_session_t* out) {
    if (out == NULL) {
        return MOS_ERR_INVALID;
    }
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(*out);
    out->version = MOS_AUDIO_SESSION_VERSION;
    if (api == NULL || caps == NULL || !caps->session) {
        return MOS_ERR_UNSUPPORTED;
    }
    return api->audio_session_info(api->host_context, out, (uint32_t)sizeof(*out));
}

mos_result_t ab_audio_legacy_snapshot(const struct mos_api* api, const AbAudioCaps* caps,
                                      mos_audio_info_t* out) {
    if (out == NULL) {
        return MOS_ERR_INVALID;
    }
    memset(out, 0, sizeof(*out));
    if (api == NULL || caps == NULL || !caps->info) {
        return MOS_ERR_UNSUPPORTED;
    }
    return api->audio_info(api->host_context, out);
}

mos_result_t ab_audio_queue_snapshot(const struct mos_api* api, const AbAudioCaps* caps,
                                     mos_audio_queue_info_t* out) {
    if (out == NULL) {
        return MOS_ERR_INVALID;
    }
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(*out);
    out->version = MOS_AUDIO_QUEUE_VERSION;
    if (api == NULL || caps == NULL || !caps->queue) {
        return MOS_ERR_UNSUPPORTED;
    }
    return api->audio_queue_info(api->host_context, out, (uint32_t)sizeof(*out));
}

bool ab_audio_reading_snapshot(const struct mos_api* api, const AbAudioCaps* caps,
                               mos_reading_context_t* out) {
    if (out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(*out);
    out->version = MOS_READING_CONTEXT_VERSION;
    if (api == NULL || caps == NULL || !caps->reading) {
        return false;
    }
    return api->reading_context_get(api->host_context, out, (uint32_t)sizeof(*out)) == MOS_OK;
}
