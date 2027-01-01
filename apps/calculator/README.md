# Calculator (Mos ABI 2)

Four-function calculator: `+ - * /`, `%`, sign, memory (MC/MR/M+/M-), a live
expression line and a History screen of the last 12 results (tap a row to recall).
Version 0.2.0 redesigns it as a precision instrument while preserving the decimal
engine and all 24 keys.

## Visual identity and composition

- **Hybrid canvas/widgets instrument**: a custom canvas (`api->canvas*`) draws the
  readout bezel (double rule), inverted header strip, expression/result divider,
  corner fiducials and a graduated 12 px ruler along the panel bottom. Native labels
  layer the bilingual instrument header, memory flag, expression and strongly
  hierarchical result over it; native buttons keep input testable.
- **Square keypad, separated zones**: all keys are 117 px squares in portrait
  (684x1172 drawable) and 74 px squares in landscape (800x480 / 800x436 drawable),
  radius 0. The memory row (`MC MR M+ M-`) sits above a larger 22 px/18 px gap;
  operator keys (`/ * - +`) and `=` are inverted (filled) to separate them from
  memory/function keys.
- **Portrait** (684x1172): top bar with instrument caption + History button;
  readout panel at x=18..666, y=68..372; centred 4x6 keypad below.
- **Landscape** (800x480): 272 px instrument column on the left (History button
  above the readout panel) and a centred 6x4 square keypad on the right.
- **Canvas is optional**: if `MOS_CAP_CANVAS` is absent, any canvas callback is
  NULL/missing from `struct_size`, or canvas allocation fails, the app runs the
  same widget layout without decorations. `display_refresh` remains optional and
  feature-checked with `MOS_HAS_FIELD`.
- **Coalesced redraws**: the canvas is drawn and committed once at launch and once
  on return from History; key presses only update changed labels and request one
  `MOS_REFRESH_PARTIAL`. History open/close requests `MOS_REFRESH_FULL`.

## Behaviour

- Arithmetic is decimal `m * 10^e` (`calc_engine.c`): 0.1 + 0.2 is exactly 0.3,
  15 significant digits, no `printf`, no floating point, no libc.
- `%` on `+`/`-` uses the usual calculator rule (200 + 10% = 220); on its own it
  divides the operand by 100.
- Divide-by-zero shows `Error` / "Cannot divide by zero" and `C` or `DEL` recovers.
- English UI; Chinese labels come from `api->language` (`zh-*`), including History,
  Back, Clear, empty-history text, error messages and panel captions.
- No storage, permissions, network or background work; no saved data to migrate
  across updates.

## Layout / action coordinates (684x1172 drawable, 44 px panel status offset)

Screen coordinates below are for the 684x1216 simulator panel (app y + 44):

| element | screen coordinates |
|---|---|
| History button | rect x=534..666, y=62..102; center (600, 82) |
| panel | x=18..666, y=112..416 (app y=68..372) |
| keypad columns cx | 151, 278, 405, 532 |
| row centers screen y | 490 (MC MR M+ M-), 629 (C DEL % /), 756 (7 8 9 *), 883 (4 5 6 -), 1010 (1 2 3 +), 1137 (+/- 0 . =) |
| History list row 0 | screen tap (342, 188); Back/Clear buttons bottom y=app 1110..1154 |

`preview/flow.script` exercises real simulator taps for `0.1 + 0.2 = 0.3`,
History recall, divide-by-zero recovery and memory (`5 M+ C 3 M+ MR = 8`), with
screenshots `calc-00-instrument` through `calc-06-memory`.

Run it on the simulator host build (see `mos/sim/README.md`):

```sh
cc -shared -fPIC -O1 -I mos/sdk/include apps/calculator/app.c apps/calculator/calc_engine.c \
   -o /tmp/calculator.so
mos/sim/build/mos_sim --app /tmp/calculator.so --script apps/calculator/preview/flow.script \
   --out /tmp/calc-frames --prefix calc --app-id calculator --data /tmp/mos-data
```

## Files

| file | purpose |
|---|---|
| `app.c` | hybrid canvas instrument panel, widgets, key handling, history, layout |
| `calc_engine.c/.h` | decimal parse/format/add/sub/mul/div/percent (unchanged) |
| `tests/test_calc.c` | scripted host test: engine, 4 sizes, canvas drawing/commit, fallbacks, zh-CN |
| `tests/run.sh` | POSIX sh host-test runner (`check_app.py --test` compatible) |
| `preview/flow.script` | simulator input/screenshot flow at 684x1216 with 44 px status offset |

## Build and test

```sh
python mos/toolbox/check_app.py apps/calculator --test
bash mos/sdk/build_app.sh -a apps/calculator -W
python mos/tools/mospkg/mospkg.py pack apps/calculator
python mos/tools/mospkg/mospkg.py install-check apps/calculator/calculator.mospkg
bash apps/calculator/tests/run.sh

# equivalent direct host test (Linux/macOS/any host cc)
cc -std=c99 -I mos/sdk/include -I apps/calculator \
   apps/calculator/tests/test_calc.c apps/calculator/calc_engine.c -o /tmp/test_calc
/tmp/test_calc
```

`tests/test_calc.c` includes `mos/sdk/host/mock_host.h` (shared host harness) and
`../app.c` so it can inspect widget/state statics; all original assertions remain.

## ABI notes / gaps

- Uses list row indices as `const int32_t*` (ABI 2.1).
- Canvas is capability- and field/pointer-checked (`MOS_CAP_CANVAS`,
  `MOS_HAS_FIELD`, non-NULL callbacks); missing canvas falls back to widgets.
- `display_refresh` is checked with `MOS_HAS_FIELD` and skipped on older hosts.
- No `shared_*`/storage use; nothing to permission.
- No shared SDK changes requested. Canvas text rendering is not used so no extra
  font contract is assumed; all text stays in native labels (which keeps the
  simulator/device glyph coverage and tests consistent).

## Device test plan (not run by the app worker)

1. Install `calculator.mospkg` on Linux/device; launch Calculator; confirm readout
   bezel/ruler, header strip, result hierarchy and square keypad are readable at
   1-bit with no clipping.
2. Tap `C 0 . 1 + 0 . 2 =`; expect `0.3` and frozen expression `0.1 + 0.2 =`.
3. Open History, tap the `0.1 + 0.2 = 0.3` row; expect `0.3` recalled and panel
   restored. Repeat Clear/Back.
4. Tap `5 / 0 =`; expect `Error` + "Cannot divide by zero"; tap `C`; expect `0`
   and normal input resumes.
5. Check memory (`5 M+ C 3 M+ MR` -> 8, M indicator), DEL, +/-, percent.
6. Press system Home, relaunch Calculator; confirm fresh state and History works.
7. Rotate/reopen at 800x480 landscape (or panel 684x1216/684x1172) and check both
   layouts fit; verify no continuous redraw/ghosting and refresh behaviour.

## Licenses

App code is original to mOS (project license). No bundled third-party data or
fonts; `icon.png` is the existing app asset. Engine remains as previously licensed.

Maintainer review: result text is measured with host font metrics and shrinks to keep long numbers on one line, including landscape. English headers use supported ASCII. Host regressions cover fifteen-digit fitting and missing metrics.
