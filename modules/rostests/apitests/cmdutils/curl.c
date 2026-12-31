/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test curl.exe without a network: version, exit codes, files and names outside the code page
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "run.h"

/* The columns say what LiberNT must do; Windows 11 was not run: no Windows 11 machine was at hand. */

static const struct
{
    PCWSTR Arguments;
    DWORD Result;
} Codes[] =
{
    { L"", 2 },
    { L"-s --no-such-option", 2 },
    { L"-s unknown://host/", 1 },
    { L"-s file:///C:/does/not/exist", 37 },
    { L"-s --connect-timeout 10 http://127.0.0.1:1/", 7 },
    { L"-s --connect-timeout 10 https://127.0.0.1:1/", 7 },
};

START_TEST(curl)
{
    static const WCHAR Target[] = L"\x65E5\x672C\x8A9E \x00E9t\x00E9.txt";
    WCHAR Folder[MAX_PATH], Path[MAX_PATH], Command[MAX_PATH * 2];
    DWORD Result, Attributes;
    ULONG Index;

    Result = RunTool(L"curl", L"--version", NULL);
    ok(Result == 0 && !strncmp(Output, "curl ", 5), "curl --version returned %lu and wrote %s\n", Result, Output);
    if (Result == MAXDWORD)
    {
        skip("the image has no curl.exe\n");
        return;
    }
    ok(strstr(Output, "Schannel") && strstr(Output, " https ") && strstr(Output, "Unicode") && strstr(Output, "libz"),
       "a feature is missing: %s\n", Output);

    for (Index = 0; Index < ARRAYSIZE(Codes); Index++)
    {
        Result = RunTool(L"curl", Codes[Index].Arguments, NULL);
        ok(Result == Codes[Index].Result, "curl %ls returned %lu\n", Codes[Index].Arguments, Result);
    }

    if (!CreateTestFolder(Folder))
        return;
    CreateTestFile(Folder, L"source file.txt", "from a file\n");
    for (Index = 0; Folder[Index]; Index++)
    {
        if (Folder[Index] == L'\\')
            Folder[Index] = L'/';
    }
    EnterTestFolder(Folder);
    _snwprintf(Command, ARRAYSIZE(Command), L"-s \"file:///%ls/source%%20file.txt\"", Folder);
    Result = RunTool(L"curl", Command, NULL);
    ok(Result == 0 && !strcmp(Output, "from a file\n"), "returned %lu and wrote %s\n", Result, Output);
    _snwprintf(Command, ARRAYSIZE(Command), L"-s -o \"%ls\" \"file:///%ls/source%%20file.txt\"", Target, Folder);
    Result = RunTool(L"curl", Command, NULL);
    ok(Result == 0, "returned %lu\n", Result);
    _snwprintf(Path, ARRAYSIZE(Path), L"%ls/%ls", Folder, Target);
    Attributes = GetFileAttributesW(Path);
    ok(Attributes != INVALID_FILE_ATTRIBUTES, "the file did not get its name: %lu\n", GetLastError());
    LeaveTestFolder();
    DeleteTestFolder(Folder);
}
