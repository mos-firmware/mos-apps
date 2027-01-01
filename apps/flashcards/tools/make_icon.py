#!/usr/bin/env python3
"""Generate the 90x90 1-bit icon for the Flashcards app.

  python apps/flashcards/tools/make_icon.py

Pure Python (no Pillow): 1-bit grayscale, black on white, no alpha — the
format the shell and mospkg expect for app tiles. A stack of cards with a
short rule of "text" on the front.
"""
import os
import struct
import zlib

SIZE = 90
ROW_BYTES = (SIZE + 7) // 8
OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "icon.png")


def blank():
    # 1 = white in a 1-bit grayscale PNG.
    return bytearray(b"\xff" * (ROW_BYTES * SIZE))


def put(bits, x, y, black=True):
    if x < 0 or y < 0 or x >= SIZE or y >= SIZE:
        return
    index = y * ROW_BYTES + x // 8
    mask = 0x80 >> (x % 8)
    if black:
        bits[index] &= ~mask & 0xFF
    else:
        bits[index] |= mask


def rect(bits, x0, y0, x1, y1, thickness=1, fill=False):
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            if fill or y < y0 + thickness or y > y1 - thickness or x < x0 + thickness or x > x1 - thickness:
                put(bits, x, y)


def main():
    bits = blank()
    # Back card peeking out above the front one.
    rect(bits, 22, 12, 80, 28, thickness=3)
    # Front card.
    rect(bits, 10, 20, 74, 78, thickness=4)
    # Header band.
    rect(bits, 14, 24, 70, 34, fill=True)
    # Three lines of "text" on the card.
    for y in (46, 55, 64):
        rect(bits, 20, y, 62, y + 2, fill=True)
    # Small notch at the bottom, so it reads as a study card, not a note.
    rect(bits, 30, 70, 52, 73, fill=True)

    raw = bytearray()
    for y in range(SIZE):
        raw.append(0)  # filter type 0 (None)
        raw.extend(bits[y * ROW_BYTES:(y + 1) * ROW_BYTES])

    def chunk(tag, payload):
        return (
            struct.pack(">I", len(payload))
            + tag
            + payload
            + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)
        )

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", SIZE, SIZE, 1, 0, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += chunk(b"IEND", b"")
    with open(OUT, "wb") as handle:
        handle.write(png)
    print(OUT, "90x90 1-bit")


if __name__ == "__main__":
    main()
