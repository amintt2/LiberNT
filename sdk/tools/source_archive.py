#!/usr/bin/env python3
# PROJECT:     LiberNT Build System
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Pack the source archive of a release: LiberNT, the feeds and the pinned sources of files built elsewhere
# COPYRIGHT:   Copyright 2026 LiberNT

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import urllib.parse
import urllib.request

INVENTORY = "media/doc/third-party.json"
SOURCES = "media/doc/third-party-sources.json"


def load(root, name):
    with open(os.path.join(root, name), encoding="utf-8") as f:
        return json.load(f)


def git(folder, *args):
    result = subprocess.run(["git", "-C", folder, *args], capture_output=True, text=True, encoding="utf-8")
    if result.returncode:
        sys.exit(f"source_archive.py: git {args[0]} failed in {folder}: {result.stderr.strip()}")
    return result.stdout.strip()


def digest(path):
    result = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            result.update(block)
    return result.hexdigest()


def file_name(source):
    if "url" in source:
        return urllib.parse.unquote(source["url"].rpartition("/")[2])
    return f"{source['name']}-{source['commit'][:12]}.tar.gz"


def archive(repository, commit, prefix, output, paths=()):
    part = output + ".part"
    git(repository, "archive", "--format=tar.gz", f"--prefix={prefix}/", "-o", part, commit, "--", *paths)
    os.replace(part, output)


def download(source, output):
    part = output + ".part"
    with urllib.request.urlopen(source["url"], timeout=60) as response, open(part, "wb") as f:
        shutil.copyfileobj(response, f)
    found = digest(part)
    if found != source["sha256"]:
        os.remove(part)
        sys.exit(f"source_archive.py: {source['url']} has the SHA-256 {found}, not {source['sha256']}")
    os.replace(part, output)


def clone(source, cache, output):
    repository = os.path.join(cache, "git", source["name"])
    os.makedirs(repository, exist_ok=True)
    git(repository, "init", "-q")
    git(repository, "config", "remote.origin.url", source["git"])
    paths = source.get("paths", [])
    options = []
    if paths:
        git(repository, "config", "remote.origin.promisor", "true")
        git(repository, "config", "remote.origin.partialclonefilter", "blob:none")
        git(repository, "sparse-checkout", "set", "--no-cone", *("/" + path for path in paths))
        options = ["--filter=blob:none"]
    git(repository, "fetch", "-q", "--depth", "1", *options, "origin", source["commit"])
    if git(repository, "rev-parse", "FETCH_HEAD^{commit}") != source["commit"]:
        sys.exit(f"source_archive.py: {source['git']} did not send the commit {source['commit']}")
    if paths:
        git(repository, "checkout", "-q", "--detach", source["commit"])
    archive(repository, source["commit"], source["name"], output, paths)


def fetch(source, cache):
    output = os.path.join(cache, file_name(source))
    if os.path.exists(output) and ("url" not in source or digest(output) == source["sha256"]):
        return output
    print(f"fetching {source['name']}", flush=True)
    if "url" in source:
        download(source, output)
    else:
        clone(source, cache, output)
    return output


def feeds(root, parts):
    names = set()
    for part in parts:
        if part["source"] in ("feed", "image"):
            names |= {path for path in part["paths"] if re.fullmatch(r"submodules/[^/]+", path)}
    return sorted(name for name in names if not name.endswith(".cmake"))


def clean_commit(folder, name):
    if not os.path.exists(os.path.join(folder, ".git")):
        sys.exit(f"source_archive.py: {name} is not checked out")
    if git(folder, "status", "--porcelain"):
        sys.exit(f"source_archive.py: {name} has local changes; the archive would not match a commit")
    return git(folder, "rev-parse", "HEAD")


