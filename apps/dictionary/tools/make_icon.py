#!/usr/bin/env python3
"""Generate the 90x90 1-bit icon for the Dictionary app.

  python apps/dictionary/tools/make_icon.py

1-bit grayscale, black on white, no alpha — what the shell's icon pipeline
expects for app tiles.
"""
import os

from PIL import Image, ImageDraw

SIZE = 90
OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "icon.png")


def main():
    image = Image.new("1", (SIZE, SIZE), 1)  # 1 = white
    draw = ImageDraw.Draw(image)
    black = 0

    # open book: outer frame, spine, page rules
    draw.rounded_rectangle((6, 12, 83, 78), radius=8, outline=black, width=4)
    draw.line((44, 15, 44, 75), fill=black, width=4)
    for y in (28, 38, 48, 58, 68):
        draw.line((15, y, 36, y), fill=black, width=3)
        draw.line((52, y, 73, y), fill=black, width=3)

    # a small tab on top, so it reads as a reference book rather than a folder
    draw.rectangle((36, 6, 54, 14), fill=1, outline=black, width=2)

    image.save(OUT)
    print(OUT, image.mode, image.size)


if __name__ == "__main__":
    main()
