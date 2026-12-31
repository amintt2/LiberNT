/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Long paths need both the manifest and the LongPathsEnabled value
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include "precomp.h"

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
    StringCchPrintfW(CommandLine, RTL_NUMBER_OF(CommandLine), L"\"%s\" \"%s\"", Program, Root);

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

START_TEST(LongPathAware)
{
    WCHAR Temp[MAX_PATH], Root[MAX_PATH];
    DWORD Old, Value, Size = sizeof(Old), Type, Result;
    BOOL Existed;
    LONG Error;
    HKEY Key;

    if (!GetTempPathW(RTL_NUMBER_OF(Temp), Temp))
    {
        skip("No temporary directory\n");
        return;
    }
    StringCchPrintfW(Root, RTL_NUMBER_OF(Root), L"%slongpath%lu", Temp, GetCurrentProcessId());

    Error = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\FileSystem", 0,
                          KEY_QUERY_VALUE | KEY_SET_VALUE, &Key);
    if (Error != ERROR_SUCCESS)
    {
        skip("The FileSystem key cannot be written: %ld\n", Error);
        return;
    }
    Error = RegQueryValueExW(Key, L"LongPathsEnabled", NULL, &Type, (PBYTE)&Old, &Size);
    Existed = Error == ERROR_SUCCESS;
    if ((!Existed && Error != ERROR_FILE_NOT_FOUND) || (Existed && Type != REG_DWORD))
    {
        skip("LongPathsEnabled is not a number: %ld\n", Error);
        RegCloseKey(Key);
        return;
    }
    if (!CreateDirectoryW(Root, NULL))
    {
        skip("CreateDirectoryW failed with %lu\n", GetLastError());
        RegCloseKey(Key);
        return;
    }

    for (Value = 0; Value <= 1; Value++)
    {
        Error = RegSetValueExW(Key, L"LongPathsEnabled", 0, REG_DWORD, (PBYTE)&Value, sizeof(Value));
        ok(Error == ERROR_SUCCESS, "RegSetValueExW(%lu) failed with %ld\n", Value, Error);

        Result = RunChild(Root);
        ok(Result == (Value ? 0 : LONG_PATH_REFUSED), "With the manifest and the value %lu: %#lx\n", Value, Result);
        Result = UseLongPaths(Root);
        ok(Result == LONG_PATH_REFUSED, "Without the manifest and with the value %lu: %#lx\n", Value, Result);
    }
    RegDeleteValueW(Key, L"LongPathsEnabled");
    Result = RunChild(Root);
    ok(Result == LONG_PATH_REFUSED, "With the manifest and no value: %#lx\n", Result);

    if (Existed)
    {
        Error = RegSetValueExW(Key, L"LongPathsEnabled", 0, REG_DWORD, (PBYTE)&Old, sizeof(Old));
        ok(Error == ERROR_SUCCESS, "LongPathsEnabled was not restored: %ld\n", Error);
    }
    RegCloseKey(Key);
    ok(RemoveDirectoryW(Root), "RemoveDirectoryW failed with %lu\n", GetLastError());
}
