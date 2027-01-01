#include "vcard.h"

/* Bounded helpers; no allocator, no stdio. Only mem* / strlen / strcmp style
 * helpers are used so the freestanding RISC-V link stays within mos/sdk/abi_symbols.txt. */
static size_t vc_len(const char* s) {
    size_t n = 0;
    if (s == NULL) return 0;
    while (s[n] != '\0') ++n;
    return n;
}

static void vc_copy(char* dst, size_t cap, const char* src) {
    size_t i = 0;
    if (dst == NULL || cap == 0) return;
    if (src != NULL) {
        while (src[i] != '\0' && i + 1 < cap) {
            dst[i] = src[i];
            ++i;
        }
    }
    dst[i] = '\0';
}

static char vc_upper(char c) {
    if (c >= 'a' && c <= 'z') return (char)(c - 'a' + 'A');
    return c;
}

static bool vc_eq_ci_n(const char* a, size_t alen, const char* b) {
    size_t i = 0;
    while (i < alen && b[i] != '\0') {
        if (vc_upper(a[i]) != vc_upper(b[i])) return false;
        ++i;
    }
    return i == alen && b[i] == '\0';
}

static int vc_ci_cmp(const char* a, const char* b) {
    size_t i = 0;
    while (a[i] != '\0' && b[i] != '\0') {
        char ca = vc_upper(a[i]);
        char cb = vc_upper(b[i]);
        if (ca != cb) return (unsigned char)ca < (unsigned char)cb ? -1 : 1;
        ++i;
    }
    if (a[i] == '\0' && b[i] == '\0') return 0;
    return a[i] == '\0' ? -1 : 1;
}

/* ------------------------------------------------------------- UTF-8 */
static size_t vc_utf8_one(const unsigned char* p, size_t avail, bool allow_file_ws) {
    if (avail == 0) return 0;
    unsigned char c = p[0];
    if (c < 0x80) {
        if (c < 0x20) {
            if (!(allow_file_ws && (c == '\t' || c == '\r' || c == '\n'))) return 0;
        } else if (c == 0x7f) {
            return 0;
        }
        return 1;
    }
    if (c >= 0xc2 && c <= 0xdf) {
        if (avail < 2) return 0;
        if (p[1] < 0x80 || p[1] > 0xbf) return 0;
        return 2;
    }
    if (c >= 0xe0 && c <= 0xef) {
        if (avail < 3) return 0;
        unsigned char lo = 0x80, hi = 0xbf;
        if (c == 0xe0) lo = 0xa0;
        else if (c == 0xed) hi = 0x9f;
        if (p[1] < lo || p[1] > hi) return 0;
        if (p[2] < 0x80 || p[2] > 0xbf) return 0;
        return 3;
    }
    if (c >= 0xf0 && c <= 0xf4) {
        if (avail < 4) return 0;
        unsigned char lo = 0x80, hi = 0xbf;
        if (c == 0xf0) lo = 0x90;
        else if (c == 0xf4) hi = 0x8f;
        if (p[1] < lo || p[1] > hi) return 0;
        if (p[2] < 0x80 || p[2] > 0xbf) return 0;
        if (p[3] < 0x80 || p[3] > 0xbf) return 0;
        return 4;
    }
    return 0;
}

bool vc_utf8_valid(const char* s, size_t len, bool allow_file_ws) {
    const unsigned char* p = (const unsigned char*)s;
    size_t i = 0;
    while (i < len) {
        size_t n = vc_utf8_one(p + i, len - i, allow_file_ws);
        if (n == 0) return false;
        i += n;
    }
    return true;
}

/* -------------------------------------------------------- escape/unescape */
bool vc_escape(const char* in, char* out, size_t cap, size_t* out_len) {
    if (in == NULL || out == NULL || cap == 0) return false;
    size_t n = 0;
    for (size_t i = 0; in[i] != '\0'; ++i) {
        char c = in[i];
        const char* rep = NULL;
        char one[2];
        if (c == '\\') rep = "\\\\";
        else if (c == ',') rep = "\\,";
        else if (c == ';') rep = "\\;";
        else if (c == '\n' || c == '\r') rep = "\\n";
        else {
            one[0] = c;
            one[1] = '\0';
            rep = one;
        }
        size_t rlen = 0;
        while (rep[rlen] != '\0') ++rlen;
        if (n + rlen + 1 > cap) return false;
        for (size_t k = 0; k < rlen; ++k) out[n++] = rep[k];
    }
    out[n] = '\0';
    if (out_len != NULL) *out_len = n;
    return true;
}

