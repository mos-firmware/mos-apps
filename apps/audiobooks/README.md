# Audiobooks (`audiobooks`)

Audiobook bookplate for mOS. The library is the public
`user/audiobooks/<Book>/` area: ordered chapter `.mp3` files and an optional
`book.json` (USER-AREA-CONTRACT section 6). Each book keeps its own private
resume stamp; the player shows a large chapter heading, a chapter rail, ±30 s
skip, previous/next chapter and the speaker route. Playback uses the
service-owned audio session and queue (P1-03a/P1-03c), so audio and EOF advance
continue while the app is closed. No cloud, no ID3 requirement, and the app
never writes inside `user/audiobooks/`.

Version 0.1.0, ABI 2, permissions `audio` and `user-read`. No intents are
declared: `open-book` remains the built-in reader's fixed action.

```
app.c                entry, views, callbacks, playback state machine, 2 s ticker
ab_util.c/.h         bounded strings, natural order, time/path/id helpers
ab_json.c/.h         bounded JSON reader (depth 16, escapes, integer checks)
ab_book.c/.h         book.json v1 model and chapter-level read-along mapping
ab_store.c/.h        user/audiobooks scan, book loading, atomic resume stamps
ab_audio.c/.h        feature-checked session/queue/reading-context access
test/host_drive.c    real-callback host harness (mos/sdk/host/mock_host.h)
test/run.sh          builds and runs the host suite; tests/run.sh is the wrapper
preview/             seeded simulator flows, scripts and synthetic seed data
tools/mkicon.py      regenerates icon.png (1-bit 90x90, no PIL)
```

## Library and formats

- The library is `user/audiobooks/<Book>/`, listed one level deep. Hidden
  (`.*`, `~*`) entries and non-`.mp3` files are ignored; `.mp3` is
  case-insensitive. There is no ID3 reader, so a title is the `book.json`
  title or the audio filename stem.
- With `book.json` v1 the chapter order is the array order. Without a usable
  `book.json`, the folder's MP3s are listed in natural filename order
  (1, 2, 10, a2, a10) as an audio-only book.
- `book.json` fields: `version` (integer 1; missing means 1), required
  `book_id` (`^[a-z0-9][a-z0-9._-]{0,63}$`), optional `title`/`author`,
  optional `epub` (path relative to `user/`, `.epub` or `.txt`), required
  non-empty `chapters[]` with required `audio` (relative to the book folder,
  `.mp3`, normalized and contained), optional `title`, and optional
  `spine`/`chapter`/`offset` mapping integers. Unknown fields are ignored.
- A missing, malformed, empty, over-large, unknown-version or over-long
  `book.json` falls back to the folder MP3s in natural order as audio-only,
  warns once, and is never rewritten. A chapter whose audio file is missing is
  skipped with a warning; a book with no playable chapter shows a bad-book
  state. Invalid or reversed mapping values disable read-along only, never
  playback.
- Duplicate `book_id` values across audiobook folders are warned and disable
  automatic read-along association for those books; playback stays usable.
  A paired text sidecar (`user/<text>.book.json`) whose identity is missing,
  unreadable or different also disables read-along with a warning.
- Bounds: 32 books (the root scan keeps at most 48 folder entries), 128
  chapters per book, 128 folder MP3s, 8 KB `dir_list` buffer, 16 KB
  `book.json`, folder/title 128 bytes, author 96, `book_id` 64, any host path
  200 bytes. A folder with more than 128 MP3s uses the first 128 in natural
  order; a `book.json` with more than 128 chapters falls back to the folder
  listing. Larger inputs warn and use the bounded fallback. Only `user/`
  content is read; `sd/`, app-private data, `..`, absolute and backslash paths
  are rejected. Resume stamps live in app-private storage, never in `user/`.

### Read-along (chapter level, v1)

- `book.json` mapping is chapter-level. For a paired `.txt` the mapping uses
  `chapter` plus optional `offset` (0-based Unicode scalar offset, default 0).
  Mapped starts must be nondecreasing in audio order; invalid, out-of-range or
  reversed mappings disable read-along with a warning. Duplicate mapped starts
  are valid and warn: ties select the lowest audio index.
- Text position -> audio: the greatest mapped start not exceeding the position.
  Before the first mapped start there is no match. Unknown reader offset uses
  the chapter start (offset 0). Audio -> text: the active chapter's mapped
  start is shown; seeking inside audio never estimates text. Unmapped audio
  chapters stay audio-only. No word-level sync.
