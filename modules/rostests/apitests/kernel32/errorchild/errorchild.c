/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Program that crashes, or starts another program, and never touches its error mode or exception filter
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <windows.h>
#include <string.h>
#include <strsafe.h>

static
DECLSPEC_NOINLINE
ULONG
Recurse(
    _In_ ULONG Depth)
{
    volatile UCHAR Buffer[1024];

    Buffer[Depth % sizeof(Buffer)] = (UCHAR)Depth;
    return Depth == MAXDWORD ? 0 : Recurse(Depth + 1) + Buffer[Depth % sizeof(Buffer)];
}

/* The test ends the whole job if the other program does not end */
static
DWORD
RunAnother(
    _In_ PCSTR Path,
    _In_ PCSTR Action)
{
    STARTUPINFOA Startup = { sizeof(Startup) };
    CHAR CommandLine[MAX_PATH * 2];
    PROCESS_INFORMATION Process;
    DWORD ExitCode = 0;

    StringCchPrintfA(CommandLine, ARRAYSIZE(CommandLine), "\"%s\" %s", Path, Action);
    if (!CreateProcessA(NULL, CommandLine, NULL, NULL, FALSE, 0, NULL, NULL, &Startup, &Process))
        return GetLastError();
    WaitForSingleObject(Process.hProcess, INFINITE);
    GetExitCodeProcess(Process.hProcess, &ExitCode);
    CloseHandle(Process.hThread);
    CloseHandle(Process.hProcess);
    return ExitCode;
}

int
main(
    int argc,
    char **argv)
{
    if (argc == 4 && !strcmp(argv[1], "run"))
        return (int)RunAnother(argv[2], argv[3]);
    if (argc != 2)
        return 1;

    if (!strcmp(argv[1], "access"))
        *(volatile ULONG *)16 = 1;
    else if (!strcmp(argv[1], "fastfail"))
        __fastfail(FAST_FAIL_FATAL_APP_EXIT);
    else if (!strcmp(argv[1], "stack"))
        return (int)Recurse(0);
    else if (!strcmp(argv[1], "raise"))
        RaiseException(0xE0001234, 0, 0, NULL);
    else if (!strcmp(argv[1], "exit"))
        return 77;
    return 2;
}
