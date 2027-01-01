# Wikipedia (Mos app)

Search and read Wikipedia on the Metalio e-ink panel. Text-first: a home card
with a suggested article and links to other articles (swipe right or tap Next
for another suggestion), search results with plain-text snippets, an article
reader with tappable inline links, a small last-articles/searches cache, and
**offline Wikipedia packs** read straight from the SD card with no network at
all (`/wikipedia/*.moswiki`, see below).

## Screens and input

| screen | what it shows | actions |
|---|---|---|
| Home | Masthead, edition, search field, a suggested-article card (title, lead) and a rule-separated list of links to other articles | Tap card/link to read, swipe right or Next for the next suggestion (swipe left for previous), Search, Clear, Edition, History |
| Search results / Recently read | Small-cap masthead, language selector, query field, results or recents | Search, Clear, Edition, Home, History, Refresh; tap a row to open; Enter/✓ in the field searches |
| Article | title, description line, section headings, body with underlined links, progress | tap a link to open it; tap left/right 25% to turn, middle to open the menu; swipe right = previous article (or home), swipe left = next page; keys Left/Up/PageUp, Right/Down/PageDown, Enter menu, Esc/Home back; `n`/`p`/`m` if a keyboard is attached |
| Article menu | edition, page x/y, online/saved/pack state, pack name | Resume, Next, Previous, Refresh, Edition, Previous article, Home, Back to search |
| Error | one-line title plus the reason | Retry, Back to search |

On the 800x480 landscape screen the eight article-menu actions reflow into a
2x4 grid so Refresh, Edition, Previous article, Home and Back to search stay
on-panel; portrait uses the same grid.

The first row of the search screen is the edition (e.g. `Wikipedia · de`,
`Deutsch edition`), so the app name always says which Wikipedia is open.
Descriptions and snippets are text only; a REST summary thumbnail is reported
as `image on Wikipedia` but not drawn (see gaps).

States: offline with a saved copy, offline with a saved search, no results,
missing article, other HTTP errors, malformed/truncated replies, and a named
HTTP 429 state. A failed live request always falls back to the cache when one
exists, and says so. A 2xx reply that is not the expected JSON shape is named
`Unreadable reply from Wikipedia.` (or `Reply too large (truncated).`), never
reported as OK. Clear also drops the previous search query so an empty Search
asks for a topic instead of re-running the cleared query.

## Endpoints (no auth)

A descriptive User-Agent is sent on every request, as Wikimedia asks:

```
User-Agent: Mos/0.1 (https://github.com/mos-firmware/mos-apps)
Accept: application/json
Accept-Encoding: identity
```

| purpose | request |
|---|---|
| search | `GET https://<lang>.wikipedia.org/w/api.php?action=query&list=search&srsearch=<q>&format=json&utf8=1&srlimit=10` |
| article text + links | `GET https://<lang>.wikipedia.org/w/api.php?action=query&prop=extracts%7Clinks&explaintext=1&titles=<title>&format=json&redirects=1&pllimit=100&plnamespace=0` |
| header (optional) | `GET https://<lang>.wikipedia.org/api/rest_v1/page/summary/<title>` |
| home suggestion | `GET https://<lang>.wikipedia.org/w/api.php?action=query&generator=random&grnnamespace=0&grnfilterredir=nonredirects&grnlimit=1&prop=extracts%7Clinks&exintro=1&explaintext=1&exlimit=1&pllimit=20&plnamespace=0&format=json&utf8=1` |

The Action API supplies clean plain text and `== Section ==` headings; the REST
summary supplies `description` and whether a thumbnail exists. Opening an
article is exactly two requests (summary, then extract+links); a search is one;
a home suggestion is one request. Linked titles returned with the article are
matched against the plain text (whole words, ASCII case-insensitive, first
occurrence per target) and underlined; tapping one opens that article. If the
summary itself returns 429 or a transport error, the second request is skipped.
Nothing is prefetched or polled.

## Rate limiting

Anonymous Wikimedia reads are limited (~200 req/min per IP), and abuse gets
`429`. The app implements four layers:

1. **One user action = one request cluster.** No background traffic; page turns
   and redraws never touch the network.
