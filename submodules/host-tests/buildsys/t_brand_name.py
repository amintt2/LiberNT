# PROJECT:     LiberNT host-native tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     The name people see comes from LIBERNT_BRAND_NAME; names that programs read do not
# COPYRIGHT:   Copyright 2026 LiberNT

import os
import re
import struct
import subprocess
import sys

ROOT, WORK, COMPILER = sys.argv[1:4]
TEXTS = os.path.join(ROOT, "sdk/tools/brandtext.py")
LOGOS = os.path.join(ROOT, "sdk/tools/brandlogo.py")
FONT = os.path.join(ROOT, "media/fonts/NotoSans-Bold.ttf")
FAILURES = []

RESOURCES = (
    ('1 "Welcome to LiberNT."', '1 "Welcome to @."'),
    ('1 "Exit\\nLiberNT\\tnow"', '1 "Exit\\n@\\tnow"'),
    ('CAPTION "LiberNT-Setup"', 'CAPTION "@-Setup"'),
    ('1 "ein LiberNTs"', '1 "ein @s"'),
    ('1 "LiberNT\\n(C) 2026 LiberNT Team"', '1 "@\\n(C) 2026 LiberNT Team"'),
    ('1 "Based on LiberNT and ReactOS"', None),
    ('1 "SOFTWARE\\\\LiberNT\\\\Update"', None),
    ('1 "$LiberNT.~BT"', None),
    ('1 "LiberNT.iso"', None),
    ('CONTROL "", 1, "LiberNTButton", 0, 0, 0, 1, 1', None),
    ('1 "https://github.com/LiberNT"', None),
    ('LiberNT ICON "LiberNT.ico"', None),
    ('VALUE "FileDescription", "LiberNT Calculator"', 'VALUE "FileDescription", "@ Calculator"'),
    ('VALUE "ProductName", "LiberNT Operating System"', None),
    ('VALUE "CompanyName", "LiberNT"', None),
    ('VALUE "LegalCopyright", "LiberNT"', None),
)
MESSAGES = (
    ('LiberNT cannot do this.', '@ cannot do this.'),
    ('SymbolicName=LiberNT', None),
    ('; LiberNT messages', None),
)
SETTINGS = (
    ('HKCR,"batfile","",0x00000000,"LiberNT Batch File"', 'HKCR,"batfile","",0x00000000,"@ Batch File"'),
    ('HKLM,"SYSTEM\\CurrentControlSet\\Services\\X","DisplayName",0x00000000,"LiberNT Service"',
     'HKLM,"SYSTEM\\CurrentControlSet\\Services\\X","DisplayName",0x00000000,"@ Service"'),
    ('HKLM,"X","DisplayName",0x00000000,"LiberNT Scheme"', None),
    ('HKCU,"AppEvents\\Schemes\\Names\\.Default","",0x00000002,"LiberNT Default"', None),
    ('BCD,"X","Element",,"LiberNT Setup"', 'BCD,"X","Element",,"@ Setup"'),
    ('HKCU,"X","Recent",0x00010000,"Tools\\LiberNT Explorer.lnk"', 'HKCU,"X","Recent",0x00010000,"Tools\\@ Explorer.lnk"'),
    ('HKLM,"X","ProductName",2,"LiberNT"', None),
    ('HKLM,"SOFTWARE\\LiberNT","",0,"1"', None),
    ('HKCR,".x","",0x00000000,"LiberNT.Paint"', None),
    ('[Strings]', None),
    ('EXPLORER_TITLE=LiberNT Explorer', 'EXPLORER_TITLE=@ Explorer'),
    ('EVENT_LABEL_21 = "Exit LiberNT"', 'EVENT_LABEL_21 = "Exit @"'),
    ('DESKTOP_SCHEME_0="LiberNT Standard"', None),
    ('Provider = "LiberNT Project"', None),
)


def check(condition, message):
    if not condition:
        FAILURES.append(message)


def read(path):
    with open(path, "rb") as stream:
        return stream.read()


def write(name, text):
    path = os.path.join(WORK, name)
    with open(path, "wb") as stream:
        stream.write(text.encode())
    return path


def check_lines(output, samples, brand):
    lines = [line for line in output.decode().splitlines() if line and not line.startswith("#")]
    check(len(lines) == len(samples), "%d lines became %d" % (len(samples), len(lines)))
    for line, (source, expected) in zip(lines, samples):
        expected = (expected or source).replace("@", brand)
        check(line == expected, "%s became %s, expected %s" % (source, line, expected))


def check_texts(brand):
    source = write("texts.rc", "\n".join(line for line, _ in RESOURCES) + "\n")
    command = [sys.executable, TEXTS, "rc", COMPILER, "-U", "WIN32", "-DBRAND_TEXT=" + brand, "-E", "-xc", source]
    output = os.path.join(WORK, "texts.i")
    check(subprocess.call(command + ["-o", output]) == 0, "the preprocessor failed")
    check_lines(read(output), RESOURCES, brand)
    check_lines(subprocess.run(command, stdout=subprocess.PIPE).stdout, RESOURCES, brand)
    for mode, samples in (("mc", MESSAGES), ("inf", SETTINGS)):
        source = write("texts." + mode, "\n".join(line for line, _ in samples) + "\n")
        output = source + ".brand"
        check(subprocess.call([sys.executable, TEXTS, mode, brand, source, output]) == 0, mode + " failed")
        check_lines(read(output), samples, brand)


