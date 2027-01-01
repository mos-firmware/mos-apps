/* rss_store.c - line files in the app's storage, no large serialization buffer. */
#include "rss_store.h"

#include <string.h>

#include "rss_util.h"

const RssSuggestedFeed kRssSuggested[RSS_SUGGESTED_COUNT] = {
    {"Ars Technica", "https://feeds.arstechnica.com/arstechnica/index"},
    {"The Verge", "https://www.theverge.com/rss/index.xml"},
    {"Hacker News", "https://news.ycombinator.com/rss"},
    {"BBC News", "https://feeds.bbci.co.uk/news/rss.xml"},
    {"Daring Fireball", "https://daringfireball.net/feeds/main"},
};

#define LINE_MAX 1400
#define READ_BUF 2048

/* Save context for the small position writes that happen while reading. */
static const struct mos_api* g_save_api;
static void* g_save_host;

/* --------------------------------------------------------------- settings */

int rs_setting_daily(const struct mos_api* A, void* H) {
    char v[16];
    if (A != NULL && A->setting_get != NULL && A->setting_get(H, "rss.daily", v, (uint32_t)sizeof(v))) {
        int32_t n = ru_parse_int(v, RSS_DAILY_DEFAULT);
        if (n >= 5 && n <= 20 && (n % 5) == 0) {
            return (int)n;
        }
    }
    return RSS_DAILY_DEFAULT;
}

bool rs_setting_auto(const struct mos_api* A, void* H) {
    char v[8];
    if (A != NULL && A->setting_get != NULL && A->setting_get(H, "rss.auto", v, (uint32_t)sizeof(v))) {
        return !(v[0] == '0' && v[1] == '\0');
    }
    return true;
}

void rs_setting_store(const struct mos_api* A, void* H, int daily, bool auto_fetch) {
    if (A == NULL || A->setting_set == NULL) {
        return;
    }
    char v[16];
    ru_copy(v, (int)sizeof(v), "0");
    int n = ru_append_int(v, (int)sizeof(v), 0, daily);
    (void)n;
    A->setting_set(H, "rss.daily", v);
    A->setting_set(H, "rss.auto", auto_fetch ? "1" : "0");
}

/* ------------------------------------------------------------- line files */

typedef struct {
    void* file;
    char buf[READ_BUF];
    int pos;
    int len;
} LineReader;

static bool LR_Open(LineReader* r, const struct mos_api* A, void* H, const char* path) {
    memset(r, 0, sizeof(*r));
    if (A == NULL || A->file_open == NULL) {
        return false;
    }
    r->file = A->file_open(H, path, MOS_FILE_READ);
    return r->file != NULL;
}

/* Reads the next line (without the newline). Overlong lines are truncated.
 * Returns false at end of file. */
static bool LR_Next(LineReader* r, const struct mos_api* A, void* H, char* line, int cap) {
    int n = 0;
    line[0] = '\0';
    for (;;) {
        if (r->pos >= r->len) {
            int32_t got = A->file_read(H, r->file, r->buf, (uint32_t)sizeof(r->buf));
            if (got <= 0) {
                break;
            }
            r->len = (int)got;
            r->pos = 0;
        }
        char c = r->buf[r->pos++];
        if (c == '\n') {
            line[n] = '\0';
            return true;
        }
        if (c == '\r') {
            continue;
        }
        if (n + 1 < cap) {
            line[n++] = c;
        }
    }
    line[n] = '\0';
    return n > 0;
}

static void LR_Close(LineReader* r, const struct mos_api* A, void* H) {
    if (r->file != NULL && A->file_close != NULL) {
        A->file_close(H, r->file);
    }
    r->file = NULL;
}

typedef struct {
    void* file;
    char buf[READ_BUF];
    int len;
    bool ok;
} LineWriter;

/* Ledgers are written to <path>.tmp and renamed over the live file on close,
 * so a failed or interrupted save keeps the previous ledger. */