bool vc_unescape(const char* in, size_t len, char* out, size_t cap, size_t* out_len) {
    if (in == NULL || out == NULL || cap == 0) return false;
    size_t n = 0;
    size_t i = 0;
    while (i < len) {
        char c = in[i++];
        if (c == '\\') {
            if (i >= len) return false;
            char e = in[i++];
            if (e == '\\' || e == ',') c = e;
            else if (e == ';') c = ';';
            else if (e == ':') c = ':';
            else if (e == 'n' || e == 'N') c = '\n';
            else return false;
        }
        if (n + 1 >= cap) return false;
        out[n++] = c;
    }
    out[n] = '\0';
    if (out_len != NULL) *out_len = n;
    return true;
}

/* --------------------------------------------------------------- output */
typedef struct {
    char* out;
    size_t cap;
    size_t len;
    bool over;
} VcOut;

static void vc_o_bytes(VcOut* o, const char* s, size_t n) {
    if (o->over) return;
    if (n > o->cap - o->len) {
        o->over = true;
        return;
    }
    for (size_t i = 0; i < n; ++i) o->out[o->len + i] = s[i];
    o->len += n;
}

static void vc_o_line(VcOut* o, const char* line, size_t len) {
    size_t pos = 0;
    size_t cur = 0;
    bool first = true;
    while (pos < len) {
        size_t clen = vc_utf8_one((const unsigned char*)line + pos, len - pos, false);
        if (clen == 0) clen = 1;
        size_t used = (first ? 0 : 1) + cur;
        if (cur > 0 && used + clen > 75) {
            vc_o_bytes(o, "\r\n ", 3);
            first = false;
            cur = 0;
            used = 1;
        }
        (void)used;
        vc_o_bytes(o, line + pos, clen);
        cur += clen;
        pos += clen;
    }
    vc_o_bytes(o, "\r\n", 2);
}

typedef struct {
    char buf[VC_MAX_LINE + 1];
    size_t len;
    bool over;
} VcBuf;

static void vc_b_put(VcBuf* b, const char* s, size_t n) {
    if (b->over) return;
    if (n > sizeof(b->buf) - 1 - b->len) {
        b->over = true;
        return;
    }
    for (size_t i = 0; i < n; ++i) b->buf[b->len + i] = s[i];
    b->len += n;
}

static void vc_b_str(VcBuf* b, const char* s) { vc_b_put(b, s, vc_len(s)); }
static void vc_b_ch(VcBuf* b, char c) { vc_b_put(b, &c, 1); }

static bool vc_params_valid(const char* p) {
    size_t len = vc_len(p);
    if (len > VC_MAX_PARAMS) return false;
    if (!vc_utf8_valid(p, len, false)) return false;
    for (size_t i = 0; i < len; ++i) {
        if (p[i] == '\r' || p[i] == '\n') return false;
    }
    return true;
}

