#!/usr/bin/env python3
# PROJECT:     LiberNT Build System
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Make the Courier New replacement from the FreeMono fonts of GNU FreeFont, or compare it with the shipped files
# COPYRIGHT:   Copyright 2026 LiberNT

import argparse
import os
import sys
import unicodedata

try:
    from fontTools.otlLib import builder
    from fontTools.pens.recordingPen import DecomposingRecordingPen
    from fontTools.ttLib import TTFont, newTable
    from fontTools.ttLib.tables import otTables
except ImportError:
    sys.exit("mkcourier.py: install fontTools first (python3-fonttools)")

FONTS = {
    "cour.ttf": ("FreeMono.ttf", "", "Regular", "RosCourierNew"),
    "courbd.ttf": ("FreeMonoBold.ttf", "Bold", "Bold", "RosCourierNew-Bold"),
    "courbi.ttf": ("FreeMonoBoldOblique.ttf", "Bold Italic", "Bold Oblique", "CourierNew-BoldItalic"),
    "couri.ttf": ("FreeMonoOblique.ttf", "Italic", "Italic", "RosCourierNew-Italic"),
}
FORMS = {"<isolated>": "isol", "<initial>": "init", "<medial>": "medi", "<final>": "fina"}
FEATURES = ["isol", "fina", "init", "medi", "rlig"]
ROUNDING = 5


def presentation_forms(cmap):
    forms = {feature: {} for feature in FEATURES}
    ligatures = []
    for code in sorted(cmap):
        if not (0xFB50 <= code <= 0xFDFF or 0xFE70 <= code <= 0xFEFF):
            continue
        tag, *letters = unicodedata.decomposition(chr(code)).split() or [""]
        letters = [int(letter, 16) for letter in letters]
        if tag not in FORMS or any(letter not in cmap for letter in letters):
            continue
        if len(letters) == 1:
            forms[FORMS[tag]].setdefault(cmap[letters[0]], cmap[code])
        elif len(letters) == 2 and letters[0] == 0x0644 and tag in ("<isolated>", "<final>"):
            ligatures.append((letters, tag, cmap[code]))
    for (lam, alef), tag, glyph in ligatures:
        first = forms["init" if tag == "<isolated>" else "medi"].get(cmap[lam])
        second = forms["fina"].get(cmap[alef])
        if first and second:
            forms["rlig"][(first, second)] = glyph
    return forms


def arabic_table(font):
    forms = presentation_forms(font.getBestCmap())
    gsub = otTables.GSUB()
    gsub.Version = 0x00010000
    gsub.LookupList = otTables.LookupList()
    gsub.LookupList.Lookup = []
    gsub.FeatureList = otTables.FeatureList()
    gsub.FeatureList.FeatureRecord = []
    for index, feature in enumerate(FEATURES):
        make = builder.buildLigatureSubstSubtable if feature == "rlig" else builder.buildSingleSubstSubtable
        gsub.LookupList.Lookup.append(builder.buildLookup([make(forms[feature])]))
        record = otTables.FeatureRecord()
        record.FeatureTag = feature
        record.Feature = otTables.Feature()
        record.Feature.FeatureParams = None
        record.Feature.LookupListIndex = [index]
        record.Feature.LookupCount = 1
        gsub.FeatureList.FeatureRecord.append(record)
    gsub.FeatureList.FeatureRecord.sort(key=lambda record: record.FeatureTag)
    script = otTables.ScriptRecord()
    script.ScriptTag = "arab"
    script.Script = otTables.Script()
    script.Script.LangSysRecord = []
    script.Script.DefaultLangSys = otTables.DefaultLangSys()
    script.Script.DefaultLangSys.LookupOrder = None
    script.Script.DefaultLangSys.ReqFeatureIndex = 0xFFFF
    script.Script.DefaultLangSys.FeatureIndex = list(range(len(FEATURES)))
    gsub.ScriptList = otTables.ScriptList()
    gsub.ScriptList.ScriptRecord = [script]
    table = newTable("GSUB")
    table.table = gsub
    return table


def make(source, output, style, subfamily, postscript):
    font = TTFont(source)
    for tag in ("GDEF", "GPOS", "GSUB", "FFTM"):
        if tag in font:
            del font[tag]
    for name in font.getGlyphOrder():
        glyph = font["glyf"][name]
        if hasattr(glyph, "program"):
            glyph.program.fromBytecode(b"")
    full = ("Courier New " + style).strip()
    names = font["name"]
    for record in list(names.names):
        text = {1: "Courier New", 2: subfamily, 3: "ReactOS " + full, 4: full, 6: postscript}.get(record.nameID)
        if text:
            names.setName(text, record.nameID, record.platformID, record.platEncID, record.langID)
    font["OS/2"].achVendID = "KHMZ"
    font["OS/2"].usMaxContext = 1
    if output.endswith("cour.ttf"):
        font["GSUB"] = arabic_table(font)
        font["OS/2"].usMaxContext = 2
    font["post"].formatType = 3.0
    font.save(output)


