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
VOID
CreateEmptyFile(
    _In_ PCSTR Name)
{
    HANDLE File = CreateFileA(Name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);

    ok(File != INVALID_HANDLE_VALUE, "%s was not created: %lu\n", Name, GetLastError());
    if (File != INVALID_HANDLE_VALUE)
        CloseHandle(File);
}

START_TEST(QuotedWildcard)
{
    CHAR Program[MAX_PATH], CommandLine[2 * MAX_PATH], Temp[MAX_PATH], Old[MAX_PATH];
    PROCESS_INFORMATION Process;
    ULONG Index;
    PSTR Child;

    /* The index is the only word of the command line with this mark */
    Child = strstr(GetCommandLineA(), " child:");
    if (Child)
    {
        Index = Child[7] - '0';
        if (Index < RTL_NUMBER_OF(Patterns))
            RunChild(Index);
        return;
    }

    GetModuleFileNameA(NULL, Program, sizeof(Program));
    GetCurrentDirectoryA(sizeof(Old), Old);
    if (!GetTempPathA(sizeof(Temp), Temp) || !SetCurrentDirectoryA(Temp))
    {
        skip("No temporary directory\n");
        return;
    }
    ok(CreateDirectoryA("qwild", NULL), "qwild was not created: %lu\n", GetLastError());
    CreateEmptyFile("qwild\\a.tst");
    CreateEmptyFile("qwild\\b.tst");

    for (Index = 0; Index < RTL_NUMBER_OF(Patterns); Index++)
    {
        STARTUPINFOA Startup = { sizeof(Startup) };

        _snprintf(CommandLine, sizeof(CommandLine), "\"%s\" QuotedWildcard child:%lu %s", Program, Index,
                  Patterns[Index].Argument);
        CommandLine[sizeof(CommandLine) - 1] = '\0';
        if (!CreateProcessA(Program, CommandLine, NULL, NULL, TRUE, 0, NULL, NULL, &Startup, &Process))
        {
            ok(FALSE, "CreateProcessA failed with %lu\n", GetLastError());
            continue;
        }
        winetest_wait_child_process(Process.hProcess);
        CloseHandle(Process.hThread);
        CloseHandle(Process.hProcess);
    }

    DeleteFileA("qwild\\a.tst");
    DeleteFileA("qwild\\b.tst");
    RemoveDirectoryA("qwild");
    SetCurrentDirectoryA(Old);
}
