#!/bin/sh
# Host test wrapper for Read later.
#
#   apps/readlater/tests/run.sh
#
# Keeps the full existing suite in test/run.sh (the original entry point) so
# `python mos/toolbox/check_app.py apps/readlater --test` runs every check:
# queue/parser/storage helpers, cards, stamps, Unread/Done, archive, error and
# empty states at both drawable geometries.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(CDPATH= cd -- "$here/.." && pwd)
exec sh "$app/test/run.sh"
