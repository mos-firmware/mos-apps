# Read later preview (simulator, no device access)

`mos_sim` names `<data>/<app-id>` as the app's storage and resolves app-relative
paths under it. For `readlater` the app directory is `<data>/readlater`, so the
synthetic seed is laid out as `seed/readlater/inbox/...` and
`seed/readlater/archive/...` and copied to `<data>/readlater`. Nothing here
reads or writes a real device card or the firmware `user/` area.

## Build the simulator and the app `.so`

From a mOS checkout on Linux (LVGL from the firmware tree), using this tree's
own build directory:

```sh
nice -n 10 cmake -S sim -B mos/sim/build-rl1217 \
    -DMOS_LVGL_DIR=$HOME/mos/os/managed_components/lvgl__lvgl
nice -n 10 cmake --build mos/sim/build-rl1217 -j 8 --target mos_sim
cc -shared -fPIC -O1 -g -Wall -Wextra -I mos/sdk/include \
    apps/readlater/app.c apps/readlater/rl_*.c -o /tmp/readlater_app.so
```

## Portrait 684x1216

The simulator subtracts the 44 px status bar, so the app sees 684x1172. Use a
fresh data directory for the flow and its frames. Keep that same data directory
for the relaunch (it is the persistence check) and use a fresh frame directory
for the relaunch:

```sh
data=$(mktemp -d /tmp/readlater-sim-data.XXXXXX)
frames=$(mktemp -d /tmp/readlater-sim-frames.XXXXXX)
relaunch_frames=$(mktemp -d /tmp/readlater-relaunch-frames.XXXXXX)
cp -r apps/readlater/preview/seed/readlater "$data/readlater"
nice -n 10 mos/sim/build-rl1217/mos_sim --app /tmp/readlater_app.so --app-id readlater \
    --data "$data" --script apps/readlater/preview/flow.script \
    --out "$frames" --prefix readlater
nice -n 10 mos/sim/build-rl1217/mos_sim --app /tmp/readlater_app.so --app-id readlater \
    --data "$data" --script apps/readlater/preview/relaunch.script \
    --out "$relaunch_frames" --prefix readlater-relaunch
```

## Landscape 800x524

Fresh data and frame directories again; the app sees 800x480:

```sh
data=$(mktemp -d /tmp/readlater-sim-data.XXXXXX)
frames=$(mktemp -d /tmp/readlater-sim-frames.XXXXXX)
cp -r apps/readlater/preview/seed/readlater "$data/readlater"
nice -n 10 mos/sim/build-rl1217/mos_sim --app /tmp/readlater_app.so --app-id readlater \
    --data "$data" --script apps/readlater/preview/flow-landscape.script \
    --out "$frames" --prefix readlater --size 800x524
```

## Seed data

Everything in the seed is synthetic (no device data):

- `inbox/20261215-quiet-web.txt` — the long first card (entity-free title,
  `example.com` source, two reader pages in portrait).
- `inbox/20261214-a-and-b-notes.txt` — title with `&amp;` to show decoding.
- `inbox/20261213-slow-reading.txt` — a short unread card.
- `inbox/20261212-archive-matters.txt` — another dated card.
- `inbox/20261211-paper-week.txt` — the oldest unread card (last landscape page).
- `archive/20261204-long-table.txt` and
  `archive/20261203-small-ledger.txt` — the seeded Done ledger. These are
  already finished articles; no device archive was copied.

The seed keeps the documented article format: title, optional `source:` and
`saved:` lines, a blank line, then plain text with each paragraph on one line.

## What the scripts cover

Portrait (`flow.script`):

- Unread article cards with source/date, reading-time/size stamps and an
  inverted `UNREAD` state; the Done tab opens the archive ledger.
- Open the first card, turn one reader page, Back to the queue, reopen it, press
  Done, and see the queue count drop while the same file appears in Done.
- Tap a Done row for its state toast, then return to Unread.

Landscape (`flow-landscape.script`):

- Both card pages via Older/Newer (`Page 1 of 3` … `Page 3 of 3`), including
  the last unread card, then the Done ledger, the reader and a page turn.
- The same Done toast and return to Unread.

The portrait relaunch script opens the same data directory again and shows the
queue and the archive moved by the first run still present.

## Simulator limits

- `mos_sim` draws every refresh as a full frame; partial/fast/clean waveforms
  and ghosting only exist on the panel.
- The simulator has one font family (Montserrat) and no CJK glyphs; the preview
  uses English chrome and ASCII titles. Device fonts may differ.
- The bundled `display_refresh` log is informational here; device refresh
  behaviour still needs the panel check.
- Run these seeded flows in separate fresh data and frame directories; empty or
  unseeded preview frames are insufficient evidence.

## Observed results

On Linux (test tree, `mos/sim/build-rl1217`), the app `.so` compiled and all
three seeded flows exited 0: portrait `flow.script`, `relaunch.script` and
landscape `flow-landscape.script` (`mos_app_main -> 0`, ABI 2, 684x1172 and
800x480 app areas). Frame sets (prefixes `readlater`, `readlater-relaunch`,
`readlater` landscape) covered:

- `readlater-00-unread` … `readlater-09-unread-final`
- `readlater-relaunch-00-unread` … `readlater-relaunch-02-unread`
- `readlater-land-00-unread` … `readlater-land-08-unread-final`

Selected inspected frames: portrait `readlater-00-unread` (five cards with
stamps and `UNREAD`), `readlater-01-done` (Done ledger), `readlater-02-reader`
and `readlater-03-reader-page2` (reader page 1 → 2), `readlater-06-unread-after-done`
(queue after Done), `readlater-07-done-after`; landscape
`readlater-land-00-unread`, `readlater-land-01-unread-page2`,
`readlater-land-02-unread-page3`, `readlater-land-03-done`,
`readlater-land-04-reader` and `readlater-land-05-reader-page2`. All frames
showed the app inside the drawable area with no clipped card text or empty
screens.
