# Release checklist

What must be true before an image is given to anyone outside the project. A build for a test on your own machine needs none of it.

## Source

- [ ] The commit the image was built from is public, in a repository that everyone who gets the image can reach. The GPL asks for the source that matches the program, so a later or an earlier commit is not enough.
- [ ] The work tree had no local changes: `git status --short` is empty.
- [ ] The feeds had no local changes, and their commits are written down with the release: `scripts/feeds status`. Some feeds follow a tag or a branch, which can move, so the name alone does not identify the source.
- [ ] `%SystemRoot%\UnixTools\busybox-w32-source.tar.xz` is in the image, and `SOURCE.txt` in it names the public commit of LiberNT and the commit of the busybox-w32 feed. The value `unknown` is an error.

## Build

- [ ] The image was built in a new, empty build folder. The busybox source archive takes the name of the LiberNT commit when it is packed, and an old build folder can keep an old name.
- [ ] CMake printed no warning about a feed that is not checked out. Such a program is left out of the image without an error.

## Licences

- [ ] `%SystemRoot%\System32\licenses` holds `curl.txt` and `tar.txt`, and `%SystemRoot%\UnixTools` holds `busybox-LICENSE.txt`.
- [ ] Every third-party program in the image is listed in `media/doc/3rd Party Files.txt` with the version that was built.
- [ ] The image carries the notices of every listed program whose licence asks for them, and the source or an offer for every program under the GPL or LGPL.

Known gap: the last point was checked for curl, tar and busybox only. The other third-party programs in the image still need that check before a release.
