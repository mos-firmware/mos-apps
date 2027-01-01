/* wiki_offline.c - see wiki_offline.h.
 *
 * Reads the app's .moswiki v1/v2 pack format from packs/ or sd/wikipedia/ on
 * the card. Everything is streamed through small static buffers; no malloc, no
 * large heap use. Offsets are read from the file header and bounds-checked
 * before use. Keep the tokenizer, varints and record layouts in sync with
 * tools/make_offline_pack.py.
 */
#include "wiki_offline.h"

#include <string.h>

#include "wiki_text.h"

#define PACK_HEADER_SIZE 128
#define PACK_MAGIC "MOSWIKI1"
#define PACK_VERSION 1u
#define PACK_VERSION_LINKS 2u
#define PACK_DIR "sd/wikipedia"
#define PACK_LOCAL_DIR "packs"

#define REC_HEADER 24
#define MAX_TITLE_BYTES 255
#define MAX_DESC_BYTES 199
#define MAX_LEMMA_BYTES 32
#define MAX_REC_BYTES (REC_HEADER + MAX_TITLE_BYTES + MAX_DESC_BYTES)
#define MAX_LEMMA_REC (REC_HEADER + MAX_LEMMA_BYTES)

#define QUERY_MAX_TOKENS 12
#define QUERY_MAX_TERMS 4
#define POSTBUF 256

static const struct mos_api* A;
static void* H;

static WikiPack g_packs[WIKI_PACK_MAX];
static int g_pack_count;
/* Languages already tried as sd/wikipedia/<lang>.moswiki when discovery had
 * no match, so online editions do not hit the card on every search. */
static char g_missed[WIKI_PACK_MAX][WIKI_LANG_MAX];
static int g_missed_count;

static uint8_t g_hdr[PACK_HEADER_SIZE];
static uint8_t g_meta[96];
static uint8_t g_rec[MAX_REC_BYTES];
static uint8_t g_lrec[MAX_LEMMA_REC];

/* ---------------------------------------------------------------- byte IO */