static void LW_TmpPath(char* tmp, int cap, const char* path) {
    ru_copy(tmp, cap, path);
    ru_append(tmp, cap, ru_len(tmp), ".tmp");
}

static bool LW_Open(LineWriter* w, const struct mos_api* A, void* H, const char* path) {
    memset(w, 0, sizeof(*w));
    if (A == NULL || A->file_open == NULL) {
        return false;
    }
    char tmp[96];
    LW_TmpPath(tmp, (int)sizeof(tmp), path);
    w->file = A->file_open(H, tmp, MOS_FILE_WRITE | MOS_FILE_CREATE | MOS_FILE_TRUNCATE);
    w->ok = (w->file != NULL);
    return w->ok;
}

static void LW_Flush(LineWriter* w, const struct mos_api* A, void* H) {
    int off = 0;
    while (w->ok && off < w->len) {
        int32_t wrote = A->file_write(H, w->file, w->buf + off, (uint32_t)(w->len - off));
        if (wrote <= 0) {
            w->ok = false;
            break;
        }
        off += (int)wrote;
    }
    w->len = 0;
}

static void LW_Raw(LineWriter* w, const struct mos_api* A, void* H, const char* s, int n) {
    if (!w->ok || n <= 0) {
        return;
    }
    if (w->len + n > (int)sizeof(w->buf)) {
        LW_Flush(w, A, H);
    }
    if (n > (int)sizeof(w->buf)) {
        /* write straight through for pathological lines */
        int off = 0;
        while (off < n) {
            int32_t wrote = A->file_write(H, w->file, s + off, (uint32_t)(n - off));
            if (wrote <= 0) {
                w->ok = false;
                return;
            }
            off += (int)wrote;
        }
        return;
    }
    memcpy(w->buf + w->len, s, (size_t)n);
    w->len += n;
}

static void LW_Line(LineWriter* w, const struct mos_api* A, void* H, const char* line) {
    LW_Raw(w, A, H, line, ru_len(line));
    LW_Raw(w, A, H, "\n", 1);
}

static bool LW_Close(LineWriter* w, const struct mos_api* A, void* H, const char* path) {
    LW_Flush(w, A, H);
    if (w->file != NULL && A->file_close != NULL) {
        A->file_close(H, w->file);
    }
    w->file = NULL;
    char tmp[96];
    LW_TmpPath(tmp, (int)sizeof(tmp), path);
    if (w->ok && A->file_rename != NULL && A->file_rename(H, tmp, path) == MOS_OK) {
        return true;
    }
    if (A->file_remove != NULL) {
        (void)A->file_remove(H, tmp);
    }
    return false;
}

/* Append one sanitized field. */
static int AddField(char* line, int cap, int n, const char* value) {
    char tmp[LINE_MAX];
    ru_copy(tmp, (int)sizeof(tmp), value != NULL ? value : "");
    ru_sanitize(tmp);
    n = ru_append(line, cap, n, tmp);
    n = ru_append_char(line, cap, n, '\t');
    return n;
}

static int FinishLine(char* line, int n) {
    if (n > 0 && line[n - 1] == '\t') {
        --n;
        line[n] = '\0';
    }
    return n;
}

static int Split(char* line, char** fields, int max) {
    int count = 0;
    char* p = line;
    while (count < max) {
        fields[count++] = p;
        char* tab = strchr(p, '\t');
        if (tab == NULL) {
            break;
        }
        *tab = '\0';
        p = tab + 1;
    }
    return count;
}

/* ------------------------------------------------------------------ load */

