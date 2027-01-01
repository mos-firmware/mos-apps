#!/bin/sh
# Host test wrapper for Wikipedia.
#
#   apps/wikipedia/tests/run.sh
#
# Keeps the full existing suite in test/run.sh (the original entry point) so
# `python mos/toolbox/check_app.py apps/wikipedia --test` runs every check: URL and
# parser shapes, search/article/cache/offline/429/malformed-JSON/relaunch states,
# UI screens, cache eviction and atomic save, and both drawable geometries.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(CDPATH= cd -- "$here/.." && pwd)
exec sh "$app/test/run.sh"
