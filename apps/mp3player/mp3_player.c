/*
 * mp3player — the audio boundary. Every field is checked separately: a host may
 * have playback but no seek, no volume, no route or no status query, and the app
 * must still run. The ABI is append-only, so MOS_HAS_FIELD plus a non-NULL
 * pointer is the whole contract.
 */
#include "mp3_player.h"

/* MOS_HAS_FIELD must be checked first: an older host's table is shorter, so
 * reading the pointer before the size check is out of bounds. */
#define HAS(api, field) \
    ((api) != NULL && MOS_HAS_FIELD((api), field) && (api)->field != NULL)

void mp3_audio_probe(mp3_audio_t* out, const struct mos_api* api) {
    bool session_cap;
    if (out == NULL) {
        return;
    }
    out->available = false;
    out->has_play = false;
    out->has_pause = false;
    out->has_resume = false;
    out->has_stop = false;
    out->has_seek = false;
    out->has_volume = false;
    out->has_route = false;
    out->has_info = false;
    out->has_session_play = false;
    out->has_session_info = false;
    out->has_restore = false;
    out->has_session = false;
    out->has_next = false;
    out->has_prev = false;
    out->has_queue_set = false;
    out->has_queue_start = false;
    out->has_queue_info = false;
    out->has_queue = false;
    out->reason = "the audio service is not available";

    if (api == NULL) {
        out->reason = "the app ABI is missing";
        return;
    }
    if ((api->caps & MOS_CAP_AUDIO) == 0) {
        out->reason = "this build has no audio hardware";
        return;
    }
    /* Check the legacy group first: an older table is shorter, so every field
     * read goes through MOS_HAS_FIELD. The session fields are appended after
     * it and gated by their own capability bit. */
    out->has_play = HAS(api, audio_play);
    out->has_pause = HAS(api, audio_pause);
    out->has_resume = HAS(api, audio_resume);
    out->has_stop = HAS(api, audio_stop);
    out->has_seek = HAS(api, audio_seek_ms);
    out->has_volume = HAS(api, audio_volume);
    out->has_route = HAS(api, audio_route);
    out->has_info = HAS(api, audio_info);
    session_cap = (api->caps & MOS_CAP_AUDIO_SESSION) != 0;
    if (session_cap) {
        out->has_session_play = HAS(api, audio_play_session);
        out->has_session_info = HAS(api, audio_session_info);
        out->has_restore = HAS(api, audio_restore_music);
        out->has_next = HAS(api, audio_next);
        out->has_prev = HAS(api, audio_prev);
        out->has_session = out->has_session_play && out->has_session_info;
    }
    if (session_cap && (api->caps & MOS_CAP_AUDIO_QUEUE) != 0) {
        out->has_queue_set = HAS(api, audio_queue_set);
        out->has_queue_start = HAS(api, audio_queue_start);
        out->has_queue_info = HAS(api, audio_queue_info);
        out->has_queue = out->has_queue_set && out->has_queue_start && out->has_queue_info &&
                         out->has_next && out->has_prev;
    }
    out->available = out->has_play || out->has_session;
    if (!out->available) {
        if (!MOS_HAS_FIELD(api, audio_play) && !MOS_HAS_FIELD(api, audio_play_session)) {
            out->reason = "this firmware predates the audio API (ABI 2.3)";
        } else {
            out->reason = "the audio service is not running (audio_play is NULL)";
        }
        return;
    }
    out->reason = "";
}

int32_t mp3_audio_play(const struct mos_api* api, void* host, const char* path) {
    if (!HAS(api, audio_play) || path == NULL || path[0] == '\0') {
        return MOS_ERR_UNSUPPORTED;
    }
    return api->audio_play(host, path, 0);
}

int32_t mp3_audio_pause(const struct mos_api* api, void* host) {
    if (!HAS(api, audio_pause)) {
        return MOS_ERR_UNSUPPORTED;
    }
    return api->audio_pause(host);
}

