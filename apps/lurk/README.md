# Lurk

Mos app `lurk` (ABI 2). Independent first-party catalog app: a finite,
text-only, logged-out reader for public Reddit threads.

## What it does

- Maintains a local list of subreddits (up to 8), each with an optional age
  window override and post cap override over a global default.
- Fetches public JSON text posts only (link, image, gallery and poll posts are
  excluded), filters by each subreddit's age window and cap, and keeps a finite
  unread feed newest first. No login, credentials, cookies, posting, voting,
  saving, media or background polling.
- Opens a post as a cached thread snapshot: the first open fetches and saves
  the snapshot; later opens show the cache with its last-updated time and never
  auto-refresh. **Update** is an explicit thread action that refetches the post
  and comments, keeps the closest anchor comment, and marks newly seen comment
  IDs with `NEW`.
- Caps thread snapshots at 200 comments and reply depth 8, keeps comments in
  API order, caps visual indentation at depth 4, and shows a truncation note for
  the cap, depth limit or unexpanded `more` nodes. Media inside text or comments
  is left as plain text; Markdown is not rendered.
- Defaults to **Pages**; Settings offers a finite **Scroll** mode over the same
  snapshot. Page turns and scroll steps are deliberate and bounded; there is no
  automatic loading on scroll.
- **Mark read** is explicit. Its global default is **Delete and move on**:
  remembers the post ID as dismissed and removes the local snapshot and reading
  position. Every confirmation offers the per-post **Keep following** override,
  which moves the thread to **Kept** and keeps its snapshot for later explicit
  Update. Kept threads can still be deleted later.
- Settings: reading mode, after-read default, default age window
  (24 h / 3 d / 7 d / 30 d), default post cap (10 / 25 / 50), optional feed
  refresh interval checked only on app open (Manual default / 15 min / 1 hour),
  JSON source URL, add subreddit (text input), and per-subreddit editor (age
  override, cap override, remove). Dismissed IDs are retained for 45 days
  (longer than the largest 30-day window) so raising an age window does not
  bring dismissed posts back.
- Offline, HTTP error, rate-limit (HTTP 429) and malformed-response paths keep
  the existing cache and show a status message. Corrupt saved state, feed or
  thread files are ignored in memory and left on disk until a later successful
  atomic save replaces them.
- Always has on-screen Back/Close (and Back returns Home-safe root Feed on the
  root path); Close saves reading position and calls the host exit. Home/relaunch
  loads state, feed cache, kept/dismissed lists and thread reading positions.

## Replaceable public JSON fetch layer

`lurk_model.h` defines `lurk_fetcher_t` / `lurk_fetch_set()` around a public
read-only GET JSON contract. The default implementation sends only
`User-Agent: lurk/0.1 (mOS read-only reader)` and `Accept: application/json`,
uses `http_request_ex` when the ABI 2.1 field and `MOS_CAP_NET` are available,
otherwise falls back to `http_request`; no login or account data is used.
`source` (Settings → JSON source, or `source` in `lurk_state.dat`) defaults to
`https://www.reddit.com` and is validated as `https://` without credentials,
query or fragment, so a personal local/public JSON helper can replace the
default host without changing app code. A custom build can replace the fetcher
table directly in the build; tests swap the SDK HTTP mock. Independent Lurk
branding and Reddit developer/API terms review remain required before
distribution.

## Limits / not implemented

- Bounded memory and file sizes (documented in `lurk_types.h`): 8 subreddits,
  64 cached feed items, 16 kept threads, 256 dismissed IDs, 16 reading
  positions; post body 2560 bytes, feed body 768 bytes, comment body 640 bytes,
  title 160 bytes; response buffer 288 KiB; line buffer 8 KiB. Text over a cap
  is truncated at a UTF-8 boundary. A response over 288 KiB reports "response
  too large" instead of parsing partially.
- Comments behind `more` nodes are never expanded; snapshots have no
  pagination beyond their cap. No media/gallery/poll rendering, no Markdown
  rendering, no voting/reply/login, no background refresh or notifications.
- Opening a feed post or a kept thread fetches only if no valid local snapshot
  exists; otherwise it shows the cached snapshot until explicit Update.
- `mos_app_pause` flushes the reading position/state; there is no separate
  shutdown callback in ABI 2, so the on-screen Close button (and the shell
  tearing down widgets on leave) is the normal release path. No tasks, timers
  or callbacks are spawned; fonts are freed in Close.

## ABI gaps found

- None blocking this app. App-scoped `file_open` returns `NULL` for both
  missing and denied files, so Lurk treats both as empty/default state and
  handles save failures when writing. A future error-code field is not needed
  for correctness.
