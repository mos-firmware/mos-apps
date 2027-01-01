#!/usr/bin/env python3
"""Generate Audiobooks' original 1-bit bookplate icon (90x90 PNG, no PIL).

Run from anywhere:  python apps/audiobooks/tools/mkicon.py
The motif is an ex-libris double border, a headphone arc and an open book.
"""
import os
import struct
import zlib

SIZE = 90
WHITE = 1
BLACK = 0

pixels = [[WHITE] * SIZE for _ in range(SIZE)]


def put(x, y, value=BLACK):
    if 0 <= x < SIZE and 0 <= y < SIZE:
        pixels[y][x] = value


def fill_rect(x, y, w, h, value=BLACK):
    for yy in range(y, y + h):
        for xx in range(x, x + w):
            put(xx, yy, value)


def rect(x, y, w, h, thickness=1, value=BLACK):
    fill_rect(x, y, w, thickness, value)
    fill_rect(x, y + h - thickness, w, thickness, value)
    fill_rect(x, y, thickness, h, value)
    fill_rect(x + w - thickness, y, thickness, h, value)


def line(x0, y0, x1, y1, thickness=1, value=BLACK):
    dx = abs(x1 - x0)
    dy = abs(y1 - y0)
    sx = 1 if x0 < x1 else -1
    sy = 1 if y0 < y1 else -1
    err = dx - dy
    while True:
        if thickness <= 1:
            put(x0, y0, value)
        else:
            r = thickness // 2
            fill_rect(x0 - r, y0 - r, thickness, thickness, value)
        if x0 == x1 and y0 == y1:
            break
        e2 = 2 * err
        if e2 > -dy:
            err -= dy
            x0 += sx
        if e2 < dx:
            err += dx
            y0 += sy


def arc(cx, cy, radius, start_deg, end_deg, thickness=2, value=BLACK):
    steps = 720
    prev = None
    import math
    for i in range(steps + 1):
        ang = math.radians(start_deg + (end_deg - start_deg) * i / steps)
        x = int(round(cx + radius * math.cos(ang)))
        y = int(round(cy + radius * math.sin(ang)))
        if prev is not None:
            line(prev[0], prev[1], x, y, thickness, value)
        else:
            put(x, y, value)
        prev = (x, y)


def main():
    # Ex-libris double border with a thin inner rule.
    rect(4, 4, 82, 82, 2, BLACK)
    rect(9, 9, 72, 72, 1, BLACK)
    for x in (9, 77):
        fill_rect(x, 9, 4, 4, WHITE)
        fill_rect(x, 77, 4, 4, WHITE)
    # Small corner diamonds.
    for cx, cy in ((16, 16), (74, 16), (16, 80), (74, 80)):
        fill_rect(cx, cy - 2, 3, 5, BLACK)
        fill_rect(cx - 2, cy, 5, 3, BLACK)

    # Headphone arc and ear cups above/around the book.
    arc(45, 46, 28, 196, 344, 3, BLACK)
    fill_rect(13, 45, 11, 20, BLACK)
    fill_rect(16, 49, 5, 12, WHITE)
    fill_rect(66, 45, 11, 20, BLACK)
    fill_rect(69, 49, 5, 12, WHITE)

    # Open book: two pages, a dark spine and short text rules.
    # Left page outline/fill.
    fill_rect(20, 49, 25, 27, WHITE)
    fill_rect(23, 52, 21, 21, WHITE)
    rect(20, 49, 25, 27, 2, BLACK)
    # Right page.
    fill_rect(45, 49, 25, 27, WHITE)
    fill_rect(46, 52, 21, 21, WHITE)
    rect(45, 49, 25, 27, 2, BLACK)
    # Spine and page curves.
    fill_rect(43, 49, 4, 28, BLACK)
    line(23, 53, 41, 50, 2, BLACK)
    line(49, 50, 67, 53, 2, BLACK)
    # Text rules on both pages.
    for y in (57, 62, 67):
        fill_rect(26, y, 14, 2, BLACK)
        fill_rect(50, y, 14, 2, BLACK)
    # A small ribbon/bookmark under the left page.
    fill_rect(27, 76, 4, 6, BLACK)
    fill_rect(28, 80, 2, 3, WHITE)

    out = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "icon.png")
    raw = bytearray()
    for y in range(SIZE):
        raw.append(0)  # filter type: none
        row = pixels[y]
        for x in range(0, SIZE, 8):
            byte = 0
            for bit in range(8):
                if x + bit < SIZE and row[x + bit] == WHITE:
                    byte |= 1 << (7 - bit)
            raw.append(byte)

    def chunk(kind, data):
        body = kind + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", SIZE, SIZE, 1, 0, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += chunk(b"IEND", b"")
    with open(out, "wb") as handle:
        handle.write(png)
    print("wrote", out)


if __name__ == "__main__":
    main()
