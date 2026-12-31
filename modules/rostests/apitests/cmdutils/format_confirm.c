/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     format fails unless its questions are answered, also with /Y
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "run.h"

#define LABEL L"FMTTEST"

static WCHAR Marker[] = L"?:\\format_confirm.txt";

static BOOL
IsVolume(PCWSTR Root)
{
    WCHAR Name[MAX_PATH + 1];

    return GetVolumeInformationW(Root, Name, ARRAYSIZE(Name), NULL, NULL, NULL, NULL, 0) && !wcscmp(Name, LABEL);
}

static VOID
CheckKept(PCWSTR Arguments, PCSTR Input, DWORD Expected)
{
    DWORD Result = RunTool(L"format.com", Arguments, Input);

    ok(Result == Expected, "format %ls with '%s' returned %ld\n", Arguments, Input, Result);
    ok(GetFileAttributesW(Marker) != INVALID_FILE_ATTRIBUTES, "format %ls with '%s' formatted the volume\n", Arguments, Input);
}

START_TEST(format_confirm)
{
    WCHAR Drive[8], Root[] = L"?:\\", Arguments[64];
    HANDLE File;
    DWORD Result;

    if (GetEnvironmentVariableW(L"FORMAT_TEST_DRIVE", Drive, ARRAYSIZE(Drive)) != 2 || Drive[1] != L':')
    {
        skip("FORMAT_TEST_DRIVE does not name a drive that may be erased\n");
        return;
    }
    Root[0] = Marker[0] = Drive[0];
    if (GetDriveTypeW(Root) != DRIVE_FIXED || !IsVolume(Root))
    {
        skip("%ls is not a fixed volume with the label FMTTEST\n", Drive);
        return;
    }

    File = CreateFileW(Marker, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    ok(File != INVALID_HANDLE_VALUE, "got %lu\n", GetLastError());
    if (File == INVALID_HANDLE_VALUE)
        return;
    CloseHandle(File);

    _snwprintf(Arguments, ARRAYSIZE(Arguments), L"%ls /FS:NTFS /Q /Y /V:" LABEL, Drive);
    CheckKept(Arguments, NULL, MAXDWORD);
    CheckKept(Arguments, "wrong\r\nY\r\n", MAXDWORD);
    CheckKept(Arguments, "FMTTEST\r\n", 4);
    ok(Errors[0] != 0, "the end of the input was not reported\n");
    CheckKept(Arguments, "FMTTEST\r\nN\r\n", 5);
    ok(Errors[0] != 0, "the refusal was not reported\n");

    Result = RunTool(L"format.com", Arguments, "FMTTEST\r\nY\r\n");
    ok(Result == 0, "format %ls returned %ld: %s\n", Arguments, Result, Output);
    ok(IsVolume(Root), "the new volume has no label\n");
    ok(GetFileAttributesW(Marker) == INVALID_FILE_ATTRIBUTES, "the volume was not formatted\n");
}
