/*
 * PROJECT:     LiberNT Unix tools
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Run the busybox applet this program is named after; as a shell, put the Unix tools first in PATH
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <windef.h>
#include <winbase.h>
#include <winnls.h>
#include <wincon.h>

#define COMMAND_LENGTH 32768

static DECLSPEC_NORETURN VOID Fail(PCSTR Text)
{
    DWORD Written;

    WriteFile(GetStdHandle(STD_ERROR_HANDLE), Text, lstrlenA(Text), &Written, NULL);
    ExitProcess(127);
}

static PCWSTR SkipProgram(PCWSTR Command)
{
    BOOL Quoted = FALSE;

    for (; *Command && (Quoted || (*Command != L' ' && *Command != L'\t')); Command++)
    {
        if (*Command == L'"')
            Quoted = !Quoted;
    }
    return Command;
}

static BOOL IsShell(PCWSTR Name)
{
    return !lstrcmpiW(Name, L"sh") || !lstrcmpiW(Name, L"ash") || !lstrcmpiW(Name, L"bash");
}

static VOID PutFirstInPath(PCWSTR Folder)
{
    DWORD Length = GetEnvironmentVariableW(L"PATH", NULL, 0), FolderLength = lstrlenW(Folder);
    PWSTR Path = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (FolderLength + Length + 2) * sizeof(WCHAR));
    PWSTR Old;

    if (!Path)
        return;
    lstrcpyW(Path, Folder);
    Old = Path + FolderLength;
    if (Length)
    {
        *Old++ = L';';
        GetEnvironmentVariableW(L"PATH", Old, Length);
        if (CompareStringOrdinal(Old, min(FolderLength, (DWORD)lstrlenW(Old)), Folder, FolderLength, TRUE) == CSTR_EQUAL &&
            (!Old[FolderLength] || Old[FolderLength] == L';'))
        {
            return;
        }
    }
    SetEnvironmentVariableW(L"PATH", Path);
}

static BOOL WINAPI LeaveBreakToTool(DWORD Event)
{
    return Event == CTRL_C_EVENT || Event == CTRL_BREAK_EVENT;
}

static HANDLE CreateToolJob(VOID)
{
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION Limits;
    HANDLE Job = CreateJobObjectW(NULL, NULL);

    ZeroMemory(&Limits, sizeof(Limits));
    Limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK;
    if (Job)
        SetInformationJobObject(Job, JobObjectExtendedLimitInformation, &Limits, sizeof(Limits));
    return Job;
}

VOID WINAPI LauncherEntry(VOID)
{
    static WCHAR Program[MAX_PATH], Folder[MAX_PATH], Name[MAX_PATH], Command[COMMAND_LENGTH];
    PCWSTR Arguments = SkipProgram(GetCommandLineW());
    PROCESS_INFORMATION Process;
    STARTUPINFOW Startup;
    DWORD Length, ExitCode = 127;
    PWSTR Slash, Dot;
    HANDLE Job;

    Length = GetModuleFileNameW(NULL, Folder, MAX_PATH);
    Slash = Folder + Length;
    while (Slash > Folder && *Slash != L'\\')
        Slash--;
    if (!Length || Length >= MAX_PATH || Slash == Folder)
        Fail("unix tools: cannot find the folder of this program\r\n");
    lstrcpyW(Name, Slash + 1);
    *Slash = UNICODE_NULL;
    for (Dot = Name + lstrlenW(Name); Dot > Name; Dot--)
    {
        if (*Dot == L'.')
        {
            *Dot = UNICODE_NULL;
            break;
        }
    }

    if (Slash - Folder + sizeof("\\busybox.exe") > MAX_PATH)
        Fail("unix tools: the folder name is too long\r\n");
    lstrcpyW(Program, Folder);
    lstrcatW(Program, L"\\busybox.exe");
    if (lstrlenW(Program) + lstrlenW(Name) + lstrlenW(Arguments) + 4 > COMMAND_LENGTH)
        Fail("unix tools: the command line is too long\r\n");
    lstrcpyW(Command, L"\"");
    lstrcatW(Command, Program);
    lstrcatW(Command, L"\" ");
    lstrcatW(Command, Name);
    lstrcatW(Command, Arguments);

    if (IsShell(Name))
        PutFirstInPath(Folder);

    SetConsoleCtrlHandler(LeaveBreakToTool, TRUE);
    GetStartupInfoW(&Startup);
    Startup.dwFlags &= ~STARTF_USEHOTKEY;
    Job = CreateToolJob();
    if (!CreateProcessW(Program, Command, NULL, NULL, TRUE, CREATE_SUSPENDED, NULL, NULL, &Startup, &Process))
        Fail("unix tools: cannot start busybox.exe\r\n");
    if (Job)
        AssignProcessToJobObject(Job, Process.hProcess);
    ResumeThread(Process.hThread);
    WaitForSingleObject(Process.hProcess, INFINITE);
    GetExitCodeProcess(Process.hProcess, &ExitCode);
    ExitProcess(ExitCode);
}
