# Music (W32)

A local MP3 player for Mos. It reads the card, plays one file at a time, and
stays quiet: no feed, no artwork download, no animation. Version 0.3.0 adopts
the service-owned audio session (P1-03a) and its bounded album queue (P1-03c)
so playback continues after leaving Music for mReader, Notes or Home and
Now playing / Next / Previous observe the same source, album queue, title,
position and state. The transport is play/pause, stop, ±15 s, previous/next,
volume 0–100, and a **Speaker / Headphones** route switch.

```
app.c                screens (library, playing, settings, error, session), state machine, 2 s ticker
mp3_util.c/.h        strings, "0:07", "4.2 MB", dir_list JSON parser
mp3_lib.c/.h         user/music + music/ fallback, one folder level, sorting, paging
mp3_player.c/.h      feature-checked wrappers for the legacy audio group and the appended session/queue
test/host_drive.c    scripted host: fake card, legacy + session + queue mocks, settings, geometry, 479 checks
preview/flow.script  simulator walk with seeded audio data
preview/run.sh       builds the host .so, seeds data, runs the simulator flow
tools/mkicon.py      regenerates icon.png (1-bit, no PIL)
```

Built on Linux with the ESP-IDF RISC-V toolchain as a host-independent app;
`bash mos/sdk/build_app.sh -a apps/mp3player -W` is the ELF check. The package keeps
the same id, entry and `audio`, `user-read` permissions as 0.1.0; only the
version moves to 0.3.0.

## Library (albums)

- Primary folder **`user/music/`** (the shared user area, declared as the
  `user-read` permission). If it is absent, unreadable, or empty, the app falls
  back to its own **`music/`** folder, so a freshly installed package still has
  a place to put files.
- Only `.mp3` files, case-insensitive. Hidden files (`.*`, `~*`), other
  extensions and empty folders are ignored.
- A fresh install with neither folder gets an app `music/` folder created (via
  `dir_create`) so the empty state has somewhere to point.
- Directories are listed only at the root, so **one level of album folders**
  works: root folders are labelled **album**, entering one shows its MP3s, and
  **Up** returns to the root. Direct files at the root are shown as **Singles**.
- Eight rows per page in portrait, four in landscape (800×524), with Prev/Next
  and a `1 / 3` indicator. The last album folder is remembered across launches.
- Rows show the file name and size. There is no ID3 reader, so titles come from
  the file stem (`01_Intro.mp3` → "01 Intro") and are passed to the service as
  the title. Album names are derived from the album folder; the playing screen
  shows **Album**, **Folder**, and **Track N of M** in the open album.

## Audio session (firmware with MOS_CAP_AUDIO_SESSION)

The app uses the public session contract only when the capability bit,
`MOS_HAS_FIELD`, both `audio_play_session` and `audio_session_info`, and
non-NULL pointers are all present. `audio_restore_music` is optional. The
session is then the source of truth:

- Playback is started with `audio_play_session(path, title, MUSIC, 0)`; the
  accepted request is shown as **Starting** until a snapshot reports
  **Playing**, **Paused** or **Error**. The app never invents PLAYING.
- Leaving Music, going Home, switching apps or `mos_app_pause`/`mos_app_resume`
  only stops the app ticker; it never pauses or stops the service session.
  Playback continues in the background. Stop is sent only by the explicit
  **Stop** button.
- On relaunch or resume the app reads `audio_session_info` and attaches to the
  observed session instead of starting a duplicate track. A playing track is
  shown with its service-owned title, path, position, duration, route and
  volume; an ended or errored session is shown honestly. A paused session keeps
  the ticker running so shell-side resume/pause is observed.
- **Pause/Resume/Stop/±15 s/volume/route** call the public audio controls. A
  rejected call leaves the displayed state untouched and explains why; a
  successful seek/volume/route is read back from the snapshot.
- **Album queue** (firmware with `MOS_CAP_AUDIO_QUEUE`): the app requires the
  capability bit, `MOS_HAS_FIELD`, non-NULL `audio_queue_set`,
  `audio_queue_start`, `audio_queue_info`, `audio_next`, `audio_prev`, and the
  session capability. Opening a track from an open album sets the service-owned
  queue with every MP3 in that folder in library order (copied paths and
  file-stem titles) and starts the selected index with `audio_queue_start`.
  Next/Previous call `audio_next`/`audio_prev` when the active Music queue
  matches; queue info/snapshot drives the boundaries and enabled state.
  Boundary (`INVALID`), `BUSY` and observed `ERROR` results are shown honestly
  and never fake PLAYING. The service advances EOF (also while Music is closed)
  and the app does not poll for or compete with that advance.
