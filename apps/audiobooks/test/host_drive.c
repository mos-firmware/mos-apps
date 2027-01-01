/* Audiobooks host harness: real callbacks through mos/sdk/host/mock_host.h.
 *
 * One translation unit includes the app modules so the parser, mapping and
 * recorded widgets can be asserted directly. Covers book.json v1 and fallback,
 * natural order, library states, session/queue playback, per-book resume and
 * relaunch, read-along mapping both directions, >16 windows, old/short hosts,
 * errors and both layouts. Every check is asserted; nothing is skipped.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mock_host.h"

#include "../ab_util.c"
#include "../ab_json.c"
#include "../ab_book.c"
#include "../ab_store.c"
#include "../ab_audio.c"
#include "../app.c"

#define AB_CAPS_ALL                                                              \
    (MOS_CAP_UI | MOS_CAP_CANVAS | MOS_CAP_FONTS | MOS_CAP_TOUCH |               \
     MOS_CAP_KEYBOARD | MOS_CAP_STORAGE | MOS_CAP_SHARED_FS | MOS_CAP_NOTIFY |   \
     MOS_CAP_DIALOGS | MOS_CAP_TASKS | MOS_CAP_POWER | MOS_CAP_READING_CONTEXT | \
     MOS_CAP_INTENTS | MOS_CAP_AUDIO | MOS_CAP_AUDIO_SESSION |                   \
     MOS_CAP_AUDIO_QUEUE | MOS_CAP_LOCAL_TIME | MOS_CAP_MICROPHONE)

static AbBook g_book;

static int32_t g_checks;

/* Deterministic queue error for the fallback test (the mock only succeeds). */
static int32_t failing_queue_set(void* host, const mos_audio_queue_t* queue, uint32_t queue_size,
                                 uint32_t source, uint32_t flags) {
    (void)host;
    (void)queue;
    (void)queue_size;
    (void)source;
    (void)flags;
    return MOS_ERR_NOMEM;
}

static void check(bool ok, const char* what) {
    ++g_checks;
    MockCheck(ok, what);
}

/* ------------------------------------------------------------------ helpers */

static void seed_tree(void) {
    MockFsAddDir("user");
    MockFsAddDir("user/audiobooks");
}

static void seed_folder(const char* folder) {
    char path[200];
    snprintf(path, sizeof(path), "user/audiobooks/%s", folder);
    MockFsAddDir(path);
}

static void seed_file(const char* folder, const char* file) {
    char path[240];
    snprintf(path, sizeof(path), "user/audiobooks/%s/%s", folder, file);
    MockFsAddFile(path, "simulated mp3\n");
}

static void seed_json(const char* folder, const char* json) {
    char path[240];
    snprintf(path, sizeof(path), "user/audiobooks/%s/book.json", folder);
    MockFsAddFile(path, json);
}

static void seed_book(const char* folder, const char* json, int chapters, const char* prefix) {
    seed_folder(folder);
    for (int i = 1; i <= chapters; ++i) {
        char name[64];
        snprintf(name, sizeof(name), "%s%02d.mp3", prefix, i);
        seed_file(folder, name);
    }
    seed_json(folder, json);
}

static void seed_simple_book(const char* folder, const char* id, const char* title,
                             const char* author, int chapters) {
    char json[1900];
    int used = snprintf(json, sizeof(json),
                        "{\"version\":1,\"book_id\":\"%s\",\"title\":\"%s\"", id, title);
    if (author != NULL && author[0] != '\0') {
        used += snprintf(json + used, sizeof(json) - (size_t)used, ",\"author\":\"%s\"", author);
    }
    used += snprintf(json + used, sizeof(json) - (size_t)used, ",\"chapters\":[");
    for (int i = 1; i <= chapters; ++i) {
        used += snprintf(json + used, sizeof(json) - (size_t)used,
                         "%s{\"audio\":\"c%02d.mp3\",\"title\":\"Ch %02d\"}", i == 1 ? "" : ",", i,
                         i);
    }
    snprintf(json + used, sizeof(json) - (size_t)used, "]}");
    seed_book(folder, json, chapters, "c");
}

static int launch_app(void) {
    char* arg0 = MockArgv0();
    return mos_app_main(1, &arg0);
}

static int relaunch_app(void) {
    g_mock_widget_count = 0;
    g_mock_row_count = 0;
    g_mock_refreshes = 0;
    g_mock_canvas_commits = 0;
    g_mock_toast_count = 0;
    return launch_app();
}

static void tap(const char* name) {
    char what[96];
    snprintf(what, sizeof(what), "tap button '%s'", name);
    check(MockTap(name), what);
}

static void ack(void) {
    (void)MockAudioDecoderAck();
    ab_poll_now();
}

static void setpos(uint32_t duration_ms, uint32_t position_ms) {
    g_mock_audio.active.duration_ms = duration_ms;
    g_mock_audio.active.position_ms = position_ms;
    ab_poll_now();
}

static bool label_contains(const char* needle) {
    for (int32_t i = 0; i < g_mock_widget_count; ++i) {
        MockWidget* w = &g_mock_widgets[i];
        if (w->visible && strcmp(w->kind, "label") == 0 && strstr(w->text, needle) != NULL) {
            return true;
        }
    }
    return false;
}

static bool row_contains(const char* needle) {
    for (int32_t i = 0; i < g_mock_row_count; ++i) {
        if (strstr(g_mock_rows[i], needle) != NULL) {
            return true;
        }
    }
    return false;
}

static int32_t row_index_of(const char* needle) {
    for (int32_t i = 0; i < g_mock_row_count; ++i) {
        if (strstr(g_mock_rows[i], needle) != NULL) {
            return i;
        }
    }
    return -1;
}

static void open_book(const char* title) {
    int32_t row = row_index_of(title);
    char what[96];
    snprintf(what, sizeof(what), "library row '%s' present", title);
    check(row >= 0, what);
    if (row >= 0) {
        check(MockTapRow(row), "open book from library list");
    }
}

static void stop_and_back(void) {
    tap("Stop");
    tap("Library");
}

static bool stamp_read(const char* folder, int32_t* chapter, uint32_t* position) {
    *chapter = -1;
    *position = 0;
    return ab_stamp_load(MockApi(), folder, chapter, position);
}

static bool stamp_matches(const char* folder, int32_t chapter, uint32_t position) {
    int32_t ch = -1;
    uint32_t pos = 0;
    return stamp_read(folder, &ch, &pos) && ch == chapter && pos == position;
}

static const char* fs_text(const char* path) {
    MockFsNode* node = MockFindNode(g_mock_fs, g_mock_fs_count, path);
    return node != NULL && !node->dir ? node->data : NULL;
}

static bool fs_has_tmp(void) {
    for (int32_t i = 0; i < g_mock_fs_count; ++i) {
        if (strstr(g_mock_fs[i].path, ".tmp") != NULL) {
            return true;
        }
    }
    return false;
}

static void reading_set(const char* id, int chapter, int has_offset, long long offset) {
    mos_reading_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.flags = MOS_READING_CTX_ACTIVE;
    if (id != NULL) {
        ctx.flags |= MOS_READING_CTX_HAS_BOOK_ID;
        ab_copy(ctx.book_id, sizeof(ctx.book_id), id);
    }
    if (chapter >= 0) {
        ctx.flags |= MOS_READING_CTX_HAS_CHAPTER;
        ctx.chapter_index = chapter;
    }
    if (has_offset) {
        ctx.flags |= MOS_READING_CTX_HAS_OFFSET;
        ctx.offset = offset;
    }
    MockReadingContextSet(&ctx);
}

static void reading_clear(void) {
    MockReadingContextSet(NULL);
}

static bool visible_buttons_ok(int32_t min_size) {
    bool ok = true;
    for (int32_t i = 0; i < g_mock_widget_count; ++i) {
        MockWidget* w = &g_mock_widgets[i];
        if (!w->visible || strcmp(w->kind, "button") != 0) {
            continue;
        }
        if (w->rect.w < min_size || w->rect.h < min_size) {
            printf("    button '%s' is %dx%d\n", w->text, w->rect.w, w->rect.h);
            ok = false;
        }
    }
    return ok;
}

static bool visible_buttons_do_not_overlap(void) {
    bool ok = true;
    for (int32_t i = 0; i < g_mock_widget_count; ++i) {
        MockWidget* a = &g_mock_widgets[i];
        if (!a->visible || strcmp(a->kind, "button") != 0) {
            continue;
        }
        for (int32_t k = i + 1; k < g_mock_widget_count; ++k) {
            MockWidget* b = &g_mock_widgets[k];
            if (!b->visible || strcmp(b->kind, "button") != 0) {
                continue;
            }
            bool overlap = a->rect.x < b->rect.x + b->rect.w &&
                           b->rect.x < a->rect.x + a->rect.w &&
                           a->rect.y < b->rect.y + b->rect.h &&
                           b->rect.y < a->rect.y + a->rect.h;
            if (overlap) {
                printf("    buttons '%s' and '%s' overlap\n", a->text, b->text);
                ok = false;
            }
        }
    }
    return ok;
}

