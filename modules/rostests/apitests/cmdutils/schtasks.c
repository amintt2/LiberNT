/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     schtasks does what it is asked or fails with a message
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS

#include "run.h"

#include <initguid.h>
#include <taskschd.h>

#define TASK_XML(Principals, Triggers) \
    "<?xml version=\"1.0\"?>\n" \
    "<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\n" \
    "  <Triggers>" Triggers "</Triggers>\n" \
    Principals \
    "  <Actions><Exec><Command>cmd.exe</Command><Arguments>/c exit 0</Arguments></Exec></Actions>\n" \
    "</Task>\n"

#define PRINCIPAL(Element, Account) \
    "  <Principals><Principal id=\"Author\"><" Element ">" Account "</" Element "></Principal></Principals>\n"

#define LOGON_TRIGGER "<LogonTrigger><Enabled>false</Enabled></LogonTrigger>"
#define TIME_TRIGGER "<TimeTrigger><StartBoundary>2099-01-01T00:00:00</StartBoundary></TimeTrigger>"

/* The time trigger has a prefix; taskschd refuses a file whose first element has one */
static const CHAR PrefixedTask[] =
    "<?xml version=\"1.0\"?>\n"
    "<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\""
    " xmlns:t=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\n"
    "  <Triggers><t:TimeTrigger><t:StartBoundary>2099-01-01T00:00:00</t:StartBoundary></t:TimeTrigger></Triggers>\n"
    "  <Actions><Exec><Command>cmd.exe</Command></Exec></Actions>\n"
    "</Task>\n";

static const CHAR PrefixedGuestTask[] =
    "<?xml version=\"1.0\"?>\n"
    "<t:Task version=\"1.2\" xmlns:t=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\n"
    "  <t:Principals><t:Principal id=\"Author\"><t:UserId>Guest</t:UserId></t:Principal></t:Principals>\n"
    "  <t:Actions><t:Exec><t:Command>cmd.exe</t:Command></t:Exec></t:Actions>\n"
    "</t:Task>\n";

static WCHAR Task[64];

/* Every %s in the arguments is the name of the task of this run */
static PCWSTR
Expand(PCWSTR Arguments)
{
    static WCHAR Expanded[512];

    _snwprintf(Expanded, ARRAYSIZE(Expanded), Arguments, Task, Task);
    Expanded[ARRAYSIZE(Expanded) - 1] = 0;
    return Expanded;
}

static BOOL
CheckDone(PCWSTR Arguments)
{
    DWORD Result = RunTool(L"schtasks.exe", Expand(Arguments), NULL);

    ok(Result == 0, "schtasks %ls returned %lu: %s\n", Arguments, Result, Errors);
    ok(Output[0] != 0, "schtasks %ls wrote nothing\n", Arguments);
    return Result == 0;
}

static VOID
CheckRefused(PCWSTR Arguments)
{
    DWORD Result = RunTool(L"schtasks.exe", Expand(Arguments), NULL);

    ok(Result != 0, "schtasks %ls returned 0\n", Arguments);
    ok(!strncmp(Errors, "ERROR: ", 7), "schtasks %ls reported '%s'\n", Arguments, Errors);
}

static VOID
CheckNotCreated(PCWSTR Arguments)
{
    CheckRefused(Arguments);
    if (RunTool(L"schtasks.exe", Expand(L"/query /tn %s"), NULL) == 0)
    {
        ok(FALSE, "schtasks %ls registered the task\n", Arguments);
        CheckDone(L"/delete /f /tn %s");
    }
}

static BOOL
QueryContains(PCWSTR Arguments, PCSTR Text)
{
    CheckDone(Arguments);
    return strstr(Output, Text) != NULL;
}

static VOID
CheckTrigger(PCWSTR Arguments, PCSTR Warning)
{
    if (!CheckDone(Arguments))
        return;
    if (Warning)
        ok(!strncmp(Errors, "WARNING: ", 9) && strstr(Errors, Warning), "schtasks %ls reported '%s'\n", Arguments, Errors);
    else
        ok(!Errors[0], "schtasks %ls reported '%s'\n", Arguments, Errors);
    CheckDone(L"/delete /f /tn %s");
}

