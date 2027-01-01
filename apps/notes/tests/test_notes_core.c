/* Notes — pure format/path/link/quote model tests (no host calls). */
#include "../notes_core.h"

#include <stdio.h>
#include <string.h>

static int g_checks;
static int g_failed;

static void Check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        printf("  [FAIL] %s\n", what);
    }
}

static bool Eq(const char* a, const char* b) {
    return a != NULL && b != NULL && strcmp(a, b) == 0;
}

static void TestDates(void) {
    Check(notes_date_valid("2026-12-17"), "valid date");
    Check(notes_date_valid("2024-02-29"), "leap day valid");
    Check(!notes_date_valid("2026-02-29"), "non-leap Feb 29 invalid");
    Check(!notes_date_valid("2026-02-30"), "Feb 30 invalid");
    Check(!notes_date_valid("2024-2-1"), "short date invalid");
    Check(!notes_date_valid("0000-01-01"), "year zero invalid");
    Check(!notes_date_valid("2026-13-01"), "month 13 invalid");
    Check(!notes_date_valid("2026-00-10"), "month 0 invalid");
    Check(!notes_date_valid("2026-04-31"), "April 31 invalid");
    Check(!notes_date_valid(NULL), "NULL date invalid");
    char out[32];
    Check(notes_daily_path("2026-12-17", out, sizeof(out)), "daily path builds");
    Check(Eq(out, "user/notes/2026-12-17.md"), "daily path exact");
    Check(!notes_daily_path("2026-2-1", out, sizeof(out)), "daily path invalid date");
    Check(!notes_daily_path("2026-12-17", out, 8), "daily path tiny buffer fails");
}

static void TestQuickNames(void) {
    notes_datetime_t t;
    memset(&t, 0, sizeof(t));
    t.valid = true;
    t.year = 2026;
    t.month = 12;
    t.day = 17;
    t.hour = 9;
    t.minute = 5;
    t.second = 3;
    char out[64];
    Check(notes_quick_name(&t, 1, out, sizeof(out)), "quick name builds");
    Check(Eq(out, "note-20261217-090503.md"), "quick name exact");
    Check(notes_quick_name(&t, 2, out, sizeof(out)), "collision name builds");
    Check(Eq(out, "note-20261217-090503-2.md"), "collision suffix exact");
    Check(!notes_quick_name(&t, 100, out, sizeof(out)), "seq 100 rejected");
    t.day = 31;
    t.month = 2;
    Check(!notes_quick_name(&t, 1, out, sizeof(out)), "invalid date rejected");
    t.valid = false;
    Check(!notes_quick_name(&t, 1, out, sizeof(out)), "invalid clock rejected");
}

static void TestSorting(void) {
    notes_entry_t e[5];
    memset(e, 0, sizeof(e));
    strcpy(e[0].name, "alpha.md");
    strcpy(e[1].name, "note-20261215-090000.md");
    strcpy(e[2].name, "2026-12-16.md");
    strcpy(e[3].name, "note-20261216-090000.md");
    strcpy(e[4].name, "note-20261216-090000-2.md");
    notes_sort_entries(e, 5);
    Check(Eq(e[0].name, "note-20261216-090000.md"),
          "same-day quick note newer than the day note");
    Check(Eq(e[1].name, "note-20261216-090000-2.md"), "base name before collision suffix");
    Check(Eq(e[2].name, "2026-12-16.md"), "daily note at its midnight");
    Check(Eq(e[3].name, "note-20261215-090000.md"), "older quick note");
    Check(Eq(e[4].name, "alpha.md"), "unknown name last");
    Check(notes_recent_key("2026-12-16.md") > notes_recent_key("2026-12-15.md"),
          "daily keys ordered");
    Check(notes_recent_key("note-20261216-101112.md") >
              notes_recent_key("note-20261216-101111.md"),
          "quick keys ordered");
}

