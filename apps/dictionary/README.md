# Dictionary (Mos app)

English word lookup for the Metalio, with a **real offline dictionary** and an
optional online lookup. One e-ink screen at a time: search, entry, history,
About/License.

| path | what |
|---|---|
| `app.c` | screens, modes, lookup flow, word of the day |
| `dict_mosdict.c` | `.mosdict` reader: block index, front-coded scan, entry inflate |
| `dict_inflate.c` | small raw-DEFLATE decoder (puff/zlib derivative) |
| `dict_serial.c` | inflated entry payload -> `dict_result_t` |
| `dict_parse.c` | online Free Dictionary API JSON -> `dict_result_t` |
| `dict_json.c` | allocation-free JSON scanner (adapted from `apps/opencode/oc_json.c`) |
| `dict_net.c` | one HTTPS GET, body sink, status/timeout |
| `dict_store.c` | `history.txt`, `cache/<word>.json`, cache index |
| `dict_license.c` | WordNet/zlib/Wiktionary attribution strings + full WordNet license |
| `dict_util.c` | freestanding string/word normalization helpers |
| `assets/seed.mosdict` | 5,015-entry seed shipped in the package (797,093 B) |
| `assets/WordNet-LICENSE.txt` | license shipped with the WordNet-derived data |
| `tools/wotd.txt` | words forced into the seed so the word of the day works offline |
| `test/host_drive.c` | scripted host harness (widgets, mock API, in-memory FS, fake HTTP, layout/hit/relaunch checks) |
| `test/run_host.sh` | compiles and runs the host suite |
| `tests/run.sh` | app test-runner entry point (wraps `test/run_host.sh`) |
| `preview/flow.script` | simulator input flow for 684x1216 and 800x524 |
| `preview/sonder.json` | preview-only cached API fixture for the pronunciation strip |

The generator lives at `mos/tools/dict/build_mosdict.py` (repo root, shared with
other dictionary work); this README documents its output and use.

## Modes

The mode is in the app setting `dictionary.mode` and survives restarts:

| mode | lookup |
|---|---|
| **Auto** (default) | offline dictionary first; web API only when the word is missing |
| **Online** | web API only |
| **Offline** | the `.mosdict` file only; the saved online JSON cache is the last fallback |

The home screen has `Mode: Auto/Online/Offline` (tap to cycle) and a caption
`Offline: SD full · N words`, `Offline: bundled seed · N words`, `Offline: not
installed`, or `Offline: SD file unreadable`.

## Offline dictionary delivery

Two files, both in the `mosdict` format below:

1. **Seed** — `assets/seed.mosdict`, 5,015 entries, 797,093 B. Packed inside
   the `.mospkg`, so offline works on first install. The app tries
   `assets/seed.mosdict` and then `seed.mosdict` (in case the runtime flattens
   assets).
2. **Full** — copy the generated full file to the SD shared library:
   `metalio/e-ink/shared/dictionary/mosdict.bin`. The app also tries
   `dictionary/dictionary.mosdict` and `dictionary/wordnet.mosdict`. The SD file
   is preferred when present and valid; if it is corrupt the app reports it and
   falls back to the seed. *About -> Reload offline* re-scans without
   restarting.

The full file is **not** in the package or the repo (8.9 MB). Build it with the
generator (below) and copy it to the SD card.

## Data sources and licensing

- **Offline: Princeton WordNet 3.1** (permissive WordNet License). The full
  license text is on the app's *About -> License* screen, in
  `assets/WordNet-LICENSE.txt`, and in `dict_license.c`. WordNet 3.1 Copyright
  2011 by Princeton University. All rights reserved.
- **Online: Free Dictionary API** (`https://api.dictionaryapi.dev`), no key.
  Its definitions are Wiktionary-derived, so the entry footer and About screen
  show `Wiktionary, CC BY-SA 3.0` and name dictionaryapi.dev. The app does not
  redistribute Wiktionary data; it displays the API response at runtime.
- **DEFLATE decoder: puff.c / zlib**, Copyright (C) 2002-2013 Mark Adler, zlib
  license. The notice is retained in `dict_inflate.c`; the About screen credits
  it.
