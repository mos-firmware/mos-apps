# Wikipedia offline packs — tiers, downloads and links

_Direction recorded 2026-12-22 from the maintainer: users with the storage should be
able to download any text-only Wikipedia tier from inside the app. Links, when
added, stay interconnected within the pack; links leaving the pack open in the
core Web app, which is the OS default link opener. This file is a design and
work plan, not a claim that the downloader exists yet._

## Current state (2026-12-22, Wikipedia 0.4.0)

- The app reads text-only `.moswiki` packs placed manually on the card at
  `/wikipedia/<anything>.moswiki` (`sd-read` permission) or in the app's own
  `packs/` folder. It discovers up to 8 packs, picks the first matching the
  current edition, and then searches (title prefix + full-text index) and reads
  articles with no network.
- **Home card and inline links (0.4.0):** the app starts on a home card that
  suggests a random pack article with its lead and up to three links to other
  articles; swipe right (or Next) shows another suggestion. Pack format v2
  stores per-article link spans `(body_start, body_len, target_article_id)`;
  the reader underlines linked titles and tapping one opens the target article
  offline. Menu Previous article (or swipe right) walks back through the link
  trail; Home returns to the card. v1 packs still read but have no inline
  links. The Simple English pack was upgraded to v2 with `make_offline_pack.py
  relink` (6,741,142 links, ~23 per article; same tool default for new packs).
- `apps/wikipedia/tools/make_pack_catalog.py` scans finished packs into the
  `catalog.json` manifest sketched below (size, SHA-256, URL, free-space need).
- `apps/wikipedia/tools/make_offline_pack.py` builds a pack on a PC from a text
  folder, Wikipedia API titles/queries, or a Kiwix `.zim` (`pip install libzim`).
  Bodies are plain UTF-8 text with `== Heading ==` lines; no images, tables or
  true wiki-link targets are stored — v2 links come from matching other pack
  article titles in the body (first occurrence, whole words, case-insensitive).
- Pack v1/v2 format: see the tool header and `apps/wikipedia/wiki_offline.c`.
  One file must stay below 2 GiB because the host `file_seek` ABI rejects
  offsets outside signed 32-bit (`mos/os/components/runtime/mos_abi.c`).
- Sideloaded packs are the only delivery path today. `http_request_ex` caps a
  response at 1 MiB and does not follow redirects, so a 1 GB in-app download is
  not possible with the current public ABI.

## Text-only tiers

Tiers are prebuilt on a PC from Kiwix's **no-pictures** (`nopic`) ZIMs (or an
explicit title list) and published as `.moswiki` files. The device never talks
to Wikipedia; it only downloads our pack files. Candidate tiers (sizes are the
source ZIM sizes as of December 2026 and will move per snapshot):

| Tier | Source | Approx. source | Notes |
|---|---|---:|---|
| Simple English, all articles | `wikipedia_en-simple_all_nopic` | ~1.0 GB | First real pack: built 2026-12-22 from the 2026-09 ZIM (1,094,936,257 B) as v1 704,137,335 B, then upgraded to v2 with `relink`: **787,349,791 B**, 289,844 articles, 1,136,411 terms, 6,741,142 inline links (SHA-256 `381f643c3afd…`); offered for the 470 offline test |
| English top articles | `wikipedia_en_top_nopic` | ~2.6–3.2 GB | Curated major articles; pack likely over the 2 GiB v1 limit today |
| English full text, all articles | `wikipedia_en_all_nopic` | ~49 GB | Future multi-volume/compressed storage only |
| Topic / curated set | API titles list or folder | varies | User- or preset-made small packs |

Each pack is text only. Tables/navboxes, images, infoboxes and redirects are
dropped by the ZIM converter. Very long articles are truncated at 120,000
bytes and flagged `Article truncated` in the reader.

### Catalog manifest

A small static JSON file (served next to the pack files) lists what the app can
show and download. Planned shape (v1):

```json
{
  "format": 1,
  "updated": "2026-12-22T00:00:00Z",
  "packs": [
    {
      "id": "wikipedia-en-simple-2026-09",
      "lang": "en",
      "editionName": "Simple English",
      "tier": "simple",
      "title": "Simple English Wikipedia (text only)",
      "version": "2026-09",
      "articles": 287000,
      "bytes": 000000000,
      "sha256": "…64 hex…",
      "url": "https://packs.example/wikipedia-en-simple-2026-09.moswiki",
      "minFreeBytes": 000000000,
      "packFormat": 1
    }
  ]
}
```

- `bytes` is the exact finished `.moswiki` size; `minFreeBytes` is `bytes` plus
  a safety margin for the `.part` file and FAT overhead.
- The app checks card free space before starting and never deletes another pack
  silently. Deletion is an explicit user action.
- `url` must be a direct URL that serves the file with `Content-Length`, HTTP
  `Range` and a stable `ETag`/`Last-Modified` (or the pack filename carries the
  snapshot date and hash). The catalog is ordinary HTTPS, so a LAN/server host
  or a future public host works unchanged.

