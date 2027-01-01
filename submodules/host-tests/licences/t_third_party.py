#!/usr/bin/env python3
# PROJECT:     LiberNT host-native tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Test that the inventory of third-party parts notices what is missing from it
# COPYRIGHT:   Copyright 2026 LiberNT

import json
import os
import subprocess
import sys
import tempfile
import unittest

SCRIPT = os.path.abspath(sys.argv.pop(1))
LIB = "sdk/lib/3rdparty/good"


class ThirdParty(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = folder.name
        self.part = {
            "name": "Good", "paths": [LIB, "submodules/good"], "origin": "https://example.org/", "version": "1", "license": "MIT",
            "image": "yes", "texts": [LIB + "/LICENSE"], "source": "no", "status": "ok"}
        self.parts = [self.part]
        self.write("feeds.conf.default", "src-git good https://example.org/good.git;v1\n")
        self.write("media/doc/3rd Party Files.txt", f"Title: Good\nPath: submodules/good (feed)\nPath: {LIB}\n")
        self.write(LIB + "/LICENSE", "Copyright Good\n")
        self.write(LIB + "/good.c", "/* Copyright Good Source */\n#include <good.h>\n/* Another comment */\n")
        self.write("docs/index.md", "")
        self.save()

    def write(self, name, text, mode="w"):
        path = os.path.join(self.root, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, mode, encoding="utf-8", newline="\n") as f:
            f.write(text)

    def save(self):
        self.write("media/doc/third-party.json", json.dumps({"own": [], "parts": self.parts}))
        self.assertEqual(self.run_script("page").returncode, 0)

    def run_script(self, *args):
        return subprocess.run([sys.executable, "-B", SCRIPT, "--root", self.root, *args], capture_output=True, text=True,
                              encoding="utf-8")

    def assert_problem(self, text):
        result = self.run_script("check")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn(text, result.stdout)
        self.assertIn("\n1 problems", result.stdout)

    def notices(self, arch="amd64"):
        output = os.path.join(self.root, "notices.txt")
        result = self.run_script("notices", "--arch", arch, "--output", output, "--depfile", output + ".d")
        self.assertEqual(result.returncode, 0, result.stderr)
        with open(output, encoding="utf-8") as f:
            return f.read()

    def test_complete(self):
        result = self.run_script("check")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_new_feed(self):
        self.write("feeds.conf.default", "src-git-explicit new https://example.org/new.git;v1\n", "a")
        self.assert_problem("submodules/new: feed without an entry in media/doc/third-party.json")

    def test_new_folder(self):
        self.write("dll/3rdparty/new/new.c", "")
        self.assert_problem("dll/3rdparty/new: 3rdparty folder without an entry in media/doc/third-party.json")

    def test_folder_missing_in_record(self):
        self.write("dll/3rdparty/new/new.c", "")
        self.part["paths"].append("dll/3rdparty/new")
        self.save()
        self.assert_problem("dll/3rdparty/new: 3rdparty folder without an entry in media/doc/3rd Party Files.txt")

    def test_new_files(self):
        for name, kind in (("media/fonts/new.ttf", "font, picture, film or sound"), ("drivers/new/new.fw", "binary file"),
                           ("modules/wallpapers/New.png", "wallpaper"), ("dll/win32/new/COPYING", "licence or origin file")):
            with self.subTest(name):
                self.write(name, "")
                self.assert_problem(f"{name}: {kind} without an entry")
                os.remove(os.path.join(self.root, name))

    def test_no_notice(self):
        del self.part["texts"]
        self.save()
        self.assert_problem("Good: goes into the image without a notice")

    def test_notice_file_is_gone(self):
        os.remove(os.path.join(self.root, LIB, "LICENSE"))
        self.assert_problem(f"Good: the notice {LIB}/LICENSE does not exist")

    def test_notice_is_not_installed(self):
        del self.part["texts"]
        self.part["installed"] = {"libernt/system32/licenses/good.txt": LIB + "/CMakeLists.txt"}
        self.write(LIB + "/CMakeLists.txt", "add_cd_file(FILE good.txt DESTINATION libernt/system32/licenses FOR all)\n")
        self.save()
        self.assertEqual(self.run_script("check").returncode, 0)
        self.write(LIB + "/CMakeLists.txt", "add_cd_file(FILE good.txt DESTINATION libernt/help FOR all)\n")
        self.assert_problem("does not install libernt/system32/licenses/good.txt")

    def test_source_offer(self):
        self.part["license"] = "GPL-2.0-only"
        self.save()
        self.assert_problem("GPL-2.0-only asks for the source")

    def test_source_archive(self):
        pinned = "media/doc/third-party-sources.json"
        source = {"name": "good-1", "url": "https://example.org/good-1.tar.gz", "sha256": "0" * 64, "rebuild": "make",
                  "compared": "The same bytes.", "with": [LIB]}
        self.part.update({"license": "GPL-2.0-only", "source": "archive", "archive": ["good-1"]})
        self.write(pinned, json.dumps({"sources": [source]}))
        self.save()
        self.assertEqual(self.run_script("check").returncode, 0)
        self.assertIn("Source:  the source archive of the release: good-1", self.notices())
        os.remove(os.path.join(self.root, "notices.txt"))
        os.remove(os.path.join(self.root, "notices.txt.d"))
        for change, problem in (({"sha256": "0" * 40}, "source good-1: give the full SHA-256"),
                                ({"commit": "0" * 40}, "source good-1: missing or unknown fields: commit"),
                                ({"with": ["patches/gone"]}, "source good-1: patches/gone does not exist")):
            with self.subTest(problem):
                self.write(pinned, json.dumps({"sources": [dict(source, **change)]}))
                self.save()
                self.assert_problem(problem)
        self.write(pinned, json.dumps({"sources": [source, dict(source, name="good-2")]}))
        self.save()
        self.assert_problem("source good-2: no part uses it")
        self.write(pinned, json.dumps({"sources": [source]}))
        self.part["archive"] = ["good-1", "gone-1"]
        self.save()
        self.assert_problem("Good: the source gone-1 is not in media/doc/third-party-sources.json")
        del self.part["archive"]
        self.write(pinned, json.dumps({"sources": []}))
        self.save()
        self.assert_problem("Good: the source value archive and the list of sources in archive go together")

    def test_unclear_needs_a_note(self):
        self.part["status"] = "unclear"
        self.part["note"] = ""
        self.save()
        self.assert_problem("Good: say in the note")

    def test_old_page(self):
        self.write("docs/third-party.md", "old\n", "a")
        self.assert_problem("docs/third-party.md is out of date")

    def test_notices(self):
        self.part["comments"] = [LIB + "/good.c"]
        self.parts.append(dict(self.part, name="Arm part", image=["arm64"], paths=[LIB]))
        self.save()
        text = self.notices()
        self.assertEqual(text.count("Copyright Good\n"), 1)
        self.assertIn("/* Copyright Good Source */", text)
        self.assertNotIn("Another comment", text)
        self.assertNotIn("#include", text)
        self.assertNotIn("Arm part", text)
        text = self.notices("arm64")
        self.assertIn("Arm part", text)
        self.assertEqual(text.count("Copyright Good\n"), 1)

    def test_image_list(self):
        listing = os.path.join(self.root, "image.lst")
        self.write("image.lst", '"libernt/system32/ntdll.dll"="ntdll.dll"\n')
        self.assertEqual(self.run_script("image", listing).returncode, 1)
        self.write("image.lst", '"libernt/system32/licenses/third-party.txt"="third-party.txt"\n')
        self.assertEqual(self.run_script("image", listing).returncode, 0)


if __name__ == "__main__":
    unittest.main()
