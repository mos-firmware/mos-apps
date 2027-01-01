#!/bin/sh
# Host test wrapper for RSS Digest.
#
#   apps/rss/tests/run.sh
#
# Keeps the full existing suite in test/run.sh (the original entry point) so
# `python mos/toolbox/check_app.py apps/rss --test` runs every check: parser,
# dates/HTML, daily queue/seen/kept/pos stores, fetch/cache, Done/Keep/Skip,
# end state, offline next day, settings, feeds and the identity/landscape
# layout checks.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(CDPATH= cd -- "$here/.." && pwd)
exec sh "$app/test/run.sh"
