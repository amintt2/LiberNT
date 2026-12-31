/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test for the _spawn functions in a process without current directory variables
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <process.h>

#define VARIABLES 45
#define VARIABLE_LENGTH 30000
#define EXPECTED 42

static const char *const Functions[] = { "_spawnve", "_spawnvpe", "_wspawnve", "_wspawnvpe" };

/* The new process: only the given variables, SystemRoot and current directories may be there */
static int CheckEnvironment(void)
{
    WCHAR *Block = GetEnvironmentStringsW(), *Entry;
    unsigned int First = 0, Second = 0, Other = 0;

    if (!Block)
        return 1;
    for (Entry = Block; *Entry; Entry += wcslen(Entry) + 1)
    {
        if (!wcscmp(Entry, L"SPAWN_A=one"))
            First++;
        else if (!wcscmp(Entry, L"SPAWN_B=two"))
            Second++;
        else if (Entry[0] != L'=' && _wcsnicmp(Entry, L"SystemRoot=", 11) != 0)
            Other++;
    }
    FreeEnvironmentStringsW(Block);
    if (First != 1 || Second != 1)
        return 2;
    return Other ? 3 : EXPECTED;
}

static int Spawn(unsigned int Index)
{
    static const char *const Arguments[] = { "ucrtbase_apitest", "SpawnEnvironment", "check", NULL };
    static const char *const Environment[] = { "SPAWN_A=one", "SPAWN_B=two", NULL };
    static const wchar_t *const WideArguments[] = { L"ucrtbase_apitest", L"SpawnEnvironment", L"check", NULL };
    static const wchar_t *const WideEnvironment[] = { L"SPAWN_A=one", L"SPAWN_B=two", NULL };
    char Program[MAX_PATH];
    wchar_t WideProgram[MAX_PATH];

    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    GetModuleFileNameA(NULL, Program, _countof(Program));
    GetModuleFileNameW(NULL, WideProgram, _countof(WideProgram));
    switch (Index)
    {
        case 0: return (int)_spawnve(_P_WAIT, Program, Arguments, Environment);
        case 1: return (int)_spawnvpe(_P_WAIT, Program, Arguments, Environment);
        case 2: return (int)_wspawnve(_P_WAIT, WideProgram, WideArguments, WideEnvironment);
        case 3: return (int)_wspawnvpe(_P_WAIT, WideProgram, WideArguments, WideEnvironment);
        default: return 4;
    }
}

/* No entry starts with an equals sign, and the size puts a copy into pages of its own */
static WCHAR *CreateBlock(void)
{
    WCHAR *Block = HeapAlloc(GetProcessHeap(), 0, (MAX_PATH + 16 + VARIABLES * (VARIABLE_LENGTH + 1)) * sizeof(WCHAR)), *Next = Block;
    unsigned int i, j;

    if (!Block)
        return NULL;
    wcscpy(Next, L"SystemRoot=");
    Next += wcslen(Next);
    Next += GetWindowsDirectoryW(Next, MAX_PATH) + 1;
    for (i = 0; i < VARIABLES; i++)
    {
        *Next++ = L'T';
        *Next++ = (WCHAR)(L'0' + i / 10);
        *Next++ = (WCHAR)(L'0' + i % 10);
        *Next++ = L'=';
        for (j = 4; j < VARIABLE_LENGTH; j++)
            *Next++ = L'x';
        *Next++ = 0;
    }
    *Next = 0;
    return Block;
}

static void TestFunction(unsigned int Index, WCHAR *Block, HANDLE Job)
{
    STARTUPINFOW Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    WCHAR Program[MAX_PATH], CommandLine[] = L"ucrtbase_apitest SpawnEnvironment spawn 0";
    DWORD Code = 0, Wait;
    BOOL Ret;

    GetModuleFileNameW(NULL, Program, _countof(Program));
    CommandLine[_countof(CommandLine) - 2] = (WCHAR)(L'0' + Index);
    Ret = CreateProcessW(Program, CommandLine, NULL, NULL, FALSE, CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT, Block, NULL, &Startup, &Process);
    ok(Ret, "%s: CreateProcessW failed with %lu\n", Functions[Index], GetLastError());
    if (!Ret)
        return;
    Ret = AssignProcessToJobObject(Job, Process.hProcess);
    ok(Ret, "%s: AssignProcessToJobObject failed with %lu\n", Functions[Index], GetLastError());
    if (!Ret)
        TerminateProcess(Process.hProcess, 5);
    ResumeThread(Process.hThread);
    Wait = WaitForSingleObject(Process.hProcess, 30000);
    ok(Wait == WAIT_OBJECT_0, "%s: the process did not end, %lu\n", Functions[Index], Wait);
    if (Wait != WAIT_OBJECT_0)
    {
        TerminateJobObject(Job, 6);
        WaitForSingleObject(Process.hProcess, 5000);
    }
    GetExitCodeProcess(Process.hProcess, &Code);
    ok(Code == EXPECTED, "%s: exit code 0x%lx, expected 0x%x\n", Functions[Index], Code, EXPECTED);
    CloseHandle(Process.hThread);
    CloseHandle(Process.hProcess);
}

START_TEST(SpawnEnvironment)
{
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION Limits = { 0 };
    char **Arguments;
    int Count = winetest_get_mainargs(&Arguments);
    unsigned int i;
    WCHAR *Block;
    HANDLE Job;

    if (Count >= 3 && !strcmp(Arguments[2], "check"))
        ExitProcess(CheckEnvironment());
    if (Count >= 4 && !strcmp(Arguments[2], "spawn"))
        ExitProcess(Spawn(Arguments[3][0] - '0'));

    Block = CreateBlock();
    Job = CreateJobObjectW(NULL, NULL);
    ok(Block && Job, "No environment or job\n");
    if (Block && Job)
    {
        Limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        ok(SetInformationJobObject(Job, JobObjectExtendedLimitInformation, &Limits, sizeof(Limits)), "SetInformationJobObject failed with %lu\n", GetLastError());
        for (i = 0; i < _countof(Functions); i++)
            TestFunction(i, Block, Job);
    }
    if (Job)
        CloseHandle(Job);
    if (Block)
        HeapFree(GetProcessHeap(), 0, Block);
}