static void TestText(void) {
    char text[64];
    strcpy(text, "\xEF\xBB\xBF# Title\r\nLine two\rLine three");
    size_t len = strlen(text);
    Check(notes_normalize_text(text, &len), "normalize BOM/CRLF");
    Check(strcmp(text, "# Title\nLine two\nLine three") == 0, "BOM and CRLF removed");
    char* title = NULL;
    char* body = NULL;
    notes_split_fields(text, &title, &body);
    Check(Eq(title, "# Title"), "title is first line");
    Check(Eq(body, "Line two\nLine three"), "body is rest");
    char display[32];
    notes_display_title(title, "fallback", display, sizeof(display));
    Check(Eq(display, "Title"), "display strips # space");
    notes_display_title("", "fallback", display, sizeof(display));
    Check(Eq(display, "fallback"), "empty title falls back");
    notes_display_title("  ", "fallback", display, sizeof(display));
    Check(Eq(display, "fallback"), "blank title falls back");
    strcpy(text, "Title\nBody \xE2\x80\x94 tail");
    len = strlen(text);
    Check(notes_normalize_text(text, &len), "normalize plain");
    notes_split_fields(text, &title, &body);
    Check(Eq(title, "Title"), "plain title");
    Check(Eq(body, "Body \xE2\x80\x94 tail"), "plain body");
    char out[64];
    size_t n = notes_serialize_fields("Hello", "Body\nLine", out, sizeof(out));
    Check(n == strlen("Hello\nBody\nLine") && Eq(out, "Hello\nBody\nLine"),
          "serialize title/body");
    n = notes_serialize_fields("Only title", "", out, sizeof(out));
    Check(Eq(out, "Only title\n") && n == 11, "serialize title only");
    Check(notes_serialize_fields("", "Body", out, sizeof(out)) > 0 &&
              Eq(out, "\nBody"),
          "serialize empty title");
    Check(notes_text_contains("Hello World", "world"), "case-insensitive search");
    Check(notes_text_contains("Hello World", ""), "empty query matches");
    Check(!notes_text_contains("Hello", "world"), "no false match");
    Check(!notes_has_content(" \n\t"), "whitespace-only is not content");
    Check(notes_has_content("x"), "content detected");
    Check(notes_has_frontmatter("---\ntags: x\n---\nTitle\n"), "yaml frontmatter detected");
    Check(notes_has_frontmatter("+++\ntitle = \"x\"\n+++\n"), "toml frontmatter detected");
    Check(notes_has_frontmatter("---  \nbody\n"), "frontmatter delimiter with trailing spaces");
    Check(!notes_has_frontmatter("Title\n---\nBody\n"),
          "later horizontal rule is not frontmatter");
    Check(!notes_has_frontmatter("---Title\n"), "non-delimiter first line");
    Check(!notes_has_frontmatter("# Title\n"), "plain markdown title");
    Check(!notes_has_frontmatter(""), "empty text has no frontmatter");
    char nul[8];
    memcpy(nul, "a\0b", 3);
    len = 3;
    Check(!notes_normalize_text(nul, &len), "embedded NUL rejected");
    char bom[4];
    memcpy(bom, "\xEF\xBB\xBF", 3);
    bom[3] = '\0';
    len = 3;
    Check(notes_normalize_text(bom, &len) && len == 0 && bom[0] == '\0',
          "BOM-only text normalizes empty");
}