static uint16_t Rd16(const uint8_t* p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t Rd32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t Rd64(const uint8_t* p) {
    return (uint64_t)Rd32(p) | ((uint64_t)Rd32(p + 4) << 32);
}

/* Read exactly n bytes at absolute offset; returns bytes read (-1 on error). */
static int ReadAt(void* f, uint64_t off, void* buf, uint32_t n) {
    if (f == NULL || buf == NULL || off > 0x7fffffffu) {
        return -1;
    }
    if (A == NULL || A->file_seek == NULL || A->file_read == NULL) {
        return -1;
    }
    if (A->file_seek(H, f, (int64_t)off, 0) < 0) {
        return -1;
    }
    int got = 0;
    while (got < (int)n) {
        int32_t r = A->file_read(H, f, (uint8_t*)buf + got, n - (uint32_t)got);
        if (r <= 0) {
            break;
        }
        got += (int)r;
    }
    return got;
}

static void CloseFile(void* f) {
    if (f != NULL && A != NULL && A->file_close != NULL) {
        A->file_close(H, f);
    }
}

/* ------------------------------------------------------------- discovery */

static bool ValidName(const char* name, int len) {
    static const char kSuffix[] = ".moswiki";
    int sn = (int)sizeof(kSuffix) - 1;
    if (len <= sn || len > 63) {
        return false;
    }
    if (strncmp(name + len - sn, kSuffix, (size_t)sn) != 0) {
        return false;
    }
    for (int i = 0; i < len; ++i) {
        char c = name[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '.' || c == '_' || c == '-';
        if (!ok) {
            return false;
        }
    }
    return true;
}

static bool LoadPackPath(const char* path) {
    if (A == NULL || A->file_open == NULL || A->file_size == NULL ||
        path == NULL || strlen(path) >= 96) {
        return false;
    }
    void* f = A->file_open(H, path, MOS_FILE_READ);
    if (f == NULL) {
        return false;
    }
    int64_t fsize = A->file_size(H, f);
    int got = ReadAt(f, 0, g_hdr, PACK_HEADER_SIZE);
    CloseFile(f);
    if (got != PACK_HEADER_SIZE || fsize < PACK_HEADER_SIZE || fsize > 0x7fffffffLL) {
        return false;
    }
    uint32_t version = Rd32(g_hdr + 8);
    if (memcmp(g_hdr, PACK_MAGIC, 8) != 0 ||
        (version != PACK_VERSION && version != PACK_VERSION_LINKS) ||
        Rd32(g_hdr + 12) != PACK_HEADER_SIZE) {
        return false;
    }
    uint32_t lang_len = Rd32(g_hdr + 16);
    uint32_t name_len = Rd32(g_hdr + 20);
    uint32_t articles = Rd32(g_hdr + 24);
    uint32_t lemmas = Rd32(g_hdr + 28);
    uint64_t meta_off = Rd64(g_hdr + 32);
    uint64_t titles_off = Rd64(g_hdr + 40);
    uint64_t title_idx_off = Rd64(g_hdr + 48);
    uint64_t lemmas_off = Rd64(g_hdr + 56);
    uint64_t lemma_idx_off = Rd64(g_hdr + 64);
    uint64_t hash_idx_off = Rd64(g_hdr + 72);
    uint64_t postings_off = Rd64(g_hdr + 80);
    uint64_t file_size = Rd64(g_hdr + 88);
    uint64_t link_idx_off = 0;
    uint64_t links_off = 0;
    if (version == PACK_VERSION_LINKS) {
        link_idx_off = Rd64(g_hdr + 96);
        links_off = Rd64(g_hdr + 104);
    }
    uint64_t limit = (uint64_t)fsize;

    if (lang_len < 1 || lang_len >= WIKI_LANG_MAX || name_len < 1 || name_len >= 64 ||
        lang_len + name_len > sizeof(g_meta)) {
        return false;
    }
    if (articles < 1 || articles > 50000000u || lemmas > 100000000u) {
        return false;
    }
    if (file_size < PACK_HEADER_SIZE || file_size > limit) {
        return false;
    }
    uint64_t meta_end = meta_off + lang_len + name_len;
    uint64_t title_idx_end = title_idx_off + (uint64_t)articles * 4u;
    uint64_t lemma_idx_end = lemma_idx_off + (uint64_t)lemmas * 4u;
    uint64_t hash_idx_end = hash_idx_off + (uint64_t)lemmas * 8u;
    if (meta_off < PACK_HEADER_SIZE || meta_end > limit || titles_off >= limit ||
        title_idx_off < PACK_HEADER_SIZE || title_idx_end > limit ||
        lemmas_off >= limit || lemma_idx_off < PACK_HEADER_SIZE || lemma_idx_end > limit ||
        hash_idx_off < PACK_HEADER_SIZE || hash_idx_end > limit ||
        postings_off < PACK_HEADER_SIZE || postings_off > limit) {
        return false;
    }
    if (titles_off < meta_end || lemmas_off < title_idx_end || postings_off < hash_idx_end) {
        return false;
    }
    if (version == PACK_VERSION_LINKS) {
        uint64_t link_idx_end = link_idx_off + (uint64_t)articles * 4u;
        if (link_idx_off < PACK_HEADER_SIZE || link_idx_end > limit ||
            links_off < PACK_HEADER_SIZE || links_off > limit) {
            return false;
        }
    }

    f = A->file_open(H, path, MOS_FILE_READ);
    if (f == NULL) {
        return false;
    }
    got = ReadAt(f, meta_off, g_meta, lang_len + name_len);
    CloseFile(f);
    if (got != (int)(lang_len + name_len)) {
        return false;
    }
    for (uint32_t i = 0; i < lang_len; ++i) {
        if (g_meta[i] < 0x21 || g_meta[i] > 0x7E) {
            return false;
        }
    }
    char lang[WIKI_LANG_MAX];
    for (uint32_t i = 0; i < lang_len; ++i) {
        lang[i] = (char)g_meta[i];
    }
    lang[lang_len] = '\0';
    for (int i = 0; i < g_pack_count; ++i) {
        if (wt_eq(g_packs[i].lang, lang)) {
            return true; /* first pack for an edition wins */
        }
    }
    if (g_pack_count >= WIKI_PACK_MAX) {
        return false;
    }
    WikiPack* p = &g_packs[g_pack_count++];
    memset(p, 0, sizeof(*p));
    wt_copy(p->lang, (int)sizeof(p->lang), lang);
    int nlen = (int)name_len;
    for (int i = 0; i < nlen; ++i) {
        char c = (char)g_meta[lang_len + (uint32_t)i];
        if (c == '\r' || c == '\n' || c == '\0') {
            c = ' ';
        }
        p->name[i] = c;
    }
    p->name[nlen] = '\0';
    wt_copy(p->path, (int)sizeof(p->path), path);
    p->version = version;
    p->articles = articles;
    p->lemmas = lemmas;
    p->meta_off = meta_off;
    p->titles_off = titles_off;
    p->title_idx_off = title_idx_off;
    p->lemmas_off = lemmas_off;
    p->lemma_idx_off = lemma_idx_off;
    p->hash_idx_off = hash_idx_off;
    p->postings_off = postings_off;
    p->link_idx_off = link_idx_off;
    p->links_off = links_off;
    p->file_size = file_size;
    return true;
}

static bool Missed(const char* lang) {
    for (int i = 0; i < g_missed_count; ++i) {
        if (wt_eq(g_missed[i], lang)) {
            return true;
        }
    }
    return false;
}

static void NoteMissed(const char* lang) {
    if (g_missed_count >= WIKI_PACK_MAX || Missed(lang)) {
        return;
    }
    wt_copy(g_missed[g_missed_count], (int)sizeof(g_missed[0]), lang);
    ++g_missed_count;
}

static void ScanPackDir(const char* folder) {
    if (A == NULL || A->dir_list == NULL || folder == NULL) {
        return;
    }
    char list[1536];
    int32_t n = A->dir_list(H, folder, list, (uint32_t)sizeof(list));
    if (n <= 0 || n >= (int32_t)sizeof(list)) {
        return;
    }
    list[n] = '\0';
    const char* p = list;
    while (*p != '\0' && g_pack_count < WIKI_PACK_MAX) {
        const char* nm = NULL;
        for (const char* q = p; *q != '\0'; ++q) {
            if (q[0] == '"' && q[1] == 'n' && q[2] == 'a' && q[3] == 'm' && q[4] == 'e' &&
                q[5] == '"' && q[6] == ':' && q[7] == '"') {
                nm = q + 8;
                break;
            }
        }
        if (nm == NULL) {
            break;
        }
        int len = 0;
        while (nm[len] != '\0' && nm[len] != '"' && len < 128) {
            ++len;
        }
        if (nm[len] != '"') {
            break;
        }
        if (ValidName(nm, len)) {
            char path[96];
            int pn = wt_append(path, (int)sizeof(path), 0, folder);
            pn = wt_append(path, (int)sizeof(path), pn, "/");
            for (int i = 0; i < len && pn < (int)sizeof(path) - 1; ++i) {
                path[pn++] = nm[i];
            }
            path[pn] = '\0';
            (void)LoadPackPath(path);
        }
        p = nm + len + 1;
    }
}

void wo_init(const struct mos_api* api, void* host) {
    A = api;
    H = host;
    g_pack_count = 0;
    g_missed_count = 0;
    if (A == NULL || A->file_open == NULL || A->dir_list == NULL ||
        A->file_size == NULL || A->file_seek == NULL || A->file_read == NULL ||
        A->file_close == NULL) {
        return;
    }
    /* Downloaded packs live in app-scoped packs/; sideloaded packs can stay at
     * the card root /wikipedia/. App-scoped wins when both name an edition. */
    ScanPackDir(PACK_LOCAL_DIR);
    ScanPackDir(PACK_DIR);
}

int wo_pack_count(void) {
    return g_pack_count;
}

const WikiPack* wo_pack_for_lang(const char* lang) {
    if (lang == NULL || lang[0] == '\0') {
        return NULL;
    }
    for (int i = 0; i < g_pack_count; ++i) {
        if (wt_eq(g_packs[i].lang, lang)) {
            return &g_packs[i];
        }
    }
    if (Missed(lang) || g_pack_count >= WIKI_PACK_MAX || A == NULL || A->file_open == NULL) {
        return NULL;
    }
    static const char* kDirs[2] = {PACK_LOCAL_DIR, PACK_DIR};
    for (int d = 0; d < 2; ++d) {
        char path[96];
        int n = wt_append(path, (int)sizeof(path), 0, kDirs[d]);
        n = wt_append(path, (int)sizeof(path), n, "/");
        n = wt_append(path, (int)sizeof(path), n, lang);
        (void)wt_append(path, (int)sizeof(path), n, ".moswiki");
        if (LoadPackPath(path)) {
            for (int i = 0; i < g_pack_count; ++i) {
                if (wt_eq(g_packs[i].lang, lang)) {
                    return &g_packs[i];
                }
            }
        }
    }
    NoteMissed(lang);
    return NULL;
}

bool wo_available(const char* lang) {
    return wo_pack_for_lang(lang) != NULL;
}

/* ----------------------------------------------------------- title records */

typedef struct {
    char title[WIKI_TITLE_MAX];
    char desc[WIKI_DESC_MAX];
    int title_len;
    int desc_len;
    uint64_t body_off;
    uint32_t body_len;
    uint32_t flags;
} TitleRec;

static int CmpNorm(const char* a, int alen, const char* b, int blen) {
    int n = alen < blen ? alen : blen;
    for (int i = 0; i < n; ++i) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + 32);
        if (ca != cb) {
            return ca < cb ? -1 : 1;
        }
    }
    return (alen > blen) - (alen < blen);
}