- The format reserves `source = 2` for a Wiktionary extract and the app has the
  matching `Wiktionary (CC BY-SA 3.0)` attribution, but v1 builds only from
  WordNet. A Wiktionary extract is an optional future source, not a shipped
  dataset.

No dataset is shipped whose license cannot be satisfied: the seed is WordNet
with its license; Wiktionary data is fetched, not bundled.

## Generator: `mos/tools/dict/build_mosdict.py`

WordNet 3.1 is parsed from `data.*` (synsets/glosses) and `index.*` (sense
order), with `cntlist` for frequency ranking. Multi-word lemmas are skipped
because the v1 search accepts one word (letters, apostrophe, hyphen). A
headword is included if it is in the top N by summed `cntlist` count, plus any
words in `--include` (used for the word-of-the-day list).

```sh
# Seed (what ships; <1 MB):
python3 mos/tools/dict/build_mosdict.py --wordnet /path/to/wordnet/dict \
    --limit 5000 --include apps/dictionary/tools/wotd.txt \
    --max-meanings 3 --max-defs 2 \
    --out apps/dictionary/assets/seed.mosdict

# Full file (copy to SD):
python3 mos/tools/dict/build_mosdict.py --wordnet /path/to/wordnet/dict \
    --out /tmp/wordnet-full.mosdict

# Or let it download WordNet 3.1 (16 MB tar.gz) first:
python3 mos/tools/dict/build_mosdict.py --download-dir /tmp/wn31 \
    --limit 5000 --include apps/dictionary/tools/wotd.txt \
    --max-meanings 3 --max-defs 2 --out apps/dictionary/assets/seed.mosdict
```

The script verifies the written file by re-reading every index record, checking
sort order/block table, and inflating sampled entries (`--no-verify` skips it).

Measured output:

| file | entries | blocks | bytes |
|---|---:|---:|---:|
| `assets/seed.mosdict` (seed) | 5,015 | 20 | 797,093 |
| `/tmp/wordnet-full.mosdict` (full) | 82,559 | 323 | 8,938,937 |

Both use `block_stride = 256`. The seed is 5,000 frequent words plus 15
word-of-the-day words that WordNet knows (petrichor, sonder and liminal are not
in WordNet, so those days miss in Offline mode and fall back in Auto mode).

## `mosdict` format (v1)

Little-endian, UTF-8, all offsets are byte offsets. The file is meant to be
read with `file_open/file_seek/file_read` (package asset) or
`shared_read_at` (SD shared library); nothing is loaded whole.

### Header (44 bytes)

| offset | type | field |
|---:|---|---|
| 0 | `char[8]` | `"MOSDICT1"` |
| 8 | `u16` | version = 1 |
| 10 | `u8` | source: 1 = WordNet 3.1, 2 = Wiktionary |
| 11 | `u8` | reserved = 0 |
| 12 | `u32` | entry count |
| 16 | `u32` | block count = ceil(count / stride) |
| 20 | `u32` | block table offset |
| 24 | `u32` | front-coded index offset |
| 28 | `u32` | index size |
| 32 | `u32` | data offset |
| 36 | `u32` | file size |
| 40 | `u16` | block stride (256) |
| 42 | `u16` | reserved = 0 |

### Block table (`block_count × 8` bytes)

| type | field |
|---|---|
| `u32` | key: first 4 bytes of the block's first headword, big-endian, zero padded |
| `u32` | file offset of the block's first index record |

A lookup binary-searches this table by key (in RAM, at most 768 × 8 = 6 KB),
then scans the previous block and the candidate blocks whose key matches. The
4-byte key can collide across a boundary (for example `apprehension` in block 0
and `approximate` starting block 1), so the previous block is scanned too; the
scan then walks forward while block keys are `<=` the query key.

### Front-coded index (one record per headword, sorted by UTF-8 bytes)

| type | field |
|---|---|
| `u8` | shared prefix length with the previous headword (0 at each block start) |
| `u8` | suffix length |
| `u32` | record offset |
| `u8[]` | suffix |

The app reads the whole block index (up to 4 KB) when it fits, then scans it
sequentially; if a block is larger it streams the records one at a time. The
first record of every block has `shared = 0`, so a block can be scanned without
the previous block.

### Entry record

