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

#define LONG_PATH_LEVELS 4
#define LONG_PATH_PART 90

static
DWORD
UseLongPaths(
    _In_ PCWSTR Root)
{
    WCHAR Prefixed[600], Current[600], Name[600], Other[600], Part[LONG_PATH_PART + 1];
    PWSTR Plain = Prefixed + 4;
    WIN32_FIND_DATAW Data;
    DWORD Failures = 0, Level;
    SIZE_T Ends[LONG_PATH_LEVELS + 1];
    HANDLE Handle;

    for (Level = 0; Level < LONG_PATH_PART; Level++)
        Part[Level] = L'd';
    Part[LONG_PATH_PART] = UNICODE_NULL;

    lstrcpyW(Prefixed, L"\\\\?\\");
    lstrcatW(Prefixed, Root);
    Ends[0] = lstrlenW(Prefixed);
    for (Level = 1; Level <= LONG_PATH_LEVELS; Level++)
    {
        lstrcatW(Prefixed, L"\\");
        lstrcatW(Prefixed, Part);
        Ends[Level] = lstrlenW(Prefixed);
        if (Level < LONG_PATH_LEVELS && !CreateDirectoryW(Prefixed, NULL))
            Failures |= LONG_PATH_SETUP;
    }
    if (Failures)
        goto Remove;

    if (!CreateDirectoryW(Plain, NULL))
    {
        Failures = LONG_PATH_REFUSED;
        Prefixed[Ends[LONG_PATH_LEVELS - 1]] = UNICODE_NULL;
        if (GetFileAttributesW(Plain) != INVALID_FILE_ATTRIBUTES)
            Failures |= LONG_PATH_ATTRIBUTES;
        goto Remove;
    }
    if (GetFileAttributesW(Plain) == INVALID_FILE_ATTRIBUTES)
        Failures |= LONG_PATH_ATTRIBUTES;

    lstrcpyW(Name, Plain);
    lstrcatW(Name, L"\\file.txt");
    Handle = CreateFileW(Name, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    if (Handle == INVALID_HANDLE_VALUE)
        Failures |= LONG_PATH_FILE;
    else
        CloseHandle(Handle);

    lstrcpyW(Other, Plain);
    lstrcatW(Other, L"\\*.txt");
    Handle = FindFirstFileW(Other, &Data);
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

    lstrcpyW(Other, Plain);
    lstrcatW(Other, L"\\copy.txt");
    if (!CopyFileW(Name, Other, TRUE) || !DeleteFileW(Other))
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
    SetCurrentDirectoryW(L"C:\\");

    if (!DeleteFileW(Name) || !RemoveDirectoryW(Plain))
        Failures |= LONG_PATH_DELETE;

Remove:
    lstrcatW(Prefixed, L"\\file.txt");
    DeleteFileW(Prefixed);
    for (Level = LONG_PATH_LEVELS; Level > 0; Level--)
    {
        Prefixed[Ends[Level]] = UNICODE_NULL;
        RemoveDirectoryW(Prefixed);
    }
    return Failures;
}
