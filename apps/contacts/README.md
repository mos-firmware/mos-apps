# Contacts

Mos app `contacts` (ABI 2, version 0.1.1).

## What it does

- Offline pocket address book for the public, PC-readable
  `user/contacts/contacts.vcf` file (vCard 3.0, UTF-8, CRLF, no BOM).
- Case-insensitive alphabetic list; search matches contact names and every phone
  number. A contact card shows all numbers (up to 6) with their labels and lets
  the user select the number used by Dial/Message.
- New contact, edit, cancel, add/remove number rows, save, delete with a
  confirmation step, Refresh and Exit.
- Save is transactional: the complete book is written to the sibling
  `user/contacts/.contacts.vcf.tmp`, read back and byte-compared, closed, then
  renamed over the live file. The live file is never truncated or replaced before
  the temp is verified. A disk fingerprint rejects saves after an external
  change.
- Validation: name required (trimmed, max 80 UTF-8 bytes), number max 48 bytes,
  max 6 numbers per contact, blank number rows ignored, and duplicate numbers
  within one contact refused. An edited contact keeps its position; a new contact
  is appended. Renaming derives the `N` property from the new `FN` unless the name
  is unchanged.
- Missing/empty file = an editable empty book; the first save creates
  `user/contacts/` through the public `dir_create`. A malformed, oversized or
  unsupported-parameter import is shown read-only with the parser warning and is
  never overwritten; repair the file externally and tap Refresh to recover.
- Unknown vCard properties are retained (losslessly, including their line
  folding) by the parser; the current UI does not expose arbitrary property
  editing.
- Dial and Message only submit typed `MOS_INTENT_DIAL` /
  `MOS_INTENT_OPEN_SMS_THREAD` requests with the stored TEL text. Nothing is
  sent to a modem and imported text is never interpreted as a command. A missing
  capability/hook, unavailable/unsupported handler, busy/denied submit and a
  stale/completed request id all produce an explicit status message. A contact
  with no number and a TEL longer than the 32-byte intent payload are refused
  before submitting.
- No cellular API is used: the app works unchanged on Wi-Fi-only units; Dial and
  Message simply report when a handler is not installed.
- Up to 64 contacts and a 32 KiB book, matching the public vCard v1 contract.

## Limits / not implemented

- No contact groups, photos, email/address/notes editors, favourites, call
  history, SMS sending or cloud/Google/Exchange sync; no MMS/RCS.
- Imported unknown properties are preserved on edits but cannot be edited or
  removed here. Malformed/unsupported files require an external repair.
- Entries with more than 6 numbers or older files outside the v1 limits are
  read-only rather than partly rewritten.
- Numbers are stored and dialled as written. Normalization and number validation
  belong to the Phone/Messages owners; a host may reject a decimal or formatted
  TEL text and the app keeps the text unchanged.
- The public `user/` file is the only address-book store; there is no private
  fallback.

## ABI gaps found

- `file_rename` has no no-overwrite or fsync/power-loss guarantee, so the app
  verifies the complete temp by read-back and relies on the host rename to
  replace the destination atomically as documented by the ABI.
- A save needs the appended `dir_create` field. On an older host table without
  it the app refuses to save with a clear message, even if the folder already
  exists; it cannot detect that without the hook.
- Intent submission has no "is a handler installed" query; absence is only
  learned from an `MOS_ERR_UNSUPPORTED` submit or an `UNAVAILABLE` outcome, so the
  pending notice is shown optimistically first.

## Independent verification

Run from the mOS repo root on Linux (or a Linux checkout with the SDK):

```sh
set -e
test -f apps/contacts/tests/run.sh
MOS_SDK=$PWD/sdk python3 mos/toolbox/check_app.py apps/contacts --test
bash mos/sdk/build_app.sh -a apps/contacts -W
python3 mos/tools/mospkg/mospkg.py pack apps/contacts
python3 mos/tools/mospkg/mospkg.py install-check apps/contacts/contacts.mospkg
```

`tests/run.sh` keeps the existing parser checks and the frozen independent
lossless-parameter test, and adds `tests/test_contacts_ui.c`: the real callbacks
through `mos/sdk/host/mock_host.h` for list/search, card, new/edit/cancel,
multi-phone add/remove, save (write + verify + rename), duplicate/empty/oversize
validation, injected denied/IO/full failures that preserve the live file,
missing/corrupt/read-only import recovery, Dial/Message outcomes plus stale
id/timeout, permission/short-API paths, and both 684x1216 and 800x524 layouts.

