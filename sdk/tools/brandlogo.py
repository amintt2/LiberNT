#!/usr/bin/env python3
# PROJECT:     LiberNT build tools
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Draw the brand name of the build as the bitmaps of the boot screen, Setup, About and other places
# COPYRIGHT:   Copyright 2026 LiberNT

import os
import struct
import sys

SUBROWS = 5
INK, WHITE, BLUE = (38, 42, 48), (255, 255, 255), (0, 97, 182)
PALE, LOGON = (198, 212, 223), (108, 148, 227)
NOTICE = "\u00a9 2026 LiberNT \u00b7 based on ReactOS \u00a9 1996\u20132026 ReactOS Team & Contributors"
BOOT_PALETTE = ((0, 0, 0), (27, 30, 32), (1, 97, 182), (46, 47, 47), (32, 59, 79), (49, 80, 102), (90, 95, 99),
                (89, 116, 135), (117, 138, 151), (154, 164, 169), (162, 183, 196), (177, 201, 213), (201, 204, 205),
                (204, 219, 226), (218, 227, 232), (244, 245, 246))


class Font:
    def __init__(self, path):
        with open(path, "rb") as stream:
            self.data = stream.read()
        count = self.read(">H", 4)[0]
        self.tables = {}
        for i in range(count):
            tag, _, offset, _ = self.read(">4sIII", 12 + 16 * i)
            self.tables[tag] = offset
        self.units = self.read(">H", self.tables[b"head"] + 18)[0]
        self.long_offsets = self.read(">h", self.tables[b"head"] + 50)[0]
        self.metric_count = self.read(">H", self.tables[b"hhea"] + 34)[0]
        self.glyphs = self.read_characters()

    def read(self, layout, offset):
        return struct.unpack_from(layout, self.data, offset)

    def read_characters(self):
        cmap = self.tables[b"cmap"]
        for i in range(self.read(">H", cmap + 2)[0]):
            table = cmap + self.read(">HHI", cmap + 4 + 8 * i)[2]
            if self.read(">H", table)[0] == 4:
                break
        else:
            sys.exit("brandlogo.py: the font has no format 4 character map")
        size = self.read(">H", table + 6)[0]
        ends, starts = table + 14, table + 16 + size
        glyphs = {}
        for i in range(0, size, 2):
            end, start = self.read(">H", ends + i)[0], self.read(">H", starts + i)[0]
            delta, position = self.read(">H", starts + size + i)[0], starts + 2 * size + i
            offset = self.read(">H", position)[0]
            for code in range(start, min(end, 0xFFFE) + 1):
                glyph = code
                if offset:
                    glyph = self.read(">H", position + offset + 2 * (code - start))[0]
                    if not glyph:
                        continue
                glyphs[code] = (glyph + delta) & 0xFFFF
        return glyphs

    def advance(self, glyph):
        return self.read(">H", self.tables[b"hmtx"] + 4 * min(glyph, self.metric_count - 1))[0]

    def contours(self, glyph):
        loca = self.tables[b"loca"]
        if self.long_offsets:
            start, end = self.read(">II", loca + 4 * glyph)
        else:
            start, end = (2 * value for value in self.read(">HH", loca + 2 * glyph))
        if start == end:
            return []
        at = self.tables[b"glyf"] + start
        count = self.read(">h", at)[0]
        return self.simple(at + 10, count) if count >= 0 else self.composite(at + 10)

    def composite(self, at):
        contours, more = [], True
        while more:
            flags, glyph = self.read(">HH", at)
            at += 4
            dx, dy = self.read(">hh" if flags & 1 else ">bb", at)
            at += 4 if flags & 1 else 2
            if not flags & 2 or flags & 0xC8:
                sys.exit("brandlogo.py: the font scales or anchors parts of a glyph")
            contours += [[(x + dx, y + dy, on) for x, y, on in contour] for contour in self.contours(glyph)]
            more = flags & 0x20
        return contours

    def simple(self, at, count):
        ends = self.read(">%dH" % count, at)
        at += 2 * count
        at += 2 + self.read(">H", at)[0]
        flags = []
        while len(flags) <= ends[-1]:
            flag = self.data[at]
            at += 1
            flags.append(flag)
            if flag & 8:
                flags += [flag] * self.data[at]
                at += 1
        axes = []
        for short, same in ((2, 16), (4, 32)):
            value, values = 0, []
            for flag in flags:
                if flag & short:
                    value += self.data[at] if flag & same else -self.data[at]
                    at += 1
                elif not flag & same:
                    value += self.read(">h", at)[0]
                    at += 2
                values.append(value)
            axes.append(values)
        points = [(x, y, flag & 1) for x, y, flag in zip(axes[0], axes[1], flags)]
        return [points[start:end + 1] for start, end in zip([0] + [end + 1 for end in ends], ends)]


