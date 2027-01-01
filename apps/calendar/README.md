# Calendar

Mos app `calendar` (ABI 2, version 0.2.0). Offline Gregorian month calendar
with a selected-day sheet and public Notes/Voice Notes markers. Permissions:
`user-read`, `user-write`. No audio, microphone, network, event, reminder, ICS
or CalDAV support.

## What it does

- Canvas-led spatial month grid: Monday-first, 7 columns, up to 6 weeks, with a
  large month/year heading, an outlined selected-day stamp and a bottom detail
  strip showing the full selected date (`Wednesday, 16 December 2026`) plus the
  time-source status (`Local - Today`, `UTC - Today`, `UTC - Selected day` or
  `UTC - Clock unavailable`).
- Tap a day cell to select it and open its bounded **day sheet**. The selected
  cell is inverted; today gets an underline bar and days with a public day note
  or voice note get a small top-right dot. Raw canvas touch is handled on
  `MOS_TOUCH_UP` only; blank leading/trailing cells and taps outside the grid
  never select. While a sheet is open, grid taps are ignored; **Back** closes
  it and returns to the month/selected day. Tapping the selected day again with
  the sheet closed reopens it.
- Native controls: `Prev`, `Next` (month/year navigation, clamped 1970-01 to
  2099-12, disabled at boundaries) and `Today` (returns selection and view to
  today). Month navigation keeps the selected date; the sheet stays open for
  the selected date if navigation is used while it is open.
- **Day sheet**: date (`YYYY-MM-DD` and long weekday date), marker summary,
  reading/audiobook marker gap line, time-source line and request status. Actions
  are **Back**, **Open/Create day note**, **Add voice note** (2x2 buttons) and
  **Today**. Sheet Today returns to today and closes the sheet. The sheet is
  canvas-drawn in canvas mode (native buttons over it); when the canvas is
  unavailable it uses native labels and hides the fallback list until Back.
- Range: 1970-01-01 through 2099-12-31, proleptic Gregorian, leap years include
  2000 (1900/2100 are not leap years in this engine, though outside the range
  except 2099 boundary tests).
- **Time**: day identity uses the public P1-09 local-time snapshot when
  `time_epoch` is present, `MOS_CAP_LOCAL_TIME` and the
  `local_time_snapshot` field exist, and the snapshot is valid. The fixed
  offset is clamped to -840..840 minutes; no timezone database or DST rule is
  invented. If the local snapshot is absent/invalid the app uses the UTC
  `time_epoch` date; if that is also missing/invalid it uses the deterministic
  default `2000-01-01` with `UTC - Clock unavailable`. If `time_epoch` itself
  is absent the legacy default is kept even if a snapshot callback exists.
  Display rule: the local date is labelled `Local - ...` only when the snapshot
  was used and its fixed offset is nonzero; a zero offset stays labeled `UTC`
  because local and UTC dates then agree. Existing selected dates remain
  usable when the clock is unavailable.
- Persistence: selected date (`cal.selected`, `YYYY-MM-DD`) and displayed month
  (`cal.view`, `YYYY-MM`) are stored via `setting_get`/`setting_set` and restored
  on relaunch. Invalid, malformed or out-of-range values are ignored safely. The
  sheet-open state, marker cache and pending-intent state are not persisted; a
  relaunch returns to the month/selected day. If settings callbacks are missing,
  the app runs in memory without crashing.
- Responsive layout using `api->width/height`: 684x1172 drawable portrait (panel
  684x1216 including the 44px status bar) and 800x480 drawable landscape (panel
  800x524). In both, every sheet control stays inside the drawable area.
- Readable native fallback when canvas capability/function pointers are
  unavailable or `canvas()` returns NULL: heading label, detail label, clickable
  day list, same Prev/Today/Next buttons and the native day sheet. If `list` is
  unavailable too, up to six week-row labels are used; those week labels are
  not clickable (existing limitation).
- Defensive API use: checks ABI version, mandatory ABI 2.0 base table size,
  `MOS_HAS_FIELD` + non-NULL for every optional/appended field and callback,
  and caps. A table cut inside the mandatory ABI 2.0 base is rejected cleanly;
  a valid old host with the complete base table and no appended fields is
  supported. The sheet requires `button` + `set_visible` (and `label` in
  fallback); without those the app keeps month-only selection mode.