int32_t mp3_audio_resume(const struct mos_api* api, void* host) {
    if (!HAS(api, audio_resume)) {
        return MOS_ERR_UNSUPPORTED;
    }
    return api->audio_resume(host);
}

int32_t mp3_audio_stop(const struct mos_api* api, void* host) {
    if (!HAS(api, audio_stop)) {
        return MOS_ERR_UNSUPPORTED;
    }
    return api->audio_stop(host);
}

int32_t mp3_audio_seek(const struct mos_api* api, void* host, uint32_t position_ms) {
    if (!HAS(api, audio_seek_ms)) {
        return MOS_ERR_UNSUPPORTED;
    }
    return api->audio_seek_ms(host, position_ms);
}

int32_t mp3_audio_volume(const struct mos_api* api, void* host, int32_t percent) {
    if (!HAS(api, audio_volume)) {
        return MOS_ERR_UNSUPPORTED;
    }
    if (percent < 0) {
        percent = 0;
    } else if (percent > 100) {
        percent = 100;
    }
    return api->audio_volume(host, percent);
}

int32_t mp3_audio_route(const struct mos_api* api, void* host, uint32_t route) {
    if (!HAS(api, audio_route)) {
        return MOS_ERR_UNSUPPORTED;
    }
    return api->audio_route(host, route);
}

bool mp3_audio_info(const struct mos_api* api, void* host, mp3_snapshot_t* out) {
    mos_audio_info_t info;
    if (out == NULL) {
        return false;
    }
    out->valid = false;
    if (!HAS(api, audio_info)) {
        return false;
    }
    {
        char* bytes = (char*)&info;
        int32_t n = (int32_t)sizeof(info);
        for (int32_t i = 0; i < n; ++i) {
            bytes[i] = 0;
        }
    }
    if (api->audio_info(host, &info) != MOS_OK) {
        return false;
    }
    out->valid = true;
    out->state = info.state;
    out->position_ms = info.position_ms;
    out->duration_ms = info.duration_ms;
    out->route = info.route;
    out->volume = info.volume;
    return true;
}

static void CopyText(char* dst, int32_t cap, const char* src) {
    int32_t i = 0;
    if (dst == NULL || cap <= 0) {
        return;
    }
    if (src != NULL) {
        while (src[i] != '\0' && i + 1 < cap) {
            dst[i] = src[i];
            ++i;
        }
    }
    dst[i] = '\0';
}

static void ZeroBytes(void* ptr, int32_t size) {
    char* bytes = (char*)ptr;
    for (int32_t i = 0; i < size; ++i) {
        bytes[i] = 0;
    }
}

int32_t mp3_audio_session_play(const struct mos_api* api, void* host, const char* path,
                               const char* title, uint32_t source, uint32_t flags) {
    if ((api == NULL) || ((api->caps & MOS_CAP_AUDIO_SESSION) == 0) ||
        !HAS(api, audio_play_session) || path == NULL || path[0] == '\0') {
        return MOS_ERR_UNSUPPORTED;
    }
    return api->audio_play_session(host, path, title, source, flags);
}

