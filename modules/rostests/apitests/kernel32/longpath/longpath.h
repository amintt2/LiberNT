/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Use paths of more than MAX_PATH characters without a prefix
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#pragma once

#define LONG_PATH_REFUSED 1
#define LONG_PATH_SETUP 2
#define LONG_PATH_ATTRIBUTES 4
#define LONG_PATH_FILE 8
#define LONG_PATH_FIND 0x10
#define LONG_PATH_CURRENT 0x20
#define LONG_PATH_RELATIVE 0x40
#define LONG_PATH_COPY 0x80
#define LONG_PATH_DELETE 0x100

#define LONG_PATH_CLEANUP 0x200

#define LONG_PATH_LEVELS 4
#define LONG_PATH_PART 90
#define LONG_PATH_SIZE 700

static
BOOL
JoinLongPath(
    _Out_writes_(LONG_PATH_SIZE) PWSTR Path,
    _In_ PCWSTR Folder,
    _In_ PCWSTR Name)
{
    return SUCCEEDED(StringCchPrintfW(Path, LONG_PATH_SIZE, L"%s\\%s", Folder, Name));
}

/* Root is a folder of the caller alone. Only what was created here is removed, through names with a prefix */
static
DWORD
UseLongPaths(
    _In_ PCWSTR Root)
{
    WCHAR Folders[LONG_PATH_LEVELS + 1][LONG_PATH_SIZE], File[LONG_PATH_SIZE], Copy[LONG_PATH_SIZE], Mask[LONG_PATH_SIZE];
    WCHAR Current[LONG_PATH_SIZE], Previous[LONG_PATH_SIZE], Part[LONG_PATH_PART + 1];
    BOOL HasFile = FALSE, HasCopy = FALSE;
    DWORD Failures = 0, Level, Created = 0, Length;
    WIN32_FIND_DATAW Data;
    HANDLE Handle;
    PWSTR Plain;

    for (Level = 0; Level < LONG_PATH_PART; Level++)
        Part[Level] = L'd';
    Part[LONG_PATH_PART] = UNICODE_NULL;

    Length = GetCurrentDirectoryW(RTL_NUMBER_OF(Previous), Previous);
    if (!Length || Length >= RTL_NUMBER_OF(Previous) ||
        FAILED(StringCchPrintfW(Folders[0], LONG_PATH_SIZE, L"\\\\?\\%s", Root)))
    {
        return LONG_PATH_SETUP;
    }
    for (Level = 1; Level <= LONG_PATH_LEVELS; Level++)
    {
        if (!JoinLongPath(Folders[Level], Folders[Level - 1], Part))
            return LONG_PATH_SETUP;
    }
    Plain = Folders[LONG_PATH_LEVELS] + 4;
    if (!JoinLongPath(File, Folders[LONG_PATH_LEVELS], L"file.txt") ||
        !JoinLongPath(Copy, Folders[LONG_PATH_LEVELS], L"copy.txt") || !JoinLongPath(Mask, Plain, L"*.txt"))
    {
        return LONG_PATH_SETUP;
    }

    while (Created < LONG_PATH_LEVELS - 1)
    {
        if (!CreateDirectoryW(Folders[Created + 1], NULL))
        {
            Failures = LONG_PATH_SETUP;
            goto Remove;
        }
        Created++;
    }

    if (!CreateDirectoryW(Plain, NULL))
    {
        Failures = LONG_PATH_REFUSED;
        if (GetFileAttributesW(Folders[LONG_PATH_LEVELS - 1] + 4) != INVALID_FILE_ATTRIBUTES)
            Failures |= LONG_PATH_ATTRIBUTES;
        goto Remove;
    }
    Created++;
    if (GetFileAttributesW(Plain) == INVALID_FILE_ATTRIBUTES)
        Failures |= LONG_PATH_ATTRIBUTES;

    Handle = CreateFileW(File + 4, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    if (Handle == INVALID_HANDLE_VALUE)
    {
        Failures |= LONG_PATH_FILE;
        goto Remove;
    }
    HasFile = TRUE;
    CloseHandle(Handle);

    Handle = FindFirstFileW(Mask, &Data);
    if (Handle == INVALID_HANDLE_VALUE)
    {
        Failures |= LONG_PATH_FIND;
    }
    else
    {
        if (lstrcmpW(Data.cFileName, L"file.txt") != 0)
            Failures |= LONG_PATH_FIND;
        FindClose(Handle);
    }

    HasCopy = CopyFileW(File + 4, Copy + 4, TRUE);
    if (!HasCopy)
        Failures |= LONG_PATH_COPY;
    else if (DeleteFileW(Copy + 4))
        HasCopy = FALSE;
    else
        Failures |= LONG_PATH_COPY;

    if (!SetCurrentDirectoryW(Plain) ||
        GetCurrentDirectoryW(RTL_NUMBER_OF(Current), Current) != (DWORD)lstrlenW(Plain) ||
        lstrcmpiW(Current, Plain) != 0)
    {
        Failures |= LONG_PATH_CURRENT;
    }
    else if (GetFileAttributesW(L"file.txt") == INVALID_FILE_ATTRIBUTES)
    {
        Failures |= LONG_PATH_RELATIVE;
    }
    if (!SetCurrentDirectoryW(Previous))
        Failures |= LONG_PATH_CLEANUP;

    if (DeleteFileW(File + 4))
        HasFile = FALSE;
    else
        Failures |= LONG_PATH_DELETE;
    if (!HasFile && !HasCopy)
    {
        if (RemoveDirectoryW(Plain))
            Created--;
        else
            Failures |= LONG_PATH_DELETE;
    }

Remove:
    if (HasCopy && !DeleteFileW(Copy))
        Failures |= LONG_PATH_CLEANUP;
    if (HasFile && !DeleteFileW(File))
        Failures |= LONG_PATH_CLEANUP;
    for (; Created > 0; Created--)
    {
        if (!RemoveDirectoryW(Folders[Created]))
            Failures |= LONG_PATH_CLEANUP;
    }
    return Failures;
}
