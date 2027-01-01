#!/usr/bin/env python3
# PROJECT:     LiberNT build tools
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Put the brand name of the build in the texts of resource scripts, message files and INF files
# COPYRIGHT:   Copyright 2026 LiberNT

import re
import subprocess
import sys

SOURCE_NAME = b"LiberNT"
BRAND_ARGUMENT = "-DBRAND_TEXT="
LITERAL = re.compile(rb'(L?")((?:[^"\\\r\n]|\\\r?\n|\\[^\r\n])*)(")')
UNIT = re.compile(rb'\\\r?\n|\\.|.', re.S)
LINE_BREAK = re.compile(rb'(?<!\\)((?:\\\\)*\\[nr])')
CREDIT = re.compile(rb'\(C\)|\xc2\xa9|&copy;|Copyright|ReactOS|LiberNT[ -](?:Team|Project|Contributors)'
                    rb'|libernt\.com|github\.com|Aliberti|\xd0\x90\xd0\xbb\xd0\xb8\xd0\xb1\xd0\xb5\xd1\x80\xd1\x82\xd0\xb8', re.I)
LINE_MARKER = re.compile(rb'^#(?:line)? \d+ "([^"]*)"')
VERSION_VALUE = re.compile(rb'^\s*VALUE\s+"(\w+)"', re.I)
DIALOG = re.compile(rb'^\s*(\w+)\s+DIALOG(?:EX)?\b', re.I)
MESSAGE_FIELD = re.compile(rb'^(?:;|\s*\w+\s*=)')
INF_SECTION = re.compile(rb'^\s*\[([^\]]*)\]')

# Only fields that are nothing but text on the screen. Programs find a scheme, a printer or a provider by its stored name
INF_STRING = re.compile(rb'^(\s*(?:EVENT_LABEL_\d+|SCFFILE|\w+_SERVICE(?:_DESCRIPTION)?|\w+_(?:TITLE|DESC))\s*=\s*"?)([^";]*)(.*)$', re.S)
INF_VALUE = re.compile(rb'^(\s*(?:HKCR,"[^"]*",""|HKLM,"SYSTEM\\CurrentControlSet\\Services\\[^"\\]+","DisplayName"'
                       rb'|HKLM,"SOFTWARE\\Microsoft\\CTF\\TIP\\[^"]*","Description"|BCD,"[^"]*","Element"),[^,"]*,")([^"]*)(".*)$', re.S)
INF_SHORTCUT = re.compile(rb'(?<=\\)LiberNT(?= [^"\\]*\.lnk")')

# Tests, and texts about the source project itself: its developers' remote help and the list of its authors in About
KEPT_FILES = re.compile(rb'(?:^|/)(?:netassist|modules/rostests)/')
KEPT_DIALOGS = re.compile(rb'(?:^|/)dll/win32/shell32/.*:(?:IDD_ABOUT_AUTHORS|3)$')


def is_name(before, after, following):
    if before in (b"\\\\", b"$", b".", b"/", b"_") or before.isalnum():
        return False
    if after in (b"\\\\", b"_") or after.isdigit() or after.isupper():
        return False
    return not (after == b"." and following.isalnum())


def brand_words(text, brand):
    units = UNIT.findall(text)
    size = len(SOURCE_NAME)
    out, i = [], 0
    while i < len(units):
        if b"".join(units[i:i + size]) == SOURCE_NAME:
            around = [units[k] if 0 <= k < len(units) else b"" for k in (i - 1, i + size, i + size + 1)]
            if is_name(*around):
                out.append(brand)
                i += size
                continue
        out.append(units[i])
        i += 1
    return b"".join(out)


def brand_text(text, brand):
    if SOURCE_NAME not in text:
        return text
    return b"".join(part if CREDIT.search(part) else brand_words(part, brand) for part in LINE_BREAK.split(text))


def brand_literals(line, brand):
    return LITERAL.sub(lambda match: match.group(1) + brand_text(match.group(2), brand) + match.group(3), line)


def brand_resources(data, brand):
    out, path, dialog = [], b"", b""
    for line in data.splitlines(keepends=True):
        marker = LINE_MARKER.match(line)
        if marker:
            path = marker.group(1).replace(b"\\\\", b"/")
        elif SOURCE_NAME in line or b"DIALOG" in line.upper():
            start, value = DIALOG.match(line), VERSION_VALUE.match(line)
            if start:
                dialog = start.group(1)
            kept = KEPT_FILES.search(path) or KEPT_DIALOGS.search(path + b":" + dialog)
            if not kept and not (value and value.group(1).lower() != b"filedescription"):
                line = brand_literals(line, brand)
        elif line.strip().upper() in (b"END", b"}"):
            dialog = b""
        out.append(line)
    return b"".join(out)


def brand_messages(data, brand):
    return b"".join(line if MESSAGE_FIELD.match(line) else brand_text(line, brand)
                    for line in data.splitlines(keepends=True))


def brand_inf(data, brand):
    out, strings = [], False
    for line in data.splitlines(keepends=True):
        section = INF_SECTION.match(line)
        if section:
            strings = section.group(1).lower().startswith(b"strings")
        match = (INF_STRING if strings else INF_VALUE).match(line)
        if match and b"\\" not in match.group(2):
            line = match.group(1) + brand_words(match.group(2), brand) + match.group(3)
        out.append(INF_SHORTCUT.sub(lambda _: brand, line))
    return b"".join(out)


def preprocess(command):
    brand = [argument[len(BRAND_ARGUMENT):].encode() for argument in command if argument.startswith(BRAND_ARGUMENT)]
    if len(brand) != 1:
        sys.exit("brandtext.py: rc needs one %s<name>" % BRAND_ARGUMENT)
    brand = brand[0]
    command = [argument for argument in command if not argument.startswith(BRAND_ARGUMENT)]
    if "-o" in command:
        output = command[command.index("-o") + 1]
        status = subprocess.call(command)
        if status:
            return status
        with open(output, "rb") as stream:
            data = stream.read()
        with open(output, "wb") as stream:
            stream.write(brand_resources(data, brand))
        return 0
    result = subprocess.run(command, stdout=subprocess.PIPE)
    sys.stdout.buffer.write(brand_resources(result.stdout, brand))
    return result.returncode


def main():
    if len(sys.argv) < 4 or sys.argv[1] not in ("rc", "mc", "inf"):
        sys.exit("usage: brandtext.py rc <preprocessor> -DBRAND_TEXT=<brand> [argument]...\n"
                 "       brandtext.py mc|inf <brand> <input> <output>")
    mode, brand = sys.argv[1], sys.argv[2].encode()
    if mode == "rc":
        sys.exit(preprocess(sys.argv[2:]))
    if len(sys.argv) != 5:
        sys.exit("brandtext.py: %s needs an input and an output" % mode)
    with open(sys.argv[3], "rb") as stream:
        data = stream.read()
    with open(sys.argv[4], "wb") as stream:
        stream.write((brand_messages if mode == "mc" else brand_inf)(data, brand))


if __name__ == "__main__":
    main()
