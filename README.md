# mOS apps

Apps for [mOS](https://github.com/mos-firmware/mos), community firmware for the Metalio E-Ink 4 Plus.

> **Early alpha.** Every app here passes its PC tests, but most still have bugs on the real device. That
> is what we need help with.

| app | what it does |
|---|---|
| [`audiobooks`](apps/audiobooks) | Listens to audiobook folders and remembers your place |
| [`calculator`](apps/calculator) | Calculator with memory and history |
| [`calendar`](apps/calendar) | Month calendar with links to day notes |
| [`contacts`](apps/contacts) | Offline address book using vCard files |
| [`converter`](apps/converter) | Unit converter |
| [`dictionary`](apps/dictionary) | Offline WordNet dictionary with online lookup |
| [`files`](apps/files) | File manager for shared files |
| [`flashcards`](apps/flashcards) | Spaced repetition cards |
| [`games`](apps/games) | Chess puzzles, sudoku, Snake, Pong and more |
| [`lurk`](apps/lurk) | Read-only Reddit reader |
| [`mp3player`](apps/mp3player) | Music player by album |
| [`notes`](apps/notes) | Markdown notes and daily notes |
| [`readlater`](apps/readlater) | Saved articles |
| [`rss`](apps/rss) | RSS and Atom reader |
| [`timer`](apps/timer) | Clock, stopwatch and countdown |
| [`vault`](apps/vault) | Links, tags and search across your notes |
| [`voicenotes`](apps/voicenotes) | Voice recorder |
| [`wikipedia`](apps/wikipedia) | Wikipedia online, or offline from a downloaded pack |

## Build and test

You need Linux (or WSL2). Fetch the SDK first:

```sh
git submodule update --init      # not --recursive; apps do not need the stock firmware
./run_tests.sh                   # all tests, needs only a C compiler
./run_tests.sh notes             # one app
./build.sh notes                 # makes dist/notes.mospkg, needs ESP-IDF 6.1 installed
```

If you already have a `mos` checkout next to this one, keep the submodule anyway: it fixes the SDK
version the apps are built against.

To install, copy the `.mospkg` to `metalio/e-ink/catalog` on the SD card and open **Add app**, or serve
the folder over Wi-Fi with `python mos/tools/update-server.py --dir dist`.

**Writing your own app?** Follow [docs/APP-DEVELOPMENT.md](docs/APP-DEVELOPMENT.md).
Fixing one of these? See [CONTRIBUTING.md](CONTRIBUTING.md).

## Licence

MIT, except the data and libraries listed in [THIRD-PARTY.md](THIRD-PARTY.md).
