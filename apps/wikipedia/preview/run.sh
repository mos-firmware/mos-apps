#!/bin/sh
# Build the Wikipedia host .so, seed synthetic app-local caches, and run the
# portrait/landscape simulator flows plus both relaunches. No network.
#
#   MOS_SIM=/path/to/mos_sim bash apps/wikipedia/preview/run.sh
#
# Needs a built simulator (mos/sim/build/mos_sim or MOS_SIM) and LVGL 9.5 sources
# used when that simulator was built. Outputs go under
# $MOS_WIKI_PREVIEW_DIR (default /tmp/wikipedia-sim): data-*/ and frames-*/.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(dirname -- "$here")
root=$(dirname -- "$(dirname -- "$app")")
cc=${CC:-cc}
sim=${MOS_SIM:-$root/mos/sim/build/mos_sim}
base=${MOS_WIKI_PREVIEW_DIR:-/tmp/wikipedia-sim}
so=${MOS_WIKI_SO:-$base/wikipedia.so}

[ -x "$sim" ] || {
    printf 'run.sh: missing %s; build mos_sim first (see preview/README.md)\n' "$sim" >&2
    exit 1
}
mkdir -p "$base"

nice -n 10 "$cc" -shared -fPIC -O1 -g -Wall -Wextra -I "$root/mos/sdk/include" \
    "$app"/app.c "$app"/wiki_*.c -o "$so"

run_one() {
    # $1 label, $2 script, $3 size, $4 data dir, $5 frames dir, $6 prefix
    nice -n 10 "$sim" --app "$so" --app-id wikipedia --data "$4" \
        --script "$here/$2" --out "$5" --prefix "$6" --size "$3"
    printf '%s: %s\n' "$1" "$5"
}

stage_data() {
    rm -rf "$1"
    mkdir -p "$1"
    cp -r "$here/seed/wikipedia" "$1/wikipedia"
    rm -rf "$2"
    mkdir -p "$2"
}

portrait_data="$base/data-portrait"
portrait_frames="$base/frames-portrait"
stage_data "$portrait_data" "$portrait_frames"
run_one "portrait flow" flow.script 684x1216 "$portrait_data" "$portrait_frames" wiki

relaunch_frames="$base/frames-relaunch"
rm -rf "$relaunch_frames"
mkdir -p "$relaunch_frames"
run_one "portrait relaunch" relaunch.script 684x1216 "$portrait_data" "$relaunch_frames" wiki-relaunch

landscape_data="$base/data-landscape"
landscape_frames="$base/frames-landscape"
stage_data "$landscape_data" "$landscape_frames"
run_one "landscape flow" flow-landscape.script 800x524 "$landscape_data" "$landscape_frames" wiki-land

landscape_relaunch_data="$landscape_data"
landscape_relaunch_frames="$base/frames-landscape-relaunch"
rm -rf "$landscape_relaunch_frames"
mkdir -p "$landscape_relaunch_frames"
run_one "landscape relaunch" relaunch-landscape.script 800x524 "$landscape_relaunch_data" \
    "$landscape_relaunch_frames" wiki-land-relaunch

# Offline pack flow: a real .moswiki built by the app's PC tool. The simulator
# maps storage under the app data dir, so sd/wikipedia/ lives there too.
pack_data="$base/data-pack"
pack_frames="$base/frames-pack"
rm -rf "$pack_data" "$pack_frames"
mkdir -p "$pack_data/wikipedia/sd/wikipedia"
mkdir -p "$pack_frames"
nice -n 10 python3 "$app/tools/make_offline_pack.py" folder --lang en \
    --name "Preview Offline Wiki" --out "$pack_data/wikipedia/sd/wikipedia/en.moswiki" \
    "$here/seed-pack/articles"
run_one "offline pack flow" pack.script 684x1216 "$pack_data" "$pack_frames" wiki-pack

pack_relaunch_frames="$base/frames-pack-relaunch"
rm -rf "$pack_relaunch_frames"
mkdir -p "$pack_relaunch_frames"
run_one "offline pack relaunch" pack-relaunch.script 684x1216 "$pack_data" \
    "$pack_relaunch_frames" wiki-pack-relaunch