static VcWriteResult vc_write_card(VcOut* o, const VcCard* card, const VcBook* book,
                                   int raw_owner) {
    /* Validate fields first. */
    size_t fn_len = vc_len(card->fn);
    if (fn_len == 0 || fn_len > VC_MAX_FN || !vc_utf8_valid(card->fn, fn_len, true)) {
        return VC_WRITE_INVALID;
    }
    if (card->phone_count > VC_MAX_PHONES) return VC_WRITE_INVALID;
    char esc[VC_MAX_FN * 2 + 1];
    size_t esc_len = 0;
    if (!vc_escape(card->fn, esc, sizeof(esc), &esc_len)) return VC_WRITE_INVALID;

    VcBuf b;
    b.len = 0;
    b.over = false;
    vc_o_line(o, "BEGIN:VCARD", 11);
    vc_o_line(o, "VERSION:3.0", 11);

    b.len = 0; b.over = false;
    vc_b_str(&b, "FN:");
    vc_b_put(&b, esc, esc_len);
    if (b.over) return VC_WRITE_FULL;
    vc_o_line(o, b.buf, b.len);

    b.len = 0; b.over = false;
    vc_b_str(&b, "N:");
    if (card->n_raw[0] != '\0') {
        size_t raw_len = vc_len(card->n_raw);
        if (raw_len > VC_MAX_N_RAW || !vc_utf8_valid(card->n_raw, raw_len, true)) {
            return VC_WRITE_INVALID;
        }
        vc_b_put(&b, card->n_raw, raw_len);
    } else {
        vc_b_put(&b, esc, esc_len);
        vc_b_str(&b, ";;;;");
    }
    if (b.over) return VC_WRITE_FULL;
    vc_o_line(o, b.buf, b.len);

    for (int i = 0; i < (int)card->phone_count; ++i) {
        const VcPhone* ph = &card->phones[i];
        size_t vlen = vc_len(ph->value);
        if (vlen == 0 || vlen > VC_MAX_TEL || !vc_utf8_valid(ph->value, vlen, true)) {
            return VC_WRITE_INVALID;
        }
        if (ph->params[0] != '\0' && !vc_params_valid(ph->params)) return VC_WRITE_INVALID;
        char tesc[VC_MAX_TEL * 2 + 1];
        size_t tlen = 0;
        if (!vc_escape(ph->value, tesc, sizeof(tesc), &tlen)) return VC_WRITE_INVALID;
        b.len = 0; b.over = false;
        vc_b_str(&b, "TEL");
        if (ph->params[0] != '\0') {
            vc_b_ch(&b, ';');
            vc_b_str(&b, ph->params);
        }
        vc_b_ch(&b, ':');
        vc_b_put(&b, tesc, tlen);
        if (b.over) return VC_WRITE_FULL;
        vc_o_line(o, b.buf, b.len);
    }

    if (raw_owner >= 0 && raw_owner < book->card_count) {
        const VcCard* src = &book->cards[raw_owner];
        for (int k = 0; k < (int)src->raw_count; ++k) {
            int idx = (int)src->raw_start + k;
            if (idx < 0 || idx >= book->raw_count) return VC_WRITE_INVALID;
            const char* rp = book->raw_props[idx];
            size_t rlen = vc_len(rp);
            if (rlen == 0 || rlen > VC_MAX_RAW_PROP || !vc_utf8_valid(rp, rlen, true)) {
                return VC_WRITE_INVALID;
            }
            /* Drop fold-whitespace bytes retained by the reader for display so
             * unknown property values are serialized without drift. */
            char clean[VC_MAX_RAW_PROP + 1];
            size_t cl = 0;
            for (size_t i = 0; i < rlen; ++i) {
                if (idx < VC_MAX_RAW_PROPS &&
                    (book->raw_fold_mask[idx][i / 8] & (uint8_t)(1u << (i % 8))) != 0) {
                    continue;
                }
                clean[cl++] = rp[i];
            }
            vc_o_line(o, clean, cl);
        }
    }
    vc_o_line(o, "END:VCARD", 9);
    if (o->over) return VC_WRITE_FULL;
    return VC_WRITE_OK;
}

VcWriteResult vc_write_book(const VcBook* book, int omit_index, int replace_index,
                            const VcCard* replacement, bool append_card,
                            char* out, size_t cap, size_t* out_len) {
    if (out_len != NULL) *out_len = 0;
    if (book == NULL || out == NULL || book->read_only || book->parse_failed) return VC_WRITE_INVALID;
    if (omit_index < -1 || omit_index >= book->card_count) return VC_WRITE_INVALID;
    if (replace_index < -1 || replace_index >= book->card_count) return VC_WRITE_INVALID;
    if (append_card && replacement == NULL) return VC_WRITE_INVALID;

    VcOut o;
    o.out = out;
    o.cap = cap;
    o.len = 0;
    o.over = false;

    for (int i = 0; i < book->card_count; ++i) {
        if (i == omit_index) continue;
        const VcCard* card = &book->cards[i];
        int raw_owner = i;
        if (i == replace_index) {
            if (replacement == NULL) return VC_WRITE_INVALID;
            card = replacement;
        }
        VcWriteResult r = vc_write_card(&o, card, book, raw_owner);
        if (r != VC_WRITE_OK) return r;
    }
    if (append_card) {
        VcWriteResult r = vc_write_card(&o, replacement, book, -1);
        if (r != VC_WRITE_OK) return r;
    }
    if (o.over) return VC_WRITE_FULL;
    if (o.len < o.cap) o.out[o.len] = '\0';
    if (out_len != NULL) *out_len = o.len;
    return VC_WRITE_OK;
}

