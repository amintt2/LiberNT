/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Long paths need both the manifest and the LongPathsEnabled value
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include "precomp.h"
#include <disposable.h>

#include "longpath/longpath.h"

static
DWORD
RunChild(
    _In_ PCWSTR Root)
{
    WCHAR Program[MAX_PATH], CommandLine[2 * MAX_PATH + 8], *Name;
    STARTUPINFOW Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    DWORD Length, ExitCode = LONG_PATH_SETUP;

    Length = GetModuleFileNameW(NULL, Program, RTL_NUMBER_OF(Program));
    Name = Length && Length < RTL_NUMBER_OF(Program) ? wcsrchr(Program, L'\\') : NULL;
    if (!Name || FAILED(StringCchCopyW(Name + 1, RTL_NUMBER_OF(Program) - (Name + 1 - Program), L"kernel32_longpath.exe")))
        return ExitCode;
    if (FAILED(StringCchPrintfW(CommandLine, RTL_NUMBER_OF(CommandLine), L"\"%s\" \"%s\"", Program, Root)))
        return ExitCode;

    if (!CreateProcessW(Program, CommandLine, NULL, NULL, FALSE, 0, NULL, NULL, &Startup, &Process))
    {
        ok(FALSE, "CreateProcessW failed with %lu\n", GetLastError());
        return ExitCode;
    }
    CloseHandle(Process.hThread);
    if (WaitForSingleObject(Process.hProcess, 30000) != WAIT_OBJECT_0)
        TerminateProcess(Process.hProcess, LONG_PATH_SETUP);
    WaitForSingleObject(Process.hProcess, INFINITE);
    GetExitCodeProcess(Process.hProcess, &ExitCode);
    CloseHandle(Process.hProcess);
    return ExitCode;
}