/* The service has to refuse as well, because any program can register a task */
static HRESULT
RegisterAndRun(PCSTR Xml)
{
    WCHAR Text[2048];
    ITaskService *Service;
    ITaskFolder *Root = NULL;
    IRegisteredTask *Registered = NULL;
    IRunningTask *Running = NULL;
    BSTR Name, Definition;
    VARIANT Empty;
    HRESULT Result, Deleted;

    MultiByteToWideChar(CP_ACP, 0, Xml, -1, Text, ARRAYSIZE(Text));
    V_VT(&Empty) = VT_EMPTY;
    Result = CoCreateInstance(&CLSID_TaskScheduler, NULL, CLSCTX_INPROC_SERVER, &IID_ITaskService, (PVOID *)&Service);
    ok(Result == S_OK, "got 0x%lx\n", Result);
    if (FAILED(Result))
        return S_OK;

    Result = ITaskService_Connect(Service, Empty, Empty, Empty, Empty);
    if (SUCCEEDED(Result))
        Result = ITaskService_GetFolder(Service, NULL, &Root);
    ITaskService_Release(Service);
    ok(Result == S_OK, "got 0x%lx\n", Result);
    if (FAILED(Result))
        return S_OK;

    Name = SysAllocString(Task);
    Definition = SysAllocString(Text);
    Result = ITaskFolder_RegisterTask(Root, Name, Definition, TASK_CREATE, Empty, Empty, TASK_LOGON_NONE, Empty, &Registered);
    ok(Result == S_OK, "got 0x%lx\n", Result);
    if (SUCCEEDED(Result))
    {
        Result = IRegisteredTask_RunEx(Registered, Empty, 0, 0, NULL, &Running);
        if (Running)
            IRunningTask_Release(Running);
        IRegisteredTask_Release(Registered);
        Deleted = ITaskFolder_DeleteTask(Root, Name, 0);
        ok(Deleted == S_OK, "got 0x%lx\n", Deleted);
    }
    SysFreeString(Definition);
    SysFreeString(Name);
    ITaskFolder_Release(Root);
    return Result;
}

static VOID
CheckAccounts(VOID)
{
    static const PCSTR Others[] =
    {
        TASK_XML(PRINCIPAL("UserId", "Guest"), LOGON_TRIGGER),
        TASK_XML(PRINCIPAL("UserId", "S-1-5-19"), LOGON_TRIGGER),
        TASK_XML(PRINCIPAL("UserId", "LiberNTNoSuchUser"), LOGON_TRIGGER),
        TASK_XML(PRINCIPAL("GroupId", "S-1-5-32-546"), LOGON_TRIGGER)
    };
    WCHAR User[256], Arguments[400];
    DWORD Length = ARRAYSIZE(User), Session = MAXDWORD;
    HRESULT Result;
    ULONG Index;

    CheckNotCreated(L"/create /tn %s /xml logon.xml /ru LiberNTNoSuchUser");
    CheckNotCreated(L"/create /tn %s /xml logon.xml /ru Guest");
    CheckNotCreated(L"/create /tn %s /xml logon.xml /ru \"NT AUTHORITY\\LOCAL SERVICE\"");
    CheckNotCreated(L"/create /tn %s /xml guest.xml");
    CheckNotCreated(L"/create /tn %s /xml guestcdata.xml");
    CheckNotCreated(L"/create /tn %s /xml guestprefix.xml");

    if (CheckDone(L"/create /tn %s /xml guest.xml /ru SYSTEM"))
    {
        ok(QueryContains(L"/query /xml /tn %s", "<UserId>S-1-5-18</UserId>"), "got %s\n", Output);
        ok(strstr(Output, "Guest") == NULL, "got %s\n", Output);
        CheckDone(L"/run /tn %s");
        CheckDone(L"/delete /f /tn %s");
    }

    for (Index = 0; Index < ARRAYSIZE(Others); Index++)
    {
        Result = RegisterAndRun(Others[Index]);
        ok(Result == SCHED_E_USER_NOT_LOGGED_ON, "principal %lu: got 0x%lx\n", Index, Result);
    }

    ProcessIdToSessionId(GetCurrentProcessId(), &Session);
    if (Session != WTSGetActiveConsoleSessionId() || !GetUserNameW(User, &Length) || !_wcsicmp(User, L"SYSTEM"))
    {
        skip("the test does not run as the user of the console session\n");
        return;
    }
    _snwprintf(Arguments, ARRAYSIZE(Arguments), L"/create /tn %%s /xml logon.xml /ru \"%ls\"", User);
    if (CheckDone(Arguments))
    {
        CheckDone(L"/run /tn %s");
        CheckDone(L"/delete /f /tn %s");
    }
    Result = RegisterAndRun(TASK_XML(PRINCIPAL("GroupId", "S-1-5-4"), LOGON_TRIGGER));
    ok(Result == S_OK, "got 0x%lx\n", Result);
}

