# Timer (Mos ABI 2, v0.2.1)

A calm timekeeping instrument: stopwatch, countdown presets (1/3/5/10/25 min)
and a custom total (-1m / +1m / -10s / +10s).

## Visual identity and design brief

- **Oversized clock** as the hero element, sized for the drawable width with a
  smaller face when hours make the string longer (`1:00:00`).
- **Static 1-bit segmented progress rail** drawn on an app-owned canvas:
  30 equal blocks, filled for elapsed stopwatch progress within the current
  minute and for remaining countdown time. No animation and no sweep loop; a
  rail commit happens only when the displayed second changes or an action
  changes the value.
- **Focused native controls**: one large filled Start/Pause/Restart button and
  one outlined Reset button, plus a compact two-state Stopwatch/Countdown mode
  toggle. Presets are distinct cells with the selected preset inverted; custom
  adjust buttons sit beside a custom total readout.
- **Readable fallback**: if `MOS_CAP_CANVAS` is absent, a canvas callback needed
  for drawing is missing, or `api->canvas` returns NULL, the rail area becomes a
  native text label such as `[####------]  40%`. Clock, state, controls and
  timing are unchanged.
- Home/Back remain owned by the shell; the app creates no persistent state and
  makes no background-timer claim after unload.

### Layout (drawable area `api->width` x `api->height`)

Portrait (`684x1172` drawable, below the 44 px status line on the 684x1216 panel):

| region | app rect (x, y, w, h) | notes |
|---|---|---|
| header | title `(34,34,172,58)`; Stopwatch `(216,34,212,58)`; Countdown `(438,34,212,58)` | centers `(322,63)` and `(544,63)` |
| clock | `(34,106,616,351)` | font 168; tap refreshes/no-task sync |
| state | `(34,467,616,46)` | Ready / Running / Time's up |
| progress rail | `(34,525,616,175)` | canvas or text fallback |
| controls | Start `(34,716,381,140)`; Reset `(431,716,219,140)` | centers `(224,786)`, `(540,786)` |
| presets | `y=872..989`, 5 cells `115` wide, gap `10` | centers x `91,216,341,466,591` |
| custom | label `(34,1003,209,105)`; adjust cells `93` wide, gap `8` | centers x `298,399,500,601` |
| hint | `(34,1118,616,32)` | "Tap the clock to refresh" |

Landscape (`800x480` drawable):

- Left column `x=25..472`: header `y=25..73` (title `116` wide, two `157`-wide
  mode buttons), clock `y=83..260` (font 106), state `y=268..302`, rail
  `y=316..388`, hint `y=398..428`.
- Right column `x=500..775`: Start `y=25..130`, Reset `y=140..212`, presets
  `y=230..321` (5 cells `50` wide), custom label `y=333..381`, adjust row
  `y=389..456` (4 cells `64` wide). All coords are app-area coords; add 44 px
  for screen taps in the portrait panel flow.

## Preview flow

`preview/flow.script` is a simulator input script for the real 684x1216 panel
(app area 684x1172 below the 44 px status bar). Screen tap coordinates are app
coordinates plus 44 in y:

| action | screen tap | expected |
|---|---|---|
| initial | — | Stopwatch, `00:00`, rail empty |
| Countdown | `(544,107)` | countdown mode, presets/custom visible, `05:00` |
| 1m preset | `(91,975)` | clock `01:00`, 1m cell inverted, rail full |
| +1m | `(398,1100)` | clock `02:00`, custom readout `Custom 02:00` |
| Reset | `(540,830)` | clock `02:00`, progress rail full |
| Stopwatch | `(322,107)` | clock `00:00`, countdown rows hidden |

Run with the simulator built from this checkout, for example:

```sh
cc -shared -fPIC -O1 -I mos/sdk/include apps/timer/app.c apps/timer/timer_core.c \
   -o /tmp/timer.so
mos/sim/build/mos_sim --app /tmp/timer.so --script apps/timer/preview/flow.script \
    --out /tmp/timer-frames --prefix timer --app-id timer --data /tmp/timer-data \
    --size 684x1216
```

Start/Pause are not scripted in the preview because `task_spawn` in the
simulator runs a pthread that may outlive `dlclose` (see `mos/sim/README.md`); the
host test covers timed start, pause/resume, reset and completion at a
host-controlled epoch.

