# Notes preview (simulator, no device access)

`mos_sim` names `<data>/<app-id>` as the app's storage and resolves `user/...`
paths under it. For `notes` the app directory is `<data>/notes`, so the
synthetic seed is laid out as `seed/notes/user/notes/...` (plus
`user/voicenotes/` for the seeded attachment) and copied to `<data>/notes`.
Nothing here reads or writes a real device card or the firmware `user/` area.

## Build the simulator and the app `.so`

From a mOS checkout on Linux (LVGL from the firmware tree), using this tree's
own build dir:

```sh
nice -n 10 cmake -S sim -B mos/sim/build \
    -DMOS_LVGL_DIR=$HOME/mos/os/managed_components/lvgl__lvgl
nice -n 10 cmake --build mos/sim/build -j 8 --target mos_sim
cc -shared -fPIC -O1 -g -Wall -Wextra -I mos/sdk/include \
    apps/notes/app.c apps/notes/notes_core.c -o /tmp/notes_app.so
```

## Portrait 684x1216

Use a fresh data directory for the flow and its frames. Keep that same data
directory for the relaunch (it is the persistence check) and use a fresh frame
directory for the relaunch:

```sh
data=$(mktemp -d /tmp/notes-sim-data.XXXXXX)
frames=$(mktemp -d /tmp/notes-sim-frames.XXXXXX)
relaunch_frames=$(mktemp -d /tmp/notes-sim-relaunch.XXXXXX)
cp -r apps/notes/preview/seed/notes "$data/notes"
nice -n 10 mos/sim/build/mos_sim --app /tmp/notes_app.so --app-id notes \
    --data "$data" --script apps/notes/preview/flow.script \
    --out "$frames" --prefix notes
nice -n 10 mos/sim/build/mos_sim --app /tmp/notes_app.so --app-id notes \
    --data "$data" --script apps/notes/preview/relaunch.script \
    --out "$relaunch_frames" --prefix notes-relaunch
```

## Landscape 800x524

Fresh data directory again; the simulator subtracts the 44 px status bar, so
the app sees 800x480 while the seed and script coordinates use 800x524:

```sh
data=$(mktemp -d /tmp/notes-sim-data.XXXXXX)
frames=$(mktemp -d /tmp/notes-sim-frames.XXXXXX)
relaunch_frames=$(mktemp -d /tmp/notes-sim-relaunch.XXXXXX)
cp -r apps/notes/preview/seed/notes "$data/notes"
nice -n 10 mos/sim/build/mos_sim --app /tmp/notes_app.so --app-id notes \
    --data "$data" --script apps/notes/preview/flow-landscape.script \
    --out "$frames" --prefix notes-land --size 800x524
nice -n 10 mos/sim/build/mos_sim --app /tmp/notes_app.so --app-id notes \
    --data "$data" --script apps/notes/preview/relaunch-landscape.script \
    --out "$relaunch_frames" --prefix notes-relaunch-land --size 800x524
```

## Seed data

All names, text and the placeholder WAV are synthetic:

- `2026-12-16.md` — a seeded daily note (title line is the date).
- `note-20261215-090000.md` — a quick note whose title differs from its name.
- `quotes.md` — a blockquote with `mos-quote` metadata, one found attachment
  (`../voicenotes/20261216-093012.wav`) and one missing attachment.
- `metadata-note.md` — a shared-notebook note with tags, wiki links
  (`[[2026-12-16]]`, `[[quotes]]`) and a found relative attachment
  (`../voicenotes/20261216-093012.wav`); it sorts after `quotes.md`.
- `frontmatter.md` — a synthetic note starting with `---` YAML frontmatter;
  Notes lists/opens it read-only and refuses Save without changing bytes.
- `projects/plan.md` — a nested synthetic note (tags/wiki/attachment). It is
  seeded to prove nothing copies/moves it, but the simulator cannot reach it:
  the root list skips subfolders and there is no intent injection.
- `user/voicenotes/20261216-093012.wav` — a placeholder file, not audio.