static void TestDirJson(void) {
    notes_entry_t e[8];
    const char* json =
        "[{\"name\":\"a.md\",\"type\":\"file\",\"size\":12},"
        "{\"name\":\"docs\",\"dir\":true,\"size\":0},"
        "{\"name\":\"q\\\"uote.md\",\"type\":\"file\",\"size\":3},"
        "{\"name\":\"caf\\u00e9.md\",\"type\":\"file\",\"size\":3}]";
    notes_list_parse_t p = notes_parse_dir_list(json, e, 8);
    Check(!p.malformed && p.count == 4 && !p.skipped, "parse new/legacy dir JSON");
    Check(Eq(e[0].name, "a.md") && !e[0].is_dir, "file entry");
    Check(Eq(e[1].name, "docs") && e[1].is_dir, "legacy dir entry");
    Check(Eq(e[2].name, "q\"uote.md"), "escaped quote in name");
    Check(Eq(e[3].name, "caf\xC3\xA9.md"), "unicode escape decoded");
    p = notes_parse_dir_list("[]", e, 8);
    Check(!p.malformed && p.count == 0, "empty list");
    p = notes_parse_dir_list("[{\"name\":\"x\"", e, 8);
    Check(p.malformed, "truncated JSON malformed");
    p = notes_parse_dir_list("{\"name\":\"x\"}", e, 8);
    Check(p.malformed, "non-array malformed");
    p = notes_parse_dir_list("[\"not an object\"]", e, 8);
    Check(p.malformed, "scalar entry malformed");
    p = notes_parse_dir_list(
        "[{\"name\":\"one.md\"},{\"name\":\"two.md\"},{\"name\":\"three.md\"}]", e, 2);
    Check(!p.malformed && p.count == 2 && p.skipped, "capacity marks skipped");
    p = notes_parse_dir_list(
        "[{\"name\":\"notes\",\"type\":\"dir\",\"size\":0},{\"name\":\"x.md\",\"type\":\"file\"}]",
        e, 8);
    Check(!p.malformed && p.count == 2 && e[0].is_dir && !e[1].is_dir, "type dir/file");
}

static void TestNamesAndPaths(void) {
    Check(notes_name_hidden(".x.md"), "hidden name");
    Check(!notes_name_hidden("x.md"), "visible name");
    Check(notes_name_is_note("x.md") && notes_name_is_note("X.MD"), "md notes");
    Check(!notes_name_is_note("x.txt") && !notes_name_is_note(".x.md"), "non-notes");
    Check(notes_name_is_editable("x.txt") && notes_name_is_editable("x.md"),
          "editable extensions");
    Check(!notes_name_is_editable("x.elf"), "elf not editable");
    Check(notes_public_path_valid("user/notes/a.md"), "valid public path");
    Check(!notes_public_path_valid("sd/x.md"), "sd rejected");
    Check(!notes_public_path_valid("users/a.md"), "users rejected");
    Check(!notes_public_path_valid("user/"), "bare user/ rejected");
    Check(!notes_public_path_valid("user//a.md"), "empty segment rejected");
    Check(!notes_public_path_valid("user/../a.md"), "dotdot rejected");
    Check(!notes_public_path_valid("/user/a.md"), "absolute rejected");
    Check(!notes_public_path_valid("user/a\\b.md"), "backslash rejected");
    Check(!notes_public_path_valid("user/a:b.md"), "colon rejected");
    Check(notes_openable_path("user/notes/a.md") && notes_openable_path("user/notes/a.txt"),
          "openable notes/txt");
    Check(!notes_openable_path("user/notes/a.elf"), "openable extension check");
    Check(!notes_openable_path("user/notes/.tmp.md"), "hidden segment rejected");
    Check(!notes_openable_path("user/notes/.hidden/a.md"), "hidden directory rejected");
    Check(notes_notebook_path("user/notes/a.md"), "notebook root note");
    Check(notes_notebook_path("user/notes/projects/deep/a.md"), "notebook nested note");
    Check(!notes_notebook_path("user/other/a.md"), "notebook outside notes rejected");
    Check(!notes_notebook_path("user/notes/a.txt"), "notebook txt rejected");
    Check(!notes_notebook_path("user/notes/.hidden/a.md"), "notebook hidden dir rejected");
    Check(!notes_notebook_path("user/notes/a.md/"), "notebook trailing slash rejected");
    Check(!notes_notebook_path("user/notes/../a.md"), "notebook traversal rejected");
    Check(!notes_notebook_path("user/notes/../../apps/a.md"), "notebook escape rejected");
    Check(!notes_notebook_path("/user/notes/a.md"), "notebook absolute rejected");
    Check(!notes_notebook_path("user/notes/.md"), "notebook bare extension rejected");
    Check(!notes_notebook_path("user/notes/a.MD"), "notebook uppercase extension rejected");
    char out[32];
    notes_dirname("user/notes/a.md", out, sizeof(out));
    Check(Eq(out, "user/notes"), "dirname");
    notes_basename("user/notes/a.md", out, sizeof(out));
    Check(Eq(out, "a.md"), "basename");
    Check(notes_join(out, sizeof(out), "user/notes", "a.md") &&
              Eq(out, "user/notes/a.md"),
          "join");
    char tiny[3];
    Check(!notes_join(tiny, sizeof(tiny), "x", "y"), "join tiny buffer fails");
}

