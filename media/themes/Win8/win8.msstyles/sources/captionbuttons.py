import base64
import io
import os
import re
import struct
import sys
from PIL import Image

WIDTH, HEIGHT = 46, 31
SMALL = 31
STATES = ("active", "hover", "pressed", "deactivated", "inactive", "hover-inactive", "pressed-inactive",
          "deactivated-inactive")
THEMES = {"NORMAL": "aero-caption", "LIGHT": "aero-caption-light"}
BUTTONS = {"CLOSEBUTTON": "close", "MINBUTTON": "minimize", "MAXBUTTON": "maximize", "RESTOREBUTTON": "restore"}
PLATES = {"SMALLCLOSEBUTTON": ("close", SMALL), "HELPBUTTON": ("help", WIDTH)}


def plate(svg, state):
    tag = re.search(r'<rect id="%s-center"[^>]*>' % state, svg).group(0)
    fill = re.search(r'fill="([^"]*)"', tag).group(1)
    if fill == "none":
        return (0, 0, 0, 0)
    opacity = re.search(r'fill-opacity="([^"]*)"', tag)
    return tuple(int(fill[i:i + 2], 16) for i in (1, 3, 5)) + (round(255 * float(opacity.group(1))) if opacity else 255,)


def glyph(svg, state):
    data = re.search(r'<image id="16-16-%s-glyph"[^>]*base64,([^"]*)"' % state, svg).group(1)
    return Image.open(io.BytesIO(base64.b64decode(data))).convert("RGBA")


def strip(svg, width, glyphs):
    image = Image.new("RGBA", (width, HEIGHT * len(STATES)), (0, 0, 0, 0))
    for index, state in enumerate(STATES):
        cell = Image.new("RGBA", (width, HEIGHT), plate(svg, state))
        if glyphs:
            mark = glyph(svg, state)
            cell.alpha_composite(mark, ((width - mark.width) // 2, (HEIGHT - mark.height) // 2))
        image.paste(cell, (0, index * HEIGHT))
    return image


def save(image, path):
    pixels = image.transpose(Image.Transpose.FLIP_TOP_BOTTOM).tobytes("raw", "BGRA")
    header = struct.pack("<IiiHHIIiiII4I4s48x", 108, image.width, image.height, 1, 32, 3, len(pixels), 2835, 2835, 0, 0,
                         0xFF0000, 0xFF00, 0xFF, 0xFF000000, b"BGRs")
    with open(path, "wb") as file:
        file.write(struct.pack("<2sIHHI", b"BM", 14 + len(header) + len(pixels), 0, 0, 14 + len(header)))
        file.write(header + pixels)


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(here, "..", "bitmaps")
    themes = os.path.join(here, "..", "..", "..", "KDE", "aurorae", "themes")
    for prefix, theme in THEMES.items():
        def read(name):
            return open(os.path.join(themes, theme, name + ".svg")).read()

        for bitmap, name in BUTTONS.items():
            save(strip(read(name), WIDTH, True), os.path.join(out, "%s_%s.bmp" % (prefix, bitmap)))
        for bitmap, (name, width) in PLATES.items():
            save(strip(read(name), width, False), os.path.join(out, "%s_%s.bmp" % (prefix, bitmap)))


if __name__ == "__main__":
    main()
