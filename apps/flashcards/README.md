# Flashcards (Mos ABI 2)

Spaced repetition for reading retention: a deck in app storage, a daily due
queue, and four honest grades. Offline, 1-bit, no feeds, no timers, no streaks
theatre beyond a small number in Statistics.

The card is the interface: **front → Show answer → Again / Hard / Good / Easy**.
New cards enter up to a daily cap (10 / 20 / 30, default 20). Everything else
(import, export, stats, editing) is one tap from the home screen.

## Files

| file | purpose |
|---|---|
| `app.c` | screens, canvas card-stack plates/progress rails, editor deck chips, review queue, daily counters, layout |
| `fc_types.h` | card model, limits, import/load result structs |
| `fc_sched.c/.h` | the scheduler (pure, no host calls) |
| `fc_store.c/.h` | JSON-lines deck, atomic save, TSV import/export, dir listing |
| `fc_text.c/.h` | string/number/date helpers, user-text escapes |
| `tests/host_drive.c` | frozen scripted host test: import, review, grading, cap, corrupt file, export, layout |
| `tests/run.sh` | frozen runner for the existing host test |
| `tests/companion_host_drive.c` | additional host coverage: plates/rails, preview coordinates, 800x524 bounds, multiline fallback, chips, failure/full/relaunch storage |
| `tests/run_companion.sh` | builds and runs the companion host test |
| `tests/capture_host_drive.c` | Reader capture intent coverage: ABI/cap/hook fallbacks, prefill, editable front/back, decks, duplicates, cancel/save/relaunch/review, malformed/over-limit/unsupported/storage errors, write/short-write/rename rollback and finish ordering/denial |
| `tests/store_file_fault_test.c` | real-file store test: actual `cards.jsonl` bytes preserved on forced short-write and rename failure, and atomic replacement check |
| `tests/run_capture.sh` | builds and runs both capture/store fault host tests |
| `preview/flow.script` | simulator input flow for the 684x1216 portrait panel (creates cards through the real editor, reviews, stats, list) |
| `preview/flow-landscape.script` | separate simulator input flow for the 800x524 compact landscape panel |
| `preview/flow-capture.script` / `flow-capture-landscape.script` | deterministic Reader capture preview flows for portrait/landscape |
| `preview/capture_intent_shim.c` | preview-only ABI wrapper supplying one mocked pending `create-flashcard-draft` request (not packaged) |
| `preview/run_capture_preview.sh` | builds the preview shim and runs both capture flows in the desktop simulator |
| `tools/make_icon.py` | regenerates the 90×90 1-bit icon (stdlib only) |
| `manifest.json` | package manifest (`id: flashcards`) |

## Build, test, package (on Linux)

```sh
mos/sdk/build_app.sh -a apps/flashcards -o apps/flashcards/flashcards.elf -W
sh apps/flashcards/tests/run.sh
sh apps/flashcards/tests/run_companion.sh
sh apps/flashcards/tests/run_capture.sh
cc -I mos/sdk/include mos/sdk/host/mos_host.c apps/flashcards/app.c \
   apps/flashcards/fc_text.c apps/flashcards/fc_sched.c apps/flashcards/fc_store.c \
   -o /tmp/mos_host_fc && /tmp/mos_host_fc
python3 mos/tools/mospkg/mospkg.py pack apps/flashcards
python3 mos/tools/mospkg/mospkg.py install-check apps/flashcards/flashcards.mospkg
```

Last recorded baseline before this visual pass (2026-12-14): ELF **25,788 B**,
package **16,043 B**, host test **184 checks, all pass**, `install-check` ok,
stock `mos_host` exits 0. The only imports are `memcpy` and the four 64-bit
helpers (`__divdi3`, `__moddi3`, `__udivdi3`, `__umoddi3`), all in the runtime's
export list. This pass was not built or run in the delegated worker
environment; the maintainer records the new sizes and check counts.

### Simulator preview