def check_source_texts(brand):
    source = os.path.join(ROOT, "dll/win32/shell32/lang/en-US.rc")
    data = b'# 1 "%s"\n' % source.encode() + read(source)
    path = os.path.join(WORK, "shell32.rc")
    with open(path, "wb") as stream:
        stream.write(data)
    output = subprocess.run([sys.executable, TEXTS, "rc", "cat", "-DBRAND_TEXT=" + brand, path],
                            stdout=subprocess.PIPE).stdout.decode()
    check('"This %s version is registered to:"' % brand in output, "About keeps the old name")
    check('"LiberNT was brought to you by:"' in output, "About renames the project of its authors")
    check('"Copyright 2026 LiberNT Team"' in output, "About renames the copyright holder")


def registry_values(data):
    locales, values, strings = {}, [], None
    for line in data.decode("utf-8-sig").splitlines():
        section = re.match(r"\s*\[(\w+)(?:\.(\w+))?\]", line)
        entry = re.match(r"\s*(\w+)\s*=\s*\"([^\"]*)\"", line)
        if section:
            strings = locales.setdefault(section.group(2) or "", {}) if section.group(1) == "Strings" else None
        elif strings is not None and entry:
            strings[entry.group(1)] = entry.group(2)
        elif strings is None and line.startswith("HK"):
            values.append(line)
    found = {}
    for locale, texts in locales.items() or {"": {}}.items():
        for number, value in enumerate(values):
            found[locale, number] = re.sub(r"%(\w+)%", lambda name: texts.get(name.group(1), name.group(0)), value)
    return found


def check_stored_names(brand):
    stored = re.compile(r'HKCU,"(?:Control Panel\\|AppEvents\\Schemes|SOFTWARE\\Microsoft\\Windows NT\\)', re.I)
    schemes = 0
    for name in ("hivedef", "hivesft", "hivesys", "hivewow64"):
        source = os.path.join(ROOT, "image/data", name + ".inf")
        output = os.path.join(WORK, name + ".inf")
        check(subprocess.call([sys.executable, TEXTS, "inf", brand, source, output]) == 0, name + " failed")
        before, after = registry_values(read(source)), registry_values(read(output))
        check(before.keys() == after.keys(), name + " lost values")
        for key, value in before.items():
            if stored.match(value):
                schemes += "LegacyName" in value and "LiberNT" in value
                check(after[key] == value, "%s [%s]: %s became %s" % (name, key[0], value, after[key]))
            if '"ProductName"' in value:
                check(after[key] == value, "%s: %s became %s" % (name, value, after[key]))
    check(schemes >= 4 * 30, "only %d scheme names were compared" % schemes)


def check_images():
    images = read(os.path.join(ROOT, "image/images.cmake")).decode()
    bcd = read(os.path.join(ROOT, "image/bcd/CMakeLists.txt")).decode()
    check('set(ISO_MANUFACTURER "LiberNT Project")' in images, "images.cmake changes the publisher")
    check('set(ISO_VOLNAME      "${LIBERNT_BRAND_NAME}")' in images, "images.cmake does not label the volume with the name")
    check('-publisher "LiberNT Project" -preparer "LiberNT Project"' in bcd, "image/bcd changes the publisher")


def check_logos(brand):
    sizes = {"about.bmp": (413, 72, 24), "boot.bmp": (190, 224, 4), "logon.bmp": (137, 86, 24),
             "setup.bmp": (413, 72, 24), "system.bmp": (320, 159, 24), "system_mask.bmp": (320, 159, 8),
             "watermark.bmp": (164, 400, 24), "wordmark.bmp": (652, 120, 32)}
    made = []
    for name in (brand, "Another"):
        directory = os.path.join(WORK, name)
        check(subprocess.call([sys.executable, LOGOS, name, FONT, directory]) == 0, "no logos for " + name)
        made.append({file: read(os.path.join(directory, file)) for file in sizes})
    for file, (width, height, depth) in sizes.items():
        data = made[0][file]
        header = struct.unpack_from("<iiHHI", data, 18)
        check(data[:2] == b"BM" and header == (width, height, 1, depth, 0), "%s has the header %s" % (file, header))
        check(struct.unpack_from("<I", data, 2)[0] == len(data), file + " has the wrong size")
        check(data != made[1][file], file + " does not show the name")


def main():
    os.makedirs(WORK, exist_ok=True)
    definitions = re.findall(r'^set\(LIBERNT_BRAND_NAME "([^"]+)"\)$',
                             read(os.path.join(ROOT, "sdk/include/libernt/version.cmake")).decode(), re.M)
    check(len(definitions) == 1, "version.cmake defines the name %d times" % len(definitions))
    for brand in definitions + ["Another"]:
        check_texts(brand)
        check_source_texts(brand)
        check_stored_names(brand)
    check_images()
    check_logos(definitions[0])
    for failure in FAILURES:
        print("FAIL:", failure)
    sys.exit(bool(FAILURES))


main()
