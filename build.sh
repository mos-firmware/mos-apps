#!/usr/bin/env bash
# Compile and package apps into dist/. Needs the ESP-IDF RISC-V compiler.
#   ./build.sh            # every app
#   ./build.sh notes rss  # only these
set -euo pipefail
cd "$(dirname "$0")"
[ -f mos/sdk/build_app.sh ] || { echo "mos/ is empty. Run: git submodule update --init" >&2; exit 1; }
mkdir -p dist
[ $# -gt 0 ] || set -- $(cd apps && ls -d */ | tr -d /)
for id in "$@"; do
    bash mos/sdk/build_app.sh -q -a "apps/$id" -W -o "apps/$id/$id.elf" >/dev/null
    python3 mos/tools/mospkg/mospkg.py pack "apps/$id" >/dev/null
    python3 mos/tools/mospkg/mospkg.py install-check "apps/$id/$id.mospkg" >/dev/null
    cp "apps/$id/$id.mospkg" dist/
    echo "built dist/$id.mospkg"
done
