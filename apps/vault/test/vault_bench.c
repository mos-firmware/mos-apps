/*
 * Vault — index benchmark: real files, real dir_list/file_* calls, no UI.
 *
 *   test/mk_vault.py /tmp/vaultbench 500
 *   cc -O2 -I mos/sdk/include test/vault_bench.c vault_index.c vault_md.c vault_util.c \
 *      -o /tmp/vault_bench
 *   /tmp/vault_bench /tmp/vaultbench
 *
 * The metrics are what the app pays on first launch (fingerprint + scan +
 * save) and on every later launch (load). Metrics are 8 px/char here; the
 * device's fonts change layout, not the index.
 */
#define _POSIX_C_SOURCE 200809L

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "mos_api.h"
#include "vault.h"
#include "vault_index.h"
#include "vault_render.h"
#include "vault_util.h"

static char g_root[512];
static v_index_t g_ix;
static v_index_t g_ix2;

static double NowMs(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static void Full(char* out, int32_t cap, const char* path) {
    snprintf(out, (size_t)cap, "%s/%s", g_root, path);
}

static int32_t BenchDirCreate(void* host, const char* path) {
    char full[600];
    (void)host;
    Full(full, (int32_t)sizeof(full), path);
    for (char* p = full + strlen(g_root) + 1; *p != '\0'; ++p) {
        if (*p == '/') {
            *p = '\0';
            mkdir(full, 0755);
            *p = '/';
        }
    }
    mkdir(full, 0755);
    return MOS_OK;
}

static int32_t BenchDirList(void* host, const char* path, void* out, uint32_t max_bytes) {
    char full[600];
    DIR* dir;
    struct dirent* ent;
    int32_t len = 0;
    int32_t cap;
    char* o = (char*)out;
    (void)host;
    if (out == NULL || max_bytes < 4) {
        return MOS_ERR_INVALID;
    }
    Full(full, (int32_t)sizeof(full), path);
    dir = opendir(full);
    if (dir == NULL) {
        return MOS_ERR_IO;
    }
    cap = (int32_t)max_bytes - 1;
    o[len++] = '[';
    while ((ent = readdir(dir)) != NULL) {
        char item[900];
        char child[1400];
        struct stat st;
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        snprintf(child, sizeof(child), "%s/%s", full, ent->d_name);
        if (stat(child, &st) != 0) {
            continue;
        }
        if (len > 1 && len < cap) {
            o[len++] = ',';
        }
        snprintf(item, sizeof(item), "{\"name\":\"%s\",\"type\":\"%s\",\"size\":%ld}", ent->d_name,
                 S_ISDIR(st.st_mode) ? "dir" : "file", (long)st.st_size);
        for (const char* s = item; *s != '\0'; ++s) {
            if (len < cap) {
                o[len++] = *s;
            }
        }
    }
    closedir(dir);
    if (len < cap) {
        o[len++] = ']';
    }
    o[len] = '\0';
    return len;
}

typedef struct {
    FILE* f;
} BFile;

static BFile g_files[16];

static void* BenchFileOpen(void* host, const char* path, uint32_t flags) {
    char full[700];
    BFile* slot = NULL;
    FILE* f;
    (void)host;
    Full(full, (int32_t)sizeof(full), path);
    for (int i = 0; i < (int)(sizeof(g_files) / sizeof(g_files[0])); ++i) {
        if (g_files[i].f == NULL) {
            slot = &g_files[i];
            break;
        }
    }
    if (slot == NULL) {
        return NULL;
    }
    if ((flags & (MOS_FILE_WRITE | MOS_FILE_CREATE | MOS_FILE_TRUNCATE)) != 0) {
        f = fopen(full, "wb");
    } else if ((flags & MOS_FILE_APPEND) != 0) {
        f = fopen(full, "ab");
    } else {
        f = fopen(full, "rb");
    }
    if (f == NULL) {
        return NULL;
    }
    slot->f = f;
    return slot;
}

static int32_t BenchFileRead(void* host, void* file, void* buffer, uint32_t bytes) {
    BFile* b = (BFile*)file;
    (void)host;
    if (b == NULL || b->f == NULL) {
        return -1;
    }
    return (int32_t)fread(buffer, 1, bytes, b->f);
}

static int32_t BenchFileWrite(void* host, void* file, const void* buffer, uint32_t bytes) {
    BFile* b = (BFile*)file;
    (void)host;
    if (b == NULL || b->f == NULL) {
        return -1;
    }
    return (int32_t)fwrite(buffer, 1, bytes, b->f);
}

static int32_t BenchFileSeek(void* host, void* file, int64_t offset, int whence) {
    BFile* b = (BFile*)file;
    (void)host;
    if (b == NULL || b->f == NULL) {
        return -1;
    }
    if (fseek(b->f, (long)offset, whence) != 0) {
        return -1;
    }
    return (int32_t)ftell(b->f);
}

static int64_t BenchFileSize(void* host, void* file) {
    BFile* b = (BFile*)file;
    long at;
    long end;
    (void)host;
    if (b == NULL || b->f == NULL) {
        return -1;
    }
    at = ftell(b->f);
    if (fseek(b->f, 0, SEEK_END) != 0) {
        return -1;
    }
    end = ftell(b->f);
    fseek(b->f, at, SEEK_SET);
    return end;
}

static void BenchFileClose(void* host, void* file) {
    BFile* b = (BFile*)file;
    (void)host;
    if (b != NULL && b->f != NULL) {
        fclose(b->f);
        b->f = NULL;
    }
}

static mos_result_t BenchFileRemove(void* host, const char* path) {
    char full[700];
    (void)host;
    Full(full, (int32_t)sizeof(full), path);
    return remove(full) == 0 ? MOS_OK : MOS_ERR_IO;
}

static mos_result_t BenchFileRename(void* host, const char* from, const char* to) {
    char a[700];
    char b[700];
    (void)host;
    Full(a, (int32_t)sizeof(a), from);
    Full(b, (int32_t)sizeof(b), to);
    return rename(a, b) == 0 ? MOS_OK : MOS_ERR_IO;
}

static void BenchMeasure(void* host, const void* font, const char* text, int32_t max_w, int32_t* w,
                         int32_t* h) {
    (void)host;
    (void)font;
    if (w != NULL) {
        *w = (int32_t)strlen(text) * 8;
        if (max_w > 0 && *w > max_w) {
            *w = max_w;
        }
    }
    if (h != NULL) {
        *h = 20;
    }
}

static int32_t BenchWrap(void* host, const void* font, const char* text, int32_t width, int32_t* off,
                         int32_t max) {
    int32_t len = (int32_t)strlen(text);
    int32_t max_chars = width / 8;
    int32_t n = 0;
    int32_t at = 0;
    (void)host;
    (void)font;
    if (off == NULL || max <= 0) {
        return 0;
    }
    if (max_chars < 1) {
        max_chars = 1;
    }
    while (at < len && n < max) {
        int32_t take = 0;
        off[n++] = at;
        while (at + take < len && text[at + take] != '\n' && take < max_chars) {
            ++take;
        }
        if (at + take < len && text[at + take] == '\n') {
            at += take + 1;
            continue;
        }
        if (at + take >= len) {
            break;
        }
        int32_t brk = take;
        while (brk > 0 && text[at + brk] != ' ') {
            --brk;
        }
        at += brk > 0 ? brk + 1 : take;
    }
    return n;
}

static int64_t BenchTime(void* host) {
    (void)host;
    return (int64_t)time(NULL);
}

static struct mos_api g_api = {
    .abi_version = MOS_ABI_VERSION,
    .struct_size = sizeof(struct mos_api),
    .caps = MOS_CAP_UI | MOS_CAP_FONTS | MOS_CAP_STORAGE | MOS_CAP_CANVAS,
    .language = "en-US",
    .width = 684,
    .height = 1216,
    .dir_list = BenchDirList,
    .file_open = BenchFileOpen,
    .file_read = BenchFileRead,
    .file_write = BenchFileWrite,
    .file_seek = BenchFileSeek,
    .file_size = BenchFileSize,
    .file_close = BenchFileClose,
    .file_remove = BenchFileRemove,
    .file_rename = BenchFileRename,
    .dir_create = BenchDirCreate,
    .text_measure = BenchMeasure,
    .text_wrap = BenchWrap,
    .time_epoch = BenchTime,
};

int main(int argc, char** argv) {
    uint64_t hash = 0;
    int32_t files = 0;
    bool truncated = false;
    double t0;
    double t1;
    int64_t index_bytes = 0;
    v_hit_t hits[200];
    int hit_count;
    char index_path[700];
    struct stat st;

    if (argc < 2) {
        printf("usage: %s <app-root-with-vault/>\n", argv[0]);
        return 2;
    }
    snprintf(g_root, sizeof(g_root), "%s", argv[1]);
    printf("root:        %s\n", g_root);
    printf("index size:  %u bytes (in RAM, sizeof v_index_t)\n", (unsigned)sizeof(v_index_t));

    t0 = NowMs();
    int32_t rc = v_index_fingerprint(&g_api, NULL, &hash, &files, &truncated);
    t1 = NowMs();
    printf("fingerprint: %.1f ms, %d .md files%s\n", t1 - t0, files, truncated ? " (truncated)" : "");
    if (rc != MOS_OK) {
        printf("fingerprint failed: %d\n", (int)rc);
        return 1;
    }

    t0 = NowMs();
    rc = v_index_scan(&g_api, NULL, &g_ix, hash, NULL, NULL, files);
    t1 = NowMs();
    if (rc != MOS_OK) {
        printf("scan failed: %d\n", (int)rc);
        return 1;
    }
    {
        uint32_t words = 0;
        for (uint32_t i = 0; i < g_ix.word_used; ++i) {
            if (g_ix.words[i] == '\n') {
                ++words;
            }
        }
        printf("scan:        %.1f ms (cold), %d notes, %d tags, %d links, %d backlinks\n", t1 - t0,
               g_ix.note_count, g_ix.tag_count, g_ix.link_count, g_ix.backlink_count);
        printf("             %u words indexed, %u/%u bytes of the word pool%s\n", words,
               (unsigned)g_ix.word_used, (unsigned)V_WORD_POOL_MAX,
               g_ix.words_truncated ? " (FULL)" : "");
    }
    printf("             skipped %d large, %d unreadable, %d folder errors\n", g_ix.skipped_large,
           g_ix.unreadable, g_ix.dirs_failed);

    t0 = NowMs();
    (void)v_index_scan(&g_api, NULL, &g_ix, hash, NULL, NULL, files);
    t1 = NowMs();
    printf("rescan:      %.1f ms (when the listing changed)\n", t1 - t0);

    t0 = NowMs();
    rc = v_index_save(&g_api, NULL, &g_ix);
    t1 = NowMs();
    Full(index_path, (int32_t)sizeof(index_path), V_INDEX_PATH);
    if (stat(index_path, &st) == 0) {
        index_bytes = st.st_size;
    }
    printf("save:        %.1f ms, index/vault.idx = %ld bytes%s\n", t1 - t0, (long)index_bytes,
           rc != MOS_OK ? " (FAILED)" : "");

    t0 = NowMs();
    rc = v_index_load(&g_api, NULL, &g_ix2);
    t1 = NowMs();
    printf("load:        %.1f ms, %d notes%s\n", t1 - t0, rc == MOS_OK ? g_ix2.note_count : -1,
           rc != MOS_OK ? " (FAILED)" : "");

    t0 = NowMs();
    hit_count = v_index_search(&g_ix, "network", hits, 200);
    t1 = NowMs();
    printf("search:      %.1f ms for \"network\" -> %d hits\n", t1 - t0, hit_count);
    t0 = NowMs();
    hit_count = v_index_search(&g_ix, "project mos", hits, 200);
    t1 = NowMs();
    printf("search:      %.1f ms for \"project mos\" -> %d hits\n", t1 - t0, hit_count);

    /* Layout timing on one real note (8 px/char metrics, so it is indicative). */
    {
        static v_doc_t doc;
        static v_layout_t layout;
        static char note_text[V_NOTE_BODY_MAX + 1];
        v_fonts_t fonts;
        for (int i = 0; i < V_FONT_COUNT; ++i) {
            fonts.f[i] = (const void*)1;
        }
        int32_t pick = 0;
        for (int32_t i = 1; i < g_ix.note_count; ++i) {
            if (g_ix.notes[i].bytes > g_ix.notes[pick].bytes) {
                pick = i;
            }
        }
        if (g_ix.note_count > 0) {
            char full[700];
            char app_path[V_PATH_MAX];
            int32_t got = 0;
            v_copy(app_path, (int32_t)sizeof(app_path), V_VAULT_DIR);
            v_append_ch(app_path, (int32_t)sizeof(app_path), '/');
            v_append(app_path, (int32_t)sizeof(app_path), g_ix.notes[pick].path);
            Full(full, (int32_t)sizeof(full), app_path);
            FILE* f = fopen(full, "rb");
            if (f != NULL) {
                got = (int32_t)fread(note_text, 1, V_NOTE_BODY_MAX, f);
                fclose(f);
            }
            note_text[got > 0 ? got : 0] = '\0';
            t0 = NowMs();
            v_doc_parse(&doc, note_text, got, NULL, NULL);
            v_layout_build(&g_api, NULL, &doc, &fonts, &layout, 628, 972);
            t1 = NowMs();
            printf("layout:      %.1f ms for %s (%d blocks, %d lines, %d pages)\n", t1 - t0,
                   g_ix.notes[pick].path, doc.block_count, layout.line_count, layout.page_count);
        }
    }
    return 0;
}
