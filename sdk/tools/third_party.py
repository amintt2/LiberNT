#!/usr/bin/env python3
# PROJECT:     LiberNT Build System
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Check the inventory of third-party parts, and write its page and the notices of the image from it
# COPYRIGHT:   Copyright 2026 LiberNT

import argparse
import fnmatch
import json
import os
import re
import subprocess
import sys

INVENTORY = "media/doc/third-party.json"
RECORD = "media/doc/3rd Party Files.txt"
PAGE = "docs/third-party.md"
PINNED = "media/doc/third-party-sources.json"
NOTICES = "libernt/system32/licenses/third-party.txt"

REQUIRED = {"name", "paths", "origin", "version", "license", "image", "source", "status"}
OPTIONAL = {"texts", "comments", "installed", "no_notice", "source_at", "archive", "note"}
ARCHES = {"i386", "amd64", "arm", "arm64", "riscv64"}
SOURCES = {
    "no": "no",
    "here": "yes, this repository",
    "feed": "yes, the feed",
    "image": "yes, in the image",
    "archive": "yes, the source archive",
    "missing": "yes, **missing**",
}
STATUSES = {"ok", "unclear", "blocked"}

IGNORED = re.compile(r"^(modules/rostests|submodules/host-tests|docs)/|^[^/]+$")
BINARY = re.compile(
    r"\.(sys|dll|exe|efi|bin|fw|fd|itb|dtb|dtbo|elf|out|lib|a|o|cat|msi|cab|zip|xz|gz|7z|tlb|winmd|icc|icm|rom|ocx"
    r"|cpl|jar|wasm|clm_blob|hcd|img|dat|com|scr)$", re.I)
MEDIA = re.compile(r"\.(ttf|otf|fon|ttc|woff2?|wav|mp3|mid|dls|sf2|jpe?g|webp|gif|avi)$", re.I)
LEGAL = re.compile(
    r"(^|/)[^/]*(licen[cs]e|copying|copyright|notice|whence|eula|ofl\.txt)[^/]*$"
    r"|(^|/)(icon-)?(source|adwaita|tango|papirus|fluent)\.txt$|(^|/)sources\.json$", re.I)
CODE = re.compile(r"\.(c|cc|cpp|h|hpp|s|asm|inc|idl|rc|cmake|py|js|spec|xml|svg|bmp|ico)$", re.I)
PAYLOAD = re.compile(r"libernt_download_payload\(\S+/\S+ |https?://\S+\.(?:tar\.\w+|tgz|zip|exe|msi)\b")
WALLPAPERS = re.compile(r"^modules/wallpapers/[^/]+\.(png|bmp|jpe?g|webp)$", re.I)
ARTWORK = re.compile(r"^media/(graphics|themes)/([^/]+)/")


def read(root, name):
    with open(os.path.join(root, name), "rb") as f:
        data = f.read()
    for encoding in ("utf-8-sig", "latin-1"):
        try:
            return data.decode(encoding).replace("\r\n", "\n")
        except UnicodeDecodeError:
            pass


def tracked(root):
    if os.path.exists(os.path.join(root, ".git")):
        out = subprocess.run(["git", "-C", root, "-c", "core.quotePath=false", "ls-files", "-z", "--cached", "--others",
                              "--exclude-standard"], check=True, capture_output=True).stdout.decode("utf-8", "surrogateescape")
        return sorted(name for name in set(out.split("\0")) if name and os.path.lexists(os.path.join(root, name)))
    files = []
    for folder, folders, names in os.walk(root):
        relative = os.path.relpath(folder, root).replace(os.sep, "/")
        prefix = "" if relative == "." else relative + "/"
        folders[:] = [f for f in folders if not (prefix == "" and f.startswith("output-")) and f != ".git"]
        if prefix == "submodules/":
            folders[:] = [f for f in folders if f not in feeds(root)]
        files += [prefix + name for name in names]
    return sorted(files)


def feeds(root):
    return re.findall(r"^src-git\S*\s+(\S+)", read(root, "feeds.conf.default"), re.M)


