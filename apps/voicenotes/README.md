# Voice Notes (`voicenotes`) 0.1.3

Pocket voice recorder for the public shared user area. It records foreground
16 kHz mono 16-bit WAV notes through the service-owned microphone session,
lists `user/voicenotes/` recordings with an optional JSON sidecar, plays a note
through the service-owned `VOICE` audio session, deletes only after an in-app
confirmation, and handles the fixed-owner `attach-voice-note` intent. It does
not transcribe, edit, sync or record in the background.

## Files and permissions

- `app.c` — entry, fixed widget set, layout, recording/playback state, list,
  delete confirmation, intent handling and the foreground poller.
- `voicenotes_core.c/.h` — bounded pure helpers: date/name/path rules,
  directory-listing JSON, sidecar JSON/parse, ordering and display formatting.
- `manifest.json` — version 0.1.0; entry `voicenotes.elf`; permissions
  `microphone`, `audio`, `user-read`, `user-write`; intent declaration
  `attach-voice-note`; `icon.png` is a generated 90x90 one-bit recorder/plate.
- `README.md`, `tests/`, `preview/`.

The ABI is checked field by field (`MOS_HAS_FIELD`, caps and non-NULL). Missing
microphone/local-time/audio-session/intent/task fields degrade to the
documented normal UI; they are never called.

## Data format

Recordings belong to the shared user-area contract
(`mos/docs/USER-AREA-CONTRACT.md` §5) and are always in `user/voicenotes/`:

- WAV bytes are **owned by the audio service** (`audio_mic_start` and its
  transactional `.<name>.part` -> rename publish). The app never writes WAV
  bytes, never truncates a WAV and never makes a background recording.
- Canonical WAV: RIFF/WAVE PCM tag 1, mono, 16,000 Hz, signed 16-bit LE, block
  align 2, byte rate 32,000; 16 kHz mono 16-bit per the service. Maximum
  30 minutes (`MOS_MICROPHONE_MAX_MS`, 1,800,000 ms); the service
  auto-finalizes at the limit and the app surfaces `max_ms` from its snapshot.
- Names are `YYYYMMDD-HHMMSS.wav` from the public local-time snapshot, with
  collision suffixes `-2` through `-99`; a candidate is skipped if its WAV,
  same-stem JSON or sibling `.part` exists. The service also rejects an
  existing destination. An existing note is never overwritten.
- **No-clock fallback:** when `MOS_CAP_LOCAL_TIME` is absent, the snapshot is
  invalid, or the local date is unusable, new files use
  `untimed-NNNN.wav` (bounded 0001..9999, collision-probed) and omit the
  sidecar `date`. They are listed with `date unknown`; no time is fabricated.
  This fallback name is intentionally outside the timestamp pattern and is
  documented here rather than pretending a clock exists.
- Hidden names, `.part` files, subdirectories and non-`.wav` files are not
  listed. Names longer than 95 bytes or an overlong path are skipped and
  reported (never silently treated as an empty folder).
- A same-stem `.json` is optional and is read for display. The app writes one
  when it observes the capture reach FINISHED (explicit Stop, foreground
  auto-finalize/limit/call, or the pause-stop path before unload), with
  `version`: 1, `title`, `duration_ms`, `date` when a local date exists, and
  for an intent recording `note`, `book_id`, `chapter`, `quote` from the owned
  reading context when present. If the runtime finalizes a capture only after
  the app is unloaded, the WAV remains without a sidecar (the sidecar is
  optional; the WAV is never hidden). `note` is the `user/`-relative target
  path only when the intent path is a `.md`/`.txt` note; other targets keep
  book/chapter/quote and omit `note`. Normal recordings use the title
  `Voice note`; an intent with a reading title uses that title.
- Sidecar writes are bounded (2048 bytes), serialized into a sibling
  `.<stem>.json.tmp`, verified byte-for-byte, then renamed. A failed sidecar
  leaves the usable WAV; a failed WAV publish is not followed by a sidecar.
  There is no `fsync` guarantee.
- Sidecar reads tolerate a UTF-8 BOM and unknown fields, validate `version`
  (missing means 1; any other value ignores the sidecar), and tolerate
  malformed/absent sidecars: the WAV stays listed. The app never rewrites
  existing sidecars, so unknown fields are left untouched in the file.
- Effective title = sidecar `title`, else the WAV stem. Effective date =
  valid sidecar `date`, else the filename date. Duration shown is the
  sidecar's `duration_ms`; without it the row says `duration unknown`. The
  audio service remains the authority for real WAV duration and playback.
