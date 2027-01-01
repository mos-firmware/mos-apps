#!/bin/sh
# Host smoke test for lurk: compiles the app with the stub API and runs it.
# Needs a C compiler. Exit code 0 = pass.
# The SDK is found via $MOS_SDK, then in the usual checkout locations.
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

out=${TMPDIR:-/tmp}/lurk_host.$$
trap 'rm -f "$out"' EXIT INT TERM
"${CC:-cc}" -std=c11 -Wall -Wextra -I "$sdk/include" \
    "$sdk/host/mos_host.c" "$app/app.c" -o "$out"
"$out"

# Required finite-reader/cache/failure acceptance suite.
sh "$here/lurk_suite.sh"

# Actual serialized fixture files must load through the production cache parser.
fixture_out=${TMPDIR:-/tmp}/lurk_fixture_check.$$
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Wno-unused-function -I "$sdk/include" \
    "$app/tests/check_fixtures.c" -o "$fixture_out"
"$fixture_out" "$app/preview/fixtures"

page_out=${TMPDIR:-/tmp}/lurk_page_check.$$
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Wno-unused-function -I "$sdk/include" \
    "$app/tests/check_page_lines.c" -o "$page_out"
"$page_out"
