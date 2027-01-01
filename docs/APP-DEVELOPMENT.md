# Writing an app for mOS

This takes you from nothing to an app running on your device. You write plain C against one header,
`mos/sdk/include/mos_api.h`. You do not need to build the firmware.

Paths starting with `mos/` are in the `mos` repository, which this repository includes as a submodule.

## 1. Set up

On Linux, or WSL2 on Windows:

```sh
git clone <this repository> mos-apps
cd mos-apps
git submodule update --init      # not --recursive
```

| to do this | you need |
|---|---|
| run tests | a C compiler and Python 3 |
| preview on a PC | also `cmake`, and `git clone --depth 1 -b v9.5.0 https://github.com/lvgl/lvgl ~/lvgl` |
| build for the device | also ESP-IDF 6.1; follow step 1 of `mos/docs/BUILDING.md` |
| run it | mOS on your device; see `mos/docs/FLASHING.md` |

## 2. Create an app

```sh
python3 mos/toolbox/new_app.py my-app --name "My App" --out ~/code
export MOS_SDK=$PWD/mos/sdk
APP=~/code/my-app
```

You get a small working app:

| file | what it is |
|---|---|
| `app.c` | the app. Every `.c` file in this folder is compiled; subfolders are not |
| `manifest.json` | id, name, version and permissions |
| `icon.png` | 128×128 or 90×90, black and white or grey |
| `tests/run.sh` | a PC test that starts the app and prints every system call |
| `README.md` | fill this in: what it does and what it does not |

## 3. The loop

```sh
bash $APP/tests/run.sh                                   # does it start?
mos/sim/preview_app.sh $APP                              # draws it to a PNG
python3 mos/toolbox/check_app.py $APP                    # manifest, icon, permissions
bash mos/sdk/build_app.sh -a $APP -n my-app -W           # compile for the device
python3 mos/tools/mospkg/mospkg.py pack $APP             # makes my-app.mospkg
python3 mos/tools/mospkg/mospkg.py install-check $APP/my-app.mospkg
```

To install over Wi-Fi, run this on a PC on the same network, then use **Add app > Check for updates** on
the device:

```sh
python3 mos/tools/update-server.py --dir $APP
```

Or copy the `.mospkg` to `metalio/e-ink/catalog` on the SD card and open **Add app**. **Raise the version
in `manifest.json` for each build you give to other people.**

For an app inside this repository, `./run_tests.sh <id>` and `./build.sh <id>` do most of this.

To preview taps and typing, pass a script. Its format is in `mos/sim/README.md`, and most apps here have
an example in `preview/`:

```sh
mos/sim/preview_app.sh apps/calculator apps/calculator/preview/flow.script
```

## 4. How an app runs

1. The system loads your app and calls `mos_app_main`. `argv[0]` is the table of system functions.
2. You build the first screen and **return 0**. Do not loop there: the whole interface waits for you.
   Any other return value means "failed to start".
3. After that you only run inside callbacks, such as a button tap.
4. **Back and Home both close your app.** Back does not go up one screen inside an app, so put your own
   Back button on inner screens.

Two optional functions:

```c
void mos_app_pause(void* host);    /* app is closing, or the device is going to sleep */
void mos_app_resume(void* host);   /* device woke up with the app still open */
```

`mos_app_pause` is your last chance to save. Because sleep also calls it, the app must be able to carry
on afterwards.

## 5. Rules that prevent most crashes

Apps share memory with the whole system. A bad pointer in your app restarts the device.

**Memory**
- There is no `malloc` and no `printf`. Use `static` buffers. They sit in the large external memory.
- `mos_app_main` and callbacks share one 16 KB stack with the system. Keep local arrays to a few hundred
  bytes.
- A background task's stack comes from **internal memory, which is what the device runs out of**. Use one
  task at most, with the smallest stack that works (4 KB is the minimum).

**Background tasks**
- They need the `tasks` permission. Use them for slow work.
- They must stop soon after `mos_app_pause`. Check a `volatile bool` stop flag often. If a task is still
  running after 2 seconds, **no other app can open until it ends**.
- Call `task_join` on a finished task before starting it again. There are 8 slots, and only a join
  frees one while the app is open.
- **Do not change widgets from a task.** `set_text`, `set_style`, `label` and the other widget calls are
  not protected, whatever some comments say, and can corrupt the interface. The `canvas_*` drawing calls
  and `display_refresh` are protected. To show live progress, draw it on a canvas.
