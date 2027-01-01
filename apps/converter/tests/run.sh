#!/bin/sh
# Host test for the Converter measurement bench.
# Compiles the scripted test (which includes app.c) with the decimal and unit
# tables against mos/sdk/host/mock_host.h and runs it. Exit code 0 = pass.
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

out=${TMPDIR:-/tmp}/converter_host.$$
trap 'rm -f "$out"' EXIT INT TERM

# Real callbacks through mos/sdk/host/mock_host.h: decimal conversion baseline,
# category rail, readout, presets, Swap, ruled table rows, settings
# persistence across relaunch, both layouts, and missing/short optional ABI.
"${CC:-cc}" -std=c99 -O1 -g -Wall -Wextra -Werror -Wno-format-truncation \
    -I "$sdk/include" -I "$app" \
    "$here/test_converter.c" "$app/dec.c" "$app/units.c" -o "$out"
"$out"
