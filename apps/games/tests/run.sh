#!/bin/sh
# Host test for apps/games (chess puzzles, sudoku and Snake).
#
#   sh apps/games/tests/run.sh
#
# Needs only mos/sdk/include/mos_api.h and the shared mock host in
# mos/sdk/host/mock_host.h. No device, no ESP-IDF.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(dirname -- "$here")
root=$(dirname -- "$(dirname -- "$app")")
cc=${CC:-cc}
out="${TMPDIR:-/tmp}/games_test.$$"
out_properties="${TMPDIR:-/tmp}/games_properties.$$"
trap 'rm -f "$out" "$out_properties"' EXIT INT TERM

"$cc" -std=c99 -O1 -Wall -Wextra -Werror -Wno-format-truncation \
    -I "$root/mos/sdk/include" -I "$app" \
    "$here/test_games.c" "$app/chess.c" "$app/sudoku.c" "$app/layout.c" \
    "$app/puzzles.c" "$app/snake.c" "$app/pong.c" "$app/chase.c" "$app/swarm.c" \
    "$app/solitaire.c" "$app/mines.c" \
    -o "$out"
"$out"

# Independent reference properties: first-open closure, deck conservation/moves.
"$cc" -std=c11 -O1 -Wall -Wextra -Werror -I "$app" \
    "$here/independent_rules.c" "$app/mines.c" "$app/solitaire.c" -o "$out_properties"
"$out_properties"

# Real-file persistence and rename/short-write failure preservation.
# Retain this tiny per-run scratch directory as failure evidence.
out_save="${TMPDIR:-/tmp}/games_save_faults.$$"
save_dir=$(mktemp -d "${TMPDIR:-/tmp}/games-save-faults.XXXXXX")
"$cc" -std=c99 -O1 -Wall -Wextra -Werror -Wno-format-truncation \
    -I "$root/mos/sdk/include" -I "$app" "$here/test_save_faults.c" \
    "$app/chess.c" "$app/sudoku.c" "$app/layout.c" "$app/puzzles.c" \
    "$app/snake.c" "$app/pong.c" "$app/chase.c" "$app/swarm.c" \
    "$app/solitaire.c" "$app/mines.c" -o "$out_save"
"$out_save" "$save_dir"