- No optional on-exit hook before host teardown; the app saves on every state
  change and on Close/pause.

## Independent verification

On Linux from the mOS repo root (run on Linux; the author did not run them):

```sh
set -e
test -f apps/lurk/tests/run.sh
python3 mos/toolbox/check_app.py apps/lurk --test
sh apps/lurk/tests/lurk_suite.sh                 # companion suite (this file is new)
bash mos/sdk/build_app.sh -a apps/lurk -W
python3 mos/tools/mospkg/mospkg.py pack apps/lurk
python3 mos/tools/mospkg/mospkg.py install-check apps/lurk/lurk.mospkg
```

The frozen `tests/run.sh` is a launch smoke test and only compiles `app.c` plus
`mos/sdk/host/mos_host.c`; implementation lives in `app.c` and header-only local
modules included by it, so that runner still links unchanged.
`tests/lurk_suite.sh` compiles `app.c` with `tests/lurk_suite.c` and exercises
direct parser checks (text-only filtering, poll exclusion, escaping, 200-comment
cap, depth-8 cap, `more` truncation, new-comment flags) plus in-memory mock-host
flows: fresh launch, add/invalid/duplicate subreddit input, feed update/filter/
offline/rate-limit/bad JSON, custom HTTPS source validation and use, cached
thread open without auto fetch, Pages paging, Scroll movement, explicit Update
with new flags and anchor, update failure keeping the snapshot, default
Delete/Kept override flows and persisted dismissal, corrupt/missing/denied/
write/rename failure behavior, fallback `http_request`, and absence of the
optional `display_refresh` field.

Simulator preview (actual `tap`/`text` input, both orientations):

```sh
mos/sim/run.sh home
sh apps/lurk/preview/run.sh portrait    # 684x1216 + preview/flow.script
sh apps/lurk/preview/run.sh landscape   # 800x524 + preview/flow-landscape.script
```

`preview/fixtures/` seeds a saved state/feed/thread cache under
`<sim-data>/lurk/` because the simulator has no network; the scripts exercise
Pages, offline Update, Settings mode switch, Scroll, Mark read Keep/Delete,
Kept list, cached thread reopen, text input add-subreddit, Back and Close.
See `preview/README.md` for manual commands and coordinates.

## Device test plan

1. Install `lurk.mospkg`, open Lurk from Home, verify fresh state and
   Settings → Add subreddit with the on-screen keyboard; verify an invalid name,
   duplicate and full list are rejected clearly.
2. Add a real subreddit (e.g. a small text-heavy one), press Update; verify
   text posts only appear newest first within the chosen age/cap, and a
   non-text/poll post is absent. Watch shell log for the GET URL and no login
   headers; verify no credentials are stored anywhere.
3. Open a post; confirm the first open fetches and saves the snapshot, then
   Back/reopen shows the cached time without a network request. In the thread
   verify metadata (subreddit, author, age, score, comment count), API order,
   depth-4 indent cap, 200/8 truncation note on a large thread, and Page turns.
4. Switch Settings → Reading mode to Scroll; reopen that post and verify Up/Down
   moves within the finite snapshot and stops at the ends with no auto-load.
5. Turn off Wi-Fi/data (or point JSON source at an unreachable HTTPS host) and
   press thread Update and feed Update; verify clear offline/error status and
   that the cached snapshot/feed stays intact. Restore network.
6. Press thread Update after comments change; verify new comments show `NEW`,
   removed/edited comments reflect the fetch, and the view stays near the
   comment being read. Trigger a rate-limit/HTTP error if possible and verify
   cache retention.
7. Mark a post read with Delete (default): verify it leaves the feed, the
   snapshot file is gone, and a feed Update does not re-add it; raise the age
   window and re-check. Mark another post Keep following: verify Kept list,
   cached reopen offline, explicit Update, and later deletion.
8. Return Home, open another app, relaunch Lurk; verify subscriptions, settings,
   kept/dismissed IDs, feed cache and reading position survive (including after
   a full cleanup/relaunch). Verify Back returns through Settings/Kept/Thread to
   Feed and Close leaves the app cleanly; repackage/update only Lurk and verify
   saved data survives. Keep a known-good package for rollback.
9. Check 1-bit rendering/ghosting and refresh counts on device: one coalesced
   canvas commit per page turn, no animation loops, page/scroll refresh modes
   match deliberate navigation.

## Licenses / attribution

- App code, fixtures and previews: Mos project (original work for this task).
- No bundled third-party datasets or fonts. Public JSON is fetched only on the
  user's explicit action from the configured HTTPS source; Lurk is independent
  and not affiliated with or endorsed by Reddit. Review Reddit developer/API
  terms and branding before distributing a build.