def covers(pattern, name):
    return name == pattern or name.startswith(pattern.rstrip("/") + "/") or fnmatch.fnmatchcase(name, pattern)


def units(root, files):
    found = {}
    for feed in feeds(root):
        found["submodules/" + feed] = "feed"
    for name in files:
        parts = name.split("/")
        if "3rdparty" in parts[:-2]:
            index = parts.index("3rdparty")
            found.setdefault("/".join(parts[:index + 2]), "3rdparty folder")
        if IGNORED.search(name):
            continue
        artwork = ARTWORK.match(name)
        if artwork:
            found.setdefault(artwork.group(0).rstrip("/"), "artwork folder")
        if WALLPAPERS.search(name):
            found[name] = "wallpaper"
        elif MEDIA.search(name):
            found[name] = "font, picture, film or sound"
        elif BINARY.search(name):
            found[name] = "binary file"
        elif LEGAL.search(name) and not CODE.search(name):
            found[name] = "licence or origin file"
        elif name.startswith("submodules/") and name.endswith(".cmake") and PAYLOAD.search(read(root, name)):
            found[name] = "download"
    return found


def check_installed(root, files, item, errors):
    for path, where in item.get("installed", {}).items():
        folder, _, name = path.rpartition("/")
        if where not in files:
            errors.append(f"{item['name']}: {where} does not exist")
            continue
        text = read(root, where)
        calls = re.findall(r"(?:add_cd_file|mesa_stage_swcore)\s*\((.*?)\)", text, re.S)
        if name not in text or not any(re.search(re.escape(folder) + r"[\s)\"]", call + " ") for call in calls):
            errors.append(f"{item['name']}: {where} does not install {path}")


def check_sources(root, known, items):
    if PINNED not in known:
        return [f"{item['name']}: {PINNED} does not exist" for item in items if item.get("archive")]
    errors = []
    sources = json.loads(read(root, PINNED))["sources"]
    names = [source.get("name") for source in sources]
    for name in sorted({name for name in names if names.count(name) > 1}):
        errors.append(f"source {name}: listed twice")
    for source in sources:
        name = source.get("name", "?")
        pin = {"url", "sha256"} if "url" in source else {"git", "commit"}
        allowed = {"name", "rebuild", "compared", "with"} | pin | ({"paths"} if "git" in source else set())
        wrong = ({"name", "rebuild", "compared"} | pin) - source.keys() | source.keys() - allowed
        if wrong:
            errors.append(f"source {name}: missing or unknown fields: {', '.join(sorted(wrong))}")
            continue
        if not re.fullmatch(r"[0-9a-f]{64}" if "url" in source else r"[0-9a-f]{40}", source.get("sha256") or source["commit"]):
            errors.append(f"source {name}: give the full SHA-256 of the file or the full commit")
        for path in source.get("with", []):
            if not any(covers(path, file) for file in known):
                errors.append(f"source {name}: {path} does not exist")
        if not any(name in item.get("archive", []) for item in items):
            errors.append(f"source {name}: no part uses it")
    for item in items:
        for name in item.get("archive", []):
            if name not in names:
                errors.append(f"{item['name']}: the source {name} is not in {PINNED}")
    return errors


