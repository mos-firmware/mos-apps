#!/bin/sh
# Build the Music host .so, seed a fresh card, and run the simulator flow.
#
#   bash apps/mp3player/preview/run.sh
#
# Needs a built simulator (mos/sim/build/mos_sim) and LVGL 9.5 sources. Build it
# once from the repo root with:
#   cmake -S sim -B mos/sim/build \
#       -DMOS_LVGL_DIR=$HOME/mos/os/managed_components/lvgl__lvgl
#   cmake --build mos/sim/build -j8 --target mos_sim
#
# Outputs: $MOS_MUSIC_FRAMES/music-*.png (default /tmp/mp3player-sim/frames).
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(dirname -- "$here")
root=$(dirname -- "$(dirname -- "$app")")
cc=${CC:-cc}
sim=${MOS_SIM:-$root/mos/sim/build/mos_sim}
out=${MOS_MUSIC_FRAMES:-/tmp/mp3player-sim/frames}
data=${MOS_MUSIC_DATA:-/tmp/mp3player-sim/data}
so=${MOS_MUSIC_SO:-/tmp/mp3player-sim/mp3player.so}

[ -x "$sim" ] || {
    printf 'run.sh: missing %s; build mos_sim first (see README)\n' "$sim" >&2
    exit 1
}

rm -rf "$data" "$out"
mkdir -p "$data/mp3player/user/music/Albums" "$data/mp3player/user/music/Long" "$out" \
    "$(dirname -- "$so")"
printf 'simulated mp3\n' > "$data/mp3player/user/music/01_Intro.mp3"
printf 'simulated mp3\n' > "$data/mp3player/user/music/02_The_Quiet_Hour.mp3"
printf 'simulated mp3\n' > "$data/mp3player/user/music/Albums/03_Deep_Cut.mp3"
i=1
while [ "$i" -le 19 ]; do
    printf 'simulated mp3\n' > "$data/mp3player/user/music/Long/Track_$(printf '%02d' "$i").mp3"
    i=$((i + 1))
done

# shellcheck disable=SC2086
"$cc" -shared -fPIC -O1 -g -Wall -Wextra -I "$root/mos/sdk/include" \
    "$app"/app.c "$app"/mp3_util.c "$app"/mp3_lib.c "$app"/mp3_player.c -o "$so"

"$sim" --app "$so" --script "$here/flow.script" --out "$out" --prefix music \
    --app-id mp3player --data "$data"