- The public `reading_context_get` snapshot is polled while a mapped book is
  open. Association requires an active snapshot, `MOS_READING_CTX_HAS_BOOK_ID`
  and a `book_id` equal to the book's token; the paired text's sidecar must
  carry the same token. The current snapshot has no path, so the path match is
  verified against the paired text sidecar identity, not a reader path field.
  A fresh open with no resume stamp selects the mapped audio chapter; the
  **Follow** action starts the mapped chapter when the reader moves to another
  mapped position. Mismatched/missing identities and no active reader book
  fall back to audio-only with a visible warning.
- **EPUB `spine` mapping:** `spine` values are parsed, validated
  (nondecreasing) and exposed as audio -> spine starts, but text association
  is deliberately disabled. P1-02 has not proven that the native reader's
  chapter index equals the OPF `itemref` index; the player says so and stays
  audio-only. EPUB mapping becomes usable after that contract is settled.
- **mReader integration gap:** mReader's UI does not offer an "open book /
  read-along" trigger for an audiobook yet. This app consumes the published
  reading context only; the mReader-side open-book and follow controls are
  P2-04b work. No mReader code was changed.

## Playback

- Feature checks require `MOS_CAP_AUDIO`, `MOS_CAP_AUDIO_SESSION`,
  `MOS_CAP_AUDIO_QUEUE`, `MOS_HAS_FIELD` and non-NULL pointers before any
  session/queue call. The player never invents PLAYING: it shows observed
  **Starting**, **Playing**, **Paused**, **Playback error** (with the service
  error text) and **Ended** (IDLE + `ENDED` flag). Pause/resume/stop/seek/route
  failures preserve the previous state and explain the result (BUSY during a
  call/ring, missing/corrupt file, permission denial).
- Opening a chapter sets the service-owned BOOK queue (copied paths/titles) and
  starts the selected index with `audio_queue_start`; Next/Previous use
  `audio_next`/`audio_prev` while the target is inside the current queue, with
  honest boundary (INVALID) and BUSY handling. EOF within the queue advances in
  the audio service with no app callback or poll.
- **>16 chapters:** the service queue holds at most 16 entries. A book with 16
  or fewer chapters queues the whole book. A longer book queues a bounded
  window of up to 16 chapters around the selected chapter (seven before it
  when possible) and never a partial whole-book queue. The next window starts
  only while the Audiobooks app is open and only after the service reports
  ENDED at a window boundary; it is never claimed as background advance across
  an unwindowed book. Closing/suspending at a window end leaves the service
  ended, and the private stamp points at the next chapter. The player warns
  about the 16-entry window limit, and the chapter rail shows the surrounding
  bounded chapter window.
- **Queue unavailable or failed:** a session host without the queue capability,
  or a failed `audio_queue_set`/`audio_queue_start`, falls back to direct
  single-chapter `audio_play_session` with a visible message. Next/Previous and
  EOF continuation then work only while the app is open; the current chapter
  still belongs to the service session, but no queue or cross-chapter
  background advance is claimed. A failed queue start clears the partial
  queue.
- **Old/short hosts:** without the session capability/fields the app uses the
  legacy `audio_play`/`audio_info` group for play/pause/resume/stop/seek/route
  and in-app chapter changes. It never calls absent fields, never claims a
  queue, cross-chapter background playback or reading context, and shows
  "Audio status unavailable" when even `audio_info` is absent. Without any
  audio capability the library still browses and Play explains why it cannot
  start.
- **No stop on close/Home/switch:** `mos_app_pause` only flushes the live
  resume stamp and stops the ticker; it never pauses or stops audio. Leaving the
  player, Home, app switches and shell now-playing controls do not stop the
  session. **Stop** is sent only by the explicit Stop button. Route is the
  current user control (Speaker/Headphones) and is shown with the observed
  volume; volume itself is controlled by the service/shell in v1.
- **Call/ring intervals:** the state line shows `Paused - call in progress`,
  `Paused - ring in progress` (or recording) from the snapshot interruption
  bits, and a resume attempt during an interruption reports Busy without faking
  playback. After the interruption ends the service-owned state is observed
  again.
- **Per-book resume stamps:** private app-data files `resume-<8 hex>.dat`
  (FNV-1a of the folder name), content `v1\n<chapter>\n<position ms>\n`.
  Saves write a sibling `.tmp` and `file_rename` it into place (the live file
  is never truncated). Stamps are written on chapter start, seek, chapter
  switch, Stop, Pause (after a live snapshot read), Library, and the
  `mos_app_pause` hook. They are keyed by book folder so duplicate `book_id`
  folders keep separate progress. Opening a book restores its chapter and
  position; a position seek is best-effort (the ABI has no start-offset flag).