Results from the P2-21 round-2 pass on Linux (`MOS_SDK=$PWD/sdk`):

- `check_app.py apps/contacts --test`: OK, 0 errors; host runner PASS with
  `test_vcard: 116 checks, 0 failures`, the frozen parameter test PASS, and
  `test_contacts_ui.c` PASS (283 checks, 0 failures).
- `mos/sdk/build_app.sh -a apps/contacts -W`: PASS.
- `mospkg.py pack` and `install-check`: PASS (package `contacts.mospkg`).
- Simulator: seeded portrait and 800x524 landscape flows plus relaunch runs
  PASS; see `preview/README.md` for commands, frames and coverage.

The preview flows are in `preview/flow.script` (684x1216),
`preview/flow-landscape.script` (800x524), their relaunch companions, and
synthetic seed data under `preview/seed/contacts/`. The simulator is not the
firmware `user/` runtime; no device file is read or written by these flows.

Maintainer rerun (2026-12-17) from a fresh Linux tree pinned at the
integration base: `MOS_SDK=$PWD/sdk python3 mos/toolbox/check_app.py apps/contacts
--test` passed with 283 UI callback checks and 116 parser checks / 0 failures
plus the frozen parameter test; `bash mos/sdk/build_app.sh -a apps/contacts -W`
produced a 25,644 B ELF; `mospkg.py pack` produced a 17,121 B package and
`install-check` passed. Seeded portrait 684x1216 and landscape 800x524 flows
plus both relaunch runs exited 0; selected frames were reviewed for list,
search, card, edit, save, delete, refusal notices and relaunch without clipping
or empty controls.

SE-001 fixed in 0.1.1. After a failed open, Contacts requires a complete
listing of user/contacts/ with no contacts.vcf entry. A missing directory
can trigger creation of the empty folder and a second listing. Ambiguous
reads open read-only and block save preflight. Refresh after storage recovers.
The verified temporary file and rename path remains unchanged.

## Package update, data preservation and rollback

- The package contains the app ELF, manifest and icon only. Contacts data lives
  in public `user/contacts/contacts.vcf`, outside the package, so updating only
  the Contacts package replaces the app and preserves the address book. The file
  remains readable by Files and by a PC.
- Keep the previous known-good `contacts.mospkg` as the rollback artifact.
  Install it through the normal package updater; the public vCard is untouched by
  the rollback. No migration, private data or automatic rewrite is involved.
- A routine update needs no reboot, reflash, wipe or folder deletion. Verify the
  contact list and the saved file after updating.

## Device test plan

1. Install the package and open Contacts from Home. Confirm the list is shown and
   the count matches `user/contacts/contacts.vcf` (also visible/readable from
   Files and a PC).
2. Seed several cards (one with two numbers, one with none, one decimal number),
   then verify alphabetical order and search by name and by the second number.
3. Open a multi-number card, select the second number, Edit, add a number, Save,
   and confirm the card and status. Return Home, relaunch, and verify the saved
   card and number survived.
4. Try New with empty/whitespace name, an over-long name/number, a duplicate
   number, a seventh number row, and Cancel; verify each message and that the
   live file is unchanged. Edit an existing contact, Cancel, and verify no
   change; Delete, Cancel, then Delete and confirm the list and file.
5. Put a malformed or unsupported-parameter vCard in the public file, relaunch,
   verify the read-only warning and that New/Edit/Delete do not overwrite it;
   repair the file, tap Refresh, and verify recovery. Repeat with the file
   missing to verify the empty hint and first-save folder creation.
6. On a Wi-Fi-only unit with no Phone/Messages app, open a card and invoke Dial
   and Message; verify the explicit "not installed" notice and that the app and
   address book remain usable. On a unit with those apps, verify the predictable
   hand-off to the selected number and the busy/denied/cancelled messages.
7. Update only the Contacts package and verify the same contacts and numbers
   after relaunch. Return Home, open a different app and reopen Contacts to
   confirm resources and callbacks were released.

## Licenses / attribution

- App code, tests and preview seed data: mOS project (first-party), written for
  this task. The preview seed names, numbers and vCards are synthetic.
- No third-party data, artwork or libraries are bundled. The icon is the app
  template asset from the mOS project.
