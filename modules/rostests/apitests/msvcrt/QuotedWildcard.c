/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Wildcards inside and outside quotes in __getmainargs and __wgetmainargs
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <apitest.h>
#include <stdio.h>
#include <string.h>
#include <winnls.h>

void __cdecl __getmainargs(int *argc, char ***argv, char ***env, int expand, int *mode);
void __cdecl __wgetmainargs(int *argc, wchar_t ***argv, wchar_t ***env, int expand, int *mode);

static const struct
{
    PCSTR Argument;
    PCSTR Literal;
} Patterns[] =
{
    { "qwild\\*.tst", "qwild\\*.tst" },
    { "qwild\\?.tst", "qwild\\?.tst" },
    { "\"qwild\"\\*.tst", "qwild\\*.tst" },
    { "\"qwild\\*.tst\"", "qwild\\*.tst" },
    { "\"qwild\\?.tst\"", "qwild\\?.tst" },
    { "qw\"ild\\*\".tst", "qwild\\*.tst" },
    { "qwild\\*.none", "qwild\\*.none" },
    { "\"qwild\\*.none\"", "qwild\\*.none" },
};

static
VOID
CheckArguments(
    _In_ PCSTR Function,
    _In_ ULONG Index,
    _In_ int Count,
    _In_ PCSTR First,
    _In_ PCSTR Second)
{
    BOOL Matches = strstr(Patterns[Index].Argument, ".none") == NULL;

    trace("%s: %s gives %d: %s %s\n", Function, Patterns[Index].Argument, Count, First, Second);
    if (Matches)
    {
        ok(Count == 2, "%s: %s gives %d arguments\n", Function, Patterns[Index].Argument, Count);
        ok((!strcmp(First, "qwild\\a.tst") && !strcmp(Second, "qwild\\b.tst")) ||
           (!strcmp(First, "qwild\\b.tst") && !strcmp(Second, "qwild\\a.tst")),
           "%s: %s gives %s and %s\n", Function, Patterns[Index].Argument, First, Second);
    }
    else
    {
        ok(Count == 1, "%s: %s gives %d arguments\n", Function, Patterns[Index].Argument, Count);
        ok(!strcmp(First, Patterns[Index].Literal), "%s: %s gives %s\n", Function, Patterns[Index].Argument, First);
    }
}

static
VOID
RunChild(
    _In_ ULONG Index)
{
    CHAR First[MAX_PATH] = "", Second[MAX_PATH] = "";
    wchar_t **WideArguments, **WideEnvironment;
    char **Arguments, **Environment;
    int Count = 0, Mode = 0;

    /* The program, the test and the index come first */
    __getmainargs(&Count, &Arguments, &Environment, 1, &Mode);
    CheckArguments("__getmainargs", Index, Count - 3, Count > 3 ? Arguments[3] : "", Count > 4 ? Arguments[4] : "");

    Count = 0;
    __wgetmainargs(&Count, &WideArguments, &WideEnvironment, 1, &Mode);
    if (Count > 3)
        WideCharToMultiByte(CP_ACP, 0, WideArguments[3], -1, First, sizeof(First), NULL, NULL);
    if (Count > 4)
        WideCharToMultiByte(CP_ACP, 0, WideArguments[4], -1, Second, sizeof(Second), NULL, NULL);
    CheckArguments("__wgetmainargs", Index, Count - 3, First, Second);
}

static
BOOL
JoinPath(
    _Out_writes_(MAX_PATH) PSTR Path,
    _In_ PCSTR Folder,
    _In_ PCSTR Name)
{
    int Length = _snprintf(Path, MAX_PATH, "%s\\%s", Folder, Name);

    return Length > 0 && Length < MAX_PATH;
}