- **Queue limits and fallback (honest):** the service queue is in-memory and
  holds at most **16 entries** per source (`MOS_AUDIO_QUEUE_MAX_ENTRIES`). An
  album with more than 16 tracks is **not truncated** into a partial queue:
  the app plays the selected track with a direct `audio_play_session`, says so
  in a toast and the player hint, and keeps the accepted open-album Prev/Next
  and in-app EOF behavior. A failed `audio_queue_set`/`audio_queue_start` also
  falls back to that direct path, clears the replaced queue best-effort and
  explains it. A direct single-track play (`audio_play_session`, e.g. Play after
  Stop) keeps its service semantics: it clears that source's queue. Queue
  entries are never persisted by the app; relaunch attaches to whatever the
  service still owns.
- **Another source** (Audiobook/Book, Voice in a future firmware) owns the
  session: Music shows the observed source/title/state and never starts fake
  Music controls. If the `MUSIC_REMEMBERED` flag is set, **Restore music** calls
  `audio_restore_music()`; restored user-pause and position are followed. With
  no restore hook the view says so instead of pretending.
- When the service is idle and neither Music nor remembered Music is active, the
  saved volume/route preferences are applied to the service once at launch;
  otherwise the service's current route/volume win and are copied back to
  settings.
- End of track on a queue host is service-owned: the decoder advances to the
  next owned entry (or ends the last one) without an app callback or poll, also
  while Music is closed; relaunch shows the observed entry or ENDED/IDLE
  session. On a direct-play fallback (album > 16 or failed queue set/start)
  and on a session host without `MOS_CAP_AUDIO_QUEUE`, while Music is open the
  2 s ticker still observes EOF and starts the next file in the open album
  (the 0.2.0 behavior). Prev/Next fall back to switching files in the open
  album whenever no matching owned queue is observed. The known
  start-offset seek race on restore remains documented below, not fixed.
- The ticker asks for `MOS_REFRESH_PARTIAL` only when the visible second,
  state, title, route or volume changed; view changes use `MOS_REFRESH_FULL`.

### Old/short hosts (honest fallback)

Without the session capability and both observe/play hooks, the app keeps the
0.1.0 path: `audio_play`, the legacy `audio_info` group, immediate local
"Playing" after an accepted legacy play, and the saved-position hand-off on
relaunch. A host with the session but no `MOS_CAP_AUDIO_QUEUE` (or any missing
queue hook/short table) keeps the accepted 0.2.0 session behavior: direct
`audio_play_session`, open-album Prev/Next and no queue calls. Background
continuation is not promised on old firmware (the older runtime may suspend or
stop audio when leaving the app). Every audio field is checked separately
(`MOS_CAP_AUDIO`, `MOS_HAS_FIELD`, non-NULL pointer), so a host with playback
but no seek/volume/route/status still runs; unsupported actions say so instead
of pretending.

## States

| state | what the app shows |
|---|---|
| no `MOS_CAP_AUDIO` | library still browses; banner "Audio unavailable – …"; opening a file explains why |
| audio hooks missing | same, with the specific reason (no audio service / API too old) |
| empty library | "No MP3 files" + the two folders to put files in + Refresh |
| unreadable folders | "Cannot read music" + Try again |
| file removed from the card | "File not found" before any audio call, with Try again / Next track |
| `audio_play` / `audio_play_session` rejects | "Cannot play" + the mapped reason; the last observed session is preserved |
| service snapshot STARTING | "Starting" + Pause; no fake PLAYING |
| service snapshot PLAYING / PAUSED | "Playing" / "Paused" + Pause/Resume |
| service snapshot ERROR | "Playback error" + the service-owned error text; a queue entry error names the entry/index; Try again / Next track |
| service snapshot ENDED | "Ended" with Play; on relaunch it does not auto-start |
| another source / remembered Music | session view naming the source/title/state; Restore music when available; no fake transport |
| legacy `audio_info` says ERROR | "Playback error" + Try again / Next track |
| queue start / next / prev accepted | observed Starting → Playing; queue index and boundary buttons follow the snapshot |
| queue boundary / busy / missing entry | a clear message or observed Error at the failed entry/index; no fake Playing and no silent skip |
| album > 16 or queue set/start failed | direct single-track fallback + toast/hint stating the 16-entry limit or failure; open-album Prev/Next |
| track ends while Music is open (fallback / no queue cap) | the next file in the open album starts (wrap-around); otherwise the app stops polling |
| pause/resume lifecycle | saved state is refreshed, the ticker stops/starts, playback is never stopped |

