/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test that a program ends with its error code, without a box, under an error mode it inherited
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <ndk/psfuncs.h>

#define QUIET_MODE (SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX)
#define END_LIMIT 30000

/* The test programs of this file start with their own error mode, so everything that fails here is another program */
static CHAR Child[MAX_PATH];

/* Runs the child in a job, so that a program behind a box does not outlive the test */
static
DWORD
RunChild(
    _In_ PCSTR Arguments)
{
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION Limits = { 0 };
    STARTUPINFOA Startup = { sizeof(Startup) };
    CHAR CommandLine[MAX_PATH * 3];
    PROCESS_INFORMATION Process;
    DWORD ExitCode = 0, Wait;
    HANDLE Job;
    BOOL Ret;

    Job = CreateJobObjectW(NULL, NULL);
    ok(Job != NULL, "error %lu\n", GetLastError());
    if (!Job)
        return 0;
    Limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    ok(SetInformationJobObject(Job, JobObjectExtendedLimitInformation, &Limits, sizeof(Limits)), "error %lu\n", GetLastError());

    StringCchPrintfA(CommandLine, ARRAYSIZE(CommandLine), "\"%s\" %s", Child, Arguments);
    Ret = CreateProcessA(NULL, CommandLine, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, NULL, &Startup, &Process);
    ok(Ret, "%s: CreateProcess failed, error %lu\n", CommandLine, GetLastError());
    if (!Ret)
    {
        CloseHandle(Job);
        return 0;
    }
    Ret = AssignProcessToJobObject(Job, Process.hProcess);
    ok(Ret, "%s: error %lu\n", Arguments, GetLastError());
    if (!Ret)
        TerminateProcess(Process.hProcess, 0);
    ResumeThread(Process.hThread);

    Wait = WaitForSingleObject(Process.hProcess, END_LIMIT);
    ok(Wait == WAIT_OBJECT_0, "%s: the program did not end\n", Arguments);
    if (Wait != WAIT_OBJECT_0)
    {
        TerminateJobObject(Job, 0);
        WaitForSingleObject(Process.hProcess, INFINITE);
    }
    GetExitCodeProcess(Process.hProcess, &ExitCode);
    CloseHandle(Process.hThread);
    CloseHandle(Process.hProcess);
    CloseHandle(Job);
    return ExitCode;
}

static
UINT
ModeAtStart(
    _In_ DWORD Flags)
{
    STARTUPINFOA Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    ULONG Mode = 0;
    NTSTATUS Status;

    if (!CreateProcessA(Child, NULL, NULL, NULL, FALSE, Flags | CREATE_SUSPENDED, NULL, NULL, &Startup, &Process))
    {
        ok(0, "CreateProcess failed, error %lu\n", GetLastError());
        return MAXUINT;
    }
    Status = NtQueryInformationProcess(Process.hProcess, ProcessDefaultHardErrorMode, &Mode, sizeof(Mode), NULL);
    ok(NT_SUCCESS(Status), "Status 0x%lx\n", Status);
    TerminateProcess(Process.hProcess, 0);
    CloseHandle(Process.hThread);
    CloseHandle(Process.hProcess);
    return Mode ^ SEM_FAILCRITICALERRORS;
}