The scripts drive real taps/typing through the public ABI at the panel sizes.
`--size` is the full screen including the simulator's 44 px status bar, so the
app drawable area is 684x1172 for the 684x1216 run and 800x480 for the 800x524
run; the script taps are screen coordinates (layout y + 44), and the companion
host test asserts those same centers. Use a fresh data directory for each run
so the empty state and deck creation match the script:

```sh
cc -shared -fPIC -O1 -I mos/sdk/include apps/flashcards/app.c \
   apps/flashcards/fc_text.c apps/flashcards/fc_sched.c apps/flashcards/fc_store.c \
   -o /tmp/flashcards.so
mos/sim/build/mos_sim --app /tmp/flashcards.so --app-id flashcards \
   --data /tmp/fc-portrait-data --size 684x1216 \
   --script apps/flashcards/preview/flow.script --out /tmp/fc-frames
mos/sim/build/mos_sim --app /tmp/flashcards.so --app-id flashcards \
   --data /tmp/fc-land-data --size 800x524 \
   --script apps/flashcards/preview/flow-landscape.script --out /tmp/fc-frames
```

The desktop simulator does not implement ABI 2.2 `text_area_ex`, so its editor
uses the single-line `\n` escape fallback; on a host with `text_area_ex` the
back field becomes multiline with a "Line breaks allowed" hint. Screenshots
written: `fc-portrait-00-empty` … `fc-portrait-12-home-end` and
`fc-landscape-00-empty` … `fc-landscape-12-home-end`.

## Deck format (`cards.jsonl`)

One JSON object per line, UTF-8, in app storage (app-relative `cards.jsonl`;
the runtime chooses the physical folder).

```json
{"f":"capital of France","b":"Paris","d":"geo","c":20801,"due":20801,"iv":0,"ef":250,"r":0,"l":0}
```

| key | meaning |
|---|---|
| `f` | front, 1–160 UTF-8 bytes (required) |
| `b` | back, 0–320 bytes; may contain real newlines |
| `d` | deck/tag, 0–24 bytes; empty loads as `default` |
| `c` | created day (UTC day number since 1970-01-01) |
| `due` | day the card enters the daily queue again |
| `iv` | interval in days (0 = new or relearning) |
| `ef` | ease factor ×100 (250 = 2.50; 130–400) |
| `r` | successful reviews since the last lapse |
| `l` | lapses (times graded Again) |

A card is **new** while `iv == 0 && r == 0 && l == 0`. A card graded Again is
therefore never "new" again: it keeps `l > 0` and returns as a review.

Writes are atomic: `cards.jsonl.tmp` → `cards.jsonl`. If the host cannot
replace an existing file atomically, the save fails safely and the previous
complete `cards.jsonl` is left untouched (the old unsafe remove-and-retry
fallback is gone; full atomic replacement remains a platform task).

Loading is streaming (2 KB max line) so the app never needs a second copy of the
deck. A damaged or over-long line is skipped and counted; the file is **not**
rewritten at load. The next save writes only the cards that parsed, which is
how a corrupt deck is repaired. The home screen and a toast say it happened.

Limits: **400 cards** per deck, line 2 KB, import file 48 KB. The app keeps the
deck in RAM (roughly 260 KB static for 400 cards); there is no paging.

## TSV import and export

Import reads every `*.tsv` under `inbox/` (extension case-insensitive), in
alphabetical order, up to 32 files per import:

```
front<TAB>back<TAB>deck
```

- one card per line; `back` and `deck` are optional, extra columns are ignored;
- empty lines and lines starting with `#` are skipped; CRLF is fine;
- a line without a tab is a bad line and is skipped;
- escapes in any field: `\n` → newline, `\t` → tab, `\\` → backslash;
- duplicates (same front **and** back) are skipped;
- a field longer than the limits is truncated (counted, not rejected);
- deck defaults to `default`;
- after a fully processed file it is renamed to `<name>.tsv.imported`, so it is
  not imported twice. If the rename fails the file stays and de-duplication
  still prevents a second copy.

