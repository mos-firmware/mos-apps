#!/bin/sh
# Host test for timer: compiles the scripted mock-host test and runs it.
# Needs a C compiler. Exit code 0 = pass.
# The SDK is found via $MOS_SDK, then in the usual checkout locations.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(CDPATH= cd -- "$here/.." && pwd)

sdk=${MOS_SDK:-}
if [ -z "$sdk" ]; then
    for candidate in "$app/../../mos/sdk" "$app/../../sdk" "$app/../sdk" "$app/sdk" "${HOME:-}/mos/sdk"; do
        if [ -f "$candidate/include/mos_api.h" ] && [ -f "$candidate/host/mock_host.h" ]; then
            sdk=$candidate
            break
        fi
    done
fi
[ -n "$sdk" ] || {
    echo "tests/run.sh: mOS SDK not found; set MOS_SDK to the SDK directory" >&2
    exit 1
}

out=${TMPDIR:-/tmp}/timer_host.$$
trap 'rm -f "$out"' EXIT INT TERM
"${CC:-cc}" -std=c99 -Wall -Wextra -I "$sdk/include" -I "$app" \
    "$app/tests/test_timer.c" "$app/timer_core.c" -o "$out"
"$out"