## Timing model

- Time comes from `api->time_epoch()` (1-second resolution).
- A background task refreshes the clock and rail once per displayed second
  while running (`task_spawn`, stopped in `mos_app_pause` so the runtime can
  unload the ELF; restarted in `mos_app_resume`). Generation checks stop a stale
  ticker after pause/resume.
- Timing is wall-clock based, so a countdown stays correct across standby even
  though the ticker is stopped. `keep_awake(true)` is requested while running
  (only when `MOS_CAP_POWER` and the callback are present).
- If the host has no `MOS_CAP_TASKS` or `task_spawn` fails, the app says
  `Running - tap the time to refresh` and the big clock doubles as a refresh
  button (tap to update/complete).
- Done: `notify("Timer", "Time's up")` (when `MOS_CAP_NOTIFY` and callback are
  present) + `vibrate(700)` once, never repeated, including across pause/resume.
- Display updates are coalesced with string caches; the canvas commits only when
  its block count changes. `display_refresh(PARTIAL)` per displayed change and
  `FULL` when a countdown ends.

## Files

| file | purpose |
|---|---|
| `app.c` | hybrid layout, canvas/text-rail progress, state machine, ticker task |
| `timer_core.c/.h` | duration formatting, countdown math, rail block helper |
| `tests/test_timer.c` | scripted host test: core, both sizes, pause/resume, done once, canvas fallback, allocation failure, missing callbacks, lifecycle, bad ABI |
| `tests/run.sh` | host test runner (finds SDK via `MOS_SDK` or checkout paths) |
| `preview/flow.script` | simulator tap/screenshot flow for 684x1216 panel with coordinate notes |
| `manifest.json` | version `0.2.1`, ABI 2, permissions notify/vibrate/power |
| `icon.png` | existing app icon |

## Build and test

```sh
python mos/toolbox/check_app.py apps/timer --test
bash mos/sdk/build_app.sh -a apps/timer -o apps/timer/timer.elf -W
python mos/tools/mospkg/mospkg.py pack apps/timer
python mos/tools/mospkg/mospkg.py install-check apps/timer/timer.mospkg
# or just the host test:
sh apps/timer/tests/run.sh
```

The host test compiles with:
`cc -std=c99 -Wall -Wextra -I mos/sdk/include -I apps/timer apps/timer/tests/test_timer.c apps/timer/timer_core.c -o test_timer`.

## ABI notes / gaps

- ABI 2 has no UI timer primitive and no monotonic millisecond clock: hence the
  task ticker and 1-second resolution.
- Repeated standby/resume cycles consume a task slot each (the runtime only
  reaps slots on close); the app stops spawning after six attempts and falls
  back to tap-to-refresh. A task-stop/join or reusable timer contract would
  remove this limit; the app avoids unjoined-task assumptions by stopping the
  loop and invalidating the generation.
- Canvas creation can fail independently of capability bits; the app checks the
  capability, field presence and non-NULL callbacks, and handles a NULL canvas
  with the text rail fallback. No canvas text/font calls are used.
- A HOME exit cancels the timer; nothing in ABI 2 keeps an app's timer alive
  after unload.

## Device test plan

1. Install the packed `timer.mospkg` over 0.1.0 on the 470 and launch Timer.
2. Portrait: confirm oversized clock, segmented rail, Start/Reset, presets and
   custom readout are readable and touch targets are comfortable; check Home
   and relaunch, then open another app and return.
3. Countdown 1 min -> Start: watch rail shrink once per second without
   continuous flicker/ghosting; Pause, wait, Resume; Reset returns `01:00`.
4. Let 1 min finish: one notification, one 700 ms vibration, rail empty,
   `Time's up`; tap clock and Resume/unload cycles do not repeat alerts.
5. Rotate/landscape 800x480 (or supported orientation): verify two-column
   layout, presets and adjust cells fit and are tappable.
6. With a host/image that removes canvas capability or allocation, confirm the
   `[####------]  NN%` text rail fallback remains readable.
7. Capture logs for task spawn/stop around Home/unload; confirm no crash and no
   stale ticker update after resume.

## Licenses / attribution

Original app code authored for mOS; no bundled third-party data, fonts or
images beyond the existing app icon (`icon.png`). Uses only `mos/sdk/include/mos_api.h`
and local `timer_core` files.
