# Voice Notes preview (simulator, no device access)

`mos_sim` names `<data>/<app-id>` as the app's storage and resolves `user/...`
paths under it. For `voicenotes` the app directory is `<data>/voicenotes`, so
the synthetic seed is laid out as `seed/voicenotes/user/voicenotes/...` and
copied to `<data>/voicenotes`. Nothing here reads or writes a real device card
or the firmware `user/` area.

## Build the simulator and the app `.so`

From a mOS checkout on Linux (LVGL from the firmware tree), using this tree's
own build dir:

```sh
nice -n 10 cmake -S sim -B mos/sim/build-vn \
    -DMOS_LVGL_DIR=$HOME/mos/os/managed_components/lvgl__lvgl
nice -n 10 cmake --build mos/sim/build-vn -j 8 --target mos_sim
cc -shared -fPIC -O1 -g -Wall -Wextra -I mos/sdk/include \
    apps/voicenotes/app.c apps/voicenotes/voicenotes_core.c \
    -o /tmp/voicenotes_app.so
```

## Seeded portrait 684x1216

Use fresh data/frame directories:

```sh
data=$(mktemp -d /tmp/vn-sim-data.XXXXXX)
frames=$(mktemp -d /tmp/vn-sim-frames.XXXXXX)
mkdir -p "$data/voicenotes"
cp -r apps/voicenotes/preview/seed/voicenotes/. "$data/voicenotes/"
nice -n 10 mos/sim/build-vn/mos_sim --app /tmp/voicenotes_app.so --app-id voicenotes \
    --data "$data" --script apps/voicenotes/preview/flow.script \
    --out "$frames" --prefix voicenotes
```

## Seeded landscape 800x524

Fresh data/frame directories again. The simulator subtracts the 44 px status
bar, so the app sees 800x480 while script coordinates use 800x524:

```sh
data=$(mktemp -d /tmp/vn-sim-data.XXXXXX)
frames=$(mktemp -d /tmp/vn-sim-frames.XXXXXX)
mkdir -p "$data/voicenotes"
cp -r apps/voicenotes/preview/seed/voicenotes/. "$data/voicenotes/"
nice -n 10 mos/sim/build-vn/mos_sim --app /tmp/voicenotes_app.so --app-id voicenotes \
    --data "$data" --script apps/voicenotes/preview/flow-landscape.script \
    --out "$frames" --prefix voicenotes-land --size 800x524
```

## Empty-folder portrait 684x1216

Use a fresh data directory with an empty `user/voicenotes` folder and no seed:

```sh
data=$(mktemp -d /tmp/vn-sim-data.XXXXXX)
frames=$(mktemp -d /tmp/vn-sim-frames.XXXXXX)
mkdir -p "$data/voicenotes/user/voicenotes"
nice -n 10 mos/sim/build-vn/mos_sim --app /tmp/voicenotes_app.so --app-id voicenotes \
    --data "$data" --script apps/voicenotes/preview/flow-empty.script \
    --out "$frames" --prefix voicenotes-empty
```

## Seed data

All names, text and WAVs are synthetic and generated for this preview:

- `user/voicenotes/20251206-044500.wav` (+ `.json`) — a short valid 16 kHz mono
  16-bit WAV, title "Morning idea", 400 ms.
- `user/voicenotes/20251205-174500.wav` (+ `.json`) — a valid 600 ms WAV,
  title "Evening thought", with synthetic `book_id`/`chapter`/`quote`/`note`
  context.
- `user/voicenotes/bad.wav` (+ `.json`) — intentionally not a valid WAV;
  title "Damaged clip". It is listed by name and surfaces the simulator's
  `bad WAV header` playback ERROR.
- The simulator epoch is 2025-12-06; the 04:45 note sorts above the previous
  day's 17:45 note, and `bad.wav` (no filename timestamp) sorts last. A new
  recording would be named `20251206-054640.wav` when the clock is available.

## What the scripts cover

- Portrait `flow.script`: initial seeded list, tap row to play (STARTING then
  PLAYING), explicit Stop, malformed row tapped (ERROR), Record, live
  recording state with elapsed/level after a wait, Pause, Resume, Stop.
- Landscape `flow-landscape.script`: the same list/play/Stop/error/record/
  pause/resume/stop sequence with landscape coordinates.
- Empty `flow-empty.script`: empty status/list, Record, elapsed after a wait,
  Pause, Resume, Stop.
- All flows are run in fresh data/frame dirs; frame prefixes are `voicenotes`,
  `voicenotes-land` and `voicenotes-empty`.

## Simulator limits

- The simulator's microphone service implements the P1-04 state machine,
  clock and level but **does not publish a WAV file** into the simulated user
  area. After Stop the app therefore reports `Recording finished, but the WAV
  is not visible in storage.`, writes no sidecar and leaves the list unchanged.
  This is an explicit simulator gap, not an app success claim; the host suite
  wraps the mock so the service publishes the WAV and asserts the saved flow.
  The firmware service owns the real transactional WAV publish.
- The simulator has no intent injection/handler routing for Voice Notes, so
  the `attach-voice-note` accept/context/Open/OK/Cancel/failure flows are
  asserted in `tests/test_voicenotes_ui.c`.
- Simulator VOICE playback is deterministic: the first snapshot is STARTING
  and the next is PLAYING; a path named `bad.wav` is ERROR (`bad WAV header`).
  There is no real decoder, speaker or I2S timing.
- The microphone clock advances 40 ms per `audio_mic_info` snapshot, not per
  wall second. The app's 250 ms poller therefore makes `wait 6500` show about
  one displayed second. Level-bar updates are bounded to state/second changes.
- The preview scripts use screen coordinates including the 44 px status bar.
  The seeded data is app-local simulator data, not the firmware `user/` area.

## Observed results

On Linux with the checked-in scripts (exit 0 for each):
`voicenotes` produced ten frames `voicenotes-00-list` …
`voicenotes-09-finished`; `voicenotes-land` produced ten frames
`voicenotes-land-00-list` … `voicenotes-land-09-finished`; and
`voicenotes-empty` produced five frames `voicenotes-empty-00-empty` …
`voicenotes-empty-04-finished`. The frames showed the seeded titles/durations
(`Morning idea 0:00`, `Evening thought 0:00`, `Damaged clip 0:00`), SELECTED
`> ` rows, PLAYING with the note title, the malformed-note ERROR text,
RECORDING with elapsed/level, PAUSED/Resume, and the simulator's honest
"WAV not visible" final state. Empty flow showed `No recordings yet. Tap
Record to start.` and the same recording/pause/finish states.