/* ----------------------------------------------------------- parser / model */

static void test_parser(void) {
    printf("== parser and mapping\n");
    const char* dune =
        "{\"version\":1,\"book_id\":\"dune-01\",\"title\":\"Dune\",\"author\":\"Frank Herbert\","
        "\"epub\":\"books/Dune - Frank Herbert.txt\",\"chapters\":["
        "{\"audio\":\"01-intro.mp3\",\"title\":\"Introduction\",\"chapter\":0,\"offset\":0},"
        "{\"audio\":\"02-chapter-1.mp3\",\"title\":\"Chapter 1\",\"chapter\":2,\"offset\":10},"
        "{\"audio\":\"03-appendix.mp3\",\"title\":\"Appendix\"}]}";
    ab_book_init(&g_book, "Dune");
    check(ab_parse_book_json(dune, strlen(dune), &g_book), "valid book.json parses");
    check(g_book.has_id && strcmp(g_book.book_id, "dune-01") == 0, "book_id token parsed");
    check(strcmp(g_book.title, "Dune") == 0 && strcmp(g_book.author, "Frank Herbert") == 0,
          "title and author parsed");
    check(g_book.from_json && g_book.chapter_count == 3, "three ordered chapters");
    check(strcmp(g_book.epub, "books/Dune - Frank Herbert.txt") == 0 &&
              g_book.text_kind == AB_TEXT_TXT,
          "paired .txt path classified");
    check(strcmp(g_book.chapters[0].title, "Introduction") == 0 &&
              strcmp(g_book.chapters[2].title, "Appendix") == 0,
          "chapter titles parsed");
    check(g_book.chapters[0].has_chapter && g_book.chapters[0].offset == 0 &&
              g_book.chapters[1].chapter == 2 && g_book.chapters[1].offset == 10,
          "chapter/offset mapping fields parsed");
    check(!g_book.chapters[2].has_chapter && !g_book.chapters[2].has_spine,
          "unmapped chapter stays unmapped");
    check(g_book.mapping_valid && !g_book.mapping_enabled, "mapping valid; text identity not yet set");
    g_book.text_exists = true;
    g_book.text_identity_ok = true;
    ab_finish_mapping(&g_book);
    check(g_book.mapping_enabled, "txt mapping enabled with a matching identity");
    check(ab_map_audio_to_text(&g_book, 0, NULL, NULL, NULL), "audio 0 is mapped");
    int32_t tc = -1, to = -1, spine = -1;
    check(ab_map_audio_to_text(&g_book, 1, &tc, &to, &spine) && tc == 2 && to == 10,
          "audio 1 maps to text chapter 2 offset 10");
    check(!ab_map_audio_to_text(&g_book, 2, &tc, &to, &spine), "unmapped audio 2 has no text start");
    check(ab_map_text_to_audio(&g_book, 0, 0) == 0, "text (0,0) -> audio 0");
    check(ab_map_text_to_audio(&g_book, 1, 0) == 0, "text chapter 1 -> audio 0");
    check(ab_map_text_to_audio(&g_book, 2, 9) == 0, "text before mapped offset 10 -> audio 0");
    check(ab_map_text_to_audio(&g_book, 2, 10) == 1, "text at mapped offset 10 -> audio 1");
    check(ab_map_text_to_audio(&g_book, 2, 999) == 1, "text after mapped offset -> audio 1");
    check(ab_map_text_to_audio(&g_book, 4, 0) == 1, "greatest mapped start not exceeding position");
    g_book.text_exists = false;
    ab_finish_mapping(&g_book);
    check(g_book.mapping_valid && !g_book.mapping_enabled,
          "valid mapping is disabled when the paired text is missing");

    /* Missing version defaults to 1; bad/unknown versions fall back. */
    const char* nover =
        "{\"book_id\":\"nover-01\",\"chapters\":[{\"audio\":\"a.mp3\"}]}";
    ab_book_init(&g_book, "Nover");
    check(ab_parse_book_json(nover, strlen(nover), &g_book) && g_book.from_json,
          "missing version means 1");
    check(strcmp(g_book.chapters[0].title, "a") == 0, "default title is the audio filename stem");
    const char* future =
        "{\"version\":2,\"book_id\":\"future-01\",\"chapters\":[{\"audio\":\"a.mp3\"}]}";
    ab_book_init(&g_book, "Future");
    check(!ab_parse_book_json(future, strlen(future), &g_book) &&
              strstr(g_book.warn, "unsupported book.json version") != NULL,
          "unknown version falls back with a warning");
    const char* badver =
        "{\"version\":\"1\",\"book_id\":\"badver-01\",\"chapters\":[{\"audio\":\"a.mp3\"}]}";
    ab_book_init(&g_book, "BadVer");
    check(!ab_parse_book_json(badver, strlen(badver), &g_book) &&
              strstr(g_book.warn, "version is malformed") != NULL,
          "non-integer version is malformed");

    const char* badid =
        "{\"book_id\":\"Dune 01\",\"chapters\":[{\"audio\":\"a.mp3\"}]}";
    ab_book_init(&g_book, "BadId");
    check(!ab_parse_book_json(badid, strlen(badid), &g_book) &&
              strstr(g_book.warn, "invalid book_id") != NULL,
          "invalid book_id token rejected");
    const char* longid =
        "{\"book_id\":\"abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefghijklm\","
        "\"chapters\":[{\"audio\":\"a.mp3\"}]}";
    ab_book_init(&g_book, "LongId");
    check(!ab_parse_book_json(longid, strlen(longid), &g_book), "over-long book_id rejected");
    const char* noid = "{\"chapters\":[{\"audio\":\"a.mp3\"}]}";
    ab_book_init(&g_book, "NoId");
    check(!ab_parse_book_json(noid, strlen(noid), &g_book) &&
              strstr(g_book.warn, "no book_id") != NULL,
          "missing book_id is malformed");
    const char* nochap = "{\"book_id\":\"nochap-01\"}";
    ab_book_init(&g_book, "NoChap");
    check(!ab_parse_book_json(nochap, strlen(nochap), &g_book), "missing chapters is malformed");
    const char* emptychap = "{\"book_id\":\"empty-01\",\"chapters\":[]}";
    ab_book_init(&g_book, "Empty");
    check(!ab_parse_book_json(emptychap, strlen(emptychap), &g_book),
          "empty chapters array is malformed");
    const char* missingaudio =
        "{\"book_id\":\"miss-01\",\"chapters\":[{\"title\":\"X\"}]}";
    ab_book_init(&g_book, "Miss");
    check(!ab_parse_book_json(missingaudio, strlen(missingaudio), &g_book),
          "chapter without audio is malformed");

    const char* badpaths[] = {
        "{\"book_id\":\"p-01\",\"chapters\":[{\"audio\":\"../x.mp3\"}]}",
        "{\"book_id\":\"p-01\",\"chapters\":[{\"audio\":\"/x.mp3\"}]}",
        "{\"book_id\":\"p-01\",\"chapters\":[{\"audio\":\"a\\\\b.mp3\"}]}",
        "{\"book_id\":\"p-01\",\"chapters\":[{\"audio\":\"x.txt\"}]}",
        "{\"book_id\":\"p-01\",\"chapters\":[{\"audio\":\"a/./b.mp3\"}]}",
    };
    for (size_t i = 0; i < sizeof(badpaths) / sizeof(badpaths[0]); ++i) {
        ab_book_init(&g_book, "BadPath");
        check(!ab_parse_book_json(badpaths[i], strlen(badpaths[i]), &g_book),
              "unsafe or non-MP3 chapter audio path rejected");
    }
    const char* subpath =
        "{\"book_id\":\"sub-01\",\"chapters\":[{\"audio\":\"Disc 1/X.MP3\"}]}";
    ab_book_init(&g_book, "Sub");
    check(ab_parse_book_json(subpath, strlen(subpath), &g_book) &&
              strcmp(g_book.chapters[0].audio, "Disc 1/X.MP3") == 0,
          "contained subfolder MP3 accepted case-insensitively");

    const char* badePub =
        "{\"book_id\":\"ep-01\",\"epub\":\"../escape.txt\","
        "\"chapters\":[{\"audio\":\"a.mp3\",\"chapter\":0}]}";
    ab_book_init(&g_book, "BadEpub");
    check(ab_parse_book_json(badePub, strlen(badePub), &g_book) && g_book.epub[0] == '\0' &&
              g_book.text_kind == AB_TEXT_NONE && strstr(g_book.warn, "invalid text path") != NULL,
          "invalid epub disables read-along but keeps audio");

    const char* rev =
        "{\"book_id\":\"rev-01\",\"epub\":\"books/r.txt\",\"chapters\":["
        "{\"audio\":\"a.mp3\",\"chapter\":2},{\"audio\":\"b.mp3\",\"chapter\":1}]}";
    ab_book_init(&g_book, "Rev");
    check(ab_parse_book_json(rev, strlen(rev), &g_book), "reversed mapping JSON still parses");
    g_book.text_exists = true;
    g_book.text_identity_ok = true;
    ab_finish_mapping(&g_book);
    check(!g_book.mapping_valid && !g_book.mapping_enabled &&
              strstr(g_book.map_warn, "reversed") != NULL,
          "reversed mapping disables read-along only");
    const char* revSpine =
        "{\"book_id\":\"revs-01\",\"epub\":\"books/r.epub\",\"chapters\":["
        "{\"audio\":\"a.mp3\",\"spine\":5},{\"audio\":\"b.mp3\",\"spine\":2}]}";
    ab_book_init(&g_book, "RevS");
    check(ab_parse_book_json(revSpine, strlen(revSpine), &g_book), "reversed spine JSON parses");
    check(!g_book.mapping_valid && strstr(g_book.map_warn, "reversed") != NULL,
          "reversed EPUB spine mapping disabled");

    const char* epmap =
        "{\"book_id\":\"epm-01\",\"epub\":\"books/b.epub\",\"chapters\":["
        "{\"audio\":\"a.mp3\",\"spine\":0},{\"audio\":\"b.mp3\",\"spine\":2},"
        "{\"audio\":\"c.mp3\"}]}";
    ab_book_init(&g_book, "EpubMap");
    check(ab_parse_book_json(epmap, strlen(epmap), &g_book), "EPUB spine mapping parses");
    g_book.text_exists = true;
    g_book.text_identity_ok = true;
    ab_finish_mapping(&g_book);
    check(g_book.mapping_valid && g_book.mapping_epub_pending && !g_book.mapping_enabled,
          "valid EPUB spine map stays audio-only pending reader support");
    check(strstr(g_book.map_warn, "EPUB spine mapping not enabled") != NULL,
          "EPUB mapping warning is explicit");
    check(ab_map_audio_to_text(&g_book, 1, &tc, &to, &spine) && spine == 2,
          "EPUB audio->spine mapping exposed");
    check(ab_map_text_to_audio(&g_book, 2, 0) == 1, "EPUB spine->audio selection works");

    const char* duph =
        "{\"book_id\":\"dupm-01\",\"epub\":\"books/d.txt\",\"chapters\":["
        "{\"audio\":\"a.mp3\",\"chapter\":1},{\"audio\":\"b.mp3\",\"chapter\":1}]}";
    ab_book_init(&g_book, "DupMap");
    check(ab_parse_book_json(duph, strlen(duph), &g_book) && g_book.mapping_valid,
          "duplicate mapped start remains valid");
    g_book.text_exists = true;
    g_book.text_identity_ok = true;
    ab_finish_mapping(&g_book);
    check(strstr(g_book.map_warn, "duplicate mapped text starts") != NULL,
          "duplicate mapped start warns");
    check(ab_map_text_to_audio(&g_book, 1, 0) == 0, "tie selects the lowest audio index");

    const char* badmap =
        "{\"book_id\":\"badm-01\",\"epub\":\"books/x.txt\",\"chapters\":["
        "{\"audio\":\"a.mp3\",\"chapter\":2000000}]}";
    ab_book_init(&g_book, "BadMap");
    check(ab_parse_book_json(badmap, strlen(badmap), &g_book) && !g_book.mapping_valid &&
              strstr(g_book.map_warn, "invalid text mapping value") != NULL,
          "out-of-range mapping disables read-along only");
    const char* typemap =
        "{\"book_id\":\"typem-01\",\"epub\":\"books/x.txt\",\"chapters\":["
        "{\"audio\":\"a.mp3\",\"chapter\":\"x\"}]}";
    ab_book_init(&g_book, "TypeMap");
    check(ab_parse_book_json(typemap, strlen(typemap), &g_book) && !g_book.mapping_valid,
          "wrong-type mapping disables read-along only");
    const char* orphan =
        "{\"book_id\":\"orph-01\",\"epub\":\"books/x.txt\",\"chapters\":["
        "{\"audio\":\"a.mp3\",\"chapter\":0,\"offset\":3},{\"audio\":\"b.mp3\",\"offset\":4}]}";
    ab_book_init(&g_book, "Orphan");
    check(ab_parse_book_json(orphan, strlen(orphan), &g_book) && g_book.mapping_valid &&
              strstr(g_book.map_warn, "offset without chapter ignored") != NULL,
          "offset without chapter is ignored with a warning");
    const char* nodup =
        "{\"book_id\":\"dupa-01\",\"chapters\":[{\"audio\":\"a.mp3\"},{\"audio\":\"a.mp3\"}]}";
    ab_book_init(&g_book, "DupAudio");
    check(ab_parse_book_json(nodup, strlen(nodup), &g_book) &&
              strstr(g_book.warn, "duplicate chapter audio path") != NULL,
          "duplicate chapter audio path warns");

    const char* escaped =
        "{\"book_id\":\"esc-01\",\"title\":\"Dune \\u00e9 \\\"I\\\"\","
        "\"chapters\":[{\"audio\":\"a.mp3\"}]}";
    ab_book_init(&g_book, "Esc");
    check(ab_parse_book_json(escaped, strlen(escaped), &g_book) &&
              strstr(g_book.title, "Dune ") == g_book.title && strstr(g_book.title, "I") != NULL,
          "JSON string escapes decode");

    char longjson[1200];
    int used = snprintf(longjson, sizeof(longjson),
                        "{\"book_id\":\"longt-01\",\"title\":\"");
    for (int i = 0; i < 200; ++i) {
        used += snprintf(longjson + used, sizeof(longjson) - (size_t)used, "T");
    }
    snprintf(longjson + used, sizeof(longjson) - (size_t)used,
             "\",\"chapters\":[{\"audio\":\"a.mp3\"}]}");
    ab_book_init(&g_book, "LongTitle");
    check(ab_parse_book_json(longjson, strlen(longjson), &g_book) &&
              strstr(g_book.warn, "title truncated") != NULL &&
              strlen(g_book.title) == AB_TITLE_MAX,
          "over-long title is bounded and warned");

    char* big = (char*)malloc(24000);
    check(big != NULL, "allocate big JSON test buffer");
    if (big != NULL) {
        int at = snprintf(big, 24000, "{\"book_id\":\"many-01\",\"chapters\":[");
        for (int i = 0; i < AB_MAX_CHAPTERS + 1; ++i) {
            at += snprintf(big + at, 24000 - (size_t)at, "%s{\"audio\":\"c%03d.mp3\"}",
                           i == 0 ? "" : ",", i);
        }
        snprintf(big + at, 24000 - (size_t)at, "]}");
        ab_book_init(&g_book, "Many");
        check(!ab_parse_book_json(big, strlen(big), &g_book) &&
                  strstr(g_book.warn, "too many chapters") != NULL,
              "more than 128 chapters falls back safely");
        memset(big, ' ', 17000);
        ab_book_init(&g_book, "Huge");
        check(!ab_parse_book_json(big, 17000, &g_book) &&
                  strstr(g_book.warn, "too large") != NULL,
              "book.json over the byte bound is rejected");
        const char* deep =
            "{\"book_id\":\"deep-01\",\"chapters\":[{\"audio\":\"a.mp3\"}],"
            "\"x\":[[[[[[[[[[[[[[[[[[[[0]]]]]]]]]]]]]]]]]]]]}";
        ab_book_init(&g_book, "Deep");
        check(!ab_parse_book_json(deep, strlen(deep), &g_book),
              "over-deep unknown JSON value rejected without recursion");
        free(big);
    }

    char id[AB_BOOK_ID_MAX + 1];
    check(ab_parse_text_identity("{\"version\":1,\"book_id\":\"dune-01\"}",
                                 strlen("{\"version\":1,\"book_id\":\"dune-01\"}"), id,
                                 sizeof(id)) &&
              strcmp(id, "dune-01") == 0,
          "text identity sidecar parses");
    check(!ab_parse_text_identity("{\"version\":2,\"book_id\":\"dune-01\"}",
                                  strlen("{\"version\":2,\"book_id\":\"dune-01\"}"), id,
                                  sizeof(id)),
          "text identity with unknown version rejected");
    check(!ab_parse_text_identity("{\"book_id\":\"Bad Id\"}", strlen("{\"book_id\":\"Bad Id\"}"),
                                  id, sizeof(id)),
          "text identity with invalid token rejected");

    check(ab_natural_cmp("2.mp3", "10.mp3") < 0, "natural order: 2 before 10");
    check(ab_natural_cmp("a2.mp3", "a10.mp3") < 0, "natural order: a2 before a10");
    check(ab_natural_cmp("A2.MP3", "a2.mp3") == 0, "natural order is case-insensitive");
    check(ab_natural_cmp("1.mp3", "2.mp3") < 0, "plain numeric order");
    check(ab_valid_rel_path("user/x.mp3", true), "relative user path accepted");
    check(!ab_valid_rel_path("..", false) && !ab_valid_rel_path("a/../b", false),
          "parent segments rejected");
    check(!ab_valid_rel_path("/abs", false) && !ab_valid_rel_path("a/b/", false),
          "absolute and trailing slash rejected");
    check(!ab_valid_rel_path("a\\b", false), "backslash rejected");
    check(ab_valid_id("dune-01") && !ab_valid_id("-dune") && !ab_valid_id("Dune"),
          "book_id token rules");
    char small[3];
    check(!ab_copy(small, sizeof(small), "a\xC3\xA9" "b") && strlen(small) == 1 &&
              small[0] == 'a',
          "bounded copy never splits a UTF-8 code point");
}