static bool PrefixNorm(const char* a, int alen, const char* b, int blen) {
    if (alen < blen) {
        return false;
    }
    return CmpNorm(a, blen, b, blen) == 0;
}

/* Normalize a lookup title to the pack's ASCII-lowercase key bytes (no
 * whitespace folding: the save/open path passes a stored title verbatim). */
static int NormKey(const char* in, char* out, int cap) {
    if (out == NULL || cap <= 1) {
        return 0;
    }
    int n = 0;
    if (in != NULL) {
        for (const unsigned char* p = (const unsigned char*)in; *p != '\0' && n < cap - 1; ++p) {
            unsigned char c = *p;
            if (c >= 'A' && c <= 'Z') {
                c = (unsigned char)(c + 32);
            }
            if (c == '\r' || c == '\n' || c == '\t') {
                c = ' ';
            }
            out[n++] = (char)c;
        }
    }
    out[n] = '\0';
    return n;
}

/* Typed queries get trimmed and space-collapsed before prefix lookup. */
static int CleanQuery(const char* in, char* out, int cap) {
    if (out == NULL || cap <= 1) {
        return 0;
    }
    int n = 0;
    if (in != NULL) {
        for (const unsigned char* p = (const unsigned char*)in; *p != '\0' && n < cap - 1; ++p) {
            unsigned char c = *p;
            if (c == '\r' || c == '\n' || c == '\t') {
                c = ' ';
            }
            if (c == ' ' && (n == 0 || out[n - 1] == ' ')) {
                continue;
            }
            out[n++] = (char)c;
        }
    }
    while (n > 0 && out[n - 1] == ' ') {
        --n;
    }
    out[n] = '\0';
    return n;
}