/* -------------------------------------------------------------- parsing */
typedef struct {
    VcBook* book;
    VcCard tmp;
    bool in_card;
    bool card_bad;
    bool has_version;
    bool has_fn;
    bool has_n;
    int raw_start;
    bool stop;
    bool partial;
    bool saw_card;
    bool card_unpreserved;
    char scratch[VC_MAX_N_RAW + 1];
} VcParse;

static void vc_line_reset(VcParse* st) {
    st->in_card = true;
    st->card_bad = false;
    st->has_version = false;
    st->has_fn = false;
    st->has_n = false;
    st->card_unpreserved = false;
    st->raw_start = st->book->raw_count;
    /* zero tmp without pulling string.h into the caller API surface */
    unsigned char* p = (unsigned char*)&st->tmp;
    for (size_t i = 0; i < sizeof(st->tmp); ++i) p[i] = 0;
}

static void vc_finish_bad_card(VcParse* st) {
    st->book->raw_count = st->raw_start;
    st->book->read_only = true;
    st->partial = true;
    st->in_card = false;
    st->card_bad = false;
}

static bool vc_line_is_modeled(const char* line, size_t len) {
    size_t end = 0;
    while (end < len && line[end] != ';' && line[end] != ':') ++end;
    if (end == 0 || end > 16) return false;
    for (size_t i = 0; i < end; ++i) {
        if (line[i] == '.') return false;
    }
    return vc_eq_ci_n(line, end, "FN") || vc_eq_ci_n(line, end, "N") ||
           vc_eq_ci_n(line, end, "TEL") || vc_eq_ci_n(line, end, "VERSION") ||
           vc_eq_ci_n(line, end, "BEGIN") || vc_eq_ci_n(line, end, "END");
}

