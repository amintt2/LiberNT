/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the code page that a program asks for in its manifest
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include "manifestcodepage/names.h"

static UINT
SystemLocaleCodePage(LCTYPE Type)
{
    WCHAR Text[8];

    if (!GetLocaleInfoW(LOCALE_SYSTEM_DEFAULT, Type, Text, RTL_NUMBER_OF(Text)))
        return 0;
    return wcstoul(Text, NULL, 10);
}

static void
GetLegacyCodePages(UINT *Ansi, UINT *Oem)
{
    *Ansi = GetACP();
    *Oem = GetOEMCP();
    if (*Ansi != CP_UTF8)
        return;

    *Ansi = SystemLocaleCodePage(LOCALE_IDEFAULTANSICODEPAGE);
    *Oem = SystemLocaleCodePage(LOCALE_IDEFAULTCODEPAGE);
    if (*Ansi == CP_ACP || *Ansi == CP_UTF8 || *Oem == CP_ACP || *Oem == CP_OEMCP || *Oem == CP_UTF8)
    {
        *Ansi = 1252;
        *Oem = 437;
    }
}

static BOOL
CreatePrivateDirectory(PWSTR Directory, SIZE_T Count)
{
    WCHAR Temp[MAX_PATH];
    LARGE_INTEGER Time;
    DWORD Length = GetTempPathW(RTL_NUMBER_OF(Temp), Temp);

    QueryPerformanceCounter(&Time);
    return Length != 0 && Length < RTL_NUMBER_OF(Temp) &&
           SUCCEEDED(StringCchPrintfW(Directory, Count, L"%lscodepage_%lx_%I64x", Temp, GetCurrentProcessId(), Time.QuadPart)) &&
           CreateDirectoryW(Directory, NULL);
}

static void
DeletePrivateDirectory(PCWSTR Directory)
{
    WCHAR Pattern[MAX_PATH], File[MAX_PATH];
    WIN32_FIND_DATAW Data;
    HANDLE Find;

    StringCchPrintfW(Pattern, RTL_NUMBER_OF(Pattern), L"%ls\\*", Directory);
    Find = FindFirstFileW(Pattern, &Data);
    if (Find != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (!(Data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                SUCCEEDED(StringCchPrintfW(File, RTL_NUMBER_OF(File), L"%ls\\%ls", Directory, Data.cFileName)))
            {
                DeleteFileW(File);
            }
        } while (FindNextFileW(Find, &Data));
        FindClose(Find);
    }
    ok(RemoveDirectoryW(Directory), "%ls: error %lu\n", Directory, GetLastError());
}

static void
CheckChild(PCWSTR Program, UINT CodePage, UINT OemCodePage)
{
    static const PCSTR Checks[] =
    {
        "the child did not start its checks", "GetACP or GetOEMCP", "NlsAnsiCodePage", "argv", "GetCommandLineA",
        "GetEnvironmentVariableA", "MultiByteToWideChar(CP_ACP)", "fopen", "DeleteFileA", "RtlUnicodeStringToOemSize",
        "RtlUnicodeStringToOemString", "RtlOemStringToUnicodeSize", "RtlOemStringToUnicodeString"
    };
    static WCHAR OldVariable[32767];
    WCHAR Path[MAX_PATH], Command[MAX_PATH + 64], Directory[MAX_PATH], *Name;
    PCWSTR FileName = CODE_PAGE_NAME_FOR(CodePage);
    STARTUPINFOW Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    DWORD ExitCode, Length, i;
    BOOL Started, HadVariable;

    Length = GetModuleFileNameW(NULL, Path, RTL_NUMBER_OF(Path));
    Name = (Length != 0 && Length < RTL_NUMBER_OF(Path)) ? wcsrchr(Path, L'\\') : NULL;
    if (!Name || FAILED(StringCchCopyW(Name + 1, RTL_NUMBER_OF(Path) - (Name + 1 - Path), Program)) ||
        FAILED(StringCchPrintfW(Command, RTL_NUMBER_OF(Command), L"\"%ls\" %u %u \"%ls\"", Path, CodePage,
                                OemCodePage, FileName)) ||
        !CreatePrivateDirectory(Directory, RTL_NUMBER_OF(Directory)))
    {
        ok(FALSE, "%ls: could not prepare the child\n", Program);
        return;
    }

    Length = GetEnvironmentVariableW(L"CODE_PAGE_NAME", OldVariable, RTL_NUMBER_OF(OldVariable));
    HadVariable = Length != 0 && Length < RTL_NUMBER_OF(OldVariable);
    SetEnvironmentVariableW(L"CODE_PAGE_NAME", FileName);
    Started = CreateProcessW(Path, Command, NULL, NULL, FALSE, 0, NULL, Directory, &Startup, &Process);
    ok(Started, "%ls: error %lu\n", Program, GetLastError());
    SetEnvironmentVariableW(L"CODE_PAGE_NAME", HadVariable ? OldVariable : NULL);
    if (!Started)
    {
        DeletePrivateDirectory(Directory);
        return;
    }

    CloseHandle(Process.hThread);
    ok(WaitForSingleObject(Process.hProcess, INFINITE) == WAIT_OBJECT_0, "%ls: the wait failed\n", Program);
    ok(GetExitCodeProcess(Process.hProcess, &ExitCode), "%ls: error %lu\n", Program, GetLastError());
    CloseHandle(Process.hProcess);
    DeletePrivateDirectory(Directory);
    ok(!(ExitCode >> RTL_NUMBER_OF(Checks)), "%ls: ended with %#lx\n", Program, ExitCode);
    for (i = 0; i < RTL_NUMBER_OF(Checks); i++)
        ok(!(ExitCode & (1u << i)), "%ls: %s does not use code pages %u and %u\n", Program, Checks[i], CodePage, OemCodePage);
}

START_TEST(ManifestCodePage)
{
    UINT Ansi = GetACP(), Oem = GetOEMCP(), LegacyAnsi, LegacyOem;

    GetLegacyCodePages(&LegacyAnsi, &LegacyOem);
    CheckChild(L"kernel32_codepage_utf8.exe", CP_UTF8, CP_UTF8);
    CheckChild(L"kernel32_codepage_japanese.exe", 932, 932);
    CheckChild(L"kernel32_codepage_legacy.exe", LegacyAnsi, LegacyOem);
    CheckChild(L"kernel32_codepage_invalid.exe", Ansi, Oem);
    CheckChild(L"kernel32_codepage_longest.exe", Ansi, Oem);
    CheckChild(L"kernel32_codepage_absent.exe", Ansi, Oem);
    ok(GetACP() == Ansi && GetOEMCP() == Oem, "the children changed the code pages to %u and %u\n", GetACP(), GetOEMCP());
}