/* Read article id's title record into `rec`. Returns false on IO/format error. */
static bool ReadTitleRec(void* f, const WikiPack* p, uint32_t id, TitleRec* rec) {
    if (id >= p->articles) {
        return false;
    }
    uint8_t offbuf[4];
    if (ReadAt(f, p->title_idx_off + (uint64_t)id * 4u, offbuf, 4) != 4) {
        return false;
    }
    uint64_t off = p->titles_off + Rd32(offbuf);
    int got = ReadAt(f, off, g_rec, (uint32_t)sizeof(g_rec));
    if (got < REC_HEADER) {
        return false;
    }
    int tl = (int)Rd16(g_rec);
    int dl = (int)Rd16(g_rec + 2);
    if (tl < 1 || tl > MAX_TITLE_BYTES || dl > MAX_DESC_BYTES) {
        return false;
    }
    int need = REC_HEADER + tl + dl;
    if (need > (int)sizeof(g_rec)) {
        return false;
    }
    if (got < need && ReadAt(f, off + (uint64_t)got, g_rec + got, (uint32_t)(need - got)) != need - got) {
        return false;
    }
    rec->title_len = tl;
    rec->desc_len = dl;
    rec->body_len = Rd32(g_rec + 4);
    rec->body_off = Rd64(g_rec + 8);
    rec->flags = Rd32(g_rec + 16);
    if (rec->body_off >= p->file_size ||
        (uint64_t)rec->body_len > p->file_size - rec->body_off) {
        return false;
    }
    memcpy(rec->title, g_rec + REC_HEADER, (size_t)tl);
    rec->title[tl] = '\0';
    memcpy(rec->desc, g_rec + REC_HEADER + tl, (size_t)dl);
    rec->desc[dl] = '\0';
    return true;
}

/* Lower bound of a normalized key in the sorted title index. */
static bool TitleLowerBound(void* f, const WikiPack* p, const char* key, int klen,
                            uint32_t* out, TitleRec* out_rec, bool* exact) {
    if (exact != NULL) {
        *exact = false;
    }
    uint32_t lo = 0;
    uint32_t hi = p->articles;
    TitleRec rec;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (!ReadTitleRec(f, p, mid, &rec)) {
            return false;
        }
        if (CmpNorm(rec.title, rec.title_len, key, klen) < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    *out = lo;
    if (out_rec != NULL && lo < p->articles) {
        if (!ReadTitleRec(f, p, lo, out_rec)) {
            return false;
        }
        if (exact != NULL) {
            *exact = CmpNorm(out_rec->title, out_rec->title_len, key, klen) == 0;
        }
    }
    return true;
}

/* --------------------------------------------------------- lemma lookups */

typedef struct {
    uint32_t df;
    uint64_t post_off;
    uint32_t post_len;
} LemmaRef;

static bool ReadLemmaRec(void* f, const WikiPack* p, uint32_t id, char* out, int out_cap,
                         LemmaRef* ref) {
    if (id >= p->lemmas) {
        return false;
    }
    uint8_t offbuf[4];
    if (ReadAt(f, p->lemma_idx_off + (uint64_t)id * 4u, offbuf, 4) != 4) {
        return false;
    }
    uint64_t off = p->lemmas_off + Rd32(offbuf);
    int got = ReadAt(f, off, g_lrec, MAX_LEMMA_REC);
    if (got < REC_HEADER) {
        return false;
    }
    int ll = (int)Rd16(g_lrec);
    if (ll < 1 || ll > MAX_LEMMA_BYTES || REC_HEADER + ll > got) {
        return false;
    }
    if (out != NULL && out_cap > ll) {
        memcpy(out, g_lrec + REC_HEADER, (size_t)ll);
        out[ll] = '\0';
    }
    ref->df = Rd32(g_lrec + 4);
    ref->post_off = Rd64(g_lrec + 8);
    ref->post_len = Rd32(g_lrec + 16);
    if (ref->post_off >= p->file_size || (uint64_t)ref->post_len > p->file_size - ref->post_off) {
        return false;
    }
    return true;
}

static uint32_t TokenHash(const char* tok, int len) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < len; ++i) {
        h ^= (uint32_t)(unsigned char)tok[i];
        h *= 16777619u;
    }
    return h;
}

