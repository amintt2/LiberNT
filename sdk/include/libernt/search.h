/*
 * PROJECT:     LiberNT search library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Matching, ranking, sums and the index of file names behind the search bar
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SEARCH_QUERY_CHARS 128
#define SEARCH_QUERY_BYTES (SEARCH_QUERY_CHARS * 3 + 1)
#define SEARCH_QUERY_WORDS 8

/* What a match is worth, before use and kind are added */
#define SEARCH_EXACT 130
#define SEARCH_START 100
#define SEARCH_WORD 82
#define SEARCH_INITIALS 74
#define SEARCH_INSIDE 46
#define SEARCH_KEYWORD 44
#define SEARCH_TYPO 26

typedef struct _SEARCH_QUERY
{
    size_t Length;
    size_t Count;
    struct
    {
        const char *Text;
        size_t Length;
    } Words[SEARCH_QUERY_WORDS];
    char Text[SEARCH_QUERY_BYTES];
} SEARCH_QUERY;

/* Folded text is UTF-8 without case and accents. The result is cut at a whole character and ends with a zero */
size_t SearchFold(const wchar_t *Text, size_t Length, char *Folded, size_t Size);
size_t SearchParse(const wchar_t *Text, SEARCH_QUERY *Query);
int SearchScoreFolded(const SEARCH_QUERY *Query, const char *Name, size_t Length);
int SearchScore(const SEARCH_QUERY *Query, const wchar_t *Name, const wchar_t *Keywords);

/* How much something is used: every opening counts, and all of it is halved every 14 days */
#define SEARCH_USE_MAX 100

typedef struct _SEARCH_USE
{
    uint64_t Time;
    uint32_t Weight;
    uint32_t Reserved;
} SEARCH_USE;

void SearchAddUse(SEARCH_USE *Use, uint64_t FileTime);
int SearchUseBonus(const SEARCH_USE *Use, uint64_t FileTime);

/* A sum or a conversion of units. Returns 0 for everything else, a plain number included */
int SearchEvaluate(const wchar_t *Text, wchar_t Decimal, wchar_t *Result, size_t Count);

/* The names of one volume by file record. The caller serializes the calls */
#define SEARCH_NAME_FOLDER 0x01
#define SEARCH_NAME_HIDDEN 0x02
#define SEARCH_REFERENCE(Record, Sequence) (((uint64_t)(Sequence) << 48) | (Record))

typedef struct _SEARCH_NAMES SEARCH_NAMES;

typedef struct _SEARCH_HIT
{
    uint32_t Record;
    int16_t Score;
    uint16_t Length;
} SEARCH_HIT;

SEARCH_NAMES *SearchNamesCreate(uint64_t RootReference);
void SearchNamesDelete(SEARCH_NAMES *Names);
int SearchNamesSet(SEARCH_NAMES *Names, uint64_t Reference, uint64_t ParentReference, unsigned Flags,
                   const wchar_t *Name, size_t Length);
void SearchNamesRemove(SEARCH_NAMES *Names, uint64_t Reference);
size_t SearchNamesCount(const SEARCH_NAMES *Names);

/* The best names first. After continues behind the last hit of an earlier call */
size_t SearchNamesFind(SEARCH_NAMES *Names, const SEARCH_QUERY *Query, const SEARCH_HIT *After, SEARCH_HIT *Hits, size_t Count);

/* The path below the root, and the references of the folders on it from the root down. Returns the number of folders,
   or 0 if a folder on the path is unknown or was replaced */
size_t SearchNamesPath(const SEARCH_NAMES *Names, uint32_t Record, wchar_t *Path, size_t PathCount,
                       uint64_t *Folders, size_t FolderCount, unsigned *Flags);

/* What one search on one volume found out. It never outlives the search, so that a right that is taken away counts at once */
typedef struct _SEARCH_SEEN
{
    size_t Count;
    size_t Next;
    struct
    {
        uint64_t Parent;
        uint64_t Folder;
        int Listed;
    } Folders[256];
} SEARCH_SEEN;

/* Whether the name can be seen in the folder. Every failure is a no */
typedef int SEARCH_IS_LISTED(void *Context, uint64_t Folder, const wchar_t *Name, size_t Length);

/* Path and Folders are those of SearchNamesPath. Every name is asked for in its folder, from the root down */
int SearchMaySee(const wchar_t *Path, const uint64_t *Folders, size_t Count, SEARCH_SEEN *Seen, SEARCH_IS_LISTED *IsListed, void *Context);

/* Takes over what USN_RECORD_V2 records say about names. The caller looks up the name of a file whose links changed.
   Returns 0 if the records are damaged */
typedef void SEARCH_LINKS_CHANGED(void *Context, SEARCH_NAMES *Names, uint64_t Reference);

int SearchNamesApply(SEARCH_NAMES *Names, const void *Records, size_t Size, SEARCH_LINKS_CHANGED *LinksChanged, void *Context);

#ifdef __cplusplus
}
#endif
