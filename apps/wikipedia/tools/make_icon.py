#!/usr/bin/env python3
"""Generate apps/wikipedia/icon.png: 128x128, 1-bit, a thin W glyph.

Pure Python (no Pillow). Run from anywhere:
    python tools/make_icon.py
"""
import os
import struct
import zlib

SIZE = 128
# 1 = white, 0 = black (PNG gray bit depth 1: 0 is black)
grid = [[1] * SIZE for _ in range(SIZE)]


def dot(x, y, r=2):
    for dy in range(-r, r + 1):
        for dx in range(-r, r + 1):
            if dx * dx + dy * dy <= r * r:
                px, py = x + dx, y + dy
                if 0 <= px < SIZE and 0 <= py < SIZE:
                    grid[py][px] = 0


def line(x0, y0, x1, y1, r=2):
    dx = abs(x1 - x0)
    dy = -abs(y1 - y0)
    sx = 1 if x0 < x1 else -1
    sy = 1 if y0 < y1 else -1
    err = dx + dy
    while True:
        dot(x0, y0, r)
        if x0 == x1 and y0 == y1:
            break
        e2 = 2 * err
        if e2 >= dy:
            err += dy
            x0 += sx
        if e2 <= dx:
            err += dx
            y0 += sy


# A wide, quiet W: four strokes, no box, no fill.
line(26, 22, 44, 106, 2)
line(44, 106, 64, 48, 2)
line(64, 48, 84, 106, 2)
line(84, 106, 102, 22, 2)

# The dot over the middle valley: the "knowledge" mark, small and deliberate.
for yy in range(56, 64):
    for xx in range(59, 69):
        grid[yy][xx] = 0

# Hairline baseline, inset.
for xx in range(20, 108):
    grid[112][xx] = 0
    grid[113][xx] = 0

rows = []
for y in range(SIZE):
    row = bytearray(b"\x00" * (SIZE // 8))
    for x in range(SIZE):
        if grid[y][x] == 0:
            row[x // 8] |= 0x80 >> (x % 8)
    rows.append(bytes(row))
raw = b"".join(b"\x00" + r for r in rows)  # filter type 0


def chunk(kind, payload):
    return (struct.pack(">I", len(payload)) + kind + payload
            + struct.pack(">I", zlib.crc32(kind + payload) & 0xFFFFFFFF))


ihdr = struct.pack(">IIBBBBB", SIZE, SIZE, 1, 0, 0, 0, 0)
png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
       + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))

out = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "icon.png")
with open(out, "wb") as f:
    f.write(png)
print(out, len(png), "bytes")
