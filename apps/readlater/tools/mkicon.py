#!/usr/bin/env python3
"""Regenerate apps/readlater/icon.png: a bookmark with two text rules.

128x128, 1-bit grayscale PNG, no dependencies. Ink is black (sample 0),
paper is white (sample 1).

    python apps/readlater/tools/mkicon.py
    python mos/tools/mospkg/mospkg.py icon apps/readlater/icon.png
"""
import struct
import zlib
from pathlib import Path

SIZE = 128


def inside(poly, x, y):
    """Even-odd point-in-polygon for a small integer polygon."""
    hit = False
    n = len(poly)
    for i in range(n):
        x1, y1 = poly[i]
        x2, y2 = poly[(i + 1) % n]
        if (y1 > y) != (y2 > y):
            xin = x1 + (y - y1) * (x2 - x1) / (y2 - y1)
            if xin > x:
                hit = not hit
    return hit


def stroke(poly, width):
    """A closed polygon outline as a set of pixels (distance to the edges)."""
    pixels = set()
    n = len(poly)
    for i in range(n):
        x1, y1 = poly[i]
        x2, y2 = poly[(i + 1) % n]
        steps = max(abs(x2 - x1), abs(y2 - y1), 1)
        for s in range(steps + 1):
            cx = x1 + (x2 - x1) * s / steps
            cy = y1 + (y2 - y1) * s / steps
            for dy in range(-width, width + 1):
                for dx in range(-width, width + 1):
                    if dx * dx + dy * dy <= width * width:
                        pixels.add((int(cx) + dx, int(cy) + dy))
    return pixels


def main():
    paper = bytearray([0xFF] * (SIZE // 8) * SIZE)  # all white
    ink = set()

    # Bookmark ribbon: top edge, sides, and a V notch at the bottom.
    ink |= stroke([(34, 20), (94, 20), (94, 108), (64, 88), (34, 108)], 3)

    # Two text rules inside the ribbon.
    for y in (48, 66):
        for x in range(46, 83):
            for dy in (-2, -1, 0, 1, 2):
                ink.add((x, y + dy))

    for x, y in ink:
        if 0 <= x < SIZE and 0 <= y < SIZE:
            byte = (y * (SIZE // 8)) + (x // 8)
            paper[byte] &= ~(0x80 >> (x % 8))  # 0 = ink

    rows = [bytes(paper[y * (SIZE // 8):(y + 1) * (SIZE // 8)]) for y in range(SIZE)]

    def chunk(kind, payload):
        return (struct.pack(">I", len(payload)) + kind + payload
                + struct.pack(">I", zlib.crc32(kind + payload) & 0xFFFFFFFF))

    ihdr = struct.pack(">IIBBBBB", SIZE, SIZE, 1, 0, 0, 0, 0)
    raw = b"".join(b"\x00" + row for row in rows)
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
           + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))

    out = Path(__file__).resolve().parent.parent / "icon.png"
    out.write_bytes(png)
    print(f"wrote {out} ({len(png)} B, {SIZE}x{SIZE} 1-bit)")


if __name__ == "__main__":
    main()
