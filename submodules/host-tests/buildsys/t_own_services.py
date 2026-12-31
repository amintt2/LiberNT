#!/usr/bin/env python3
# PROJECT:     LiberNT host-native tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     The services are defined once, and no program carries an address of the LiberNT services
# COPYRIGHT:   Copyright 2026 LiberNT

import os
import re
import sys

ROOT = sys.argv[1]
FOLDERS = ("base", "bootloader", "dll", "drivers", "hal", "image", "media/inf", "ntos", "sdk/include/libernt", "subsystems")
KINDS = (".c", ".cpp", ".h", ".hpp", ".inc", ".inf", ".in", ".reg", ".rc", ".cmake", ".txt", ".xml", ".spec")
SERVICE = re.compile(rb"\blibernt\.com\b|discord\.gg/|matrix\.to/|github\.com/LiberNT/", re.I)
KNOWN = (
    ("base/applications/network/netassist/lang/", "links that are hidden without a relay"),
    ("base/setup/libernt/oobeapps.inf", "packages the user picks"),
    ("dll/cpl/sysdm/lang/", "a link text, general.c opens the homepage"),
    ("dll/win32/netid/lang/", "an example of a domain name"),
    ("dll/win32/rasdlg/lang/", "an example of a host name"),
    ("sdk/include/libernt/updatefeed.h", "the address that is refused"),
)


def main():
    failures = []
    with open(os.path.join(ROOT, "sdk/include/libernt/version.cmake"), encoding="utf-8") as stream:
        text = stream.read()
    for name in ("LIBERNT_UPDATE_FEED", "LIBERNT_RELAY_HOST", "LIBERNT_HOMEPAGE_URL"):
        values = re.findall(r'^set\(%s "([^"]*)"\)$' % name, text, re.M)
        if len(values) != 1:
            failures.append("version.cmake defines %s %d times" % (name, len(values)))
        elif SERVICE.search(values[0].encode()):
            failures.append("%s is a LiberNT service: %s" % (name, values[0]))
    for folder in FOLDERS:
        for directory, _, files in os.walk(os.path.join(ROOT, folder)):
            for file in files:
                path = os.path.join(directory, file)
                name = os.path.relpath(path, ROOT).replace(os.sep, "/")
                if not file.lower().endswith(KINDS) or name.startswith(tuple(known for known, _ in KNOWN)):
                    continue
                with open(path, "rb") as stream:
                    for number, line in enumerate(stream, 1):
                        if SERVICE.search(line):
                            failures.append("%s:%d: %s" % (name, number, line.strip().decode("utf-8", "replace")[:120]))
    for failure in failures:
        print("FAIL:", failure)
    sys.exit(bool(failures))


main()