START_TEST(schtasks)
{
    WCHAR Folder[MAX_PATH];
    CHAR Name[80];

    _snwprintf(Task, ARRAYSIZE(Task), L"LiberNTSchtasksTest-%lu-%lu", GetCurrentProcessId(), GetTickCount());
    if (RunTool(L"schtasks.exe", Expand(L"/query /tn %s"), NULL) == 0 && strstr(Output, "LiberNTSchtasksTest-"))
    {
        skip("%ls exists already\n", Task);
        return;
    }
    if (!CreateTestFolder(Folder))
        return;
    CreateTestFile(Folder, L"logon.xml", TASK_XML("", LOGON_TRIGGER));
    CreateTestFile(Folder, L"time.xml", TASK_XML("", TIME_TRIGGER));
    CreateTestFile(Folder, L"both.xml", TASK_XML("", LOGON_TRIGGER TIME_TRIGGER));
    CreateTestFile(Folder, L"comment.xml", TASK_XML("", LOGON_TRIGGER "<!-- " TIME_TRIGGER " -->"));
    CreateTestFile(Folder, L"timeprefix.xml", PrefixedTask);
    CreateTestFile(Folder, L"guest.xml", TASK_XML(PRINCIPAL("UserId", "Guest"), LOGON_TRIGGER));
    CreateTestFile(Folder, L"guestcdata.xml", TASK_XML(PRINCIPAL("UserId", "<![CDATA[Guest]]>"), LOGON_TRIGGER));
    CreateTestFile(Folder, L"guestprefix.xml", PrefixedGuestTask);
    EnterTestFolder(Folder);
    CoInitialize(NULL);

    CheckRefused(L"/nonsense");
    CheckRefused(L"/end /tn %s");
    CheckRefused(L"/query /tn %s");
    CheckRefused(L"/query /fo nonsense");
    CheckRefused(L"/query /fo LIST /nh");
    CheckRefused(L"/query /nh /fo LIST");
    CheckRefused(L"/delete /f /tn %s");
    CheckRefused(L"/run /tn %s");
    CheckRefused(L"/change /enable /tn %s");
    CheckNotCreated(L"/create /tn %s /tr cmd.exe /sc nonsense");
    CheckNotCreated(L"/create /tn %s /xml missing.xml");

    if (CheckDone(L"/create /tn %s /xml logon.xml"))
    {
        ok(!Errors[0], "a logon task reported '%s'\n", Errors);
        CheckRefused(L"/create /tn %s /xml logon.xml");
        sprintf(Name, "\\%ls", Task);
        ok(QueryContains(L"", Name), "the task is not listed: %s\n", Output);
        ok(QueryContains(L"/query", Name), "the task is not listed: %s\n", Output);
        ok(QueryContains(L"/query /fo LIST /tn %s", Name), "the task is not listed: %s\n", Output);
        sprintf(Name, "\"\\%ls\",\"N/A\",\"Ready\"", Task);
        ok(QueryContains(L"/query /nh /fo csv /tn %s", Name), "got %s\n", Output);
        CheckRefused(L"/change /tn %s /tr cmd.exe");
        CheckRefused(L"/change /tn %s /enable /tr cmd.exe");
        CheckDone(L"/change /disable /tn %s");
        ok(QueryContains(L"/query /nh /fo csv /tn %s", "\"Disabled\""), "got %s\n", Output);
        CheckRefused(L"/run /tn %s");
        CheckDone(L"/change /enable /tn %s");
        CheckDone(L"/run /tn %s");
        CheckDone(L"/create /f /tn %s /xml logon.xml /ru SYSTEM");
        ok(QueryContains(L"/query /xml /tn %s", "<UserId>S-1-5-18</UserId>"), "got %s\n", Output);
        CheckDone(L"/delete /f /tn %s");
        CheckRefused(L"/query /tn %s");
    }

    if (!is_reactos())
        skip("Windows starts tasks at a time and has other accounts\n");
    else
    {
        CheckTrigger(L"/create /tn %s /xml time.xml", "will not start by itself");
        CheckTrigger(L"/create /tn %s /xml timeprefix.xml", "will not start by itself");
        CheckTrigger(L"/create /tn %s /xml both.xml", "only at logon");
        CheckTrigger(L"/create /tn %s /xml comment.xml", NULL);
        CheckAccounts();
    }

    CoUninitialize();
    LeaveTestFolder();
    DeleteTestFolder(Folder);
}
