# RSS Digest (Mos ABI 2)

A **finite daily digest**, not a feed. The app keeps a small cache of what your
feeds published, sets aside N items each day (newest first), and then stops:
after the queue is empty it shows **Done for today** and there is no "more"
button, no endless list and no recommendations.

## Identity: one daily edition (0.2.0)

RSS Digest is laid out like a short printed edition, not a scrolling feed. Every
state is visible at a glance on the existing 1-bit canvas, in the existing
serif/sans faces:

- **Masthead**: `TODAY'S DIGEST  -  N OF M READ` kicker, the day's long date in
  the big serif face, and a double rule. The queue, archive and empty states
  share this masthead frame.
- **Queue**: an inverted `QUEUE` stamp, numbered entries (`01`, `02`, …) in
  newest-first order, each with its source and age under a rule. The read count
  counts today's Done, Keep and Skip actions against the daily cap.
- **Reading**: an inverted `READING` stamp beside the source/age line (plus
  `feed summary` when the page text was not available or `kept` in the archive),
  the page number `n / total`, the title, a rule, the paginated body and the
  Back / Done / Keep / Skip action row. Done is the filled action.
- **Archive / kept**: an `ARCHIVE` kicker, `Kept items` title and inverted `KEPT`
  stamp, with an outlined `KEPT` mark on each ruled ledger row. A kept article
  opens with the `KEPT` stamp and a Back-only footer; its text stays offline.
- **Done for today**: a closed-edition state, not an empty feed. `TODAY'S
  DIGEST` sits above a full-width inverted `EDITION CLOSED` banner and the big
  `Done for today.` line, followed by the honest "nothing more" note, `Next
  fetch: …`, the offline reassurance and only Feeds / Archive / Settings.
- **Empty**: `NO FEEDS`, `EMPTY` or `ALL READ` stamps on the same masthead over
  the Add feeds / Get today's items action.
- **Fetching**: `TODAY'S DIGEST` / `Getting today's items` progress canvas with
  the count, feed name and a bar, drawn with PARTIAL refresh.

Layout is responsive for the device's portrait area and for the simulator's
800x480 landscape area: portrait shows nine queue rows or archive rows a page;
landscape shows two, with the same masthead, reader and footer actions. Under
600 px height the end and empty screens use a tighter block.

## Behaviour

- **Feeds**: add/edit/remove RSS 2.0 and Atom URLs, with last fetch time and a
  per-feed error line. Five suggestions are offered but never added by itself.
- **Digest**: 5 / 10 / 15 / 20 items a day (default 10), newest first, with the
  source and age. Paged as a list, not scrolled.
- **Reading**: full article text when the link can be fetched and stripped to
  text; the feed summary otherwise. Paginated with the host's `text_wrap`;
  per-item position is remembered.
- **Done** removes an item for good. **Keep** archives it (text saved even if it
  was only the summary). **Skip** moves to the next item and makes it eligible
  again the next day.
- **Offline**: cached items, summaries and article text stay readable. Fetching
  is either the explicit "Get today's items" action or one attempt on the first
  open of the day (setting; auto-fetch can be turned off).
- **End state**: "Done for today." with the next fetch time, Feeds / Archive /
  Settings only.

English UI. 1-bit canvas, one clear + one commit per view; page turns use FAST
(CLEAN every 8), new views FULL, fetch progress PARTIAL. No timers and no work
in the background beyond the one fetch. No new fonts or image assets were added
for 0.2.0: the identity uses the five existing canvas font sizes, canvas text
and rectangles.

## Files

