# Read later (Editorial queue)

An optional-catalog reading queue for mOS. Save an article on a computer, copy
the file onto the device, and it waits there as a calm article card. You read
it once, press **Done**, and the file moves to `archive/`, where the Done tab
shows it as a quiet ledger. No feed, no recommendations, no infinite scroll,
and nothing on the device needs the network.

The article file format, inbox semantics, parser, queue ordering, reader
pagination and saved positions are unchanged from 0.1.0. The 0.2.0 identity
pass is the Editorial queue composition: article cards with source, saved
date and reading-time/size stamps, clear Unread and Done states, and a
restrained archive/list rhythm.

```
app.c              screens: Unread cards, Done ledger, reader (canvas), how-to
rl_text.c/.h       header parse, entity decode, body clean-up, words, dates, sizes
rl_queue.c/.h      inbox/archive scan (dir_list JSON), newest-first sort, done/delete
rl_page.c/.h       text_wrap layout + internal fallback wrapper, page map
rl_state.c/.h      per-article byte position in state/positions.txt
preview/           synthetic seed, portrait/landscape scripts, frames notes
inbox/.gitkeep     the folder the app scans (app-relative `inbox/`)
tests/run.sh       check_app.py --test wrapper for the full host suite
test/host_drive.c  scripted host: FS, metrics, cards, taps, keys, dialogs, 263 checks
test/run.sh        builds and runs host_drive.c
tools/mkicon.py    regenerates icon.png (1-bit, no PIL)
```

Built on Linux: **26 036 B** ELF, **17 988 B** `.mospkg` (see Build).

`mos/tools/send-to-mos/` (next to the other tools) is the other half: a Python CLI
that turns a URL or a local file into the `.txt` format this app reads.

## Screens and state

- **Unread** — newest first by `saved:` epoch, then file name. Each card is a
  1 px-bordered tile with an inverted `UNREAD` state, a source/date kicker, the
  clipped title, and `~N min read` plus size. The header counts the queue and
  the `Unread` / `Done` tabs switch views. If a queue needs more than one card
  page (always on a small landscape drawable area), explicit `Newer` / `Older`
  controls show `Page N of M`.
- **Done** — the read-only `archive/` ledger: title, date and `done` per row in
  the standard list widget. Tapping a row explains that the file is in
  `archive/`. Archive files are never deleted or rewritten by this view.
- **Reader** — paginated plain text with real font metrics and a saved byte
  position; Back, Done and Delete are unchanged, including the delete confirm.
- **How to send** — exact inbox path and article format. Labels stay in the
  same English wording on the default `en-US` host and every action has a
  visible text label (no icon-only controls).

## File format

```
The Quiet Web
source: https://example.com/quiet-web
saved: 1797300000

First paragraph. Blank lines separate paragraphs.
```

Line 1 is the title. Then optional `source:`, `saved:` (unix seconds), `date:`,
`author:` and `words:` lines. The first ordinary line starts the article. The
reader decodes entities and treats `<br>` / `<p>` as line breaks; it does not
render HTML.

Newest first is the `saved:` epoch, then the file name descending. `send.py`
prefixes names with a UTC timestamp, so files without a `saved:` line still
sort newest first.

## Build and test

```sh
# host logic + cards/states/archive/geometry suite (no device, no IDF):
# 263 checks over a real in-memory FS, real widget and canvas callbacks
bash apps/readlater/tests/run.sh      # wrapper for the full suite
bash apps/readlater/test/run.sh       # original entry point, same checks

# check_app runs this repo's SDK as MOS_SDK and the tests/ wrapper
MOS_SDK=$PWD/sdk python3 mos/toolbox/check_app.py apps/readlater --test

# the SDK's minimal call-logging harness must also load it cleanly
cc -I mos/sdk/include mos/sdk/host/mos_host.c apps/readlater/app.c apps/readlater/rl_*.c -o /tmp/rl_host
/tmp/rl_host

# device ELF and package (on Linux; ESP-IDF RISC-V toolchain)
bash mos/sdk/build_app.sh -a apps/readlater -W
python3 mos/tools/mospkg/mospkg.py pack apps/readlater
python3 mos/tools/mospkg/mospkg.py install-check apps/readlater/readlater.mospkg
```

