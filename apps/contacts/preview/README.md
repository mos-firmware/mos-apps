# Contacts preview (simulator, no device access)

`mos_sim` names `<data>/<app-id>` as the app's storage and resolves the app's
`user/contacts/contacts.vcf` under it. For `contacts` the app directory is
`<data>/contacts`, so the synthetic seed is laid out as
`seed/contacts/user/contacts/contacts.vcf` and copied to `<data>/contacts`.
Nothing here reads or writes a real device card or the firmware `user/` area.

## Build the simulator and the app `.so`

From a mOS checkout on Linux (LVGL from the firmware tree):

```sh
nice -n 10 cmake -S sim -B mos/sim/build -DMOS_LVGL_DIR=$HOME/mos/os/managed_components/lvgl__lvgl
nice -n 10 cmake --build mos/sim/build -j 8 --target mos_sim
cc -shared -fPIC -O1 -g -Wall -Wextra -I mos/sdk/include \
    apps/contacts/app.c apps/contacts/vcard.c -o /tmp/contacts_app.so
```

## Portrait 684x1216

Use a fresh data directory for the flow and its frames. Keep that same data
directory for the relaunch (it is the persistence check); use a fresh frame
directory for the relaunch:

```sh
data=$(mktemp -d /tmp/contacts-sim-data.XXXXXX)
frames=$(mktemp -d /tmp/contacts-sim-frames.XXXXXX)
relaunch_frames=$(mktemp -d /tmp/contacts-sim-relaunch.XXXXXX)
cp -r apps/contacts/preview/seed/contacts "$data/contacts"
nice -n 10 mos/sim/build/mos_sim --app /tmp/contacts_app.so --app-id contacts \
    --data "$data" --script apps/contacts/preview/flow.script \
    --out "$frames" --prefix contacts
nice -n 10 mos/sim/build/mos_sim --app /tmp/contacts_app.so --app-id contacts \
    --data "$data" --script apps/contacts/preview/relaunch.script \
    --out "$relaunch_frames" --prefix contacts-relaunch
```

## Landscape 800x524

Fresh data directory again; the simulator subtracts the 44 px status bar, so the
app sees 800x480 while the seed and script coordinates use 800x524:

```sh
data=$(mktemp -d /tmp/contacts-sim-data.XXXXXX)
frames=$(mktemp -d /tmp/contacts-sim-frames.XXXXXX)
relaunch_frames=$(mktemp -d /tmp/contacts-sim-relaunch.XXXXXX)
cp -r apps/contacts/preview/seed/contacts "$data/contacts"
nice -n 10 mos/sim/build/mos_sim --app /tmp/contacts_app.so --app-id contacts \
    --data "$data" --script apps/contacts/preview/flow-landscape.script \
    --out "$frames" --prefix contacts-land --size 800x524
nice -n 10 mos/sim/build/mos_sim --app /tmp/contacts_app.so --app-id contacts \
    --data "$data" --script apps/contacts/preview/relaunch-landscape.script \
    --out "$relaunch_frames" --prefix contacts-relaunch-land --size 800x524
```

## Seed data

All names, numbers and cards are synthetic:

- Ada Lovelace — two numbers (CELL and WORK), used for the card and edit/save
  steps (a third number is added and saved).
- Ben Carter — one number, deleted after the confirm/cancel pair.
- Cleo Marsh — no number; Dial reports that the contact has no phone number.
- Dana Price — decimal `555.0199`, kept verbatim; the host rejects it as a dial
  target rather than the app rewriting it.
- Eli Long — a 33-digit TEL; the app refuses to submit a TEL longer than the
  32-byte intent payload.

## What the scripts cover

- List, name search (with the count and no-match state), contact card with two
  numbers and phone-row selection, Edit, adding a number, Save, delete
  confirmation Cancel then Delete, and the resulting list.
- Intent fallback notices: the simulator's Dial validation rejects Dana's
  decimal text ("Phone rejected the stored TEL text; it was kept unchanged."),
  Cleo has no number, Eli's TEL is over the app's 32-byte payload limit, and a
  valid Ada number shows the optimistic pending notice and then the
  "still waiting for Phone" timeout notice.
- Relaunch scripts open the persisted Ada card: the third number is still there
  and Ben remains deleted.
- Both layouts render list, card, edit, confirmation and notices without clipped
  widgets.

## Simulator limits

`mos_sim` accepts intent submissions but has no Phone/Messages handler process
and never completes a queued request. Therefore the missing-handler notice
("Phone app is not installed on this device.") and the unavailable/busy/denied
outcomes are not reachable in a simulator frame; those paths are asserted with
the real callbacks in `tests/test_contacts_ui.c`. The seeded flow shows the
honest optimistic-pending, still-waiting and app-refusal notices instead.

The generic worker controller does not seed these fixtures or pick the
landscape-specific script; run these seeded flows in separate fresh data/frame
directories for review.
