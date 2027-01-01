#!/bin/sh
# Companion host suite for lurk: parser, cache, UI input and failure paths.
# Kept separate from the frozen acceptance smoke runner tests/run.sh.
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
    echo "tests/lurk_suite.sh: mOS SDK not found; set MOS_SDK to the SDK directory" >&2
    exit 1
}

out=${TMPDIR:-/tmp}/lurk_suite.$$
trap 'rm -f "$out"' EXIT INT TERM
"${CC:-cc}" -std=c11 -Wall -Wextra -I "$sdk/include" \
    "$app/app.c" "$app/tests/lurk_suite.c" -o "$out"
"$out"