def flatten(points):
    full = []
    for i, point in enumerate(points):
        before = points[i - 1]
        if not before[2] and not point[2]:
            full.append(((before[0] + point[0]) / 2, (before[1] + point[1]) / 2, 1))
        full.append(point)
    first = next(i for i, point in enumerate(full) if point[2])
    full = full[first:] + full[:first + 1]
    line, i = [full[0][:2]], 1
    while i < len(full):
        x, y, on = full[i]
        if on:
            line.append((x, y))
            i += 1
            continue
        (x0, y0), (x1, y1) = line[-1], full[i + 1][:2]
        for step in range(1, 9):
            t = step / 8
            line.append(((1 - t) ** 2 * x0 + 2 * t * (1 - t) * x + t * t * x1,
                         (1 - t) ** 2 * y0 + 2 * t * (1 - t) * y + t * t * y1))
        i += 2
    return line


def outline(font, text):
    lines, pen = [], 0
    for character in text:
        glyph = font.glyphs.get(ord(character))
        if glyph is None:
            sys.exit("brandlogo.py: the font has no glyph for %r" % character)
        lines += [[(x + pen, y) for x, y in flatten(contour)] for contour in font.contours(glyph)]
        pen += font.advance(glyph)
    xs, ys = [x for line in lines for x, _ in line], [y for line in lines for _, y in line]
    return lines, (min(xs), min(ys), max(xs), max(ys))