| file | purpose |
|---|---|
| `app.c` | screens, masthead/state stamps, digest queue, reading flow, fetch orchestration, entry |
| `rss_types.h` | limits, `RSS_VERSION` and the state structs |
| `rss_xml.c/.h` | tolerant RSS 2.0 / Atom parser + RFC 822 / ISO 8601 dates |
| `rss_html.c/.h` | HTML to plain text, CDATA/entity decoding |
| `rss_net.c/.h` | one HTTP GET with a Mos User-Agent, status and timeout |
| `rss_store.c/.h` | feeds/items/queue/seen/kept/pos line files + article cache |
| `rss_util.c/.h` | strings, hashes, keys, calendar helpers |
| `test/host_drive.c` | scripted host test with canned feeds, pages and HTML |
| `test/run.sh` | builds and runs the host test |
| `tests/run.sh` | wrapper that runs the full `test/run.sh` suite |
| `preview/` | synthetic `rss` seed, portrait / relaunch / landscape scripts and README |

## Build and test

```sh
MOS_SDK=$PWD/sdk python3 mos/toolbox/check_app.py apps/rss --test
bash mos/sdk/build_app.sh -a apps/rss -W
python3 mos/tools/mospkg/mospkg.py pack apps/rss
python3 mos/tools/mospkg/mospkg.py install-check apps/rss/rss.mospkg
sh apps/rss/tests/run.sh      # wraps test/run.sh
sh apps/rss/test/run.sh       # original full host suite
```

On Linux: `mos/sdk/build_app.sh -a apps/rss -W && sh apps/rss/tests/run.sh`.

The same sources also render in `mos/sim/`: point `mos/sim/build/mos_sim --app` at a
host `.so` built from them to check layout on the 684x1216 1-bit panel and in
800x524 landscape. The simulator has no network, so the seeded
`preview/seed/rss` (`feeds.txt`, `items.txt`, `queue.txt`, `seen.txt`,
`kept.txt` and `articles/*.txt`) gives a digest without any request. Exact
commands, flow coverage and observed frames are in `preview/README.md`.

## Test coverage

`tests/run.sh` runs the full suite in `test/run.sh`: **143 checks** (the 125
original checks preserved, plus 18 identity/landscape checks) with canned RSS
2.0, Atom, HTML pages and an in-memory filesystem: dates and entities, CDATA,
escaped HTML, queue order and cap, full-text fetch and cache, pagination and
position, Done/Keep/Skip, the end state (no get-more hit), offline next day,
skipped-returns, settings, feed add/edit/remove/suggestions and persistence
across a reload. The additions assert the `QUEUE`, `READING`, `KEPT` and
`EDITION CLOSED` state marks, the read-count kicker and an 800x480 landscape
launch, reader, end state and footer hits.

## Data files (app-scoped storage)

`feeds.txt`, `items.txt`, `queue.txt`, `seen.txt`, `kept.txt`, `pos.txt` are
tab-separated line files, each written to `.tmp` and renamed. A damaged line
costs one record. Article text lives in `articles/<key>.txt`; the key is a
stable hash of the link (or feed+title when a feed has no link).

Limits: 12 feeds, 192 cached items, 20 queued, 100 kept, 400 seen records,
64 KB of article text. Items older than 30 days are pruned unless queued; seen
records older than 120 days are dropped.

## Decisions

- **The queue is built once per day.** Fetching again on the same day (from the
  Feeds screen) refreshes the cache for tomorrow but does not add to today's
  digest. After the queue is empty the app stays in the end state until the day
  changes, so the digest cannot be "topped up".
- **Skip is a deferral, not a verdict.** A skipped item is excluded from today
  only; it competes with newer items again tomorrow (so it may lose the cut).
- **Full text is cached permanently.** If a page cannot be fetched the summary
  is used; Keep writes whatever text was on screen so the archive stays
  readable offline.
- **Article cache cap**: the first 64 KB of stripped text (about a very long
  magazine feature); a page bigger than 128 KB of HTML is truncated.
- **Dates** are treated as UTC from the feed and the device clock as local
  time for "next fetch at 06:00". There is no timezone API in the ABI.
- **One transport failure is enough.** If the first feed request times out or
  the network is unsupported, the remaining feeds are marked "no network"
  without a request, and article pages are not fetched again until the app is
  relaunched or the user explicitly fetches. This keeps an offline open quick.