def describe(parts, sources, commit, feed_commits):
    lines = ["Source of LiberNT and of the parts whose licence asks for it", "",
             f"libernt-{commit[:12]}.tar.gz", f"  LiberNT, commit {commit}. Most parts are in it; docs/third-party.md lists them.", ""]
    for name, feed_commit in feed_commits.items():
        lines += [f"{os.path.basename(name)}-{feed_commit[:12]}.tar.gz", f"  The feed {name}, commit {feed_commit}.", ""]
    for source in sources:
        users = ", ".join(part["name"] for part in parts if source["name"] in part.get("archive", []))
        origin = source.get("url") or f"{source['git']}, commit {source['commit']}"
        lines += [file_name(source), f"  For:      {users}", f"  Origin:   {origin}"]
        if source.get("paths"):
            lines.append(f"  Holds:    {', '.join(source['paths'])}")
        if source.get("with"):
            lines.append(f"  With:     {', '.join(source['with'])} of LiberNT")
        lines += [f"  Rebuild:  {source['rebuild']}", f"  Compared: {source['compared']}", ""]
    return "\n".join(lines)


def pack(root, parts, sources, cache, output):
    commit = clean_commit(root, "LiberNT")
    feed_commits = {name: clean_commit(os.path.join(root, name), name) for name in feeds(root, parts)}
    top = f"libernt-{commit[:12]}-source"
    files = [fetch(source, cache) for source in sources]
    for folder, name, revision in [(root, "libernt", commit)] + [
            (os.path.join(root, name), os.path.basename(name), revision) for name, revision in feed_commits.items()]:
        path = os.path.join(cache, f"{name}-{revision[:12]}.tar.gz")
        if not os.path.exists(path):
            print(f"packing {name}", flush=True)
            archive(folder, revision, f"{name}-{revision[:12]}", path)
        files.append(path)
    texts = {"SOURCES.txt": describe(parts, sources, commit, feed_commits),
             "SHA256SUMS": "".join(f"{digest(path)}  {os.path.basename(path)}\n" for path in sorted(files))}
    for name, text in texts.items():
        files.append(os.path.join(cache, name))
        with open(files[-1], "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
    part = output + ".part"
    with tarfile.open(part, "w") as tar:
        for path in sorted(files, key=os.path.basename):
            tar.add(path, f"{top}/{os.path.basename(path)}", filter=plain)
    os.replace(part, output)
    print(f"{output}: {len(files)} files, {os.path.getsize(output) >> 20} MB")


def plain(info):
    info.uid = info.gid = 0
    info.uname = info.gname = ""
    info.mode = 0o644
    return info


def main():
    parser = argparse.ArgumentParser(description="Source archive of a LiberNT release")
    parser.add_argument("--root", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("list", help="print the pinned sources and how to rebuild from them")
    get = commands.add_parser("fetch", help="download and check the pinned sources")
    get.add_argument("names", nargs="*", help="only these sources")
    make = commands.add_parser("pack", help="write the source archive of the checked-out commit")
    make.add_argument("--output", required=True)
    for command in (get, make):
        command.add_argument("--cache", required=True, help="folder that keeps the downloads, outside the source tree")
    args = parser.parse_args()
    root = os.path.abspath(args.root)
    parts, sources = load(root, INVENTORY)["parts"], load(root, SOURCES)["sources"]

    if args.command == "list":
        for source in sources:
            print(f"{source['name']}\n  {source.get('url') or source['git'] + ' ' + source['commit']}\n  {source['rebuild']}")
        return
    cache = os.path.abspath(args.cache)
    os.makedirs(cache, exist_ok=True)
    if args.command == "pack":
        pack(root, parts, sources, cache, os.path.abspath(args.output))
        return
    unknown = set(args.names) - {source["name"] for source in sources}
    if unknown:
        sys.exit(f"source_archive.py: unknown source {', '.join(sorted(unknown))}")
    for source in sources:
        if not args.names or source["name"] in args.names:
            print(fetch(source, cache))


if __name__ == "__main__":
    main()