bool mp3_audio_session_info(const struct mos_api* api, void* host, mp3_session_t* out) {
    mos_audio_session_t info;
    if (out == NULL) {
        return false;
    }
    ZeroBytes(out, (int32_t)sizeof(*out));
    if ((api == NULL) || ((api->caps & MOS_CAP_AUDIO_SESSION) == 0) || !HAS(api, audio_session_info)) {
        return false;
    }
    ZeroBytes(&info, (int32_t)sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    info.version = MOS_AUDIO_SESSION_VERSION;
    if (api->audio_session_info(host, &info, (uint32_t)sizeof(info)) != MOS_OK) {
        return false;
    }
    out->revision = info.revision;
    out->source = info.source;
    out->state = info.state;
    out->route = info.route;
    out->volume = info.volume;
    out->position_ms = info.position_ms;
    out->duration_ms = info.duration_ms;
    out->interruptions = info.interruptions;
    out->flags = info.flags;
    CopyText(out->title, (int32_t)sizeof(out->title), info.title);
    CopyText(out->path, (int32_t)sizeof(out->path), info.path);
    CopyText(out->error, (int32_t)sizeof(out->error), info.error);
    return true;
}

int32_t mp3_audio_restore_music(const struct mos_api* api, void* host) {
    if ((api == NULL) || ((api->caps & MOS_CAP_AUDIO_SESSION) == 0) || !HAS(api, audio_restore_music)) {
        return MOS_ERR_UNSUPPORTED;
    }
    return api->audio_restore_music(host);
}

static bool QueueCaps(const struct mos_api* api) {
    return api != NULL && (api->caps & (MOS_CAP_AUDIO | MOS_CAP_AUDIO_SESSION |
                                        MOS_CAP_AUDIO_QUEUE)) ==
                               (MOS_CAP_AUDIO | MOS_CAP_AUDIO_SESSION | MOS_CAP_AUDIO_QUEUE);
}

int32_t mp3_audio_queue_set(const struct mos_api* api, void* host,
                            const mos_audio_queue_t* queue, uint32_t queue_size,
                            uint32_t source) {
    if (!QueueCaps(api) || !HAS(api, audio_queue_set) || queue == NULL ||
        queue_size < (uint32_t)sizeof(*queue)) {
        return MOS_ERR_UNSUPPORTED;
    }
    return api->audio_queue_set(host, queue, queue_size, source, 0);
}

int32_t mp3_audio_queue_start(const struct mos_api* api, void* host, uint32_t source,
                              uint32_t index) {
    if (!QueueCaps(api) || !HAS(api, audio_queue_start)) {
        return MOS_ERR_UNSUPPORTED;
    }
    return api->audio_queue_start(host, source, index);
}

bool mp3_audio_queue_info(const struct mos_api* api, void* host, mp3_queue_info_t* out) {
    mos_audio_queue_info_t info;
    if (out == NULL) {
        return false;
    }
    ZeroBytes(out, (int32_t)sizeof(*out));
    if (!QueueCaps(api) || !HAS(api, audio_queue_info)) {
        return false;
    }
    ZeroBytes(&info, (int32_t)sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    info.version = MOS_AUDIO_QUEUE_VERSION;
    if (api->audio_queue_info(host, &info, (uint32_t)sizeof(info)) != MOS_OK) {
        return false;
    }
    if (info.version != MOS_AUDIO_QUEUE_VERSION ||
        info.count > MOS_AUDIO_QUEUE_MAX_ENTRIES ||
        (info.count > 0 && info.index >= info.count)) {
        return false;
    }
    out->source = info.source;
    out->count = info.count;
    out->index = info.count > 0 ? info.index : 0;
    out->valid = true;
    return true;
}

int32_t mp3_audio_next(const struct mos_api* api, void* host) {
    if (!QueueCaps(api) || !HAS(api, audio_next)) {
        return MOS_ERR_UNSUPPORTED;
    }
    return api->audio_next(host);
}

int32_t mp3_audio_prev(const struct mos_api* api, void* host) {
    if (!QueueCaps(api) || !HAS(api, audio_prev)) {
        return MOS_ERR_UNSUPPORTED;
    }
    return api->audio_prev(host);
}

const char* mp3_audio_error_text(int32_t rc) {
    switch (rc) {
        case MOS_OK:
            return "";
        case MOS_ERR_INVALID:
            return "The audio request was invalid.";
        case MOS_ERR_NOMEM:
            return "Not enough memory to open the track.";
        case MOS_ERR_UNSUPPORTED:
            return "This firmware cannot play audio.";
        case MOS_ERR_DENIED:
            return "The app was not granted the audio permission.";
        case MOS_ERR_IO:
            return "The file could not be read from the card.";
        case MOS_ERR_BUSY:
            return "The audio service is busy.";
        case MOS_ERR_TIMEOUT:
            return "The audio service did not answer.";
        default:
            return "The audio service reported an error.";
    }
}
