# Lurk previews

The simulator has no network and no app data by default. These scripts use a
small saved fixture (two subscriptions, a cached feed, cached threads and one
kept thread) so the real app renders and accepts simulator input.

1. Build the simulator once (on Linux/Linux):

   ```sh
   mos/sim/run.sh home
   ```

2. From the mOS repo root, build and run one orientation:

   ```sh
   sh apps/lurk/preview/run.sh portrait
   sh apps/lurk/preview/run.sh landscape
   ```

   `run.sh` compiles `apps/lurk/app.c` as a host `.so` against `mos/sdk/include`,
   copies `preview/fixtures/*` into a fresh `<data>/lurk/` directory, and runs
   `mos/sim/build/mos_sim` with `--size 684x1216` plus `preview/flow.script` or
   `--size 800x524` plus `preview/flow-landscape.script`.

Equivalent manual command (replace `<work>` with any writable directory):

```sh
mkdir -p <work>/data/lurk <work>/frames <work>/apps
cp apps/lurk/preview/fixtures/* <work>/data/lurk/
cc -shared -fPIC -O1 -Wall -Wextra -I mos/sdk/include \
   apps/lurk/app.c -o <work>/apps/lurk.so
mos/sim/build/mos_sim --app <work>/apps/lurk.so --app-id lurk \
   --data <work>/data --size 684x1216 \
   --script apps/lurk/preview/flow.script \
   --out <work>/frames --prefix lurk-portrait
```

The simulator leaves `MOS_CAP_NET` off, so tapping **Update** deliberately
shows the offline path while preserving the cached snapshot. The scripts use
real `tap` and `text` input only; they do not inject state through the UI.

Layout coordinates (screen coordinates include the 44 px status bar):

- content rows: `y = 146 + 68*i`, portrait `x = 342`, landscape `x = 400`;
- portrait bottom bar `y = 1180`, landscape bottom bar `y = 488`;
- portrait 6/5/4/2-button centers: `63,174,285,396,507,618` /
  `74,207,340,473,606` / `91,258,425,592` / `175,509`;
- landscape 6/5/4/2-button centers: `73,203,333,463,593,723` /
  `86,242,398,554,710` / `106,302,498,694` / `204,596`.