static void vc_process_line(VcParse* st, const char* line, size_t len, const uint8_t* folds) {
    VcBook* book = st->book;
    if (st->stop) return;
    if (len == 0) return;

    if (!st->in_card) {
        if (vc_eq_ci_n(line, len, "BEGIN:VCARD")) {
            vc_line_reset(st);
            st->saw_card = true;
            return;
        }
        book->read_only = true;
        if (book->card_count == 0) book->parse_failed = true;
        vc_copy(book->warning, sizeof(book->warning),
                "Unrecognized content outside a card (read-only).");
        st->stop = true;
        return;
    }

    if (vc_eq_ci_n(line, len, "END:VCARD")) {
        if (st->card_bad || !st->has_version || !st->has_fn || !st->has_n) {
            vc_finish_bad_card(st);
        } else {
            if (book->card_count >= VC_MAX_CONTACTS) {
                book->read_only = true;
                vc_copy(book->warning, sizeof(book->warning),
                        "Too many contacts to edit safely (read-only).");
                book->raw_count = st->raw_start;
                st->stop = true;
                st->in_card = false;
                return;
            }
            st->tmp.raw_start = (uint16_t)st->raw_start;
            int rc = book->raw_count - st->raw_start;
            if (rc < 0 || rc > 255) {
                vc_finish_bad_card(st);
                return;
            }
            st->tmp.raw_count = (uint8_t)rc;
            book->cards[book->card_count++] = st->tmp;
            if (st->card_unpreserved) {
                book->read_only = true;
                vc_copy(book->warning, sizeof(book->warning),
                        "Some property parameters cannot be preserved (read-only).");
            }
            st->in_card = false;
            st->card_bad = false;
        }
        return;
    }
    if (vc_eq_ci_n(line, len, "BEGIN:VCARD")) {
        st->card_bad = true;
        return;
    }
    if (st->card_bad) return;

    /* Locate the first colon outside quoted parameter values. */
    bool quoted = false;
    size_t colon = len;
    for (size_t i = 0; i < len; ++i) {
        char c = line[i];
        if (c == '"') quoted = !quoted;
        else if (c == ':' && !quoted) {
            colon = i;
            break;
        }
    }
    if (colon == len || quoted) {
        st->card_bad = true;
        return;
    }
    size_t semi = colon;
    for (size_t i = 0; i < colon; ++i) {
        if (line[i] == ';') {
            semi = i;
            break;
        }
    }
    size_t name_len = semi;
    if (name_len == 0 || name_len > 32) {
        st->card_bad = true;
        return;
    }
    char name[33];
    bool grouped = false;
    for (size_t i = 0; i < name_len; ++i) {
        char c = line[i];
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                  (c >= '0' && c <= '9') || c == '-' || c == '.';
        if (!ok) {
            st->card_bad = true;
            return;
        }
        if (c == '.') grouped = true;
        name[i] = vc_upper(c);
    }
    name[name_len] = '\0';
    /* group prefix allowed only in the form group.NAME; property after dot */
    if (grouped) {
        size_t last = 0;
        for (size_t i = 0; i < name_len; ++i) {
            if (line[i] == '.') last = i;
        }
        if (last == 0 || last + 1 >= name_len) {
            st->card_bad = true;
            return;
        }
    }
    size_t params_len = semi < colon ? colon - semi - 1 : 0;
    const char* params = semi < colon ? line + semi + 1 : "";
    const char* value = line + colon + 1;
    size_t vlen = len - colon - 1;

    bool known_name = !grouped;
    if (known_name && params_len != 0 &&
        (vc_eq_ci_n(name, name_len, "FN") || vc_eq_ci_n(name, name_len, "N"))) {
        /* The current model has no FN/N parameter slots. Preserve imported
         * data by refusing rewrite rather than silently losing metadata. */
        book->read_only = true;
        vc_copy(book->warning, sizeof(book->warning),
                "Contact name parameters require read-only import.");
    }

    if (known_name && vc_eq_ci_n(name, name_len, "VERSION")) {
        if (st->has_version || !vc_eq_ci_n(value, vlen, "3.0")) {
            st->card_bad = true;
            return;
        }
        st->has_version = true;
        return;
    }
    if (known_name && vc_eq_ci_n(name, name_len, "FN")) {
        if (!st->has_fn) {
            size_t dlen = 0;
            if (!vc_unescape(value, vlen, st->tmp.fn, sizeof(st->tmp.fn), &dlen) || dlen == 0 ||
                dlen > VC_MAX_FN) {
                st->card_bad = true;
                return;
            }
            if (params_len > 0) st->card_unpreserved = true;
            st->has_fn = true;
            return;
        }
    } else if (known_name && vc_eq_ci_n(name, name_len, "N")) {
        if (!st->has_n) {
            if (vlen == 0 || vlen > VC_MAX_N_RAW) {
                st->card_bad = true;
                return;
            }
            size_t dlen = 0;
            if (!vc_unescape(value, vlen, st->scratch, sizeof(st->scratch), &dlen) || dlen == 0) {
                st->card_bad = true;
                return;
            }
            for (size_t i = 0; i < vlen; ++i) st->tmp.n_raw[i] = value[i];
            st->tmp.n_raw[vlen] = '\0';
            if (params_len > 0) st->card_unpreserved = true;
            st->has_n = true;
            return;
        }
    } else if (known_name && vc_eq_ci_n(name, name_len, "TEL")) {
        if (st->tmp.phone_count >= VC_MAX_PHONES || params_len > VC_MAX_PARAMS) {
            st->card_bad = true;
            return;
        }
        size_t dlen = 0;
        if (!vc_unescape(value, vlen, st->scratch, sizeof(st->scratch), &dlen) || dlen == 0 ||
            dlen > VC_MAX_TEL) {
            st->card_bad = true;
            return;
        }
        VcPhone* ph = &st->tmp.phones[st->tmp.phone_count];
        for (size_t i = 0; i < params_len; ++i) ph->params[i] = params[i];
        ph->params[params_len] = '\0';
        for (size_t i = 0; i < dlen; ++i) ph->value[i] = st->scratch[i];
        ph->value[dlen] = '\0';
        st->tmp.phone_count++;
        return;
    } else if (known_name && (vc_eq_ci_n(name, name_len, "BEGIN") ||
                              vc_eq_ci_n(name, name_len, "END"))) {
        st->card_bad = true;
        return;
    }

    /* Everything else is retained verbatim as a raw logical line. */
    if (len > VC_MAX_RAW_PROP || book->raw_count >= VC_MAX_RAW_PROPS) {
        st->card_bad = true;
        return;
    }
    char* dst = book->raw_props[book->raw_count];
    for (size_t i = 0; i < len; ++i) dst[i] = line[i];
    dst[len] = '\0';
    for (size_t i = 0; i < (VC_MAX_RAW_PROP + 7) / 8; ++i) {
        book->raw_fold_mask[book->raw_count][i] = folds != NULL ? folds[i] : 0;
    }
    book->raw_count++;
}

