/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the code page that a program asks for in its manifest
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include "manifestcodepage/names.h"

static void
CheckChild(PCWSTR Program, UINT CodePage)
{
    static const PCSTR Checks[] =
    {
        "the child did not start its checks", "GetACP or GetOEMCP", "NlsAnsiCodePage", "argv", "GetCommandLineA",
        "GetEnvironmentVariableA", "MultiByteToWideChar(CP_ACP)", "fopen", "DeleteFileA", "RtlUnicodeStringToOemSize",
        "RtlUnicodeStringToOemString", "RtlOemStringToUnicodeSize", "RtlOemStringToUnicodeString"
    };
    WCHAR Path[MAX_PATH], Command[MAX_PATH + 64], Directory[MAX_PATH], *Name;
    STARTUPINFOW Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    DWORD ExitCode, Length, i;
    BOOL Started;

    Length = GetModuleFileNameW(NULL, Path, RTL_NUMBER_OF(Path));
    Name = (Length != 0 && Length < RTL_NUMBER_OF(Path)) ? wcsrchr(Path, L'\\') : NULL;
    if (!Name || FAILED(StringCchCopyW(Name + 1, RTL_NUMBER_OF(Path) - (Name + 1 - Path), Program)) ||
        FAILED(StringCchPrintfW(Command, RTL_NUMBER_OF(Command), L"\"%s\" %u \"%s\"", Path, CodePage, CODE_PAGE_FILE_NAME)) ||
        !GetTempPathW(RTL_NUMBER_OF(Directory), Directory))
    {
        ok(FALSE, "%ls: could not prepare the child\n", Program);
        return;
    }

    SetEnvironmentVariableW(L"CODE_PAGE_NAME", CODE_PAGE_FILE_NAME);
    Started = CreateProcessW(Path, Command, NULL, NULL, FALSE, 0, NULL, Directory, &Startup, &Process);
    SetEnvironmentVariableW(L"CODE_PAGE_NAME", NULL);
    ok(Started, "%ls: error %lu\n", Program, GetLastError());
    if (!Started)
        return;

    CloseHandle(Process.hThread);
    ok(WaitForSingleObject(Process.hProcess, INFINITE) == WAIT_OBJECT_0, "%ls: the wait failed\n", Program);
    ok(GetExitCodeProcess(Process.hProcess, &ExitCode), "%ls: error %lu\n", Program, GetLastError());
    CloseHandle(Process.hProcess);
    ok(!(ExitCode >> RTL_NUMBER_OF(Checks)), "%ls: ended with %#lx\n", Program, ExitCode);
    for (i = 0; i < RTL_NUMBER_OF(Checks); i++)
        ok(!(ExitCode & (1u << i)), "%ls: %s does not use code page %u\n", Program, Checks[i], CodePage);
}

START_TEST(ManifestCodePage)
{
    UINT Ansi = GetACP(), Oem = GetOEMCP();

    CheckChild(L"kernel32_codepage_utf8.exe", CP_UTF8);
    CheckChild(L"kernel32_codepage_japanese.exe", 932);
    ok(GetACP() == Ansi && GetOEMCP() == Oem, "the children changed the code pages to %u and %u\n", GetACP(), GetOEMCP());
}
