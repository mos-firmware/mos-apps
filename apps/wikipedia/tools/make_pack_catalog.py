#!/usr/bin/env python3
"""Write a catalog.json manifest for offline Wikipedia packs (.moswiki).

The app downloads tiers from this manifest in the future. This tool only
inspects finished packs; build packs with tools/make_offline_pack.py first.

Example:
  python3 tools/make_pack_catalog.py --dir build/wiki-packs \\
      --base-url https://packs.example/wikipedia/ --out build/wiki-packs/catalog.json

Each entry has: id, lang, title, tier, version, articles, bytes, sha256, url,
minFreeBytes, packFormat. `minFreeBytes` leaves a 64 MiB (or 5%, whichever is
larger) margin over the file size for the .part file and FAT overhead.
"""
import argparse
import datetime
import hashlib
import json
import os
import re
import struct
import sys

HEADER = struct.Struct("<8sIIIIIIQQQQQQQQ")
MAGIC = b"MOSWIKI1"
MARGIN_MIN = 64 * 1024 * 1024


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            block = f.read(1024 * 1024)
            if not block:
                break
            h.update(block)
    return h.hexdigest()


def inspect_pack(path):
    with open(path, "rb") as f:
        raw = f.read(96)
        if len(raw) < HEADER.size:
            raise ValueError("short header")
        (magic, version, header_size, lang_len, name_len, articles, lemmas,
         meta_off, _titles_off, _title_idx_off, _lemmas_off, _lemma_idx_off,
         _hash_idx_off, _postings_off, file_size) = HEADER.unpack(raw)
        if magic != MAGIC or version != 1 or header_size != 128:
            raise ValueError("not a .moswiki v1 pack")
        if lang_len < 1 or lang_len > 8 or name_len < 1 or name_len > 63:
            raise ValueError("invalid metadata lengths")
        f.seek(meta_off)
        meta = f.read(lang_len + name_len)
        if len(meta) != lang_len + name_len:
            raise ValueError("short metadata")
    lang = meta[:lang_len].decode("ascii", "strict")
    name = meta[lang_len:].decode("utf-8", "replace")
    if articles < 1:
        raise ValueError("empty pack")
    return {
        "lang": lang,
        "name": name,
        "articles": articles,
        "lemmas": lemmas,
        "file_size": file_size,
    }


def derive_tier(stem):
    s = stem.lower()
    if "simple" in s:
        return "simple"
    if "top" in s:
        return "top"
    if "all" in s:
        return "all"
    return "curated"


def derive_version(stem, path):
    m = re.search(r"(20\d\d)-(\d\d)", stem)
    if m:
        return m.group(0)
    ts = datetime.datetime.fromtimestamp(os.path.getmtime(path), datetime.timezone.utc)
    return ts.strftime("%Y-%m")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--dir", required=True, help="directory with .moswiki files")
    ap.add_argument("--base-url", default="", help="URL prefix for the pack files")
    ap.add_argument("--out", default="catalog.json", help="output catalog JSON")
    ap.add_argument("--margin", type=int, default=0,
                    help="extra free-space margin bytes (default max(64 MiB, 5%%))")
    args = ap.parse_args()

    names = sorted(n for n in os.listdir(args.dir) if n.endswith(".moswiki"))
    packs = []
    for name in names:
        path = os.path.join(args.dir, name)
        if not os.path.isfile(path):
            continue
        try:
            info = inspect_pack(path)
        except Exception as exc:
            print("skip %s: %s" % (name, exc), file=sys.stderr)
            continue
        size = os.path.getsize(path)
        stem = os.path.splitext(name)[0]
        margin = args.margin if args.margin > 0 else max(MARGIN_MIN, size // 20)
        packs.append({
            "id": stem,
            "lang": info["lang"],
            "title": info["name"],
            "tier": derive_tier(stem),
            "version": derive_version(stem, path),
            "articles": info["articles"],
            "bytes": size,
            "sha256": sha256_file(path),
            "url": args.base_url + name,
            "minFreeBytes": size + margin,
            "packFormat": 1,
        })
        print("  %-36s %-3s %9d bytes  %7d articles  %s" %
              (name, info["lang"], size, info["articles"], info["name"]))
    catalog = {
        "format": 1,
        "updated": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "packs": packs,
    }
    tmp = args.out + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(catalog, f, indent=2, ensure_ascii=False)
        f.write("\n")
    os.replace(tmp, args.out)
    print("wrote %s: %d pack(s)" % (args.out, len(packs)))


if __name__ == "__main__":
    main()
