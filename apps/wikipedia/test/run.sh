#!/bin/sh
# Host logic test for apps/wikipedia (gcc + canned Wikipedia replies +
# a real pack built by tools/make_offline_pack.py).
set -eu
dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$(dirname -- "$dir")
root=$(dirname -- "$(dirname -- "$app")")
work="${TMPDIR:-/tmp}/wikipedia_test.$$"
out="$work/wikipedia_test"
packdir="$work/pack"
mkdir -p "$packdir/src"

cat >"$packdir/src/Alpha Article.txt" <<'EOF'
Alpha Article

The quick brown fox studies physics and chemistry. Albert Einstein wrote about
physics and energy, and physics is fun and full of energy, particles and careful
experiments that fill many pages of text.

== History ==

Historians wrote about alpha particles, energy and the long story of physics
in many books. The story continues with more paragraphs so that the reader has
to turn at least one page on the small e-ink screen.

The text keeps going with notes about laboratories, theories and measurements,
so the paginator has real work to do even on the portrait panel.

== Laboratory ==

The laboratory section describes instruments, glassware, notebooks, clocks and
the careful habits of people who measure small changes in the world around them.
Every paragraph adds more lines to the page, and every page must be laid out
with the real font metrics so nothing is clipped or lost at the edge.

Particles move through fields; energy changes form; questions lead to new
experiments. The notes continue with ordinary prose about teaching, writing,
publishing and arguing with colleagues across many countries and decades.

Students read the chapter, copy a few sentences, and return later to the same
place. The book stays useful when the network is far away, when the train goes
through a tunnel, or when the reader simply wants a quieter screen.

== Later years ==

More paragraphs follow about conferences, awards, letters and long walks. The
weather changes, the seasons turn, and the text keeps filling page after page
so the reader can test turning forward, turning back, and resuming after a
relaunch without losing the place.

The final section closes with a short summary of the main ideas and a list of
further reading. It is long enough to need at least one more page on the small
panel, which is exactly what the test needs to observe.
EOF
printf 'German-born physicist who developed the theory of relativity. Alpha Article notes his work.\n\n== Life ==\n\nHe worked in a patent office and later in universities.\n' \
    >"$packdir/src/Albert Einstein.txt"

python3 "$app/tools/make_offline_pack.py" folder --lang fr --name "Test Wiki" \
    --out "$packdir/fr.moswiki" --pack-version 1 "$packdir/src"
python3 "$app/tools/make_offline_pack.py" folder --lang it --name "Test Wiki IT" \
    --out "$packdir/it.moswiki" "$packdir/src"

cc -Wall -Wextra -I"$root/mos/sdk/include" -I"$app" \
    "$dir/host_drive.c" "$app"/wiki_text.c "$app"/wiki_json.c "$app"/wiki_net.c \
    "$app"/wiki_cache.c "$app"/wiki_page.c "$app"/wiki_offline.c "$app"/wiki_links.c -o "$out"
WIKI_TEST_PACK="$packdir/fr.moswiki" WIKI_TEST_PACK2="$packdir/it.moswiki" "$out"
rc=$?
rm -rf "$work"
exit $rc