- No heap allocation, tasks, timers, network, notifications, audio or
  microphone calls, and no direct writes to `user/notes` or `user/voicenotes`.

## Layout / action coordinates

Panel coordinates below include the 44px status bar; drawable y = panel y - 44.

Portrait 684x1216 panel (drawable 684x1172):

- Canvas: drawable `(0,0) 684x1080`; panel y = 44..1124.
- Month grid (Dec 2026 example): drawable/panel x=27, y=242, cell 90x117,
  grid origin panel y=286.
- Month controls: drawable y=1092, height 68, panel center y=1170; x centers
  126 (Prev), 342 (Today), 558 (Next).
- Sheet panel: drawable `(24,200) 636x856`. Sheet buttons (drawable, then
  panel): Back `(40,900)` `(40,944)`; Today `(348,900)` `(348,944)`;
  Open/Create day note `(40,976)` `(40,1020)`; Add voice note `(348,976)`
  `(348,1020)`, each 296x64. Panel centers: Back (188,976), Today (496,976),
  Open/Create day note (188,1052), Add voice note (496,1052).
- Simulator `preview/flow.script` uses panel coordinates: Dec 10 cell
  `(252,461)`, Dec 6 today cell `(522,344)`, sheet buttons above, month
  Prev/Today/Next `(126,1170)/(342,1170)/(558,1170)`.

Landscape 800x524 panel (drawable 800x480):

- Canvas `(0,0) 600x480`; 200px control column on the right, stacked month
  buttons centered at drawable x=700, panel y 130/283/437.
- Sheet panel drawable `(12,94) 576x374`; sheet buttons 274x44 at drawable
  y=362 and y=414. Panel centers: Back `(159,428)`, Today `(441,428)`,
  Open/Create day note `(159,480)`, Add voice note `(441,480)`.
- Simulator `preview/flow-landscape.script` uses Dec 10 cell `(218,237)` and
  Dec 6 today cell `(464,188)` in panel coordinates.

## Typed public intents (source only; Calendar is not a handler)

`manifest.json` declares no intents. Calendar submits through the P1-05 typed
intent API only when `MOS_CAP_INTENTS`, `intent_submit` and `intent_status` all
exist; otherwise it reports unavailable and keeps the sheet open. It never
writes Notes/Voice Notes files, never calls microphone/audio APIs and never
creates a WAV.

- **Open/Create day note** — submits `open-daily-note` with the exact sheet
  date in `date` (`YYYY-MM-DD`, supported 1970..2099), `flags = 0`,
  `chapter_index = -1`, `page = -1`; no path. The Notes handler owns
  creation/opening of `user/notes/YYYY-MM-DD.md`. Requires `user-write` on both
  sides per P1-05.
- **Add voice note** — submits `attach-voice-note` with the public target path
  `user/notes/YYYY-MM-DD.md`, `flags = 0` (no source context), and no date
  field. Voice Notes owns recording and completion. Calendar does not include a
  reading-context source because it is not a reading surface; callers that have
  an active reading context may supply one to Voice Notes. Requires
  `user-write` on both sides.
- **Outcomes** — submit return codes `BUSY`, `DENIED`, `UNSUPPORTED`, `INVALID`
  and other failures produce honest text and stay on the sheet. Handler results
  (`OK`, `BUSY`, `DENIED`, `INVALID`, `UNSUPPORTED`, `UNAVAILABLE`, `CANCELLED`,
  `FAILED`) from `intent_status` map to the same shape of text. A successful OK
  result is reported as "Day note opened for ..." or "Voice note request
  completed for ..."; Calendar never claims the note or attachment exists
  before the handler reports OK. No background poller exists: status is polled
  after submit, on Refresh/resume and when an action is tapped while a request
  is pending. A pending tap shows "Request still pending - tap again to check."
  One in-flight request at a time; a request id is in-memory only.
