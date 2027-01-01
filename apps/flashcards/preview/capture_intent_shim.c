/*
 * Preview-only Reader capture shim for apps/flashcards (not part of the
 * shipped app or package). The current desktop simulator exposes the app ABI
 * but offers no script command to route an inbound typed intent to a handler,
 * so this shim wraps the host API passed to the real app and supplies one
 * deterministic pending create-flashcard-draft request plus its take/finish
 * lifecycle. It does not model shell routing, Reader state or private data.
 *
 * Build with the real app sources:
 *   cc -shared -fPIC -O1 -I mos/sdk/include \
 *      apps/flashcards/preview/capture_intent_shim.c \
 *      apps/flashcards/fc_text.c apps/flashcards/fc_sched.c apps/flashcards/fc_store.c \
 *      -o /tmp/flashcards_capture.so
 * Run mos/sim/build/mos_sim --app /tmp/flashcards_capture.so --app-id flashcards
 *   --data <fresh> --size 684x1216 --script apps/flashcards/preview/flow-capture.script
 * (and flow-capture-landscape.script at 800x524).
 */
#include <stdio.h>
#include <string.h>

#define mos_app_main FlashcardsRealAppMain
#include "../app.c"
#undef mos_app_main

static struct mos_api s_preview_api;
static mos_intent_t s_preview_draft;
static bool s_preview_done;
static uint32_t s_preview_outcome;

static void PreviewInit(void) {
    memset(&s_preview_draft, 0, sizeof(s_preview_draft));
    s_preview_draft.struct_size = (uint32_t)sizeof(s_preview_draft);
    s_preview_draft.version = MOS_INTENT_VERSION;
    s_preview_draft.action = MOS_INTENT_CREATE_FLASHCARD;
    snprintf(s_preview_draft.word, sizeof(s_preview_draft.word), "serendipity");
    snprintf(s_preview_draft.definition, sizeof(s_preview_draft.definition),
             "finding something\ngood by chance");
    snprintf(s_preview_draft.deck, sizeof(s_preview_draft.deck), "reading");
    s_preview_done = false;
    s_preview_outcome = MOS_INTENT_OUTCOME_NONE;
}

static mos_result_t PreviewSubmit(void* h, const mos_intent_t* intent, uint32_t size,
                                  uint32_t* id_out) {
    (void)h;
    (void)intent;
    (void)size;
    (void)id_out;
    return MOS_ERR_UNSUPPORTED;
}

static mos_result_t PreviewStatus(void* h, mos_intent_result_t* out, uint32_t out_size) {
    (void)h;
    if (out == NULL || out_size < (uint32_t)sizeof(*out)) {
        return MOS_ERR_INVALID;
    }
    if (out->version != MOS_INTENT_VERSION) {
        return MOS_ERR_UNSUPPORTED;
    }
    if (out->struct_size != (uint32_t)sizeof(*out) || out->struct_size != out_size) {
        return MOS_ERR_INVALID;
    }
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(*out);
    out->version = MOS_INTENT_VERSION;
    out->request_id = 1;
    out->action = MOS_INTENT_CREATE_FLASHCARD;
    if (!s_preview_done) {
        out->state = MOS_INTENT_STATE_PENDING;
        out->outcome = MOS_INTENT_OUTCOME_NONE;
        snprintf(out->detail, sizeof(out->detail), "pending");
    } else {
        out->state = MOS_INTENT_STATE_DONE;
        out->outcome = s_preview_outcome;
        snprintf(out->detail, sizeof(out->detail), "%s",
                 s_preview_outcome == MOS_INTENT_OUTCOME_OK ? "Done" : "Cancelled");
    }
    return MOS_OK;
}

static mos_result_t PreviewTake(void* h, uint32_t request_id, mos_intent_t* out,
                                uint32_t out_size) {
    (void)h;
    if (out == NULL || out_size < (uint32_t)sizeof(*out)) {
        return MOS_ERR_INVALID;
    }
    if (out->version != MOS_INTENT_VERSION) {
        return MOS_ERR_UNSUPPORTED;
    }
    if (out->struct_size != (uint32_t)sizeof(*out) || out->struct_size != out_size) {
        return MOS_ERR_INVALID;
    }
    if (s_preview_done || request_id != 1) {
        return MOS_ERR_INVALID;
    }
    *out = s_preview_draft;
    out->struct_size = (uint32_t)sizeof(*out);
    out->version = MOS_INTENT_VERSION;
    return MOS_OK;
}

static mos_result_t PreviewFinish(void* h, uint32_t request_id, uint32_t outcome) {
    (void)h;
    if (outcome == MOS_INTENT_OUTCOME_NONE || outcome > MOS_INTENT_OUTCOME_FAILED) {
        return MOS_ERR_INVALID;
    }
    if (s_preview_done || request_id != 1) {
        return MOS_ERR_INVALID;
    }
    s_preview_done = true;
    s_preview_outcome = outcome;
    return MOS_OK;
}

int mos_app_main(int argc, char** argv) {
    if (argc == 1 && argv != NULL && argv[0] != NULL) {
        const struct mos_api* host = (const struct mos_api*)argv[0];
        if (host->abi_version == MOS_ABI_VERSION) {
            char* wrapped[1];
            s_preview_api = *host;
            s_preview_api.struct_size = (uint32_t)sizeof(s_preview_api);
            s_preview_api.caps |= MOS_CAP_INTENTS;
            s_preview_api.intent_submit = PreviewSubmit;
            s_preview_api.intent_status = PreviewStatus;
            s_preview_api.intent_take = PreviewTake;
            s_preview_api.intent_finish = PreviewFinish;
            PreviewInit();
            wrapped[0] = (char*)&s_preview_api;
            return FlashcardsRealAppMain(1, wrapped);
        }
    }
    return FlashcardsRealAppMain(argc, argv);
}