/* ------------------------------------------------------------------ library */

static void test_library_states(void) {
    printf("== library states\n");
    MockInit(684, 1172, AB_CAPS_ALL, "en-US");
    MockSetTasks(false);
    seed_tree();
    check(launch_app() == 0, "empty-library launch returns 0");
    check(label_contains("No audiobooks"), "empty library state shown");
    check(MockButton("Refresh") != NULL, "empty library offers Refresh");

    /* Refresh sees a newly added book without an app restart. */
    seed_simple_book("Fresh", "fresh-01", "Fresh Book", "New Author", 2);
    tap("Refresh");
    check(label_contains("1 book(s)"), "Refresh rescans and counts the new book");
    check(row_contains("Fresh Book - New Author (2 ch)"), "book row shows title/author/chapters");

    /* Storage unavailable, then restored and refreshed. */
    MockInit(684, 1172, AB_CAPS_ALL, "en-US");
    MockSetTasks(false);
    MockSetStorage(false);
    check(launch_app() == 0, "no-storage launch returns 0");
    check(label_contains("Storage unavailable"), "no-storage state shown");
    MockSetStorage(true);
    seed_tree();
    seed_simple_book("Back", "back-01", "Back Book", "", 1);
    tap("Refresh");
    check(label_contains("1 book(s)"), "Refresh recovers after storage returns");
}

