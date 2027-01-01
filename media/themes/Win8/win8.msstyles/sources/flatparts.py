"""Draw the taskbar, flyout button and light toolbar pictures from shapes and colours only."""
import os
import sys

from PIL import Image

from captionbuttons import save

SCALES = (100, 125, 150, 200)
CELL, MARGIN, RADIUS = 20, 8, 4
SAMPLES = 8
WHITE, BLACK, CLEAR = (255, 255, 255), (0, 0, 0), (0, 0, 0, 0)
BLUE, PALE_BLUE = (0, 95, 184), (153, 201, 240)

TASK = ((WHITE + (9,), WHITE + (10,)), (WHITE + (21,), WHITE + (18,)), (WHITE + (13,), WHITE + (18,)), (CLEAR, CLEAR),
        (WHITE + (31,), WHITE + (24,)), (WHITE + (41,), WHITE + (28,)))
TOOL = ((CLEAR, CLEAR),) + TASK[1:]
FLYOUT = {
    "NORMAL": ((WHITE + (15,), WHITE + (24,)), (WHITE + (26,), WHITE + (24,)), (WHITE + (8,), WHITE + (18,)),
               (WHITE + (11,), WHITE + (10,)), (BLUE + (255,), WHITE + (20,)), (BLUE + (230,), WHITE + (20,)),
               (BLUE + (204,), WHITE + (10,)), (WHITE + (40,), CLEAR)),
    "LIGHT": ((WHITE + (179,), BLACK + (36,)), (WHITE + (128,), BLACK + (36,)), (WHITE + (77,), BLACK + (26,)),
              (WHITE + (77,), BLACK + (15,)), (PALE_BLUE + (255,), BLACK + (36,)), (PALE_BLUE + (230,), BLACK + (36,)),
              (PALE_BLUE + (204,), BLACK + (26,)), (BLACK + (55,), CLEAR)),
}
DESKTOP = ((CLEAR, WHITE + (40,)), (WHITE + (21,), WHITE + (90,)), (WHITE + (13,), WHITE + (60,)))

HOT = ((229, 243, 255, 255), (204, 232, 255, 255))
PUSHED = ((204, 232, 255, 255), (153, 209, 255, 255))
NONE = (CLEAR, CLEAR)
LIGHT_TOOL = (NONE, HOT, PUSHED, NONE, PUSHED, PUSHED, NONE, HOT)
INK, GREY_INK = (40, 40, 40, 255), (40, 40, 40, 110)
LINE = BLACK + (38,)


def over(top, under):
    alpha = top[3] + under[3] * (255 - top[3]) / 255
    if not alpha:
        return CLEAR
    return tuple(round((top[i] * top[3] + under[i] * under[3] * (255 - top[3]) / 255) / alpha) for i in range(3)) + (round(alpha),)