static void TestQuotesAndLinks(void) {
    notes_quote_source_t qs;
    memset(&qs, 0, sizeof(qs));
    qs.quote = "Selected passage \xE2\x80\xA6";
    qs.title = "Dune";
    qs.book_id = "dune-01";
    qs.has_book_id = true;
    qs.has_chapter = true;
    qs.chapter_index = 3;
    qs.has_page = true;
    qs.page = 12;
    char out[512];
    size_t n = 0;
    Check(notes_build_blockquote(&qs, out, sizeof(out), &n), "blockquote builds");
    const char* expected =
        "> Selected passage \xE2\x80\xA6\n"
        ">\n"
        "> - *Dune* - ch. 3 - p. 12\n"
        "\n"
        "<!-- mos-quote book_id=dune-01 chapter=3 page=12 -->\n";
    Check(Eq(out, expected) && n == strlen(expected), "blockquote exact format");
    /* Multiline quote, no metadata. */
    memset(&qs, 0, sizeof(qs));
    qs.quote = "Line one\nLine two\n";
    qs.chapter_index = -1;
    qs.page = -1;
    Check(notes_build_blockquote(&qs, out, sizeof(out), NULL), "plain quote builds");
    Check(Eq(out, "> Line one\n> Line two\n"), "plain multiline quote");
    /* Attribution without title, unknown tokens omitted. */
    memset(&qs, 0, sizeof(qs));
    qs.quote = "Q";
    qs.has_chapter = true;
    qs.chapter_index = 0;
    qs.has_page = true;
    qs.page = 2;
    qs.has_book_id = true;
    qs.book_id = "Bad ID";
    Check(notes_build_blockquote(&qs, out, sizeof(out), NULL), "attribution builds");
    Check(Eq(out, "> Q\n>\n> - ch. 0 - p. 2\n\n"
                  "<!-- mos-quote chapter=0 page=2 -->\n"),
          "invalid book id omitted");
    /* Unknown chapter/page flags omit tokens. */
    memset(&qs, 0, sizeof(qs));
    qs.quote = "Q";
    qs.has_chapter = true;
    qs.chapter_index = -1;
    qs.has_page = true;
    qs.page = -1;
    Check(notes_build_blockquote(&qs, out, sizeof(out), NULL) &&
              Eq(out, "> Q\n"),
          "unknown chapter/page omitted");
    /* Nothing to insert. */
    memset(&qs, 0, sizeof(qs));
    qs.quote = "";
    Check(!notes_build_blockquote(&qs, out, sizeof(out), NULL), "nothing to insert");
    /* Too small a blockquote buffer fails closed. */
    memset(&qs, 0, sizeof(qs));
    qs.quote = "Q";
    qs.title = "Dune";
    Check(!notes_build_blockquote(&qs, out, 8, NULL), "tiny blockquote buffer fails");

    char body[128];
    strcpy(body, "Body\n");
    Check(notes_append_block(body, sizeof(body), "> Q\n", NULL) &&
              Eq(body, "Body\n\n> Q\n"),
          "append block after newline");
    strcpy(body, "Body");
    Check(notes_append_block(body, sizeof(body), "> Q\n", NULL) &&
              Eq(body, "Body\n\n> Q\n"),
          "append block without newline");
    strcpy(body, "Body\n\n");
    Check(notes_append_block(body, sizeof(body), "> Q\n", NULL) &&
              Eq(body, "Body\n\n> Q\n"),
          "append block after blank line");
    strcpy(body, "Body");
    Check(!notes_append_block(body, 6, "> Q\n", NULL) && Eq(body, "Body"),
          "append block capacity failure");

    /* Quote/annotation parsing. */
    const char* note =
        "Title\n\n> First line\n>\n> \xE2\x80\x94 *Book*\n\n"
        "<!-- mos-quote book_id=book-1 chapter=2 page=5 -->\n\n"
        "> Second\n<!-- not metadata -->\n";
    notes_quote_view_t views[4];
    bool trunc = false;
    int count = notes_parse_quotes(note, views, 4, &trunc);
    Check(count == 2 && !trunc, "two quote groups parsed");
    Check(strstr(views[0].text, "First line") != NULL &&
              strstr(views[0].text, "Book") != NULL,
          "quote text kept");
    Check(strlen(views[0].meta) > 0 && strstr(views[0].meta, "mos-quote") != NULL,
          "mos-quote metadata kept");
    Check(strlen(views[1].meta) == 0, "other comments ignored");
    Check(notes_parse_quotes(note, views, 1, &trunc) == 1 && trunc,
          "quote cap marks truncated");
    Check(notes_parse_quotes("plain text\n", views, 4, &trunc) == 0, "no quotes");

    /* Links. */
    char resolved[NOTES_PATH_MAX];
    Check(notes_resolve_link("user/notes/n.md", "../voicenotes/x.wav", resolved,
                             sizeof(resolved)) &&
              Eq(resolved, "user/voicenotes/x.wav"),
          "relative link resolves");
    Check(notes_resolve_link("user/notes/n.md", "./a.md", resolved, sizeof(resolved)) &&
              Eq(resolved, "user/notes/a.md"),
          "dot link resolves");
    Check(!notes_resolve_link("user/notes/n.md", "../../apps/x.md", resolved,
                              sizeof(resolved)),
          "escaping link invalid");
    Check(!notes_resolve_link("user/notes/n.md", "http://example.com/x", resolved,
                              sizeof(resolved)),
          "scheme link invalid");
    Check(!notes_resolve_link("user/notes/n.md", "/abs/x", resolved, sizeof(resolved)),
          "absolute link invalid");
    Check(!notes_resolve_link("user/notes/n.md", "a\\b", resolved, sizeof(resolved)),
          "backslash link invalid");
    Check(!notes_resolve_link("user/notes/n.md", "a:b", resolved, sizeof(resolved)),
          "colon link invalid");
    Check(notes_resolve_link("user/notes/n.md", "../my file.txt", resolved,
                             sizeof(resolved)) &&
              Eq(resolved, "user/my file.txt"),
          "space in link target");

    const char* links_text =
        "[voice](../voicenotes/a.wav) [space](<../my%20file.txt>) "
        "[bad](http://x/y) [escape](../../apps/x.md) [pic]![image](a.png)";
    notes_link_t links[8];
    trunc = false;
    int nl = notes_parse_links("user/notes/n.md", links_text, links, 8, &trunc);
    Check(nl == 4 && !trunc, "links parsed without images");
    Check(Eq(links[0].text, "voice") && links[0].valid &&
              Eq(links[0].target, "../voicenotes/a.wav") &&
              Eq(links[0].resolved, "user/voicenotes/a.wav"),
          "plain link parsed");
    Check(links[1].valid && Eq(links[1].target, "../my file.txt"), "angle link decoded");
    Check(!links[2].valid, "scheme link marked invalid");
    Check(!links[3].valid, "escaping link marked invalid");
    Check(!notes_book_id_valid("Bad"), "uppercase book id invalid");
    Check(notes_book_id_valid("dune-01"), "book id valid");
    Check(!notes_book_id_valid(""), "empty book id invalid");
}

int main(void) {
    TestDates();
    TestQuickNames();
    TestSorting();
    TestText();
    TestDirJson();
    TestNamesAndPaths();
    TestQuotesAndLinks();
    printf("test_notes_core: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