/* -------------------------------------------------- folder fallback / order */

static void test_fallback_natural(void) {
    printf("== book.json-less fallback, natural order\n");
    MockInit(684, 1172, AB_CAPS_ALL, "en-US");
    MockSetTasks(false);
    seed_tree();
    seed_folder("Fallback Book");
    seed_file("Fallback Book", "10.mp3");
    seed_file("Fallback Book", "2.mp3");
    seed_file("Fallback Book", "1.mp3");
    seed_file("Fallback Book", "a10.mp3");
    seed_file("Fallback Book", "a2.mp3");
    seed_file("Fallback Book", "notes.txt");
    seed_file("Fallback Book", ".hidden.mp3");
    seed_file("Fallback Book", "~temp.mp3");
    check(launch_app() == 0, "fallback launch returns 0");
    check(row_contains("Fallback Book (5 ch) *"), "folder fallback counts only visible MP3s");
    open_book("Fallback Book");
    check(g_mock_audio.book_queue.count == 5, "folder fallback queues all five MP3s");
    check(strstr(g_mock_audio.book_queue.paths[0], "/1.mp3") != NULL &&
              strstr(g_mock_audio.book_queue.paths[1], "/2.mp3") != NULL &&
              strstr(g_mock_audio.book_queue.paths[2], "/10.mp3") != NULL &&
              strstr(g_mock_audio.book_queue.paths[3], "/a2.mp3") != NULL &&
              strstr(g_mock_audio.book_queue.paths[4], "/a10.mp3") != NULL,
          "folder MP3s are in natural filename order");
    check(strcmp(g_mock_audio.book_queue.titles[0], "1") == 0 &&
              strcmp(g_mock_audio.book_queue.titles[4], "a10") == 0,
          "fallback titles are filename stems");
    check(label_contains("book.json missing; using folder MP3s, audio only"),
          "missing book.json warns audio-only");
    check(label_contains("Read-along: off"), "fallback is audio-only");
    ack();
    check(label_contains("Playing"), "fallback book plays");
    check(label_contains("0:00 / --:--"), "unknown duration shown honestly");

    /* Warning toast happens once per book per app session. */
    int toasts = g_mock_toast_count;
    tap("Stop");
    tap("Library");
    toasts = g_mock_toast_count;
    open_book("Fallback Book");
    check(g_mock_toast_count == toasts, "fallback warning toast is not repeated");
    check(label_contains("book.json missing"), "fallback warning stays visible");
    ack();
    check(label_contains("Playing"), "reopened fallback plays again");
    check(!fs_has_tmp(), "fallback never rewrites user files");
}

/* ----------------------------------------------------- book.json fallbacks */

static void test_json_fallbacks(void) {
    printf("== malformed/missing/duplicate books and missing chapters\n");
    MockInit(684, 1172, AB_CAPS_ALL, "en-US");
    MockSetTasks(false);
    seed_tree();
    /* Malformed book.json with MP3s. */
    seed_folder("BadJson");
    seed_file("BadJson", "b10.mp3");
    seed_file("BadJson", "b2.mp3");
    seed_file("BadJson", "b1.mp3");
    seed_json("BadJson", "{not json");
    /* Unknown version, with one MP3. */
    seed_folder("Future");
    seed_file("Future", "f.mp3");
    seed_json("Future", "{\"version\":2,\"book_id\":\"future-01\",\"chapters\":[{\"audio\":\"f.mp3\"}]}");
    /* Chapters array with a missing file. */
    seed_folder("Missing");
    seed_file("Missing", "one.mp3");
    seed_file("Missing", "two.mp3");
    seed_json("Missing",
              "{\"version\":1,\"book_id\":\"miss-01\",\"title\":\"Missing Book\",\"chapters\":["
              "{\"audio\":\"one.mp3\",\"title\":\"One\"},{\"audio\":\"gone.mp3\",\"title\":\"Gone\"},"
              "{\"audio\":\"two.mp3\",\"title\":\"Two\"}]}");
    /* Two folders claiming one book_id; DupA also has a matching text pair. */
    seed_simple_book("DupA", "dup-01", "Dup A", "", 1);
    seed_simple_book("DupB", "dup-01", "Dup B", "", 1);
    MockFsAddDir("user/books");
    MockFsAddFile("user/books/dup.txt", "synthetic chapter text\n");
    MockFsAddFile("user/books/dup.txt.book.json", "{\"version\":1,\"book_id\":\"dup-01\"}");
    MockFsAddFile("user/audiobooks/DupA/book.json",
                  "{\"version\":1,\"book_id\":\"dup-01\",\"title\":\"Dup A\","
                  "\"epub\":\"books/dup.txt\",\"chapters\":[{\"audio\":\"c01.mp3\","
                  "\"title\":\"Dup Chapter\",\"chapter\":0}]}");

    check(launch_app() == 0, "fallback-case launch returns 0");
    check(label_contains("5 book(s)"), "all five folders listed");
    check(row_contains("BadJson (3 ch) *"), "malformed book uses folder MP3s");
    check(row_contains("Future (1 ch) *"), "unknown version uses folder MP3s");
    check(row_contains("Dup A") && row_contains("Dup B"), "duplicate IDs stay listed");

    open_book("BadJson");
    check(label_contains("book.json is malformed; using folder MP3s, audio only"),
          "malformed book.json warns once");
    check(g_mock_audio.book_queue.count == 3 &&
              strstr(g_mock_audio.book_queue.paths[0], "/b1.mp3") != NULL &&
              strstr(g_mock_audio.book_queue.paths[1], "/b2.mp3") != NULL &&
              strstr(g_mock_audio.book_queue.paths[2], "/b10.mp3") != NULL,
          "malformed book falls back to natural-order MP3s");
    check(strcmp(fs_text("user/audiobooks/BadJson/book.json"), "{not json") == 0,
          "malformed book.json is never rewritten");
    ack();
    check(label_contains("Playing"), "malformed book still plays");
    int toasts = g_mock_toast_count;
    stop_and_back();
    toasts = g_mock_toast_count;
    open_book("BadJson");
    check(g_mock_toast_count == toasts, "malformed-book toast only once per session");
    ack();
    stop_and_back();

    open_book("Future");
    check(label_contains("unsupported book.json version; using folder MP3s, audio only"),
          "unknown version warns and falls back");
    check(g_mock_audio.book_queue.count == 1, "unknown-version book plays its folder MP3");
    ack();
    stop_and_back();

    open_book("Missing Book");
    check(label_contains("skipped 1 missing chapter file(s)"), "missing chapter file is skipped");
    check(g_mock_audio.book_queue.count == 2 &&
              strstr(g_mock_audio.book_queue.paths[0], "/one.mp3") != NULL &&
              strstr(g_mock_audio.book_queue.paths[1], "/two.mp3") != NULL,
          "remaining chapters keep book.json order");
    check(strcmp(g_mock_audio.book_queue.titles[0], "One") == 0 &&
              strcmp(g_mock_audio.book_queue.titles[1], "Two") == 0,
          "remaining chapter titles preserved");
    ack();
    check(label_contains("Playing"), "book with a skipped file plays");
    stop_and_back();

    open_book("Dup A");
    check(label_contains("duplicate book_id; read-along off"), "duplicate book_id warns both ways");
    check(label_contains("Read-along: off"), "duplicate book_id disables read-along");
    reading_set("dup-01", 0, 1, 0);
    ab_poll_now();
    check(label_contains("Read-along: off"), "duplicate ID never associates with the reader");
    check(MockButton("Follow") == NULL, "duplicate ID exposes no Follow action");
    check(g_mock_audio.book_queue.count == 1, "duplicate ID still plays standalone");
    ack();
    check(label_contains("Playing"), "duplicate-ID book plays");
    stop_and_back();

    open_book("Dup B");
    check(label_contains("duplicate book_id; read-along off"), "second duplicate folder also warns");
    ack();
    stop_and_back();
    reading_clear();
}

