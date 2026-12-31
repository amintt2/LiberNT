/*
 * PROJECT:     LiberNT File Name Index Service
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Lets a path out only if the user can see every name on it now, each in its own folder
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <ntstatus.h>
#define WIN32_NO_STATUS
#include <windows.h>
#include <winternl.h>
#include <wchar.h>
#include "lntindex.h"

#define SHARE_ALL (FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE)

static HANDLE
OpenAsUser(HANDLE Parent, PVOID Name, SIZE_T Size, ACCESS_MASK Access, ULONG Options)
{
    UNICODE_STRING String = { (USHORT)Size, (USHORT)Size, Name };
    OBJECT_ATTRIBUTES Attributes;
    IO_STATUS_BLOCK Status;
    HANDLE Handle;

    InitializeObjectAttributes(&Attributes, &String, OBJ_CASE_INSENSITIVE, Parent, NULL);
    if (NtOpenFile(&Handle, Access | SYNCHRONIZE, &Attributes, &Status, SHARE_ALL,
                   Options | FILE_OPEN_REPARSE_POINT | FILE_SYNCHRONOUS_IO_NONALERT) != STATUS_SUCCESS)
    {
        return NULL;
    }
    return Handle;
}

/* The file system decides about both, with the token of the user. The names of the index can be older than the folder, so the
   name must still be there. Every failure is a refusal */
static int
IsListed(void *Context, uint64_t Folder, const wchar_t *Name, size_t Length)
{
    VOLUME_ACCESS *Access = Context;
    HANDLE Parent, Child;
    ULONG i;

    if (Length > UNICODE_STRING_MAX_CHARS || wmemchr(Name, L':', Length))
        return FALSE;
    for (i = 0; i < Access->ClosedCount; i++)
    {
        if (Access->Closed[i] == Folder)
            return FALSE;
    }
    Parent = OpenAsUser(Access->Volume, &Folder, sizeof(Folder), FILE_LIST_DIRECTORY, FILE_DIRECTORY_FILE | FILE_OPEN_BY_FILE_ID);
    if (!Parent)
    {
        Access->Closed[Access->ClosedNext] = Folder;
        Access->ClosedNext = (Access->ClosedNext + 1) % ARRAYSIZE(Access->Closed);
        Access->ClosedCount = min(Access->ClosedCount + 1, (ULONG)ARRAYSIZE(Access->Closed));
        return FALSE;
    }
    Child = OpenAsUser(Parent, (PVOID)Name, Length * sizeof(WCHAR), FILE_READ_ATTRIBUTES, 0);
    NtClose(Parent);
    if (!Child)
        return FALSE;
    NtClose(Child);
    return TRUE;
}

BOOL
AccessMaySee(VOLUME_ACCESS *Access, PCWSTR Path, const uint64_t *Folders, SIZE_T Count)
{
    return SearchMaySee(Path, Folders, Count, &Access->Seen, IsListed, Access);
}
