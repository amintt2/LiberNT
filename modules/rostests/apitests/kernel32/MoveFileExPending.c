/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     No operation for the next start is lost when several processes add one at the same time
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#include <ndk/obfuncs.h>
#include <disposable.h>

#define WRITERS 4
#define ENTRIES 50

static const WCHAR KeyName[] = L"SYSTEM\\CurrentControlSet\\Control\\Session Manager";
static const WCHAR ValueName[] = L"PendingFileRenameOperations";

/* The files do not exist, so an entry that stays behind does nothing at the next start */
static BOOL
AddEntry(PCWSTR Name, ULONG Writer, ULONG Entry)
{
    WCHAR Path[MAX_PATH];

    StringCchPrintfW(Path, _countof(Path), L"C:\\%ls-%lu-%lu", Name, Writer, Entry);
    return MoveFileExW(Path, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
}

static void
RunWriter(ULONG Writer, PCSTR NameA)
{
    WCHAR Name[64], Text[96];
    HANDLE Start, Ready;
    ULONG i;

    MultiByteToWideChar(CP_ACP, 0, NameA, -1, Name, _countof(Name));
    StringCchPrintfW(Text, _countof(Text), L"%ls-start", Name);
    Start = OpenEventW(SYNCHRONIZE, FALSE, Text);
    StringCchPrintfW(Text, _countof(Text), L"%ls-ready", Name);
    Ready = OpenSemaphoreW(SEMAPHORE_MODIFY_STATE, FALSE, Text);
    ok(Start && Ready, "The events cannot be opened, error %lu\n", GetLastError());
    if (!Start || !Ready)
        return;
    ReleaseSemaphore(Ready, 1, NULL);
    ok_int(WaitForSingleObject(Start, 60000), WAIT_OBJECT_0);
    for (i = 0; i < ENTRIES; i++)
        ok(AddEntry(Name, Writer, i), "Entry %lu of writer %lu: error %lu\n", i, Writer, GetLastError());
    CloseHandle(Start);
    CloseHandle(Ready);
}

/* Returns the list with two terminators behind it, or NULL when there is none */
static PWSTR
ReadList(HKEY Key, PDWORD Size, LSTATUS *Error)
{
    PWSTR List;

    *Size = 0;
    *Error = RegQueryValueExW(Key, ValueName, NULL, NULL, NULL, Size);
    if (*Error)
        return NULL;
    List = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, *Size + 2 * sizeof(WCHAR));
    if (!List)
        *Error = ERROR_OUTOFMEMORY;
    else
        *Error = RegQueryValueExW(Key, ValueName, NULL, NULL, (PBYTE)List, Size);
    return List;
}

/* The list has pairs of names, and the second one of a deletion is empty */
static ULONG
CountEntries(HKEY Key, PCWSTR Name)
{
    PWSTR List, Entry;
    LSTATUS Error;
    ULONG Count = 0;
    DWORD Size;

    List = ReadList(Key, &Size, &Error);
    ok_int(Error, ERROR_SUCCESS);
    if (!List)
        return 0;
    for (Entry = List; Entry < List + Size / sizeof(WCHAR); Entry += wcslen(Entry) + 1)
    {
        if (wcsstr(Entry, Name))
            Count++;
    }
    HeapFree(GetProcessHeap(), 0, List);
    return Count;
}

static void
TestWriters(HKEY Key, PCWSTR Name)
{
    PROCESS_INFORMATION Process[WRITERS];
    STARTUPINFOW Startup = {sizeof(Startup)};
    WCHAR Text[96], Program[MAX_PATH], Command[MAX_PATH + 128];
    HANDLE Start, Ready;
    BOOL Running = TRUE;
    ULONG i, Started;
    DWORD Code;

    StringCchPrintfW(Text, _countof(Text), L"%ls-start", Name);
    Start = CreateEventW(NULL, TRUE, FALSE, Text);
    StringCchPrintfW(Text, _countof(Text), L"%ls-ready", Name);
    Ready = CreateSemaphoreW(NULL, 0, WRITERS, Text);
    ok(Start && Ready, "Cannot create the events, error %lu\n", GetLastError());
    GetModuleFileNameW(NULL, Program, _countof(Program));
    for (Started = 0; Started < WRITERS; Started++)
    {
        StringCchPrintfW(Command, _countof(Command), L"\"%ls\" MoveFileExPending writer %lu %ls", Program, Started, Name);
        if (!CreateProcessW(Program, Command, NULL, NULL, FALSE, 0, NULL, NULL, &Startup, &Process[Started]))
        {
            ok(FALSE, "Writer %lu was not started, error %lu\n", Started, GetLastError());
            Running = FALSE;
            break;
        }
    }
    for (i = 0; Running && i < WRITERS; i++)
        Running = WaitForSingleObject(Ready, 60000) == WAIT_OBJECT_0;
    ok(Running, "The writers are not ready\n");
    SetEvent(Start);
    for (i = 0; i < Started; i++)
    {
        if (WaitForSingleObject(Process[i].hProcess, 120000) != WAIT_OBJECT_0)
        {
            ok(FALSE, "Writer %lu does not end\n", i);
            TerminateProcess(Process[i].hProcess, 1);
            WaitForSingleObject(Process[i].hProcess, 10000);
        }
        ok(GetExitCodeProcess(Process[i].hProcess, &Code) && Code == 0, "Writer %lu has failed\n", i);
        CloseHandle(Process[i].hProcess);
        CloseHandle(Process[i].hThread);
    }
    if (Running)
        ok_int(CountEntries(Key, Name), WRITERS * ENTRIES);
    CloseHandle(Start);
    CloseHandle(Ready);
}

