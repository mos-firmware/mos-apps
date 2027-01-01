#!/bin/sh
# Build and run the Read later host test on any host with a C compiler.
#
#   apps/readlater/test/run.sh
#
# Needs only mos/sdk/include/mos_api.h. No device, no ESP-IDF, no network.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(dirname -- "$here")
root=$(dirname -- "$(dirname -- "$app")")

sdk=${MOS_SDK:-}
if [ -z "$sdk" ]; then
    for candidate in "$root/sdk" "$app/../../mos/sdk" "$app/../../sdk" "$app/../sdk" "$app/sdk"; do
        if [ -f "$candidate/include/mos_api.h" ]; then
            sdk=$candidate
            break
        fi
    done
fi
[ -n "$sdk" ] || {
    echo "test/run.sh: mOS SDK not found; set MOS_SDK to the SDK directory" >&2
    exit 1
}

cc=${CC:-cc}
out=${TMPDIR:-/tmp}/readlater_test.$$

# shellcheck disable=SC2086
"$cc" -std=c99 -Wall -Wextra -Werror -O1 -I "$sdk/include" -I "$app" \
    "$here/host_drive.c" "$app"/rl_text.c "$app"/rl_queue.c "$app"/rl_page.c "$app"/rl_state.c \
    -o "$out"
"$out"
status=$?
rm -f "$out"
exit $status