def check(root):
    errors = []
    inventory = json.loads(read(root, INVENTORY))
    items, own = inventory["parts"], inventory["own"]
    files = tracked(root)
    known = set(files)
    fetched = tuple("submodules/" + feed for feed in feeds(root))
    names = [item.get("name") for item in items]

    for name in sorted({name for name in names if names.count(name) > 1}):
        errors.append(f"{name}: listed twice")
    for item in items:
        name = item.get("name", "?")
        wrong = (REQUIRED - item.keys()) | (item.keys() - REQUIRED - OPTIONAL)
        if wrong:
            errors.append(f"{name}: missing or unknown fields: {', '.join(sorted(wrong))}")
            continue
        for field in ("origin", "version", "license"):
            if not item[field].strip():
                errors.append(f"{name}: {field} is empty; write \"not recorded\" when nobody knows it")
        image = item["image"]
        if image not in ("yes", "no", "optional") and not (isinstance(image, list) and image and set(image) <= ARCHES):
            errors.append(f"{name}: image must be yes, no, optional or a list of architectures")
        if item["source"] not in SOURCES:
            errors.append(f"{name}: unknown source value {item['source']}")
        if item["source"] == "no" and re.search(r"(?<![A-Z])L?GPL|MPL|CDDL", item["license"]) and " OR " not in item["license"]:
            errors.append(f"{name}: {item['license']} asks for the source, but the entry says no source offer is needed")
        if (item["source"] == "archive") != bool(item.get("archive")):
            errors.append(f"{name}: the source value archive and the list of sources in archive go together")
        if item["status"] not in STATUSES:
            errors.append(f"{name}: unknown status {item['status']}")
        if item["status"] != "ok" and not item.get("note"):
            errors.append(f"{name}: say in the note what is unclear or forbidden")
        notices = item.get("texts") or item.get("comments") or item.get("installed")
        if image != "no" and item["status"] == "ok" and not notices and not item.get("no_notice"):
            errors.append(f"{name}: goes into the image without a notice")
        for path in item.get("texts", []) + item.get("comments", []):
            if path not in known and not path.startswith(fetched):
                errors.append(f"{name}: the notice {path} does not exist")
        for path in item["paths"]:
            if path not in fetched and not any(covers(path, f) for f in files):
                errors.append(f"{name}: nothing matches the path {path}")
        check_installed(root, known, item, errors)
    errors += check_sources(root, known, items)
    for path in own:
        if not any(covers(path, f) for f in files):
            errors.append(f"own work: nothing matches the path {path}")

    patterns = own + [path for item in items for path in item.get("paths", [])]
    record = read(root, RECORD)
    for unit, kind in sorted(units(root, files).items()):
        if not any(covers(path, unit) for path in patterns):
            errors.append(f"{unit}: {kind} without an entry in {INVENTORY}")
        elif kind in ("feed", "3rdparty folder") and not re.search(r"^Path: " + re.escape(unit) + r"(\s|$)", record, re.M):
            errors.append(f"{unit}: {kind} without an entry in {RECORD}")
    for path in re.findall(r"^Path: (.+?)(?: \(feed\))?$", record, re.M):
        if not any(covers(pattern, path) or covers(path, pattern) for pattern in patterns):
            errors.append(f"{path}: listed in {RECORD} but not in {INVENTORY}")

    page = os.path.join(root, PAGE)
    if not errors and (not os.path.exists(page) or read(root, PAGE) != write_page(root, inventory)):
        errors.append(f"{PAGE} is out of date: run sdk/tools/third_party.py page")
    return errors


def cell(text):
    return text.replace("|", "\\|").replace("\n", " ")


def image_text(item):
    return item["image"] if isinstance(item["image"], str) else ", ".join(item["image"]) + " only"


def notice_text(item):
    if item["image"] == "no":
        return "not needed"
    places = ["`third-party.txt`"] if item.get("texts") or item.get("comments") else []
    places += [f"`{path.partition('/')[2]}`" for path in item.get("installed", {})]
    if places:
        return "yes: " + ", ".join(places)
    return "not needed: " + item["no_notice"] if item.get("no_notice") else "**no**"