void vc_book_clear(VcBook* book) {
    if (book == NULL) return;
    unsigned char* p = (unsigned char*)book;
    for (size_t i = 0; i < sizeof(*book); ++i) p[i] = 0;
}

void vc_book_warning(VcBook* book, const char* text) {
    if (book == NULL) return;
    vc_copy(book->warning, sizeof(book->warning), text);
}

bool vc_parse(const uint8_t* data, size_t len, VcBook* book) {
    if (book == NULL) return false;
    vc_book_clear(book);
    if (len == 0) return true;
    if (data == NULL || len > VC_MAX_FILE) {
        book->read_only = true;
        book->parse_failed = true;
        vc_copy(book->warning, sizeof(book->warning), "Invalid or oversized address book (read-only).");
        return false;
    }

    size_t start = 0;
    if (len >= 3 && data[0] == 0xef && data[1] == 0xbb && data[2] == 0xbf) start = 3;
    if (start >= len) return true; /* BOM-only is treated as an empty book */

    if (!vc_utf8_valid((const char*)data + start, len - start, true)) {
        book->read_only = true;
        book->parse_failed = true;
        vc_copy(book->warning, sizeof(book->warning),
                "Address book is not valid UTF-8 text (read-only).");
        return false;
    }

    VcParse st;
    st.book = book;
    st.in_card = false;
    st.card_bad = false;
    st.has_version = false;
    st.has_fn = false;
    st.has_n = false;
    st.card_unpreserved = false;
    st.raw_start = 0;
    st.stop = false;
    st.partial = false;
    st.saw_card = false;

    char line[VC_MAX_LINE + 1];
    uint8_t line_folds[(VC_MAX_RAW_PROP + 7) / 8];
    size_t line_len = 0;
    bool have_line = false;
    bool line_over = false;
    bool line_bad = false;
    for (size_t k = 0; k < sizeof(line_folds); ++k) line_folds[k] = 0;

    size_t i = start;
    while (i < len && !st.stop) {
        size_t pstart = i;
        while (i < len && data[i] != '\n') ++i;
        size_t pend = i;
        if (i < len && data[i] == '\n') ++i;
        if (pend > pstart && data[pend - 1] == '\r') --pend;

        bool cont = (pend > pstart && (data[pstart] == ' ' || data[pstart] == '\t'));
        bool modeled = cont && vc_line_is_modeled(line, line_len);
        size_t skip = (cont && modeled) ? 1 : 0;
        const char* content = (const char*)data + pstart + skip;
        size_t clen = pend - (pstart + skip);
        bool has_cr = false;
        for (size_t k = 0; k < clen; ++k) {
            if (content[k] == '\r') {
                has_cr = true;
                break;
            }
        }

        if (cont) {
            if (!have_line) {
                if (st.in_card) st.card_bad = true;
                else {
                    book->read_only = true;
                    book->parse_failed = true;
                    vc_copy(book->warning, sizeof(book->warning),
                            "Address book has an orphan continuation line (read-only).");
                    st.stop = true;
                }
                continue;
            }
            if (has_cr) line_bad = true;
            if (!line_over && !line_bad) {
                if (clen > (sizeof(line) - 1) - line_len) {
                    line_over = true;
                } else {
                    if (cont && !modeled && clen > 0 && line_len < VC_MAX_RAW_PROP) {
                        line_folds[line_len / 8] |= (uint8_t)(1u << (line_len % 8));
                    }
                    for (size_t k = 0; k < clen; ++k) line[line_len + k] = content[k];
                    line_len += clen;
                }
            }
        } else {
            if (have_line) {
                if (line_over || line_bad) {
                    if (st.in_card) st.card_bad = true;
                    else {
                        book->read_only = true;
                        book->parse_failed = true;
                        vc_copy(book->warning, sizeof(book->warning),
                                "Address book line is too long or malformed (read-only).");
                        st.stop = true;
                    }
                } else if (line_len > 0) {
                    line[line_len] = '\0';
                    vc_process_line(&st, line, line_len, line_folds);
                }
                if (st.stop) break;
            }
            have_line = true;
            line_len = 0;
            for (size_t k = 0; k < sizeof(line_folds); ++k) line_folds[k] = 0;
            line_bad = has_cr;
            if (has_cr || clen > sizeof(line) - 1) {
                line_over = true;
            } else {
                line_over = false;
                for (size_t k = 0; k < clen; ++k) line[k] = content[k];
                line_len = clen;
            }
        }
    }

    if (!st.stop && have_line) {
        if (line_over || line_bad) {
            if (st.in_card) st.card_bad = true;
            else {
                book->read_only = true;
                book->parse_failed = true;
                vc_copy(book->warning, sizeof(book->warning),
                        "Address book line is too long or malformed (read-only).");
            }
        } else if (line_len > 0) {
            line[line_len] = '\0';
            vc_process_line(&st, line, line_len, line_folds);
        }
    }
    if (st.in_card && !st.stop) {
        /* Unterminated final card: skip it, keep earlier cards read-only. */
        vc_finish_bad_card(&st);
    }
    if (st.partial) book->read_only = true;
    if (book->read_only && book->warning[0] == '\0') {
        if (book->card_count > 0) {
            vc_copy(book->warning, sizeof(book->warning),
                    "Some cards are malformed and were skipped (read-only).");
        } else {
            book->parse_failed = true;
            vc_copy(book->warning, sizeof(book->warning),
                    "Address book is malformed or unsupported (read-only).");
        }
    }
    if (!book->read_only && !st.saw_card) {
        /* Non-empty bytes with no card at all (e.g. blank lines only). */
        book->read_only = true;
        book->parse_failed = true;
        vc_copy(book->warning, sizeof(book->warning),
                "Address book has no vCard content (read-only).");
    }
    if (book->read_only && book->card_count == 0) book->parse_failed = true;
    return !book->read_only;
}

void vc_phone_label(const char* params, char* out, size_t cap) {
    if (out == NULL || cap == 0) return;
    const char* label = "Phone";
    if (params != NULL) {
        size_t n = vc_len(params);
        /* Token-ish scan so TYPE=CELL,PREF, TYPE="WORK", etc. work. */
        for (size_t i = 0; i + 4 <= n; ++i) {
            if (vc_eq_ci_n(params + i, 4, "CELL")) { label = "Mobile"; break; }
            if (vc_eq_ci_n(params + i, 4, "HOME")) { label = "Home"; break; }
            if (vc_eq_ci_n(params + i, 4, "WORK")) { label = "Work"; break; }
            if (vc_eq_ci_n(params + i, 3, "FAX")) { label = "Fax"; break; }
        }
    }
    vc_copy(out, cap, label);
}

/* Unused helper referenced to keep compilers from warning on some builds. */
int vc_ci_compare_unused(const char* a, const char* b) { return vc_ci_cmp(a, b); }