Export writes `export/cards-YYYY-MM-DD-HHMM.tsv` (UTC, one file per minute,
overwritten if imported twice in the same minute) with exactly three columns
and the same escapes. The exported file re-imports without creating duplicates
(round-trip tested).

`inbox/` and `export/` are created at launch when the host offers `dir_create`
(ABI 2.1). Both paths are app-relative.

### Empty state

With no cards the home screen is text-first:

```
No cards yet
Import a TSV file to get started.
Copy .tsv files into inbox/, one card per line:
front <tab> back <tab> deck (deck optional)
Use \n in a field for a line break.
Then tap Import TSV.
```

`Import TSV` and `Add card` remain visible; Review, Cards, Export and Statistics
are hidden.

## Scheduler (exact rules)

SM-2's shape without fuzz: interval days, ease ×100, reps, lapses. Days are
**UTC day numbers**; a card is due when `due <= today`. The same card graded
the same way always lands on the same day.

| grade | interval | ease | other |
|---|---|---|---|
| **Again** | 0 (due today) | −0.20, floor 1.30 | lapses +1, reps reset to 0 |
| **Hard** | `max(1, round(prev × 1.2))` | −0.15, floor 1.30 | reps +1 |
| **Good** | 1 day if reps 0, **3** days if reps 1, else `round(prev × ease)` | unchanged | reps +1 |
| **Easy** | 4 days if reps 0, else `round(prev × ease × 1.3)` | +0.15, cap 4.00 | reps +1 |

- Rounding is integer half-up (`(a + b/2) / b`); ease is applied as
  `interval × ef / 100`.
- Interval is capped at **3650 days** (10 years).
- Ease floor 1.30, ceiling 4.00; new cards start at 2.50.
- **Again** makes the card due today, but it does not re-enter the queue built
  for the current session; it is back in today's queue on the next Review.
- "Learning" in Statistics means `interval < 21` days and not new; "mature"
  means `interval >= 21`.

Reference sequence for Good: **1, 3, 8, 20, 50, … days** (3 × 2.5 = 8,
8 × 2.5 = 20). Hard from 10 days → 12; Easy from 10 days → 33.

### Daily queue

Built when Review opens:

1. review cards with `due <= today`, oldest due first (ties by created day);
2. then new cards, in import/creation order, up to `cap − introduced_today`.

- **New-card cap:** 10, 20 or 30, changed with the `New/day` button; persisted
  in settings. A card counts as introduced when it enters a session, so leaving
  mid-session does not give the cap back.
- Counter keys are per UTC day (`fc.newday` / `fc.newdone`); crossing midnight
  resets them.
- **Reviews today** counts grade presses (Again included), persisted per day.
- **Day streak** increments on the first review of a day, stays if consecutive,
  resets to 1 otherwise; it is 0 before the first review.
- **Due tomorrow** counts every card with `due == today + 1` (new cards created
  today are due today, so they are not counted).
- If the queue is empty, Review reports "Nothing due today" and stays home.

## Screens and refresh

- **Home:** index-card stack plate (canvas, optional when the host exposes
  `MOS_CAP_CANVAS` + canvas calls) with separate large `N due` / `M new`
  counters, `New today X of Y | Z due tomorrow`, and a 10-segment daily
  progress rail for new cards introduced today. Header has the `New/day` cap
  button; actions are Review (primary), Add card / Import TSV, Cards / Export
  TSV, Statistics, plus a short hint. Empty state remains text-first with the
  same copy.
- **Review:** portrait flashcard plate with stacked-card edges, deck ·
  new/review · `i/n`, a `FRONT` / `ANSWER` / `DONE` state tag, and a 10-segment
  session progress rail. Front is shown alone; after reveal a divider and the
  back appear with four grade buttons. Session end shows "Done for today", the
  session count and next due date.
