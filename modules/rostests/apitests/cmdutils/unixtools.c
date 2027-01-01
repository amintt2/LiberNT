/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the Unix shell and tools, and that they leave the Windows commands alone
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "run.h"

/* Windows 11 has no such shell, so every row is not run there: the shell exists in LiberNT only. */

#define SHELL L"..\\UnixTools\\sh.exe"
#define ACCENTS "\xC3\xA9t\xC3\xA9 en ao\xC3\xBBt.txt"
#define JAPANESE "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E.txt"
#define RUSSIAN "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 \xD0\xBC\xD0\xB8\xD1\x80.txt"

static const TOOL_TEST ShellTests[] =
{
    { L"-c \"exit 7\"", 7, "", "" },
    { L"-c \"true && echo yes\"", 0, "yes\n", "" },
    { L"-c \"false || echo no\"", 0, "no\n", "" },
    { L"-c \"no_such_command_here 2>/dev/null; echo $?\"", 0, "127\n", "" },
    { L"-c \"printf 'c\\na\\nb\\n' | sort | head -n 2 | tr a-z A-Z\"", 0, "A\nB\n", "" },
    { L"-c \"false | true; echo $?; set -o pipefail; false | true; echo $?\"", 0, "0\n1\n", "" },
    { L"-c \"echo one two three | awk '{ print $2 }'\"", 0, "two\n", "" },
    { L"-c \"echo colour | sed 's/ou/o/'\"", 0, "color\n", "" },
    { L"-c \"x=$(echo inner); echo \\\"[$x]\\\"\"", 0, "[inner]\n", "" },
    { L"-c \"cmd.exe /c exit 5; echo $?\"", 0, "5\n", "" },
    { L"-c \"[[ abc = a* ]] && echo match\"", 0, "match\n", "" },
};

static const TOOL_TEST FileTests[] =
{
    { L"-c \"ls\"", 0, "plain name.txt\n" ACCENTS "\n" RUSSIAN "\n" JAPANESE "\n", "" },
    { L"-c \"ls | wc -l | tr -d ' '\"", 0, "4\n", "" },
    { L"-c \"cat '\x00E9t\x00E9 en ao\x00FBt.txt'\"", 0, "needle accents\n", "" },
    { L"-c \"cat '\x65E5\x672C\x8A9E.txt'\"", 0, "needle japanese\n", "" },
    { L"-c \"grep -l japanese *\"", 0, JAPANESE "\n", "" },
    { L"-c \"grep -c needle '\x041F\x0440\x0438\x0432\x0435\x0442 \x043C\x0438\x0440.txt'\"", 0, "1\n", "" },
    { L"-c \"grep absent *; echo $?\"", 0, "1\n", "" },
    { L"-c \"find . -name '*.txt' | sort | tail -n 1\"", 0, "./" JAPANESE "\n", "" },
    { L"-c \"find . -name 'plain*' -exec cat {} +\"", 0, "needle plain\n", "" },
    { L"-c \"tar cf ../unix.tar * && mkdir ../out && tar xf ../unix.tar -C ../out && ls ../out && cat ../out/*\"", 0,
      "plain name.txt\n" ACCENTS "\n" RUSSIAN "\n" JAPANESE "\n"
      "needle plain\nneedle accents\nneedle russian\nneedle japanese\n", "" },
    { L"-c \"tar czf - * | tar tzf - | wc -l | tr -d ' '\"", 0, "4\n", "" },
    { L"-c \"echo added > '\x65E5\x672C\x8A9E 2.txt' && cat '\x65E5\x672C\x8A9E 2.txt'\"", 0, "added\n", "" },
};

static BOOL
HasShell(VOID)
{
    WCHAR Path[MAX_PATH];

    GetSystemWindowsDirectoryW(Path, ARRAYSIZE(Path));
    wcscat(Path, L"\\UnixTools\\sh.exe");
    return GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES;
}

static VOID
TestSource(VOID)
{
    static const PCWSTR Names[] = { L"busybox-LICENSE.txt", L"busybox-w32-source.tar.xz" };
    WCHAR Path[MAX_PATH];
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Names); Index++)
    {
        GetSystemWindowsDirectoryW(Path, ARRAYSIZE(Path));
        wcscat(Path, L"\\UnixTools\\");
        wcscat(Path, Names[Index]);
        ok(GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES, "busybox.exe is installed without %ls\n", Names[Index]);
    }
}