- **Relaunch:** on launch the app reads the session snapshot. An active,
  paused or ended BOOK session whose path belongs to a library folder is
  attached without restarting or replacing the service queue; its observed
  state, chapter, position and route are shown. With no active session the
  library opens and the stamp restores the last chapter/position on open.

## UI

- **Bookplate library:** an "AUDIOBOOKS" plate header with
  "EX LIBRIS - user/audiobooks", a count/hint line, the book list (title,
  author, chapter count, `*` warning marker), Refresh and Open player. Empty,
  no-storage and missing-area states are explicit. Refresh rescans without
  restarting the app.
- **Player:** book title/author, a large chapter heading, state, elapsed /
  duration, a progress rule, route + volume, a read-along line, a chapter rail
  (bounded 12-row window with "Chapters N-M of K" and `>` on the active row),
  Prev/Play-Pause/Next, -30s/+30s, Stop, Speaker/Headphones, Library, Follow
  (only when a mapped chapter is available) and a bounded warning line.
  Tapping a rail row starts that chapter; tapping the active row is a no-op.
- Layouts adapt to the 684x1216 and 800x524 drawable areas (landscape uses a
  two-column player). All visible buttons are at least 44 px and do not
  overlap; both layouts are asserted in the host suite.
- E-ink: 1-bit, no animation. View changes use `MOS_REFRESH_FULL`; live
  updates use `MOS_REFRESH_PARTIAL` only when the displayed second, state,
  route, read-along line, chapter/rail or progress actually changes. A ticker
  task polls the service every 2 s (in 200 ms chunks so it can exit), never at
  1 Hz, and stops in `mos_app_pause`. The ABI has no UI-thread timer, so the
  task updates widgets directly (the same ABI gap Music reports); spawns are
  capped at 8 per launch.

### States

| situation | shown |
|---|---|
| no `user/audiobooks` or empty | "No audiobooks. Put book folders in user/audiobooks and tap Refresh" |
| storage unavailable | "Storage unavailable - check the SD card and tap Refresh" |
| bad book (no playable chapters) | "No playable chapters"; controls disabled; warning explains |
| chapter file skipped | warning `skipped N missing chapter file(s)`; remaining chapters play |
| missing/corrupt file at playback | observed service ERROR text; no fake PLAYING |
| accepted play, decoder not ready | Starting (Pause offered) |
| decoder acknowledged | Playing |
| user pause / interruption | Paused / Paused - call/ring/recording |
| last-entry EOF | Ended (Play restarts the last chapter) |
| explicit Stop | Stopped (Play offered) |
| Music/Voice/other BOOK active | observed source/state; this app never fakes its own transport |
| audio capability absent | library still browses; Play explains "Audio unavailable" |

## Tests and checks (run on Linux, test tree)

Host suite (`sh apps/audiobooks/tests/run.sh`, also via
`python3 mos/toolbox/check_app.py apps/audiobooks --test`):

- **441 explicit checks, 0 failures**, plus 4 drawable-bounds assertions.
  Coverage: book.json valid/malformed/missing/unknown-version/duplicate
  ID/sidecar conflict/mapping fallback; bounds (chapters, JSON size, deep JSON,
  path/ID/title/UTF-8); natural folder order; empty/no-storage/refresh;
  play/pause/±30 s/Next/Prev, queue boundaries, service EOF advance,
  last-entry Ended, explicit Stop, route, call/ring/Busy, corrupt file;
  >16-chapter windows (no cross-window advance without the app, app-open
  continuation, book end); short-table/no-queue and failed queue-set
  fallbacks; old legacy host; no-audio host; read-along text<->audio mapping,
  fresh selection, Follow, offset-unknown fallback, mismatched/missing reader
  IDs, EPUB pending, missing text/sidecar; per-book resume, relaunch attach,
  relaunch after Stop, live stamp on pause hook; both layouts with bounds,
  minimum sizes and no button overlap.
- `python3 mos/toolbox/check_app.py apps/audiobooks --test` -> `check_app: OK
  (0 warning(s))` with the host suite passing.
- `bash mos/sdk/build_app.sh -a apps/audiobooks -W` -> freestanding ELF built
  (34,716 bytes), imports resolved.
- `python3 mos/tools/mospkg/mospkg.py pack apps/audiobooks` -> `audiobooks.mospkg`
  24,029 B, id `audiobooks` v0.1.1; `install-check` -> ok (icon.mosic 80x80
  1-bit).