def cover(width, height, lines):
    rows = [[0.0] * width for _ in range(height)]
    crossings = [[] for _ in range(height * SUBROWS)]
    for line in lines:
        for (x0, y0), (x1, y1) in zip(line, line[1:]):
            if y0 == y1:
                continue
            turn = 1 if y1 > y0 else -1
            top, bottom = min(y0, y1), max(y0, y1)
            for row in range(max(0, int(top * SUBROWS - 0.5)), min(len(crossings), int(bottom * SUBROWS + 1.5))):
                y = (row + 0.5) / SUBROWS
                if top <= y < bottom:
                    crossings[row].append((x0 + (y - y0) * (x1 - x0) / (y1 - y0), turn))
    for row, points in enumerate(crossings):
        winding, start, target = 0, 0, rows[row // SUBROWS]
        for x, turn in sorted(points):
            if not winding:
                start = x
            winding += turn
            if winding:
                continue
            for column in range(max(0, int(start)), min(width, int(x) + 1)):
                target[column] += max(0, min(x, column + 1) - max(start, column)) / SUBROWS
    return [[min(1.0, value) for value in row] for row in rows]


def place(font, text, width, height, box):
    left, top, right, bottom = box
    lines, (x0, y0, x1, y1) = outline(font, text)
    scale = min((right - left) / (x1 - x0), (bottom - top) / (y1 - y0))
    dx = left + ((right - left) - (x1 - x0) * scale) / 2
    dy = top + ((bottom - top) - (y1 - y0) * scale) / 2
    return cover(width, height, [[(dx + (x - x0) * scale, dy + (y1 - y) * scale) for x, y in line] for line in lines])


def spread(rows, reach):
    for _ in range(2):
        rows = [[max(row[max(0, x - reach):x + reach + 1]) for x in range(len(row))] for row in rows]
        rows = [list(row) for row in zip(*rows)]
    for _ in range(2):
        rows = [[sum(row[max(0, x - reach):x + reach + 1]) / (2 * reach + 1) for x in range(len(row))] for row in rows]
        rows = [list(row) for row in zip(*rows)]
    return rows


def mix(back, ink, amount):
    return tuple(round(b + (i - b) * amount) for b, i in zip(back, ink))


def bitmap(width, height, depth, rows, palette=()):
    colors = b"".join(bytes((blue, green, red, 0)) for red, green, blue in palette)
    lines = []
    for row in reversed(rows):
        if depth == 4:
            row = list(row) + [0] * (width % 2)
            line = bytes(row[x] << 4 | row[x + 1] for x in range(0, len(row), 2))
        elif depth == 8:
            line = bytes(row)
        else:
            line = b"".join(bytes((pixel[2], pixel[1], pixel[0]) + tuple(pixel[3:])) for pixel in row)
        lines.append(line + bytes(-len(line) % 4))
    pixels = b"".join(lines)
    offset = 54 + len(colors)
    return (struct.pack("<2sIII", b"BM", offset + len(pixels), 0, offset) +
            struct.pack("<IiiHHIIiiII", 40, width, height, 1, depth, 0, len(pixels), 2835, 2835, len(palette), 0) +
            colors + pixels)


def banner(rows, back, ink):
    return bitmap(len(rows[0]), len(rows), 24, [[mix(back, ink, value) for value in row] for row in rows])


def logos(font, brand):
    yield "about.bmp", banner(place(font, brand, 413, 72, (90, 6, 323, 46)), PALE, INK)
    name = place(font, brand, 413, 72, (90, 8, 323, 48))
    notice = place(font, NOTICE, 413, 72, (6, 60, 306, 69))
    yield "setup.bmp", banner([[max(pair) for pair in zip(*rows)] for rows in zip(name, notice)], PALE, INK)
    yield "logon.bmp", banner(place(font, brand, 137, 86, (8, 26, 129, 60)), LOGON, WHITE)

    name = place(font, brand, 164, 400, (14, 180, 150, 220))
    yield "watermark.bmp", bitmap(164, 400, 24, [[BLUE if value >= 0.5 else (0, 0, 0) for value in row] for row in name])

    name = place(font, brand, 320, 159, (14, 50, 306, 110))
    halo = [[round(255 * max(pair)) for pair in zip(*rows)] for rows in zip(name, spread(name, 3))]
    yield "system.bmp", banner(name, WHITE, INK)
    yield "system_mask.bmp", bitmap(320, 159, 8, halo, [(value,) * 3 for value in range(256)])

    name = place(font, brand, 190, 224, (6, 90, 184, 134))
    ramp = sorted(range(16), key=lambda i: sum(BOOT_PALETTE[i]))
    ramp = [i for i in ramp if i != 2]
    yield "boot.bmp", bitmap(190, 224, 4, [
        [min(ramp, key=lambda i: abs(sum(BOOT_PALETTE[i]) - 735 * value)) for value in row] for row in name], BOOT_PALETTE)
    name = place(font, brand, 652, 120, (66, 12, 586, 108))
    yield "wordmark.bmp", bitmap(652, 120, 32, [[(round(255 * value),) * 3 + (255,) for value in row] for row in name])


def main():
    if len(sys.argv) != 4:
        sys.exit("usage: brandlogo.py <brand> <font.ttf> <output directory>")
    directory = sys.argv[3]
    os.makedirs(directory, exist_ok=True)
    for name, data in logos(Font(sys.argv[2]), sys.argv[1]):
        path = os.path.join(directory, name)
        if os.path.exists(path):
            with open(path, "rb") as stream:
                if stream.read() == data:
                    continue
        with open(path, "wb") as stream:
            stream.write(data)


if __name__ == "__main__":
    main()