- While Notes/Voice Notes are absent or the host has no handler, the shell's
  own fallback still applies; Calendar's pending text is honest and does not
  claim success. Handler wiring for Notes (`open-daily-note`) and Voice Notes
  (`attach-voice-note`) is already integrated; Calendar is now a caller.

## Public markers

With `user-read`, Calendar only lists the two documented public folders:

- `user/notes/` entries named exactly `YYYY-MM-DD.md` with a valid supported
  date mark a **day note**.
- `user/voicenotes/` entries named exactly `YYYYMMDD-HHMMSS.wav` with optional
  collision suffix `-2`..`-99` mark a **voice note**. Hidden names, directories,
  `.part`, non-`.wav`, `untimed-*`, malformed names and invalid dates are
  ignored. A same-stem `.json` sidecar is read (bounded to 1023 bytes); a valid
  v1/missing-version `date` (`YYYY-MM-DD`) overrides the filename date. An
  unknown sidecar version, malformed sidecar or invalid date falls back to the
  filename date and never hides the WAV. A UTF-8 BOM is accepted.
- Month cells with either marker get a small top-right dot (white when the cell
  is selected, black otherwise). The sheet lists `Day note: yes/no; Voice notes:
  N` for the selected day. Limits: 64 directory entries per folder and 128
  distinct marker dates; extra entries/names set an explicit `(partial)` state
  rather than silently pretending the list is complete.
- Missing `dir_list`, storage failure, permission failure or a malformed
  listing shows `Markers unavailable` (or `(partial)` when only one folder
  fails). A missing app-created subfolder under a readable `user` root is
  treated as empty. The scan is read-only: Calendar never creates, edits or
  deletes files in `user/notes` or `user/voicenotes`.
- Calendar re-scans on launch, resume, opening a day sheet and after an OK
  intent outcome. It does not watch the folders in the background; month
  navigation uses the cached scan.
- **Reading/audiobook markers**: no public per-day history exists today. P1-02
  exposes a live reading snapshot, not a dated history, and audiobook resume is
  app-private. Calendar shows the honest empty/unavailable line
  `Reading/audiobook: no public history` and does not read private app data or
  invent history. A future shared dated reading/audio history contract is the
  smallest missing piece.

## Limits / not implemented

- No calendar event CRUD, reminders, alarms, notifications, sync, import/export
  or cloud/network access.
- No timezone database or DST rules; only the fixed P1-09 offset. A missing
  local snapshot falls back to UTC as documented.
- No public file mtime: markers are existence/count markers, not sorted by
  modification time.
- No background folder watcher or intent poller; request ids and sheet state
  are not persisted across a full app relaunch.
- Reading/audiobook timeline markers are not available from public data.
- Original 90x90 one-bit calendar icon generated by `tools/mkicon.py`; no
  scaffold placeholder remains.

## ABI gaps found

- No public dated history for reading/audiobook activity, so those markers are
  an honest empty state.
- No timezone database; only the P1-09 fixed offset snapshot.
- No public notification when `user/` files or intent state change; Calendar
  polls on launch/resume/interaction.
- `file_close` returns void and there is no `fsync`; Calendar does not write
  user files, so it makes no durability claim.
- No timezone/local-offset service beyond P1-09; the app labels the source
  honestly as described above.
- `dir_list` does not distinguish a missing folder from read failure in every
  host; the user-root probe is best-effort and a failed root is reported as
  unavailable.
- Font references are released in `mos_app_pause` (including close) and reloaded
  on resume before redraw; this uses the existing lifecycle contract.

## Host tests (run on Linux)

```sh
sh apps/calendar/tests/run.sh
MOS_SDK=$PWD/sdk python3 mos/toolbox/check_app.py apps/calendar --test
bash mos/sdk/build_app.sh -a apps/calendar -W
python3 mos/tools/mospkg/mospkg.py pack apps/calendar
python3 mos/tools/mospkg/mospkg.py install-check apps/calendar/calendar.mospkg
```

`tests/run.sh` compiles and runs two host suites and fails on any assertion:

