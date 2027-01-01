#!/bin/sh
# Host smoke test for contacts: compiles the app with the stub API and runs it.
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

out=${TMPDIR:-/tmp}/contacts_host.$$
ui_out=${TMPDIR:-/tmp}/contacts_ui.$$
trap 'rm -f "$out" "$ui_out"' EXIT INT TERM
"${CC:-cc}" -std=c11 -Wall -Wextra -I "$sdk/include" \
    "$sdk/host/mos_host.c" "$app/app.c" "$app/vcard.c" -o "$out"
"$out"

# P2-21 UI callback suite: real callbacks through mos/sdk/host/mock_host.h for
# list/search, new/edit/cancel, multi-phone add/remove, save/write+rename,
# validation, denied/IO/full failures, corrupt/missing/readonly recovery,
# Dial/Message intents, permission/short-API paths and both layouts.
"${CC:-cc}" -std=c99 -O1 -g -Wall -Wextra -Werror -Wno-format-truncation \
    -I "$sdk/include" -I "$app" "$here/test_contacts_ui.c" "$app/vcard.c" \
    -o "$ui_out"
"$ui_out"

# Pure vCard parser/writer plus independent maintainer lossless-import gate.
"${CC:-cc}" -std=c99 -O1 -g -Wall -Wextra -Werror \
    "$here/test_vcard.c" "$app/vcard.c" -o "$out"
"$out"
"${CC:-cc}" -std=c99 -O1 -g -Wall -Wextra -Werror \
    "$here/test_vcard_parameters.c" "$app/vcard.c" -o "$out"
"$out"
