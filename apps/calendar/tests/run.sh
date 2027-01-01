#!/bin/sh
# Host functional tests for calendar: pure date math plus scripted UI flows
# against the shared mock host harness. Needs a C compiler.
# Set MOS_SDK to the mOS SDK directory if it is not found near this app.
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

cc="${CC:-cc}"
out_core=${TMPDIR:-/tmp}/calendar_core.$$
out_ui=${TMPDIR:-/tmp}/calendar_ui.$$
trap 'rm -f "$out_core" "$out_ui"' EXIT INT TERM

"$cc" -std=c11 -Wall -Wextra -Werror -I "$app" \
    "$here/test_calendar_core.c" "$app/calendar_core.c" -o "$out_core"
"$out_core"

"$cc" -std=c11 -Wall -Wextra -Werror -I "$sdk/include" -I "$sdk/host" -I "$app" \
    "$here/test_calendar_ui.c" "$app/calendar_core.c" -o "$out_ui"
"$out_ui"
