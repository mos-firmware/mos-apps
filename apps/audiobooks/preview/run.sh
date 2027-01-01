#!/bin/sh
# Build the Audiobooks host .so, seed a fresh card, and run the simulator flows.
#
#   bash apps/audiobooks/preview/run.sh
#
# Needs a built simulator (MOS_SIM, default mos/sim/build/mos_sim) and LVGL 9.5
# sources only to build it. The app .so is compiled from the same sources the
# device ELF uses. Synthetic data lives under seed/audiobooks and is never a
# real device card.
#
# Outputs (override with MOS_AUDIOBOOKS_FRAMES / _DATA / _SO):
#   /tmp/audiobooks-sim/frames/audiobooks-*.png
#   /tmp/audiobooks-sim/relaunch/audiobooks-relaunch-*.png
#   /tmp/audiobooks-sim/land-frames/audiobooks-land-*.png
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(dirname -- "$here")
root=$(dirname -- "$(dirname -- "$app")")
cc=${CC:-cc}
sim=${MOS_SIM:-$root/mos/sim/build/mos_sim}
base=${MOS_AUDIOBOOKS_DATA:-/tmp/audiobooks-sim}
frames=${MOS_AUDIOBOOKS_FRAMES:-/tmp/audiobooks-sim/frames}
relaunch=${MOS_AUDIOBOOKS_RELAUNCH:-/tmp/audiobooks-sim/relaunch}
land_frames=${MOS_AUDIOBOOKS_LAND_FRAMES:-/tmp/audiobooks-sim/land-frames}
so=${MOS_AUDIOBOOKS_SO:-/tmp/audiobooks-sim/audiobooks.so}

[ -x "$sim" ] || {
    printf 'run.sh: missing %s; build mos_sim first (see README)\n' "$sim" >&2
    exit 1
}

rm -rf "$base"
mkdir -p "$base" "$frames" "$relaunch" "$land_frames" "$(dirname -- "$so")"
"$cc" -shared -fPIC -O1 -g -Wall -Wextra -I "$root/mos/sdk/include" \
    "$app/app.c" "$app/ab_util.c" "$app/ab_json.c" "$app/ab_book.c" \
    "$app/ab_store.c" "$app/ab_audio.c" -o "$so"

seed="$base/data"
mkdir -p "$seed"
cp -R "$here/seed/audiobooks" "$seed/audiobooks"

# Portrait flow, then relaunch on the same data (stamp persistence).
"$sim" --app "$so" --script "$here/flow.script" --out "$frames" \
    --prefix audiobooks --app-id audiobooks --data "$seed"
"$sim" --app "$so" --script "$here/relaunch.script" --out "$relaunch" \
    --prefix audiobooks-relaunch --app-id audiobooks --data "$seed"

# Landscape flow on a fresh data directory.
land="$base/land-data"
mkdir -p "$land"
cp -R "$here/seed/audiobooks" "$land/audiobooks"
"$sim" --app "$so" --script "$here/flow-landscape.script" --out "$land_frames" \
    --prefix audiobooks-land --app-id audiobooks --data "$land" --size 800x524

printf 'frames: %s (relaunch %s, landscape %s)\n' "$frames" "$relaunch" "$land_frames"
