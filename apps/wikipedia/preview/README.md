# Wikipedia preview (simulator, no device access)

`mos_sim` names `<data>/<app-id>` as the app's storage. For `wikipedia` the app
directory is `<data>/wikipedia`, so the synthetic seed is laid out as
`preview/seed/wikipedia/cache/` and copied to `<data>/wikipedia`. Nothing here
reads or writes a device card or the firmware `user/` area.

## Seed

All seed text is synthetic (no real encyclopedia excerpt, no copyrighted
article body):

- `cache/index.txt` — v1 index with one search and one article. The `file`
  fields are app-relative (`cache/s1.txt`, `cache/a1.txt`), matching the app's
  own cache writer.
- `cache/s1.txt` — saved query `Albert Einstein` with two hits: the saved
  article and `Missing Page` (no saved article).
- `cache/a1.txt` — saved article `Albert Einstein` with a synthetic multi-page
  body and two section headings.

The app starts on the Home screen: with no network and no pack the suggestion
card explains `No network in this build.`; the History button opens the Recent
list, where the cached search and saved-copy reader are reachable offline.

The pack flow additionally stages `preview/seed-pack/articles` (`Lantern
Library`, `Harbor Signals`, synthetic text) through `tools/make_offline_pack.py`
as a v2 pack with inline links into
`<data-pack>/wikipedia/sd/wikipedia/en.moswiki`. The simulator maps `sd/...`
under the app data dir, so this mirrors the card's `/wikipedia/`.

## Build the simulator and the app `.so`

From a mOS checkout on Linux (LVGL from the firmware tree), using a
task-owned build directory:

```sh
nice -n 10 cmake -S sim -B /tmp/wiki1217-sim-build \
    -DMOS_LVGL_DIR=$PWD/mos/os/managed_components/lvgl__lvgl
nice -n 10 cmake --build /tmp/wiki1217-sim-build -j 8 --target mos_sim
```

`run.sh` builds the host `.so` itself and stages fresh data.

## Run all seeded flows

```sh
nice -n 10 env MOS_SIM=/tmp/wiki1217-sim-build/mos_sim \
    MOS_WIKI_PREVIEW_DIR=/tmp/wiki1217-preview \
    bash apps/wikipedia/preview/run.sh
```

`run.sh` stages fresh `data-portrait`, `data-landscape` and `data-pack`
directories, then runs:

| flow | script | size | frames |
|---|---|---|---|
| portrait | `flow.script` | 684x1216 | `frames-portrait/wiki-*` |
| portrait relaunch | `relaunch.script` | 684x1216 | `frames-relaunch/wiki-relaunch-*` |
| landscape | `flow-landscape.script` | 800x524 | `frames-landscape/wiki-land-*` |
| landscape relaunch | `relaunch-landscape.script` | 800x524 | `frames-landscape-relaunch/wiki-land-relaunch-*` |
| offline pack | `pack.script` | 684x1216 | `frames-pack/wiki-pack-*` |
| offline pack relaunch | `pack-relaunch.script` | 684x1216 | `frames-pack-relaunch/wiki-pack-relaunch-*` |

The relaunches reuse the same data directory as their first run. The app sees
684x1172 and 800x480 because the simulator reserves the 44 px status bar.

## What the scripts cover

- `wiki-00-home` / `wiki-land-00-home`: Home screen with the section header,
  outlined Next control, no-network message card, History and the footer hint.
- `wiki-00-recents` / `wiki-land-00-recents`: Recent list with the saved article
  (reached via History).
- `wiki-01-recent-article` / `wiki-land-01-recent-article`: saved/offline reader
  opened from Recent.
- `wiki-02-search-results` / `wiki-land-02-search-results`: a saved query
  replays its cached two-hit result set; the status names the missing network.
- `wiki-03-article-reader`, `wiki-04-article-page2`,
  `wiki-05-article-menu` (and the landscape equivalents): reader, page turn,
  and all eight article-menu actions in the 2x4 grid (Resume, Next, Previous,
  Refresh, Edition, Previous article, Home, Back to search).
- `wiki-06-missing-offline` / `wiki-land-06-missing-offline`: tapping the
  uncached second hit shows the honest error screen with Retry/Back.
- `wiki-07-search-no-network` / `wiki-land-07-search-no-network`: Clear then an
  uncached query shows `No network in this build. Recent lists saved articles.`
- `wiki-relaunch-01-resumed` and `wiki-land-relaunch-01-resumed`: the reopened
  saved article resumes at the position saved before leaving the first run
  (`2 / 2` portrait, `2 / 4` landscape).
- `wiki-pack-*`: home card with the suggested `Lantern Library` and a link row
  to `Harbor Signals`; tapping the card opens the article with `Harbor Signals`
  underlined in the body; tapping the underline hops to `Harbor Signals`; the
  menu shows `Offline pack copy | no network needed`, Previous article, Home
  and Back to search; Back returns to the home card and tapping the home link
  row opens `Harbor Signals` directly.
- `wiki-pack-relaunch-*`: search a different word in the same pack and open the
  second article after relaunch.

## Observed results (2026-12-22)

The simulator was built in `sim/build/mos_sim`; the host `.so`
was built from the app sources; all six flows exited 0 (`mos_app_main -> 0`,
ABI 2). Frames were inspected in both geometries: the home card is sized to its
content, link rows are rule-separated with chevrons, inline underlines render
cleanly, no clipped menu actions, no clipped body text, no empty screens, and
the relaunch frames resume at the saved page. On-device ghosting is addressed by
full-screen repaints on keyboard close and every screen rebuild (device check
pending).

## Simulator limits

- **No network**: `MOS_CAP_NET` is off and `http_request(_ex)` returns
  `MOS_ERR_UNSUPPORTED`. The flows therefore show the real no-network/fallback
  states, not a live fetch. The simulator cannot inject HTTP 429 or a 500; those
  paths are covered by the host fake-HTTP suite (`test/run.sh`).
- **Refresh policy**: every frame is a full 1-bit repaint; partial/fast/clean
  waveforms and ghosting only exist on the panel.
- **Fonts**: one Latin family (Montserrat); `ja`/`zh` and device fonts remain
  device checks. The simulator has no on-screen keyboard and no drag gestures
  beyond tap (swipe is covered by the host suite and the device test).
- **Network shapes**: the seed proves UI/cache/relaunch behavior, not live
  Wikimedia acceptance. See the app README for what is untested.