static
BOOL
CreateTestFile(
    _In_ PCSTR Name)
{
    HANDLE File = CreateFileA(Name, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    DWORD Written;
    BOOL Result;

    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    Result = WriteFile(File, "x", 1, &Written, NULL) && Written == 1;
    CloseHandle(File);
    if (!Result)
        DeleteFileA(Name);
    return Result;
}

static
VOID
RunChildren(
    _In_ PCSTR Program,
    _In_ PCSTR Root)
{
    CHAR CommandLine[2 * MAX_PATH];
    PROCESS_INFORMATION Process;
    ULONG Index;
    int Length;

    for (Index = 0; Index < RTL_NUMBER_OF(Patterns); Index++)
    {
        STARTUPINFOA Startup = { sizeof(Startup) };

        Length = _snprintf(CommandLine, sizeof(CommandLine), "\"%s\" QuotedWildcard child:%lu %s", Program, Index,
                           Patterns[Index].Argument);
        if (Length <= 0 || Length >= (int)sizeof(CommandLine))
        {
            ok(FALSE, "The command line is too long\n");
            return;
        }
        if (!CreateProcessA(Program, CommandLine, NULL, NULL, TRUE, 0, NULL, Root, &Startup, &Process))
        {
            ok(FALSE, "CreateProcessA failed with %lu\n", GetLastError());
            continue;
        }
        winetest_wait_child_process(Process.hProcess);
        CloseHandle(Process.hThread);
        CloseHandle(Process.hProcess);
    }
}

START_TEST(QuotedWildcard)
{
    CHAR Program[MAX_PATH], Temp[MAX_PATH], Root[MAX_PATH], Folder[MAX_PATH], First[MAX_PATH], Second[MAX_PATH];
    WIN32_FILE_ATTRIBUTE_DATA Data;
    ULONG Index;
    DWORD Length;
    PSTR Child;
    int Written;

    /* The index is the only word of the command line with this mark */
    Child = strstr(GetCommandLineA(), " child:");
    if (Child)
    {
        Index = Child[7] - '0';
        if (Index < RTL_NUMBER_OF(Patterns))
            RunChild(Index);
        return;
    }

    Length = GetModuleFileNameA(NULL, Program, sizeof(Program));
    if (!Length || Length >= sizeof(Program))
    {
        skip("The path of the program is too long\n");
        return;
    }
    Length = GetTempPathA(sizeof(Temp), Temp);
    if (!Length || Length >= sizeof(Temp))
    {
        skip("No temporary directory\n");
        return;
    }
    Written = _snprintf(Root, sizeof(Root), "%sqw%lx-%lx", Temp, GetCurrentProcessId(), GetTickCount());
    if (Written <= 0 || Written >= (int)sizeof(Root) || !JoinPath(Folder, Root, "qwild") ||
        !JoinPath(First, Folder, "a.tst") || !JoinPath(Second, Folder, "b.tst"))
    {
        skip("The temporary path is too long\n");
        return;
    }

    if (!CreateDirectoryA(Root, NULL))
    {
        ok(FALSE, "%s was not created: %lu\n", Root, GetLastError());
        return;
    }
    if (!CreateDirectoryA(Folder, NULL))
    {
        ok(FALSE, "%s was not created: %lu\n", Folder, GetLastError());
        goto RemoveRoot;
    }
    if (!CreateTestFile(First))
    {
        ok(FALSE, "%s was not created: %lu\n", First, GetLastError());
        goto RemoveFolder;
    }
    if (!CreateTestFile(Second))
    {
        ok(FALSE, "%s was not created: %lu\n", Second, GetLastError());
        goto RemoveFirst;
    }

    ok(!CreateDirectoryA(Root, NULL), "An existing folder was taken as new\n");
    ok(!CreateTestFile(First), "An existing file was taken as new\n");
    ok(GetFileAttributesExA(First, GetFileExInfoStandard, &Data) && Data.nFileSizeLow == 1, "The existing file was changed\n");

    RunChildren(Program, Root);

    ok(DeleteFileA(Second), "%s was not deleted: %lu\n", Second, GetLastError());
RemoveFirst:
    ok(DeleteFileA(First), "%s was not deleted: %lu\n", First, GetLastError());
RemoveFolder:
    ok(RemoveDirectoryA(Folder), "%s was not removed: %lu\n", Folder, GetLastError());
RemoveRoot:
    ok(RemoveDirectoryA(Root), "%s was not removed: %lu\n", Root, GetLastError());
}