- Seeded simulator flows (`MOS_SIM=<own>/mos_sim sh apps/audiobooks/preview/run.sh`)
  exit 0 in portrait, portrait relaunch and landscape; 20 frames produced and
  reviewed. Details and frame names are in `preview/README.md`.

These are host/simulator checks only. No device audio, route, speaker,
Bluetooth, call/ring or real-SD behaviour was exercised here.

## ABI gaps / remaining work

1. **16-entry service queue.** Larger windows or a persisted queue need a
   shared service/ABI change. The current app never sends more than 16 entries
   and never claims background advance across a window boundary.
2. **No start-offset flag.** Restoring a position still plays then seeks; a
   `MOS_AUDIO_START_MS` flag would remove the blip/race.
3. **No metadata probe.** Titles/lengths come from book.json or filename stems;
   there is no ID3/duration read before playback.
4. **Reading context has no path field.** Identity matching uses `book_id` plus
   the paired text sidecar; there is no direct reader-path check. The reader's
   chapter index is not proven to be the EPUB spine index, so EPUB mapping is
   audio-only for now.
5. **No mReader read-along trigger** (P2-04b): opening/following the reader
   from this app is not wired; the app only consumes the public snapshot.
6. **No UI-thread timer.** The 2 s ticker is a task that updates widgets
   directly. Runtime task slots are not reaped on suspend, so spawns are capped
   at 8 per launch; after that the player updates only on user actions.
7. **No close reason / hard-unload flush.** The pause hook flushes the live
   stamp; a hard unload without pause can lose the last tick's position. No
   NVS/queue persistence across a device reboot.
8. **No volume buttons** in this app (the service/shell owns volume); route is
   switchable here. No shuffle/repeat/playlists/file management, and no
   word-level sync.

## Device test plan (not run here)

On the Metalio E-Ink 4 Plus with firmware publishing the audio session and
queue capabilities:

1. Install `audiobooks.mospkg` 0.1.0 from SD and open it from Home. Check the
   bookplate library, empty/no-SD states and Refresh.
2. Create `user/audiobooks/TestBook/` with 3 numbered MP3s and no `book.json`:
   confirm natural order, audio-only warning, and that the folder is unchanged
   after playback. Repeat with a valid `book.json` (titles, author, mapping).
3. Play/pause/resume, ±30 s, Next/Prev, chapter-rail jump, route
   Speaker/Headphones and the displayed volume. Confirm Starting -> Playing
   and observed errors for a missing/corrupt chapter.
4. Start a chapter, leave for Home/mReader/Notes, let it play and return:
   confirm audio continues, the shell now-playing agrees, and the player
   attaches without restarting. Confirm `mos_app_pause` never pauses audio.
5. Relaunch while playing, while paused and while Ended; confirm attach and
   state. Stop, close, relaunch and reopen a book: confirm the per-book
   chapter/position resume, then repeat for a second book to confirm stamps are
   independent.
6. Inject a call/ring overlay during playback: confirm Paused - call/ring,
   Busy on resume/route, and automatic service resume only when not
   user-paused; confirm the route/volume are preserved.
7. With a >16-chapter book: confirm the 16-entry window, that background
   playback stops at the window boundary, that the next window continues only
   while the app is open, and that the stamp points at the next chapter.
   Repeat on a host without the queue capability (direct fallback).
8. Put a paired `.txt` in `user/books/` with a matching
   `user/books/<name>.txt.book.json`; open it in mReader and use Follow.
   Confirm mismatched/missing IDs stay audio-only with a warning, and that
   EPUB mapping says it is pending. (The mReader trigger itself is P2-04b.)
9. Old firmware without the session/queue capabilities: confirm legacy
   audio_play controls, no queue/background/read-along claims, and honest
   status when `audio_info` is absent.
10. E-ink: count refreshes over 60 s of playback (no per-second flicker, no
    full refresh until a view change) and check both orientations for
    reachable, non-overlapping controls.

## Update/data preservation

There is no prior Audiobooks package or legacy store. The id, entry, library
roots, `book.json` format and private stamp names are fixed for future updates;
existing `user/audiobooks/` content is never migrated, rewritten or removed by
install/update/uninstall. Queue state is service-owned and in-memory only.

## Licenses / attribution

The app code is original and follows the repository's MIT license. `icon.png`
is generated by `tools/mkicon.py` (original 1-bit bookplate: double border,
headphone arc, open book). No third-party fonts, audio, artwork or datasets
are bundled. MP3 decoding is provided by the firmware audio service, not by
this package.