- **Editor:** front, back, deck. If ABI 2.2 `text_area_ex` is available (feature
  checked with `MOS_HAS_FIELD` and non-NULL) the back field is multiline and
  keeps real newlines; otherwise the single-line fallback keeps the `\n` escape
  (`Use \n for a line break`). Deck chips list `default` plus existing/current
  decks (up to four) and fill the deck field in one tap for quick Add card /
  upcoming Reader capture. Front is required; Save, Cancel, Delete (Delete asks
  via `dialog_confirm`).
- **Cards:** list of `front · deck`; tap a row to edit.
- **Statistics:** reviews today, day streak, due tomorrow, total, new /
  learning / mature, total lapses.

Layout adapts to the 684x1216 portrait panel, 1216x684 landscape and the
800x524 compact landscape panel (all widgets remain inside the drawable area).

E-ink policy: `display_refresh(MOS_REFRESH_PARTIAL)` for reveal, grade and cap
changes; `MOS_REFRESH_FULL` only when the screen changes. The refresh request is
issued before the canvas commit/render. Plate commits are coalesced by state
signature, so an unchanged `RenderHome`/`RenderReview` does not redraw the
canvas. No timers, no animation, no per-second redraws. The deck is saved after
every grade, so exiting mid-session keeps the scheduling. Without canvas
support the app keeps all text/control behavior on plain widgets.

English UI (the strings are English only in v1; the manifest carries a Chinese
app name for the launcher).

## Reader capture (typed intent)

