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

static
DWORD
RunProgram(
    _In_ PCSTR Path,
    _In_ PCSTR Arguments,
    _In_ DWORD Flags)
{
    STARTUPINFOA Startup = { sizeof(Startup) };
    CHAR CommandLine[MAX_PATH * 2];
    PROCESS_INFORMATION Process;
    DWORD ExitCode = 0, Wait;
    BOOL Ret;

    StringCchPrintfA(CommandLine, ARRAYSIZE(CommandLine), "\"%s\" InheritedErrorMode %s", Path, Arguments);
    Ret = CreateProcessA(NULL, CommandLine, NULL, NULL, FALSE, Flags, NULL, NULL, &Startup, &Process);
    ok(Ret, "%s: CreateProcess failed, error %lu\n", Arguments, GetLastError());
    if (!Ret)
        return 0;
    Wait = WaitForSingleObject(Process.hProcess, END_LIMIT);
    ok(Wait == WAIT_OBJECT_0, "%s: the program did not end\n", Arguments);
    if (Wait != WAIT_OBJECT_0)
    {
        TerminateProcess(Process.hProcess, 0);
        WaitForSingleObject(Process.hProcess, END_LIMIT);
    }
    GetExitCodeProcess(Process.hProcess, &ExitCode);
    CloseHandle(Process.hThread);
    CloseHandle(Process.hProcess);
    return ExitCode;
}

static
UINT
ModeAtStart(
    _In_ PCSTR Path,
    _In_ DWORD Flags)
{
    STARTUPINFOA Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    ULONG Mode = 0;
    NTSTATUS Status;

    if (!CreateProcessA(Path, NULL, NULL, NULL, FALSE, Flags | CREATE_SUSPENDED, NULL, NULL, &Startup, &Process))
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
DECLSPEC_NOINLINE
ULONG
Recurse(
    _In_ ULONG Depth)
{
    volatile UCHAR Buffer[1024];

    Buffer[Depth % sizeof(Buffer)] = (UCHAR)Depth;
    return Depth == MAXULONG ? 0 : Recurse(Depth + 1) + Buffer[Depth % sizeof(Buffer)];
}

static
VOID
RunChild(
    _In_ PCSTR Path,
    _In_ PCSTR Action,
    _In_opt_ PCSTR Next)
{
    DWORD Result = 0;

    SetUnhandledExceptionFilter(NULL);
    if (!strcmp(Action, "through"))
        Result = RunProgram(Next && !strcmp(Next, "broken") ? "broken.exe" : Path, Next, 0);
    else if (!strcmp(Action, "access"))
        *(volatile ULONG *)16 = 1;
    else if (!strcmp(Action, "fastfail"))
        __fastfail(FAST_FAIL_FATAL_APP_EXIT);
    else if (!strcmp(Action, "stack"))
        Result = Recurse(0);
    else if (!strcmp(Action, "raise"))
        RaiseException(0xE0001234, 0, 0, NULL);
    TerminateProcess(GetCurrentProcess(), Result);
}

static
ULONG
FileOffset(
    _In_ PIMAGE_NT_HEADERS Headers,
    _In_ ULONG Rva)
{
    PIMAGE_SECTION_HEADER Section = IMAGE_FIRST_SECTION(Headers);
    ULONG Index;

    for (Index = 0; Index < Headers->FileHeader.NumberOfSections; Index++)
    {
        if (Rva >= Section[Index].VirtualAddress && Rva - Section[Index].VirtualAddress < Section[Index].SizeOfRawData)
            return Rva - Section[Index].VirtualAddress + Section[Index].PointerToRawData;
    }
    return 0;
}

/* Copies this program and changes the name of the first DLL it imports from, or of the first function */
static
BOOL
MakeBrokenProgram(
    _In_ PCSTR Path,
    _In_ BOOL Function)
{
    PUCHAR Image = (PUCHAR)GetModuleHandleW(NULL);
    PIMAGE_NT_HEADERS Headers = RtlImageNtHeader(Image);
    PIMAGE_IMPORT_DESCRIPTOR Import;
    PIMAGE_THUNK_DATA Thunk;
    ULONG Rva;
    DWORD Written = 0;
    HANDLE File;

    Import = (PIMAGE_IMPORT_DESCRIPTOR)(Image + Headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    Rva = Import->Name;
    if (Function)
    {
        Thunk = (PIMAGE_THUNK_DATA)(Image + Import->OriginalFirstThunk);
        while (IMAGE_SNAP_BY_ORDINAL(Thunk->u1.Ordinal))
            Thunk++;
        Rva = (ULONG)Thunk->u1.AddressOfData + FIELD_OFFSET(IMAGE_IMPORT_BY_NAME, Name);
    }
    if (!CopyFileA(Path, "broken.exe", FALSE))
        return FALSE;
    File = CreateFileA("broken.exe", GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    SetFilePointer(File, FileOffset(Headers, Rva), NULL, FILE_BEGIN);
    WriteFile(File, "~", 1, &Written, NULL);
    CloseHandle(File);
    return Written == 1;
}

START_TEST(InheritedErrorMode)
{
    static const struct
    {
        PCSTR Action;
        DWORD ExitCode;
    } Ends[] =
    {
        { "access", STATUS_ACCESS_VIOLATION },
        { "fastfail", STATUS_STACK_BUFFER_OVERRUN },
        { "stack", STATUS_STACK_OVERFLOW },
        { "raise", 0xE0001234 },
    };
    CHAR Path[MAX_PATH], Folder[MAX_PATH], OldFolder[MAX_PATH], Arguments[64];
    UINT OldMode;
    ULONG Index;
    DWORD Result;
    char **Args;
    int Count;

    GetModuleFileNameA(NULL, Path, ARRAYSIZE(Path));
    Count = winetest_get_mainargs(&Args);
    if (Count > 2)
    {
        RunChild(Path, Args[2], Count > 3 ? Args[3] : NULL);
        return;
    }

    GetCurrentDirectoryA(ARRAYSIZE(OldFolder), OldFolder);
    GetTempPathA(ARRAYSIZE(Folder), Folder);
    ok(SetCurrentDirectoryA(Folder), "error %lu\n", GetLastError());
    OldMode = SetErrorMode(QUIET_MODE);

    Result = ModeAtStart(Path, 0);
    ok(Result == QUIET_MODE, "The child has mode %#lx\n", Result);
    Result = ModeAtStart(Path, CREATE_DEFAULT_ERROR_MODE);
    ok(Result == 0, "The child with the default mode has mode %#lx\n", Result);

    for (Index = 0; Index < ARRAYSIZE(Ends); Index++)
    {
        StringCchPrintfA(Arguments, ARRAYSIZE(Arguments), "through %s", Ends[Index].Action);
        Result = RunProgram(Path, Arguments, 0);
        ok(Result == Ends[Index].ExitCode, "%s ended with %#lx\n", Ends[Index].Action, Result);
    }

    ok(MakeBrokenProgram(Path, FALSE), "error %lu\n", GetLastError());
    Result = RunProgram(Path, "through broken", 0);
    ok(Result == STATUS_DLL_NOT_FOUND, "A missing DLL ended the program with %#lx\n", Result);
    ok(MakeBrokenProgram(Path, TRUE), "error %lu\n", GetLastError());
    Result = RunProgram(Path, "through broken", 0);
    ok(Result == STATUS_ENTRYPOINT_NOT_FOUND, "A missing function ended the program with %#lx\n", Result);

    DeleteFileA("broken.exe");
    SetErrorMode(OldMode);
    SetCurrentDirectoryA(OldFolder);
}
