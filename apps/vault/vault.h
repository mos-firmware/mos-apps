/*
 * Vault — the model of an Obsidian-style folder, not a clone of Obsidian.
 *
 * The vault is a plain folder of Markdown files under the app's data root:
 *
 *   apps/vault/vault/                    <- the user's folder, nothing else in it
 *     .obsidian/                         <- created by their PC copy of Obsidian
 *     Notes/Some note.md
 *
 * Everything this app needs to remember lives *outside* that folder:
 *
 *   index/vault.idx                      binary index (path, title, tags, links, words)
 *   state/recent.txt                     notes opened on this device, newest first
 *
 * That split is what makes the folder portable: copy `vault/` to a computer,
 * add `.obsidian/`, open it in Obsidian. This app never writes inside `vault/`
 * and never creates a dotfolder there. v1 is a reader; v2 is an editor.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define V_APP_NAME "Vault"
#define V_APP_VERSION "0.2.1"

/* App-relative paths. The runtime maps these under the app's data folder.
 * The canonical notebook is the shared user/notes tree (Vault is a consumer). */
#define V_VAULT_DIR "user/notes"
#define V_LEGACY_VAULT_DIR "vault"
#define V_INDEX_DIR "index"
#define V_INDEX_PATH "index/vault.idx"
#define V_INDEX_TMP "index/vault.tmp"
#define V_STATE_DIR "state"
#define V_RECENT_PATH "state/recent.txt"

/* The same folder as seen from a PC over USB MSC. A hint for the user, not a
 * path the app opens (the app can only use app-relative paths). */
#define V_VAULT_HINT "metalio/e-ink/apps/vault/data/vault/"

/* ------------------------------------------------------------- budgets */

#define V_PATH_MAX 192        /* vault-relative path, "a/b/c.md" */
#define V_TITLE_MAX 96
#define V_TAG_MAX 32
#define V_LINK_MAX 120        /* a link target as typed */
#define V_NAME_MAX 64         /* one folder or file name while walking */

#define V_MAX_NOTES 2000      /* scan cap; extra notes are counted, not indexed */
#define V_MAX_TAGS 4096       /* unique tags */
#define V_MAX_LINKS 4096      /* link occurrences, all notes together */
#define V_MAX_BACKLINKS 8192  /* reverse entries, all notes together */
#define V_WORD_POOL_MAX (768 * 1024)
#define V_WORDS_PER_NOTE 300  /* unique search words indexed per note */
#define V_WORD_MAX 24
#define V_TAGS_PER_NOTE 16

#define V_NOTE_SKIP_BYTES (256 * 1024)   /* files larger than this are listed, not parsed */
#define V_NOTE_READ_MAX (128 * 1024)     /* body bytes read per note */
#define V_NOTE_BODY_MAX (128 * 1024)     /* shown in the note view */
#define V_SCAN_CHUNK 16384

#define V_MAX_DIR_DEPTH 16    /* nested folders; deeper paths are skipped */
#define V_MAX_DIRS 768        /* directories visited per walk (loop guard) */
#define V_DIR_LIST_MAX 32768  /* dir_list JSON buffer per folder */
#define V_MAX_ENTRIES 512     /* entries read per folder */

#define V_RECENT_MAX 40

/* Note flags */
enum {
    V_NOTE_OK = 0,
    V_NOTE_UNREADABLE = 1u << 0,   /* listed but could not be opened/read */
    V_NOTE_LARGE = 1u << 1,        /* over V_NOTE_SKIP_BYTES, not parsed */
    V_NOTE_TRUNCATED = 1u << 2,    /* parsed only the first V_NOTE_READ_MAX bytes */
    V_NOTE_NO_TITLE = 1u << 3,     /* no heading; filename used as title */
};

typedef struct {
    char path[V_PATH_MAX];   /* vault-relative, '/'-separated, ".md" kept */
    char title[V_TITLE_MAX];
    uint32_t bytes;
    uint32_t word_start;     /* byte range in the word pool, '\n'-separated */
    uint32_t word_end;
    uint16_t tag_count;      /* ids in index.note_tags[note][0..count) */
    uint16_t link_start;     /* into index links[] */
    uint16_t link_count;
    uint16_t back_start;     /* into index backlinks[] */
    uint16_t back_count;
    uint8_t flags;
} v_note_t;

/* How a link was written, so the UI can show the right marker and rebuild the
 * editor's text byte-for-byte later. */
enum {
    V_LINK_WIKI = 0,     /* [[target]] / [[target|alias]] */
    V_LINK_MD = 1,       /* [text](relative/other.md) */
};

typedef struct {
    char target[V_LINK_MAX];
    uint16_t note;       /* resolved note id + 1; 0 = unresolved */
    uint16_t ambiguous;  /* how many notes matched (0 = none, 1 = unique) */
    uint8_t kind;        /* V_LINK_WIKI / V_LINK_MD */
} v_link_t;

typedef struct {
    v_note_t notes[V_MAX_NOTES];
    int32_t note_count;

    char tags[V_MAX_TAGS][V_TAG_MAX];
    uint16_t tag_use[V_MAX_TAGS];
    int32_t tag_count;

    /* Per note tag ids. Tags are interned globally, so a note's tags are not
     * contiguous in tags[]; this keeps the mapping without a per-note list. */
    uint16_t note_tags[V_MAX_NOTES][V_TAGS_PER_NOTE];

    v_link_t links[V_MAX_LINKS];
    int32_t link_count;

    char words[V_WORD_POOL_MAX];
    uint32_t word_used;

    uint16_t backlinks[V_MAX_BACKLINKS];
    int32_t backlink_count;

    uint64_t listing_hash;   /* order-independent hash of (path, size) of every .md */
    int64_t built_epoch;
    int32_t skipped_large;
    int32_t unreadable;
    int32_t dirs_failed;     /* folders that could not be listed */
    bool notes_truncated;    /* hit V_MAX_NOTES */
    bool words_truncated;    /* word pool full; search covers less */
    bool dirs_truncated;     /* too deep / too many folders / listing cut */
} v_index_t;
