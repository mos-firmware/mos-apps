#!/usr/bin/env python3
"""Write the 128x128 1-bit `icon.png` for the games package.

No Pillow: a filtered 1-bit grayscale PNG is small enough to emit directly.
The mark is an 8x8 board with a white gutter and a heavy border — it reads at
tile size on e-ink and does not pretend to be a picture.
"""
import os
import struct
import zlib

SIZE = 128
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(os.path.dirname(HERE), "icon.png")


def chunk(kind, payload):
    body = kind + payload
    return struct.pack(">I", len(payload)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)


def bit_at(x, y):
    if x < 6 or y < 6 or x >= SIZE - 6 or y >= SIZE - 6:
        return 0  # heavy black border
    if x < 14 or y < 14 or x >= SIZE - 14 or y >= SIZE - 14:
        return 1  # white gutter
    return 1 if ((x - 14) // 12 + (y - 14) // 12) % 2 == 0 else 0


def main():
    rows = []
    for y in range(SIZE):
        bits = [bit_at(x, y) for x in range(SIZE)]
        line = bytearray()
        for i in range(0, SIZE, 8):
            value = 0
            for b in bits[i:i + 8]:
                value = (value << 1) | b
            line.append(value)
        rows.append(b"\x00" + bytes(line))

    raw = b"".join(rows)
    ihdr = struct.pack(">IIBBBBB", SIZE, SIZE, 1, 0, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(raw, 9))
    png += chunk(b"IEND", b"")
    with open(OUT, "wb") as handle:
        handle.write(png)
    print(f"wrote {OUT} ({len(png)} bytes)")


if __name__ == "__main__":
    main()
