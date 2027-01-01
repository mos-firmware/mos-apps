#!/bin/sh
# Reader capture + real-file store fault tests for apps/flashcards.
# Run: sh apps/flashcards/tests/run_capture.sh
set -eu
dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(dirname -- "$dir")
root=$(dirname -- "$(dirname -- "$app")")
out="${TMPDIR:-/tmp}/flashcards_capture.$$"
cc -std=c99 -Wall -Wextra -I"$root/mos/sdk/include" -I"$app" \
    "$dir/capture_host_drive.c" "$app"/fc_text.c "$app"/fc_sched.c "$app"/fc_store.c -o "$out"
"$out"
rm -f "$out"

fault="${TMPDIR:-/tmp}/flashcards_filefault.$$"
cc -std=c99 -Wall -Wextra -I"$root/mos/sdk/include" -I"$app" \
    "$dir/store_file_fault_test.c" "$app"/fc_text.c "$app"/fc_sched.c "$app"/fc_store.c \
    -o "$fault"
"$fault"
rm -f "$fault"
