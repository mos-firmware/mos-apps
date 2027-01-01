# Vault 0.2.1

Vault organizes the shared Markdown notebook in user/notes/. Notes handles
editing through public intents. The original reader design below describes
the legacy private vault.

Legacy import copies Markdown files into user/notes/imported/ only when the
host supports exclusive creation (MOS_CAP_FILE_EXCLUSIVE). An existing file
is skipped even if it cannot be read. Older hosts refuse import. The source
tree stays intact.

```
app.c               screens: browse (folders/recent/tags), search, note, links, info
vault.h             the model: note/link/index types and every budget
vault_util.c/.h     strings, paths, UTF-8, dates, sizes, hashing (freestanding)
vault_md.c/.h       title, frontmatter + inline tags, [[links]], relative .md links
vault_index.c/.h    folder walk, fingerprint, index build, link/backlink graph,
                    search, tag ordering, binary persistence
vault_render.c/.h   Markdown -> blocks + styled runs -> wrapped lines -> pages,
                    drawing and link hit-testing
vault_state.c/.h    "opened on this device" list (state/recent.txt)
vault/              the user's vault (empty in git; only files they add)
test/host_drive.c   scripted host: FS, widgets, taps, keys; 339 checks
test/vault_bench.c  real-FS index benchmark
test/mk_vault.py    generates a sample 500/2000-note vault
tools/mkicon.py     regenerates icon.png (128x128, 1-bit, no dependencies)
```

Built on Linux (ESP-IDF RISC-V toolchain, `-Wall -Wextra -Werror`):
**48 096 B** ELF, **35 898 B** `.mospkg`.

## The vault is portable, by construction

| on the device | what it is |
|---|---|
| `user/notes/` | **the shared notebook**: the user's `.md` files and folders, nothing else |
| `apps/vault/index/vault.idx` | the index (paths, titles, tags, links, words) |
| `apps/vault/state/recent.txt` | notes opened on this device, newest first |

The app-relative paths are `vault/`, `index/vault.idx` and `state/recent.txt`;
over USB MSC the vault is at `metalio/e-ink/apps/vault/data/vault/`.

Portability checklist, verified by the host tests (`test/run.sh fidelity`):

- [x] **Only user files inside `vault/`.** The app creates `vault/` once when the
      user asks, and after that writes nothing inside it. The test records every
      write and fails on any path starting with `vault/`; the only files written
      are `index/vault.idx` and `state/recent.txt`.
- [x] **No `.obsidian`, `.trash` or tool files are created.** Dotfolders and
      dotfiles are skipped by the walk and never touched. A `.obsidian/` made by
      Obsidian on the PC stays there and does not affect the device.
- [x] **No index or cache in the vault.** Everything the app remembers lives in
      `index/` and `state/` beside it. Copy `vault/` alone and the notes are
      complete.
- [x] **Byte fidelity.** v1 opens files read-only and never rewrites one. A
      test checks the scripted bytes are only read. When editing lands (v2),
      only the edited file will be written, from its own bytes.
- [x] **Nested folders.** Arbitrary depth up to 16 levels; paths in the browser
      are relative to the vault root (`Notes/Second note.md`), never absolute.
- [x] **No cloud code.** The app makes no network calls. Sync is Dropbox,
      OneDrive, Syncthing or a USB copy, done on the computer.
- [x] **Copy out, open in Obsidian.** The folder needs no conversion: plain
      UTF-8 Markdown, user-chosen names, user folders. Add `.obsidian/` on the
      PC and open it.

## Reading

A note's display title is its first ATX/setext heading; a note without one is
listed by its filename (as in Obsidian).

**Browse** has five modes: Folders (walk the tree, `..` to go up), Recent,
Tags, Search, Daily.

- **Recent** is *opened on this device*, not *modified*: ABI 2.1 has no file
  mtime. After the recent ones, the rest of the vault follows alphabetically.
- **Tags** come from YAML frontmatter (`tags: [a, b]`, `tags: a, b`, or a
  `- item` block list) and inline `#tag` outside code fences and inline code.
  Tags are lowercased; `#` in a heading or a URL is not a tag.
- **Search** indexes up to 300 unique words per note (plus title and tags; code
  words included) and requires every word to match. It ranks a title hit above
  a tag hit above a body hit, then title and path.
