#!/bin/sh
# Host tests for Audiobooks.
# Needs a C compiler. Exit code 0 = pass; a skipped check is a failure.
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

out=${TMPDIR:-/tmp}/audiobooks_host.$$
trap 'rm -f "$out"' EXIT INT TERM

# One real-callback harness (mos/sdk/host/mock_host.h) includes the app modules
# textually so it can inspect the parser and the recorded widgets.
"${CC:-cc}" -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-format-truncation \
    -I "$sdk/include" -I "$sdk/host" -I "$app" \
    "$here/host_drive.c" -o "$out"
"$out"