1. `tests/test_calendar_core.c` with `calendar_core.c`: month lengths, leap
   years, Monday-first weekdays, leap-day boundaries, month/year rollover and
   clamping, epoch conversion, 0001..9999 limits and int64 extremes, visual
   range boundaries, round-trip sampling, 4/5/6-week grids, cell/day mapping,
   grid hit testing, exact public day-note/voice names, sidecar v1 dates/BOM/
   unknown versions, and bounded directory JSON (old/new forms, malformed,
   escaped/overlong names, 64-entry truncation).
2. `tests/test_calendar_ui.c` with `mos/sdk/host/mock_host.h` and `app.c`: **132
   original checks preserved** plus day-sheet open/close/action/layout checks,
   fallback sheet, public marker scan/summary/empty/unavailable/partial/limits,
   local-time snapshot and UTC fallback, both intent payloads, every submit and
   handler outcome, old/short tables, missing sheet controls, marker drawing,
   persistence/relaunch and widget bounds in portrait and landscape.

Observed results on a pinned Linux tree:

- `sh apps/calendar/tests/run.sh`: **test_calendar_core 136 checks, 0
  failures; test_calendar_ui 249 checks, 0 failures** (the original 216 checks
  are all retained; 385 total).
- `MOS_SDK=$PWD/sdk python3 mos/toolbox/check_app.py apps/calendar --test`: **OK,
  0 warnings**, both host suites pass.
- `bash mos/sdk/build_app.sh -a apps/calendar -W`: `calendar.elf` **25,960 bytes**,
  RISC-V ELF32, imports `__divdi3`, `__moddi3`, `memcpy`.
- `python3 mos/tools/mospkg/mospkg.py pack apps/calendar`: ok,
  `apps/calendar/calendar.mospkg` **16,908 bytes**, id `calendar` v0.2.0.
- `python3 mos/tools/mospkg/mospkg.py install-check apps/calendar/calendar.mospkg`:
  ok, 28,267 bytes uncompressed payload.

Simulator previews: see `preview/README.md` for exact commands, seeds and
observed frames. Seeded portrait (684x1216) and landscape (800x524) flows cover
the month markers, sheet, marker summary, pending request text, Back, Today and
month navigation. The simulator has no intent handler routing, so handler
outcomes are host-mocked only.

## Device test plan

1. Install/update only `calendar.mospkg`; open Calendar from Home. Confirm both
   portrait and landscape fit, prev/today/next work, and the icon is the new
   calendar page.
2. With a configured local offset, confirm Today/day sheet use the local date
   and show `Local - ...`; set the offset to 0 and confirm `UTC - ...`. Unset the
   clock and confirm `2000-01-01` with `UTC - Clock unavailable`; selected dates
   remain browsable.
3. Tap several days (including blank leading/trailing cells). Confirm the sheet
   opens, Back closes it, tapping the selected day reopens it, grid taps are
   ignored while open, and both Today actions follow the documented rule.
4. Create public day notes and voice notes (from Notes/Voice Notes/Files/PC);
   confirm month dots and sheet counts, sidecar date overrides, ignored
   malformed/untimed names, and that Calendar never modifies those folders.
   Remove the SD card / deny storage and confirm honest unavailable markers.
5. With Notes installed, submit **Open/Create day note** for a day with and
   without an existing note; verify Notes creates/opens exactly
   `user/notes/YYYY-MM-DD.md` and the sheet reports the actual outcome. Repeat
   with Notes absent and confirm the shell fallback plus Calendar's honest text.
6. With Voice Notes installed, submit **Add voice note**; verify the handler
   opens with the day-note target path, records a WAV and writes the sidecar
   `note`; after returning confirm Calendar's outcome and refreshed marker.
   Submit while another request is pending / storage is full / permission is
   denied and confirm busy/denied/failed text, never a false success claim.
7. Check 1-bit legibility, no animation, one coalesced refresh per state change,
   touch targets and no clipped controls in both orientations. Physical touch,
   e-ink quality, intent caller navigation and audio/microphone behavior remain
   device gates.

## Licenses / attribution

- App code: Mos project.
- No bundled third-party data or fonts.
- `icon.png`: original 1-bit calendar glyph generated by
  `tools/mkicon.py` from geometric primitives.
- Preview seed files are synthetic placeholders, not user data or recordings.