- **Daily** opens `YYYY-MM-DD.md` found anywhere in the vault. If the file does
  not exist, it shows the expected path; v1 never creates notes.

**Note view** renders a Markdown subset with the host's real metrics:

| Markdown | rendering |
|---|---|
| `#`…`######` (ATX) and `===`/`---` (setext) | larger type, spacing |
| paragraphs, soft line breaks | joined, wrapped |
| `-`, `*`, `+` bullets and `1.` lists, indented continuation | bullet glyph / number, indent |
| `- [ ]`, `- [x]` | drawn checkbox, check mark |
| `> quote` | indented with a left rule |
| fenced code (``` or ~~~) | monospace, left rule |
| `---` rule | hairline |
| `**bold**`, `__bold__` | faux bold (drawn twice, 1 px apart) |
| `*italic*`, `_italic_` | plain (the ABI has no italic face — see gaps) |
| `` `inline code` `` | mono family if the host has one |
| `[[note]]`, `[[note\|alias]]`, `[[folder/note]]`, `[[note#heading]]` | underlined link, tap opens |
| `[text](other.md)`, `[text](../note.md)` | underlined internal link |
| `[text](https://…)` | underlined, tap explains it opens on a computer |
| `![alt](image.png)` | `[image] alt` (no image rendering) |
| `[[missing]]` | plain `[missing]` — the bracket is the unresolved marker |
| `[text](missing.md)` | `text [missing]` |

Pagination is built once per note with `text_wrap`; there is an internal greedy
fallback if a host has no usable wrapper. Page turns use buttons, the left/right
tap zones, or keys (Left/Right/Up/Down/PageUp/PageDown/Home/End, Esc back).
One canvas commit per turn: `FULL` on a new view, `FAST` on a turn, `CLEAN`
every ten.

**Links screen** lists outgoing links and backlinks for the note. Broken links
are shown as `Missing note` rows and say so when tapped; a link that matches
several notes is resolved to the lexicographically first path and the count is
kept (`ambiguous`) so a later UI can say "3 notes match".

### Why no graph view

An e-ink graph is a poor interaction: a 684×1216 1-bit panel, no zoom, imprecise
touch, and every pan is a full refresh. Instead the note's Links screen answers
the question a graph is for ("what is connected to this?"). A later *map view*
could be a **static** 1-bit overview: one full refresh, nodes placed by a
one-shot force layout, folders as columns, and tapping a node opens the note.
That is worth doing after editing; it is not worth doing as a live canvas.

## Limits (deliberate, all in `vault.h`)

- 2000 notes per vault; extra files are counted, not indexed, and the Info
  screen says so.
- 256 KB per file for the index (larger files are listed but not parsed),
  128 KB / 3000 lines shown in the reader.
- 4096 unique tags, 4096 link occurrences, 8192 backlink entries.
- 768 KB word pool, 300 unique words per note.
- 16 folders deep, 768 folders per walk, 512 entries per folder listing; the
  depth and directory caps also stop a looping or aliased tree (the ABI has no
  symlinks, so this is a guard, not a feature).
- The folder browser is built from note paths, so a folder with no `.md` file
  anywhere under it does not appear (it still exists on the card, untouched).
- Index invalidation is a **listing fingerprint**: an order-independent hash of
  every `.md` path and size. A same-size edit made on the PC is invisible until
  `Rescan` (the listing has no mtime; see the ABI gaps). Adding, removing,
  renaming or resizing a note triggers a rebuild on the next launch.

## States

- **No storage** — the host has no app storage; explains itself.
- **No vault** — offers "Create folder" and the SD path; nothing is created
  until asked.
- **Empty vault** — how to copy notes in and where.
- **Indexing** — a full-screen canvas painted before the scan and updated every
  100 notes, so the first launch shows progress instead of a freeze.
- **Unreadable note** — the row says "unreadable"; opening it shows the path and
  a way back. Broken links are listed, not fatal.
- **Clock not set** — the Daily button says the date cannot be worked out.

## Build, test, package

On Linux:

```sh
./mos/sdk/build_app.sh -a apps/vault -W                 # 43 076 B ELF
python3 mos/tools/mospkg/mospkg.py pack apps/vault      # 32 469 B package
python3 mos/tools/mospkg/mospkg.py install-check apps/vault/vault.mospkg

sh apps/vault/test/run.sh                           # 283 checks, 15 scenarios
cc -I mos/sdk/include mos/sdk/host/mos_host.c apps/vault/app.c apps/vault/vault_*.c -o /tmp/vault_host && /tmp/vault_host
```

The host tests cover string/path/UTF-8/date helpers; Markdown edge cases
(frontmatter tags, fenced code, inline-code tags, heading vs tag, aliases,
heading anchors, relative links, images, emphasis); the folder walk (hidden
entries, non-Markdown files, the 256 KB skip, unreadable files); link resolution
by filename across folders, folder paths, ambiguity, broken links; backlink
dedupe; word indexing and ranking; binary index round-trip and fingerprint
invalidation; Markdown-to-blocks/runs; wrapping, pagination, link hit-testing
and the no-`text_wrap` fallback; and the UI flows (modes, search, note, links,
page turns, daily, every state) through the scripted host.

### Index size and time (on a Linux PC, real files)

| vault | notes | bytes | fingerprint | scan | index | load | search |
|---|---|---|---|---|---|---|---|
| 500 notes | 500 | 691 KB | 0.8 ms | 18 ms | 245 KB | 0.3 ms | 0.4 ms |
| 2000 notes (cap) | 2000 | 2.7 MB | 2–3 ms | 140–230 ms | 948 KB | 0.8 ms | 5 ms |

These are PC timings with a warm page cache; an SD card read will dominate on
the device (expect seconds for thousands of notes, which is why the scan paints
progress). RAM: `sizeof(v_index_t)` is 2.05 MB, plus ~0.5 MB of render buffers and
~0.45 MB of scan scratch; the app's static total is about 3 MB of PSRAM.

## ABI gaps found (for the maintainer)

1. **No file mtime** (or content hash) in `dir_list`/`file_*`. "Recent" is
   therefore *opened here*; a *modified* sort is impossible, and a same-size
   edit on the PC needs a manual Rescan. A `mtime` field in `dir_list` entries
   (or a `stat`) would fix both.
2. **No directory listing for the shared read-only library.** `shared_read` can
   read a file but there is no way to enumerate `metalio/e-ink/shared/vault/`,
   so the optional shared read-only vault from the brief cannot be scanned.
   A `shared_dir_list` (or a `MOS_DIR_SHARED` flag on `dir_list`) would do it.
3. **No per-run text style.** `mos_style_t` is per widget; a note needs bold,
   italic, underline and mono *inside* a paragraph. v1 fakes bold (draw twice)
   and underlines links itself with `canvas_line`; italic has no representation.
   A `canvas_text` with a style/weight/underline flag, or a small span API,
   would remove the fakery.
4. **Scanning is synchronous.** The progress canvas covers it, but the UI
   thread is busy for the duration. An idle/poll callback (called when the UI
   queue is empty) would let a big vault index in slices without a worker task.
5. **Multi-line editing is no longer blocked.** ABI 2.2 (uncommitted W23
   change) adds `text_area_ex(..., MOS_TEXT_MULTILINE, ...)` plus the existing
   caret/selection calls. v2 needs the host implementation, not a new ABI.
   `mos/sdk/host/mos_host.c` still models the 2.1 single-line text area.

## v2: what editing needs

The reader was built so editing can be added without moving files or changing
the format:

1. **Open the same bytes.** `LoadNote` becomes "read the file into the editor
   buffer" and `v_doc_parse` is only the preview while not editing.
2. **`text_area_ex` with `MOS_TEXT_MULTILINE`** on the note screen; caret via
   `get_cursor`/`set_cursor`, edits via `insert_text`/`replace_text`. Save only
   the current file, written to `vault/<path>.tmp` then renamed over the
   original (the ABI's own advice), so a power loss cannot truncate a note.
3. **Preserve everything not edited.** Frontmatter, line endings (detect CRLF
   and keep it), trailing spaces, unknown syntax: the editor edits the raw
   string, never a re-serialized document.
4. **Index update.** After a save, re-read that one file and update its title,
   tags, links, words, and the backlinks of the notes it points to; or set a
   dirty flag and rebuild on exit. v2 should also snapshot the file for undo.
5. **Daily note creation** becomes possible then (write `YYYY-MM-DD.md`), plus
   rename/delete through the Files app or a dialog.

Only after that does a **map view** make sense: the index already has the graph
(links + backlinks + tags), so a later round can lay it out once and draw it as
a static 1-bit map.