static void LoadFeeds(RssState* s, const struct mos_api* A, void* H) {
    LineReader r;
    if (!LR_Open(&r, A, H, "feeds.txt")) {
        return;
    }
    char line[LINE_MAX];
    while (s->feed_count < RSS_MAX_FEEDS && LR_Next(&r, A, H, line, (int)sizeof(line))) {
        char* f[8];
        int nf = Split(line, f, 8);
        if (nf < 7 || f[0][0] != 'F') {
            continue;
        }
        RssFeed* feed = &s->feeds[s->feed_count];
        ru_copy(feed->url, (int)sizeof(feed->url), f[1]);
        ru_copy(feed->title, (int)sizeof(feed->title), f[2]);
        feed->last_fetch = ru_parse_int(f[3], 0);
        feed->ok = f[4][0] == '1';
        feed->items = ru_parse_int(f[5], 0);
        ru_copy(feed->error, (int)sizeof(feed->error), f[6]);
        if (feed->url[0] != '\0') {
            ++s->feed_count;
        }
    }
    LR_Close(&r, A, H);
}

static void LoadItems(RssState* s, const struct mos_api* A, void* H) {
    LineReader r;
    if (!LR_Open(&r, A, H, "items.txt")) {
        return;
    }
    char line[LINE_MAX];
    while (s->item_count < RSS_MAX_ITEMS && LR_Next(&r, A, H, line, (int)sizeof(line))) {
        char* f[10];
        int nf = Split(line, f, 10);
        if (nf < 8 || f[0][0] != 'I') {
            continue;
        }
        RssItem* it = &s->items[s->item_count];
        ru_copy(it->key, (int)sizeof(it->key), f[1]);
        ru_copy(it->feed, (int)sizeof(it->feed), f[2]);
        ru_copy(it->title, (int)sizeof(it->title), f[3]);
        ru_copy(it->link, (int)sizeof(it->link), f[4]);
        it->pub = ru_parse_int(f[5], 0);
        it->fetched = ru_parse_int(f[6], 0);
        ru_copy(it->summary, (int)sizeof(it->summary), f[7]);
        if (it->key[0] != '\0') {
            ++s->item_count;
        }
    }
    LR_Close(&r, A, H);
}

static void LoadQueue(RssState* s, const struct mos_api* A, void* H) {
    LineReader r;
    if (!LR_Open(&r, A, H, "queue.txt")) {
        return;
    }
    s->queue_count = 0;
    s->queue_day = -1;
    char line[LINE_MAX];
    while (LR_Next(&r, A, H, line, (int)sizeof(line))) {
        char* f[10];
        int nf = Split(line, f, 10);
        if (nf >= 2 && f[0][0] == 'D') {
            s->queue_day = ru_parse_int(f[1], -1);
        } else if (nf >= 7 && f[0][0] == 'Q' && s->queue_count < RSS_MAX_QUEUE) {
            RssQueueItem* q = &s->queue[s->queue_count];
            ru_copy(q->key, (int)sizeof(q->key), f[1]);
            ru_copy(q->feed, (int)sizeof(q->feed), f[2]);
            ru_copy(q->title, (int)sizeof(q->title), f[3]);
            ru_copy(q->link, (int)sizeof(q->link), f[4]);
            q->pub = ru_parse_int(f[5], 0);
            ru_copy(q->summary, (int)sizeof(q->summary), f[6]);
            if (q->key[0] != '\0') {
                ++s->queue_count;
            }
        }
    }
    LR_Close(&r, A, H);
}

static void LoadSeen(RssState* s, const struct mos_api* A, void* H) {
    LineReader r;
    if (!LR_Open(&r, A, H, "seen.txt")) {
        return;
    }
    char line[LINE_MAX];
    while (s->seen_count < RSS_MAX_SEEN && LR_Next(&r, A, H, line, (int)sizeof(line))) {
        char* f[5];
        int nf = Split(line, f, 5);
        if (nf < 4 || f[0][0] != 'S') {
            continue;
        }
        RssSeen* e = &s->seen[s->seen_count];
        ru_copy(e->key, (int)sizeof(e->key), f[1]);
        e->day = ru_parse_int(f[2], 0);
        int st = ru_parse_int(f[3], 0);
        e->state = (uint8_t)(st >= 1 && st <= 3 ? st : 0);
        if (e->key[0] != '\0' && e->state != 0) {
            ++s->seen_count;
        }
    }
    LR_Close(&r, A, H);
}

