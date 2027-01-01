#!/bin/sh
# Build and run the MP3 player host test on any host with a C compiler.
#
#   apps/mp3player/test/run.sh
#
# Needs only mos/sdk/include/mos_api.h and mos/sdk/host/mos_host.c. No device, no
# ESP-IDF, no network, no audio hardware.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(dirname -- "$here")
root=$(dirname -- "$(dirname -- "$app")")
cc=${CC:-cc}
out=${TMPDIR:-/tmp}/mp3player_test.$$
out_host=${TMPDIR:-/tmp}/mp3player_sdk_host.$$
trap 'rm -f "$out" "$out_host"' EXIT INT TERM

# 1. Scripted harness: in-memory card, mock audio, widgets, settings.
# shellcheck disable=SC2086
"$cc" -std=c99 -Wall -Wextra -Werror -O1 -I "$root/mos/sdk/include" -I "$app" \
    "$here/host_drive.c" "$app"/mp3_util.c "$app"/mp3_lib.c "$app"/mp3_player.c \
    -o "$out"
"$out"

# 2. The SDK's minimal call-logging harness must also load the app cleanly.
#    It has no audio group and an empty dir_list, which exercises the
#    "audio unavailable" and "empty library" paths.
# shellcheck disable=SC2086
"$cc" -std=c99 -Wall -Wextra -I "$root/mos/sdk/include" -I "$app" \
    "$root/mos/sdk/host/mos_host.c" "$app"/app.c "$app"/mp3_util.c "$app"/mp3_lib.c \
    "$app"/mp3_player.c -o "$out_host"
"$out_host" > /dev/null