- **The daily count applies to the next build**, not to a digest already on
  screen; changing it mid-day cannot top up today's queue.

## ABI notes and gaps

- Uses `http_request_ex` when present (`MOS_HAS_FIELD`) with a 15 s timeout and
  status; falls back to `http_request` (status 0 = success).
- Sends `User-Agent: Mos/0.1 RSS (...)` (unchanged in 0.2.0) and `Accept` for
  feeds/pages; no cookies, no redirect handling beyond what the host does.
- `display_refresh` and `dir_create` are feature-checked.
- **No network-state API**: "fetch on Wi-Fi" is an attempt that fails cleanly
  offline; the app cannot ask whether Wi-Fi is up before trying.
- **Redirect behaviour is the host's**: a 301/302 surfaces as an HTTP error in
  the per-feed line. Feeds that redirect at the transport level work only if
  `http_request_ex` follows them.
- **No async HTTP or timers**: the fetch runs synchronously on the UI thread
  behind a progress canvas. A background fetch would need a host callback/timer
  to wake the app on completion.
- **No timezone**: the next-fetch clock assumes the device's epoch is local time.
- A list row click carries a `const int32_t*` index (ABI 2.1); the feed list
  relies on it.
- The canvas receives `MOS_EVENT_TOUCH` (phase `MOS_TOUCH_UP`) and
  `MOS_EVENT_KEY`; keyboard shortcuts in the reader are `b` back, `d` done,
  `k` keep, `s` skip, space/→ next, ← previous.
- **Font/style limits for the identity**: the canvas API exposes only the two
  host text families at the requested sizes; there is no weight, tracking,
  small-caps or per-state colour. The edition states therefore rely on
  inverted/outlined rectangles and rules rather than custom typefaces. A richer
  state-stamp face would need a shared font/style capability, not an app change.

## Device test plan

1. Install `rss.mospkg` from SD; launch from home. No feeds → the empty state
   offers "Add feeds" and "Suggested feeds".
2. Add one feed (or a suggestion), tap **Fetch all** on Feeds: the progress
   canvas shows 1 of N and returns to a digest with ≤ daily-count items, newest
   first, each with source and age. The masthead reads `TODAY'S DIGEST - 0 OF
   10 READ` and an inverted `QUEUE` stamp.
3. Check the Feeds screen shows "Last fetch …" and, for a bad URL, the error
   line instead of items.
4. Open an item: the `READING` stamp and `n / total` appear; full text when the
   page is reachable, otherwise the header says "feed summary". Turn pages with
   taps and keys; the partial refresh should not ghost, CLEAN every 8 turns.
5. Back, reopen: the same page returns (position). Kill and relaunch the app:
   position and queue persist.
6. Done / Keep / Skip each remove one item; Skip opens the next; Keep appears in
   Archive with the `KEPT` stamp and opens offline with a Back-only footer.
7. Empty the queue: the inverted `EDITION CLOSED` banner and "Done for today."
   with the next fetch time, no get-more button. Relaunching the same day keeps
   the end state.
8. Airplane mode, next day, relaunch: the automatic fetch fails quietly, the
   digest still builds from saved items, and article text reads from cache.
9. Settings: 5/10/15/20 changes the queue size for the next day; auto-fetch off
   makes no request on launch. With auto on, the fetch happens once on the first
   open of the day.
10. Watch logs on COM5 at 115200 for alloc/parse failures with 12 feeds and a
    very large feed (128 KB cap).
11. Run the three seeded simulator flows (`preview/README.md`) on the panel if
    the device image ships the same canvas sizes, and confirm the masthead,
    stamps, archive ledger and closed-edition banner are legible in portrait
    and landscape.

## Licenses

App code is first-party mOS code. No third-party assets, fonts or libraries
were added; the icon is the original `icon.png`.
