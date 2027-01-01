#!/bin/sh
# Host test runner for apps/calculator (POSIX sh; used by check_app.py --test).
set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app_dir=$(CDPATH= cd -- "$script_dir/.." && pwd)
repo_root=$(CDPATH= cd -- "$app_dir/../.." && pwd)

sdk_dir=${MOS_SDK:-"$repo_root/sdk"}
if [ ! -f "$sdk_dir/include/mos_api.h" ]; then
    echo "calculator tests: cannot find mos_api.h under $sdk_dir" >&2
    exit 1
fi

cc_bin=${CC:-cc}
if ! command -v "$cc_bin" >/dev/null 2>&1; then
    cc_bin=gcc
fi
if ! command -v "$cc_bin" >/dev/null 2>&1; then
    echo "calculator tests: no C compiler found (tried \$CC, cc, gcc)" >&2
    exit 1
fi

tmp_bin=${TMPDIR:-/tmp}/test_calc.$$
trap 'rm -f "$tmp_bin"' EXIT HUP INT TERM

"$cc_bin" -std=c99 -Wall -Wextra \
    -I "$sdk_dir/include" -I "$app_dir" \
    "$app_dir/tests/test_calc.c" "$app_dir/calc_engine.c" \
    -o "$tmp_bin"
"$tmp_bin"
