#!/bin/sh
# Builds the preview-only capture shim and runs the deterministic portrait +
# landscape capture flows in the desktop simulator (fresh data dirs).
# Run from the repo root after the simulator exists:
#   sh apps/flashcards/preview/run_capture_preview.sh
set -eu
dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(dirname -- "$dir")
root=$(dirname -- "$(dirname -- "$app")")
outdir="${TMPDIR:-/tmp}/flashcards_capture_preview.$$"
so="$outdir/flashcards_capture.so"
mkdir -p "$outdir/data-portrait" "$outdir/data-landscape" "$outdir/frames"
cc -shared -fPIC -O1 -I"$root/mos/sdk/include" "$dir/capture_intent_shim.c" \
    "$app"/fc_text.c "$app"/fc_sched.c "$app"/fc_store.c -o "$so"
"$root"/mos/sim/build/mos_sim --app "$so" --app-id flashcards \
    --data "$outdir/data-portrait" --size 684x1216 \
    --script "$dir/flow-capture.script" --out "$outdir/frames"
"$root"/mos/sim/build/mos_sim --app "$so" --app-id flashcards \
    --data "$outdir/data-landscape" --size 800x524 \
    --script "$dir/flow-capture-landscape.script" --out "$outdir/frames"
echo "frames: $outdir/frames"
