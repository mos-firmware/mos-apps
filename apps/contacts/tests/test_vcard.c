/* Unit tests for the bounded vCard 3.0 parser/writer (apps/contacts/vcard.c). */
#include <stdio.h>
#include <string.h>
#include "../vcard.h"

static int g_fail = 0;
static int g_checks = 0;

static void check(int ok, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_fail;
        printf("  [FAIL] %s\n", what);
    }
}

static VcBook g_book;
static VcBook g_book2;
static char g_out[VC_MAX_FILE + 64];

static const char* k_src =
    "\xEF\xBB\xBF"
    "BEGIN:VCARD\r\n"
    "VERSION:3.0\r\n"
    "FN:Jane\\, Doe\\; Jr\\\\\r\n"
    "N:Doe;Jane;;;\r\n"
    "TEL;TYPE=CELL,PREF:+15550101\r\n"
    "tel;TYPE=HOME:+1 (555) 010-1020\r\n"
    "ORG:Acme, Inc.\r\n"
    "X-CUSTOM;X-PARAM=\"a,b\":value\\,with\\;escapes\r\n"
    "NOTE:Long note folded with crlf continuation that should be\r\n"
    " kept as one logical property line for preservation\r\n"
    "END:VCARD\r\n";

static void test_escape_unescape(void) {
    char esc[128], dec[128];
    size_t elen = 0, dlen = 0;
    const char* in = "a,b;c\\d\ne";
    check(vc_escape(in, esc, sizeof(esc), &elen), "escape ok");
    check(strcmp(esc, "a\\,b\\;c\\\\d\\ne") == 0, "escape exact");
    check(vc_unescape(esc, strlen(esc), dec, sizeof(dec), &dlen), "unescape ok");
    check(strcmp(dec, in) == 0 && dlen == strlen(in), "escape/unescape roundtrip");
    check(vc_unescape("abc\\", 4, dec, sizeof(dec), &dlen) == false, "trailing backslash rejected");
    check(vc_unescape("a\\x", 3, dec, sizeof(dec), &dlen) == false, "unknown escape rejected");
    check(vc_unescape("abc", 3, dec, 3, &dlen) == false, "unescape overflow rejected");
    check(vc_escape("\xEF\xBF\xBD", esc, sizeof(esc), &elen), "utf8 escape ok");
    check(strcmp(esc, "\xEF\xBF\xBD") == 0, "utf8 bytes preserved");
}

static void test_fold_and_parse(void) {
    vc_book_clear(&g_book);
    VcCard card;
    memset(&card, 0, sizeof(card));
    /* 40 x 2-byte UTF-8 = 80 bytes (max FN), no escapes; must fold safely. */
    for (int i = 0; i < 40; ++i) {
        card.fn[i * 2] = (char)0xC3;
        card.fn[i * 2 + 1] = (char)0xA9;
    }
    card.fn[80] = '\0';
    strcpy(card.phones[0].params, "TYPE=CELL");
    strcpy(card.phones[0].value, "+15550101");
    card.phone_count = 1;
    size_t olen = 0;
    check(vc_write_book(&g_book, -1, -1, &card, true, g_out, sizeof(g_out), &olen) ==
              VC_WRITE_OK, "write folded book");
    check(olen > 0, "folded output nonempty");

    /* Every physical line <=75 octets, CRLF only, continuations start with WSP,
     * and every line (and continuation payload) is independently valid UTF-8. */
    int lines = 0, bad_len = 0, bad_utf8 = 0, bad_crlf = 0, bad_cont = 0;
    size_t pos = 0;
    while (pos < olen) {
        size_t end = pos;
        while (end < olen && g_out[end] != '\n') ++end;
        if (end >= olen || end == pos || g_out[end - 1] != '\r') bad_crlf++;
        size_t llen = (end > pos && g_out[end - 1] == '\r') ? end - pos - 1 : end - pos;
        if (llen > 75) bad_len++;
        if (lines > 0 && lines != 4 && llen > 0 &&
            (g_out[pos] == ' ' || g_out[pos] == '\t')) {
            if (!vc_utf8_valid(g_out + pos + 1, llen - 1, false)) bad_utf8++;
        } else if (!vc_utf8_valid(g_out + pos, llen, false)) {
            bad_utf8++;
        }
        /* A folded continuation follows a line that was 75 bytes long. */
        if (lines > 0 && g_out[pos] == ' ' && llen > 75) bad_cont++;
        ++lines;
        pos = end + 1;
    }
    check(lines >= 6, "expected folded lines");
    check(bad_len == 0, "every physical line <= 75 octets");
    check(bad_crlf == 0, "CRLF line endings only");
    check(bad_utf8 == 0, "no UTF-8 code point split across lines");
    check(bad_cont == 0, "continuation sanity");

    /* Unfold and parse back. */
    char unfolded[1024];
    size_t u = 0;
    for (size_t i = 0; i < olen; ++i) {
        if (g_out[i] == '\r' && i + 2 < olen && g_out[i + 1] == '\n' &&
            (g_out[i + 2] == ' ' || g_out[i + 2] == '\t')) {
            i += 2;
            continue;
        }
        if (u + 1 < sizeof(unfolded)) unfolded[u++] = g_out[i];
    }
    unfolded[u] = '\0';
    check(strstr(unfolded, "FN:") != NULL, "unfolded FN line present");
    check(vc_parse((const uint8_t*)g_out, olen, &g_book2), "folded output parses");
    check(g_book2.card_count == 1, "one card");
    check(strcmp(g_book2.cards[0].fn, card.fn) == 0, "FN roundtrip exact");
    check(strcmp(g_book2.cards[0].phones[0].value, "+15550101") == 0, "TEL roundtrip");
    check(strncmp(g_book2.cards[0].n_raw, card.fn, strlen(card.fn)) == 0 &&
              strcmp(g_book2.cards[0].n_raw + strlen(card.fn), ";;;;") == 0,
          "generated N family component and four empty components");
}

