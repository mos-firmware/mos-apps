#!/bin/sh
# Companion preview runner for Lurk (portrait or landscape). Does not touch repo data.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(CDPATH= cd -- "$here/.." && pwd)
repo=$(CDPATH= cd -- "$app/../.." && pwd)
mode=${1:-portrait}
case "$mode" in
    portrait)
        size=684x1216
        script="$here/flow.script"
        prefix=lurk-portrait
        ;;
    landscape)
        size=800x524
        script="$here/flow-landscape.script"
        prefix=lurk-landscape
        ;;
    *)
        echo "usage: preview/run.sh [portrait|landscape]" >&2
        exit 2
        ;;
esac
sim="$repo/mos/sim/build/mos_sim"
[ -x "$sim" ] || {
    echo "simulator missing: run mos/sim/run.sh home first" >&2
    exit 1
}
work="${TMPDIR:-/tmp}/lurk-preview-$mode.$$"
mkdir -p "$work/data/lurk" "$work/frames" "$work/apps"
cp "$here"/fixtures/* "$work/data/lurk/"
cc -shared -fPIC -O1 -Wall -Wextra -I "$repo/mos/sdk/include" \
    "$app/app.c" -o "$work/apps/lurk.so"
"$sim" --app "$work/apps/lurk.so" --app-id lurk --data "$work/data" \
    --size "$size" --script "$script" --out "$work/frames" --prefix "$prefix"
echo "frames: $work/frames"
