#!/usr/bin/env python3
"""Draw the placeholder pictures of the Explorer toolbar, the Start button and the icons that show the same symbol.

Requires Pillow. Every picture is drawn here from lines and circles in a 32 unit box. To use designed icons, replace
the files with the same names and sizes; nothing else refers to the drawings.
"""

import math
from pathlib import Path
import struct

from PIL import Image, ImageDraw


ROOT = Path(__file__).resolve().parents[2]
TOOLBAR = ROOT / "dll/win32/explorerframe/res/toolbar"
START = ROOT / "media/graphics/start-button"
TOOLBAR_SIZES = (11, 16, 20, 24, 32, 40, 48, 64)
START_ICONS = {
    "base/shell/explorer/res/ico/258.ico": (16, 20, 24, 28, 32, 36, 40, 48, 64),
    "base/applications/osk/res/reactos.ico": (16,),
    "subsystems/win/win32k/user/user32/resources/oic_reactos.ico": (16, 32, 48),
}
START_COLOURS = {"default": (10, 108, 189), "hover": (64, 150, 222), "pressed": (8, 84, 148)}
INK, FILL = (92, 120, 150, 255), (92, 120, 150, 70)
BOX, SUPER = 32, 8


class Canvas:
    def __init__(self, size, origin=0, box=BOX):
        self.size, self.origin = size, origin
        self.unit = size * SUPER / box
        self.image = Image.new("RGBA", (size * SUPER, size * SUPER), (0, 0, 0, 0))

    def at(self, x, y):
        return (x - self.origin) * self.unit, (y - self.origin) * self.unit

    def put(self, mask, colour):
        part = Image.new("RGBA", self.image.size, colour[:3] + (0,))
        part.putalpha(mask.point(lambda value: value * colour[3] // 255))
        self.image.alpha_composite(part)

    def mask(self):
        mask = Image.new("L", self.image.size)
        return mask, ImageDraw.Draw(mask)

    def line(self, *points, width=2.4, colour=INK):
        mask, draw = self.mask()
        width = max(width * self.unit, 1.25 * SUPER)
        points = [self.at(*point) for point in points]
        draw.line(points, fill=255, width=round(width))
        for x, y in points:
            draw.ellipse((x - width / 2, y - width / 2, x + width / 2, y + width / 2), fill=255)
        self.put(mask, colour)

    def shape(self, *points, colour=FILL):
        mask, draw = self.mask()
        draw.polygon([self.at(*point) for point in points], fill=255)
        self.put(mask, colour)
        if colour == FILL:
            self.line(*points, points[0])

    def circle(self, x, y, radius, colour=INK):
        mask, draw = self.mask()
        draw.ellipse(self.at(x - radius, y - radius) + self.at(x + radius, y + radius), fill=255)
        self.put(mask, colour)

    def arc(self, x, y, radius, start, end):
        steps = 48
        angles = [math.radians(start + (end - start) * i / steps) for i in range(steps + 1)]
        self.line(*[(x + radius * math.cos(a), y + radius * math.sin(a)) for a in angles])

    def done(self):
        return self.image.resize((self.size, self.size), Image.Resampling.BOX)


def folder(c):
    c.shape((4, 26), (4, 7), (12, 7), (15, 10), (28, 10), (28, 26))


def back(c):
    c.line((27, 16), (5, 16))
    c.line((14, 7), (5, 16), (14, 25))


def forward(c):
    c.line((5, 16), (27, 16))
    c.line((18, 7), (27, 16), (18, 25))


def up(c):
    c.line((16, 27), (16, 5))
    c.line((7, 14), (16, 5), (25, 14))


def search(c):
    c.circle(13, 13, 8, FILL)
    c.arc(13, 13, 8, 0, 360)
    c.line((19, 19), (27, 27))


def folders(c):
    c.shape((4, 6), (28, 6), (28, 26), (4, 26))
    c.line((13, 6), (13, 26))
    c.line((8, 12), (9, 12))
    c.line((8, 18), (9, 18))


def move(c):
    folder(c)
    c.line((10, 18), (21, 18))
    c.line((17, 14), (21, 18), (17, 22))


def copy(c):
    folder(c)
    c.line((11, 18), (21, 18))
    c.line((16, 13), (16, 23))


def delete(c):
    c.shape((8, 9), (24, 9), (22, 28), (10, 28))
    c.line((5, 9), (27, 9))
    c.line((12, 8), (13, 4), (19, 4), (20, 8))


def undo(c):
    c.line((13, 5), (6, 12), (13, 19))
    c.line((6, 12), (19, 12))
    c.arc(19, 19, 7, -90, 90)
    c.line((19, 26), (12, 26))


def views(c):
    for y in (5, 13, 21):
        c.shape((5, y), (10, y), (10, y + 5), (5, y + 5))
        c.line((16, y + 2.5), (27, y + 2.5))


def dropdown(c):
    c.line((8, 12), (16, 20), (24, 12), width=3)


def start(c, colour):
    for x in (6.5, 16, 25.5):
        for y in (6.5, 16, 25.5):
            c.circle(x, y, 3.5, colour + (255,))


PICTURES = (("01-back", back), ("02-forward", forward), ("03-up", up), ("04-search", search), ("05-folders", folders),
            ("06-move", move), ("07-copy", copy), ("08-delete", delete), ("09-undo", undo), ("10-views", views),
            ("11-dropdown", dropdown))


def drawn(size, picture, *args):
    canvas = Canvas(size)
    picture(canvas, *args)
    return canvas.done()


def write_ico(frames, path):
    entries = []
    for frame in frames:
        size = frame.width
        pixels = frame.transpose(Image.Transpose.FLIP_TOP_BOTTOM).tobytes("raw", "BGRA")
        stride = (size + 31) // 32 * 4
        mask = bytearray(stride * size)
        for index, alpha in enumerate(pixels[3::4]):
            if alpha < 128:
                mask[index // size * stride + index % size // 8] |= 0x80 >> index % size % 8
        entries.append((size, struct.pack("<IiiHHIIiiII", 40, size, size * 2, 1, 32, 0, len(pixels) + len(mask), 0, 0, 0, 0)
                        + pixels + bytes(mask)))
    offset = 6 + 16 * len(entries)
    data = struct.pack("<HHH", 0, 1, len(entries))
    for size, entry in entries:
        data += struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(entry), offset)
        offset += len(entry)
    path.write_bytes(data + b"".join(entry for _, entry in entries))


def main():
    for name, picture in PICTURES:
        write_ico([drawn(size, picture) for size in TOOLBAR_SIZES], TOOLBAR / (name + ".ico"))
    for state, colour in START_COLOURS.items():
        canvas = Canvas(640, -4, 40)
        start(canvas, colour)
        canvas.done().save(START / (state + ".png"), optimize=True)
    for path, sizes in START_ICONS.items():
        write_ico([drawn(size, start, START_COLOURS["default"]) for size in sizes], ROOT / path)


if __name__ == "__main__":
    main()