static void LoadKept(RssState* s, const struct mos_api* A, void* H) {
    LineReader r;
    if (!LR_Open(&r, A, H, "kept.txt")) {
        return;
    }
    char line[LINE_MAX];
    while (s->kept_count < RSS_MAX_KEPT && LR_Next(&r, A, H, line, (int)sizeof(line))) {
        char* f[9];
        int nf = Split(line, f, 9);
        if (nf < 7 || f[0][0] != 'K') {
            continue;
        }
        RssKept* k = &s->kept[s->kept_count];
        ru_copy(k->key, (int)sizeof(k->key), f[1]);
        ru_copy(k->feed, (int)sizeof(k->feed), f[2]);
        ru_copy(k->title, (int)sizeof(k->title), f[3]);
        ru_copy(k->link, (int)sizeof(k->link), f[4]);
        k->pub = ru_parse_int(f[5], 0);
        k->saved = ru_parse_int(f[6], 0);
        if (k->key[0] != '\0') {
            ++s->kept_count;
        }
    }
    LR_Close(&r, A, H);
}

static void LoadPos(RssState* s, const struct mos_api* A, void* H) {
    LineReader r;
    if (!LR_Open(&r, A, H, "pos.txt")) {
        return;
    }
    char line[LINE_MAX];
    while (s->pos_count < RSS_MAX_POS && LR_Next(&r, A, H, line, (int)sizeof(line))) {
        char* f[4];
        int nf = Split(line, f, 4);
        if (nf < 3 || f[0][0] != 'P') {
            continue;
        }
        RssPos* p = &s->pos[s->pos_count];
        ru_copy(p->key, (int)sizeof(p->key), f[1]);
        p->off = ru_parse_int(f[2], 0);
        if (p->off < 0) {
            p->off = 0;
        }
        if (p->key[0] != '\0') {
            ++s->pos_count;
        }
    }
    LR_Close(&r, A, H);
}

/* Keys still referenced by cached items, the queue or the archive. */
static bool KnownKey(RssState* s, const char* key) {
    for (int i = 0; i < s->item_count; ++i) {
        if (ru_eq(s->items[i].key, key)) {
            return true;
        }
    }
    for (int i = 0; i < s->queue_count; ++i) {
        if (ru_eq(s->queue[i].key, key)) {
            return true;
        }
    }
    for (int i = 0; i < s->kept_count; ++i) {
        if (ru_eq(s->kept[i].key, key)) {
            return true;
        }
    }
    return false;
}

static void Prune(RssState* s, int32_t now) {
    if (now > 0) {
        int32_t cutoff = now - 120 * 86400;
        int w = 0;
        for (int i = 0; i < s->seen_count; ++i) {
            if (s->seen[i].day >= ru_day(cutoff)) {
                s->seen[w++] = s->seen[i];
            }
        }
        s->seen_count = w;

        cutoff = now - 30 * 86400;
        w = 0;
        for (int i = 0; i < s->item_count; ++i) {
            bool queued = false;
            for (int q = 0; q < s->queue_count; ++q) {
                if (ru_eq(s->queue[q].key, s->items[i].key)) {
                    queued = true;
                    break;
                }
            }
            if (queued || s->items[i].fetched >= cutoff || s->items[i].fetched == 0) {
                s->items[w++] = s->items[i];
            }
        }
        s->item_count = w;
    }
    int w = 0;
    for (int i = 0; i < s->pos_count; ++i) {
        if (KnownKey(s, s->pos[i].key)) {
            s->pos[w++] = s->pos[i];
        }
    }
    s->pos_count = w;
}

void rs_defaults(RssState* s) {
    if (s == NULL) {
        return;
    }
    memset(s, 0, sizeof(*s));
    s->queue_day = -1;
    s->daily = RSS_DAILY_DEFAULT;
    s->auto_fetch = true;
}