/* -------------------------------------------------- playback and controls */

static void test_playback_controls(void) {
    printf("== playback controls, queue, EOF and interruptions\n");
    MockInit(684, 1172, AB_CAPS_ALL, "en-US");
    MockSetTasks(false);
    seed_tree();
    seed_folder("Dune");
    seed_file("Dune", "01-intro.mp3");
    seed_file("Dune", "02-chapter-1.mp3");
    seed_file("Dune", "03-appendix.mp3");
    seed_json("Dune",
              "{\"version\":1,\"book_id\":\"dune-01\",\"title\":\"Dune\","
              "\"author\":\"Frank Herbert\",\"chapters\":["
              "{\"audio\":\"01-intro.mp3\",\"title\":\"Introduction\"},"
              "{\"audio\":\"02-chapter-1.mp3\",\"title\":\"Chapter One\"},"
              "{\"audio\":\"03-appendix.mp3\",\"title\":\"Appendix\"}]}");
    check(launch_app() == 0, "playback launch returns 0");
    check(row_contains("Dune - Frank Herbert (3 ch)"), "valid book.json row shown");
    open_book("Dune");
    check(g_mock_audio.book_queue.count == 3 && g_mock_audio.book_queue.index == 0,
          "book start sets the 3-entry service queue at index 0");
    check(g_mock_audio.active.source == MOS_AUDIO_SOURCE_BOOK, "playback uses source BOOK");
    check(label_contains("Starting"), "accepted request observed as Starting");
    check(MockButton("Pause") != NULL, "Pause offered while Starting");
    check(!label_contains("Playing"), "no fake Playing before decoder ack");
    ack();
    check(label_contains("Playing"), "decoder ack observed as Playing");
    check(label_contains("Introduction"), "large chapter heading shows the chapter");
    check(label_contains("Speaker - Volume 70"), "route and volume shown");
    setpos(60000, 5000);
    check(label_contains("0:05 / 1:00"), "position/elapsed/duration shown");

    /* Suspend/close must not pause or stop the session. */
    mos_app_pause(NULL);
    check(g_mock_audio.active.source == MOS_AUDIO_SOURCE_BOOK &&
              g_mock_audio.active.state == MOS_AUDIO_PLAYBACK_PLAYING,
          "pause hook leaves service playback running");
    mos_app_resume(NULL);
    check(label_contains("Playing"), "resume re-attaches and observes Playing");

    /* Leaving the player and returning attaches to the same session. */
    tap("Library");
    check(label_contains("1 book(s)"), "Library returns to the library");
    check(g_mock_audio.active.source == MOS_AUDIO_SOURCE_BOOK,
          "leaving the player leaves audio running");
    tap("Open player");
    check(label_contains("Playing"), "Open player reattaches to the session");
    check(g_mock_audio.book_queue.index == 0, "session queue index is unchanged");

    /* Pause flushes the live position to the private stamp. */
    setpos(60000, 12000);
    tap("Pause");
    check(g_mock_audio.active.state == MOS_AUDIO_PLAYBACK_PAUSED, "Pause reaches the service");
    check(MockButton("Play") != NULL, "Play offered when paused");
    check(stamp_matches("Dune", 0, 12000), "pause syncs the live resume stamp");
    tap("Play");
    check(label_contains("Playing"), "Play resumes the paused service track");

    /* +-30 s skip with clamping. */
    setpos(60000, 12000);
    tap("+30s");
    check(g_mock_audio.active.position_ms == 42000, "+30s seeks forward 30 s");
    check(label_contains("0:42 / 1:00"), "position read back after +30s");
    tap("-30s");
    check(g_mock_audio.active.position_ms == 12000, "-30s seeks back 30 s");
    setpos(60000, 10000);
    tap("-30s");
    check(g_mock_audio.active.position_ms == 0, "-30s clamps at the chapter start");
    check(stamp_matches("Dune", 0, 0), "seek updates the resume stamp");

    /* Next/prev chapters go through the service-owned queue. */
    setpos(60000, 10000);
    tap("Next");
    check(g_mock_audio.book_queue.index == 1 && g_mock_audio.next_request == 1,
          "Next advances the owned queue and its counter");
    check(label_contains("Starting"), "queue transition reports Starting");
    ack();
    check(label_contains("Chapter One"), "Next changes the chapter heading");
    check(stamp_matches("Dune", 1, 0), "Next stores the new chapter at position 0");
    tap("Prev");
    check(g_mock_audio.book_queue.index == 0 && g_mock_audio.prev_request == 1,
          "Prev moves back through the owned queue");
    ack();
    check(label_contains("Introduction"), "Prev restores the previous chapter");

    /* Queue boundaries: no service call and a clear message. */
    int prev_calls = (int)g_mock_audio.prev_request;
    int toasts = g_mock_toast_count;
    tap("Prev");
    check(g_mock_audio.prev_request == (uint32_t)prev_calls &&
              g_mock_audio.book_queue.index == 0,
          "Prev at the first chapter does not call the service");
    check(g_mock_toast_count > toasts, "first-chapter boundary warns");
    tap("Next");
    ack();
    tap("Next");
    ack();
    check(g_mock_audio.book_queue.index == 2, "navigated to the last chapter");
    uint32_t next_calls = g_mock_audio.next_request;
    toasts = g_mock_toast_count;
    tap("Next");
    check(g_mock_audio.next_request == next_calls && g_mock_audio.book_queue.index == 2,
          "Next at the last chapter does not call the service");
    check(g_mock_toast_count > toasts, "last-chapter boundary warns");

    /* EOF advances the service queue with no app callback; the app only
     * observes the next chapter. */
    tap("Prev");
    ack();
    check(g_mock_audio.book_queue.index == 1, "back to the middle chapter");
    check(g_mock_api.audio_seek_ms(NULL, 0xFFFFFFFFu) == MOS_OK, "simulate decoder EOF mid-queue");
    ab_poll_now();
    check(g_mock_audio.book_queue.index == 2, "service advanced the queue on EOF");
    check(label_contains("Appendix"), "app observes the EOF-advanced chapter");
    ack();
    check(label_contains("Playing"), "EOF-advanced entry reaches Playing");
    check(g_mock_api.audio_seek_ms(NULL, 0xFFFFFFFFu) == MOS_OK, "simulate last-entry EOF");
    ab_poll_now();
    check(label_contains("Ended"), "last-entry EOF observed as Ended");
    check(g_mock_audio.active.state == MOS_AUDIO_PLAYBACK_IDLE, "last-entry session is idle");
    check(g_mock_audio.book_queue.index == 2, "last-entry index is retained");
    tap("Play");
    ack();
    check(label_contains("Playing") && g_mock_audio.book_queue.index == 2,
          "Play after Ended retries the final chapter");

    /* Route toggle and its busy rejection. */
    setpos(60000, 20000);
    tap("Speaker");
    check(g_mock_audio.active.route == MOS_AUDIO_ROUTE_BT && label_contains("Headphones"),
          "Speaker button switches the observed route");
    g_mock_audio.interruptions = MOS_AUDIO_INTERRUPT_CALL;
    uint32_t route = g_mock_audio.active.route;
    toasts = g_mock_toast_count;
    tap("Headphones");
    check(g_mock_audio.active.route == route, "Busy route change is rejected");
    check(g_mock_toast_count > toasts, "Busy route change warns");
    g_mock_audio.interruptions = 0;
    ab_poll_now();

    /* Call and ring intervals are observed as Paused + interruption, and a
     * resume attempt is refused as Busy while the interruption is active. */
    g_mock_audio.interruptions = MOS_AUDIO_INTERRUPT_CALL;
    g_mock_audio.active.state = MOS_AUDIO_PLAYBACK_PAUSED;
    ab_poll_now();
    check(label_contains("Paused - call in progress"), "call interval shown as Paused - call");
    toasts = g_mock_toast_count;
    tap("Play");
    check(label_contains("Paused - call in progress"), "resume is not faked during a call");
    check(g_mock_toast_count > toasts, "resume during a call reports Busy");
    g_mock_audio.interruptions = MOS_AUDIO_INTERRUPT_RING;
    ab_poll_now();
    check(label_contains("Paused - ring in progress"), "ring interval shown as Paused - ring");
    g_mock_audio.interruptions = 0;
    g_mock_audio.active.state = MOS_AUDIO_PLAYBACK_PLAYING;
    ab_poll_now();
    check(label_contains("Playing"), "playback resumes after the interruption ends");

    /* Explicit Stop only on user request. */
    setpos(60000, 21000);
    tap("Stop");
    check(label_contains("Stopped"), "Stop is shown honestly");
    check(g_mock_audio.active.source == MOS_AUDIO_SOURCE_NONE, "Stop ends the session");
    check(MockButton("Play") != NULL, "Play is offered after Stop");
    check(stamp_matches("Dune", 2, 21000), "Stop flushes the live resume stamp");
    tap("Library");
    check(label_contains("1 book(s)"), "Library is reachable after Stop");
    check(!fs_has_tmp(), "no resume temp file is left behind");
}