| type | field |
|---|---|
| `u16` | codec: 0 = stored, 1 = raw DEFLATE |
| `u16` | reserved |
| `u32` | raw (inflated) length |
| `u32` | data length |
| `u8[]` | data |

The generator picks the smaller of stored/raw-DEFLATE and caps both the raw
payload and the stored data at 6,144 B. `dict_inflate.c` decodes one record into
a 6 KB buffer; the entry itself is the LZ77 window.

### Inflated payload

| type | field |
|---|---|
| `u8` | payload version = 1 |
| `u8` | meaning count (1-4) |
| repeated | `u8 pos_len`, `pos` (noun/verb/adjective/adverb), `u8 def_count` |
| repeated | `u16 def_len`, `def`, `u16 example_len`, `example` |

The app maps this to the same `dict_result_t` as the online JSON path. Offline
entries have no phonetic and no audio; the entry screen says so.

### RAM footprint (offline index + working buffers)

| buffer | bytes |
|---|---:|
| block table `g_blocks[768]` | 6,144 |
| block index buffer | 4,096 |
| compressed/stored record buffer | 6,144 |
| inflated payload buffer | 6,144 |
| word/prefix stack buffers | ~200 |
| **total** | **~22.7 KB** |

The UI result model (`dict_result_t`, ~26 KB) and the 64 KB online HTTP body
buffer are separate and are not part of the offline working set. The full file
uses 323 of the 768 block-table slots (2,584 B of the 6,144 B array).

## Online endpoint and decisions

`GET https://api.dictionaryapi.dev/api/v2/entries/en/<word>`

- no key; ~1000 requests/hour/IP;
- `200` array of entries (word, phonetic, phonetics[text/audio], meanings ->
  definitions[definition/example]);
- `404` unknown word; `429` throttled; 5xx service error;
- transport errors arrive as `MOS_ERR_TIMEOUT`/`MOS_ERR_IO`/`MOS_ERR_UNSUPPORTED`.

**No fallback to `api.opendictionary.dev` in v1.** Its response schema differs
from the Free Dictionary API, so a fallback would add a second parser and a
second licensing/attribution surface. The primary's 404/429/offline/5xx states
are distinct and the offline dictionary covers the common-word case. Revisit if
the primary proves unreliable.

The URL is built from the normalized word (letters, apostrophe, hyphen), so no
percent-encoding is needed. The `headers` string is newline-separated
`Name: value` lines — an ABI assumption also used by `apps/opencode`.

## UI and states

Identity: **Lexicon / printed entry** — a masthead, large headword, inverted
pronunciation strip, numbered senses and a numbered history index. The layout
adapts to both the 684x1216 portrait panel and the 800x524 landscape panel
(compact rows, sizes and bottom bar below 700 px height; all touch targets are
at least 44 px high).

- **Search**: a native editable text field (`text_area_ex` when the host
  advertises it, `text_area` otherwise) with the host keyboard. Trim, lowercase,
  `Look up`; Enter / text-area submit also looks up. One word per lookup (v1).
  Invalid input (empty, multi-word, punctuation, overlong) stays on the search
  screen with a specific status message.
- **Home**: masthead `THE MOS LEXICON · OFFLINE WORDNET`, title, search field +
  `Look up`, rule, status line, `WORD OF THE DAY` section bar, the daily word
  and gloss, `Try <word>`, the offline source line, and the bottom bar
  `Mode`, `About`, `History (N)`. There is no list on Home.
- **Entry**: top bar `Back` / `History`, small entry masthead, one large
  headword, a filled pronunciation strip (`/…/`, or `No phonetic available.`
  for offline entries), the audio/source note, a scrollable list of parts of
  speech with numbered senses (`1.`, `2.`, …) and indented `e.g.` examples,
  multiple API entries as `ENTRY 2` sections, and a source footer naming
  WordNet or dictionaryapi.dev.
- **History index**: numbered rows (`01  word`), newest first, tap to re-open,
  clear with confirmation (`history.txt` format unchanged).
- **Word of the day**: deterministic `(UTC epoch / 86400) % count` pick from a
  bundled list; shown on the empty state with a `Try <word>` button.
