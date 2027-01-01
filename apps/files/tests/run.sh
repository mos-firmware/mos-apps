#!/bin/sh
# Host test for apps/files: directory JSON, path helpers and the mock-host
# browsing, error, viewer and library flows.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(dirname -- "$here")
root=$(dirname -- "$(dirname -- "$app")")
cc=${CC:-cc}
out="${TMPDIR:-/tmp}/files_test.$$"
archive_out="${TMPDIR:-/tmp}/files_test_archive.$$"
trap 'rm -f "$out" "$archive_out"' EXIT INT TERM

"$cc" -std=c99 -O1 -Wall -Wextra -Werror -Wno-format-truncation \
    -I "$root/mos/sdk/include" -I "$app" \
    "$here/test_files.c" "$app/files_core.c" -o "$out"
"$out"

# P2-02 companion suite: containment/helpers, intents, confirmed mutations,
# permission/IO failures, short API and both portrait/landscape callbacks.
"$cc" -std=c99 -O1 -Wall -Wextra -Werror -Wno-format-truncation \
    -I "$root/mos/sdk/include" -I "$app" \
    "$here/test_files_archive.c" "$app/files_core.c" -o "$archive_out"
"$archive_out"