## E-ink and redraw policy

- **One redraw per user action.** New views (library, player, settings, error,
  session view, folder/page changes, track changes) use `MOS_REFRESH_FULL`.
- In-place changes (play/pause, volume, route, seek, settings selection,
  progress) use `MOS_REFRESH_PARTIAL`.
- While a session is active (or remembered/another source is observed), a
  background task sleeps 2 s, polls the service and repaints only when the
  displayed second, state, title, route or volume changed. It never ticks at
  1 Hz. On a legacy host the ticker only runs while playing and needs
  `audio_info`; without it the time reads `--:--`.
- The ticker stops in `mos_app_pause` so the runtime can unload the ELF; the
  service session is untouched.
- Layouts adapt to **684×1216** and **800×524**: landscape uses four library
  rows per page and a two-column now-playing plate (info left, transport and
  route/volume right). Every live button is at least 44 px in both directions
  and buttons do not overlap (covered by the host test at both sizes).

## Persistence (app settings)

| key | value |
|---|---|
| `mp3.track` | last played path (`user/music/…` or `music/…`) |
| `mp3.position` | last observed position, **seconds** |
| `mp3.volume` | 0–100 |
| `mp3.route` | `speaker` / `headphones` |
| `mp3.folder` | last library folder (root or album) |

The position is written on pause, stop, seek, track change, leaving the player
and app suspend — not every tick, to spare NVS. On a session host the live
session is authoritative; these values are the idle/fallback hand-off and are
updated from the service. On an old host the last track is restored paused with
its position; **Play** starts it and seeks to that point. On a session host,
launching with an active or remembered Music session attaches to the service
instead of overriding it with the saved track.

**Update/data preservation:** 0.1.0 → 0.2.0 → 0.3.0 keeps `mp3player` identity,
manifest id, entry, permissions, library roots, audio file formats and the five
settings keys above. Existing user/music folders and saved track/position remain
valid; session and queue support are additive and fall back on old firmware.
The queue itself is service-owned in-memory state, not an app setting: there
is no migration, queue persistence or file rewrite.

## Build and test

```sh
# host logic tests (no device, no IDF): 479 checks
bash apps/mp3player/test/run.sh

# full app checks, ELF, package (on Linux)
python3 mos/toolbox/check_app.py apps/mp3player --test
bash mos/sdk/build_app.sh -a apps/mp3player -W
python3 mos/tools/mospkg/mospkg.py pack apps/mp3player
python3 mos/tools/mospkg/mospkg.py install-check apps/mp3player/mp3player.mospkg
```

`tests/run.sh` is a one-line wrapper (for `check_app.py --test`) around
`test/run.sh`. The suite builds a fake card (`user/music`, `music/`, albums, 19-track
folder, unicode names, legacy `{"dir":true}` JSON), a legacy audio mock, a
service-session mock (STARTING acknowledgement, PLAYING/PAUSED/ERROR/ENDED,
Book + remembered Music, restore, failure injection, next/prev counters), an
owned-queue mock (set/start/info, copied paths/titles, next/prev boundaries and
BUSY, EOF advance, missing-entry ERROR retention, direct-play clearing), a
settings store that survives relaunch, geometry recording and a widget/canvas
recorder. The queue tests cover set/start/index, next/prev boundaries, queue
info enabled state, service EOF while the app is closed, relaunch attach,
missing-entry ERROR with honest index, >16 and failed set/start fallback,
old/short/missing-hook hosts and direct-play clearing at both layouts. It also
builds the app against `mos/sdk/host/mos_host.c`, which exercises the SDK's
matching session behaviour, and asserts that old/no-audio/partial tables load
and return 0.