def write_page(root, inventory):
    items = sorted(inventory["parts"], key=lambda item: item["name"].lower())
    lines = [
        "# Third-party parts of the image",
        "",
        "Every program, library, font, picture, sound, firmware and driver of other authors that LiberNT builds or ships, "
        "with its licence and what the licence asks for.",
        "",
        f"This page is written by `sdk/tools/third_party.py page` from `{INVENTORY}`. Change that file, not this page.",
        "",
        "## Rules",
        "",
        f"- A new feed, a new `3rdparty` folder, and a new font, picture, sound, firmware, binary or licence file needs an entry in "
        f"`{INVENTORY}`. The host test `licences.inventory` fails without it, because a part nobody wrote down ships without "
        "its notice.",
        f"- `texts` names licence files, `comments` names source files whose copyright comments are the notice. The build "
        f"gathers both into `%SystemRoot%\\System32\\licenses\\third-party.txt`. `installed` names a notice that another "
        "CMake file installs.",
        "- `source` says whether the licence asks for the source and where it is. `here` means the public LiberNT commit of "
        "the release holds it. `archive` means the file was built elsewhere: the field `archive` names its sources in "
        f"`{PINNED}`, and `sdk/tools/source_archive.py pack` puts them into the source archive of the release.",
        "- `status` is `blocked` when the part may not be given to others, and `unclear` when nobody can show that it may. "
        "Both need a note, and both must be settled before a release.",
        "- Write \"not recorded\" when the origin or the version is unknown. Do not guess.",
        "",
        "Paths of notices are below `%SystemRoot%`. `third-party.txt` is in `System32\\licenses`.",
        "",
    ]
    for status, title, text in (
            ("blocked", "May not be redistributed", "An image with these parts must not be given to others."),
            ("unclear", "Rights unclear", "Nothing in the repository shows that these parts may be given to others.")):
        lines += [f"## {title}", "", text, "", "| Part | Path | In the image | Why |", "| --- | --- | --- | --- |"]
        for item in items:
            if item["status"] == status:
                paths = ", ".join(f"`{path}`" for path in item["paths"])
                lines.append(f"| {cell(item['name'])} | {cell(paths)} | {image_text(item)} | {cell(item['note'])} |")
        lines.append("")
    lines += ["## Source still missing", "",
              "The licence of these parts asks for the source, and neither the repository nor the image holds it.", ""]
    missing = [item for item in items if item["source"] == "missing"]
    lines += ["| Part | In the image | What is missing |", "| --- | --- | --- |"] if missing else ["None."]
    for item in missing:
        lines.append(f"| {cell(item['name'])} | {image_text(item)} | {cell(item['source_at'])} |")
    if os.path.exists(os.path.join(root, PINNED)):
        lines += ["", "## Sources in the source archive", "",
                  "The files below were built outside this repository. Each source is pinned by its hash or commit.", "",
                  "| Source | For | Origin | How to rebuild | What was compared |", "| --- | --- | --- | --- | --- |"]
        for source in json.loads(read(root, PINNED))["sources"]:
            users = ", ".join(item["name"] for item in items if source["name"] in item.get("archive", []))
            origin = source.get("url") or f"{source['git']}, commit {source['commit']}"
            lines.append("| " + " | ".join(cell(text) for text in (
                f"`{source['name']}`", users, origin, source["rebuild"], source["compared"])) + " |")
    lines += ["", "## All parts", "",
              "| Part | Path | Origin | Version | Licence | In the image | Notice installed | Source offer needed |",
              "| --- | --- | --- | --- | --- | --- | --- | --- |"]
    for item in items:
        paths = ", ".join(f"`{path}`" for path in item["paths"])
        source = "no" if item["image"] == "no" else SOURCES[item["source"]]
        lines.append("| " + " | ".join(cell(text) for text in (
            item["name"], paths, item["origin"], item["version"], item["license"], image_text(item), notice_text(item),
            source)) + " |")
    return "\n".join(lines) + "\n"


def comments_of(text):
    comments = re.findall(r"/\*.*?\*/|<copyright>.*?</copyright>|(?:^[ \t]*(?://|#(?![a-z])|;)[^\n]*\n)+", text, re.S | re.M)
    for wanted in (r"copyright|public domain", r"licen[cs]e"):
        found = [comment.strip() for comment in comments if re.search(wanted, comment, re.I)]
        if found:
            return found
    return []


