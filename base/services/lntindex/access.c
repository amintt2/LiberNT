/*
 * PROJECT:     LiberNT File Name Index Service
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Lets a path out only if the user can see every name on it and read what it names now
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <ntstatus.h>
#define WIN32_NO_STATUS
#include <windows.h>
#include <winternl.h>
#include <wchar.h>
#include "lntindex.h"

#define SHARE_ALL (FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE)

static NTSTATUS
OpenAsUser(HANDLE *Handle, HANDLE Parent, PVOID Name, SIZE_T Size, ACCESS_MASK Access, ULONG Options)
{
    UNICODE_STRING String = { (USHORT)Size, (USHORT)Size, Name };
    OBJECT_ATTRIBUTES Attributes;
    IO_STATUS_BLOCK Status;

    InitializeObjectAttributes(&Attributes, &String, OBJ_CASE_INSENSITIVE, Parent, NULL);
    return NtOpenFile(Handle, Access | SYNCHRONIZE, &Attributes, &Status, SHARE_ALL,
                      Options | FILE_OPEN_REPARSE_POINT | FILE_SYNCHRONOUS_IO_NONALERT);
}

/* The file system decides about both, with the token of the user. The names of the index can be older than the folder, so the
   name must still be there. Listing the folder gives the attributes of a file, so only opening it for reading tells whether the
   user may read it. Every failure is a refusal */
static int
IsListed(void *Context, uint64_t Folder, const wchar_t *Name, size_t Length)
{
    VOLUME_ACCESS *Access = Context;
    HANDLE Parent, Child;
    NTSTATUS Status;
    ULONG i;

    if (Length > UNICODE_STRING_MAX_CHARS || wmemchr(Name, L':', Length))
        return FALSE;
    for (i = 0; i < Access->ClosedCount; i++)
    {
        if (Access->Closed[i] == Folder)
            return FALSE;
    }
    if (!NT_SUCCESS(OpenAsUser(&Parent, Access->Volume, &Folder, sizeof(Folder), FILE_LIST_DIRECTORY,
                               FILE_DIRECTORY_FILE | FILE_OPEN_BY_FILE_ID)))
    {
        Access->Closed[Access->ClosedNext] = Folder;
        Access->ClosedNext = (Access->ClosedNext + 1) % ARRAYSIZE(Access->Closed);
        Access->ClosedCount = min(Access->ClosedCount + 1, (ULONG)ARRAYSIZE(Access->Closed));
        return FALSE;
    }
    Status = OpenAsUser(&Child, Parent, (PVOID)Name, Length * sizeof(WCHAR), FILE_READ_DATA | FILE_READ_ATTRIBUTES, FILE_COMPLETE_IF_OPLOCKED);
    NtClose(Parent);
    if (NT_SUCCESS(Status))
        NtClose(Child);
    /* The rights are checked first, so a file that another program keeps for itself is readable */
    return NT_SUCCESS(Status) || Status == STATUS_SHARING_VIOLATION;
}

BOOL
AccessMaySee(VOLUME_ACCESS *Access, PCWSTR Path, const uint64_t *Folders, SIZE_T Count)
{
    return SearchMaySee(Path, Folders, Count, &Access->Seen, IsListed, Access);
}
