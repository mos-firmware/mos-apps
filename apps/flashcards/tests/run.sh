#!/bin/sh
# Host logic test for apps/flashcards (gcc + an in-memory host).
set -eu
dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(dirname -- "$dir")
root=$(dirname -- "$(dirname -- "$app")")
out="${TMPDIR:-/tmp}/flashcards_test.$$"
cc -std=c99 -Wall -Wextra -I"$root/mos/sdk/include" -I"$app" \
    "$dir/host_drive.c" "$app"/fc_text.c "$app"/fc_sched.c "$app"/fc_store.c -o "$out"
"$out"
rm -f "$out"

# Visual/editor/fallback companion checks are required acceptance.
sh "$dir/run_companion.sh"

# Reader capture and actual-file save-failure coverage are required.
sh "$dir/run_capture.sh"
