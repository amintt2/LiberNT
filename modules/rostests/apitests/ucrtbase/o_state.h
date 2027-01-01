/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A directory, variables and child processes that a CRT test does not share with anything else
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <stdio.h>
#include <wchar.h>
#include <winuser.h>

typedef struct _TEST_DIRECTORY { WCHAR Old[MAX_PATH], Path[MAX_PATH]; } TEST_DIRECTORY;

/* A new directory becomes the current one. A test may not write files when this fails. */
static __inline BOOL EnterDirectory(TEST_DIRECTORY *Directory)
{
    WCHAR Temporary[MAX_PATH];
    unsigned int i;
    BOOL Made = FALSE;

    if (GetCurrentDirectoryW(MAX_PATH, Directory->Old) && GetTempPathW(MAX_PATH - 32, Temporary))
    {
        for (i = 0; i < 100 && !Made; i++)
        {
            swprintf(Directory->Path, MAX_PATH, L"%lso_%lx_%x", Temporary, GetCurrentProcessId(), i);
            Made = CreateDirectoryW(Directory->Path, NULL);
        }
    }
    if (Made && !SetCurrentDirectoryW(Directory->Path))
    {
        RemoveDirectoryW(Directory->Path);
        Made = FALSE;
    }
    ok(Made, "No directory for the files, error %lu\n", GetLastError());
    return Made;
}

static __inline void LeaveDirectory(TEST_DIRECTORY *Directory)
{
    WCHAR Name[2 * MAX_PATH];
    WIN32_FIND_DATAW Data;
    HANDLE Find;

    /* The test may have left another directory as the current one, so only full names are safe to delete */
    SetCurrentDirectoryW(Directory->Old);
    swprintf(Name, ARRAYSIZE(Name), L"%ls\\*", Directory->Path);
    Find = FindFirstFileW(Name, &Data);
    if (Find != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (!(Data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            {
                swprintf(Name, ARRAYSIZE(Name), L"%ls\\%ls", Directory->Path, Data.cFileName);
                SetFileAttributesW(Name, FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(Name);
            }
        } while (FindNextFileW(Find, &Data));
        FindClose(Find);
    }
    ok(RemoveDirectoryW(Directory->Path), "Cannot remove the directory, error %lu\n", GetLastError());
}

static __inline wchar_t *SaveVariable(const wchar_t *Variable)
{
    wchar_t *Value = NULL;

    _wdupenv_s(&Value, NULL, Variable);
    return Value;
}

static __inline void RestoreVariable(const wchar_t *Variable, wchar_t *Value)
{
    _wputenv_s(Variable, Value ? Value : L"");
    free(Value);
}

/* Runs the test again with the argument "child", with a time limit for it and all processes it starts */
static __inline void RunInChild(const char *Test, DWORD Flags, DWORD Seconds)
{
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION Limits = { 0 };
    STARTUPINFOA Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    char Path[MAX_PATH], CommandLine[MAX_PATH + 40];
    HANDLE Job = CreateJobObjectW(NULL, NULL);
    BOOL Ret;

    Limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    Ret = Job && SetInformationJobObject(Job, JobObjectExtendedLimitInformation, &Limits, sizeof(Limits));
    ok(Ret, "No job, error %lu\n", GetLastError());
    if (!Ret)
        return;
    GetModuleFileNameA(NULL, Path, MAX_PATH);
    sprintf(CommandLine, "\"%s\" %s child", Path, Test);
    Startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    Startup.wShowWindow = SW_HIDE;
    Startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    Startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    Startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    Ret = CreateProcessA(Path, CommandLine, NULL, NULL, TRUE, CREATE_SUSPENDED | Flags, NULL, NULL, &Startup, &Process);
    ok(Ret, "Cannot start the child, error %lu\n", GetLastError());
    if (Ret)
    {
        Ret = AssignProcessToJobObject(Job, Process.hProcess);
        ok(Ret, "Cannot limit the child, error %lu\n", GetLastError());
        if (Ret)
            ResumeThread(Process.hThread);
        else
            TerminateProcess(Process.hProcess, 1);
        if (WaitForSingleObject(Process.hProcess, Seconds * 1000) != WAIT_OBJECT_0)
        {
            ok(FALSE, "The child did not end in %lu seconds\n", Seconds);
            TerminateJobObject(Job, 1);
        }
        wait_child_process(Process.hProcess);
        CloseHandle(Process.hThread);
        CloseHandle(Process.hProcess);
    }
    CloseHandle(Job);
}
