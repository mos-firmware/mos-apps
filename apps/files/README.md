# Files (mOS ABI 2, v0.2.0)

Archive/card-catalogue browser with a location header, type stamps
(`DIR/TXT/NOTE/BOOK/AUDIO/VOICE/JSON/CARD/DATA/PDF/FILE`), calm list rows,
thumb-sized 1-bit controls and a calm text reading page.

## Roots and permissions

- **`user:/`** — public shared user area (`user-read`, `user-write`). Browsing
  lists `user/...`, skips hidden `.*`, owned `*.tmp`/`*.part`/`.mosrep.*`
  artifacts and malformed names, and reports skipped counts. If the root is
  missing on a simulator/first-run fixture the app may call `dir_create("user")`
  once; real firmware creates `user/` in the runtime.
- **`shared:/`** — read-only library (`shared-storage`). There is still no
  `shared_list` ABI; the library panel opens a typed relative path through
  `shared_read_at` (first 4 KB plus Load more in 4 KB chunks). Mutation
  callbacks are refused while in library mode.
- No app-private data root in v1 and no automatic migration/deletion of
  existing Files private data. No cross-app imports or private host includes.

## Opening files

- Plain text/generic files open the in-app reading page (`text_wrap`, bounded
  12 KB preview, Max 256 wrapped lines; left/right canvas halves or `< Prev` /
  `Next >`; outside-page and non-UP touches ignored). Binary/control data shows
  a "Binary file" notice, never raw bytes.
- `.md` submits typed `MOS_INTENT_OPEN_PATH`; `.epub` and `user/books/*.txt`
  submit `MOS_INTENT_OPEN_BOOK` (`chapter_index=-1`); `.mp3`/`.wav` submit
  `MOS_INTENT_OPEN_FILE`. Payloads are zeroed stack structs copied by the host;
  only a matching `request_id`/action completion is accepted. A queued/pending
  request is not reported as success; status names the path and asks for
  Refresh. Refresh or `mos_app_resume` polls.
- Unavailable/denied/unsupported/failed completions fall back to the internal
  text page for notes/`.txt` books, or explicit "No handler available for
  user:/..." status for epub/audio while retaining the browser location.
- Missing `MOS_CAP_INTENTS`, missing `intent_submit/status` fields or NULL hooks
  fall back to the internal text page (text) or explicit unsupported status.

## Mutations (user/ only, confirmation required)

- Manage -> select item -> actions card Rename / Move / Delete; New folder in
  the toolbar. Every mutation shows a Confirm screen with the exact action and
  full `user:/...` source/destination path; Cancel performs zero IO.
- New folder uses public `dir_create("user/<dir>/<name>")`. Rename/move use
  `file_rename("user/...","user/...")`; delete uses `file_remove("user/...")`.
- All paths are validated segment-by-segment: relative `user/` only, <=200
  bytes, valid UTF-8, no `.`/`..`/empty segments, no absolute/private/sd roots,
  backslash, colon, forbidden punctuation or control bytes; hidden/temp names
  rejected. Source and destination are both re-checked before the call.
- Existing destinations (exact or ASCII case-insensitive) are refused after
  listing the real destination folder; the host safe-replace `file_rename` is
  deliberately not used to clobber. SDK `file_rename` has **no conditional
  no-overwrite/fsync guarantee**, so races with another writer and power loss
  are not claimed safe; on IO/denied failure originals are kept and reported.
- Folders can be browsed/created but not renamed/moved/deleted (no recursive
  delete).

## States

Missing `MOS_CAP_STORAGE` -> "Storage is not available on this device.";
`dir_list` IO -> SD missing; `MOS_ERR_NOMEM`/oversized JSON -> folder too large;
`MOS_ERR_DENIED` -> explicit permission denied (shared library still usable);
empty listing -> "Empty folder." or with skipped warning. Short `file_read`
errors show the partial preview plus "Read error - preview may be incomplete."
`Close` calls `exit(0)`. No app-private saved state: relaunch starts at `user:/`.