/* A folder that is already there is neither used nor removed */
static
VOID
TestCollision(
    _In_ PCWSTR Root)
{
    WCHAR Folder[MAX_PATH + LONG_PATH_PART + 8], File[MAX_PATH + LONG_PATH_PART + 24];
    HRESULT Result;
    HANDLE Handle;
    DWORD Index, Failures;
    SIZE_T Length;

    Result = StringCchPrintfW(Folder, RTL_NUMBER_OF(Folder), L"\\\\?\\%s\\", Root);
    Length = wcslen(Folder);
    if (FAILED(Result) || Length + LONG_PATH_PART >= RTL_NUMBER_OF(Folder))
    {
        ok(FALSE, "The root is too long\n");
        return;
    }
    for (Index = 0; Index < LONG_PATH_PART; Index++)
        Folder[Length + Index] = L'd';
    Folder[Length + LONG_PATH_PART] = UNICODE_NULL;
    if (FAILED(StringCchPrintfW(File, RTL_NUMBER_OF(File), L"%s\\file.txt", Folder)) || !CreateDirectoryW(Folder, NULL))
    {
        ok(FALSE, "The folder in the way was not created: %lu\n", GetLastError());
        return;
    }
    Handle = CreateFileW(File, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    ok(Handle != INVALID_HANDLE_VALUE, "The file in the way was not created: %lu\n", GetLastError());
    if (Handle != INVALID_HANDLE_VALUE)
    {
        CloseHandle(Handle);
        Failures = UseLongPaths(Root);
        ok(Failures == LONG_PATH_SETUP, "With a folder in the way: %#lx\n", Failures);
        ok(DeleteFileW(File), "The file in the way is gone: %lu\n", GetLastError());
    }
    ok(RemoveDirectoryW(Folder), "The folder in the way is gone: %lu\n", GetLastError());
}

static
LONG
ReadLongPathsEnabled(
    _In_ HKEY Key,
    _Out_ PDWORD Value)
{
    DWORD Type, Size = sizeof(*Value);
    LONG Error = RegQueryValueExW(Key, L"LongPathsEnabled", NULL, &Type, (PBYTE)Value, &Size);

    if (Error == ERROR_SUCCESS && (Type != REG_DWORD || Size != sizeof(*Value)))
        return ERROR_INVALID_DATA;
    return Error;
}

static
BOOL
WriteLongPathsEnabled(
    _In_ HKEY Key,
    _In_opt_ const DWORD *Value)
{
    DWORD Found;
    LONG Error;

    if (!Value)
    {
        Error = RegDeleteValueW(Key, L"LongPathsEnabled");
        if (Error == ERROR_SUCCESS || Error == ERROR_FILE_NOT_FOUND)
            return ReadLongPathsEnabled(Key, &Found) == ERROR_FILE_NOT_FOUND;
        SetLastError(Error);
        return FALSE;
    }
    Error = RegSetValueExW(Key, L"LongPathsEnabled", 0, REG_DWORD, (const BYTE *)Value, sizeof(*Value));
    if (Error == ERROR_SUCCESS)
        return ReadLongPathsEnabled(Key, &Found) == ERROR_SUCCESS && Found == *Value;
    SetLastError(Error);
    return FALSE;
}

static
VOID
TestValues(
    _In_ HKEY Key,
    _In_ PCWSTR Root,
    _In_ PCWSTR LongRoot)
{
    DWORD Value, Result;

    for (Value = 0; Value <= 1; Value++)
    {
        if (!WriteLongPathsEnabled(Key, &Value))
        {
            ok(FALSE, "The value %lu was not written: %lu\n", Value, GetLastError());
            return;
        }
        Result = RunChild(Root);
        ok(Result == (Value ? 0 : LONG_PATH_REFUSED), "With the manifest and the value %lu: %#lx\n", Value, Result);
        Result = RunChild(LongRoot);
        ok(Result == (Value ? 0 : LONG_PATH_REFUSED), "With a long root and the value %lu: %#lx\n", Value, Result);
        Result = UseLongPaths(Root);
        ok(Result == LONG_PATH_REFUSED, "Without the manifest and with the value %lu: %#lx\n", Value, Result);
    }
    if (!WriteLongPathsEnabled(Key, NULL))
    {
        ok(FALSE, "The value was not deleted: %lu\n", GetLastError());
        return;
    }
    Result = RunChild(Root);
    ok(Result == LONG_PATH_REFUSED, "With the manifest and no value: %#lx\n", Result);
}

START_TEST(LongPathAware)
{
    WCHAR Temp[MAX_PATH], Root[MAX_PATH], LongRoot[MAX_PATH];
    DWORD Old, Length, Result;
    LONG Error;
    HKEY Key;

    Length = GetTempPathW(RTL_NUMBER_OF(Temp), Temp);
    if (!Length || Length >= RTL_NUMBER_OF(Temp) || Length > 190)
    {
        skip("No short temporary directory\n");
        return;
    }
    if (FAILED(StringCchPrintfW(Root, RTL_NUMBER_OF(Root), L"%slongpath%lx-%lx", Temp, GetCurrentProcessId(), GetTickCount())) ||
        FAILED(StringCchPrintfW(LongRoot, RTL_NUMBER_OF(LongRoot), L"%s\\", Root)) || !CreateDirectoryW(Root, NULL))
    {
        ok(FALSE, "No folder for the test: %lu\n", GetLastError());
        return;
    }
    for (Length = lstrlenW(LongRoot); Length < 230; Length++)
        LongRoot[Length] = L'r';
    LongRoot[Length] = UNICODE_NULL;
    if (!CreateDirectoryW(LongRoot, NULL))
    {
        ok(FALSE, "The long root was not created: %lu\n", GetLastError());
        RemoveDirectoryW(Root);
        return;
    }

    Result = UseLongPaths(Root);
    ok(Result == LONG_PATH_REFUSED, "Without the manifest: %#lx\n", Result);
    Result = UseLongPaths(LongRoot);
    ok(Result == LONG_PATH_REFUSED, "Without the manifest and with a long root: %#lx\n", Result);
    TestCollision(Root);

    if (IsDisposableMachine())
    {
        Error = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\FileSystem", 0,
                              KEY_QUERY_VALUE | KEY_SET_VALUE, &Key);
        if (Error != ERROR_SUCCESS)
        {
            skip("The FileSystem key cannot be written: %ld\n", Error);
        }
        else
        {
            Error = ReadLongPathsEnabled(Key, &Old);
            if (Error != ERROR_SUCCESS && Error != ERROR_FILE_NOT_FOUND)
            {
                skip("LongPathsEnabled is not a number: %ld\n", Error);
            }
            else
            {
                TestValues(Key, Root, LongRoot);
                ok(WriteLongPathsEnabled(Key, Error == ERROR_SUCCESS ? &Old : NULL), "LongPathsEnabled was not restored: %lu\n",
                   GetLastError());
            }
            RegCloseKey(Key);
        }
    }
    ok(RemoveDirectoryW(LongRoot), "The long root is not empty: %lu\n", GetLastError());
    ok(RemoveDirectoryW(Root), "The folder of the test is not empty: %lu\n", GetLastError());
}
