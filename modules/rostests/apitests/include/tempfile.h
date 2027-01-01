/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Files and folders in the temporary directory that belong to one test alone
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

/* A new empty file. A test may only write to it and delete it when this succeeds. */
static __inline BOOL CreateTestFile(PCWSTR Prefix, WCHAR Path[MAX_PATH])
{
    WCHAR Folder[MAX_PATH];
    DWORD Length = GetTempPathW(MAX_PATH, Folder);
    BOOL Made = Length && Length <= MAX_PATH - 14 && GetTempFileNameW(Folder, Prefix, 0, Path);

    ok(Made, "No temporary file: folder of %lu characters, error %lu\n", Length, GetLastError());
    return Made;
}

/* A new empty folder. Room is for what the test appends: the separator and the longest name. */
static __inline BOOL CreateTestFolder(PCWSTR Prefix, DWORD Room, WCHAR Path[MAX_PATH])
{
    WCHAR Folder[MAX_PATH];
    DWORD Length = GetTempPathW(MAX_PATH, Folder), Start = GetTickCount(), Index;
    BOOL Made = FALSE;

    if (Length && Length + wcslen(Prefix) + 8 + Room < MAX_PATH)
    {
        for (Index = 0; Index < 1000 && !Made; Index++)
        {
            _snwprintf(Path, MAX_PATH, L"%ls%ls%08lx", Folder, Prefix, Start + Index);
            Made = CreateDirectoryW(Path, NULL);
            if (!Made && GetLastError() != ERROR_ALREADY_EXISTS)
                break;
        }
    }
    ok(Made, "No temporary folder: %lu characters, error %lu\n", Length, GetLastError());
    return Made;
}
