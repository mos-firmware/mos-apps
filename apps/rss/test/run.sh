#!/bin/sh
# Host logic test for apps/rss (gcc + canned RSS/Atom/HTML replies).
set -eu
dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(dirname -- "$dir")
root=$(dirname -- "$(dirname -- "$app")")
out="${TMPDIR:-/tmp}/rss_test.$$"
cc -std=c99 -Wall -Wextra -I"$root/mos/sdk/include" -I"$app" \
    "$dir/host_drive.c" "$app"/rss_util.c "$app"/rss_html.c "$app"/rss_xml.c \
    "$app"/rss_store.c "$app"/rss_net.c -o "$out"
"$out"
rm -f "$out"
