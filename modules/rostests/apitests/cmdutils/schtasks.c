/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     schtasks does what it is asked or fails with a message
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "run.h"

#define TASK L"LiberNTSchtasksTest"

static const CHAR LogonTask[] =
    "<?xml version=\"1.0\"?>\n"
    "<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\n"
    "  <Triggers><LogonTrigger><Enabled>false</Enabled></LogonTrigger></Triggers>\n"
    "  <Actions><Exec><Command>cmd.exe</Command><Arguments>/c exit 0</Arguments></Exec></Actions>\n"
    "</Task>\n";

static const CHAR TimeTask[] =
    "<?xml version=\"1.0\"?>\n"
    "<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\n"
    "  <Triggers><TimeTrigger><StartBoundary>2099-01-01T00:00:00</StartBoundary></TimeTrigger></Triggers>\n"
    "  <Actions><Exec><Command>cmd.exe</Command><Arguments>/c exit 0</Arguments></Exec></Actions>\n"
    "</Task>\n";

static VOID
CheckDone(PCWSTR Arguments)
{
    DWORD Result = RunTool(L"schtasks.exe", Arguments, NULL);

    ok(Result == 0, "schtasks %ls returned %lu: %s\n", Arguments, Result, Errors);
    ok(Output[0] != 0, "schtasks %ls wrote nothing\n", Arguments);
}

static VOID
CheckRefused(PCWSTR Arguments)
{
    DWORD Result = RunTool(L"schtasks.exe", Arguments, NULL);

    ok(Result != 0, "schtasks %ls returned 0\n", Arguments);
    ok(!strncmp(Errors, "ERROR: ", 7), "schtasks %ls reported '%s'\n", Arguments, Errors);
}

static BOOL
QueryContains(PCWSTR Arguments, PCSTR Text)
{
    CheckDone(Arguments);
    return strstr(Output, Text) != NULL;
}

START_TEST(schtasks)
{
    WCHAR Folder[MAX_PATH];

    if (!CreateTestFolder(Folder))
        return;
    CreateTestFile(Folder, L"logon.xml", LogonTask);
    CreateTestFile(Folder, L"time.xml", TimeTask);
    EnterTestFolder(Folder);

    CheckRefused(L"/nonsense");
    CheckRefused(L"/end /tn " TASK);
    CheckRefused(L"/query /tn " TASK);
    CheckRefused(L"/query /fo nonsense");
    CheckRefused(L"/delete /f /tn " TASK);
    CheckRefused(L"/run /tn " TASK);
    CheckRefused(L"/change /enable /tn " TASK);
    CheckRefused(L"/create /tn " TASK L" /tr cmd.exe /sc nonsense");
    CheckRefused(L"/create /tn " TASK L" /xml missing.xml");
    CheckRefused(L"/create /tn " TASK L" /xml logon.xml /ru LiberNTNoSuchUser");

    CheckDone(L"/create /tn " TASK L" /xml logon.xml");
    ok(!Errors[0], "a logon task reported '%s'\n", Errors);
    CheckRefused(L"/create /tn " TASK L" /xml logon.xml");
    ok(QueryContains(L"", "\\LiberNTSchtasksTest"), "the task is not listed: %s\n", Output);
    ok(QueryContains(L"/query", "\\LiberNTSchtasksTest"), "the task is not listed: %s\n", Output);
    ok(QueryContains(L"/query /nh /fo csv /tn " TASK, "\"\\LiberNTSchtasksTest\",\"N/A\",\"Ready\""), "got %s\n", Output);
    CheckDone(L"/change /disable /tn " TASK);
    ok(QueryContains(L"/query /nh /fo csv /tn " TASK, "\"Disabled\""), "got %s\n", Output);
    CheckRefused(L"/run /tn " TASK);
    CheckDone(L"/change /enable /tn " TASK);
    CheckDone(L"/run /tn " TASK);

    CheckDone(L"/create /f /tn " TASK L" /xml logon.xml /ru SYSTEM");
    ok(QueryContains(L"/query /xml /tn " TASK, "<UserId>S-1-5-18</UserId>"), "got %s\n", Output);

    CheckDone(L"/delete /f /tn " TASK);
    CheckRefused(L"/query /tn " TASK);

    if (!is_reactos())
        skip("Windows starts tasks at a time\n");
    else
    {
        CheckDone(L"/create /tn " TASK L" /xml time.xml");
        ok(!strncmp(Errors, "WARNING: ", 9), "a time trigger reported '%s'\n", Errors);
        CheckDone(L"/delete /f /tn " TASK);
    }

    LeaveTestFolder();
    DeleteTestFolder(Folder);
}
