#!/usr/bin/env python3
"""Regenerate apps/mp3player/icon.png: a single eighth note.

128x128, 1-bit grayscale PNG, no dependencies. Ink is black (sample 0),
paper is white (sample 1).

    python apps/mp3player/tools/mkicon.py
    python mos/tools/mospkg/mospkg.py icon apps/mp3player/icon.png
"""
import struct
import zlib
from pathlib import Path

SIZE = 128
STRIDE = SIZE // 8


def stroke(points, width):
    """Polyline as a set of pixels (distance to the segments)."""
    pixels = set()
    for i in range(len(points) - 1):
        x1, y1 = points[i]
        x2, y2 = points[i + 1]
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
    paper = bytearray([0xFF] * STRIDE * SIZE)  # all white
    ink = set()

    # Stem: a 6 px vertical rule, slightly tilted by the notehead.
    for y in range(38, 94):
        for x in range(66, 72):
            ink.add((x, y))

    # Notehead: a filled oval around (52, 92).
    cx, cy, rx, ry = 52.0, 92.0, 19.0, 13.0
    for y in range(int(cy - ry) - 1, int(cy + ry) + 2):
        for x in range(int(cx - rx) - 1, int(cx + rx) + 2):
            dx = (x + 0.5 - cx) / rx
            dy = (y + 0.5 - cy) / ry
            if dx * dx + dy * dy <= 1.0:
                ink.add((x, y))

    # Flag: a short curve falling to the right of the stem top.
    ink |= stroke([(71, 39), (83, 42), (91, 51), (95, 63)], 4)

    for x, y in ink:
        if 0 <= x < SIZE and 0 <= y < SIZE:
            byte = (y * STRIDE) + (x // 8)
            paper[byte] &= ~(0x80 >> (x % 8))  # 0 = ink

    rows = [bytes(paper[y * STRIDE:(y + 1) * STRIDE]) for y in range(SIZE)]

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
