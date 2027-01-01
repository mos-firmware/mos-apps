#!/usr/bin/env bash
# Run every host test that needs only a C compiler. No device, no ESP-IDF.
#   ./run_tests.sh            # all
#   ./run_tests.sh notes      # only suites whose path contains "notes"
set -uo pipefail
cd "$(dirname "$0")"
[ -f mos/sdk/include/mos_api.h ] || { echo "mos/ is empty. Run: git submodule update --init" >&2; exit 1; }
export MOS_SDK="$PWD/mos/sdk"
logs=$(mktemp -d); trap 'rm -rf "$logs"' EXIT
mapfile -t suites < <(find apps -path '*/tests/run*.sh' | grep -F -- "${1:-}" | sort)
[ "${#suites[@]}" -gt 0 ] || { echo "no matching tests" >&2; exit 1; }
run_one() {
    log="$2/$(echo "$1" | tr / _)"
    if timeout 300 bash "$1" >"$log" 2>&1; then echo "PASS $1"
    else echo "FAIL $1"; tail -n 25 "$log" | sed 's/^/     /'; fi
}
export -f run_one
printf '%s\n' "${suites[@]}" | xargs -P "${JOBS:-4}" -I{} bash -c 'run_one "$1" "$2"' _ {} "$logs" | tee "$logs/result"
! grep -q '^FAIL' "$logs/result"