static void test_parse_unknown_and_rewrite(void) {
    size_t len = strlen(k_src);
    check(vc_parse((const uint8_t*)k_src, len, &g_book), "valid fixture parses writable");
    check(g_book.card_count == 1, "one card parsed");
    const VcCard* c = &g_book.cards[0];
    check(strcmp(c->fn, "Jane, Doe; Jr\\") == 0, "escaped FN decoded");
    check(strcmp(c->n_raw, "Doe;Jane;;;") == 0, "N preserved raw");
    check(c->phone_count == 2, "multiple TEL parsed");
    check(strcmp(c->phones[0].params, "TYPE=CELL,PREF") == 0, "TEL params preserved");
    check(strcmp(c->phones[0].value, "+15550101") == 0, "first TEL text");
    check(strcmp(c->phones[1].params, "TYPE=HOME") == 0, "second TEL params");
    check(strcmp(c->phones[1].value, "+1 (555) 010-1020") == 0, "second TEL text preserved");
    check(c->raw_count == 3, "ORG/X-CUSTOM/NOTE retained raw");
    check(strcmp(g_book.raw_props[c->raw_start], "ORG:Acme, Inc.") == 0, "ORG raw");
    check(strcmp(g_book.raw_props[c->raw_start + 1],
                 "X-CUSTOM;X-PARAM=\"a,b\":value\\,with\\;escapes") == 0, "X-CUSTOM raw");
    check(strncmp(g_book.raw_props[c->raw_start + 2],
                  "NOTE:Long note folded with crlf continuation that should be kept as one logical property line for preservation",
                  104) == 0, "folded NOTE unfolded into one raw line");

    /* Replace the card: update first TEL, keep unknown props + N raw. */
    VcCard rep;
    memcpy(&rep, c, sizeof(rep));
    strcpy(rep.phones[0].value, "+15550199");
    size_t olen = 0;
    check(vc_write_book(&g_book, -1, 0, &rep, false, g_out, sizeof(g_out), &olen) ==
              VC_WRITE_OK, "rewrite edited card");
    const char* o = g_out;
    check(strncmp(o, "BEGIN:VCARD\r\nVERSION:3.0\r\n", 24) == 0, "canonical header");
    check(strstr(o, "TEL;TYPE=CELL,PREF:+15550199\r\n") != NULL, "edited TEL present");
    check(strstr(o, "TEL;TYPE=HOME:+1 (555) 010-1020\r\n") != NULL, "other TEL preserved");
    check(strstr(o, "N:Doe;Jane;;;\r\n") != NULL, "raw N preserved");
    check(strstr(o, "ORG:Acme, Inc.\r\n") != NULL, "unknown ORG survives write");
    check(strstr(o, "X-CUSTOM;X-PARAM=\"a,b\":value\\,with\\;escapes\r\n") != NULL,
          "unknown X-CUSTOM survives write");
    /* No lone LF and ends with CRLF. */
    int lone_lf = 0;
    for (size_t i = 0; i < olen; ++i) {
        if (g_out[i] == '\n' && (i == 0 || g_out[i - 1] != '\r')) lone_lf++;
    }
    check(lone_lf == 0, "rewrite has CRLF only");
    check(olen >= 2 && g_out[olen - 2] == '\r' && g_out[olen - 1] == '\n', "ends CRLF");
    check(vc_parse((const uint8_t*)g_out, olen, &g_book2), "rewritten file parses");
    check(g_book2.card_count == 1 && g_book2.cards[0].raw_count == 3, "unknowns survive reparsing");
    check(strcmp(g_book2.cards[0].phones[0].value, "+15550199") == 0, "new TEL reparsed");
}

