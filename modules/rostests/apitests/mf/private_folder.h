/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A new folder for the files of one test
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <stdio.h>

/* The folder did not exist before, so every file in it belongs to the test. */
static BOOL
CreatePrivateFolder(WCHAR *Folder, DWORD Size)
{
    WCHAR Temp[MAX_PATH + 1];
    DWORD Length = GetTempPathW(ARRAYSIZE(Temp), Temp), Try;

    /* Leave room for a file name of 20 characters */
    if (Length && Length < ARRAYSIZE(Temp) && Length + 50 < Size)
    {
        for (Try = 0; Try < 1000; Try++)
        {
            _snwprintf(Folder, Size, L"%lsmftest%08lx_%lu", Temp, GetCurrentProcessId(), Try);
            if (CreateDirectoryW(Folder, NULL))
                return TRUE;
            if (GetLastError() != ERROR_ALREADY_EXISTS)
                break;
        }
    }
    ok(FALSE, "no private folder, error %lu\n", GetLastError());
    return FALSE;
}