The simulator's epoch is 2025-12-06, so the **Today** step creates
`2025-12-06.md`; after the new quick note is saved, the list order is the
name-derived recent order (seed daily, walk idea, the new quick note, today's
daily, quotes, metadata-note, frontmatter).

## What the scripts cover

- List with title/search/today; Today creates/opens the exact local-day note,
  edits and saves it, then Back returns to the list.
- New quick note: New, title + body, Save, saved header name, Back to list.
- Open the seeded quote note, **Links** view showing quote text, `mos-quote`
  metadata, `[found]` and `[missing]` attachment states, Back, Cancel.
- Search by body (`river`), open the result, Cancel.
- Relaunch scripts show the saved quick note, search for its title, open it and
  verify its title/body.
- 0.2.0 shared-notebook steps (appended after the 0.1.0 steps): search
  `Shared notebook`, open `metadata-note.md`, view **Links** (found attachment),
  append text to the body at the end, Save, Back; then search `frontmatter`,
  open `frontmatter.md`, attempt **Save** and capture the read-only refusal
  status, Cancel. Both relaunch scripts re-search `Shared notebook` and reopen
  the edited note to show the tags/wiki/attachment lines persisted.
- Portrait (`684x1216`) and landscape (`800x524`) flows cover the same steps;
  all widgets stay within the drawable area in both.

## Simulator limits

- `mos_sim` does not populate `text_area_ex`, so the body uses the
  single-line `text_area` fallback in previews (the device runtime provides the
  multiline editor). Typed preview text is one line.
- The simulator accepts intent submissions but has no handler routing/launch
  for Notes, so the `open-daily-note`/`open-path` quote-capture flow and the
  `edit-note`/`edit-daily-note` edit/create/return flows (and their
  OK/cancel/stale/busy/missing/old-host outcomes) cannot be injected here. They
  are asserted with the real callbacks in `tests/test_notes_ui.c`.
- The list view shows only direct `user/notes/*.md` files; the seeded nested
  `projects/plan.md` is not reachable in the preview UI. Nested open/edit and
  exact-path preservation are covered by the host suite.
- The bundled shell fonts (Montserrat subsets) do not include U+2014, so Notes
  generates quote attribution with ASCII ` - ` separators and the preview seed
  uses the same. Stored quote text and user content are preserved as-is;
  characters outside the bundled fonts may still appear as missing-glyph boxes
  (this is a font-pack limit, not a Notes formatting change).
- Run these seeded flows in separate fresh data and frame directories; empty
  or unseeded preview frames are insufficient evidence.

## Observed results

In maintainer Linux validation (isolated fresh tree at base `d545ea1` with
only `apps/notes/**` overlaid), the 0.2.0 seeded portrait (684x1216) and
landscape (800x524) flows and both relaunch companions all exited 0
(`mos_app_main -> 0`, 86/100 host calls each). Frame sets were generated as
`notes-00-list` ... `notes-24-list-final`, `notes-land-00-list` ...
`notes-land-24-list-final`, `notes-relaunch-00-list` ... `notes-relaunch-06-list`
and `notes-relaunch-land-00-list` ... `notes-relaunch-land-06-list`, covering
the 0.1.0 steps (list, Today, new quick note, quotes/links states, search) plus
the 0.2.0 shared-notebook steps (metadata note open/Links/edit/Save/Back,
read-only frontmatter Save refusal, relaunch of the edited metadata note).
Selected frames reviewed by the maintainer: portrait
`notes-16-shared-editor` (metadata-note.md with title, tags, wiki links and
relative attachment; all four buttons visible) and landscape
`notes-land-23-frontmatter-readonly` (read-only status, title/body visible,
buttons fit). The earlier 0.1.0 run covered `notes-00-list` ...
`notes-14-list-final`, `notes-land-00-list` ... `notes-land-14-list-final`,
`notes-relaunch-00-list` ... `notes-relaunch-03-list` and
`notes-relaunch-land-00-list` ... `notes-relaunch-land-03-list`. No independent
review or device validation is claimed; the simulator limits above still apply
(no intent injection, no `text_area_ex`, root-only list).