static void test_lf_and_empty(void) {
    const char* lf =
        "BEGIN:VCARD\nVERSION:3.0\nFN:LF Person\nN:Person;LF;;;\nTEL;TYPE=CELL:+15550111\nEND:VCARD\n";
    check(vc_parse((const uint8_t*)lf, strlen(lf), &g_book), "LF input accepted");
    check(g_book.card_count == 1, "LF card parsed");
    strcpy(g_book.cards[0].phones[0].value, "+15550112");
    size_t olen = 0;
    check(vc_write_book(&g_book, -1, 0, &g_book.cards[0], false, g_out, sizeof(g_out), &olen) ==
              VC_WRITE_OK, "LF rewrite ok");
    check(strstr(g_out, "\r\n") != NULL, "output CRLF");
    check(g_out[0] != (char)0xEF, "writer omits BOM");

    vc_book_clear(&g_book);
    size_t elen = 99;
    check(vc_write_book(&g_book, -1, -1, NULL, false, g_out, sizeof(g_out), &elen) ==
              VC_WRITE_OK && elen == 0, "empty book writes zero bytes");
    check(vc_parse((const uint8_t*)"", 0, &g_book2) && !g_book2.read_only, "empty file is writable");
}

static void test_corrupt_readonly(void) {
    struct { const char* text; size_t len; int keep_cards; } cases[] = {
        {"BEGIN:VCARD\r\nVERSION:3.0\r\nFN:A\r\nN:A;;;;\r\n", (size_t)-1, 0},
        {"BEGIN:VCARD\r\nFN:A\r\nN:A;;;;\r\nEND:VCARD\r\n", (size_t)-1, 0},
        {"BEGIN:VCARD\r\nVERSION:2.1\r\nFN:A\r\nN:A;;;;\r\nEND:VCARD\r\n", (size_t)-1, 0},
        {"BEGIN:VCARD\r\nVERSION:3.0\r\nN:A;;;;\r\nEND:VCARD\r\n", (size_t)-1, 0},
        {"BEGIN:VCARD\r\nVERSION:3.0\r\nFN:A\r\nEND:VCARD\r\n", (size_t)-1, 0},
        {"BEGIN:VCARD\r\nVERSION:3.0\r\nFN:A\\\r\nN:A;;;;\r\nEND:VCARD\r\n", (size_t)-1, 0},
        {"BEGIN:VCARD\r\nVERSION:3.0\r\nNOCOLONLINE\r\nFN:A\r\nN:A;;;;\r\nEND:VCARD\r\n", (size_t)-1, 0},
        {"\r\n\r\n", (size_t)-1, 0},
        {"garbage outside\r\n", (size_t)-1, 0},
        {"BEGIN:VCARD\r\nVERSION:3.0\r\nFN:Good\r\nN:Good;;;;\r\nEND:VCARD\r\n"
         "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:Bad\r\nEND:VCARD\r\n", (size_t)-1, 1},
        {"BEGIN:VCARD\r\nVERSION:3.0\r\nFN:Good\r\nN:Good;;;;\r\nEND:VCARD\r\n"
         "junk after card\r\n", (size_t)-1, 1},
        {"BEGIN:VCARD\r\nVERSION:3.0\r\nFN:Bad\xFF\r\nN:Bad;;;;\r\nEND:VCARD\r\n", (size_t)-1, 0},
        {"BEGIN:VCARD\r\nVERSION:3.0\r\nFN:Bad\x01\r\nN:Bad;;;;\r\nEND:VCARD\r\n", (size_t)-1, 0},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        size_t l = cases[i].len == (size_t)-1 ? strlen(cases[i].text) : cases[i].len;
        VcBook b;
        bool ok = vc_parse((const uint8_t*)cases[i].text, l, &b);
        char label[96];
        snprintf(label, sizeof(label), "corrupt case %zu read-only/skipped", i);
        check(!ok && b.read_only, label);
        snprintf(label, sizeof(label), "corrupt case %zu retained cards %d", i, cases[i].keep_cards);
        check(b.card_count == cases[i].keep_cards, label);
        check(b.warning[0] != '\0', "corrupt warning set");
    }
    /* Embedded NUL is invalid text. */
    const char nul[] = "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:A\0B\r\nN:A;;;;\r\nEND:VCARD\r\n";
    check(!vc_parse((const uint8_t*)nul, sizeof(nul) - 1, &g_book) && g_book.read_only,
          "NUL byte rejected read-only");
}

