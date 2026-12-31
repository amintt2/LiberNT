/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     format fails unless its questions are answered, also with /Y
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "run.h"

#define LABEL L"FMTTEST"

/* The string of format.com that has the letters for yes and no */
#define STRING_YES_NO_FAQ 115

static WCHAR Marker[] = L"?:\\format_confirm.txt";
static CHAR Yes[8], No[8];

static BOOL
IsVolume(PCWSTR Root, PCWSTR Label)
{
    WCHAR Name[MAX_PATH + 1];

    return GetVolumeInformationW(Root, Name, ARRAYSIZE(Name), NULL, NULL, NULL, NULL, 0) && !wcscmp(Name, Label);
}

static BOOL
LoadAnswers(VOID)
{
    WCHAR Path[MAX_PATH], Letters[8] = L"";
    HMODULE Module;

    GetSystemDirectoryW(Path, ARRAYSIZE(Path));
    wcscat(Path, L"\\format.com");
    Module = LoadLibraryExW(Path, NULL, LOAD_LIBRARY_AS_DATAFILE);
    if (Module)
    {
        LoadStringW(Module, STRING_YES_NO_FAQ, Letters, ARRAYSIZE(Letters));
        FreeLibrary(Module);
    }
    return Letters[0] && Letters[1] &&
           WideCharToMultiByte(CP_OEMCP, 0, &Letters[0], 1, Yes, sizeof(Yes) - 1, NULL, NULL) &&
           WideCharToMultiByte(CP_OEMCP, 0, &Letters[1], 1, No, sizeof(No) - 1, NULL, NULL);
}

static BOOL
CreateMarker(VOID)
{
    HANDLE File = CreateFileW(Marker, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);

    ok(File != INVALID_HANDLE_VALUE, "got %lu\n", GetLastError());
    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    CloseHandle(File);
    return TRUE;
}

static VOID
CheckKept(PCWSTR Arguments, PCSTR Input, DWORD Expected)
{
    DWORD Result = RunTool(L"format.com", Arguments, Input);

    ok(Result == Expected, "format %ls with '%s' returned %ld\n", Arguments, Input, Result);
    ok(GetFileAttributesW(Marker) != INVALID_FILE_ATTRIBUTES, "format %ls with '%s' formatted the volume\n", Arguments, Input);
}

static VOID
CheckFormatted(PCWSTR Arguments, PCSTR Input, PCWSTR Root)
{
    DWORD Result = RunTool(L"format.com", Arguments, Input);

    ok(Result == 0, "format %ls returned %ld: %s\n", Arguments, Result, Output);
    ok(IsVolume(Root, LABEL), "the new volume has no label\n");
    ok(GetFileAttributesW(Marker) == INVALID_FILE_ATTRIBUTES, "the volume was not formatted\n");
}

START_TEST(format_confirm)
{
    WCHAR Drive[8], Root[] = L"?:\\", Arguments[64];
    CHAR Input[32];

    if (GetEnvironmentVariableW(L"FORMAT_TEST_DRIVE", Drive, ARRAYSIZE(Drive)) != 2 || Drive[1] != L':')
    {
        skip("FORMAT_TEST_DRIVE does not name a drive that may be erased\n");
        return;
    }
    Root[0] = Marker[0] = Drive[0];
    if (GetDriveTypeW(Root) != DRIVE_FIXED || !IsVolume(Root, LABEL))
    {
        skip("%ls is not a fixed volume with the label FMTTEST\n", Drive);
        return;
    }
    if (!LoadAnswers())
    {
        skip("format.com has no letters for yes and no\n");
        return;
    }
    trace("yes is '%s' and no is '%s'\n", Yes, No);

    if (!CreateMarker())
        return;
    _snwprintf(Arguments, ARRAYSIZE(Arguments), L"%ls /FS:NTFS /Q /Y /V:" LABEL, Drive);
    CheckKept(Arguments, NULL, MAXDWORD);
    sprintf(Input, "wrong\r\n%s\r\n", Yes);
    CheckKept(Arguments, Input, MAXDWORD);

    /* A script that pipes "yes" to a mistyped drive letter is stopped by the label */
    CheckKept(Arguments, "yes\r\n", MAXDWORD);
    CheckKept(Arguments, "yes\r\nyes\r\nyes\r\n", MAXDWORD);

    CheckKept(Arguments, "FMTTEST\r\n", 4);
    ok(Errors[0] != 0, "the end of the input was not reported\n");
    sprintf(Input, "FMTTEST\r\n%s\r\n", No);
    CheckKept(Arguments, Input, 5);
    ok(Errors[0] != 0, "the refusal was not reported\n");

    sprintf(Input, "FMTTEST\r\n%s\r\n", Yes);
    CheckFormatted(Arguments, Input, Root);

    /* Without a label only the second question is left, and "yes" answers it where yes starts with Y */
    if (Yes[0] != 'Y')
    {
        skip("yes does not start with Y\n");
        return;
    }
    ok(SetVolumeLabelW(Root, NULL), "got %lu\n", GetLastError());
    ok(IsVolume(Root, L""), "the volume still has a label\n");
    if (CreateMarker())
        CheckFormatted(Arguments, "yes\r\n", Root);
}
