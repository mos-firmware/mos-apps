# Converter — Measurement bench (mOS ABI 2, 0.2.0)

Optional first-party catalog app. Length, mass, temperature, data size and
time conversion in a one-bit editorial "measurement bench": a vertical
category rail (Length, Mass, Temperature, Data, Time), a large From/To readout
with the editable source value and `-`/`+` steppers, Swap in the target
header, three bench presets per category, and a ruled conversion table.

## Behaviour

- The source value comes from the large editable field or the steppers; From
  and To cycle the units of the current category and `Swap` exchanges them while
  keeping the value. The target readout and the table update together.
- Bench presets apply a common conversion for the current category, including
  its source value and both units (`1 km > mi`, `100 C > F`, `1 lb > g`,
  `1 GB > MiB`, `1 day > h`, and the other two per category).
- The table under the readouts lists every unit of the current category for the
  same source value. The host list draws the row hairlines on device; the
  simulator does not model them (see `preview/README.md`).
- Remembered between launches with the existing keys: `converter.category`,
  `converter.from.<n>` and `converter.to.<n>`. Presets and Swap write the same
  keys, so 0.1.0 and 0.2.0 share saved state; the value is not persisted.
- English UI; Chinese category names and translated labels via
  `api->language` (English when the host leaves it NULL).
- Decimal integer arithmetic in `dec.c` (no `printf`, no floating point):
  exact factors, e.g. 1 mi = 1609.344 m, 25 C = 77 F, 1 GB = 976562.5 KiB.
  Binary (`KiB/MiB/GiB`) and decimal (`KB/MB/GB`) data units stay separate.
  0.2.0 fixes `MulInt` to multiply the full factor (`1073741824` for GiB) with a
  guarded int64 product, so GiB is exact as a source unit: 1 GiB =
  1073741824 B = 1073.741824 MB = 1.073741824 GB.
- One `display_refresh(MOS_REFRESH_PARTIAL)` per user action (launch, value,
  stepper, rail, preset, unit cycle or Swap); no animation or periodic redraw.
  Hosts without the optional `display_refresh` field or pointer still run.
- Layout comes from `api->width/height`. Portrait 684x1216 and the 684x1172
  simulator area keep every section; landscape 800x524 (800x480 app area)
  keeps the rail, both readouts, presets and a short table whose lower rows are
  clipped/scrollable as before. No widget leaves the drawable area.

## Limits and ABI gaps

- No Notes integration, copy/save action or shared contract change in this
  pass; that remains a separate opt-in task.
- The table uses the public list widget (the host owns row geometry and
  scroll), not a canvas grid. The app icon and all drawing stay 1-bit.
- Long source values scroll inside the editable field; the target font shrinks
  by a conservative length heuristic so typical decimal results fit without
  font metrics. The minimum result font can still overflow an extreme value
  produced by an out-of-range input.
- No new ABI field/capability is used; `display_refresh` is feature-checked.
  Missing base UI/list pointers are rejected with exit code 2.
- Extreme inputs whose unit-factor product cannot fit int64 are shown as
  `overflow` rather than silently rounded; ordinary conversions and all unit
  factors (including GiB) are exact. `units.c` is unchanged; the 0.2.0 fix is
  the guarded full-factor product in `dec.c`'s `MulInt`.

## Files

| file | purpose |
|---|---|
| `app.c` | Measurement bench UI, category/unit state, presets, settings |
| `units.c/.h` | unit tables and conversion (linear + temperature) |
| `dec.c/.h` | decimal m*10^e helpers (0.2.0 guarded full-factor `MulInt`) |
| `manifest.json` | version 0.2.0; entry `converter.elf`; no permissions |
| `tests/run.sh` | host test runner |
| `tests/test_converter.c` | scripted callbacks, both layouts, persistence, short-API |
| `preview/flow.script`, `preview/flow-landscape.script`, `preview/README.md` | simulator preview flows (no device access) |

## Build, test and package

From the mOS checkout root:

```sh
MOS_SDK=$PWD/sdk python3 mos/toolbox/check_app.py apps/converter --test
bash mos/sdk/build_app.sh -a apps/converter -W
python3 mos/tools/mospkg/mospkg.py pack apps/converter
python3 mos/tools/mospkg/mospkg.py install-check apps/converter/converter.mospkg
```

The host suite can also be run directly: `MOS_SDK=$PWD/sdk sh apps/converter/tests/run.sh`.
It compiles `tests/test_converter.c` with `dec.c` and `units.c` against
`mos/sdk/host/mock_host.h`, includes `app.c` textually and drives the real
callbacks: arithmetic baseline, rail, readouts, presets, Swap, table rows,
settings persistence across relaunch, 684x1216 / 684x1172 / 800x480 / 800x524
layouts, missing `display_refresh`, a short API table, NULL language and an
unusable host. Skipped tests are not counted as passes.

## Update and rollback

- Both versions use the same `converter.*` settings keys; updating to 0.2.0
  keeps saved category and per-category units. No data migration or permission
  change is needed.
- Keep the previous known-good `converter.mospkg` (0.1.0) for rollback. Install
  the new package through the normal Add app/update path; if the bench needs
  rollback, install the previous package again. Settings remain valid in both
  directions.

## Device test plan (not yet run on a device)

1. Install `converter.mospkg` on the Metalio E-Ink 4 Plus and launch from the
   catalog. Confirm the rail, readouts, presets and table fit with no clipping
   in portrait and landscape, and that text/touch targets are usable.
2. Tap every rail entry and one preset in each category; verify the target
   readout, unit headers, preset labels and table rows change with one
   deliberate refresh (no animation or continuous redraw).
3. Type, erase and submit values; use `-`/`+`; cycle From/To and Swap in
   several categories. Confirm invalid text shows `-` and the table shows `?`.
4. Relaunch after changing category and units for several categories; confirm
   category and both units per category return. Check 0.1.0 -> 0.2.0 update and
   0.2.0 -> 0.1.0 rollback keep settings.
5. Return Home, reopen Converter and open a different app; confirm the app
   leaves a usable route Home and back. Review the panel for refresh artifacts,
   legible type and the table row rules.

## Licenses

App source, tests, previews and icon are original to mOS (project license);
`dec.c`/`dec.h`, `units.c`/`units.h` are the existing Converter sources.
LVGL and host/simulator components used only for tooling remain under their
own licenses.
