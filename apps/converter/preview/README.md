# Converter preview (Measurement bench, simulator)

`mos_sim` loads the app `.so`; Converter has no file seed, so every run uses a
fresh data directory and a fresh frame directory. Nothing here touches a device
or the firmware `user/` area.

The preview shows the Measurement bench identity: a vertical category rail
(Length, Mass, Temperature, Data, Time), large From/To readouts with the
editable source field and `-`/`+` steppers, Swap in the target header, three
bench presets per category, and the ruled conversion table. The host list rows
draw their hairlines on device; the simulator's LVGL list does not model those
row rules, so the preview frames show the framed list without the per-row rules.

## Build the simulator and the app `.so`

From a mOS checkout on Linux, with LVGL from the firmware tree:

```sh
nice -n 10 cmake -S sim -B mos/sim/build -DMOS_LVGL_DIR=$HOME/mos/os/managed_components/lvgl__lvgl
nice -n 10 cmake --build mos/sim/build -j 8 --target mos_sim
cc -shared -fPIC -O1 -g -Wall -Wextra -I mos/sdk/include apps/converter/app.c -o /tmp/converter_app.so
```

## Portrait 684x1216

Fresh data and frame directories for each run:

```sh
data=$(mktemp -d /tmp/converter-sim-data.XXXXXX)
frames=$(mktemp -d /tmp/converter-sim-frames.XXXXXX)
nice -n 10 mos/sim/build/mos_sim --app /tmp/converter_app.so --app-id converter \
    --data "$data" --script apps/converter/preview/flow.script \
    --out "$frames" --prefix converter
```

## Landscape 800x524

The simulator subtracts the 44 px status bar, so the app sees 800x480 while the
script coordinates use 800x524 screen pixels. The list keeps its rect and the
lower rows are clipped/scrollable as before.

```sh
data=$(mktemp -d /tmp/converter-sim-data.XXXXXX)
frames=$(mktemp -d /tmp/converter-sim-frames.XXXXXX)
nice -n 10 mos/sim/build/mos_sim --app /tmp/converter_app.so --app-id converter \
    --data "$data" --script apps/converter/preview/flow-landscape.script \
    --out "$frames" --prefix converter-land --size 800x524
```

## What the scripts cover

- Both layouts: the five-category rail, initial Length readout and table.
- Bench presets in all five categories: `1 km > mi`, `100 C > F`, `1 lb > g`,
  `1 GB > MiB`, `1 day > h`; each frame shows the unit headers, source value,
  target readout and the current-category table.
- Swap on Length and after typed input on Time; the value is kept while the
  units reverse.
- The `+` stepper and the editable value field (`key delete` at the caret then `text`).

The scripts are the review path; `tests/run.sh` exercises the same callbacks,
the table row contents, settings persistence across relaunch, both geometries
and missing/short optional-API hosts.