### Simulator preview

Build the simulator once from the repo root (LVGL 9.5, e.g. from the firmware
tree on Linux):

```sh
cmake -S sim -B mos/sim/build \
    -DMOS_LVGL_DIR=$HOME/mos/os/managed_components/lvgl__lvgl
cmake --build mos/sim/build -j8 --target mos_sim

# fresh data + frames under /tmp, built app .so, seeded user/music/ albums
bash apps/mp3player/preview/run.sh
```

The flow renders `music-00.png` … `music-14.png` under
`/tmp/mp3player-sim/frames/` by default: root library, a played track
(Starting→Playing via the 2 s ticker), pause/resume, volume step, settings,
album folder, album track, queue Next/Prev and the >16-track fallback note.
The simulator advertises `MOS_CAP_AUDIO_QUEUE`; the app falls back when the
host does not. Override with `MOS_SIM`, `MOS_MUSIC_FRAMES`, `MOS_MUSIC_DATA` or
`MOS_MUSIC_SO`.

## ABI gaps / remaining work

1. **Queue bounds / persistence are service policy.** The queue is in-memory
   and capped at 16 entries per source; albums larger than 16 use the direct
   single-track fallback, and no queue survives a device restart. A larger queue
   or a persisted one would need a shared service/ABI change, not app state.
   Any other source's queue and shell-side queue controls are observed through
   the public snapshot only.
2. **No metadata probe.** There is no way to read ID3 title/artist or duration
   without starting playback. The library cannot show real titles or lengths,
   and titles are the file stem or the service's title.
3. **No start-offset flag.** Restoring a saved position for a new play still
   uses `audio_play_session` followed by `audio_seek_ms`; `restore_music` covers
   remembered Music only. A `MOS_AUDIO_START_MS` flag or `audio_play_at(ms)`
   would remove the brief blip and the seek race on legacy paths.
4. **No UI-thread timer or tick primitive.** ABI 2 has `task_spawn`/`sleep_ms`
   but no way to schedule a callback on the UI thread. The 2 s progress poll is
   a task that calls widget setters directly (the timer app does the same);
   the ABI comment does not formally sanction that. A `ui_timer_after(ms)` or app
   `mos_app_tick()` export would remove the risk.
5. **No preflight for the `audio` permission.** The app learns about a denial
   only when a play call returns `MOS_ERR_DENIED`, so the banner cannot say
   "permission denied" until the first attempt.
6. **`dir_list` buffer contract is vague.** The app uses an 8 KB static buffer
   and treats a negative return as unreadable; a documented truncation result
   (instead of a possible negative length) would make large folders safer.
7. **No per-widget repaint.** `display_refresh(PARTIAL)` is a panel hint; a
   label-only update still involves the host's whole dirty region.
8. **Task slots are not reaped on suspend.** The runtime (8 slots) reaps app
   tasks on close, but a call/standby only pauses. The app stops its ticker in
   `mos_app_pause` and restarts it on resume, which consumes a slot each time;
   the app caps at eight spawns and then falls back to action-only progress
   updates. A reusable UI timer would fix both this and gap 4.
9. **No close/suspend reason.** `mos_app_pause` cannot distinguish standby, a
   call overlay and app close. The session contract now makes close safe: the
   app never stops/pauses audio from that hook. Old hosts still have no way to
   know, so their background behaviour remains a saved-position hand-off.

Checked against the runtime (already handled; listed so consumers do not
re-report them): `mos_abi.c` maps ABI route 0/1 to chip mode 1/2
and back, resolves app-relative / `user/…` / `shared/…` paths for audio calls
and keeps `audio_info.track` as a bounded copy. Session snapshots are owned,
versioned, size-checked with output untouched on error; the app zeroes the
struct and fills `struct_size`/`version` before every call.

## Device test plan (not run here)

No hardware was touched. On the Metalio E-ink 4 Plus with a firmware that
publishes `MOS_CAP_AUDIO_SESSION`:

1. Install `mp3player.mospkg` 0.3.0 from SD and launch from Home. Verify the
   library and album folders; play a root track (Album `Singles`) and an album
   track (Album = folder name, Folder and Track N of M shown).
