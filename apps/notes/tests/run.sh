#!/bin/sh
# Host tests for Notes: pure model helpers plus the real-callback UI suite.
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

core_out=${TMPDIR:-/tmp}/notes_core.$$
ui_out=${TMPDIR:-/tmp}/notes_ui.$$
trap 'rm -f "$core_out" "$ui_out"' EXIT INT TERM

# Manifest contract: 0.2.1 keeps id/entry/ABI/permissions and declares both
# the old open intents and the shared-notebook edit intents.
manifest="$app/manifest.json"
if command -v python3 >/dev/null 2>&1; then
    python3 - "$manifest" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as f:
    m = json.load(f)
assert m["version"] == "0.2.1", "version"
assert m["id"] == "notes" and m["entry"] == "notes.elf" and m["abiVersion"] == 2, "identity"
assert m["permissions"] == ["user-read", "user-write"], "permissions"
assert m["intents"] == ["open-daily-note", "open-path", "edit-note", "edit-daily-note"], "intents"
print("manifest: ok (version, permissions, intents)")
PY
else
    for key in '"version": "0.2.1"' '"edit-note"' '"edit-daily-note"' \
               '"open-daily-note"' '"open-path"' '"user-write"'; do
        grep -qF "$key" "$manifest" || {
            echo "tests/run.sh: manifest missing $key" >&2
            exit 1
        }
    done
fi

# Pure model: dates, names, ordering, directory JSON, title/body, quotes/links,
# notebook path validation and frontmatter detection.
"${CC:-cc}" -std=c99 -O1 -g -Wall -Wextra -Werror -Wno-format-truncation \
    -I "$sdk/include" -I "$app" "$here/test_notes_core.c" "$app/notes_core.c" -o "$core_out"
"$core_out"

# Real-callback suite through mos/sdk/host/mock_host.h: list/search, create/edit/
# autosave/relaunch, daily notes, intents (OK/cancel/stale/busy/missing/old
# host), quote capture, edit-note/edit-daily-note in-place nested edits,
# CREATE_NEW creation on save, frontmatter read-only refusal and deferred
# RETURN_TO_ORIGIN OK/CANCELLED/FAILED/once-only timing, annotation/link
# states, storage/permission/IO/full/short-write recovery, short API tables
# and both layouts.
"${CC:-cc}" -std=c99 -O1 -g -Wall -Wextra -Werror -Wno-format-truncation \
    -I "$sdk/include" -I "$app" "$here/test_notes_ui.c" "$app/notes_core.c" -o "$ui_out"
"$ui_out"
