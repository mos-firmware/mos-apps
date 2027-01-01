/* wiki_links.c - see wiki_links.h. */
#include "wiki_links.h"

#include <string.h>

#include "wiki_text.h"

#define MAX_PHRASE_WORDS 5
#define MAX_PHRASE_BYTES 60

void wl_reset(WikiLinkSet* set) {
    if (set == NULL) {
        return;
    }
    set->pool_len = 0;
    set->count = 0;
}

int wl_add(WikiLinkSet* set, int32_t start, int32_t len, const char* title) {
    if (set == NULL || title == NULL || title[0] == '\0' || start < 0 || len <= 0 ||
        set->count >= WIKI_MAX_LINKS) {
        return -1;
    }
    int tl = wt_len(title);
    if (tl <= 0 || tl >= 256 || set->pool_len + tl + 1 > (int)sizeof(set->pool)) {
        return -1;
    }
    int idx = set->count;
    WikiLinkSpan* s = &set->spans[idx];
    s->start = start;
    s->len = len;
    s->title_off = (uint16_t)set->pool_len;
    s->title_len = (uint16_t)tl;
    memcpy(set->pool + set->pool_len, title, (size_t)tl + 1u);
    set->pool_len += tl + 1;
    set->count = idx + 1;
    return idx;
}

const char* wl_title(const WikiLinkSet* set, const WikiLinkSpan* span) {
    if (set == NULL || span == NULL) {
        return "";
    }
    if ((int)span->title_off >= set->pool_len) {
        return "";
    }
    return set->pool + span->title_off;
}

int wl_ci_cmp(const char* a, const char* b) {
    const unsigned char* pa = (const unsigned char*)(a != NULL ? a : "");
    const unsigned char* pb = (const unsigned char*)(b != NULL ? b : "");
    while (*pa != '\0' && *pb != '\0') {
        unsigned char ca = *pa;
        unsigned char cb = *pb;
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + 32);
        if (ca != cb) {
            return ca < cb ? -1 : 1;
        }
        ++pa;
        ++pb;
    }
    if (*pa == *pb) {
        return 0;
    }
    return *pa == '\0' ? -1 : 1;
}

static bool IsWordByte(unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c >= 0x80;
}

static int CmpTitleCI(const char* a, int alen, const char* b, int blen) {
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

static int FindTitle(const char* const* titles, const int16_t* lens, const int16_t* order, int n,
                     const char* key, int klen) {
    int lo = 0;
    int hi = n - 1;
    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        int ti = order[mid];
        int c = CmpTitleCI(titles[ti], lens[ti], key, klen);
        if (c == 0) {
            return ti;
        }
        if (c < 0) {
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return -1;
}

int wl_match_titles(WikiLinkSet* set, const char* text, int len, const char* const* titles,
                    int n, const char* exclude) {
    if (set == NULL) {
        return 0;
    }
    int added = 0;
    if (text == NULL || len <= 0 || titles == NULL || n <= 0) {
        return 0;
    }
    if (n > WIKI_MAX_LINK_TITLES) {
        n = WIKI_MAX_LINK_TITLES;
    }
    int16_t order[WIKI_MAX_LINK_TITLES];
    int16_t lens[WIKI_MAX_LINK_TITLES];
    uint8_t used[WIKI_MAX_LINK_TITLES];
    for (int i = 0; i < n; ++i) {
        order[i] = (int16_t)i;
        const char* t = titles[i] != NULL ? titles[i] : "";
        int l = wt_len(t);
        if (l > WIKI_LINK_TITLE_MAX - 1) {
            l = WIKI_LINK_TITLE_MAX - 1;
        }
        lens[i] = (int16_t)l;
        used[i] = 0;
    }
    /* Insertion sort by title (n <= 64). */
    for (int i = 1; i < n; ++i) {
        int16_t v = order[i];
        int j = i - 1;
        while (j >= 0 && CmpTitleCI(titles[order[j]], lens[order[j]], titles[v], lens[v]) > 0) {
            order[j + 1] = order[j];
            --j;
        }
        order[j + 1] = v;
    }

    char buf[MAX_PHRASE_BYTES + 2];
    int i = 0;
    while (i < len && set->count < WIKI_MAX_LINKS) {
        if (!IsWordByte((unsigned char)text[i]) ||
            (i > 0 && IsWordByte((unsigned char)text[i - 1]))) {
            ++i;
            continue;
        }
        int best_len = 0;
        int best_target = -1;
        int j = i;
        int words = 0;
        while (j < len && words < MAX_PHRASE_WORDS) {
            while (j < len && IsWordByte((unsigned char)text[j])) {
                ++j;
            }
            ++words;
            int cand_len = j - i;
            if (cand_len > MAX_PHRASE_BYTES) {
                break;
            }
            int bl = 0;
            for (int k = i; k < j && bl < MAX_PHRASE_BYTES; ++k) {
                unsigned char c = (unsigned char)text[k];
                if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                    if (bl > 0 && buf[bl - 1] != ' ') {
                        buf[bl++] = ' ';
                    }
                } else {
                    if (c >= 'A' && c <= 'Z') {
                        c = (unsigned char)(c + 32);
                    }
                    buf[bl++] = (char)c;
                }
            }
            while (bl > 0 && buf[bl - 1] == ' ') {
                --bl;
            }
            buf[bl] = '\0';
            int t = FindTitle(titles, lens, order, n, buf, bl);
            if (t >= 0 && !used[t] && (exclude == NULL || wl_ci_cmp(titles[t], exclude) != 0)) {
                best_len = cand_len;
                best_target = t;
            }
            int k = j;
            while (k < len && (text[k] == ' ' || text[k] == '\t')) {
                ++k;
            }
            if (k >= len || k == j || !IsWordByte((unsigned char)text[k])) {
                break;
            }
            j = k;
        }
        if (best_target >= 0) {
            if (wl_add(set, i, best_len, titles[best_target]) >= 0) {
                used[best_target] = 1;
                ++added;
            }
            i += best_len;
        } else {
            ++i;
        }
    }
    return added;
}