- **Online cache**: the last successful JSON for up to 20 words in
  `cache/<word>.json` + `cache/index.txt`; shown with an `OFFLINE — saved copy`
  banner when the network fails, and as the last resort in Offline mode.
- **Distinct states**: `No such word` (404), `Rate limited` (429), `No
  connection` (timeout/IO), `No network support` (no `MOS_CAP_NET`), service
  error with the HTTP code, offline dictionary miss, offline dictionary missing
  or unreadable, corrupt/truncated API response.

E-ink: one widget rebuild per view change and one
`display_refresh(MOS_REFRESH_FULL)`; status changes use
`MOS_REFRESH_PARTIAL`. Filled labels draw the black section bars, rules and
pronunciation strip. There is no animation or per-second redraw. All old
widgets are destroyed on every view change.

## Preview (simulator)

The preview flow exercises actual input on the home field, an offline lookup,
the history index, re-opening a history row, Back, and a cached online entry
with the phonetic strip. It uses only touch points shared by both panel sizes.

```sh
# Build the host shared object from the same sources as the device ELF
cc -shared -fPIC -O1 -Wall -Wextra -Werror -I mos/sdk/include -I apps/dictionary \
   apps/dictionary/app.c apps/dictionary/dict_*.c -o /tmp/dictionary.so

# Stage the offline seed and the preview cache fixture in the simulator data root
mkdir -p /tmp/dict-sim/dictionary/assets /tmp/dict-sim/dictionary/cache
cp apps/dictionary/assets/seed.mosdict /tmp/dict-sim/dictionary/assets/seed.mosdict
cp apps/dictionary/preview/sonder.json /tmp/dict-sim/dictionary/cache/sonder.json

# 684x1216 portrait (simulator status bar is 44 px; app area is 684x1172)
mos/sim/build/mos_sim --app /tmp/dictionary.so --app-id dictionary --data /tmp/dict-sim \
  --script apps/dictionary/preview/flow.script --size 684x1216 \
  --out /tmp/dict-frames-684x1216
# 800x524 landscape (app area 800x480)
mos/sim/build/mos_sim --app /tmp/dictionary.so --app-id dictionary --data /tmp/dict-sim \
  --script apps/dictionary/preview/flow.script --size 800x524 \
  --out /tmp/dict-frames-800x524
```

Named snapshots written by `preview/flow.script`: `dict-01-home.png`,
`dict-02-entry-offline.png`, `dict-03-history-index.png`,
`dict-04-entry-reopened.png`, `dict-05-home-after.png`,
`dict-06-entry-cached.png`. Touch points are screen coordinates including the
44 px status bar: search `(200,210)`, `Look up` `(640,210)`, entry `History`
`(250,78)`, `Back` `(94,78)`, first history row `(200,224)`. The simulator has
no network, so `sonder` resolves from the staged `cache/sonder.json`; without
the fixture the cached-entry shot shows the no-network status instead.

## Build, test, package

```sh
# Host logic + layout/hit/input/relaunch suite (needs the seed; no ESP toolchain)
sh apps/dictionary/tests/run.sh      # wraps apps/dictionary/test/run_host.sh

# Stock ABI harness (storage-less; shows the "not installed" state)
cc -std=c99 -Wall -Wextra -I mos/sdk/include mos/sdk/host/mos_host.c \
   apps/dictionary/app.c apps/dictionary/dict_*.c -o /tmp/dict_stock
/tmp/dict_stock

# Device ELF (Linux)
mos/sdk/build_app.sh -a apps/dictionary -W

# Package + validate (on Linux, where the toolchain lives)
python mos/tools/mospkg/mospkg.py pack apps/dictionary
python mos/tools/mospkg/mospkg.py install-check apps/dictionary/dictionary.mospkg
```

Measured (2026-12-14, before the Lexicon layout; re-measure after
review):

- ELF: **25,984 B**, entry `mos_app_main`, imports `memcpy`, `__divdi3`,
  `__moddi3`, `__udivdi3`, `__umoddi3` (all runtime exports).
- Package: **759,598 B** (ELF + icon + seed + WordNet license).
- Host test: **0 failures**, including offline hit, miss, block/prefix scan,
  a 503-entry seed decode sample, corrupt seed, missing seed, corrupt/missing SD
  file, SD pick-up/fallback, cache fallback, Auto online fallback,
  About/License, mode persistence.