def covered(x, y, box, radius):
    left, top, right, bottom = box
    hits = 0
    for i in range(SAMPLES * SAMPLES):
        px, py = x + (i % SAMPLES + 0.5) / SAMPLES, y + (i // SAMPLES + 0.5) / SAMPLES
        if left <= px <= right and top <= py <= bottom:
            dx = max(left + radius - px, px - right + radius, 0)
            dy = max(top + radius - py, py - bottom + radius, 0)
            hits += dx * dx + dy * dy <= radius * radius or not radius
    return hits / (SAMPLES * SAMPLES)


def faded(colour, part):
    return colour[:3] + (round(colour[3] * part),)


def plate(width, height, radius, stroke, fill, edge, right=None):
    image = Image.new("RGBA", (width, height), CLEAR)
    outer = (0, 0, right or width, height)
    inner = (stroke, stroke, (right or width) - stroke, height - stroke)
    for y in range(height):
        for x in range(width):
            whole = covered(x, y, outer, radius)
            ring = max(whole - covered(x, y, inner, max(radius - stroke, 0)), 0)
            image.putpixel((x, y), over(faded(edge, ring), faded(fill, whole if edge[3] < 255 else whole - ring)))
    return image


def stack(cells):
    image = Image.new("RGBA", (cells[0].width, sum(cell.height for cell in cells)), CLEAR)
    y = 0
    for cell in cells:
        image.paste(cell, (0, y))
        y += cell.height
    return image


def grown(cell, height):
    image = Image.new("RGBA", (cell.width, height), CLEAR)
    image.paste(cell, (0, 0))
    return image


def polygon(width, height, points, colour):
    image = Image.new("RGBA", (width, height), CLEAR)
    edges = list(zip(points, points[1:] + points[:1]))
    for y in range(height):
        for x in range(width):
            hits = 0
            for i in range(SAMPLES * SAMPLES):
                px, py = x + (i % SAMPLES + 0.5) / SAMPLES, y + (i // SAMPLES + 0.5) / SAMPLES
                inside = False
                for (ax, ay), (bx, by) in edges:
                    if (ay > py) != (by > py) and px < ax + (py - ay) * (bx - ax) / (by - ay):
                        inside = not inside
                hits += inside
            if hits:
                image.putpixel((x, y), faded(colour, hits / (SAMPLES * SAMPLES)))
    return image


def bars(width, height, *parts):
    image = Image.new("RGBA", (width, height), CLEAR)
    for box, colour in parts:
        image.paste(colour, box)
    return image


def scaled(states):
    for scale in SCALES:
        stroke = max(1, scale // 100)
        yield scale, stack([plate(CELL, CELL, RADIUS * scale / 100, stroke, fill, edge) for fill, edge in states])


def taskbar():
    for name, states in (("TASKBANDBUTTON", TASK), ("TASKBANDBUTTONNOEDGE", TOOL)):
        for scale, image in scaled(states):
            yield "NORMAL_" + name, scale, image
    for prefix, states in FLYOUT.items():
        for scale, image in scaled(states):
            yield prefix + "_FLYOUTBUTTON", scale, image
    yield "NORMAL_SHOWDESKTOP", 100, stack([bars(4, 4, ((0, 0, 4, 4), fill), ((0, 0, 1, 4), line)) for fill, line in DESKTOP])
    yield "NORMAL_SHOWDESKTOPVERTICAL", 100, stack([bars(4, 4, ((0, 0, 4, 4), fill), ((0, 0, 4, 1), line))
                                                    for fill, line in DESKTOP])


def chevron(ink):
    image = Image.new("RGBA", (10, 9), CLEAR)
    for x in (2, 5):
        arrow = polygon(10, 9, [(x, 4), (x + 1, 4), (x + 3.5, 6.5), (x + 1, 9), (x, 9), (x + 2.5, 6.5)], ink)
        image.alpha_composite(arrow)
    return image


def toolbar():
    inks = [GREY_INK if state == 3 else INK for state in range(8)]
    whole = stack([grown(plate(7, 7, 2, 1, *state), 8) for state in LIGHT_TOOL])
    yield "TOOLBARBUTTONS", whole
    yield "TOOLBARBUTTONSSPLIT", whole
    yield "TOOLBARBUTTONSSPLITDROPDOWN", whole.crop((2, 0, 7, whole.height))
    yield "TOOLBARBUTTONSSPLITDROPDOWNGLYPH", stack([polygon(7, 4, [(0, 0), (7, 0), (3.5, 3.5)], ink) for ink in inks])
    yield "TOOLBARDROPDOWNGLYPH", stack([polygon(7, 6, [(0, 1), (7, 1), (3.5, 4.5)], ink) for ink in inks])
    yield "CHEVRON", stack([chevron(ink) for ink in inks])
    yield "SEPARATOR", bars(6, 5, ((2, 0, 3, 5), LINE))
    yield "SEPARATORVERT", bars(5, 6, ((0, 2, 5, 3), LINE))
    yield "TOOLBARGRIPPER", bars(5, 4, ((1, 1, 3, 3), BLACK + (70,)))
    yield "TOOLBARGRIPPERVERT", bars(4, 5, ((1, 1, 3, 3), BLACK + (70,)))
    splitter = stack([plate(3, 3, 0, 1, CLEAR, edge) for edge in (CLEAR, BLACK + (38,), BLACK + (77,))])
    yield "REBARSPLITTER", splitter
    yield "REBARSPLITTERVERT", splitter
    yield "REBARBACKGROUND", bars(1, 2, ((0, 0, 1, 1), WHITE + (255,)), ((0, 1, 1, 2), (224, 224, 224, 255)))
    yield "STATUSBACKGROUND", bars(1, 2, ((0, 0, 1, 1), (224, 224, 224, 255)), ((0, 1, 1, 2), (240, 240, 240, 255)))
    yield "STATUSPANE", bars(2, 2, ((1, 0, 2, 1), (224, 224, 224, 255)))
    dots = [((x, y, x + 2, y + 2), BLACK + (70,)) for x, y in ((12, 6), (9, 9), (12, 9), (6, 12), (9, 12), (12, 12))]
    yield "RESIZEGRIP", bars(16, 16, *dots)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "bitmaps")
    for name, scale, image in taskbar():
        save(image, os.path.join(out, name + ("" if scale == 100 else str(scale)) + ".bmp"))
    for name, image in toolbar():
        save(image, os.path.join(out, "LIGHT_%s.bmp" % name))


if __name__ == "__main__":
    main()
