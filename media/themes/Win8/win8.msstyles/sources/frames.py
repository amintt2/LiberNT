import os
import sys
from PIL import Image

PALETTES = {
    "NORMAL": ((32, 32, 32), (43, 43, 43)),
    "LIGHT": ((243, 243, 243), (249, 249, 249)),
}


def frame(w, h, palette):
    im = Image.new("RGB", (w, h * len(palette)))
    for state, color in enumerate(palette):
        im.paste(color, (0, state * h, w, (state + 1) * h))
    return im


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "bitmaps")
    for prefix, palette in PALETTES.items():
        def save(im, name):
            im.save(os.path.join(out, prefix + "_" + name + ".bmp"))

        save(frame(8, 30, palette), "FRAMECAPTION")
        save(frame(8, 22, palette), "SMALLFRAMECAPTION")
        save(frame(8, 30, palette), "FRAMECAPTIONMIN")
        save(frame(6, 8, palette), "FRAMELEFT")
        save(frame(6, 8, palette), "FRAMERIGHT")
        save(frame(8, 6, palette), "FRAMEBOTTOM")
        save(frame(40, 20, palette), "FRAMECAPTIONSIZING")
        save(frame(40, 20, palette), "SMALLFRAMECAPTIONSIZING")
        save(frame(8, 30, palette), "FRAMEMAXIMIZED")


if __name__ == "__main__":
    main()
