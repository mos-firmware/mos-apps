# Calendar preview (simulator, no device access)

`mos_sim` names `<data>/<app-id>` as the app's storage and resolves `user/...`
paths under it. For `calendar` the app directory is `<data>/calendar`, so the
synthetic seed is laid out as `seed/calendar/user/notes/...` and
`seed/calendar/user/voicenotes/...` and copied to `<data>/calendar`. Nothing
here reads or writes a real device card or the firmware `user/` area.

The simulator epoch is 2025-12-06, so the seeded dates are in December 2025:
`2025-12-05.md` (note), `2025-12-06.md` (today note), `2025-12-10.md` (note),
and voice notes `20251205/06/07/10-*.wav` with synthetic sidecars. One sidecar
moves `20251207-120000.wav` to `2025-12-08` to exercise the effective-date rule.
The quick note and placeholder WAVs are synthetic; no audio is played.

## Build the simulator and the app `.so`

From the pinned mOS tree on Linux (LVGL from the firmware tree), using this
tree's own build dir:

```sh
nice -n 10 cmake -S sim -B mos/sim/build \
    -DMOS_LVGL_DIR=$HOME/mos/os/managed_components/lvgl__lvgl
nice -n 10 cmake --build mos/sim/build -j 8 --target mos_sim
cc -shared -fPIC -O1 -g -Wall -Wextra -I mos/sdk/include \
    apps/calendar/app.c apps/calendar/calendar_core.c -o /tmp/calendar_app.so
```

## Portrait 684x1216

Use a fresh data directory for the flow and its frames:

```sh
data=$(mktemp -d /tmp/cal-sim-data.XXXXXX)
frames=$(mktemp -d /tmp/cal-sim-frames.XXXXXX)
cp -r apps/calendar/preview/seed/calendar "$data/calendar"
nice -n 10 mos/sim/build/mos_sim --app /tmp/calendar_app.so --app-id calendar \
    --data "$data" --script apps/calendar/preview/flow.script \
    --out "$frames" --prefix calendar
```

## Landscape 800x524

Fresh data and frame directories again; the simulator subtracts the 44 px
status bar, so the app sees 800x480 while the seed and script coordinates use
800x524:

```sh
data=$(mktemp -d /tmp/cal-sim-data.XXXXXX)
frames=$(mktemp -d /tmp/cal-sim-frames.XXXXXX)
cp -r apps/calendar/preview/seed/calendar "$data/calendar"
nice -n 10 mos/sim/build/mos_sim --app /tmp/calendar_app.so --app-id calendar \
    --data "$data" --script apps/calendar/preview/flow-landscape.script \
    --out "$frames" --prefix calendar-land --size 800x524
```

## What the scripts cover

- Portrait `flow.script` (screens: `calendar-00-month` … `calendar-08-prev`):
  month grid with note/voice dots, tapping Dec 10 opens the day sheet (date,
  `YYYY-MM-DD`, marker summary, reading gap, time line, actions), opening the
  day-note intent shows honest pending text, a second request while pending
  shows the pending/blocked text, Back returns to the month, tapping Dec 6
  (today) shows its note and voice marker, sheet Today returns to today, and
  Next/Prev still navigate.
- Landscape `flow-landscape.script` (screens: `calendar-land-00-month` …
  `calendar-land-07-prev`): same sheet/marker/BACK flow in the left canvas,
  today sheet, sheet Today, Next and Prev using the right control column.
- Sheet buttons use the coordinates documented in `README.md`; both flows keep
  every widget inside the drawable area.

## Simulator limits

- `mos_sim` has no intent handler routing or package registry. `intent_submit`
  accepts the request and leaves it PENDING, so the seeded flows show the
  honest "request sent" and "still pending" text; OK/unavailable/busy/denied/
  invalid/failed handler outcomes are covered with the real mock callbacks in
  `tests/test_calendar_ui.c`.
- The seeded WAVs are placeholder bytes, not audio. Calendar only lists their
  names and reads optional JSON sidecars; it never opens or writes WAV bytes.
- No background folder watcher exists in the app; seeded files are visible
  after launch/resume/sheet open.
- Run these seeded flows in separate fresh data and frame directories; empty or
  unseeded preview frames are insufficient evidence.

## Observed results

On Linux, both seeded flows exited 0:

- Portrait: 9 frames plus `calendar-last.png` (prefix `calendar`), covering the
  month grid, open sheet with `Day note: yes; Voice notes: 1`, pending request
  text, pending second-request text, Back, today sheet with markers, Today and
  Next/Prev.
- Landscape: 8 frames plus `calendar-land-last.png` (prefix `calendar-land`),
  covering the same sheet/marker/BACK/Today/Next/Prev steps at 800x524.
- Visual inspection of the downloaded frames confirmed the sheet panel and all
  four actions fit in 684x1172 and 600x480 drawable areas, marker dots render,
  and the sheet text is legible in 1-bit.
