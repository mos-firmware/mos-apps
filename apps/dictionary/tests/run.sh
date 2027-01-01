#!/bin/sh
# Host test runner for the Dictionary app. The functional suite lives in
# test/host_drive.c and is compiled and executed by test/run_host.sh.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(dirname -- "$here")
exec sh "$app/test/run_host.sh"
