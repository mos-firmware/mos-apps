#!/usr/bin/env python3
"""Regenerate apps/vault/icon.png: a note page with a folded corner, three
text rules and a two-node link.

128x128, 1-bit grayscale PNG, no dependencies. Ink is black (sample 0),
paper is white (sample 1).

    python apps/vault/tools/mkicon.py
    python mos/tools/mospkg/mospkg.py icon apps/vault/icon.png
"""
import struct
import zlib
from pathlib import Path

SIZE = 128


def line(pixels, x0, y0, x1, y1, width=2):
    steps = max(abs(x1 - x0), abs(y1 - y0), 1)
    for step in range(steps + 1):
        cx = x0 + (x1 - x0) * step / steps
        cy = y0 + (y1 - y0) * step / steps
        for dy in range(-width + 1, width):
            for dx in range(-width + 1, width):
                if dx * dx + dy * dy <= (width - 0.5) ** 2:
                    pixels.add((int(cx) + dx, int(cy) + dy))


def rect(pixels, x0, y0, x1, y1, width=3):
    line(pixels, x0, y0, x1, y0, width)
    line(pixels, x1, y0, x1, y1, width)
    line(pixels, x1, y1, x0, y1, width)
    line(pixels, x0, y1, x0, y0, width)


def disc(pixels, cx, cy, radius):
    for y in range(cy - radius, cy + radius + 1):
        for x in range(cx - radius, cx + radius + 1):
            if (x - cx) ** 2 + (y - cy) ** 2 <= radius * radius:
                pixels.add((x, y))


def main():
    paper = bytearray([0xFF] * (SIZE // 8) * SIZE)
    ink = set()

    # Page with a cut corner.
    line(ink, 28, 14, 90, 14)
    line(ink, 90, 14, 104, 28)
    line(ink, 104, 28, 104, 112)
    line(ink, 104, 112, 28, 112)
    line(ink, 28, 112, 28, 14)
    line(ink, 90, 14, 90, 28)
    line(ink, 90, 28, 104, 28)

    # Text rules.
    for y in (46, 62, 78):
        line(ink, 42, y, 88, y, 2)

    # Two linked nodes, the vault idea in miniature.
    line(ink, 54, 98, 76, 98, 2)
    disc(ink, 48, 98, 5)
    disc(ink, 82, 98, 5)

    for x, y in ink:
        if 0 <= x < SIZE and 0 <= y < SIZE:
            index = (y * (SIZE // 8)) + (x // 8)
            paper[index] &= ~(0x80 >> (x % 8))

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
