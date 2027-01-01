#!/usr/bin/env python3
"""Generate Calendar's original 1-bit day-sheet icon (90x90 PNG, no PIL).

Run from anywhere:  python apps/calendar/tools/mkicon.py
The motif is a bound calendar page with a dark header band and a small grid
whose second-row, second-column day is inverted as the selected day.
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


def main():
    # Bound page with two ring tabs above the top edge.
    fill_rect(25, 8, 6, 18, BLACK)
    fill_rect(31, 12, 3, 10, WHITE)
    fill_rect(59, 8, 6, 18, BLACK)
    fill_rect(65, 12, 3, 10, WHITE)
    rect(12, 16, 66, 64, 2, BLACK)
    # Page interior clears the ring overlaps and gives the grid a white field.
    fill_rect(14, 18, 62, 60, WHITE)

    # Dark header band, with a short white rule and two binding holes.
    fill_rect(14, 18, 62, 14, BLACK)
    fill_rect(20, 24, 22, 2, WHITE)
    fill_rect(48, 24, 4, 4, WHITE)
    fill_rect(56, 24, 4, 4, WHITE)

    # Four weekday columns and three day rows. The selected day is inverted.
    for col in range(4):
        for row in range(3):
            x = 19 + col * 14
            y = 38 + row * 13
            if row == 1 and col == 1:
                fill_rect(x, y, 10, 10, BLACK)
            else:
                fill_rect(x, y, 10, 10, WHITE)
                rect(x, y, 10, 10, 2, BLACK)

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