static
BOOL
ReadChild(
    _Out_ PUCHAR *Data,
    _Out_ PDWORD Size)
{
    HANDLE File = CreateFileA(Child, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    BOOL Ret;

    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    *Size = GetFileSize(File, NULL);
    *Data = HeapAlloc(GetProcessHeap(), 0, *Size);
    Ret = *Data && ReadFile(File, *Data, *Size, Size, NULL);
    CloseHandle(File);
    if (!Ret)
        HeapFree(GetProcessHeap(), 0, *Data);
    return Ret;
}

/* Writes a copy of the child that needs a missing DLL, or a missing function of a DLL, and runs it from the child */
static
VOID
TestBrokenProgram(
    _In_ BOOL Function,
    _In_ DWORD Expected)
{
    CHAR Folder[MAX_PATH], Path[MAX_PATH], Arguments[MAX_PATH * 2];
    PIMAGE_IMPORT_DESCRIPTOR Import;
    PIMAGE_NT_HEADERS Headers;
    PIMAGE_THUNK_DATA Thunk;
    DWORD Size, Written = 0, Result;
    PUCHAR Data;
    PCHAR Name;
    HANDLE File;

    if (!ReadChild(&Data, &Size))
    {
        ok(0, "%s: error %lu\n", Child, GetLastError());
        return;
    }
    Headers = RtlImageNtHeader(Data);
    Import = RtlImageRvaToVa(Headers, Data,
                             Headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress, NULL);
    Name = RtlImageRvaToVa(Headers, Data, Import->Name, NULL);
    if (Function)
    {
        Thunk = RtlImageRvaToVa(Headers, Data, Import->OriginalFirstThunk, NULL);
        while (IMAGE_SNAP_BY_ORDINAL(Thunk->u1.Ordinal))
            Thunk++;
        Name = RtlImageRvaToVa(Headers, Data, (ULONG)Thunk->u1.AddressOfData + FIELD_OFFSET(IMAGE_IMPORT_BY_NAME, Name), NULL);
    }
    *Name = '~';

    GetTempPathA(ARRAYSIZE(Folder), Folder);
    if (GetTempFileNameA(Folder, "err", 0, Path))
    {
        File = CreateFileA(Path, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        ok(File != INVALID_HANDLE_VALUE, "%s: error %lu\n", Path, GetLastError());
        if (File != INVALID_HANDLE_VALUE)
        {
            ok(WriteFile(File, Data, Size, &Written, NULL) && Written == Size, "error %lu\n", GetLastError());
            CloseHandle(File);
            StringCchPrintfA(Arguments, ARRAYSIZE(Arguments), "run \"%s\" exit", Path);
            Result = RunChild(Arguments);
            ok(Result == Expected, "A missing %s ended the program with %#lx\n", Function ? "function" : "DLL", Result);
        }
        ok(DeleteFileA(Path), "%s: error %lu\n", Path, GetLastError());
    }
    else
        ok(0, "error %lu\n", GetLastError());
    HeapFree(GetProcessHeap(), 0, Data);
}

START_TEST(InheritedErrorMode)
{
    static const struct
    {
        PCSTR Action;
        DWORD ExitCode;
    } Ends[] =
    {
        { "exit", 77 },
        { "access", STATUS_ACCESS_VIOLATION },
        { "fastfail", STATUS_STACK_BUFFER_OVERRUN },
        { "stack", STATUS_STACK_OVERFLOW },
        { "raise", 0xE0001234 },
    };
    CHAR Arguments[MAX_PATH * 2];
    UINT OldMode;
    ULONG Index;
    DWORD Result;

    GetModuleFileNameA(NULL, Child, ARRAYSIZE(Child));
    *strrchr(Child, '\\') = 0;
    StringCchCatA(Child, ARRAYSIZE(Child), "\\kernel32_errorchild.exe");
    if (GetFileAttributesA(Child) == INVALID_FILE_ATTRIBUTES)
    {
        ok(0, "%s is missing\n", Child);
        return;
    }
    OldMode = SetErrorMode(QUIET_MODE);

    Result = ModeAtStart(0);
    ok(Result == QUIET_MODE, "The child has mode %#lx\n", Result);
    Result = ModeAtStart(CREATE_DEFAULT_ERROR_MODE);
    ok(Result == 0, "The child with the default mode has mode %#lx\n", Result);

    for (Index = 0; Index < ARRAYSIZE(Ends); Index++)
    {
        Result = RunChild(Ends[Index].Action);
        ok(Result == Ends[Index].ExitCode, "%s ended with %#lx\n", Ends[Index].Action, Result);
        StringCchPrintfA(Arguments, ARRAYSIZE(Arguments), "run \"%s\" %s", Child, Ends[Index].Action);
        Result = RunChild(Arguments);
        ok(Result == Ends[Index].ExitCode, "%s behind another program ended with %#lx\n", Ends[Index].Action, Result);
    }

    TestBrokenProgram(FALSE, STATUS_DLL_NOT_FOUND);
    TestBrokenProgram(TRUE, STATUS_ENTRYPOINT_NOT_FOUND);
    SetErrorMode(OldMode);
}