## Files

| file | purpose |
|---|---|
| `app.c` | archive UI, callbacks, intents, confirmed mutations |
| `files_core.c/.h` | dir_list JSON, sizes, binary check, containment, stamps, breadcrumb/ellipsize, page hit, open routes |
| `tests/test_files.c` | baseline 97-check host suite (retargeted to `user/` root + stamps/mode label) |
| `tests/test_files_archive.c` | P2-02 companion suite (containment, callbacks, intents, mutations/cancel/failures, shared read-only, short API, portrait+landscape) |
| `tests/run.sh` | compiles and runs both host suites |
| `preview/` | simulator seed + `flow.script` (684x1216) and `flow-landscape.script` (800x524) |

### Baseline 97-check retarget note

Locked P2-02 moves Files from app-private data to public `user/`; only root/
path/UI fixture expectations changed: fixture paths now `user/...`, viewer path
`user/a.txt`, mode button back is `User files`, and row text includes type
stamps (`notes/   [DIR]`, `a.txt   [TXT]   11 B`). The empty-area list click
regression, all core assertions and all failure/navigation assertions remain
(check count unchanged at 97).

## Build and test

```sh
python mos/toolbox/check_app.py apps/files
bash mos/sdk/build_app.sh -a apps/files -W
python mos/tools/mospkg/mospkg.py pack apps/files
python mos/tools/mospkg/mospkg.py install-check apps/files/files.mospkg
sh apps/files/tests/run.sh
```

Simulator preview (no device access; see `preview/README.md` for seed copy):

```sh
mos/sim/build/mos_sim --app /tmp/files_app.so --app-id files --data /tmp/files-sim-data \
    --script apps/files/preview/flow.script --out /tmp/files-sim-frames --prefix files
mos/sim/build/mos_sim --app /tmp/files_app.so --app-id files --data /tmp/files-sim-data \
    --script apps/files/preview/flow-landscape.script --out /tmp/files-sim-frames \
    --prefix files-land --size 800x524
```

## ABI notes / gaps

- Library listing still has no `shared_list`; library browsing is typed-path
  read-only. A read-only shared listing API would unblock full library browsing.
- `file_remove` cannot remove directories; no public `dir_remove`. No public
  file-exists/stat API; collision checks list the destination folder (not a
  race-free conditional rename).
- No localtime/audio playback/public request-queue cancel in this app's read/
  browse baseline; audio/book handler availability is explicit fallback only.
- Names >71 bytes or containing `"` / control bytes are skipped with warning.
- Simulator preview uses app-local fixture paths (`<data>/files/user/...`), not
  the real firmware `user/` runtime path resolution/permission enforcement.

## Device test plan

1. Flash/install on Linux build; open Files; confirm `user:/` lists existing
   shared files (notes/books/music/voicenotes) and skips `.tmp`/hidden artifacts.
2. Open a `.txt` note (reading page, page turns left/right, Back), then a `.md`
   note: verify either Notes intent opens or explicit pending/unavailable text
   fallback appears without claiming success; Back restores the same folder.
3. Open `.epub`/`.mp3` without handlers installed: explicit no-handler status
   with path; browser location retained. Open with handlers installed: verify
   actual handler receives the typed path/chapter payload.
4. New folder, rename, move, delete with Confirm and Cancel on hardware; verify
   Cancel makes no change, existing destination refused, folder delete refused,
   permission/no-SD errors preserve originals, UTF-8/long names and thumb touch
   targets; Close and relaunch; check ghosting/1-bit page redraws.
5. Confirm physical SD/power-loss/race behavior is a release gate outside the
   host mock (no fsync/no-overwrite guarantee from current SDK file_rename).

## Licenses

No bundled third-party data or fonts; app source is part of mOS. Preview seed
text is synthetic and owned by this project.
