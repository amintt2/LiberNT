/*
 * PROJECT:     LiberNT search library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Keeps the names of a volume up to date from its change journal
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <libernt/search.h>

#define RECORD_FIXED_SIZE 60
#define FIRST_USER_RECORD 16
#define EXTEND_RECORD 11
#define ATTRIBUTE_HIDDEN 0x02
#define ATTRIBUTE_SYSTEM 0x04
#define ATTRIBUTE_FOLDER 0x10
#define REASON_DELETE 0x00000200
#define REASON_OLD_NAME 0x00001000
#define REASON_NEW_NAME 0x00002000
#define REASON_LINK 0x00010000

/* USN_RECORD_V2 */
typedef struct _CHANGE_RECORD
{
    uint32_t Length;
    uint16_t MajorVersion;
    uint16_t MinorVersion;
    uint64_t Reference;
    uint64_t Parent;
    uint64_t Usn;
    uint64_t Time;
    uint32_t Reason;
    uint32_t Source;
    uint32_t SecurityId;
    uint32_t Attributes;
    uint16_t NameLength;
    uint16_t NameOffset;
} CHANGE_RECORD;

int
SearchNamesApply(SEARCH_NAMES *Names, const void *Records, size_t Size, SEARCH_LINKS_CHANGED *LinksChanged, void *Context)
{
    const char *Next = Records;

    while (Size >= RECORD_FIXED_SIZE)
    {
        const CHANGE_RECORD *Record = (const CHANGE_RECORD *)Next;
        uint64_t Number = Record->Reference & 0xFFFFFFFFFFFFULL;
        unsigned Flags;

        if (Record->Length < RECORD_FIXED_SIZE || Record->Length > Size || Record->MajorVersion != 2 || (Record->Length & 7) ||
            (Record->NameOffset & 1) ||
            (size_t)Record->NameOffset + Record->NameLength > Record->Length)
        {
            return 0;
        }
        Next += Record->Length;
        Size -= Record->Length;
        if (Number < FIRST_USER_RECORD || (Record->Parent & 0xFFFFFFFFFFFFULL) == EXTEND_RECORD)
            continue;
        Flags = (Record->Attributes & ATTRIBUTE_FOLDER ? SEARCH_NAME_FOLDER : 0) |
                (Record->Attributes & (ATTRIBUTE_HIDDEN | ATTRIBUTE_SYSTEM) ? SEARCH_NAME_HIDDEN : 0);
        if (Record->Reason & REASON_DELETE)
        {
            SearchNamesRemove(Names, Record->Reference);
        }
        else if (Record->Reason & REASON_LINK)
        {
            /* The record names the link that came or went, which need not be the one that is kept */
            LinksChanged(Context, Names, Record->Reference);
        }
        else if (!(Record->Reason & REASON_OLD_NAME) || (Record->Reason & REASON_NEW_NAME))
        {
            SearchNamesSet(Names, Record->Reference, Record->Parent, Flags,
                           (const wchar_t *)((const char *)Record + Record->NameOffset), Record->NameLength / sizeof(wchar_t));
        }
    }
    return 1;
}