- Listing is newest first by filename timestamp (`YYYYMMDD-HHMMSS`), then
  collision/untimed sequence; sidecar-only dates do not change the sort order.
  There is no mtime in the public ABI.

## UI and controls

One screen is created once and reused; the layout adapts to portrait and
landscape drawable sizes (verified at 684x1216, 800x524 and 800x480). It has a
header, status line, a large **Record** plate, an elapsed/state line
(`IDLE`/`RECORDING`/`PAUSED`/`FINISHED`/`ERROR` with the service clock and
30:00 bound), a 20-cell text level bar with percent, a four-button row and the
recording list. Buttons are at least 48 px tall and every widget is placed
inside the drawable area.

- **Record**/plate: starts a new recording; while active its label is
  `Recording`/`Paused`. **Pause**/`Resume` toggles the service pause.
  **Stop** finalizes a recording (or stops a VOICE playback only when that is
  what is active).
- Row tap selects the row (prefixed `> `) and plays it immediately.
- **Delete** asks for explicit confirmation in the status/button row
  (`Confirm`/`Cancel`); it removes the sidecar first, then the WAV. A sidecar
  removal failure leaves the WAV; a WAV removal failure after the sidecar is
  gone leaves a visible WAV with fallback metadata. Only
  `user/voicenotes/<name>.wav` and its same-stem `.json` can be deleted, never
  anything outside that folder. Deleting the note that is currently playing
  stops that VOICE playback first; another source is never stopped.
