#!/bin/sh
# Build and run the Vault host tests on any machine with a C compiler.
#
#   apps/vault/test/run.sh
#
# Needs only mos/sdk/include/mos_api.h. No device, no ESP-IDF, no network.
# Each scenario runs in its own process so the app's statics start clean.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(dirname -- "$here")
root=$(dirname -- "$(dirname -- "$app")")
cc=${CC:-cc}
out=${TMPDIR:-/tmp}/vault_test.$$

# shellcheck disable=SC2086
"$cc" -std=c99 -Wall -Wextra -Werror -O1 -I "$root/mos/sdk/include" -I "$app" \
    "$here/host_drive.c" "$app"/app.c "$app"/vault_md.c "$app"/vault_index.c \
    "$app"/vault_render.c "$app"/vault_state.c "$app"/vault_util.c -o "$out"

status=0
for scenario in unit scan browse note search missing nostorage empty unreadable ambig legacy \
                daily dailymissing pages fidelity handoff legacyimport legacywritefail; do
    printf '%-14s ' "$scenario"
    if "$out" "$scenario" > "$out.$scenario.log" 2>&1; then
        tail -n 1 "$out.$scenario.log" | sed 's/^/pass  /'
    else
        cat "$out.$scenario.log"
        status=1
        break
    fi
done
rm -f "$out" "$out".*.log
exit $status
