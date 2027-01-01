/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test tar.exe with every compression and with names outside the code page
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "run.h"

/* The columns say what LiberNT must do; Windows 11 was not run: no Windows 11 machine was at hand. */

typedef struct _ARCHIVE_TEST
{
    PCWSTR Create;
    PCWSTR Extract;
    BYTE Magic[4];
    DWORD MagicSize;
} ARCHIVE_TEST;

static const ARCHIVE_TEST Archives[] =
{
    { L"-cf \"%ls\"", L"-xf \"%ls\"", { 0 }, 0 },
    { L"-czf \"%ls\"", L"-xzf \"%ls\"", { 0x1F, 0x8B }, 2 },
    { L"-cjf \"%ls\"", L"-xf \"%ls\"", { 'B', 'Z', 'h' }, 3 },
    { L"-cJf \"%ls\"", L"-xf \"%ls\"", { 0xFD, '7', 'z', 'X' }, 4 },
    { L"--zstd -cf \"%ls\"", L"-xf \"%ls\"", { 0x28, 0xB5, 0x2F, 0xFD }, 4 },
    { L"--format zip -cf \"%ls\"", L"-xf \"%ls\"", { 'P', 'K', 3, 4 }, 4 },
};

static const PCWSTR Names[] =
{
    L"plain name.txt",
    L"\x00E9t\x00E9 en ao\x00FBt.txt",
    L"\x65E5\x672C\x8A9E.txt",
    L"\x041F\x0440\x0438\x0432\x0435\x0442.txt",
};

static BOOL
FileHolds(PCWSTR Folder, PCWSTR Name, const VOID *Data, DWORD Size)
{
    WCHAR Path[MAX_PATH];
    BYTE Bytes[64];
    DWORD Length = 0;
    HANDLE File;

    _snwprintf(Path, ARRAYSIZE(Path), L"%ls\\%ls", Folder, Name);
    File = CreateFileW(Path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    ReadFile(File, Bytes, min(Size, sizeof(Bytes)), &Length, NULL);
    CloseHandle(File);
    return Length == Size && !memcmp(Bytes, Data, Size);
}

START_TEST(tar)
{
    WCHAR Folder[MAX_PATH], In[MAX_PATH], Out[MAX_PATH], Archive[MAX_PATH], Name[32], Command[MAX_PATH * 3];
    CHAR Text[16];
    DWORD Result;
    ULONG Index, File;

    Result = RunTool(L"tar", L"--version", NULL);
    if (Result == MAXDWORD)
    {
        skip("the image has no tar.exe\n");
        return;
    }
    ok(Result == 0 && !strncmp(Output, "bsdtar ", 7), "tar --version returned %lu and wrote %s\n", Result, Output);
    ok(strstr(Output, "zlib/") && strstr(Output, "liblzma/") && strstr(Output, "bz2lib/") && strstr(Output, "libzstd/"),
       "a compression is missing: %s\n", Output);

    if (!CreateTestFolder(Folder))
        return;
    _snwprintf(In, ARRAYSIZE(In), L"%ls\\in put", Folder);
    ok(CreateDirectoryW(In, NULL), "got %lu\n", GetLastError());
    for (File = 0; File < ARRAYSIZE(Names); File++)
    {
        sprintf(Text, "text %lu", File);
        CreateTestFile(In, Names[File], Text);
    }

    for (Index = 0; Index < ARRAYSIZE(Archives); Index++)
    {
        _snwprintf(Name, ARRAYSIZE(Name), L"archive \x00E9 %lu", Index);
        _snwprintf(Archive, ARRAYSIZE(Archive), L"%ls\\%ls", Folder, Name);
        EnterTestFolder(In);
        _snwprintf(Command, ARRAYSIZE(Command), Archives[Index].Create, Archive);
        wcscat(Command, L" *");
        Result = RunTool(L"tar", Command, NULL);
        LeaveTestFolder();
        ok(Result == 0, "%lu: creating returned %lu: %s\n", Index, Result, Errors);
        ok(FileHolds(Folder, Name, Archives[Index].Magic, Archives[Index].MagicSize), "%lu: wrong format\n", Index);

        _snwprintf(Out, ARRAYSIZE(Out), L"%ls\\out %lu", Folder, Index);
        ok(CreateDirectoryW(Out, NULL), "got %lu\n", GetLastError());
        _snwprintf(Command, ARRAYSIZE(Command), Archives[Index].Extract, Archive);
        wcscat(Command, L" -C \"");
        wcscat(Command, Out);
        wcscat(Command, L"\"");
        Result = RunTool(L"tar", Command, NULL);
        ok(Result == 0, "%lu: extracting returned %lu: %s\n", Index, Result, Errors);
        for (File = 0; File < ARRAYSIZE(Names); File++)
        {
            sprintf(Text, "text %lu", File);
            ok(FileHolds(Out, Names[File], Text, (DWORD)strlen(Text)), "%lu: file %lu is not as it was\n", Index, File);
        }
    }

    Result = RunTool(L"tar", L"-xf does-not-exist.tar", NULL);
    ok(Result == 1, "a missing archive returned %lu\n", Result);
    ok(!strncmp(Errors, "tar: ", 5) || !strncmp(Errors, "tar.exe: ", 9), "the error is %s\n", Errors);
    DeleteTestFolder(Folder);
}
