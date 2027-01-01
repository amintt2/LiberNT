# Unix shell and tools

LiberNT has a Unix shell and the usual Unix tools next to the Windows commands. This page says where they are, who sees them, and what the shell is not.

## Two sets of commands

| Command | Program | Found by |
|---|---|---|
| `tar`, `curl` | `System32\tar.exe` (bsdtar), `System32\curl.exe`, as on Windows 11 | every program |
| `ls`, `grep`, `sed`, `awk`, `find`, `sh`, ... | `%SystemRoot%\UnixTools` | the Unix shell and what it starts |

The Unix folder is not in the `PATH` of the system. `find`, `sort`, `timeout` and `whoami` exist on both sides with different options, and batch files rely on the Windows ones. `ComSpec`, `cmd.exe` and `system()` do not change.

The folder is not under `System32`, because a 32-bit program would look for it in `SysWOW64`, and its name has no space, because shell scripts often forget the quotes.

## How the tools start

`busybox.exe` holds all tools. Each Unix name is a copy of one small launcher, `unixtool.exe`, which runs `busybox.exe` with its own name and the rest of the command line unchanged, waits, and returns the exit code. Started as `sh`, `ash` or `bash`, it first puts the folder at the front of `PATH`. Inside the shell a tool name runs the built-in tool, without a launcher.

Only the shell expands `*` and `?`. A tool started from `cmd` or by a program gets its arguments as they are, so `find . -name "*.txt"` is safe there, and `ls *.txt` looks for a file of that name.

A new user's Terminal opens the profile "Unix Shell" and lists Command Prompt and PowerShell beside it. A settings file that exists keeps its default profile and gets "Unix Shell" as one more choice. Without the shell in the image, Command Prompt stays the default.

## The shell is not bash

The shell is ash from busybox-w32. The name `bash` starts the same shell, so that simple scripts run. It differs from bash in these points:

| bash | here |
|---|---|
| arrays, `declare -A`, `mapfile` | not supported |
| process substitution, `<(...)` and `>(...)` | not supported |
| `[[ ... ]]` | `&&`, `\|\|`, `=` with a pattern and `=~` work; an unquoted variable is still split into words, and `<`, `>`, `(` need quotes |
| `;` and `:` | `PATH` is separated by `;` and paths look like `C:/Users` |
| paths over 260 characters | not supported |

## Text

busybox and tar have a manifest that sets their code page to UTF-8, so a file name in any script survives. ntdll applies that setting when the process starts.

## Licence and source

busybox is licensed under the GPL, version 2 only. Everyone who gets the program must be able to get its exact source, so the image carries both: `busybox-LICENSE.txt` and `busybox-w32-source.tar.xz` lie beside `busybox.exe`. The build packs the archive from the files it compiles: the feed at its pinned commit, the final configuration, the files of LiberNT that go into the program, and the build scripts. `SOURCE.txt` in the archive says how to build it. Do not ship `busybox.exe` without the archive.

The notices of `curl.exe` and `tar.exe` are in `System32\licenses`.