- Host CPU benchmark (in-memory FS, not SD): seed **0.015 ms/lookup**, full
  **0.018 ms/lookup** over 2,000/1,000 hits.
- Device estimate: 2-3 SD reads per offline hit (block index up to ~3 KB, one
  entry record) plus <1 ms CPU and inflation; roughly **5-20 ms** before the
  e-ink refresh, which dominates. Measure on the panel with the test plan below.
- Generator full build: ~1.6 s on Linux; seed build ~1.3 s.

## Device test plan

1. Install `dictionary.mospkg`, open. Home should say `Offline: bundled seed ·
   5015 words`, mode `Auto`; About -> License shows the WordNet license.
2. Turn Wi-Fi off, tap Mode to **Offline**. Look up `dog`, `person`, `personal`,
   `zero`: definitions and `Source: WordNet 3.1 · bundled seed`; no network
   request; time the panel update.
3. Look up `zyrian` in Offline: `Not in the offline dictionary` (no network).
   Switch to **Auto** with Wi-Fi on: same word falls back online and the footer
   names dictionaryapi.dev.
4. Copy the full file to SD as
   `metalio/e-ink/shared/dictionary/mosdict.bin`. About -> *Reload offline*:
   home says `Offline: SD full · 82559 words`; look up `zyrian` (full-only) and
   a common word; footer says `SD full`.
5. Corrupt the first byte of the SD file, Reload: `Offline: SD file unreadable`
   and the seed is used. Remove the file, Reload: seed. Restore it, Reload: SD.
6. Remove the seed from the installed package (or install a build without
   `assets/seed.mosdict`): `Offline: not installed`; Online still works.
7. Restart the app: the mode persists. History contains both online and offline
   lookups, newest first; tap a row; clear it (cancel and confirm).
8. Online states: unknown word (404), a throttled request (429), Wi-Fi off
   (No connection), a stopped service (5xx). Online cache: look up a word,
   disable Wi-Fi, look it up again -> `OFFLINE — saved copy`.
9. Check PSRAM/heap before and after opening the full dictionary; the offline
   index/working set should stay ~22.7 KB, not the file size.
10. Audio: the entry says playback is not supported by ABI 2; no audio call is
    attempted. Word of the day: `Try <word>` works offline for the 15 WordNet
    words; petrichor/sonder/liminal show the offline miss in Offline mode.
11. Lexicon layout: headword is the largest text, pronunciation strip inverts
    cleanly, senses are numbered and scroll, `History (N)` opens the numbered
    index, top-bar Back/History and the 44 px touch targets land accurately;
    check ghosting after full refreshes and repeated Back/History/lookup
    cycles, and Home/relaunch on the device (not covered by host tests).

## Gaps / next

1. **Audio playback** is an ABI gap; the app shows the MP3 URL availability as a
   note only.
2. **Word suggestions / prefix search** are skipped in v1 (the block index could
   support a "starts with" scan later).
3. **Multi-word headwords** are skipped (search accepts one word). Wiktionary
   and WordNet both have phrases; URL encoding and phrase lookup are future.
4. **WordNet has no phonetics**, so offline entries show `No phonetic available.`
   Online entries show the API's phonetic and audio note.
5. **Wiktionary offline build** is not implemented; the format/app have the
   source flag and attribution, but the generator parses WordNet only.
6. **List rows cannot be styled** through the ABI; hierarchy comes from blank
   rows, caps and numbering. The entry senses are a scrollable list, not rich
   text; the headword/strip above it use labels. The history index numbers
   rows in the label text (`01  word`).
7. **Networking is synchronous on the UI thread** (no UI-post API); the
   "Looking up ..." status may only appear after the request returns. Offline
   lookups are local and immediate.
8. **The online cache is capped at 20 words** and stores the raw JSON; a
   mosdict-format cache would be smaller but is not needed for v1.
9. **JS/HTML** is never parsed; the API returns JSON. Definition text may include
   lightweight markup from Wiktionary (italics, labels), shown as plain text.
10. **Word of the day** is a fixed bundled list; three words are absent from
    WordNet, so they miss in Offline-only mode.
