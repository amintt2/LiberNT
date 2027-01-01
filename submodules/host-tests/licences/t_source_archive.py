#!/usr/bin/env python3
# PROJECT:     LiberNT host-native tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Test that the source archive holds the pinned sources and refuses anything else
# COPYRIGHT:   Copyright 2026 LiberNT

import hashlib
import json
import os
import pathlib
import subprocess
import sys
import tarfile
import tempfile
import unittest

SCRIPT = os.path.abspath(sys.argv.pop(1))


class SourceArchive(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = folder.name
        self.root = os.path.join(folder.name, "tree")
        self.cache = os.path.join(folder.name, "cache")
        self.output = os.path.join(folder.name, "source.tar")
        feed = self.repository("tree/submodules/tool", {"tool.c": "tool"})
        upstream = self.repository("upstream", {"fonts/font.sfd": "font", "other/big.c": "other"})
        self.write("font.tar.gz", "the release")
        self.sources = [
            {"name": "font-1", "url": self.url("font.tar.gz"), "sha256": hashlib.sha256(b"the release").hexdigest(),
             "rebuild": "make ttf", "compared": "The same bytes."},
            {"name": "font-git", "git": self.url("upstream"), "commit": upstream, "paths": ["fonts"], "rebuild": "make fonts",
             "compared": "Not built again."}]
        self.parts = [
            {"name": "Font", "paths": ["media/font.ttf"], "source": "archive", "archive": ["font-1", "font-git"]},
            {"name": "Tool", "paths": ["submodules/tool", "submodules/tool.cmake"], "source": "feed"}]
        self.feed = feed
        self.write("tree/.gitignore", "submodules/\n")
        self.save()

    def url(self, name):
        return pathlib.Path(self.folder, name).as_uri()

    def write(self, name, text):
        path = os.path.join(self.folder, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)

    def commit(self, name):
        folder = os.path.join(self.folder, name)
        git = ["git", "-C", folder, "-c", "user.name=Test", "-c", "user.email=test@example.org", "-c", "commit.gpgsign=false"]
        subprocess.run(["git", "init", "-q", folder], check=True)
        subprocess.run([*git, "config", "uploadpack.allowAnySHA1InWant", "true"], check=True)
        subprocess.run([*git, "config", "uploadpack.allowFilter", "true"], check=True)
        subprocess.run([*git, "add", "-A"], check=True)
        subprocess.run([*git, "commit", "-q", "--allow-empty", "-m", "test"], check=True)
        return subprocess.run([*git, "rev-parse", "HEAD"], check=True, capture_output=True, text=True).stdout.strip()

    def repository(self, name, files):
        for path, text in files.items():
            self.write(f"{name}/{path}", text)
        return self.commit(name)

    def save(self):
        self.write("tree/media/doc/third-party.json", json.dumps({"own": [], "parts": self.parts}))
        self.write("tree/media/doc/third-party-sources.json", json.dumps({"sources": self.sources}))
        self.head = self.commit("tree")

    def run_script(self, command="pack", *args):
        args = args or ("--output", self.output)
        return subprocess.run([sys.executable, "-B", SCRIPT, "--root", self.root, command, "--cache", self.cache, *args],
                              capture_output=True, text=True, encoding="utf-8")

    def assert_refused(self, text):
        result = self.run_script()
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn(text, result.stderr)
        self.assertFalse(os.path.exists(self.output))

    def test_pack(self):
        result = self.run_script()
        self.assertEqual(result.returncode, 0, result.stderr)
        top = f"libernt-{self.head[:12]}-source/"
        upstream = f"font-git-{self.sources[1]['commit'][:12]}.tar.gz"
        with tarfile.open(self.output) as tar:
            self.assertEqual(sorted(tar.getnames()), sorted(top + name for name in (
                "SHA256SUMS", "SOURCES.txt", "font.tar.gz", upstream, f"libernt-{self.head[:12]}.tar.gz",
                f"tool-{self.feed[:12]}.tar.gz")))
            text = tar.extractfile(top + "SOURCES.txt").read().decode()
            sums = tar.extractfile(top + "SHA256SUMS").read().decode()
            with tarfile.open(fileobj=tar.extractfile(top + upstream)) as inner:
                self.assertEqual([member.name for member in inner if member.isfile()], ["font-git/fonts/font.sfd"])
        for wanted in (self.head, self.feed, self.sources[1]["commit"], "For:      Font", "Rebuild:  make ttf"):
            self.assertIn(wanted, text)
        self.assertIn(f"{self.sources[0]['sha256']}  font.tar.gz", sums)

    def test_changed_download(self):
        self.write("font.tar.gz", "another release")
        self.assert_refused("has the SHA-256")
        self.assertFalse(os.path.exists(os.path.join(self.cache, "font.tar.gz")))

    def test_damaged_cache(self):
        self.write("cache/font.tar.gz", "half a rel")
        result = self.run_script()
        self.assertEqual(result.returncode, 0, result.stderr)
        with open(os.path.join(self.cache, "font.tar.gz"), encoding="utf-8") as f:
            self.assertEqual(f.read(), "the release")

    def test_unknown_commit(self):
        self.sources[1]["commit"] = "0" * 39 + "1"
        self.save()
        self.assert_refused("git fetch failed")

    def test_local_changes(self):
        self.write("tree/new.c", "")
        self.assert_refused("LiberNT has local changes")

    def test_feed_is_missing(self):
        self.parts[1]["paths"] = ["submodules/gone"]
        self.save()
        self.assert_refused("submodules/gone is not checked out")

    def test_fetch_by_name(self):
        self.assertEqual(self.run_script("fetch", "font-1").returncode, 0)
        self.assertEqual(os.listdir(self.cache), ["font.tar.gz"])
        self.assertIn("unknown source font-2", self.run_script("fetch", "font-2").stderr)


if __name__ == "__main__":
    unittest.main()