def outline(glyphs, name):
    pen = DecomposingRecordingPen(glyphs)
    glyphs[name].draw(pen)
    return [(what, [(round(x), round(y)) for x, y in filter(None, points)]) for what, points in pen.value]


def distance(first, second):
    if [(what, len(points)) for what, points in first] != [(what, len(points)) for what, points in second]:
        return None
    pairs = [pair for one, two in zip(first, second) for pair in zip(one[1], two[1])]
    return max((max(abs(a[0] - b[0]), abs(a[1] - b[1])) for a, b in pairs), default=0)


def substitutions(font):
    if "GSUB" not in font:
        return {}
    code = {}
    for value, name in sorted(font.getBestCmap().items(), reverse=True):
        code[name] = value
    table, found = font["GSUB"].table, {}
    for record in table.FeatureList.FeatureRecord:
        rules = found.setdefault(record.FeatureTag, {})
        for index in record.Feature.LookupListIndex:
            for part in table.LookupList.Lookup[index].SubTable:
                for first, second in getattr(part, "mapping", {}).items():
                    rules[code[first]] = code[second]
                for first, ligatures in getattr(part, "ligatures", {}).items():
                    for ligature in ligatures:
                        rules[(code[first], *(code[name] for name in ligature.Component))] = code[ligature.LigGlyph]
    return found


def compare(made, shipped):
    a, b = TTFont(made), TTFont(shipped)
    first, second = a.getBestCmap(), b.getBestCmap()
    one, two = a.getGlyphSet(), b.getGlyphSet()
    found = [f"U+{code:04X} is only in one of them" for code in sorted(first.keys() ^ second.keys())]
    rounded = 0
    for code in sorted(first.keys() & second.keys()):
        if a["hmtx"][first[code]][0] != b["hmtx"][second[code]][0]:
            found.append(f"U+{code:04X} has another width")
            continue
        moved = distance(outline(one, first[code]), outline(two, second[code]))
        if moved is None or moved > ROUNDING:
            found.append(f"U+{code:04X} has another outline")
        elif moved:
            rounded += 1
    for number in (1, 2, 3, 4, 6):
        if a["name"].getDebugName(number) != b["name"].getDebugName(number):
            found.append(f"name {number}: {a['name'].getDebugName(number)} and {b['name'].getDebugName(number)}")
    for tag, fields in (("hhea", ("ascent", "descent", "lineGap")), ("head", ("unitsPerEm", "macStyle")),
                        ("OS/2", ("usWinAscent", "usWinDescent", "sTypoAscender", "sTypoDescender", "sTypoLineGap",
                                  "xAvgCharWidth", "usWeightClass", "fsSelection", "achVendID", "usMaxContext"))):
        for field in fields:
            if getattr(a[tag], field) != getattr(b[tag], field):
                found.append(f"{tag}.{field}: {getattr(a[tag], field)} and {getattr(b[tag], field)}")
    if substitutions(a) != substitutions(b):
        found.append("the Arabic forms differ")
    return found, rounded, len(first)


def main():
    parser = argparse.ArgumentParser(description="Make the Courier New replacement from FreeMono")
    parser.add_argument("source", help="folder with the FreeMono*.ttf files of GNU FreeFont 20120503")
    parser.add_argument("output", help="folder for cour.ttf, courbd.ttf, courbi.ttf and couri.ttf")
    parser.add_argument("--compare", metavar="FOLDER", help="compare the result with the fonts in this folder")
    args = parser.parse_args()
    os.makedirs(args.output, exist_ok=True)
    problems = 0
    for name, (source, style, subfamily, postscript) in FONTS.items():
        output = os.path.join(args.output, name)
        make(os.path.join(args.source, source), output, style, subfamily, postscript)
        if args.compare:
            found, rounded, count = compare(output, os.path.join(args.compare, name))
            problems += len(found)
            print(f"{name}: {count} characters, {len(found)} differences, "
                  f"{rounded} outlines rounded by {ROUNDING} units of 1000 or less")
            for line in found[:20]:
                print("  " + line)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
