# RSS Digest preview (simulator, no device access)

`mos_sim` names `<data>/<app-id>` as the app's storage and resolves app-relative
paths under it. For `rss` the app directory is `<data>/rss`, so the synthetic
seed is laid out as `seed/rss/...` and copied to `<data>/rss`. Nothing here
reads or writes a real device card, the firmware `user/` area, or the network.

The seed without the article cache is just the app's documented line files
(`feeds.txt`, `items.txt`, `queue.txt`, `seen.txt`, `kept.txt`) plus
`articles/<key>.txt`. All fixtures are synthetic (`*.example` hosts, invented
titles and text). The queue's `D` line is simulator day `20428`; the simulator
clock starts at epoch `1765000000` (Saturday 6 December 2025, 05:46 UTC), which
is the same day. Launch therefore rebuilds nothing and makes no HTTP request
(the simulator's network is unsupported anyway). Daily default is 10, so the
masthead reads `TODAY'S DIGEST - 5 OF 10 READ` from the seeded seen records.

## Build the simulator and the app `.so`

From this checkout on Linux (LVGL from the firmware tree), using this tree's
own build directory:

```sh
nice -n 10 cmake -S sim -B mos/sim/build-rss1217 \
    -DMOS_LVGL_DIR=$HOME/mos/os/managed_components/lvgl__lvgl
nice -n 10 cmake --build mos/sim/build-rss1217 -j 8 --target mos_sim
cc -shared -fPIC -O1 -g -Wall -Wextra -I mos/sdk/include \
    apps/rss/app.c apps/rss/rss_*.c -o /tmp/rss1217_app.so
```

## Portrait 684x1216

The simulator subtracts the 44 px status bar, so the app sees 684x1172. Use a
fresh data directory for the flow and its frames. Keep that same data directory
for the relaunch (it is the persistence check) and use a fresh frame directory
for the relaunch:

```sh
data=$(mktemp -d /tmp/rss-sim-data.XXXXXX)
frames=$(mktemp -d /tmp/rss-sim-frames.XXXXXX)
relaunch=$(mktemp -d /tmp/rss-sim-relaunch.XXXXXX)
cp -r apps/rss/preview/seed/rss "$data/rss"
nice -n 10 mos/sim/build-rss1217/mos_sim --app /tmp/rss1217_app.so --app-id rss \
    --data "$data" --script apps/rss/preview/flow.script \
    --out "$frames" --prefix rss
nice -n 10 mos/sim/build-rss1217/mos_sim --app /tmp/rss1217_app.so --app-id rss \
    --data "$data" --script apps/rss/preview/relaunch.script \
    --out "$relaunch" --prefix rss-relaunch
```

## Landscape 800x524

Fresh data and frame directories; the app sees 800x480:

```sh
landdata=$(mktemp -d /tmp/rss-sim-landdata.XXXXXX)
landframes=$(mktemp -d /tmp/rss-sim-landframes.XXXXXX)
cp -r apps/rss/preview/seed/rss "$landdata/rss"
nice -n 10 mos/sim/build-rss1217/mos_sim --app /tmp/rss1217_app.so --app-id rss \
    --data "$landdata" --script apps/rss/preview/flow-landscape.script \
    --out "$landframes" --prefix rss-land --size 800x524
```

## Seed data

Everything in `preview/seed/rss` is synthetic:

- `feeds.txt` — three feeds (`The Quiet Web`, `Field Notes`, `The Morning
  Paper`) with a last fetch on simulator day 20428.
- `items.txt` — ten cached items; `queue.txt` sets aside five for day 20428
  (newest first). The daily default is 10.
- `seen.txt` — today's five finished records: two Done, two Kept and one
  Skipped; the masthead counts them as `5 OF 10 READ`.
- `kept.txt` — two archived items with cached text, so Archive is non-empty
  before the flow.
- `articles/` — cached stripped text for the lead queue item (a multi-paragraph
  feature that paginates in both orientations), a second queue item, and both
  seeded kept items. Other queue items have no cached page, so opening one
  honestly falls back to the feed summary with `feed summary` beside the
  `READING` stamp (the simulator cannot fetch).

The article files are plain text paragraphs (no title line, no markup), the
same bytes `rs_article_write` stores in `articles/<key>.txt`.

## What the scripts cover

Portrait (`flow.script`):

- The digest masthead (`TODAY'S DIGEST - 5 OF 10 READ`, `Saturday 6 December`,
  double rule), the inverted `QUEUE` stamp and numbered entries with
  source/age.
- Opening the lead article: `READING` stamp, pagination `1 / 2`, body, Back /
  Done / Keep / Skip; one page turn to `2 / 2`.
- Back to the queue; opening the second item, which shows the honest
  `feed summary` fallback; Keep moves it to Archive (the script waits 4 s so
  the toast does not cover the next frames).
- The archive ledger (`KEPT` stamp, `KEPT` row marks), opening the newly kept
  item in the archive reader (`KEPT` stamp, Back only, "Saved to the archive"),
  then back to the queue (`6 OF 10 READ`, four entries).
- Draining the remaining four items with Done and the resulting end state:
  `EDITION CLOSED` banner, `Done for today.`, `Next fetch: …`, Feeds / Archive /
  Settings only.

Relaunch (`relaunch.script`, same data directory as the flow): the fresh
process keeps the closed edition and the archive (including the item kept by
the flow), and opens a kept item from cached text offline.

Landscape (`flow-landscape.script`): the two-row queue and its `1 / 3` pager,
the reader and a page turn, Done returning to the queue with the first item
gone, the archive ledger, a kept article, Back to the queue and then four Done
actions to the landscape `EDITION CLOSED` / `Done for today.` end state.

## Simulator limits

- `mos_sim` draws every refresh as a full frame; partial/fast/clean waveforms
  and ghosting only exist on the panel.
- The simulator has one font family (Montserrat) and no CJK glyphs; the preview
  uses English chrome and ASCII titles. Device serif/sans faces differ.
- The simulator clock is fixed around 05:46 UTC on the seeded day, so the end
  screen's next-fetch line reads `today at 06:00` even though the digest stays
  closed until the day changes; that clock behaviour is the app's existing
  next-fetch rule, not a preview change.
- A toast lives for 4 s of simulator wall time; the flow's `wait 4200` after
  Keep keeps later frames clean.
- Run these seeded flows in separate fresh data and frame directories; empty or
  unseeded preview frames are insufficient evidence.

## Observed results

On Linux (test tree `a clean checkout`, simulator built in
`mos/sim/build-rss1217`, app `.so` at `/tmp/rss1217_app.so`), all three seeded flows
exited 0: portrait `flow.script`, `relaunch.script` and landscape
`flow-landscape.script` (`mos_app_main -> 0`, ABI 2, 684x1172 and 800x480 app
areas). Frame sets produced:

- portrait `rss-00-queue`, `rss-01-reading`, `rss-02-reading-page2`,
  `rss-03-queue-back`, `rss-04-reading-summary`, `rss-05-queue-after-keep`,
  `rss-06-archive`, `rss-07-kept-reader`, `rss-08-queue-before-drain`,
  `rss-09-done-for-today` (plus `rss-last.png`);
- relaunch `rss-relaunch-00-done-for-today`, `rss-relaunch-01-archive`,
  `rss-relaunch-02-kept-reader`;
- landscape `rss-land-00-queue`, `rss-land-01-queue-page2`, `rss-land-02-reading`,
  `rss-land-03-reading-page2`, `rss-land-04-queue-after-done`,
  `rss-land-05-archive`, `rss-land-06-kept-reader`, `rss-land-07-queue-back`,
  `rss-land-08-done-for-today`.

Inspected frames: portrait `rss-00-queue` (masthead, `QUEUE` stamp, five
numbered entries), `rss-01-reading` (`READING`, `1 / 2`, body, four actions),
`rss-02-reading-page2` (`2 / 2`), `rss-04-reading-summary` (`READING` +
`feed summary`, honest fallback), `rss-05-queue-after-keep` (`6 OF 10 READ`,
four entries, no toast), `rss-06-archive` (three kept rows with `KEPT` marks),
`rss-07-kept-reader` (`KEPT`, Back only, "Saved to the archive"),
`rss-09-done-for-today` (`EDITION CLOSED`, `Done for today.`, next fetch, three
footer actions); relaunch `rss-relaunch-00-done-for-today` (closed edition
persists) and `rss-relaunch-01-archive` (kept item persists); landscape
`rss-land-00-queue` (two rows, `1 / 3`), `rss-land-02-reading`,
`rss-land-03-reading-page2` (`2 / 5`), `rss-land-04-queue-after-done`,
`rss-land-05-archive`, `rss-land-06-kept-reader` (`1 / 3`, Back only) and
`rss-land-08-done-for-today` (`EDITION CLOSED` with the footer actions inside
the 800x480 area). A fresh unseeded launch in portrait and landscape showed the
`NO FEEDS` empty masthead and its buttons without overlap. All frames showed the
app inside the drawable area with legible state marks and no clipped titles or
empty screens.