/* Look up an exact lowercase token in the hash-sorted lemma table. */
static bool FindLemma(void* f, const WikiPack* p, const char* tok, int tlen, LemmaRef* out) {
    if (p->lemmas == 0 || tlen <= 0 || tlen > MAX_LEMMA_BYTES) {
        return false;
    }
    uint32_t want = TokenHash(tok, tlen);
    uint32_t lo = 0;
    uint32_t hi = p->lemmas;
    uint8_t ent[8];
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (ReadAt(f, p->hash_idx_off + (uint64_t)mid * 8u, ent, 8) != 8) {
            return false;
        }
        uint32_t h = Rd32(ent);
        if (h < want) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    char lemma[MAX_LEMMA_BYTES + 1];
    uint32_t checked = 0;
    for (uint32_t id = lo; id < p->lemmas && checked < 32; ++id, ++checked) {
        if (ReadAt(f, p->hash_idx_off + (uint64_t)id * 8u, ent, 8) != 8) {
            return false;
        }
        if (Rd32(ent) != want) {
            break;
        }
        uint32_t lid = Rd32(ent + 4);
        if (lid >= p->lemmas) {
            return false;
        }
        LemmaRef ref;
        if (!ReadLemmaRec(f, p, lid, lemma, (int)sizeof(lemma), &ref)) {
            return false;
        }
        if (wt_len(lemma) == tlen && memcmp(lemma, tok, (size_t)tlen) == 0) {
            *out = ref;
            return true;
        }
    }
    return false;
}

/* -------------------------------------------------------- query tokenizer */

static bool AllDigits(const char* s, int n) {
    for (int i = 0; i < n; ++i) {
        if (s[i] < '0' || s[i] > '9') {
            return false;
        }
    }
    return true;
}

/* Mirrors tokens_from_bytes() in make_offline_pack.py (without the build-side
 * stopword/df filters: missing lemmas are simply skipped during lookup). */
static int TokenizeQuery(const char* text, char out[QUERY_MAX_TOKENS][MAX_LEMMA_BYTES + 1]) {
    int count = 0;
    if (text == NULL) {
        return 0;
    }
    char tok[MAX_LEMMA_BYTES + 1];
    int tlen = 0;
    const unsigned char* p = (const unsigned char*)text;
    for (;;) {
        unsigned char c = *p++;
        int kind = 0; /* 0 separator, 1 token byte, 2 end */
        if (c == '\0') {
            kind = 2;
        } else {
            if (c >= 'A' && c <= 'Z') {
                c = (unsigned char)(c + 32);
            }
            if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c >= 128) {
                kind = 1;
            }
        }
        if (kind == 1) {
            if (tlen < MAX_LEMMA_BYTES) {
                tok[tlen++] = (char)c;
            } else {
                /* MAX_TOKEN bytes already reached: emit and continue. */
                if (tlen >= 3 && !AllDigits(tok, tlen) && count < QUERY_MAX_TOKENS) {
                    memcpy(out[count], tok, (size_t)tlen);
                    out[count][tlen] = '\0';
                    ++count;
                }
                tlen = 0;
                tok[tlen++] = (char)c;
            }
            continue;
        }
        if (tlen >= 3 && tlen <= MAX_LEMMA_BYTES && !AllDigits(tok, tlen) &&
            count < QUERY_MAX_TOKENS) {
            bool dup = false;
            for (int i = 0; i < count; ++i) {
                if (wt_eq(out[i], tok)) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                memcpy(out[count], tok, (size_t)tlen);
                out[count][tlen] = '\0';
                ++count;
            }
        }
        tlen = 0;
        if (kind == 2) {
            break;
        }
    }
    return count;
}

/* ------------------------------------------------------------ postings */

typedef struct {
    void* f;
    uint64_t left;
    uint8_t buf[POSTBUF];
    int pos;
    int len;
    uint32_t prev;
    uint32_t doc;
    uint32_t meta;
    uint32_t articles;
    bool ok;
} PostIter;

