# File name index

How the search bar finds files by name, and why it never shows a name that the user could not see.

## Who may see a name

The service `LntIndex` knows the names of all files, those of other users too. A name leaves the service only if, at the time of the search and with the rights of the user who asks,

1. every folder on its path, from the root of the volume to the folder of the file, can be opened for listing, and
2. the next name of the path is still in that folder.

Any failure is a refusal, whatever the reason. The answer does not say that names were left out.

This is stricter than the file system, where a user can open a file by its full path without a right to the folders above it. Someone who can list a folder only through a path they already know does not find its files. The reason is that the path itself tells the names of the folders above.

The file system makes the decision, not the service: `IsListed` opens the folders while the thread impersonates the client of the pipe. The rights are not stored in the index, and what one search found out is not used for the next one. So a right that is taken away counts at once.

## How the names stay current

The service reads all names of a fixed NTFS volume once, and then only the change journal. It does so when somebody searches, not all the time. If the journal has lost changes, the names are read again in the background and the answers carry `SEARCH_FILES_INCOMPLETE` until then.

It keeps no volume open between two searches, so a volume can be locked or ejected.

## Who may ask

Only users who are logged on at this computer, through the pipe `\\.\pipe\LiberNT.Search`. Connections from the network are refused. A client checks that the pipe belongs to the system before it sends what was typed.

## Known gaps

- The service is disabled (`Start` is 4) until `lntindex_apitest` has passed on a running system. Without it the search bar finds recent files only.
- A search looks at the 512 best names of a volume. If all of them are refused, allowed names after them are not found.
- The time of an answer grows with the number of refused names. It can hint that such names exist, but not what they are.
- Volumes with another file system are not searched.

## Source

`base/services/lntindex`, `sdk/lib/lntsearch` and `sdk/include/libernt/searchfiles.h`. The test is `modules/rostests/apitests/lntindex/Rights.c`.
