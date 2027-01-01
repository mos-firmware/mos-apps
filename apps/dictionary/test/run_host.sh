#!/bin/sh
# Host test for the Dictionary app. Run from the repo root (or anywhere: paths
# are resolved from this script).
#
#   apps/dictionary/test/run_host.sh
#
# Uses the system cc; no LVGL, no ESP toolchain. The test needs the generated
# seed at apps/dictionary/assets/seed.mosdict (see README).
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(dirname -- "$here")
repo=$(dirname -- "$(dirname -- "$app")")
out="${TMPDIR:-/tmp}/dictionary_test"

cd "$repo"
cc -std=c99 -Wall -Wextra -Werror -I "$repo/mos/sdk/include" -I "$app" \
    "$app/app.c" "$app/dict_util.c" "$app/dict_json.c" "$app/dict_parse.c" \
    "$app/dict_net.c" "$app/dict_store.c" "$app/dict_inflate.c" \
    "$app/dict_mosdict.c" "$app/dict_serial.c" "$app/dict_license.c" \
    "$here/host_drive.c" -o "$out"
"$out"
