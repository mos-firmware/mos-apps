/*
 * store_file_fault_test.c — Flashcards store file-byte fault test (not shipped).
 *
 * Unlike the in-memory mock, this host backs file_* with real stdio files in a
 * temporary directory and reads the actual cards.jsonl bytes back after:
 *   - a successful save (baseline)
 *   - a short write followed by a write error
 *   - a forced file_rename failure with an existing live cards.jsonl
 *   - a successful atomic replacement
 * It fails if any failure path removes or modifies the previous live file.
 *
 * Run: sh apps/flashcards/tests/run_capture.sh
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "mos_api.h"
#include "fc_sched.h"
#include "fc_store.h"

static char g_root[256];
static int g_failures;
static bool g_fail_rename;
static int32_t g_write_allow = -1;
static bool g_removed_live;

static void CheckBool(bool ok, const char* what) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) {
        ++g_failures;
    }
}

static void FullPath(const char* rel, char* out, size_t cap) {
    snprintf(out, cap, "%s/%s", g_root, rel);
}

static bool FileExists(const char* rel) {
    char full[512];
    FILE* f;
    FullPath(rel, full, sizeof(full));
    f = fopen(full, "rb");
    if (f == NULL) {
        return false;
    }
    fclose(f);
    return true;
}

static int32_t ReadRaw(const char* rel, char* out, size_t cap) {
    char full[512];
    FILE* f;
    size_t n;
    FullPath(rel, full, sizeof(full));
    out[0] = '\0';
    f = fopen(full, "rb");
    if (f == NULL) {
        return -1;
    }
    n = fread(out, 1, cap - 1, f);
    out[n] = '\0';
    fclose(f);
    return (int32_t)n;
}

static void* FOpen(void* host, const char* path, uint32_t flags) {
    char full[512];
    bool read = (flags & MOS_FILE_READ) != 0;
    bool write = (flags & MOS_FILE_WRITE) != 0;
    bool create = (flags & MOS_FILE_CREATE) != 0;
    bool trunc = (flags & MOS_FILE_TRUNCATE) != 0;
    bool append = (flags & MOS_FILE_APPEND) != 0;
    const char* mode = NULL;
    FILE* f;
    (void)host;
    if (path == NULL) {
        return NULL;
    }
    FullPath(path, full, sizeof(full));
    if (read && !write) {
        mode = "rb";
    } else if (write) {
        if (trunc) {
            mode = "wb";
        } else if (append) {
            mode = "ab";
        } else if (FileExists(path)) {
            mode = "r+b";
        } else if (create) {
            mode = "wb";
        } else {
            mode = "r+b";
        }
    } else {
        return NULL;
    }
    f = fopen(full, mode);
    return f;
}

static int32_t FRead(void* host, void* fp, void* buf, uint32_t bytes) {
    FILE* f = (FILE*)fp;
    size_t n;
    (void)host;
    if (f == NULL) {
        return -1;
    }
    n = fread(buf, 1, (size_t)bytes, f);
    if (n == 0 && ferror(f)) {
        return -1;
    }
    return (int32_t)n;
}

static int32_t FWrite(void* host, void* fp, const void* buf, uint32_t bytes) {
    FILE* f = (FILE*)fp;
    size_t want = (size_t)bytes;
    size_t n;
    (void)host;
    if (f == NULL) {
        return -1;
    }
    if (g_write_allow == 0) {
        return -1;
    }
    if (g_write_allow > 0) {
        if (want > (size_t)g_write_allow) {
            want = (size_t)g_write_allow;
        }
        g_write_allow -= (int32_t)want;
    }
    n = fwrite(buf, 1, want, f);
    if (n == 0 && want > 0) {
        return -1;
    }
    return (int32_t)n;
}

static void FClose(void* host, void* fp) {
    (void)host;
    if (fp != NULL) {
        fclose((FILE*)fp);
    }
}

static mos_result_t FRemove(void* host, const char* path) {
    char full[512];
    (void)host;
    if (path == NULL) {
        return MOS_ERR_INVALID;
    }
    if (strcmp(path, "cards.jsonl") == 0) {
        g_removed_live = true;
    }
    FullPath(path, full, sizeof(full));
    (void)remove(full);
    return MOS_OK;
}

static mos_result_t FRename(void* host, const char* from, const char* to) {
    char full_from[512];
    char full_to[512];
    (void)host;
    if (from == NULL || to == NULL) {
        return MOS_ERR_INVALID;
    }
    if (g_fail_rename) {
        return MOS_ERR_IO;
    }
    FullPath(from, full_from, sizeof(full_from));
    FullPath(to, full_to, sizeof(full_to));
    return rename(full_from, full_to) == 0 ? MOS_OK : MOS_ERR_IO;
}

static void MakeCard(FcCard* card, const char* front, const char* back, const char* deck,
                     int32_t day) {
    memset(card, 0, sizeof(*card));
    snprintf(card->front, sizeof(card->front), "%s", front);
    snprintf(card->back, sizeof(card->back), "%s", back);
    snprintf(card->deck, sizeof(card->deck), "%s", deck);
    fc_new_card(card, day);
}

int main(void) {
    const char* tmpdir = getenv("TMPDIR");
    struct mos_api api;
    FcCard one;
    FcCard two[2];
    char base[4096];
    char now[4096];
    char full[512];
    int32_t count = 0;
    FcLoadResult load;
    bool ok;

    if (tmpdir == NULL || tmpdir[0] == '\0') {
        tmpdir = "/tmp";
    }
    snprintf(g_root, sizeof(g_root), "%s/flashcards_filefault_%ld", tmpdir, (long)getpid());
    if (mkdir(g_root, 0700) != 0 && errno != EEXIST) {
        printf("FAIL  could not create temp dir %s\n", g_root);
        return 1;
    }
    FullPath("cards.jsonl", full, sizeof(full));
    (void)remove(full);
    FullPath("cards.jsonl.tmp", full, sizeof(full));
    (void)remove(full);

    memset(&api, 0, sizeof(api));
    api.abi_version = MOS_ABI_VERSION;
    api.struct_size = (uint32_t)sizeof(api);
    api.caps = MOS_CAP_STORAGE;
    api.file_open = FOpen;
    api.file_read = FRead;
    api.file_write = FWrite;
    api.file_close = FClose;
    api.file_remove = FRemove;
    api.file_rename = FRename;

    printf("flashcards real-file store fault test: ABI %d\n", MOS_ABI_VERSION);
    MakeCard(&one, "front one", "back one", "test", 20801);
    MakeCard(&two[0], "front one", "back one", "test", 20801);
    MakeCard(&two[1], "front two", "back two", "other", 20801);

    /* Baseline real save and raw byte read. */
    printf("\n-- baseline real-file save --\n");
    ok = fc_save(&api, &one, 1);
    CheckBool(ok, "baseline fc_save succeeds");
    CheckBool(FileExists("cards.jsonl"), "baseline cards.jsonl exists on disk");
    CheckBool(!FileExists("cards.jsonl.tmp"), "baseline leaves no temp file");
    CheckBool(ReadRaw("cards.jsonl", base, sizeof(base)) > 0, "baseline raw bytes readable");
    CheckBool(strstr(base, "\"f\":\"front one\"") != NULL &&
                  strstr(base, "\"b\":\"back one\"") != NULL &&
                  strstr(base, "\"d\":\"test\"") != NULL,
              "baseline bytes contain card JSON fields");

    /* Short write: partial positive write then -1. */
    printf("\n-- forced short write leaves live bytes untouched --\n");
    g_write_allow = 7;
    g_removed_live = false;
    ok = fc_save(&api, two, 2);
    g_write_allow = -1;
    CheckBool(!ok, "short-write fc_save reports failure");
    CheckBool(ReadRaw("cards.jsonl", now, sizeof(now)) > 0 && strcmp(now, base) == 0,
              "short write preserves exact previous cards.jsonl bytes");
    CheckBool(!g_removed_live, "short write never removes live cards.jsonl");
    CheckBool(!FileExists("cards.jsonl.tmp"), "short write removes temp file only");

    /* Forced rename failure with an existing destination: the old fallback
     * would unlink cards.jsonl; the fixed store must leave it untouched. */
    printf("\n-- forced rename failure preserves live file --\n");
    g_fail_rename = true;
    g_removed_live = false;
    ok = fc_save(&api, two, 2);
    g_fail_rename = false;
    CheckBool(!ok, "rename-failure fc_save reports failure");
    CheckBool(!g_removed_live, "rename failure never removes live cards.jsonl");
    CheckBool(FileExists("cards.jsonl"), "cards.jsonl still exists after rename failure");
    CheckBool(ReadRaw("cards.jsonl", now, sizeof(now)) > 0 && strcmp(now, base) == 0,
              "rename failure preserves exact previous cards.jsonl bytes");
    CheckBool(!FileExists("cards.jsonl.tmp"), "rename failure removes temp file only");

    /* Normal replacement still works and loads back. */
    printf("\n-- successful replacement after failures --\n");
    ok = fc_save(&api, two, 2);
    CheckBool(ok, "normal replacement fc_save succeeds");
    CheckBool(!FileExists("cards.jsonl.tmp"), "successful save leaves no temp file");
    CheckBool(ReadRaw("cards.jsonl", now, sizeof(now)) > 0, "replaced raw bytes readable");
    CheckBool(strstr(now, "front one") != NULL && strstr(now, "front two") != NULL &&
                  strstr(now, "\"d\":\"other\"") != NULL,
              "replaced file contains both complete cards");
    memset(&load, 0, sizeof(load));
    ok = fc_load(&api, two, 2, &count, &load);
    CheckBool(ok && count == 2 && load.corrupt_lines == 0, "replaced file loads two good cards");
    CheckBool(count == 2 && strcmp(two[1].front, "front two") == 0 &&
                  strcmp(two[1].deck, "other") == 0,
              "loaded replaced cards match saved content");
    CheckBool(!load.overflow, "a deck within the cap is not flagged as overflow");

    /* Valid cards past the cap are left out of the model: the load must say
     * so, or the app's next whole-deck save would delete them. */
    printf("\n-- cards past the cap are flagged --\n");
    memset(&load, 0, sizeof(load));
    ok = fc_load(&api, &one, 1, &count, &load);
    CheckBool(ok && count == 1, "capped load keeps the first card");
    CheckBool(load.overflow, "capped load reports overflow");

    /* Raw check that tmp write error did not truncate live destination. */
    FullPath("cards.jsonl", full, sizeof(full));
    (void)remove(full);
    FullPath("cards.jsonl.tmp", full, sizeof(full));
    (void)remove(full);
    (void)rmdir(g_root);

    printf("\n%s (%d failure%s)\n", g_failures == 0 ? "ALL PASS" : "FAILURES", g_failures,
           g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