Flashcards declares `create-flashcard-draft` and requests `user-read` in
`manifest.json` (version 0.3.0). At startup it checks ABI version, struct
fields via `MOS_HAS_FIELD`, `MOS_CAP_INTENTS`, and non-NULL intent_status /
intent_take / intent_finish / intent_submit. A normal launch, old shorter ABI
table, missing capability/pointer, IDLE or DONE status keeps the standalone
UI. A pending `MOS_INTENT_CREATE_FLASHCARD` request is read through
`intent_status`, owned payload copied with `intent_take`, and validated
bounded/UTF-8 (including an optional source snapshot's header). Valid drafts
prefill the existing editor's front, back and deck fields; the back is raw
multiline when `text_area_ex` exists, otherwise the existing `\n` escape
fallback is used. No caller/host pointers are retained.

- Editing front/back and choosing default/existing/suggested deck chips work
  as in the normal editor.
- Save writes through the normal atomic store first; only after `fc_save`
  succeeds does it call `intent_finish(MOS_INTENT_OUTCOME_OK)`. A failed write
  or rename rolls back the candidate in-memory change, keeps the draft usable
  in the editor, and does not finish. If finish itself is denied/stale the
  card remains saved and the app returns to a usable home with a message.
- Cancel (editor or notice) never changes cards or the scheduler and finishes
  CANCELLED, returning to standalone home; the shell restores mReader.
- Duplicate detection is exact same front, back and deck. A duplicate does not
  add a card and opens a notice with Edit existing (edits that card, preserving
  its schedule) or Cancel. Same text in a different deck is allowed.
- Unsupported actions, malformed/over-limit drafts (never silently truncated),
  deck full (400), damaged `cards.jsonl`, unreadable storage or storage
  capability off show an explicit error notice whose Cancel finishes CANCELLED.
- Home/app close during capture is ended CANCELLED by the shell; relaunch with
  DONE/IDLE status stays standalone and preserves the deck.

Capture preview builds are preview-only: the current desktop simulator has no
script command to deliver an inbound intent to a handler, so
`preview/capture_intent_shim.c` wraps the simulator API with one mocked pending
request. The smallest shared simulator addition would be a script/env command
that seeds a pending typed intent and records handler take/finish, avoiding a
preview-only shim. Native mReader capture UI/routing remains the shell/Reader
owner's P3-12 integration.

## ABI notes and gaps

Used: labels, buttons, lists + row indices, text areas, optional ABI 2.2
`text_area_ex` (multiline back, feature-checked with `MOS_HAS_FIELD` and
non-NULL), optional canvas `canvas_clear/rect/line/commit` behind
`MOS_CAP_CANVAS` + feature checks, `set_text/get_text`, `focus` on field tap,
`set_visible/set_enabled/set_style/set_rect`, `dialog_confirm`, `toast`,
`file_*`, `dir_list`, `dir_create`, `setting_get/set`, `time_epoch`,
`display_refresh` (all 2.1 fields are `MOS_HAS_FIELD`-guarded).

Gaps found, in order of impact:

1. **No shared writable area — the real limit on cooperation.** `file_*` is
   app-scoped and `shared_*` is read-only (`MOS_CAP_SHARED_FS`). The dictionary
   or reader cannot drop a TSV into this app's `inbox/`; today a person has to
   copy the file over USB/MSC. Proposal for ABI 2.2: a permissioned shared
   writable folder or an explicit cross-app file grant, plus a "share/open
   with" intent so `apps/dictionary` and `apps/crosspoint` can hand over cards.
2. **Single-line text areas on ABI 2.1/simulator.** ABI 2.2 adds
   `text_area_ex` with `MOS_TEXT_MULTILINE`; this app uses it when present and
   otherwise keeps the `\n` escape fallback. The simulator does not yet
   implement `text_area_ex`, so desktop previews show the fallback.
3. **No timezone in the ABI.** `time_epoch` gives UTC only, so the day rolls at
   UTC midnight (16:00 in California). Proposal: a UTC offset or a local-day
   helper; until then the README states the behaviour plainly.
4. **`dir_list` has no modification time**, so import cannot tell a changed
   file from a new one. Consumption by rename is the workaround; an `mtime`
   field in the JSON entries would let imports stay idempotent.
5. **No label wrapping/ellipsis control.** Labels honour `\n`; a very long
   single-line back relies on host wrapping. The stored limits keep this rare.
6. **No file quota / streaming write append cost.** Saving rewrites the whole
   deck (fine at 400 cards, not for thousands). A per-app quota or append-only
   journal would be the next step if decks grow.

Not required by this app: tasks, networking, secrets, canvas, notifications,
audio.

## Device test plan (Metalio, portrait)

1. Install `flashcards.mospkg` through the runtime; launch from home, exit via
   HOME, relaunch: empty state must match the text above.
2. Find the app data folder (runtime-owned). Copy `inbox/demo.tsv` with 3–5
   lines over USB MSC, tap Import TSV: count, toast, and `inbox/demo.tsv.imported`
   on disk.
3. Add a card with the on-screen keyboard; type `\n` in the back; save, open
   Cards, edit it, delete it via the confirm dialog.
4. Review: front only, Show answer, each grade; watch for ghosting and check
   that a reveal/grade uses a partial refresh and a screen change a full one.
5. Statistics: reviews today increments per grade; due tomorrow equals cards
   graded Good on a new card; total matches Cards.
6. Cap: set 10/day, import 15 new, review 10, confirm `New today 10 of 10` and
   no more new cards; change the RTC day (or wait for UTC midnight), relaunch,
   confirm the cap resets and the 10 reviews are due.
7. Export TSV: confirm `export/cards-YYYY-MM-DD-HHMM.tsv` opens on a PC with
   three columns, real line breaks shown as `\n`; re-import it and confirm zero
   additions/duplicates.
8. Corruption: truncate `cards.jsonl` on the PC (keep one good line), launch:
   "Skipped damaged card lines", deck still opens, then add a card and confirm
   the file is rewritten with only good cards.
9. No-SD / storage failure: launch with storage unavailable; expect the
   "Storage unavailable" state and no crash; restore and relaunch.
10. Battery/standby: leave Review open through standby, resume, grade once;
    no timers should have fired and the queue position must be intact.

Device-only risks: font metrics for long backs, on-screen keyboard height over
the lower grade row, partial-refresh ghosting on the large front label, and the
actual physical path of app storage (runtime decision). Landscape is host-tested
for layout only; the panel is portrait.
