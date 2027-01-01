#!/bin/sh
# Host tests for Voice Notes: pure helpers plus the real-callback UI suite.
# Needs a C compiler. Exit code 0 = pass; a skipped check is a failure.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(CDPATH= cd -- "$here/.." && pwd)

sdk=${MOS_SDK:-}
if [ -z "$sdk" ]; then
    for candidate in "$app/../../mos/sdk" "$app/../../sdk" "$app/../sdk" "$app/sdk" "${HOME:-}/mos/sdk"; do
        if [ -f "$candidate/include/mos_api.h" ] && [ -f "$candidate/host/mos_host.c" ]; then
            sdk=$candidate
            break
        fi
    done
fi
[ -n "$sdk" ] || {
    echo "tests/run.sh: mOS SDK not found; set MOS_SDK to the SDK directory" >&2
    exit 1
}

core_out=${TMPDIR:-/tmp}/voicenotes_core.$$
ui_out=${TMPDIR:-/tmp}/voicenotes_ui.$$
trap 'rm -f "$core_out" "$ui_out"' EXIT INT TERM

# Pure model: dates, names/paths, listing JSON, sidecars and formatting.
"${CC:-cc}" -std=c99 -O1 -g -Wall -Wextra -Werror -Wno-format-truncation \
    -I "$sdk/include" -I "$app" "$here/test_voicenotes_core.c" "$app/voicenotes_core.c" \
    -o "$core_out"
"$core_out"

# Real-callback suite through mos/sdk/host/mock_host.h: list/empty, naming,
# recording/pause/resume/stop, failures, playback states, delete, relaunch,
# sidecars, attach intent, short API tables and both layouts.
"${CC:-cc}" -std=c99 -O1 -g -Wall -Wextra -Werror -Wno-format-truncation \
    -I "$sdk/include" -I "$app" "$here/test_voicenotes_ui.c" "$app/voicenotes_core.c" \
    -o "$ui_out"
"$ui_out"
