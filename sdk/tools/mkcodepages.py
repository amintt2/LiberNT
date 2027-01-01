#!/usr/bin/env python3
# PROJECT:     LiberNT Build System
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Write the code page tables of media/nls/src from the public tables of the Unicode Consortium
# COPYRIGHT:   Copyright 2026 LiberNT

import argparse
import os
import re
import sys

COMMIT = "6eac2f4d349d9f4a0825103bb41845d8e5ab7add"
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
ADDITIONS = "media/nls/additions.txt"
OEM = {437, 720, 737, 775, 850, 852, 855, 857, 858, 860, 861, 862, 863, 864, 865, 866, 869, 874}
GLYPHS = [0x0000, 0x263A, 0x263B, 0x2665, 0x2666, 0x2663, 0x2660, 0x2022, 0x25D8, 0x25CB, 0x25D9, 0x2642, 0x2640, 0x266A, 0x266B, 0x263C,
          0x25BA, 0x25C4, 0x2195, 0x203C, 0x00B6, 0x00A7, 0x25AC, 0x21A8, 0x2191, 0x2193, 0x2192, 0x2190, 0x221F, 0x2194, 0x25B2, 0x25BC]


class CodePage:
    def __init__(self, number, source):
        self.number = number
        self.source = source
        self.width = 1
        self.default = 0x3F
        self.unicode_default = 0x3F
        self.to_unicode = {}
        self.to_bytes = {}

    def read_ucm(self, path):
        with open(path, encoding="utf-8") as f:
            for line in f:
                mapping = re.match(r"<U([0-9A-F]{4})> +((?:\\x[0-9A-F]{2})+) +\|([013])", line)
                if mapping:
                    character = int(mapping[1], 16)
                    code = int(mapping[2].replace("\\x", ""), 16)
                    if mapping[3] in "03":
                        self.to_unicode[code] = character
                    if mapping[3] in "01":
                        self.to_bytes[character] = code
                elif line.startswith("<subchar>"):
                    self.default = int(line.split()[1].replace("\\x", ""), 16)
                elif line.startswith("<mb_cur_max>"):
                    self.width = int(line.split()[1])

    def add(self, kind, words):
        if kind == "unicode-default":
            self.unicode_default = int(words[0], 16)
        else:
            table = self.to_unicode if kind == "byte" else self.to_bytes
            first, _, last = words[0].partition("-")
            first = int(first, 16)
            last = int(last, 16) if last else first
            for offset, value in enumerate(words[1:]):
                table[first + offset] = int(value, 16)
            if len(words) == 2:
                for code in range(first, last + 1):
                    table[code] = int(words[1], 16)
            elif last != first and last != first + len(words) - 2:
                sys.exit(f"mkcodepages.py: {self.number} {words[0]}: {len(words) - 1} values")

    def text(self):
        lines = [f"; Written by sdk/tools/mkcodepages.py from {self.source} and {ADDITIONS}. Do not edit.", f"CODEPAGE {self.number}", "",
                 f"CPINFO {self.width} 0x{self.default:02x} 0x{self.unicode_default:04x}", ""]
        single = sorted(code for code in self.to_unicode if code < 256)
        lines.append(f"MBTABLE {len(single)}")
        lines += [f"0x{code:02x} 0x{self.to_unicode[code]:04x}" for code in single]
        if self.number in OEM:
            lines += ["", "GLYPHTABLE 32"]
            lines += [f"0x{code:02x} 0x{code if self.number == 864 else GLYPHS[code]:04x}" for code in range(1, 32)]
            lines.append("0x7f 0x2302")
        if self.width == 2:
            leads = sorted({code >> 8 for code in self.to_unicode if code > 255})
            ranges = []
            for lead in leads:
                if ranges and ranges[-1][1] == lead - 1:
                    ranges[-1][1] = lead
                else:
                    ranges.append([lead, lead])
            lines += ["", f"DBCSRANGE {len(ranges)}"]
            for first, last in ranges:
                lines += ["", f"0x{first:02x} 0x{last:02x}"]
                for lead in range(first, last + 1):
                    trails = sorted(code & 255 for code in self.to_unicode if code >> 8 == lead)
                    lines += ["", f"DBCSTABLE {len(trails)} ;LeadByte = 0x{lead:02x}"]
                    lines += [f"0x{trail:02x} 0x{self.to_unicode[lead << 8 | trail]:04x}" for trail in trails]
        lines += ["", f"WCTABLE {len(self.to_bytes)}"]
        lines += [f"0x{character:04x} 0x{self.to_bytes[character]:0{2 * self.width}x}" for character in sorted(self.to_bytes)]
        return "\n".join(lines + ["", "ENDCODEPAGE"]) + "\n"


def read_pages(ucm):
    pages = {}
    with open(os.path.join(ROOT, ADDITIONS), encoding="utf-8") as f:
        for line in f:
            words = line.split("#")[0].split()
            if not words:
                continue
            numbers, kind, words = words[0], words[1], words[2:]
            if kind == "from":
                page = CodePage(int(numbers), words[0])
                if words[0] != "here":
                    page.read_ucm(os.path.join(ucm, words[0]))
                pages[page.number] = page
            else:
                for number in numbers.split(","):
                    pages[int(number)].add(kind, words)
    return pages


def main():
    parser = argparse.ArgumentParser(description=f"Write media/nls/src from charset/data/ucm of unicode-org/icu-data, commit {COMMIT}")
    parser.add_argument("ucm", help="the folder charset/data/ucm")
    parser.add_argument("output", nargs="?", default=os.path.join(ROOT, "media/nls/src"))
    args = parser.parse_args()
    for number, page in read_pages(args.ucm).items():
        with open(os.path.join(args.output, f"c_{number:03}.txt"), "w", encoding="ascii", newline="\n") as f:
            f.write(page.text())
    return 0


if __name__ == "__main__":
    sys.exit(main())