2. **Background:** start a track, leave for mReader/Notes or press HOME. Confirm
   audio keeps playing and the shell now-playing shows source MUSIC, title,
   position and state. Return to Music and confirm it attaches to the same
   session without restarting; check Play/Pause/seek/volume/route act on it.
3. **Relaunch:** start playing, close/unload Music, relaunch. Verify the active
   session is attached (title/path/position from the service) and no duplicate
   stream starts. Repeat while paused and while another source is remembered.
4. **Another source:** start an Audiobook (or other session source) while Music
   plays; confirm Music shows the other source and "Music remembered", then
   **Restore music** returns to the remembered track at its position/route/
   volume (user-paused remembered state stays paused). With a firmware that has
   no `audio_restore_music`, confirm the unsupported message.
5. **Controls:** pause/resume/stop, ±15 s, volume 0/5/50/100, Speaker ↔
   Headphones. Confirm the service snapshot, UI and persisted values follow;
   verify failed calls (BUSY during interruption, missing file) preserve the
   displayed state and toast the reason.
6. **Call/ring:** with music playing, inject a call/ring overlay; confirm Music
   observes PAUSED/INTERRUPTED and the shell resumes only when allowed. Confirm
   lifecycle pause/resume does not stop the session.
7. **Stop:** press Stop explicitly; verify the service session ends, the UI is
   Stopped and the ticker stops. Confirm no other path (Home, app switch,
   pause/resume) stopped the session.
8. **End of track / queue:** with a queue-capable firmware and an album ≤ 16
   tracks, start a track, close Music (Home/switch/unload) and let it end:
   confirm the service advances to the next album entry (and relaunch shows the
   new track/index) without Music polling; press Next/Prev on the player and in
   the shell to confirm the same queue/index and honest disabled boundaries;
   remove/corrupt an unselected queued file and confirm observed ERROR naming
   `Queue entry N of M` while the index stays on the failed entry. For a
   19-track album confirm the toast/hint says the 16-entry limit, only the
   selected track plays in the background, and open-album Prev/Next/EOF fallback
   works while Music is open. Press Stop then Play and confirm direct play
   clears that source's queue (Prev/Next fall back to the album).
9. **Errors:** remove the SD card mid-library (error view), delete the playing
   file then press Next (File not found), and use a truncated MP3 (service
   error text, Try again / Next track). Confirm no fake PLAYING.
10. **Old host:** install the same 0.3.0 package on firmware without the session
    capability, and on firmware with the session but without the queue
    capability; confirm library/play/pause/seek/volume/route work, the app uses
    the accepted old path (`audio_play`/`audio_info` or direct
    `audio_play_session`), Prev/Next stay in the open album, and background
    continuation/queue is not claimed.
11. **E-ink:** over 60 s of playback count refreshes: no more than ~30 partials
    and no full refresh until a view change; no per-second flicker or ghosting
    that makes the hairline unreadable.
12. **Layouts:** check 684×1216 portrait and 800×524 landscape for library rows,
    album folder, now playing (two-column), settings, error and the remembered
    session view; all buttons must remain reachable and non-overlapping.
13. **Persistence:** play to 1:30, press Pause, power off, relaunch; with an
    idle/old session the player offers the saved track paused at 1:30. Verify
    the last album, route and volume survive.

## v1 limits

- MP3 only (the service decodes MP3), no user playlists, shuffle or repeat.
  The automatic queue is the open album, capped at 16 service-owned entries.
- No ID3 tags, cover art, or search.
- One folder level; no file management, rename or delete.
- No persistent queue: the service queue is in-memory and survives app
  close/relaunch/another source, not a device restart. Albums > 16 tracks fall
  back to direct single-track play with a note; the app never polls an unloaded
  Music instance or advances EOF itself for an owned queue.
- Background playback, queue advance and shell now-playing control need the
  service-owned session/queue (new firmware); old hosts fall back to the
  saved-position hand-off and open-album Prev/Next.
- No hardware route/volume/interruption/queue verification was performed here.

## Licenses

The app code is original and follows the repository's MIT license. The icon is
generated by `tools/mkicon.py`; no third-party fonts, audio, artwork or datasets
are bundled. MP3 decoding is provided by the firmware's audio service, not by
this package.