`tools/make_pack_catalog.py` (companion to `make_offline_pack.py`) scans a
directory of finished packs and writes this manifest with real sizes and
SHA-256 values.

## Storage and lifecycle

- Manual sideload stays supported: `/wikipedia/*.moswiki` on the card root
  (read-only `sd-read`), useful for USB/card copy and recovery.
- In-app downloads write to the app's own data folder:
  `/sdcard/metalio/e-ink/apps/wikipedia/data/packs/`. App-relative paths need no
  new storage permission, and this matches how the app already stores its
  cache. 0.3.1 groundwork already discovers `packs/*.moswiki` first, then
  `/wikipedia/`, so packs downloaded there will be picked up without further
  reader changes.
- Download lifecycle: `write packs/<name>.part` → verify exact byte count and
  SHA-256 → rename to `<name>.moswiki`. An interrupted download can resume from
  its `.part` length using `Range` if the server supports it; otherwise it
  restarts. A failed rename removes the temp file. A corrupt pack is ignored by
  discovery (already covered for `sd/wikipedia/`).
- Multiple packs per edition need an explicit active pack or a Packs screen;
  today the first discovered pack for the edition wins. At minimum the UI must
  show tier, size, version, article count, downloaded/active state and Delete.
- Version updates should replace the old pack only after the new file verifies
  and renames (or keep the old one until the user removes it); no partial file
  is ever offered to the reader.

## Shared platform needs (separate owner / ABI task)

The app cannot properly implement this inside `apps/wikipedia/` alone:

1. **Free/total storage info.** Needed to show "with the space" and refuse a
   download before writing. The Transfer service already calls
   `esp_vfs_fat_info`; expose an append-only, feature-checked app ABI query
   (e.g. a `storage_info` field at the end of `struct mos_api` returning total
   and free bytes for the SD volume, plus host/sim implementations and tests).
2. **Large streaming download-to-file.** `http_request_ex` streams bodies but
   hard-caps at 1 MiB (`MOS_NET_HTTP_MAX_RESPONSE`) and never follows redirects
   or exposes response headers. A 1 GB pack needs a new public capability;
   proposed shape: an async runtime/service-owned download with:
   - bounded redirect following (HTTPS policy and host validation like Web
     fetch), direct URL, optional `Range`/resume;
   - chunks written to an app-scoped file (or a callback that can write),
     no whole-file memory buffer;
   - progress (`bytes`, `total` when known), state (queued/downloading/
     verifying/done/error/cancelled), cancel, per-read timeout;
   - SHA-256 verification and explicit free-space check before/while writing;
   - settings/limits documented in `mos/sdk/README.md`, `mos/sdk/abi_symbols.txt`,
     runtime/`mos/services/net` and host/sim mocks. Old hosts return
     `UNSUPPORTED`; the app shows "update firmware to download".
   Catalog JSON itself is small and could use `http_request_ex` once the pack
   download path exists.
3. **Default link opener / URL intent.** Core Web is the OS default link
   opener. Wikipedia, QR Scanner, Notes, RSS and future apps should hand URLs
   to one public OS intent/route instead of calling Web privately. That route belongs in `mos`,
   not in an app.

Do not grow the public ABI inside an app-only change; land the shared fields
and their runtime/net/host/sim tests first, then the Packs UI/downloader.

## Links (future pack format v2)

The current text body has no link data. When links are added, keep them
interconnected and keep URL opening central:

- Pack v2 adds a link table per article: spans (byte offset/length in the body
  text) and a target:
  - **internal**: another article in the same pack (by normalized title or id),
    so tapping follows the link in the reader and preserves reading position;
  - **external/out-of-pack**: a validated URL (or a title missing from a
    smaller tier → offer live search/Web).
- Internal links never require the network. A missing target can offer the Web
  app or the full tier's pack if installed.
- External links (and "search the web" actions) go through the OS default link
  opener, which is the built-in core **Web** app; no app-specific link handling
  or hard-coded Web internals. The reader should show link affordance in 1-bit
  UI (underline/marker or a Links list) and keep e-ink redraws coalesced.
- The pack builder extracts `<a href>` targets and resolves Wikipedia links to
  titles/article ids; v1 content already strips tags, so v2 is additive and
  versioned in the header.

## Milestones

1. **Now:** Simple English text-only pack built on the PC (704,137,335 B,
   289,844 articles). Offline search, reading and resume
   still need checking on a device.
   First conversion took ~95 min single-threaded in the Python builder; make
   the builder faster (parallel/efficient extraction) before producing more
   tiers.
2. Shared SDK/runtime/net: storage info + large streaming download with
   resume/verify/cancel, host/emulator tests.
3. Wikipedia app: Packs screen + catalog fetch, download progress/cancel,
   free-space check, downloaded pack discovery in app data, active pack
   selection and delete.
4. Pack v2 links: internal graph in packs; external links through the core Web
   default link opener (with QR Scanner and other consumers using the same
   route).
5. Hosting/versioning: publish catalog + tiers (LAN first, then a stable HTTPS
   host), decide storage strategy for tiers above 2 GiB (multi-volume packs or
   64-bit/exFAT storage support), and sign/hash-verify catalog entries.