bool rs_load(RssState* s, const struct mos_api* A, void* H) {
    if (s == NULL) {
        return false;
    }
    rs_defaults(s);
    g_save_api = A;
    g_save_host = H;
    s->daily = rs_setting_daily(A, H);
    s->auto_fetch = rs_setting_auto(A, H);
    s->now = 0;
    if (A != NULL && A->time_epoch != NULL) {
        int64_t t = A->time_epoch(H);
        s->now = (t > 0 && t < 2000000000LL) ? (int32_t)t : 0;
    }
    if (A != NULL && A->dir_create != NULL) {
        A->dir_create(H, "articles");
    }
    LoadFeeds(s, A, H);
    LoadItems(s, A, H);
    LoadQueue(s, A, H);
    LoadSeen(s, A, H);
    LoadKept(s, A, H);
    LoadPos(s, A, H);
    for (int i = 0; i < s->feed_count; ++i) {
        if (s->feeds[i].last_fetch > s->last_fetch) {
            s->last_fetch = s->feeds[i].last_fetch;
        }
    }
    Prune(s, s->now);
    return true;
}

/* ------------------------------------------------------------------ save */

void rs_save_feeds(RssState* s, const struct mos_api* A, void* H) {
    LineWriter w;
    if (!LW_Open(&w, A, H, "feeds.txt")) {
        return;
    }
    char line[LINE_MAX];
    for (int i = 0; i < s->feed_count; ++i) {
        RssFeed* f = &s->feeds[i];
        int n = 0;
        line[0] = '\0';
        n = ru_append_char(line, (int)sizeof(line), n, 'F');
        n = ru_append_char(line, (int)sizeof(line), n, '\t');
        n = AddField(line, (int)sizeof(line), n, f->url);
        n = AddField(line, (int)sizeof(line), n, f->title);
        char num[16];
        ru_copy(num, (int)sizeof(num), "0");
        ru_append_int(num, (int)sizeof(num), 0, f->last_fetch);
        n = AddField(line, (int)sizeof(line), n, num);
        n = AddField(line, (int)sizeof(line), n, f->ok ? "1" : "0");
        ru_copy(num, (int)sizeof(num), "0");
        ru_append_int(num, (int)sizeof(num), 0, f->items);
        n = AddField(line, (int)sizeof(line), n, num);
        n = AddField(line, (int)sizeof(line), n, f->error);
        FinishLine(line, n);
        LW_Line(&w, A, H, line);
    }
    (void)LW_Close(&w, A, H, "feeds.txt");
}

void rs_save_items(RssState* s, const struct mos_api* A, void* H) {
    LineWriter w;
    if (!LW_Open(&w, A, H, "items.txt")) {
        return;
    }
    char line[LINE_MAX];
    for (int i = 0; i < s->item_count; ++i) {
        RssItem* it = &s->items[i];
        int n = 0;
        line[0] = '\0';
        n = ru_append_char(line, (int)sizeof(line), n, 'I');
        n = ru_append_char(line, (int)sizeof(line), n, '\t');
        char num[16];
        n = AddField(line, (int)sizeof(line), n, it->key);
        n = AddField(line, (int)sizeof(line), n, it->feed);
        n = AddField(line, (int)sizeof(line), n, it->title);
        n = AddField(line, (int)sizeof(line), n, it->link);
        ru_append_int(num, (int)sizeof(num), 0, it->pub);
        n = AddField(line, (int)sizeof(line), n, num);
        ru_append_int(num, (int)sizeof(num), 0, it->fetched);
        n = AddField(line, (int)sizeof(line), n, num);
        n = AddField(line, (int)sizeof(line), n, it->summary);
        FinishLine(line, n);
        LW_Line(&w, A, H, line);
    }
    (void)LW_Close(&w, A, H, "items.txt");
}