static DWORD WINAPI
AddThread(PVOID Name)
{
    return AddEntry(Name, WRITERS, 0) ? ERROR_SUCCESS : GetLastError();
}

static DWORD WINAPI
OwnerThread(PVOID Lock)
{
    return WaitForSingleObject(Lock, 0);
}

/* A change waits for the owner of the lock, and goes on when the owner has ended without releasing it */
static void
TestLock(PCWSTR Name)
{
    UNICODE_STRING LockName = RTL_CONSTANT_STRING(L"\\KernelObjects\\LiberNTPendingFileRenames");
    OBJECT_ATTRIBUTES Attributes;
    HANDLE Lock, Thread;
    NTSTATUS Status;
    DWORD Result;

    InitializeObjectAttributes(&Attributes, &LockName, OBJ_CASE_INSENSITIVE | OBJ_OPENIF, NULL, NULL);
    Status = NtCreateMutant(&Lock, MUTANT_ALL_ACCESS, &Attributes, TRUE);
    ok(NT_SUCCESS(Status), "NtCreateMutant returned %#lx\n", Status);
    if (!NT_SUCCESS(Status))
        return;
    Thread = CreateThread(NULL, 0, AddThread, (PVOID)Name, 0, NULL);
    ok(Thread != NULL, "Cannot create the thread, error %lu\n", GetLastError());
    if (Thread)
    {
        ok_int(WaitForSingleObject(Thread, 500), WAIT_TIMEOUT);
        NtReleaseMutant(Lock, NULL);
        ok_int(WaitForSingleObject(Thread, 10000), WAIT_OBJECT_0);
        ok(GetExitCodeThread(Thread, &Result) && Result == ERROR_SUCCESS, "The change returned %lu\n", Result);
        CloseHandle(Thread);
    }
    Thread = CreateThread(NULL, 0, OwnerThread, Lock, 0, NULL);
    ok(Thread != NULL, "Cannot create the thread, error %lu\n", GetLastError());
    if (Thread)
    {
        ok_int(WaitForSingleObject(Thread, 10000), WAIT_OBJECT_0);
        ok(GetExitCodeThread(Thread, &Result) && Result == WAIT_OBJECT_0, "The lock was not taken, %lu\n", Result);
        CloseHandle(Thread);
        ok(AddEntry(Name, WRITERS, 1), "The change after an ended owner failed, error %lu\n", GetLastError());
    }
    NtClose(Lock);
}

START_TEST(MoveFileExPending)
{
    WCHAR Name[64];
    LSTATUS Error;
    PWSTR Before;
    DWORD Size;
    PSTR *Arguments;
    HKEY Key;

    if (winetest_get_mainargs(&Arguments) >= 5 && !strcmp(Arguments[2], "writer"))
    {
        RunWriter(strtoul(Arguments[3], NULL, 10), Arguments[4]);
        return;
    }
    /* The list is put back at the end, and an operation that somebody else adds in the meantime would be lost */
    if (!IsDisposableMachine())
        return;
    Error = RegOpenKeyExW(HKEY_LOCAL_MACHINE, KeyName, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &Key);
    if (Error)
    {
        skip("The list cannot be changed, error %ld\n", Error);
        return;
    }
    Before = ReadList(Key, &Size, &Error);
    if (Error && Error != ERROR_FILE_NOT_FOUND)
    {
        skip("The list cannot be read, error %ld\n", Error);
        RegCloseKey(Key);
        return;
    }

    StringCchPrintfW(Name, _countof(Name), L"libernt-pending-%lx-%lx", GetCurrentProcessId(), GetTickCount());
    TestWriters(Key, Name);
    /* The name of the lock is LiberNT's own */
    if (is_reactos())
        TestLock(Name);

    if (Before)
        ok_int(RegSetValueExW(Key, ValueName, 0, REG_MULTI_SZ, (PBYTE)Before, Size), ERROR_SUCCESS);
    else
        RegDeleteValueW(Key, ValueName);
    if (Before)
        HeapFree(GetProcessHeap(), 0, Before);
    RegCloseKey(Key);
}