static int PByte(PostIter* it) {
    if (it->pos >= it->len) {
        if (it->left == 0) {
            return -1;
        }
        uint32_t want = (it->left < POSTBUF) ? (uint32_t)it->left : POSTBUF;
        int32_t got = A->file_read(H, it->f, it->buf, want);
        if (got <= 0) {
            return -1;
        }
        it->left -= (uint64_t)got;
        it->pos = 0;
        it->len = (int)got;
    }
    return (int)it->buf[it->pos++];
}

static bool PVarint(PostIter* it, uint32_t* out) {
    uint32_t v = 0;
    int shift = 0;
    for (int i = 0; i < 5; ++i) {
        int b = PByte(it);
        if (b < 0) {
            return false;
        }
        v |= (uint32_t)(b & 0x7F) << shift;
        if ((b & 0x80) == 0) {
            *out = v;
            return true;
        }
        shift += 7;
    }
    return false;
}

static bool IterNext(PostIter* it) {
    if (!it->ok) {
        return false;
    }
    uint32_t d = 0;
    uint32_t m = 0;
    if (!PVarint(it, &d) || !PVarint(it, &m)) {
        it->ok = false;
        return false;
    }
    uint32_t doc = it->prev + d;
    if (doc < it->prev || doc >= it->articles) {
        it->ok = false;
        return false;
    }
    it->prev = doc;
    it->doc = doc;
    it->meta = m;
    return true;
}

static bool IterInit(PostIter* it, const WikiPack* p, const char* path, const LemmaRef* lr) {
    memset(it, 0, sizeof(*it));
    it->articles = p->articles;
    it->left = lr->post_len;
    it->f = A->file_open(H, path, MOS_FILE_READ);
    if (it->f == NULL) {
        return false;
    }
    if (A->file_seek(H, it->f, (int64_t)lr->post_off, 0) < 0) {
        CloseFile(it->f);
        it->f = NULL;
        return false;
    }
    it->ok = true;
    if (!IterNext(it)) {
        CloseFile(it->f);
        it->f = NULL;
        it->ok = false;
        return false;
    }
    return true;
}

static void IterClose(PostIter* it) {
    CloseFile(it->f);
    it->f = NULL;
    it->ok = false;
}

static bool IterSkipTo(PostIter* it, uint32_t target) {
    while (it->ok && it->doc < target) {
        if (!IterNext(it)) {
            return false;
        }
    }
    return it->ok && it->doc == target;
}

/* ------------------------------------------------------------- candidates */

typedef struct {
    uint32_t id;
    int32_t score;
} Cand;

static Cand g_cand[WIKI_MAX_HITS];
static int g_cand_count;

static void AddCand(uint32_t id, int32_t score) {
    for (int i = 0; i < g_cand_count; ++i) {
        if (g_cand[i].id == id) {
            if (score > g_cand[i].score) {
                g_cand[i].score = score;
            }
            return;
        }
    }
    if (g_cand_count < WIKI_MAX_HITS) {
        g_cand[g_cand_count].id = id;
        g_cand[g_cand_count].score = score;
        ++g_cand_count;
        return;
    }
    int worst = 0;
    for (int i = 1; i < g_cand_count; ++i) {
        if (g_cand[i].score < g_cand[worst].score ||
            (g_cand[i].score == g_cand[worst].score && g_cand[i].id > g_cand[worst].id)) {
            worst = i;
        }
    }
    if (score > g_cand[worst].score ||
        (score == g_cand[worst].score && id < g_cand[worst].id)) {
        g_cand[worst].id = id;
        g_cand[worst].score = score;
    }
}

static void SortCands(void) {
    for (int i = 0; i < g_cand_count; ++i) {
        for (int j = i + 1; j < g_cand_count; ++j) {
            bool swap = g_cand[j].score > g_cand[i].score ||
                        (g_cand[j].score == g_cand[i].score && g_cand[j].id < g_cand[i].id);
            if (swap) {
                Cand t = g_cand[i];
                g_cand[i] = g_cand[j];
                g_cand[j] = t;
            }
        }
    }
}

/* ------------------------------------------------------------------ search */