2. **A request bucket.** At most 3 requests per wall-clock second (`wn_allow`):
   a search costs 1, a home suggestion costs 1, an article open costs 2. A tap
   beyond that is refused locally with "Too many requests. Wait N s." instead of
   being queued.
3. **A 429 backoff.** On `429` the app blocks requests for 30 s, doubling on
   each consecutive 429 to 240 s and capping at 300 s. The status line says
   `Wikipedia rate limit (HTTP 429). Retry in N s.` A successful reply resets
   the backoff. During the cooldown taps are refused without opening a socket.
4. **Cache-first reads.** A cooldown or an offline failure still opens saved
   articles and replays saved searches, so reading never depends on the limiter.

`429` recovery is honest about time: the cooldown needs a wall clock
(`time_epoch`). With no RTC the limit still applies per second only while a
clock exists; otherwise requests are not blocked and the 429 text is still shown.

## Cache

App storage, plain text, written to `cache/tmp.txt` and renamed (an interrupted
save cannot truncate a good copy):

```
cache/index.txt     v1 + "a|lang|file|seq|saved|title" and "s|lang|file|seq|saved|query"
cache/a1..a8.txt    v1 / lang: / title: / desc: / saved: / body: / <plain text>
cache/s1..s4.txt    v1 / lang: / query: / saved: / results: / <title \t snippet>
```

The index `file` field is the app-relative path (`cache/a1.txt`,
`cache/s1.txt`), not a bare filename. Up to **8 articles** and **4 searches**;
the oldest (lowest `seq`) is evicted
when full, and its file removed. Reading position is a byte offset per
`lang + title hash` in settings (`wikipedia.pos.<lang>_<hex>`), restored offline,
and survives a page-index rebuild. No storage means the cache quietly does
nothing; the app stays usable online. Inline link spans from a live online reply
are not stored in the cache file (the format stays v1); a saved copy opens
without inline links, while v2 pack articles always carry their links.

## Offline Wikipedia packs (SD card)

Place one or more `.moswiki` files in the app's own `packs/` folder (where
in-app downloads will live) or in a folder named `wikipedia` at the **card
root** (app path `sd/wikipedia/`, permission `sd-read`). `packs/` is scanned
first, then `sd/wikipedia/`; the app discovers up to 8 valid packs at startup,
and a pack whose header names the current edition language (`en`, `de`, `fr`,
`es`, `it`, `ja` or `zh`) owns that edition:

- Search is entirely offline: **title prefix matches plus a full-text index**,
  ranked with title-word and term-frequency signals. No HTTP request, no rate
  limiter, no timeout.
- Opening an article reads its plain text from the pack and paginates with the
  normal reader (headings stay `== Heading ==`). The screen labels it
  `Offline pack`; the article menu says `Offline pack copy | no network needed`.
- A title absent from the pack never touches the network. If an older online
  cached copy exists it opens as `Saved copy`; otherwise the error names the
  pack and offers Retry/Back to search.
- Switching Edition to a language without a pack returns to the normal online
  and cache path. Clear/pack failures are explicit (`Offline pack could not be
  read` / `Check the card`); a corrupt or truncated pack file is ignored during
  discovery and the other packs still load.
- Reading position still saves per edition/title in settings and resumes from
  the pack after relaunch. Pack articles are not written into the 8-article
  online cache.
- **Home card and inline links (v2 packs):** the home screen suggests a random
  readable article from the pack (`wo_suggest`, deterministic from a time seed
  plus the card index) with its lead and up to three link targets. Swipe right
  or tap Next for the next suggestion. Pack format v2 adds per-article link
  spans `(body_start, body_len, target_article_id)`; the builder links the first
  occurrence of other pack article titles in each body (up to 64 per article,
  whole words, case-insensitive, up to 5 words / 60 bytes). The reader
  underlines links and tapping one opens the target article with no HTTP; the
  menu's Previous article (and swipe right) walks back through the link trail,
  Home clears it. v1 packs still open, search and read; they simply have no
  inline links (home links fall back to the next suggestion titles).

Pack limits v1/v2: pack file size must stay below 2 GiB (the host `file_seek`
ABI takes a 32-bit offset); articles are plain UTF-8 text, capped at 120,000
bytes on build (the reader shows `Article truncated`), and descriptions are one
line up to 199 bytes. No images, tables/navboxes (the ZIM converter drops them),
infoboxes, or redirects. Full English Wikipedia (tens of GB) is not a target
for this tool; Simple English, a curated title list, or a topic subset is.

