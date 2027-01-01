# File name index

How the search bar finds files by name, and why it never shows a file that the user could not see and read.

## Who may see a name

The service `LntIndex` knows the names of all files, those of other users too. A name leaves the service only if, at the time of the search and with the rights of the user who asks,

1. every folder on its path, from the root of the volume to the folder of the file, can be opened for listing,
2. the next name of the path is still in that folder, and
3. what it names, a file or a folder, can be opened for reading. A file that another program keeps for itself counts as readable, because the file system checks the rights first.

Any failure is a refusal, whatever the reason. The answer does not say that names were left out.

This is stricter than the file system, where a user can open a file by its full path without a right to the folders above it. Someone who can list a folder only through a path they already know does not find its files. The reason is that the path itself tells the names of the folders above.

The third rule is stricter than a folder window, which shows the names of files that the user cannot open. A file keeps its own rights when it is moved, and all hard links of a file share them, so such a file can stay hidden in an open folder.

The file system makes the decision, not the service: `IsListed` opens the folders and the file while the thread impersonates the client of the pipe. The rights are not stored in the index, and what one search found out is not used for the next one. So a right that is taken away counts at once.

## How the names stay current

The service reads all names of a fixed NTFS volume once, and then only the change journal. It does so when somebody searches, not all the time. If the journal has lost changes, the names are read again in the background and the answers carry `SEARCH_FILES_INCOMPLETE` until then.

## When an answer ends

Refused names do not count. The service goes on to the next names until it has as many as the client asked for, no names are left, 1.5 seconds have passed or the client has gone.

`SEARCH_FILES_MORE` says that more results may exist. It is set when the answer is full or the time is over. A full answer always carries it, whether the names after it are allowed, refused or missing, so it does not tell which. The search bar shows it as a line of text.

## Volumes stay free

It keeps no volume open between two searches, so a volume can be locked or ejected.

## Who may ask

Only users who are logged on at this computer, through the pipe `\\.\pipe\LiberNT.Search`. Connections from the network are refused. A user has two of the eight connections at most (`USER_LIMIT`), counted before the first request, and a connection that asks nothing for 10 seconds ends. A client checks that the pipe belongs to the system before it sends what was typed.

## Known gaps

- The service is disabled (`Start` is 4) until `lntindex_apitest` has passed on a running system and the next gap is closed. Without it the search bar finds recent files only.
- The time of an answer grows with the number of refused names, and an empty answer can end because of the time. The user chooses the text, so both let them guess a hidden name piece by piece. To close this, the names must be limited to folders that the user can open before they are compared.
- While a result is checked, its file is open for reading for a moment. A program that opens the same file without sharing it can fail in that moment.
- Four users at once can take all connections. Others then find recent files only until one of them ends.
- Volumes with another file system are not searched.

## Source

`base/services/lntindex`, `sdk/lib/lntsearch` and `sdk/include/libernt/searchfiles.h`. The test is `modules/rostests/apitests/lntindex/Rights.c`.