static void test_bounds(void) {
    /* FN > 80 */
    {
        char buf[512];
        char fn[90];
        memset(fn, 'a', 81);
        fn[81] = '\0';
        snprintf(buf, sizeof(buf),
                 "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:%s\r\nN:A;;;;\r\nEND:VCARD\r\n", fn);
        check(!vc_parse((const uint8_t*)buf, strlen(buf), &g_book) && g_book.read_only &&
                  g_book.card_count == 0, "FN over bound refused");
    }
    /* TEL > 48 */
    {
        char buf[512];
        char tel[60];
        memset(tel, '1', 49);
        tel[49] = '\0';
        snprintf(buf, sizeof(buf),
                 "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:A\r\nN:A;;;;\r\nTEL:%s\r\nEND:VCARD\r\n", tel);
        check(!vc_parse((const uint8_t*)buf, strlen(buf), &g_book) && g_book.read_only &&
                  g_book.card_count == 0, "TEL over bound refused");
    }
    /* params > 48 */
    {
        char buf[512];
        char par[60];
        memset(par, 'X', 49);
        par[49] = '\0';
        snprintf(buf, sizeof(buf),
                 "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:A\r\nN:A;;;;\r\nTEL;%s:+15550101\r\nEND:VCARD\r\n", par);
        check(!vc_parse((const uint8_t*)buf, strlen(buf), &g_book) && g_book.read_only,
              "TEL params over bound refused");
    }
    /* >6 phones */
    {
        char buf[1024];
        size_t off = 0;
        off += (size_t)snprintf(buf + off, sizeof(buf) - off,
                                "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:A\r\nN:A;;;;\r\n");
        for (int i = 0; i < 7; ++i) {
            off += (size_t)snprintf(buf + off, sizeof(buf) - off, "TEL;TYPE=CELL:+1555010%d\r\n", i);
        }
        off += (size_t)snprintf(buf + off, sizeof(buf) - off, "END:VCARD\r\n");
        check(!vc_parse((const uint8_t*)buf, off, &g_book) && g_book.read_only &&
                  g_book.card_count == 0, "phone over-capacity card skipped read-only");
    }
    /* N raw > 128 */
    {
        char buf[512];
        char nval[140];
        memset(nval, 'N', 129);
        nval[129] = '\0';
        snprintf(buf, sizeof(buf),
                 "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:A\r\nN:%s\r\nEND:VCARD\r\n", nval);
        check(!vc_parse((const uint8_t*)buf, strlen(buf), &g_book) && g_book.read_only,
              "N raw over bound refused");
    }
    /* Unknown raw property >192 */
    {
        char buf[512];
        char val[200];
        memset(val, 'v', 190);
        val[190] = '\0';
        snprintf(buf, sizeof(buf),
                 "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:A\r\nN:A;;;;\r\nX-BIG:%s\r\nEND:VCARD\r\n", val);
        check(!vc_parse((const uint8_t*)buf, strlen(buf), &g_book) && g_book.read_only &&
                  g_book.card_count == 0, "raw property over bound refused");
    }
    /* >96 raw properties in one card */
    {
        char buf[8192];
        size_t off = 0;
        off += (size_t)snprintf(buf + off, sizeof(buf) - off,
                                "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:A\r\nN:A;;;;\r\n");
        for (int i = 0; i < 97; ++i) {
            off += (size_t)snprintf(buf + off, sizeof(buf) - off, "X-P%d:v\r\n", i);
        }
        off += (size_t)snprintf(buf + off, sizeof(buf) - off, "END:VCARD\r\n");
        check(!vc_parse((const uint8_t*)buf, off, &g_book) && g_book.read_only &&
                  g_book.card_count == 0, "raw property over-capacity refused");
    }
    /* Logical line >512 via folding */
    {
        char buf[2048];
        size_t off = 0;
        off += (size_t)snprintf(buf + off, sizeof(buf) - off,
                                "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:A\r\nN:A;;;;\r\nNOTE:");
        for (int i = 0; i < 60; ++i) {
            off += (size_t)snprintf(buf + off, sizeof(buf) - off, "\r\n xxxxxxxxxx");
        }
        off += (size_t)snprintf(buf + off, sizeof(buf) - off, "\r\nEND:VCARD\r\n");
        check(!vc_parse((const uint8_t*)buf, off, &g_book) && g_book.read_only &&
                  g_book.card_count == 0, "unfolded long line refused read-only");
    }
    /* >64 cards: first 64 retained, file read-only */
    {
        static char big[VC_MAX_FILE];
        size_t off = 0;
        for (int i = 0; i < VC_MAX_CONTACTS + 1; ++i) {
            off += (size_t)snprintf(big + off, sizeof(big) - off,
                                    "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:C%d\r\nN:C%d;;;;\r\nEND:VCARD\r\n",
                                    i, i);
        }
        check(off < sizeof(big), "generated over-capacity fixture fits");
        check(!vc_parse((const uint8_t*)big, off, &g_book) && g_book.read_only, "too many contacts read-only");
        check(g_book.card_count == VC_MAX_CONTACTS, "first 64 cards retained");
        check(!g_book.parse_failed, "over-capacity is partial not total failure");
    }
    /* write overflow */
    {
        vc_book_clear(&g_book);
        VcCard c;
        memset(&c, 0, sizeof(c));
        strcpy(c.fn, "Overflow");
        strcpy(c.phones[0].params, "TYPE=CELL");
        strcpy(c.phones[0].value, "+15550101");
        c.phone_count = 1;
        size_t olen = 123;
        check(vc_write_book(&g_book, -1, -1, &c, true, g_out, 32, &olen) == VC_WRITE_FULL,
              "write overflow reported");
        check(olen == 0, "out_len zero on failed write");
        VcCard bad = c;
        bad.fn[0] = '\0';
        check(vc_write_book(&g_book, -1, -1, &bad, true, g_out, sizeof(g_out), &olen) ==
                  VC_WRITE_INVALID, "invalid replacement rejected");
    }
}

