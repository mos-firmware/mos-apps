# Audiobooks preview (simulator, no device access)

`mos_sim` names `<data>/<app-id>` as the app's storage and resolves
`user/...` paths under it. For `audiobooks` the app directory is
`<data>/audiobooks`, so the synthetic seed is laid out as
`seed/audiobooks/user/...` and copied to `<data>/audiobooks`. Nothing here
reads or writes a real device card, the firmware `user/` area, or the network.

## Build the simulator and run the seeded flows

From this checkout on Linux (own build directory, LVGL from the firmware
tree):

```sh
nice -n 10 cmake -S sim -B mos/sim/build-p207 \
    -DMOS_LVGL_DIR=$PWD/mos/os/managed_components/lvgl__lvgl
nice -n 10 cmake --build mos/sim/build-p207 -j 8 --target mos_sim

# Builds the app .so, copies the seed to a fresh data directory, and runs
# portrait, portrait relaunch (same data) and landscape (fresh data).
MOS_SIM=$PWD/mos/sim/build-p207/mos_sim sh apps/audiobooks/preview/run.sh
```

Defaults: data `/tmp/audiobooks-sim`, app `.so`
`/tmp/audiobooks-sim/audiobooks.so`, frames
`/tmp/audiobooks-sim/frames`, `/tmp/audiobooks-sim/relaunch` and
`/tmp/audiobooks-sim/land-frames`. Override with `MOS_AUDIOBOOKS_DATA`,
`MOS_AUDIOBOOKS_FRAMES`, `MOS_AUDIOBOOKS_RELAUNCH`,
`MOS_AUDIOBOOKS_LAND_FRAMES` or `MOS_AUDIOBOOKS_SO`.

## Seed data

Everything in `seed/audiobooks` is synthetic (placeholder MP3s contain only a
text line; the simulator has no decoder):

- `user/audiobooks/Dune/` — `book.json` (book_id `dune-01`, title/author, a
  paired `books/Dune.txt`, chapter mapping) and 3 chapter MP3s.
- `user/audiobooks/The Quiet Harbor/` — `book.json` (4 chapters, no paired
  text) and 4 chapter MP3s.
- `user/audiobooks/Loose Tapes/` — 3 MP3s and no `book.json`: the natural-order
  fallback (`tape-1`, `tape-2`, `tape-10`).
- `user/books/Dune.txt` + `user/books/Dune.txt.book.json` — the paired text
  and its identity sidecar. The simulator has no native mReader, so its reading
  context is closed: Dune previews the honest "no book open in mReader"
  read-along fallback.

## Scripts

Portrait (`flow.script`, 684x1216, app area 684x1172): library; open The Quiet
Harbor; player with the large heading and chapter rail; tap the third rail row
to jump to "Night Watch"; +30 s twice; Pause at 1:00 (live stamp flushed);
Library; open Loose Tapes and wait out the 4 s warning toast; fallback player
with the audio-only warning.

Relaunch (`relaunch.script`, same data): the fresh process has no service
session, so opening The Quiet Harbor restores the private stamp — chapter 3
("Night Watch") at 1:00. Then Library and Dune show the paired-text book with
the simulator's closed reading context (`Read-along: off - no book open in
mReader`).

Landscape (`flow-landscape.script`, 800x524, app area 800x480, fresh data):
library; open The Quiet Harbor; player (two-column layout); +30 s; Pause at
0:30; Library; open Loose Tapes; fallback player.

## Observed results

On Linux (test tree `a clean checkout`, simulator in
`mos/sim/build-p207`), all three flows exited 0 (`mos_app_main -> 0`, ABI 2,
684x1172 and 800x480 app areas) and produced 20 PNG frames:

- portrait: `audiobooks-00-library`, `-01-player`, `-02-rail-jump`,
  `-03-plus30`, `-04-plus30-again`, `-05-paused`, `-06-library-again`,
  `-07-fallback` (plus `audiobooks-last`);
- relaunch: `audiobooks-relaunch-00-library`, `-01-resumed`, `-02-dune` (plus
  last);
- landscape: `audiobooks-land-00-library`, `-01-player`, `-02-plus30`,
  `-03-paused`, `-04-library-again`, `-05-fallback` (plus last).

Frames reviewed: portrait library (three books, `*` fallback warning, Refresh);
player (large "Harbor Light" heading, Playing, position, progress rule,
Speaker - Volume 70, chapter rail, controls); rail jump ("Night Watch" with
`>` on row 3); paused (`Paused`, 1:00 / --:--, Play); fallback ("Loose Tapes",
"Unknown author", tape-1/tape-2/tape-10 natural order, audio-only warning);
relaunch resumed ("Night Watch", 1:00, Playing); Dune ("Read-along: off - no
book open in mReader"); landscape player and paused (two columns, 0:30) and
landscape fallback. All frames stayed inside the drawable area with legible
state, no clipped chapter headings or overlapping controls.

## Simulator limits

- `mos_sim` draws every refresh as a full frame; partial/fast waveforms and
  ghosting only exist on the panel.
- There is no decoder timing: duration is unknown (`--:--`) and position changes
  only through the seek convention (`+30s`/`-30s` here).
- The simulator has no native mReader, so `reading_context_get` is always the
  closed state; active mapping, Follow and mismatched IDs are asserted with the
  host mock instead.
- The simulator has one font family (Montserrat) and no CJK glyphs; the seed
  uses ASCII titles. The >16-chapter window and old/short-host fallbacks are
  covered by the host suite, not these flows.
- Run the flows in separate fresh data and frame directories; empty or unseeded
  frames are not evidence.
