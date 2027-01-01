#!/bin/sh
# check_app.py --test runs tests/run.sh. The host suite lives in test/run.sh;
# this wrapper runs it unchanged (parser, mapping, real-callback UI/audio mocks,
# old/short hosts and both layouts). Skipped tests do not pass.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec sh "$(dirname -- "$here")/test/run.sh" "$@"