static void test_grouped_and_labels(void) {
    const char* grouped =
        "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:Grouped\r\nN:Grouped;;;;\r\n"
        "item1.TEL:+15550123\r\nEND:VCARD\r\n";
    check(vc_parse((const uint8_t*)grouped, strlen(grouped), &g_book) && !g_book.read_only,
          "grouped TEL preserved without failing card");
    check(g_book.cards[0].phone_count == 0, "grouped TEL not interpreted as plain TEL");
    check(g_book.cards[0].raw_count == 1 &&
              strcmp(g_book.raw_props[g_book.cards[0].raw_start], "item1.TEL:+15550123") == 0,
          "grouped TEL raw survives");
    char label[16];
    vc_phone_label("TYPE=CELL,PREF", label, sizeof(label));
    check(strcmp(label, "Mobile") == 0, "CELL label");
    vc_phone_label("TYPE=HOME", label, sizeof(label));
    check(strcmp(label, "Home") == 0, "HOME label");
    vc_phone_label("TYPE=WORK", label, sizeof(label));
    check(strcmp(label, "Work") == 0, "WORK label");
    vc_phone_label("", label, sizeof(label));
    check(strcmp(label, "Phone") == 0, "default label");
}

int main(void) {
    test_escape_unescape();
    test_fold_and_parse();
    test_parse_unknown_and_rewrite();
    test_lf_and_empty();
    test_corrupt_readonly();
    test_bounds();
    test_grouped_and_labels();
    printf("test_vcard: %d checks, %d failures\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