- **Play** (0.1.2) plays the selected note, or the newest when none is
  selected; tapping a row also plays it. While a recording runs the same
  button is **Pause**/**Resume**. With notes listed and nothing else to say,
  the launch hint reads "Tap a recording, or Play, to listen." (status text
  is 22 px since 0.1.2).
- 0.1.3 creates `user/voicenotes/` on first launch, so the first recording
  can be saved, and gives the Record button and title more room.
- **Refresh** re-reads the folder and polls microphone/session state. There is
  no menu or settings store.

A foreground task polls the microphone/session every 250 ms only while a
recording or a VOICE playback is active. Text is changed only when the
elapsed second, state, or level key changes, and one refresh is requested for
major transitions; no animation is used. The task is stopped and joined on
`mos_app_pause` before the capture stop, so it never runs while the app is
paused/unloaded. Without `MOS_CAP_TASKS`/`task_spawn`/`sleep_ms`, or after
128 task spawns in one launch, the same values update on each user action.
The task stops itself when nothing is active. Wake-lock is not requested.

## Recording ownership and failure states

- `audio_mic_start` is called only with a fresh public `user/voicenotes/`
  path, flags 0. Start failures are mapped: denied -> "permission denied",
  busy -> "busy (another capture or call/ring)", invalid -> path rejected,
  IO -> "storage unavailable, full, or destination exists", unsupported ->
  service unavailable. No WAV or sidecar is created by the app on failure.
- The snapshot is the only source of elapsed time, level, state, `max_ms`,
  mute flag and error text. `RECORDING`/`PAUSED`/`FINISHED`/`ERROR` are shown
  verbatim in the state line; a finished/errored snapshot stays visible until
  the next start. `RECORDING`/`PAUSED` include the elapsed / max pair; mute
  appends `(muted)`.
- `mos_app_pause` stops and joins the poller and, if a capture is active,
  calls `audio_mic_stop` and processes the FINISHED/ERROR snapshot (including
  the sidecar and, when an intent is pending, its outcome). The runtime's
  app-release hook and suspend also stop/finalize the service capture. The app
  has no separate close callback. A recording never continues in the
  background.
- On FINISHED the app verifies the service-reported WAV is visible, writes the
  sidecar, selects/refreshes the new row and finishes a pending attach intent
  with `OK`. If the finalized WAV is missing, or the service reports ERROR, the
  app writes no sidecar, keeps/report the honest state and finishes a pending
  intent `FAILED`.
- The list shows `duration unknown` for an unreadable/absent sidecar; playback
  of malformed WAV (bad header, unsupported format) surfaces the service's
  ERROR state and bounded error text, never `PLAYING`.
- Interrupted `.part` files are ignored; the service's transactional publish
  means a partial recording is never presented as a valid note.

## Playback

`audio_play_session(path, title, MOS_AUDIO_SOURCE_VOICE, 0)` is the only
start call. No queue call (`audio_queue_*`, `audio_next`, `audio_prev`) is
made; VOICE is single-source. The app observes `audio_session_info` and
displays `STARTING` -> `PLAYING`/`PAUSED`/`ERROR`/ENDED with the service-owned
title/error text. The audio service owns playback across app pause/Home; this
app never pauses/stops it there and only calls `audio_stop` for an explicit
Stop (or the confirmed delete of the currently playing note) when the active
source is VOICE. A Music/Book source is left untouched.

## `attach-voice-note` intent

The manifest declares `attach-voice-note`; the app is the fixed owner and
requires the `user-write` handler permission. On launch/resume it accepts one
PENDING request with that action, takes the owned payload, and shows the
incoming public path and reading context (title, chapter index/title,
quote, book id) on two context lines. The request is finished exactly once:

- Recording the requested note and publishing the WAV + sidecar -> `OK`.
- Explicit Cancel before recording -> `CANCELLED`.
- Missing microphone/storage/service -> `UNAVAILABLE`; start denied -> `DENIED`;
  busy -> `BUSY`; invalid path/payload -> `INVALID`; finalize/sidecar/WAV
  failure -> `FAILED`.
- **Open** plays an existing `user/voicenotes/*.wav` at the incoming path when
  one exists; it does not by itself finish the request. The request stays
  pending for Record or Cancel. The app does not launch Notes, Calendar or
  mReader and does not route or override another app.
- A normal launch without an intent has no context lines and works as the
  recorder/library above.

The path is a public `user/...` target (for example a Notes entry); the new
recording always gets its own fresh `user/voicenotes/` name. Target path
`note` semantics and reading-context sidecars are described above.

**Caller wiring is still pending for P2-04b/P2-06:** Notes, Calendar and
mReader do not currently submit `attach-voice-note`. This app implements the
handler contract and documents the expected payload but does not claim those
apps already call it.

## Limits and honest/fallback states

- At most 64 recordings are listed per pass; extra entries set a truncation
  flag that the launch status reports. At most 64 JSON rows; the directory
  buffer is 12 KB. A listing error or malformed listing shows an explicit
  error, not an empty folder. A missing `user/voicenotes` folder with a
  readable `user` parent is shown as empty.
- No sidecar means no title override (stem), no duration (unknown) and the
  filename date if parseable; otherwise `date unknown`. Unknown WAV names are
  listed but never treated as a canonical timestamp.
- No playback queue, next/previous, seek, loop, transcription, editing, or
  background/lock-screen recording.
- Storage unavailable/denied, full/no-SD, existing-destination and
  interrupted-capture failures are reported as above. The app never creates
  its own private note store.
- Playback does not stop on app pause, by design; it is stopped by the
  service on call/suspend policy and by this app only on an explicit Stop.

## ABI / shared needs observed (no shared changes made here)

- There is no public non-playback WAV metadata/duration probe. The list
  therefore displays the sidecar's advisory duration or `duration unknown`;
  a shared WAV-header probe (or a binary-capable host mock) would let the
  app show true duration and flag malformed files before playback. Playback
  still uses the service reader and reports real errors.
- The brief names `audio_session_stop`; the public app ABI exposes
  `audio_stop` (the service has `mos_audio_session_stop`). This app uses the
  public `audio_stop` and only after checking the active source is VOICE.
- There is no app close callback separate from `mos_app_pause`/runtime
  release; the app relies on the latter two for capture cleanup.
- No mtime in `dir_list`; ordering is name-derived. No `fsync`; sidecar
  temp+verify+rename is atomic at the API level but not a power-loss claim.
- `mos/sdk/host/mock_host.h`'s filesystem stores text only (C strings), so host
  tests cannot create binary WAV fixtures; the test wrapper publishes the
  service WAV placeholder and the app's playback tests use the shared audio
  mock. The simulator microphone likewise does not publish a WAV file, so the
  simulator reports the finalized WAV as not visible (see `preview/README.md`).
- The simulator has no intent injection/routing; the attach flow is covered by
  the host suite.
- P2-04b/P2-06 caller wiring for `attach-voice-note` is still pending (above).

## Tests and checks

Host suite (`tests/run.sh`; every check is a real assertion, no skips):

```sh
nice -n 10 sh apps/voicenotes/tests/run.sh
```

- `test_voicenotes_core.c` + `voicenotes_core.c`: **130 checks, 0 failed** —
  dates/leap years, timestamp/fallback names, collision suffixes, path
  containment, sidecar/temp/part paths, duration/elapsed/level/row formatting,
  directory JSON (both `type` and old `dir` forms), malformed listings,
  ordering, sidecar JSON escaping/BOM/unknown-version/malformed cases, and
  effective title/duration/date.
- `test_voicenotes_ui.c` + `voicenotes_core.c` (includes `app.c`, drives the
  real callbacks through `mos/sdk/host/mock_host.h`): **358 checks, 0 failed** —
  empty/record/pause/resume/stop at 684x1216, 800x524 and 800x480 with
  elapsed/level progression; list/order,
  sidecars, corrupt/missing/orphan entries; naming/collision/no-overwrite;
  no-clock fallback; missing cap/NULL field/short table; denied/busy/IO/
  no-storage; missing finalized WAV and interrupted capture; playback
  STARTING/PLAYING/PAUSED/ENDED/ERROR, malformed WAV, app-pause survival and
  explicit Stop; delete confirmation/cancel/sidecar-failure/while-recording;
  relaunch persistence; attach intent accept/context/OK/cancel/invalid/
  missing-service/Open/non-note target; and old short API tables.

App checks:

```sh
MOS_SDK=$PWD/sdk nice -n 10 python3 mos/toolbox/check_app.py apps/voicenotes --test
nice -n 10 bash mos/sdk/build_app.sh -a apps/voicenotes -W
nice -n 10 python3 mos/tools/mospkg/mospkg.py pack apps/voicenotes
nice -n 10 python3 mos/tools/mospkg/mospkg.py install-check apps/voicenotes/voicenotes.mospkg
```

Observed results (all exit 0): `check_app` **OK (0 warnings)**; ELF
**25,716 bytes**, 6 imports (`memcmp memcpy memset strcmp strlen strncmp`);
`pack` ok (`apps/voicenotes/voicenotes.mospkg`, 18,583 B, id `voicenotes`,
v0.1.1); `install-check` ok (28,345 B uncompressed payload).

Simulator previews: see `preview/README.md` for exact commands, seeds and
limits. Seeded portrait (684x1216), landscape (800x524) and empty-folder
portrait flows were run in fresh data/frame directories; frames covered list,
play/STARTING/PLAYING, Stop, malformed-ERROR, recording with live elapsed and
level, pause/resume, and the simulator's honest "WAV not visible" final state.

## Update, data preservation and rollback

The app writes only public `user/voicenotes/` (WAVs are written by the service;
sidecars by this app). There is no private store, migration or auto-delete.
Installing, updating or removing the package leaves those files; Files and a
PC see ordinary WAV/JSON files. Keep the previous `voicenotes.mospkg` as the
rollback package; reinstalling it does not touch notes. Removing the SD card
or the folder makes the app report storage unavailable / empty without
creating files elsewhere.

## Device test plan (not run here; host/simulator only)

1. Install this package and open Home -> Voice Notes; verify both portrait
   and landscape fit and existing `user/voicenotes/` WAV/sidecars appear
   (including notes created by Files/PC).
2. With a valid clock, Record, Pause, Resume, Stop. Verify the timestamped
   filename, canonical 16 kHz mono 16-bit WAV, sidecar JSON and that Files/PC
   see them. Repeat with the clock unset (untimed fallback, no fake date) and
   with a colliding name (suffix, no overwrite).
3. Verify live elapsed increases and the level bar reacts, the 30:00 bound is
   shown, and the service auto-finalizes at 30:00. Trigger HOME/another app,
   call/ring and sleep mid-recording: capture must finalize (or error) and no
   background recording may continue. Confirm no `.part` remains after normal
   stop and that a malformed/isolated `.part` is ignored.
4. Record a note, relaunch the app and a different app, then play it via VOICE:
   observe STARTING -> PLAYING, Pause/Resume through the service, ENDED and an
   explicit Stop. Verify playback continues when this app is paused/Home and
   that Stop never stops Music/Book. Place a bad WAV and verify ERROR text,
   not PLAYING. Check speaker/BT route and volume through the service.
5. Delete: confirm/cancel, WAV+sidecar removal, failure paths and that a
   deleted playing note stops. Verify only `user/voicenotes/` is touched.
6. Submit `attach-voice-note` from Notes/Calendar/mReader once P2-04b/P2-06
   wiring lands (path + reading context): verify the context displays, a
   recording finishes OK, sidecar `note`/`book_id`/`chapter`/`quote` are
   written, Cancel finishes CANCELLED, and unavailable/denied/busy outcomes
   are honest. Verify at least the normal launch path still works without an
   intent. Physical microphone/speaker, permission prompts, call/sleep and
   e-ink refresh quality remain device gates.

## Licenses / attribution

App source is original mOS code under the repository's license. The 90x90
one-bit recorder icon was generated for this app. Preview WAVs and sidecars
under `preview/seed/` are synthetic generated data, not recordings of any
person; no third-party assets or code are bundled.
