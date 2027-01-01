# Release checklist

What must be true before an image is given to anyone outside the project. A build for a test on your own machine needs none of it.

## Source

- [ ] The commit the image was built from is public, in a repository that everyone who gets the image can reach. The GPL asks for the source that matches the program, so a later or an earlier commit is not enough.
- [ ] The work tree had no local changes: `git status --short` is empty.
- [ ] The feeds had no local changes, and their commits are written down with the release: `scripts/feeds status`. Some feeds follow a tag or a branch, which can move, so the name alone does not identify the source.
- [ ] The source archive is offered at the same place as the image, for as long as the image is. `python3 sdk/tools/source_archive.py pack --cache FOLDER --output libernt-source.tar` writes it from the checked-out commit. It holds LiberNT, the feeds whose licence asks for the source, and the pinned sources of `media/doc/third-party-sources.json`, and it refuses local changes and downloads with another hash.
- [ ] `%SystemRoot%\UnixTools\busybox-w32-source.tar.xz` is in the image, and `SOURCE.txt` in it names the public commit of LiberNT and the commit of the busybox-w32 feed. The value `unknown` is an error.

## Build

- [ ] The image was built in a new, empty build folder. The busybox source archive takes the name of the LiberNT commit when it is packed, and an old build folder can keep an old name.
- [ ] CMake printed no warning about a feed that is not checked out. Such a program is left out of the image without an error.

## Licences

- [ ] `python3 sdk/tools/third_party.py check` finds no problem. [Third-party parts of the image](third-party.md) is then complete.
- [ ] `python3 sdk/tools/third_party.py image LIST` finds no problem. `LIST` is the file list of the image, for example `boot/preinstall.Debug.lst` in the build folder.
- [ ] `%SystemRoot%\System32\licenses` holds `third-party.txt`, `curl.txt` and `tar.txt`, and `%SystemRoot%\UnixTools` holds `busybox-LICENSE.txt`.
- [ ] The build printed no "its notice is left out" for a part that is in the image. The notice of a feed can only be gathered when the feed is checked out.
- [ ] The tables "May not be redistributed", "Rights unclear" and "Source still missing" of that page name nothing that is in the image.
- [ ] The versions of the parts that follow a branch (Mesa, FEX) are written down with the release.

Known gap: the three tables are not empty yet, so an image must not be given to others until each entry is replaced, removed or cleared.