bool wo_search(const char* lang, const char* query, WikiSearch* out) {
    const WikiPack* p = wo_pack_for_lang(lang);
    if (p == NULL || out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    wt_copy(out->query, (int)sizeof(out->query), query != NULL ? query : "");
    wt_copy(out->lang, (int)sizeof(out->lang), lang);
    if (query == NULL || query[0] == '\0') {
        return true;
    }
    void* f = A->file_open(H, p->path, MOS_FILE_READ);
    if (f == NULL) {
        return false;
    }
    g_cand_count = 0;

    /* 1. Title prefix matches: strongest ranking signal. */
    char qclean[WIKI_QUERY_MAX + 1];
    char key[WIKI_QUERY_MAX + 1];
    (void)CleanQuery(query, qclean, (int)sizeof(qclean));
    int klen = NormKey(qclean, key, (int)sizeof(key));
    if (klen > 0 && klen <= WIKI_QUERY_MAX) {
        uint32_t lb = 0;
        TitleRec rec;
        bool exact = false;
        if (TitleLowerBound(f, p, key, klen, &lb, &rec, &exact)) {
            int scan = 0;
            if (exact) {
                AddCand(lb, 8000);
                scan = 1;
            }
            uint32_t id = lb + (exact ? 1u : 0u);
            int extra = 0;
            while (id < p->articles && extra < 16 && scan < 24) {
                if (id == lb && exact) {
                    ++id;
                    continue;
                }
                if (!ReadTitleRec(f, p, id, &rec)) {
                    break;
                }
                if (!PrefixNorm(rec.title, rec.title_len, key, klen)) {
                    break;
                }
                AddCand(id, 3000 - extra);
                ++id;
                ++extra;
                ++scan;
            }
        }
    }

    /* 2. Full-text AND match over the indexed lemmas, ranked by title flag +
     * term frequency. Missing/stop/all-digit words are simply skipped. */
    char toks[QUERY_MAX_TOKENS][MAX_LEMMA_BYTES + 1];
    int ntok = TokenizeQuery(query, toks);
    LemmaRef refs[QUERY_MAX_TERMS];
    int nref = 0;
    for (int i = 0; i < ntok && nref < QUERY_MAX_TERMS; ++i) {
        int tl = wt_len(toks[i]);
        LemmaRef ref;
        if (FindLemma(f, p, toks[i], tl, &ref) && ref.post_len > 0 && ref.df > 0) {
            refs[nref++] = ref;
        }
    }
    if (nref > 0) {
        /* rarest first: the primary scan is then usually tiny */
        for (int i = 0; i < nref; ++i) {
            for (int j = i + 1; j < nref; ++j) {
                if (refs[j].df < refs[i].df) {
                    LemmaRef t = refs[i];
                    refs[i] = refs[j];
                    refs[j] = t;
                }
            }
        }
        PostIter its[QUERY_MAX_TERMS];
        int opened = 0;
        bool all_ok = true;
        for (int i = 0; i < nref; ++i) {
            if (!IterInit(&its[i], p, p->path, &refs[i])) {
                all_ok = false;
                break;
            }
            ++opened;
        }
        if (all_ok) {
            while (its[0].ok) {
                uint32_t doc = its[0].doc;
                int32_t score = (int32_t)its[0].meta;
                bool match = true;
                for (int k = 1; k < nref; ++k) {
                    if (!IterSkipTo(&its[k], doc)) {
                        match = false;
                        break;
                    }
                    score += (int32_t)its[k].meta;
                }
                if (match) {
                    AddCand(doc, score);
                }
                if (!IterNext(&its[0])) {
                    break;
                }
            }
        }
        for (int i = 0; i < opened; ++i) {
            IterClose(&its[i]);
        }
    }
    CloseFile(f);

    SortCands();
    f = A->file_open(H, p->path, MOS_FILE_READ);
    if (f == NULL) {
        return true;
    }
    for (int i = 0; i < g_cand_count && out->count < WIKI_MAX_HITS; ++i) {
        /* Re-read the winning records for title/snippet. */
        TitleRec rec;
        if (!ReadTitleRec(f, p, g_cand[i].id, &rec)) {
            continue;
        }
        WikiHit* hit = &out->hits[out->count];
        wt_copy(hit->title, (int)sizeof(hit->title), rec.title);
        wt_copy(hit->snippet, (int)sizeof(hit->snippet), rec.desc);
        wt_sanitize_line(hit->snippet);
        ++out->count;
    }
    CloseFile(f);
    return true;
}

/* ------------------------------------------------------------------ open */

int wo_open_article(const char* lang, const char* title, WikiArticle* article,
                    char* text, int text_cap) {
    const WikiPack* p = wo_pack_for_lang(lang);
    if (p == NULL) {
        return -1;
    }
    if (title == NULL || title[0] == '\0' || article == NULL || text == NULL || text_cap <= 0) {
        return -1;
    }
    void* f = A->file_open(H, p->path, MOS_FILE_READ);
    if (f == NULL) {
        return -1;
    }
    char key[WIKI_TITLE_MAX + 1];
    int klen = NormKey(title, key, (int)sizeof(key));
    uint32_t id = 0;
    TitleRec rec;
    bool exact = false;
    if (klen <= 0 || !TitleLowerBound(f, p, key, klen, &id, &rec, &exact)) {
        CloseFile(f);
        return -1;
    }
    if (!exact) {
        CloseFile(f);
        return 1;
    }
    memset(article, 0, sizeof(*article));
    wt_copy(article->title, (int)sizeof(article->title), rec.title);
    wt_copy(article->desc, (int)sizeof(article->desc), rec.desc);
    wt_copy(article->lang, (int)sizeof(article->lang), p->lang);
    article->saved = 0;
    article->has_image = false;
    article->truncated = (rec.flags & 1u) != 0;

    uint32_t want = rec.body_len;
    if (want > (uint32_t)(text_cap - 1)) {
        want = (uint32_t)(text_cap - 1);
        article->truncated = true;
    }
    int got = ReadAt(f, rec.body_off, text, want);
    CloseFile(f);
    if (got < 0 || (uint32_t)got != want) {
        text[0] = '\0';
        return -1;
    }
    text[want] = '\0';
    return 0;
}

/* ---------------------------------------------------------------- links */

#define MAX_PACK_LINKS 64

static uint8_t g_lbuf[8 + MAX_PACK_LINKS * 12];

int wo_article_links(const char* lang, const char* title, WikiLinkSet* out) {
    if (out != NULL) {
        wl_reset(out);
    }
    const WikiPack* p = wo_pack_for_lang(lang);
    if (p == NULL) {
        return -1;
    }
    if (out == NULL || p->version < PACK_VERSION_LINKS || p->link_idx_off == 0 ||
        p->links_off == 0) {
        return 0;
    }
    if (title == NULL || title[0] == '\0' || A == NULL || A->file_open == NULL) {
        return -1;
    }
    void* f = A->file_open(H, p->path, MOS_FILE_READ);
    if (f == NULL) {
        return -1;
    }
    char key[WIKI_TITLE_MAX + 1];
    int klen = NormKey(title, key, (int)sizeof(key));
    uint32_t id = 0;
    TitleRec rec;
    bool exact = false;
    if (klen <= 0 || !TitleLowerBound(f, p, key, klen, &id, &rec, &exact) || !exact) {
        CloseFile(f);
        return -1;
    }
    uint8_t offbuf[4];
    if (ReadAt(f, p->link_idx_off + (uint64_t)id * 4u, offbuf, 4) != 4) {
        CloseFile(f);
        return -1;
    }
    uint64_t rec_off = p->links_off + (uint64_t)Rd32(offbuf);
    if (ReadAt(f, rec_off, g_lbuf, 4) != 4) {
        CloseFile(f);
        return -1;
    }
    uint32_t count = Rd16(g_lbuf);
    if (count > MAX_PACK_LINKS) {
        count = MAX_PACK_LINKS;
    }
    int want = (int)(count * 12u);
    if (want > 0 && ReadAt(f, rec_off + 4u, g_lbuf, (uint32_t)want) != want) {
        CloseFile(f);
        return -1;
    }
    int added = 0;
    for (uint32_t i = 0; i < count && out->count < WIKI_MAX_LINKS; ++i) {
        const uint8_t* e = g_lbuf + i * 12u;
        uint32_t start = Rd32(e);
        uint32_t len = Rd32(e + 4);
        uint32_t target = Rd32(e + 8);
        if (len == 0 || target >= p->articles || start >= rec.body_len ||
            (uint64_t)len > (uint64_t)rec.body_len - start) {
            continue;
        }
        TitleRec trec;
        if (!ReadTitleRec(f, p, target, &trec)) {
            continue;
        }
        if (wl_add(out, (int32_t)start, (int32_t)len, trec.title) >= 0) {
            ++added;
        }
    }
    CloseFile(f);
    return added;
}

/* ----------------------------------------------------------- suggestions */

bool wo_suggest(const char* lang, uint32_t seed, char* title, int title_cap, char* desc,
                int desc_cap) {
    if (title == NULL || title_cap <= 0 || desc == NULL || desc_cap <= 0) {
        return false;
    }
    title[0] = '\0';
    desc[0] = '\0';
    const WikiPack* p = wo_pack_for_lang(lang);
    if (p == NULL || p->articles == 0 || A == NULL || A->file_open == NULL) {
        return false;
    }
    void* f = A->file_open(H, p->path, MOS_FILE_READ);
    if (f == NULL) {
        return false;
    }
    uint32_t x = seed ^ 0x9e3779b9u;
    if (x == 0) {
        x = 1;
    }
    for (int attempt = 0; attempt < 32; ++attempt) {
        x = x * 1664525u + 1013904223u;
        uint32_t id = x % p->articles;
        TitleRec rec;
        if (!ReadTitleRec(f, p, id, &rec)) {
            continue;
        }
        if (rec.desc_len < 12 || rec.body_len < 80) {
            continue;
        }
        if (strchr(rec.title, ':') != NULL || strncmp(rec.title, "List of", 7) == 0) {
            continue;
        }
        wt_copy(title, title_cap, rec.title);
        wt_copy(desc, desc_cap, rec.desc);
        CloseFile(f);
        return true;
    }
    CloseFile(f);
    return false;
}