/* ------------------------------------------------------------- read-along */

static void test_readalong(void) {
    printf("== read-along mapping and reader context\n");
    MockInit(684, 1172, AB_CAPS_ALL, "en-US");
    MockSetTasks(false);
    seed_tree();
    MockFsAddDir("user/books");
    seed_folder("Read Book");
    seed_folder("Epub Book");
    seed_folder("No Sidecar");
    seed_folder("No Text");
    for (int i = 1; i <= 3; ++i) {
        char name[32];
        snprintf(name, sizeof(name), "r%d.mp3", i);
        seed_file("Read Book", name);
    }
    seed_file("Epub Book", "e1.mp3");
    seed_file("Epub Book", "e2.mp3");
    seed_file("No Sidecar", "n1.mp3");
    seed_file("No Text", "t1.mp3");
    seed_json("Read Book",
              "{\"version\":1,\"book_id\":\"read-01\",\"title\":\"Read Book\","
              "\"epub\":\"books/read.txt\",\"chapters\":["
              "{\"audio\":\"r1.mp3\",\"title\":\"RA\",\"chapter\":0,\"offset\":0},"
              "{\"audio\":\"r2.mp3\",\"title\":\"RB\",\"chapter\":2,\"offset\":10},"
              "{\"audio\":\"r3.mp3\",\"title\":\"RC\"}]}");
    seed_json("Epub Book",
              "{\"version\":1,\"book_id\":\"epub-01\",\"title\":\"Epub Book\","
              "\"epub\":\"books/epub.epub\",\"chapters\":["
              "{\"audio\":\"e1.mp3\",\"title\":\"EA\",\"spine\":0},"
              "{\"audio\":\"e2.mp3\",\"title\":\"EB\",\"spine\":2}]}");
    seed_json("No Sidecar",
              "{\"version\":1,\"book_id\":\"noside-01\",\"title\":\"No Sidecar\","
              "\"epub\":\"books/nos.txt\",\"chapters\":[{\"audio\":\"n1.mp3\","
              "\"title\":\"N1\",\"chapter\":0}]}");
    seed_json("No Text",
              "{\"version\":1,\"book_id\":\"notext-01\",\"title\":\"No Text\","
              "\"epub\":\"books/absent.txt\",\"chapters\":[{\"audio\":\"t1.mp3\","
              "\"title\":\"T1\",\"chapter\":0}]}");
    MockFsAddFile("user/books/read.txt", "synthetic read-along text\n");
    MockFsAddFile("user/books/read.txt.book.json", "{\"version\":1,\"book_id\":\"read-01\"}");
    MockFsAddFile("user/books/epub.epub", "synthetic epub placeholder\n");
    MockFsAddFile("user/books/epub.epub.book.json", "{\"version\":1,\"book_id\":\"epub-01\"}");
    MockFsAddFile("user/books/nos.txt", "synthetic text without identity\n");

    reading_set("read-01", 2, 1, 5);
    check(launch_app() == 0, "read-along launch returns 0");
    open_book("Read Book");
    /* Fresh open with no stamp selects the mapped audio chapter from the
     * reader position: text (2,5) is before the (2,10) mapped start. */
    check(g_mock_audio.book_queue.index == 0, "fresh open selects mapped audio from text");
    check(label_contains("RA"), "fresh open heading is the mapped chapter");
    ack();
    check(label_contains("Playing"), "read-along book plays");
    check(label_contains("Read-along: text ch 2 -> audio ch 0"),
          "text -> audio mapping shown");
    check(label_contains("audio 0 text start ch 0, offset 0"),
          "audio -> text start mapping shown");

    reading_set("read-01", 2, 1, 10);
    ab_poll_now();
    check(label_contains("Read-along: text ch 2 -> audio ch 1"),
          "mapped offset selects the next audio chapter");
    check(MockButton("Follow") != NULL, "Follow action appears for another mapped chapter");
    check(s.follow_target == 1, "Follow target is the mapped audio chapter");
    tap("Follow");
    check(g_mock_audio.book_queue.index == 1, "Follow starts the mapped audio chapter");
    ack();
    check(label_contains("RB"), "Follow chapter heading shown");
    check(label_contains("audio 1 text start ch 2, offset 10"),
          "audio -> text start shown after following");
    check(MockButton("Follow") == NULL, "Follow hides when already on the mapped chapter");

    /* Offset unknown falls back to the chapter start (offset 0). */
    reading_set("read-01", 2, 0, 0);
    ab_poll_now();
    check(label_contains("Read-along: text ch 2 -> audio ch 0"),
          "unknown reader offset uses the chapter start");
    check(MockButton("Follow") != NULL, "Follow appears for the chapter-start mapping");
    reading_set("read-01", 2, 1, 10);

    /* Mismatched identity falls back to audio-only with a warning. */
    reading_set("other-99", 2, 1, 10);
    ab_poll_now();
    check(label_contains("Read-along: off - reader book_id mismatch"),
          "mismatched reader book_id warns and disables association");
    check(MockButton("Follow") == NULL, "mismatched reader identity exposes no Follow");
    check(label_contains("Playing") && g_mock_audio.book_queue.index == 1,
          "audio keeps playing on a reader identity mismatch");
    reading_set(NULL, 2, 1, 10);
    ab_poll_now();
    check(label_contains("Read-along: off - reader has no book_id"),
          "reader without book_id falls back with a warning");
    reading_clear();
    ab_poll_now();
    check(label_contains("Read-along: off - no book open in mReader"),
          "no reader book open falls back with a warning");
    stop_and_back();

    /* EPUB spine mapping is parsed but disabled pending reader support. */
    reading_set("epub-01", 2, 0, 0);
    open_book("Epub Book");
    check(label_contains("Read-along: off - EPUB spine mapping pending reader support"),
          "EPUB spine mapping stays audio-only");
    check(label_contains("EPUB spine mapping not enabled: reader chapter index is not the OPF spine index yet"),
          "EPUB pending warning is shown");
    check(MockButton("Follow") == NULL, "EPUB mapping exposes no Follow");
    check(g_mock_audio.book_queue.count == 2, "EPUB book still plays");
    ack();
    check(label_contains("Playing"), "EPUB audio-only playback works");
    stop_and_back();

    /* Missing sidecar identity and missing text file both fall back. */
    reading_set("noside-01", 0, 0, 0);
    open_book("No Sidecar");
    check(label_contains("paired text has no book.json identity; audio only"),
          "missing text identity warns and falls back");
    check(label_contains("Read-along: off"), "missing text identity disables read-along");
    ack();
    check(label_contains("Playing"), "missing identity still plays audio");
    stop_and_back();
    open_book("No Text");
    check(label_contains("paired text file missing; audio only"),
          "missing paired text file warns and falls back");
    check(MockButton("Follow") == NULL, "missing text file exposes no Follow");
    ack();
    check(label_contains("Playing"), "missing text file still plays audio");
    stop_and_back();
    reading_clear();
}

/* ---------------------------------------------------- resume and relaunch */

