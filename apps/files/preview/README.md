# Files preview (simulator, no device access)

Seed the simulator's app-local fixture tree (the simulator is **not** the
firmware `user/` runtime; see the app README gate list) and run the two flows:

```sh
# from repo root, using a temporary simulator data directory
files_data=$(mktemp -d /tmp/files-sim-data.XXXXXX)
cp -r apps/files/preview/seed/files "$files_data/files"
cp -r apps/files/preview/seed/shared "$files_data/shared"
cc -shared -fPIC -O1 -I mos/sdk/include apps/files/app.c apps/files/files_core.c \
    -o /tmp/files_app.so
mos/sim/build/mos_sim --app /tmp/files_app.so --app-id files \
    --data "$files_data" --script apps/files/preview/flow.script \
    --out /tmp/files-sim-frames --prefix files
files_data=$(mktemp -d /tmp/files-sim-data.XXXXXX)
cp -r apps/files/preview/seed/files "$files_data/files"
cp -r apps/files/preview/seed/shared "$files_data/shared"
mos/sim/build/mos_sim --app /tmp/files_app.so --app-id files \
    --data "$files_data" --script apps/files/preview/flow-landscape.script \
    --out /tmp/files-sim-frames --prefix files-land --size 800x524
```

Portrait is 684x1216; landscape is 800x524 (the simulator subtracts the 44 px
status bar, so app coordinates are 684x1172 and 800x480). Both scripts cover
browse, shared read-only open, empty folder, text open/paging/back, new folder
confirm-cancel and existing-name error, rename/move/delete confirm-cancel, move
missing-destination error, successful rename/move/delete and Close. The seed
contains only synthetic text files; nothing touches a device or real SD card.

The generic worker controller does not seed these fixtures or select the
landscape-specific script. Its empty preview frames are insufficient evidence;
run these seeded flows in separate fresh data and frame directories for review.