def write_notices(root, arch):
    items = json.loads(read(root, INVENTORY))["parts"]
    bodies, numbers, sections, used, missing = [], {}, [], [], []
    for item in sorted(items, key=lambda item: item["name"].lower()):
        image = item["image"]
        if image == "no" or (isinstance(image, list) and arch not in image):
            continue
        if not item.get("texts") and not item.get("comments"):
            continue
        refs = []
        for path in item.get("texts", []) + item.get("comments", []):
            if not os.path.exists(os.path.join(root, path)):
                folder = os.path.dirname(os.path.join(root, path))
                if os.path.isdir(folder) and os.listdir(folder):
                    sys.exit(f"third_party.py: {path} does not exist")
                missing.append(path)
                continue
            used.append(path)
            text = read(root, path)
            wanted = [text.strip("\n")] if path in item.get("texts", []) else comments_of(text)
            if not wanted:
                sys.exit(f"third_party.py: {path} holds no copyright comment")
            for body in wanted:
                key = " ".join(body.split())
                if key not in numbers:
                    bodies.append(body)
                    numbers[key] = len(bodies)
                if numbers[key] not in refs:
                    refs.append(numbers[key])
        lines = [item["name"], f"  Version: {item['version']}", f"  Origin:  {item['origin']}", f"  Licence: {item['license']}"]
        if item.get("source_at") and item["source"] != "missing":
            lines.append(f"  Source:  {item['source_at']}")
        elif item.get("archive"):
            lines.append(f"  Source:  the source archive of the release: {', '.join(item['archive'])}")
        lines.append("  Texts:   " + (", ".join(f"[{number}]" for number in refs) or "not available in this build"))
        sections.append("\n".join(lines))
    rule = "\n\n" + "-" * 70 + "\n"
    head = ("LiberNT contains the following parts of other authors. The numbers in brackets point to the licence\n"
            "texts and copyright notices below.\n\n")
    return (head + "\n\n".join(sections) + "".join(f"{rule}[{number + 1}]\n\n{body}" for number, body in enumerate(bodies)) + "\n",
            used, missing)


def check_image(root, listing):
    items = json.loads(read(root, INVENTORY))["parts"]
    with open(listing, encoding="utf-8") as f:
        installed = {line.split("=", 1)[0].strip().strip('"').lower() for line in f}
    errors = [] if NOTICES.lower() in installed else [f"{NOTICES} is not in the image"]
    for item in items:
        if item["image"] == "yes":
            errors += [f"{item['name']}: {path} is not in the image" for path in item.get("installed", {})
                       if path.lower() not in installed]
    return errors


def main():
    parser = argparse.ArgumentParser(description="Inventory of the third-party parts of LiberNT")
    parser.add_argument("--root", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("check", help="check the inventory against the tree")
    commands.add_parser("page", help=f"write {PAGE}")
    image = commands.add_parser("image", help="check that a file list of an image holds the notices")
    image.add_argument("list")
    notices = commands.add_parser("notices", help="write the notices that are installed")
    notices.add_argument("--arch", required=True, choices=sorted(ARCHES))
    notices.add_argument("--output", required=True)
    notices.add_argument("--depfile")
    args = parser.parse_args()
    root = os.path.abspath(args.root)

    if args.command == "page":
        with open(os.path.join(root, PAGE), "w", encoding="utf-8", newline="\n") as f:
            f.write(write_page(root, json.loads(read(root, INVENTORY))))
    elif args.command == "notices":
        text, used, missing = write_notices(root, args.arch)
        with open(args.output, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        for path in missing:
            print(f"third_party.py: {path} is not checked out, so its notice is left out", file=sys.stderr)
        if args.depfile:
            with open(args.depfile, "w", encoding="utf-8", newline="\n") as f:
                paths = [os.path.join(root, path).replace(" ", "\\ ") for path in dict.fromkeys(used)]
                f.write(args.output.replace(" ", "\\ ") + ": " + " ".join(paths) + "\n")
    else:
        errors = check(root) if args.command == "check" else check_image(root, args.list)
        for error in errors:
            print(error)
        print(f"{len(errors)} problems" if errors else "the inventory is complete")
        return 1 if errors else 0
    return 0


if __name__ == "__main__":
    sys.exit(main())