static void test_resume_relaunch(void) {
    printf("== per-book resume, relaunch and service attach\n");
    MockInit(684, 1172, AB_CAPS_ALL, "en-US");
    MockSetTasks(false);
    seed_tree();
    seed_simple_book("Book A", "a-01", "Book A", "", 3);
    seed_simple_book("Book B", "b-01", "Book B", "", 2);
    check(launch_app() == 0, "resume launch returns 0");
    open_book("Book A");
    check(g_mock_audio.book_queue.count == 3 && g_mock_audio.book_queue.index == 0,
          "Book A starts at its first chapter");
    ack();
    setpos(600000, 90000);
    tap("Next");
    ack();
    setpos(600000, 45000);
    tap("Library");
    check(stamp_matches("Book A", 1, 45000), "Book A stamp captures chapter and position");
    check(g_mock_audio.active.source == MOS_AUDIO_SOURCE_BOOK,
          "leaving the player for the library does not stop the book");

    open_book("Book B");
    check(g_mock_audio.active.source == MOS_AUDIO_SOURCE_BOOK &&
              strstr(g_mock_audio.active.path, "Book B") != NULL,
          "opening Book B replaces the BOOK session");
    ack();
    setpos(300000, 10000);
    tap("Library");
    check(stamp_matches("Book B", 0, 10000), "Book B gets an independent stamp");

    open_book("Book A");
    check(g_mock_audio.book_queue.index == 1 &&
              strstr(g_mock_audio.active.path, "c02.mp3") != NULL,
          "Book A resumes at its stamped chapter");
    check(g_mock_audio.active.position_ms == 45000, "Book A seeks to its stamped position");
    check(g_mock_audio.book_queue.count == 3, "Book A restores its full queue");
    ack();
    check(label_contains("Ch 02"), "resumed chapter heading shown");
    check(stamp_matches("Book B", 0, 10000), "Book B stamp survives Book A playback");

    /* Live sync before close/suspend, then relaunch attaches to the service. */
    setpos(600000, 123456);
    mos_app_pause(NULL);
    check(stamp_matches("Book A", 1, 123456), "pause hook flushes the live timestamp");
    check(g_mock_audio.active.source == MOS_AUDIO_SOURCE_BOOK, "pause hook does not stop audio");
    check(relaunch_app() == 0, "relaunch returns 0 while the session is active");
    check(label_contains("Ch 02"), "relaunch attaches to the active book chapter");
    check(label_contains("Playing"), "relaunch observes the service state");
    check(MockButton("Library") != NULL && MockButton("Refresh") == NULL,
          "relaunch opens the player instead of the library");
    check(g_mock_audio.book_queue.index == 1 && g_mock_audio.book_queue.count == 3,
          "relaunch does not rebuild or replace the owned queue");
    check(g_mock_audio.active.position_ms == 123456, "relaunch does not restart the track");
    check(stamp_matches("Book A", 1, 123456), "relaunch does not disturb the stamp");

    tap("Stop");
    check(g_mock_audio.active.source == MOS_AUDIO_SOURCE_NONE, "Stop ends the session");
    check(relaunch_app() == 0, "relaunch after Stop returns 0");
    check(MockButton("Refresh") != NULL && MockButton("Library") == NULL,
          "relaunch with an idle session opens the library");
    open_book("Book A");
    check(g_mock_audio.book_queue.index == 1 &&
              g_mock_audio.active.position_ms == 123456,
          "library open restores chapter and position from the private stamp");
    ack();
    check(label_contains("Playing"), "restored Book A plays");
    check(stamp_matches("Book B", 0, 10000), "per-book stamps stay independent");
}

/* ------------------------------------------------ >16 chapters and fallback */

static void test_long_book_and_no_queue(void) {
    printf("== bounded >16 chapter windows and no-queue fallback\n");
    MockInit(684, 1172, AB_CAPS_ALL, "en-US");
    MockSetTasks(false);
    seed_tree();
    seed_simple_book("Long Book", "long-01", "Long Book", "", 18);
    check(launch_app() == 0, "long-book launch returns 0");
    open_book("Long Book");
    check(g_mock_audio.book_queue.count == 16 && g_mock_audio.book_queue.index == 0,
          "18 chapters use a bounded 16-entry window");
    check(strstr(g_mock_audio.book_queue.paths[0], "c01.mp3") != NULL &&
              strstr(g_mock_audio.book_queue.paths[15], "c16.mp3") != NULL,
          "first window holds chapters 1-16");
    ack();
    check(label_contains("Ch 01"), "first chapter heading shown");
    check(label_contains("16-entry queue window; next window continues only while open"),
          "the >16-chapter window limit is shown in the player");
    for (int i = 0; i < 15; ++i) {
        tap("Next");
        ab_poll_now();
    }
    check(g_mock_audio.book_queue.index == 15, "Next walks to the last entry of the window");
    ack();
    check(label_contains("Ch 16"), "window boundary chapter heading shown");
    /* A raw EOF at the window end only ends the service session; no app poll
     * means no automatic continuation across the unwindowed book. */
    check(g_mock_api.audio_seek_ms(NULL, 0xFFFFFFFFu) == MOS_OK,
          "simulate EOF at the end of the 16-entry window");
    check(g_mock_audio.active.source == MOS_AUDIO_SOURCE_BOOK &&
              g_mock_audio.active.state == MOS_AUDIO_PLAYBACK_IDLE,
          "window-end EOF ends the observed session");
    check(strstr(g_mock_audio.active.path, "c16.mp3") != NULL,
          "no cross-window advance happens without the app observing");
    mos_app_pause(NULL);
    ab_poll_now();
    check(g_mock_audio.active.state == MOS_AUDIO_PLAYBACK_IDLE &&
              strstr(g_mock_audio.active.path, "c16.mp3") != NULL,
          "a suspended app does not continue across the window boundary");
    mos_app_resume(NULL);
    check(g_mock_audio.book_queue.index == 14 &&
              strstr(g_mock_audio.book_queue.paths[14], "c17.mp3") != NULL,
          "app-open continuation starts the next window at chapter 17");
    check(g_mock_audio.book_queue.count == 16 &&
              strstr(g_mock_audio.book_queue.paths[0], "c03.mp3") != NULL,
          "second window is the next bounded 16-entry span");
    ack();
    check(label_contains("Ch 17"), "second window heading is chapter 17");
    tap("Next");
    ab_poll_now();
    ack();
    check(g_mock_audio.book_queue.index == 15 && label_contains("Ch 18"),
          "Next reaches chapter 18 inside the second window");
    check(g_mock_api.audio_seek_ms(NULL, 0xFFFFFFFFu) == MOS_OK,
          "simulate last-chapter EOF at the book end");
    ab_poll_now();
    check(label_contains("Ended"), "book end is observed as Ended");
    check(g_mock_audio.active.state == MOS_AUDIO_PLAYBACK_IDLE &&
              g_mock_audio.book_queue.index == 15,
          "no auto-advance past the last chapter");

    /* Queue-unavailable session host with a short table: direct play and
     * app-open EOF continuation only, never a background claim. */
    MockInit(684, 1172, AB_CAPS_ALL & ~(mos_caps_t)MOS_CAP_AUDIO_QUEUE, "en-US");
    MockSetTasks(false);
    g_mock_api.struct_size = (uint32_t)offsetof(struct mos_api, audio_queue_set);
    seed_tree();
    seed_simple_book("Plain", "plain-01", "Plain Book", "", 3);
    check(launch_app() == 0, "short-table no-queue launch returns 0");
    check(!s.caps.queue && s.caps.session, "short table keeps the session, not the queue");
    open_book("Plain Book");
    check(g_mock_audio.book_queue.count == 0 && g_mock_audio.active.source == MOS_AUDIO_SOURCE_BOOK,
          "no-queue host plays a direct BOOK chapter");
    check(strstr(g_mock_audio.active.path, "c01.mp3") != NULL, "direct play starts chapter 1");
    ack();
    check(label_contains("Playing"), "direct play reaches Playing");
    tap("Next");
    ab_poll_now();
    check(strstr(g_mock_audio.active.path, "c02.mp3") != NULL && g_mock_audio.book_queue.count == 0,
          "Next on a no-queue host starts the next chapter directly");
    ack();
    check(g_mock_api.audio_seek_ms(NULL, 0xFFFFFFFFu) == MOS_OK, "simulate direct-play EOF");
    check(g_mock_audio.active.state == MOS_AUDIO_PLAYBACK_IDLE &&
              strstr(g_mock_audio.active.path, "c02.mp3") != NULL,
          "direct-play EOF does not advance without app observation");
    ab_poll_now();
    check(strstr(g_mock_audio.active.path, "c03.mp3") != NULL,
          "app-open direct fallback advances to the next chapter");
    ack();
    check(label_contains("Ch 03"), "fallback advance heading shown");

    /* Queue-set refusal falls back to direct play with a clear message. */
    MockInit(684, 1172, AB_CAPS_ALL, "en-US");
    MockSetTasks(false);
    seed_tree();
    seed_simple_book("Refused", "refused-01", "Refused Book", "", 2);
    g_mock_api.audio_queue_set = failing_queue_set;
    check(launch_app() == 0, "queue-error launch returns 0");
    check(s.caps.queue, "queue fields present before the failing call");
    open_book("Refused Book");
    check(g_mock_audio.book_queue.count == 0 && g_mock_audio.active.source == MOS_AUDIO_SOURCE_BOOK,
          "queue-set error falls back to direct playback");
    check(strstr(g_mock_audio.active.path, "c01.mp3") != NULL, "fallback plays chapter 1");
    check(g_mock_toast_count > 0, "queue-set error is explained to the user");
    ack();
    check(label_contains("Playing"), "fallback direct playback reaches Playing");
    tap("Next");
    ab_poll_now();
    check(strstr(g_mock_audio.active.path, "c02.mp3") != NULL, "fallback Next starts chapter 2");
}

