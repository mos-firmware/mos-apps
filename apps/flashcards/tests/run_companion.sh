#!/bin/sh
# Companion host test for apps/flashcards (visual pass coverage).
set -eu
dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(dirname -- "$dir")
root=$(dirname -- "$(dirname -- "$app")")
out="${TMPDIR:-/tmp}/flashcards_companion.$$"
cc -std=c99 -Wall -Wextra -I"$root/mos/sdk/include" -I"$app" \
    "$dir/companion_host_drive.c" "$app"/fc_text.c "$app"/fc_sched.c "$app"/fc_store.c -o "$out"
"$out"
rm -f "$out"
