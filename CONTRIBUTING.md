# Contributing to the apps

The most useful thing right now is **using one app on your device with the serial log open** and fixing
what breaks. [Debugging](https://github.com/mos-firmware/mos/blob/main/docs/DEBUGGING.md) explains logs and memory.

Questions and ideas go in [Discussions](https://github.com/mos-firmware/mos/discussions) in the `mos` repository.
AI agents: see [AGENTS.md](AGENTS.md).

## Fixing an app

1. Work inside `apps/<id>/` only. Apps never include each other's code.
2. Add a test for the bug where you can, then run `./run_tests.sh <id>`.
3. Run `python3 mos/toolbox/check_app.py apps/<id>`.
4. Build it, install it, and check it opens, closes, and opens again. Then open a different app.
5. Raise the version in `manifest.json`. The device only offers updates when the package changes.

If you need something the system does not offer, open an issue in `mos` instead of working around it.

## Watch out for

- **Stack size.** `mos_app_main` and callbacks run on a 16 KB stack. Make large buffers `static`, not local.
- **Background tasks.** Anything you start must stop when the app closes, or no other app can open.
- **Widgets.** Never change them from a background task. Drawing on a canvas is safe.
- **People's files.** If a save fails, the old file must survive.
- **Refreshes.** Never clear the whole screen for a small change; it flashes.

The reasons, and the rest of the rules, are in [docs/APP-DEVELOPMENT.md](docs/APP-DEVELOPMENT.md).

## A new app

You do not need permission or a place in this repository. Create it anywhere:

```sh
python3 mos/toolbox/new_app.py my-app --name "My App" --out ~/code
```

Share the `.mospkg` from your own repository. We add apps here only when someone commits to looking
after them.

## Branches and releases

- **`main` is the development branch.** It must always build and pass the tests, but it can still have bugs.
- All changes arrive by pull request from a short-lived branch or a fork.
- **A release is a tag** on `main`, such as `v0.1.0-alpha.1`, made only after it has been tried on a real
  device. There are no releases yet.
- Once people depend on a release, fixes for it go on a `release/0.1` branch while `main` moves on.

## Looking after an app

Every app needs an owner. After a few good fixes, ask in an issue. You will get merge rights for that
app, and it can move to its own repository if you prefer.