/* A 128-byte chapter title is allowed by book.json but a service title holds
 * 127: the queue/direct title must be bounded instead of failing playback. */
static void test_long_title_queue(void) {
    printf("== long chapter title bounds\n");
    MockInit(684, 1172, AB_CAPS_ALL, "en-US");
    MockSetTasks(false);
    seed_tree();
    char title[AB_TITLE_MAX + 1];
    for (int i = 0; i < AB_TITLE_MAX; ++i) {
        title[i] = 'T';
    }
    title[AB_TITLE_MAX] = '\0';
    char json[1024];
    snprintf(json, sizeof(json),
             "{\"version\":1,\"book_id\":\"longtitle-01\",\"title\":\"Long Title\","
             "\"chapters\":[{\"audio\":\"c01.mp3\",\"title\":\"%s\"}]}",
             title);
    seed_folder("Long Title");
    seed_file("Long Title", "c01.mp3");
    seed_json("Long Title", json);
    check(launch_app() == 0, "long-title launch returns 0");
    open_book("Long Title");
    check(g_mock_audio.book_queue.count == 1 && g_mock_audio.active.source == MOS_AUDIO_SOURCE_BOOK,
          "128-byte chapter title still builds and starts the queue");
    check(strlen(g_mock_audio.book_queue.titles[0]) == MOS_AUDIO_QUEUE_TITLE_MAX,
          "queue title is bounded to the service limit");
    ack();
    check(label_contains("Playing"), "long-title chapter plays");
}

/* ---------------------------------------------------------------- old host */

static void test_legacy_host(void) {
    printf("== old/short host (legacy audio group)\n");
    MockInit(684, 1172,
             AB_CAPS_ALL & ~(mos_caps_t)(MOS_CAP_AUDIO_SESSION | MOS_CAP_AUDIO_QUEUE |
                                         MOS_CAP_READING_CONTEXT),
             "en-US");
    MockSetTasks(false);
    g_mock_api.struct_size = (uint32_t)offsetof(struct mos_api, audio_play_session);
    seed_tree();
    MockFsAddDir("user/books");
    seed_folder("Legacy");
    seed_file("Legacy", "l1.mp3");
    seed_file("Legacy", "l2.mp3");
    seed_json("Legacy",
              "{\"version\":1,\"book_id\":\"legacy-01\",\"title\":\"Legacy Book\","
              "\"epub\":\"books/legacy.txt\",\"chapters\":["
              "{\"audio\":\"l1.mp3\",\"title\":\"L1\",\"chapter\":0},"
              "{\"audio\":\"l2.mp3\",\"title\":\"L2\",\"chapter\":1}]}");
    MockFsAddFile("user/books/legacy.txt", "synthetic legacy text\n");
    MockFsAddFile("user/books/legacy.txt.book.json", "{\"version\":1,\"book_id\":\"legacy-01\"}");
    check(launch_app() == 0, "legacy launch returns 0");
    check(s.caps.audio && !s.caps.session && !s.caps.queue && !s.caps.reading,
          "old table degrades to the legacy audio group");
    open_book("Legacy Book");
    check(g_mock_audio.active.source == MOS_AUDIO_SOURCE_MUSIC,
          "legacy play uses audio_play (source MUSIC on the mock)");
    check(g_mock_audio.book_queue.count == 0, "legacy path never sets a queue");
    check(label_contains("Read-along: off - reader context unavailable"),
          "missing reading context degrades honestly");
    ack();
    check(label_contains("Playing"), "legacy audio_info observed as Playing");
    setpos(60000, 5000);
    tap("+30s");
    check(g_mock_audio.active.position_ms == 35000, "legacy +30s uses audio_seek_ms");
    check(!s.caps.session && s.legacy_playing, "app tracks its own legacy play");

    mos_app_pause(NULL);
    check(g_mock_audio.active.source == MOS_AUDIO_SOURCE_MUSIC &&
              g_mock_audio.active.state == MOS_AUDIO_PLAYBACK_PLAYING,
          "legacy pause hook does not stop audio");
    mos_app_resume(NULL);
    check(label_contains("Playing"), "legacy resume observes Playing");

    tap("Pause");
    check(label_contains("Paused"), "legacy Pause observed");
    tap("Play");
    check(label_contains("Playing"), "legacy resume observed");
    tap("Next");
    ab_poll_now();
    check(strstr(g_mock_audio.active.path, "l2.mp3") != NULL, "legacy Next starts the next file");
    check(g_mock_audio.book_queue.count == 0, "legacy Next never uses a queue");
    ack();
    check(label_contains("Playing"), "legacy next chapter observed as Playing");

    /* A relaunch on an old host does not claim attach/background ownership. */
    g_mock_widget_count = 0;
    g_mock_row_count = 0;
    g_mock_toast_count = 0;
    check(launch_app() == 0, "legacy relaunch returns 0");
    check(MockButton("Refresh") != NULL && MockButton("Library") == NULL,
          "legacy relaunch shows the library, not an attached player");
    check(g_mock_audio.active.source == MOS_AUDIO_SOURCE_MUSIC,
          "legacy relaunch leaves the old audio alone");
    check(s.legacy_playing == false, "legacy relaunch does not claim the old session");

    open_book("Legacy Book");
    ack();
    tap("Stop");
    check(label_contains("Stopped") && g_mock_audio.active.source == MOS_AUDIO_SOURCE_NONE,
          "legacy Stop ends audio_play audio");
    check(!s.legacy_playing, "legacy Stop clears the local playing flag");
}

/* ------------------------------------------------------------- no audio */

static void test_no_audio(void) {
    printf("== no audio capability\n");
    MockInit(684, 1172,
             AB_CAPS_ALL & ~(mos_caps_t)(MOS_CAP_AUDIO | MOS_CAP_AUDIO_SESSION |
                                         MOS_CAP_AUDIO_QUEUE),
             "en-US");
    MockSetTasks(false);
    seed_tree();
    seed_simple_book("Silent", "silent-01", "Silent Book", "", 2);
    check(launch_app() == 0, "no-audio launch returns 0");
    check(row_contains("Silent Book (2 ch)"), "library still browses without audio");
    open_book("Silent Book");
    check(label_contains("Audio unavailable"), "no-audio state is explicit");
    int toasts = g_mock_toast_count;
    tap("Play");
    check(g_mock_toast_count > toasts, "Play without audio explains the failure");
    check(g_mock_audio.active.source == MOS_AUDIO_SOURCE_NONE, "no-audio Play starts nothing");
    check(MockButton("Speaker") != NULL, "player controls remain browsable without audio");
}

/* ---------------------------------------------------------------- layouts */

static void layout_case(int width, int height, const char* name) {
    printf("== layout %s\n", name);
    MockInit(width, height, AB_CAPS_ALL, "en-US");
    MockSetTasks(false);
    seed_tree();
    seed_simple_book("Layout", "layout-01", "Layout Book", "Layout Author", 2);
    check(launch_app() == 0, "layout launch returns 0");
    MockCheckBounds(width, height, "library widgets inside the drawable area");
    check(visible_buttons_ok(44), "library buttons are at least 44 px");
    check(visible_buttons_do_not_overlap(), "library buttons do not overlap");
    open_book("Layout Book");
    ack();
    check(label_contains("Ch 01"), "layout chapter heading shown");
    check(MockButton("Prev") != NULL && MockButton("Pause") != NULL &&
              MockButton("Next") != NULL && MockButton("Stop") != NULL &&
              MockButton("-30s") != NULL && MockButton("+30s") != NULL &&
              MockButton("Speaker") != NULL && MockButton("Library") != NULL,
          "all player controls are present");
    check(label_contains("Read-along: off"), "read-along state line present");
    check(visible_buttons_ok(44), "player buttons are at least 44 px");
    check(visible_buttons_do_not_overlap(), "player buttons do not overlap");
    MockCheckBounds(width, height, "player widgets inside the drawable area");
}

static void test_layouts(void) {
    layout_case(684, 1172, "portrait");
    layout_case(800, 480, "landscape");
}

int main(void) {
    test_parser();
    test_library_states();
    test_fallback_natural();
    test_json_fallbacks();
    test_playback_controls();
    test_readalong();
    test_resume_relaunch();
    test_long_book_and_no_queue();
    test_long_title_queue();
    test_legacy_host();
    test_no_audio();
    test_layouts();
    printf("audiobooks host checks: %d, failures: %d\n", g_checks, MockFailures());
    return MockFailures() == 0 ? 0 : 1;
}