void rs_save_queue(RssState* s, const struct mos_api* A, void* H) {
    LineWriter w;
    if (!LW_Open(&w, A, H, "queue.txt")) {
        return;
    }
    char line[LINE_MAX];
    int n = 0;
    line[0] = '\0';
    n = ru_append(line, (int)sizeof(line), 0, "D\t");
    ru_append_int(line, (int)sizeof(line), n, s->queue_day);
    LW_Line(&w, A, H, line);
    for (int i = 0; i < s->queue_count; ++i) {
        RssQueueItem* q = &s->queue[i];
        char num[16];
        n = 0;
        line[0] = '\0';
        n = ru_append_char(line, (int)sizeof(line), n, 'Q');
        n = ru_append_char(line, (int)sizeof(line), n, '\t');
        n = AddField(line, (int)sizeof(line), n, q->key);
        n = AddField(line, (int)sizeof(line), n, q->feed);
        n = AddField(line, (int)sizeof(line), n, q->title);
        n = AddField(line, (int)sizeof(line), n, q->link);
        ru_append_int(num, (int)sizeof(num), 0, q->pub);
        n = AddField(line, (int)sizeof(line), n, num);
        n = AddField(line, (int)sizeof(line), n, q->summary);
        FinishLine(line, n);
        LW_Line(&w, A, H, line);
    }
    (void)LW_Close(&w, A, H, "queue.txt");
}

void rs_save_seen(RssState* s, const struct mos_api* A, void* H) {
    LineWriter w;
    if (!LW_Open(&w, A, H, "seen.txt")) {
        return;
    }
    char line[LINE_MAX];
    for (int i = 0; i < s->seen_count; ++i) {
        RssSeen* e = &s->seen[i];
        int n = 0;
        line[0] = '\0';
        n = ru_append(line, (int)sizeof(line), 0, "S\t");
        n = AddField(line, (int)sizeof(line), n, e->key);
        char num[16];
        ru_append_int(num, (int)sizeof(num), 0, e->day);
        n = AddField(line, (int)sizeof(line), n, num);
        ru_append_int(num, (int)sizeof(num), 0, e->state);
        n = AddField(line, (int)sizeof(line), n, num);
        FinishLine(line, n);
        LW_Line(&w, A, H, line);
    }
    (void)LW_Close(&w, A, H, "seen.txt");
}

void rs_save_kept(RssState* s, const struct mos_api* A, void* H) {
    LineWriter w;
    if (!LW_Open(&w, A, H, "kept.txt")) {
        return;
    }
    char line[LINE_MAX];
    for (int i = 0; i < s->kept_count; ++i) {
        RssKept* k = &s->kept[i];
        int n = 0;
        line[0] = '\0';
        n = ru_append(line, (int)sizeof(line), 0, "K\t");
        n = AddField(line, (int)sizeof(line), n, k->key);
        n = AddField(line, (int)sizeof(line), n, k->feed);
        n = AddField(line, (int)sizeof(line), n, k->title);
        n = AddField(line, (int)sizeof(line), n, k->link);
        char num[16];
        ru_append_int(num, (int)sizeof(num), 0, k->pub);
        n = AddField(line, (int)sizeof(line), n, num);
        ru_append_int(num, (int)sizeof(num), 0, k->saved);
        n = AddField(line, (int)sizeof(line), n, num);
        FinishLine(line, n);
        LW_Line(&w, A, H, line);
    }
    (void)LW_Close(&w, A, H, "kept.txt");
}

void rs_save_pos(RssState* s, const struct mos_api* A, void* H) {
    LineWriter w;
    if (!LW_Open(&w, A, H, "pos.txt")) {
        return;
    }
    char line[LINE_MAX];
    for (int i = 0; i < s->pos_count; ++i) {
        RssPos* p = &s->pos[i];
        int n = 0;
        line[0] = '\0';
        n = ru_append(line, (int)sizeof(line), 0, "P\t");
        n = AddField(line, (int)sizeof(line), n, p->key);
        char num[16];
        ru_append_int(num, (int)sizeof(num), 0, p->off);
        n = AddField(line, (int)sizeof(line), n, num);
        FinishLine(line, n);
        LW_Line(&w, A, H, line);
    }
    (void)LW_Close(&w, A, H, "pos.txt");
}

