# For AI coding agents

Apps for mOS, in C, compiled against `mos/sdk/include/mos_api.h` (the `mos` folder is a submodule). The person you
work for is responsible for what you submit. Read [CONTRIBUTING.md](CONTRIBUTING.md) first; its rules apply to you too.

## Find your way

`docs/APP-DEVELOPMENT.md` is the guide. For one app, read `apps/<id>/README.md` and work only inside `apps/<id>/`.
Apps never include each other's code.

## Check your work (Linux)

```sh
git submodule update --init
./run_tests.sh <id>
python3 mos/toolbox/check_app.py apps/<id>
mos/sim/preview_app.sh apps/<id>      # writes PNG files; look at them
./build.sh <id>                       # needs ESP-IDF 6.1
```

## Never

- Change files under `mos/`. If the system is missing something, open an issue in the `mos` repository.
- Include system or LVGL headers in an app. Only the app interface is stable.
- Use a newer interface field without checking `MOS_HAS_FIELD`.
- Say something works on the device when only PC tests or the simulator ran.
- Commit passwords, tokens or real personal notes as sample data.

## Common mistakes

- Large local arrays. Apps start on a 16 KB stack. Make big buffers `static`.
- Background tasks that keep running after the app closes. No other app can open until they stop.
- Changing widgets from a background task. Set a flag and update them on the UI side.
- Overwriting a file in place. Write a temporary file, then rename it.
- Forgetting to raise the version in `manifest.json`, so devices never see the update.