All checks are asserted; nothing is skipped. The suite keeps the original
parser/storage/reader checks and adds real widget/callback coverage for card
stamps, Unread→Done, the archive ledger, relaunch persistence, tap targets,
error/empty states and both drawable geometries (684x1216 and 800x480 under an
800x524 screen). Seeded simulator flows and their exact commands are in
[`preview/README.md`](preview/README.md).

## How the reader works

`text_wrap` is asked for the full line table once per open (`RL_MAX_LINES`),
then pages are ranges of lines. A turn re-reads only that page's lines and does
one `canvas_commit`. If a host has no usable `text_wrap`, an internal greedy
wrapper (measured average character width, breaks at spaces) keeps the reader
usable. Positions are stored as **byte offsets**, so a font or screen change
does not scramble them.

The queue reads only each file's header plus its first 4 KB, counts words there
and scales by the file size; cards show that as `~N min read`. Opening the
article counts the whole text exactly, so the reader's meta line has no tilde.
That keeps a 30-article queue a fast scan instead of a full-file read on every
refresh.

Refresh policy: `FULL` on a new view, `FAST` on a page turn, `CLEAN` every ten
turns. The queue uses no canvas and no timers; each widget view requests one
refresh before presenting. E-ink is 1-bit, coalesced and static.

`rl_queue_load_dir()` is an app-local extension used only by the Done ledger;
`rl_queue_load()` keeps its existing `inbox/` behaviour and signature.

## Getting articles onto the device

`send.py` writes the file; copy it into the app's inbox folder:

```
metalio/e-ink/apps/readlater/data/inbox/
```

(The app itself only ever uses the relative path `inbox/`. The How-to screen
shows both.)

## Update, data preservation and rollback

- An update replaces the app package only. `inbox/`, `archive/` and
  `state/positions.txt` live under the app data folder and are never touched by
  install/update; the file format and ordering are unchanged from 0.1.0.
- Reading positions are written through `positions.tmp` + rename; Done removes
  the moved article's line, and Delete removes the file's line. Archive files
  keep their exact bytes because Done moves the file (or copy+remove when the
  host cannot rename).
- To roll back, keep the known-good 0.1.0 `readlater.mospkg` and install it;
  it reads the same inbox/archive/state layout. Remove only files you created if
  you need a clean card; the app never migrates or deletes user data.
- No permissions, intents, settings keys or shared ABI fields were added or
  changed. `manifest.json` keeps id, entry, permissions and assets and moves to
  version 0.2.0.

## Not in v1

- Fetching a URL from the device (`http_request_ex`): the queue is offline by
  design and a typed URL is the one place it would need TLS, a CA bundle and a
  working DNS path. Left for a later round if the net layer proves stable.
- Deleting or opening from `archive/` in this app (use Files or a card reader to
  remove; the ledger explains the state). Archive listing is read-only.
- EPUB/PDF; this is a plain-text inbox on purpose.
- Chinese UI chrome: the app follows the article format and existing English
  labels; manifest name/description carry the Chinese catalog labels.

## Device test plan (deferred; not yet run)

1. Fresh install of the 0.2.0 package, launch, confirm Unread cards and cards
   with several unread files; check text is legible and the `UNREAD` badge is
   not clipped on the panel.
2. Tap a card, turn pages with keys and side taps, Back, reopen: position
   restores. Confirm FAST/CLEAN refresh modes and no ghosting or timer redraw.
3. Press Done; confirm the file is in `archive/` and its position entry is
   gone. Open the Done tab and confirm the ledger row and toast; return to Unread.
4. Exercise Delete + cancel on the reader, an unreadable/corrupt file, an empty
   inbox and a missing SD/inbox error state. Confirm Home/Back and relaunch.
5. Rotate/reprovision the landscape drawable area if available; confirm cards,
   pager and footer do not clip. Keep a 0.1.0 package for rollback.

## Licenses

The Read later app source is MIT-licensed mOS first-party code (see the
repository `LICENSE`). The preview seed articles are original synthetic text
written for this app; no device data, third-party articles, fonts or artwork
are bundled. `icon.png` is generated by `tools/mkicon.py` and is 1-bit.