int32_t rs_pos_get(RssState* s, const char* key) {
    for (int i = 0; i < s->pos_count; ++i) {
        if (ru_eq(s->pos[i].key, key)) {
            return s->pos[i].off;
        }
    }
    return 0;
}

void rs_pos_set(RssState* s, const char* key, int32_t off) {
    if (s == NULL || key == NULL || key[0] == '\0') {
        return;
    }
    if (off < 0) {
        off = 0;
    }
    for (int i = 0; i < s->pos_count; ++i) {
        if (ru_eq(s->pos[i].key, key)) {
            s->pos[i].off = off;
            rs_save_pos(s, g_save_api, g_save_host);
            return;
        }
    }
    if (s->pos_count >= RSS_MAX_POS) {
        for (int i = 1; i < RSS_MAX_POS; ++i) {
            s->pos[i - 1] = s->pos[i];
        }
        --s->pos_count;
    }
    ru_copy(s->pos[s->pos_count].key, (int)sizeof(s->pos[0].key), key);
    s->pos[s->pos_count].off = off;
    ++s->pos_count;
    rs_save_pos(s, g_save_api, g_save_host);
}

/* -------------------------------------------------------------- articles */

static void ArticlePath(char* out, int cap, const char* key) {
    int n = ru_append(out, cap, 0, "articles/");
    n = ru_append(out, cap, n, key);
    (void)ru_append(out, cap, n, ".txt");
}

bool rs_article_exists(const struct mos_api* A, void* H, const char* key) {
    if (A == NULL || A->file_open == NULL || key == NULL || key[0] == '\0') {
        return false;
    }
    char path[64];
    ArticlePath(path, (int)sizeof(path), key);
    void* f = A->file_open(H, path, MOS_FILE_READ);
    if (f == NULL) {
        return false;
    }
    int64_t size = A->file_size != NULL ? A->file_size(H, f) : 0;
    A->file_close(H, f);
    return size > 0;
}

int rs_article_read(const struct mos_api* A, void* H, const char* key, char* out, int cap) {
    if (A == NULL || out == NULL || cap <= 1 || key == NULL) {
        return 0;
    }
    out[0] = '\0';
    char path[64];
    ArticlePath(path, (int)sizeof(path), key);
    void* f = A->file_open(H, path, MOS_FILE_READ);
    if (f == NULL) {
        return 0;
    }
    int n = 0;
    while (n < cap - 1) {
        int32_t got = A->file_read(H, f, out + n, (uint32_t)(cap - 1 - n));
        if (got <= 0) {
            break;
        }
        n += (int)got;
    }
    out[n] = '\0';
    A->file_close(H, f);
    return n;
}

bool rs_article_write(const struct mos_api* A, void* H, const char* key, const char* text, int len) {
    if (A == NULL || key == NULL || text == NULL || len <= 0) {
        return false;
    }
    char tmp[80];
    char path[64];
    ArticlePath(path, (int)sizeof(path), key);
    ru_copy(tmp, (int)sizeof(tmp), path);
    ru_append(tmp, (int)sizeof(tmp), ru_len(tmp), ".tmp");
    void* f = A->file_open(H, tmp, MOS_FILE_WRITE | MOS_FILE_CREATE | MOS_FILE_TRUNCATE);
    if (f == NULL) {
        return false;
    }
    int off = 0;
    bool ok = true;
    while (off < len) {
        int32_t wrote = A->file_write(H, f, text + off, (uint32_t)(len - off));
        if (wrote <= 0) {
            ok = false;
            break;
        }
        off += (int)wrote;
    }
    A->file_close(H, f);
    if (!ok) {
        if (A->file_remove != NULL) {
            A->file_remove(H, tmp);
        }
        return false;
    }
    if (A->file_rename == NULL || A->file_rename(H, tmp, path) != MOS_OK) {
        if (A->file_remove != NULL) {
            A->file_remove(H, tmp);
        }
        return false;
    }
    return true;
}