static VOID
TestFiles(VOID)
{
    WCHAR Folder[MAX_PATH], Names[MAX_PATH];

    if (!CreateTestFolder(Folder))
    {
        skip("no test folder\n");
        return;
    }
    _snwprintf(Names, ARRAYSIZE(Names), L"%ls\\with a space", Folder);
    ok(CreateDirectoryW(Names, NULL), "got %lu\n", GetLastError());
    CreateTestFile(Names, L"plain name.txt", "needle plain\n");
    CreateTestFile(Names, L"\x00E9t\x00E9 en ao\x00FBt.txt", "needle accents\n");
    CreateTestFile(Names, L"\x65E5\x672C\x8A9E.txt", "needle japanese\n");
    CreateTestFile(Names, L"\x041F\x0440\x0438\x0432\x0435\x0442 \x043C\x0438\x0440.txt", "needle russian\n");
    EnterTestFolder(Names);
    CheckTool(SHELL, FileTests, ARRAYSIZE(FileTests));
    LeaveTestFolder();
    DeleteTestFolder(Folder);
}

static VOID
TestShellPath(VOID)
{
    DWORD Result;

    Result = RunTool(SHELL, L"-c \"echo $PATH | sed 's/;.*//' | tr 'A-Z\\\\\\\\' 'a-z/'\"", NULL);
    ok(Result == 0, "got %lu\n", Result);
    ok(strstr(Output, "/unixtools\n") != NULL, "PATH of the shell starts with %s\n", Output);

    Result = RunTool(SHELL, L"-c \"cmd.exe /c where ls.exe\"", NULL);
    ok(Result == 0, "a program started by the shell does not find ls: %lu %s\n", Result, Errors);

    Result = RunTool(L"..\\UnixTools\\grep.exe", L"-c b", "abc\nxyz\nb\n");
    ok(Result == 0 && !strcmp(Output, "2\n"), "grep.exe returned %lu and wrote %s\n", Result, Output);
    Result = RunTool(L"..\\UnixTools\\grep.exe", L"-c q", "abc\n");
    ok(Result == 1, "grep.exe returned %lu for no match\n", Result);
    Result = RunTool(L"..\\UnixTools\\printf.exe", L"[%s] \"a b\" \"c\\\"d\" \x00E9", NULL);
    ok(Result == 0 && !strcmp(Output, "[a b][c\"d][\xC3\xA9]"), "printf.exe returned %lu and wrote %s\n", Result, Output);
}

static VOID
TestWindowsCommands(VOID)
{
    static const PCWSTR Shared[] = { L"find", L"sort", L"timeout", L"whoami" };
    WCHAR System[MAX_PATH], Expected[MAX_PATH], Found[MAX_PATH], ComSpec[MAX_PATH], Arguments[MAX_PATH];
    CHAR Text[MAX_PATH];
    DWORD Result;
    ULONG Index;

    GetSystemDirectoryW(System, ARRAYSIZE(System));
    for (Index = 0; Index < ARRAYSIZE(Shared); Index++)
    {
        _snwprintf(Expected, ARRAYSIZE(Expected), L"%ls\\%ls.exe", System, Shared[Index]);
        Result = SearchPathW(NULL, Shared[Index], L".exe", ARRAYSIZE(Found), Found, NULL);
        ok(Result && !lstrcmpiW(Found, Expected), "%ls is %ls\n", Shared[Index], Result ? Found : L"(not found)");

        _snwprintf(Arguments, ARRAYSIZE(Arguments), L"/d /c where %ls", Shared[Index]);
        Result = RunTool(L"cmd", Arguments, NULL);
        Output[strcspn(Output, "\r\n")] = 0;
        sprintf(Text, "%ls", Expected);
        ok(Result == 0 && !_stricmp(Output, Text), "cmd finds %ls as %s\n", Shared[Index], Output);
    }
    Result = RunTool(L"cmd", L"/d /c find /c \"b\"", "abc\r\nxyz\r\n");
    ok(Result == 0 && !strcmp(Output, "1\r\n"), "find in cmd returned %lu and wrote %s\n", Result, Output);

    ok(!SearchPathW(NULL, L"ls", L".exe", ARRAYSIZE(Found), Found, NULL), "programs find ls as %ls\n", Found);
    ok(!SearchPathW(NULL, L"sh", L".exe", ARRAYSIZE(Found), Found, NULL), "programs find sh as %ls\n", Found);

    _snwprintf(Expected, ARRAYSIZE(Expected), L"%ls\\cmd.exe", System);
    Result = GetEnvironmentVariableW(L"ComSpec", ComSpec, ARRAYSIZE(ComSpec));
    ok(Result && !lstrcmpiW(ComSpec, Expected), "ComSpec is %ls\n", Result ? ComSpec : L"(not set)");
    ok(system("exit 3") == 3, "system() did not run cmd\n");
    ok(system("if \"%CMDEXTVERSION%\"==\"\" exit 4") == 0, "system() ran another shell than cmd\n");
}

START_TEST(unixtools)
{
    TestWindowsCommands();
    if (!HasShell())
    {
        skip("the image has no Unix tools\n");
        return;
    }
    CheckTool(SHELL, ShellTests, ARRAYSIZE(ShellTests));
    TestShellPath();
    TestSource();
    TestFiles();
}