- Copy what you need, release your own mutex, and only then draw. Holding it while drawing can freeze the
  device.

**Network**
- `http_request` and `http_request_ex` wait for the answer. Called from a tap, they freeze the screen
  until they finish, so show "Loading" first and set a short timeout.

**Newer functions**
- Older firmware may not have them. Check before use:

```c
if (MOS_HAS_FIELD(api, web_fetch) && api->web_fetch && (api->caps & MOS_CAP_WEB_FETCH)) { ... }
```

## 6. Drawing for e-ink

- Your area is `api->width` × `api->height`, below the status line. Use those values, not fixed numbers.
- Pure black and white. No greys for lines or text, and no animation.
- Update only what changed, then ask for one refresh. Never redraw every second if you can avoid it.

| refresh | use it for |
|---|---|
| `MOS_REFRESH_PARTIAL` | almost everything |
| `MOS_REFRESH_FAST` | quick, rougher updates |
| `MOS_REFRESH_FULL` | rarely; the whole screen flashes |
| `MOS_REFRESH_CLEAN` | removing leftover ghost images |

- One font family is built in, at 16, 20, 24, 28 and 36 px. Use `text_measure` and `text_wrap` instead of
  guessing widths.
- Make tap targets at least 64 px tall.
- Use standard widgets, a canvas you draw yourself, or both. Your app does not have to look like the
  others. See `mos/docs/DESIGN.md`.

## 7. Files

| path | where it goes | permission |
|---|---|---|
| `notes.txt` | your app's private folder | none |
| `user/notes/a.md` | shared with other apps and the PC | `user-read` or `user-write` |
| `sd/anything` | the whole SD card, read only | `sd-read` |

Never write over a file directly. Write a second file, then rename it:

```c
static bool save_text(const char* text, uint32_t length) {
    void* h = api->host_context;
    void* f = api->file_open(h, ".state.tmp", MOS_FILE_WRITE | MOS_FILE_CREATE | MOS_FILE_TRUNCATE);
    if (f == NULL) return false;
    const bool written = api->file_write(h, f, text, length) == (int32_t)length;
    api->file_close(h, f);
    return written && api->file_rename(h, ".state.tmp", "state.txt") == MOS_OK;
}
```

If it returns false, tell the user. The old file is still there. Shared folders and their file formats are
in `mos/docs/USER-AREA-CONTRACT.md`.

## 8. The manifest

```json
{
  "id": "my-app",
  "name": "My App",
  "nameEn": "My App",
  "descriptionEn": "Shown in Add app",
  "version": "0.1.0",
  "abiVersion": 2,
  "entry": "my-app.elf",
  "permissions": ["user-read"],
  "minFirmware": "0.1.0"
}
```

- `id`: 3 to 47 characters, starting with a lowercase letter, then `a-z`, `0-9`, `_` or `-`.
- Descriptions: up to 95 bytes. The version is always three numbers.
- Ask only for permissions you use: `net`, `user-read`, `user-write`, `sd-read`, `shared-storage`,
  `audio`, `microphone`, `tasks`, `secrets`, `notify`, `vibrate`, `power`.
- Packages over 1 MB cannot be installed over Wi-Fi. Use the SD card for those.

## 9. Before you call it done

The PC tools have plenty of memory, so they cannot find memory crashes. On the device, with the serial log
open (`mos/docs/DEBUGGING.md`):

- [ ] Open it, use it, press Home, open it again
- [ ] Open a **different** app straight after. If that fails, your task did not stop
- [ ] Let the device sleep and wake it with your app open
- [ ] Turn Wi-Fi off and use every screen
- [ ] Compare `heap internal=` in the log before opening and after closing. It should return to about the
      same number

## Which app to learn from

| to learn | read |
|---|---|
| the smallest real app | `mos/sdk/samples/hello` |
| buttons, layout and tests | `apps/calculator` |
| drawing your own screens | `mos/sdk/samples/canvas_demo` |
| text editing and safe saving | `mos/sdk/samples/editor_demo` |
| lists and network | `apps/rss` |
| playing audio | `mos/sdk/samples/audio_session` |

Full reference: `mos/sdk/README.md`, and the comments in `mos_api.h`. Asking the system for something it
cannot do yet? Open an issue in `mos`.
