#!/bin/sh
# check_app.py --test runs tests/run.sh. Music's host suite lives in
# test/run.sh (single-source seed/mock harness); this wrapper runs it unchanged.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec sh "$(dirname -- "$here")/test/run.sh" "$@"