### Building a pack on a PC

`tools/make_offline_pack.py` runs on the PC (Python 3.11+ for ZIM mode only)
and writes the single `.moswiki` file. Copy it to the SD card's `wikipedia/`
folder (for example through the device's USB drive mode or a card reader).

```sh
# A folder of .txt / .md files (title = file name or first "# " heading)
python3 tools/make_offline_pack.py folder --lang en --name "My Wiki" \
    --out en.moswiki articles/

# Fetch selected titles and/or the top hits of search queries on the PC
# (the PC needs access to *.wikipedia.org; the device does not)
python3 tools/make_offline_pack.py api --lang en --name "Selected topics" \
    --titles titles.txt --queries topics.txt --out en.moswiki

# Convert a Kiwix .zim archive (needs `pip install libzim`)
python3 tools/make_offline_pack.py zim --lang en --name "Simple English" \
    --out en.moswiki wikipedia_en_simple_all_nopic.zim

# Add links to an existing v1 pack (v1 -> v2) without rebuilding it
python3 tools/make_offline_pack.py relink --jobs 12 --out en-v2.moswiki en.moswiki

# --pack-version 1 writes a text-only pack (no inline links); default is 2
```

Copy the result to the card as `/wikipedia/<anything>.moswiki`; the file name
does not matter, the header language does. The pack is uncompressed plain text
plus a compact posted-delta full-text index; a Quick English set is typically a
few MB, Simple English a few hundred MB. Pack format v1/v2 (little-endian header
plus sorted title records, bodies, lemma dictionary, hash index, postings and,
in v2, link index/records) is documented at the top of the tool script and kept
in sync with `wiki_offline.c`. Search tokens are ASCII-lowercased runs of
letters/digits or UTF-8 bytes (3–32 bytes), stopwords/all-digit terms omitted at
build time; queries use up to 4 found terms. Link matching uses the same word
definition and tries 1–5 word phrases up to 60 bytes; titles under 4 bytes and
single stopwords are skipped, and a single-word match must start uppercase or
non-ASCII (multi-word titles match either case).

## E-ink behaviour

- The reader is one canvas: `canvas_clear` once, text once, `canvas_commit`
  once per page turn. No widget churn while reading.
- `display_refresh(FULL)` on a new view, `FAST` on page turns, `CLEAN` every 8
  turns, and `PARTIAL` for list/menu rebuilds. No animation, no timers.
- Headings use a larger font and blank-line gaps; the body column is
  `width - 56`, the footer is a hairline, percent and hint. Nothing is drawn
  outside the body box (the paginator decides with `text_measure`/`text_wrap`).

## Build, test, package (Linux)

```sh
# check the app and run the full host suite (host tests need Linux)
MOS_SDK=$PWD/sdk python3 mos/toolbox/check_app.py apps/wikipedia --test

# the wrapper `check_app.py --test` invokes, then the original suite directly
sh apps/wikipedia/tests/run.sh        # -> ALL PASS (276 checks, 0 failures)
sh apps/wikipedia/test/run.sh

# device ELF + package
bash mos/sdk/build_app.sh -a apps/wikipedia -W
python3 mos/tools/mospkg/mospkg.py pack apps/wikipedia
python3 mos/tools/mospkg/mospkg.py install-check apps/wikipedia/wikipedia.mospkg
```

The host suite uses deterministic metrics, an in-memory filesystem and canned
Wikimedia JSON. It covers URL/header shapes, snippets/headings/pagination, page
turns and saved positions, cache-first/offline reads, missing offline article,
HTTP 429 and cooldown fallback, HTTP 500 fallback with a saved copy, malformed
search/article JSON, no-cache offline errors, 8-article/4-search eviction,
atomic save failure, relaunch persistence, edition switching and UI states.
`test/run.sh` also builds real `.moswiki` packs (one in `sd/wikipedia/`, one in
app-scoped `packs/`) with the Python tool and loads them through the mock host:
discovery ignores a corrupt pack, pack search and open
send zero HTTP requests with the network unavailable, title-prefix and
full-text results work, missing titles and corrupt packs are explicit, page
turns and reading-position resume survive relaunch, and a cached copy is still
used when the pack lacks a title.

Version 0.4.1 polishes the home screen (content-sized card, outlined Next
control, up to 10 rule-separated link rows scored toward multi-word titles,
comma-formatted pack hint, History/Home placement) and fixes e-ink ghosting:
keyboard hide/submit/blur and every screen rebuild now force a full-screen
clean repaint (`display_refresh(FULL)` + `invalidate(NULL)`), and article page
turns clean every 4 turns. It passed 276 host checks, `check_app --test`
0 warnings, strict ELF 50,656 B and install-check (35,820 B package, SHA-256
`a5ab2441eba2…`).

Version 0.4.0 added the home suggestion card, swipe right for the next
suggestion, inline article links and the Previous article/Home menu actions;
276 host checks, strict ELF 47,840 B, package 34,599 B. The Simple English pack
was upgraded to v2 with `relink` (787,349,791 B, 6,741,142 links, SHA-256
`381f643c3afd…`).

Version 0.3.1 added app-scoped `packs/*.moswiki` discovery before
`sd/wikipedia/` (groundwork for in-app downloads; `docs/WIKIPEDIA-PACKS.md`);
it passed 217 host checks, `check_app --test` 0 warnings, ELF 38,832 B,
package 28,043 B install-check.

Version 0.3.0 passed 216 host checks, check_app `--test` with 0 warnings,
strict ELF build (38,696 B ELF) and install-check (27,959 B package).

Previous result: 0.2.0 passed 167 host checks; 30,952 B ELF, 22,094 B package.
0.1.1 passed: **28,964 B ELF**, entry `mos_app_main`, 8 runtime imports
(`memcpy`, `memset`, `strlen`, `strcmp`, `strncmp`, `__divdi3`, `__udivdi3`,
`__umoddi3`), 0 unresolved; **21,110 B package** v0.1.1. Host test: 166 checks,
all pass; `check_app.py --test` reports 0 warnings.

Observed on the prepared Linux test tree (2026-12-17): its shared
`mos/sdk/abi_symbols.txt` had CRLF endings, so `build_app.sh -W` listed those same
eight documented runtime exports as unsupported and removed the ELF. The build
succeeds with no app/SDK edit by passing `--allow-symbol` for the eight exports;
normalizing the shared file fixes the exact command. This is a shared tree
issue, not an app source change.

The checked-in `icon.png` is generated by `tools/make_icon.py` (128×128, 1-bit).

## Preview (simulator, no network)

`preview/seed/wikipedia/cache/` is synthetic app-local data in the checked-in
cache format (the index `file` fields are `cache/a1.txt` and `cache/s1.txt`).
It contains one saved article and one saved two-hit search. Nothing here reads
a device card or the firmware `user/` area.

```sh
# once on Linux, from this tree (LVGL from the firmware tree)
nice -n 10 cmake -S sim -B /tmp/wiki1217-sim-build \
    -DMOS_LVGL_DIR=$PWD/mos/os/managed_components/lvgl__lvgl
nice -n 10 cmake --build /tmp/wiki1217-sim-build -j 8 --target mos_sim

# builds the host .so, stages fresh seed/data and runs all four flows
nice -n 10 env MOS_SIM=/tmp/wiki1217-sim-build/mos_sim \
    MOS_WIKI_PREVIEW_DIR=/tmp/wiki1217-preview \
    bash apps/wikipedia/preview/run.sh
```

The scripts cover portrait 684x1216 and landscape 800x524, with the same data
directory reused for a relaunch: home card (offline/no-network state), recents,
saved/offline article, cached search results, article reader, page turn,
article menu (2x4 grid), missing/offline article and an uncached search while
the simulator has no network. Observed frame sets:

- `frames-portrait/wiki-00-home` … `wiki-07-search-no-network`
- `frames-relaunch/wiki-relaunch-00-home`, `wiki-relaunch-00-recents`,
  `wiki-relaunch-01-resumed` (resumes at `2 / 2`)
- `frames-landscape/wiki-land-00-home` … `wiki-land-07-search-no-network`
- `frames-landscape-relaunch/wiki-land-relaunch-00-home`,
  `wiki-land-relaunch-01-resumed` (resumes at `2 / 4`; the 2x4 menu shows all
  eight actions)

Simulator limits: it has no network (`http_request` is unsupported), so it
cannot inject HTTP 429 or a live response; those paths are covered by the host
fake-HTTP suite. It repaints full frames only, has no on-screen keyboard, has
no drag gestures (swipe is covered by the host suite and device test), and has
one Latin font family (so `ja`/`zh` rendering remains a device test). A cached
article is a saved copy, not an offline encyclopedia. `preview/run.sh` also
builds an `en` v2 pack (with links) from `preview/seed-pack/articles` with the
PC tool into the staged data dir (`sd/wikipedia/` maps under the app data dir in
the simulator) and runs `pack.script` / `pack-relaunch.script`:

- `frames-pack/wiki-pack-00-home` shows the `Offline pack: Preview Offline Wiki
  / 2 articles` hint, the suggested card (`Lantern Library`) and an underlined
  link row (`Harbor Signals`); `01-suggested-article` is page 1/2 labelled
  `Offline pack` with `Harbor Signals` underlined in the body; `02-link-hop`
  opens `Harbor Signals` by tapping that link; `03-menu` shows `Offline pack
  copy | no network needed`, Previous article, Home and Back to search; `04-home`
  / `05-home-link` return to the card and open a home link row.
- `frames-pack-relaunch/wiki-pack-relaunch-01-results` / `02-article` reopen
  an article from the same pack after relaunch. Observed frames reviewed and
  all flows exited 0 (`mos_app_main -> 0`, ABI 2, 684x1172 / 800x480).

## Real endpoint evidence

Headers and endpoints remain exactly as listed above (`WIKI_UA`,
`Accept: application/json`, `Accept-Encoding: identity`). On Linux (2026-12-17)
DNS resolved `en.wikipedia.org` to both IPv4 `103.102.166.224` and IPv6
`2001:df2:e500:ed1a::1`; `https://example.com/` returned HTTP 200, but the
three search/summary/extract URLs above all returned curl HTTP 000 with 0 bytes
and timed out after 8–25 s, including with `curl -4`. The worker-side web fetch
also failed. Live response shape/User-Agent acceptance therefore remains
unverified; the host fixtures describe the documented Action API/REST shapes.
Retry on a network with Wikimedia egress before claiming real endpoint
acceptance.

## Device test plan

1. Install `wikipedia.mospkg`, open it. The home screen shows the masthead,
   edition, search field, a Suggested article card and Links to other articles.
   Swipe right (or tap Next) for the next suggestion; tap a link or the card to
   open it. History still opens the Recently read list (or the empty-state
   text).
2. Type a topic on the on-screen keyboard; Search shows 10 rows with plain-text
   snippets. Open a row: header title + description, body text, page `1 / N`.
   Tap the left and right quarters, then keys PageUp/PageDown; the page changes
   with one refresh. Tap the middle: menu; Resume returns to the same page.
   In an article, underlined links open the target article; Previous article
   (menu) or swipe right walks back through the trail, Home returns to the card.
3. Leave to the search screen and reopen the article from Recent: it resumes at
   the saved page. Turn Wi-Fi off, force-quit, reopen: the same copy opens with
   `Saved copy from <date>`.
4. Airplane mode with a fresh query: the status says `No network (offline).`
   and Recent still lists saved articles. An old query replays its saved
   results (`Saved results from <date>`).
5. Switch Edition until `de`; the header and host change; a search goes to
   `de.wikipedia.org`. Confirm `wikipedia.lang` survives a restart.
6. Hammer Search ~10 times in a row: within a second the local message is
   `Too many requests. Wait 1 s.` and no request is sent. If Wikimedia does
   return 429, the message names the rate limit and a 30 s retry; after 30 s the
   same query works and the backoff clears.
7. Open a title that does not exist: `No article found with that title.`,
   Retry and Back. Pull the network mid-open: the saved copy opens instead.
8. In landscape (800x480) open the article menu: all eight actions, including
   Refresh, Edition, Previous article, Home and Back to search, are visible in
   the 2x4 grid. Clear a search and tap Search with an empty field: it asks for
   a topic, it does not replay the cleared query. A malformed 200 reply is named
   `Unreadable reply from Wikipedia.`, not `OK`.
9. **Offline pack:** copy a v2 `.moswiki` built with the tool to the card at
   `/wikipedia/<name>.moswiki`, open the app (header `English / en`) and confirm
   the hint `Offline pack: <name> / N articles`, the suggested article card and
   a Links to other articles row. With Wi-Fi off, swipe right / tap Next for
   another suggestion, tap the card: header says `Offline pack`, body text
   paginates and titles inside the body are underlined. Tap an underlined link:
   the target opens with no network; menu Previous article returns, Home goes
   back to the card; tapping a home link opens that article. Force-quit and
   reopen the same article: position resumes. Search a missing word:
   `No results`; open a missing title: explicit error. Remove the pack or
   switch to an edition without one: normal online/cache behavior returns.
   Check a corrupt pack file is ignored without breaking the deck and a v1
   pack still searches/reads (without inline links).

Check COM5 at 115200 for the app's exit code and any runtime log lines.

## Known ABI gaps (reported, not worked around)

1. **`headers` format** for `http_request(_ex)` is undocumented; this app sends
   newline-separated `Name: value` lines (the OpenCode app does the same).
2. **No response headers.** `Retry-After` cannot be read, so the 429 delay is
   app-chosen (30→300 s) rather than the server's. No `ETag`/conditional GET,
   so refresh always transfers the full body.
3. **No image decode.** `image()` takes raw I1/L8/RGB565 bitmaps; the REST
   thumbnail is JPEG/PNG bytes, so only its presence is shown. A host-side
   image decode or an `image_url()` fetch+decode would close this.
4. **No cancellation or streaming UI.** `http_request_ex` blocks the UI thread
   up to the 15 s timeout; the app cannot repaint a spinner or abort on Back.
   Requests stay small and one-shot to keep the freeze short.
5. **No response compression control guarantee.** The app asks for
   `Accept-Encoding: identity`; if a host still gzips, the JSON scanner fails
   cleanly with `Unreadable reply from Wikipedia.`
6. **No network-state API.** Offline is discovered by a failed request, which
   costs the timeout once; the cache fallback is fast but the tap can look slow.
7. **No clock guarantee.** The 429 cooldown needs `time_epoch`; without an RTC
   the limiter degrades to per-second only (documented above).
8. **CJK text needs the device font pack.** `ja`/`zh` articles render only if
   the host font covers them; the desktop simulator is Latin-1 only, so those
   editions are a device test, not a sim test.
9. **No compression or >2 GiB file offsets in the app ABI.** Packs are
   uncompressed plain text and the host `file_seek` takes a 32-bit offset, so
   packs must stay under 2 GiB and storage cost is higher than a ZIM file. The
   PC tool trades that for a reader with no decompressor/allocator dependency.
10. **No allocation API for apps.** `wiki_offline.c` streams every index,
   record and posting list through small static buffers; this bounds search and
   open memory but means there is no in-memory whole-index cache (each binary
   search does a handful of small card reads).

## Files

```
app.c            screens, state, settings, cache calls, reader drawing, home card
wiki_types.h     limits and shared structs
wiki_text.c/.h   string/URL/HTML-entity/date helpers (no libc beyond the ABI)
wiki_json.c/.h   allocation-free JSON scanner (pattern from apps/opencode)
wiki_links.c/.h  in-article link spans and linked-title matching in plain text
wiki_net.c/.h    endpoints, request wrapper, reply parsing, rate limiter
wiki_cache.c/.h  article/search cache and index, temp+rename writes
wiki_offline.c/.h SD offline pack discovery, title/full-text search, links, suggest
wiki_page.c/.h   paragraph pagination with text_wrap/text_measure, headings
tools/make_offline_pack.py  PC builder: folder / Wikipedia API / Kiwix ZIM -> .moswiki (v1/v2)
tools/make_pack_catalog.py  scans finished packs into catalog.json (size/SHA-256/url)
test/host_drive.c scripted taps/keys/touches + mock Wikimedia replies + packs
test/run.sh      host build and run (276 checks, builds v1 and v2 packs)
tests/run.sh     wrapper invoked by check_app.py --test
preview/         synthetic cache seed, pack source/scripts, portrait/landscape
                 + relaunch + offline pack flows
preview/run.sh   builds the host .so and runs all six seeded flows
tools/make_icon.py  1-bit icon generator
```
