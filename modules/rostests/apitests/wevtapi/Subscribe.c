/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test subscriptions, sessions and the end of operations
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <stdio.h>
#include <winbase.h>
#include <winreg.h>
#include <winevt.h>
#include <strsafe.h>
#include <disposable.h>

#define WAIT_TIME 15000
#define QUIET_TIME 1500

static HANDLE Source, Delivered;
static WCHAR Query[128], LogName[64], SourceName[64], LogKey[128];
static ULONG Marker;
static volatile LONG Events, Errors, LastId;
static EVT_HANDLE CloseInCallback;
static BOOL CloseResult;

static DWORD WINAPI Deliver(EVT_SUBSCRIBE_NOTIFY_ACTION Action, PVOID Context, EVT_HANDLE Event)
{
    EVT_VARIANT Values[64];
    EVT_HANDLE Render;
    DWORD Used, Count;

    ok(Context == &Marker, "Context %p\n", Context);
    if (Action != EvtSubscribeActionDeliver)
    {
        InterlockedIncrement(&Errors);
        return ERROR_SUCCESS;
    }
    Render = EvtCreateRenderContext(0, NULL, EvtRenderContextSystem);
    ok(Render != NULL, "EvtCreateRenderContext failed with %lu\n", GetLastError());
    ok(EvtRender(Render, Event, EvtRenderEventValues, sizeof(Values), Values, &Used, &Count), "Error %lu\n",
       GetLastError());
    LastId = Values[EvtSystemEventID].UInt16Val;
    EvtClose(Render);
    if (CloseInCallback != NULL)
        CloseResult = EvtClose(CloseInCallback);
    InterlockedIncrement(&Events);
    SetEvent(Delivered);
    return ERROR_SUCCESS;
}

typedef struct _EXPORT
{
    EVT_HANDLE Session;
    WCHAR Target[MAX_PATH];
    volatile LONG Stop;
    DWORD Error;
    ULONG Count;
} EXPORT, *PEXPORT;

static EXPORT Exports[2];

static void Report(DWORD Id)
{
    ok(ReportEventW(Source, EVENTLOG_INFORMATION_TYPE, 0, Id, NULL, 0, 0, NULL, NULL), "Error %lu\n", GetLastError());
}

static ULONG Drain(EVT_HANDLE Results)
{
    EVT_HANDLE Event;
    ULONG Count = 0;
    DWORD Returned;

    while (EvtNext(Results, 1, &Event, 1000, 0, &Returned))
    {
        Count++;
        EvtClose(Event);
    }
    ok(GetLastError() == ERROR_NO_MORE_ITEMS, "Error %lu\n", GetLastError());
    return Count;
}

static void TestParameters(void)
{
    HANDLE Signal = CreateEventW(NULL, TRUE, FALSE, NULL);
    EVT_HANDLE Result, Mark = EvtCreateBookmark(NULL);
    EVT_HANDLE Event;
    DWORD Returned;
    const struct
    {
        HANDLE Signal;
        EVT_SUBSCRIBE_CALLBACK Callback;
        EVT_HANDLE Bookmark;
        PCWSTR Channel;
        DWORD Flags;
        DWORD Error;
    } Tests[] =
    {
        { NULL, NULL, NULL, L"Application", EvtSubscribeToFutureEvents, ERROR_INVALID_PARAMETER },
        { Signal, Deliver, NULL, L"Application", EvtSubscribeToFutureEvents, ERROR_INVALID_PARAMETER },
        { Signal, NULL, NULL, L"Application", 0, ERROR_INVALID_PARAMETER },
        { Signal, NULL, NULL, L"Application", EvtSubscribeStartAfterBookmark, ERROR_INVALID_PARAMETER },
        { Signal, NULL, NULL, L"LiberNT-No-Such-Channel", EvtSubscribeToFutureEvents, ERROR_EVT_CHANNEL_NOT_FOUND },
    };
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Tests); i++)
    {
        SetLastError(0xdeadbeef);
        Result = EvtSubscribe(NULL, Tests[i].Signal, Tests[i].Channel, L"*", Tests[i].Bookmark, &Marker,
                              Tests[i].Callback, Tests[i].Flags);
        ok(Result == NULL, "%lu: got a handle\n", i);
        ok(GetLastError() == Tests[i].Error, "%lu: error %lu\n", i, GetLastError());
        if (Result != NULL)
            EvtClose(Result);
    }

    Result = EvtSubscribe(NULL, NULL, L"Application", Query, NULL, &Marker, Deliver, EvtSubscribeToFutureEvents);
    ok(Result != NULL, "Error %lu\n", GetLastError());
    ok(!EvtNext(Result, 1, &Event, 0, 0, &Returned), "A push subscription was read\n");
    ok(EvtClose(Result), "Error %lu\n", GetLastError());
    ok(!EvtClose(Result), "Closed twice\n");
    EvtClose(Mark);
    CloseHandle(Signal);
}

static void TestPull(void)
{
    HANDLE Signal = CreateEventW(NULL, TRUE, FALSE, NULL);
    EVT_HANDLE Result;
    DWORD Wait;

    Report(1);
    Result = EvtSubscribe(NULL, Signal, LogName, Query, NULL, NULL, NULL, EvtSubscribeStartAtOldestRecord);
    ok(Result != NULL, "Error %lu\n", GetLastError());
    if (Result == NULL)
        return;
    Wait = WaitForSingleObject(Signal, WAIT_TIME);
    ok(Wait == WAIT_OBJECT_0, "Wait %lu\n", Wait);
    ok(Drain(Result) == 1, "Wrong number of old events\n");
    ResetEvent(Signal);
    Report(2);
    Report(3);
    Wait = WaitForSingleObject(Signal, WAIT_TIME);
    ok(Wait == WAIT_OBJECT_0, "Wait %lu\n", Wait);
    Sleep(QUIET_TIME);
    ok(Drain(Result) == 2, "Wrong number of new events\n");
    ok(EvtClose(Result), "Error %lu\n", GetLastError());
    CloseHandle(Signal);
}

static void TestPush(void)
{
    EVT_HANDLE Result;
    DWORD Wait;

    Events = Errors = 0;
    Result = EvtSubscribe(NULL, NULL, LogName, Query, NULL, &Marker, Deliver, EvtSubscribeToFutureEvents);
    ok(Result != NULL, "Error %lu\n", GetLastError());
    if (Result == NULL)
        return;
    Wait = WaitForSingleObject(Delivered, QUIET_TIME);
    ok(Wait == WAIT_TIMEOUT, "An old event was delivered\n");
    Report(7);
    Wait = WaitForSingleObject(Delivered, WAIT_TIME);
    ok(Wait == WAIT_OBJECT_0, "Wait %lu\n", Wait);
    ok(Events == 1 && LastId == 7, "%ld events, last %ld\n", Events, LastId);
    ok(Errors == 0, "%ld errors\n", Errors);

    CloseInCallback = Result;
    Report(8);
    Wait = WaitForSingleObject(Delivered, WAIT_TIME);
    ok(Wait == WAIT_OBJECT_0, "Wait %lu\n", Wait);
    ok(CloseResult, "The callback could not close its subscription\n");
    CloseInCallback = NULL;
    Report(9);
    Wait = WaitForSingleObject(Delivered, QUIET_TIME);
    ok(Wait == WAIT_TIMEOUT, "A closed subscription delivered an event\n");
    ok(!EvtClose(Result), "The handle is still open\n");
}

static void TestBookmark(void)
{
    HANDLE Signal = CreateEventW(NULL, TRUE, FALSE, NULL);
    EVT_HANDLE Mark, Results, Event = NULL, Result;
    DWORD Returned;

    Mark = EvtCreateBookmark(NULL);
    Results = EvtQuery(NULL, LogName, Query, EvtQueryChannelPath);
    ok(EvtNext(Results, 1, &Event, INFINITE, 0, &Returned), "Error %lu\n", GetLastError());
    ok(EvtUpdateBookmark(Mark, Event), "Error %lu\n", GetLastError());
    EvtClose(Event);
    Result = EvtSubscribe(NULL, Signal, LogName, Query, Mark, NULL, NULL,
                          EvtSubscribeStartAfterBookmark | EvtSubscribeStrict);
    ok(Result != NULL, "Error %lu\n", GetLastError());
    if (Result != NULL)
    {
        ok(WaitForSingleObject(Signal, WAIT_TIME) == WAIT_OBJECT_0, "Not signaled\n");
        ok(Drain(Result) == Drain(Results), "The numbers of events differ\n");
        EvtClose(Result);
    }
    EvtClose(Results);
    EvtClose(Mark);
    CloseHandle(Signal);
}

static void TestSession(void)
{
    WCHAR Dot[] = L".";
    EVT_RPC_LOGIN Login = {Dot, NULL, NULL, NULL, EvtRpcLoginAuthDefault};
    EVT_HANDLE Session, Results;

    SetLastError(0xdeadbeef);
    ok(EvtOpenSession(EvtRpcLogin, NULL, 0, 0) == NULL, "A session without a login was opened\n");
    ok(GetLastError() == ERROR_INVALID_PARAMETER, "Error %lu\n", GetLastError());

    Session = EvtOpenSession(EvtRpcLogin, &Login, 0, 0);
    ok(Session != NULL, "Error %lu\n", GetLastError());
    Results = EvtQuery(Session, L"Application", Query, EvtQueryChannelPath);
    ok(Results != NULL, "Error %lu\n", GetLastError());
    ok(EvtCancel(Results), "Error %lu\n", GetLastError());
    ok(EvtCancel(Session), "Error %lu\n", GetLastError());
    ok(EvtClose(Results), "Error %lu\n", GetLastError());
    ok(EvtClose(Session), "Error %lu\n", GetLastError());
    SetLastError(0xdeadbeef);
    ok(EvtQuery(Session, L"Application", Query, EvtQueryChannelPath) == NULL, "A closed session was used\n");
    ok(GetLastError() == ERROR_INVALID_HANDLE, "Error %lu\n", GetLastError());
}

static DWORD WINAPI ExportThread(LPVOID Parameter)
{
    PEXPORT Export = Parameter;

    do
    {
        if (!EvtExportLog(Export->Session, L"System", L"*", Export->Target, EvtExportLogChannelPath))
        {
            Export->Error = GetLastError();
            break;
        }
        Export->Count++;
        DeleteFileW(Export->Target);
    } while (!Export->Stop);
    return 0;
}

/* A folder of this run alone, so that everything in it may be deleted */
static BOOL MakeExportFolder(PWSTR Folder, DWORD Size)
{
    WCHAR Temp[MAX_PATH];
    DWORD Length = GetTempPathW(ARRAYSIZE(Temp), Temp);
    ULONG i;

    if (Length == 0 || Length >= ARRAYSIZE(Temp) ||
        FAILED(StringCchPrintfW(Folder, Size, L"%ls%ls", Temp, SourceName)))
    {
        skip("No usable temporary folder: length %lu, error %lu\n", Length, GetLastError());
        return FALSE;
    }
    for (i = 0; i < ARRAYSIZE(Exports); i++)
    {
        if (FAILED(StringCchPrintfW(Exports[i].Target, ARRAYSIZE(Exports[i].Target), L"%ls\\%lu.evtx", Folder, i)))
        {
            skip("The temporary folder %ls is too long\n", Temp);
            return FALSE;
        }
    }
    if (!CreateDirectoryW(Folder, NULL))
    {
        ok(FALSE, "%ls: error %lu\n", Folder, GetLastError());
        return FALSE;
    }
    return TRUE;
}

/* The threads use the sessions and the folder, so nothing may be released before both have ended */
static void JoinExports(HANDLE *Threads)
{
    HANDLE Running[ARRAYSIZE(Exports)];
    DWORD Count = 0, Start = GetTickCount(), Wait;
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Exports); i++)
    {
        InterlockedExchange(&Exports[i].Stop, TRUE);
        if (Threads[i] != NULL)
            Running[Count++] = Threads[i];
    }
    if (Count == 0)
        return;

    Wait = WaitForMultipleObjects(Count, Running, TRUE, WAIT_TIME);
    ok(Wait != WAIT_TIMEOUT && Wait != WAIT_FAILED, "The exports do not end: wait %lu\n", Wait);
    while (Wait == WAIT_TIMEOUT && GetTickCount() - Start < 4 * WAIT_TIME)
    {
        for (i = 0; i < ARRAYSIZE(Exports); i++)
            EvtCancel(Exports[i].Session);
        Wait = WaitForMultipleObjects(Count, Running, TRUE, 100);
    }
    if (Wait == WAIT_TIMEOUT)
        WaitForMultipleObjects(Count, Running, TRUE, INFINITE);
    for (i = 0; i < Count; i++)
        CloseHandle(Running[i]);
}

/* One session exports until it is cancelled, the exports of the other one must all end well */
static void TestTwoSessions(void)
{
    WCHAR Dot[] = L".", Folder[MAX_PATH];
    EVT_RPC_LOGIN Login = {Dot, NULL, NULL, NULL, EvtRpcLoginAuthDefault};
    HANDLE Threads[ARRAYSIZE(Exports)] = {NULL};
    BOOL Both;
    DWORD Start;
    ULONG i;

    if (!MakeExportFolder(Folder, ARRAYSIZE(Folder)))
        return;
    for (i = 0; i < ARRAYSIZE(Exports); i++)
    {
        Exports[i].Session = EvtOpenSession(EvtRpcLogin, &Login, 0, 0);
        ok(Exports[i].Session != NULL, "Error %lu\n", GetLastError());
    }
    for (i = 0; i < ARRAYSIZE(Exports) && Exports[0].Session != NULL && Exports[1].Session != NULL; i++)
    {
        Threads[i] = CreateThread(NULL, 0, ExportThread, &Exports[i], 0, NULL);
        ok(Threads[i] != NULL, "Error %lu\n", GetLastError());
    }
    Both = Threads[0] != NULL && Threads[1] != NULL;
    if (Both)
    {
        Start = GetTickCount();
        while (WaitForSingleObject(Threads[0], 0) == WAIT_TIMEOUT && GetTickCount() - Start < WAIT_TIME)
            ok(EvtCancel(Exports[0].Session), "Error %lu\n", GetLastError());
        ok(WaitForSingleObject(Threads[1], 0) == WAIT_TIMEOUT, "The other session stopped with error %lu\n",
           Exports[1].Error);
    }
    JoinExports(Threads);
    if (Both)
    {
        ok(Exports[0].Error == ERROR_CANCELLED, "The cancelled session: error %lu\n", Exports[0].Error);
        ok(Exports[1].Error == ERROR_SUCCESS && Exports[1].Count != 0, "The other session: error %lu, %lu exports\n",
           Exports[1].Error, Exports[1].Count);
        ok(GetFileAttributesW(Exports[0].Target) == INVALID_FILE_ATTRIBUTES, "A cancelled export left its file\n");
    }
    for (i = 0; i < ARRAYSIZE(Exports); i++)
    {
        if (Exports[i].Session != NULL)
            EvtClose(Exports[i].Session);
        DeleteFileW(Exports[i].Target);
    }
    ok(RemoveDirectoryW(Folder), "%ls stays: error %lu\n", Folder, GetLastError());
}

static DWORD WINAPI WriteEvents(LPVOID Stop)
{
    do
        Report(20);
    while (WaitForSingleObject((HANDLE)Stop, 500) == WAIT_TIMEOUT);
    return 0;
}

static DWORD GetNewestId(void)
{
    EVT_HANDLE Results, Event = NULL, Render;
    EVT_VARIANT Values[64];
    DWORD Returned, Used, Count, Id = MAXDWORD;

    Results = EvtQuery(NULL, LogName, Query, EvtQueryChannelPath | EvtQueryReverseDirection);
    Render = EvtCreateRenderContext(0, NULL, EvtRenderContextSystem);
    if (Results != NULL && Render != NULL && EvtNext(Results, 1, &Event, INFINITE, 0, &Returned))
    {
        if (EvtRender(Render, Event, EvtRenderEventValues, sizeof(Values), Values, &Used, &Count))
            Id = Values[EvtSystemEventID].UInt16Val;
        EvtClose(Event);
    }
    if (Render != NULL)
        EvtClose(Render);
    if (Results != NULL)
        EvtClose(Results);
    return Id;
}

/* Nobody else writes to this log, so the notice can only come from the thread */
static void TestNotify(void)
{
    HANDLE Log = OpenEventLogW(NULL, LogName);
    HANDLE Change = CreateEventW(NULL, FALSE, FALSE, NULL), Stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    HANDLE Thread;
    DWORD Wait;

    ok(Log != NULL && Change != NULL && Stop != NULL, "Error %lu\n", GetLastError());
    ok(!NotifyChangeEventLog(Log, NULL), "A missing event was accepted\n");
    ok(NotifyChangeEventLog(Log, Change), "Error %lu\n", GetLastError());
    Wait = WaitForSingleObject(Change, QUIET_TIME);
    ok(Wait == WAIT_TIMEOUT, "A notice without an event: %lu\n", Wait);
    ok(GetNewestId() != 20, "The event is there before it was written\n");
    Thread = CreateThread(NULL, 0, WriteEvents, Stop, 0, NULL);
    ok(Thread != NULL, "Error %lu\n", GetLastError());
    if (Thread != NULL)
    {
        Wait = WaitForSingleObject(Change, WAIT_TIME);
        ok(Wait == WAIT_OBJECT_0, "Wait %lu\n", Wait);
        ok(GetNewestId() == 20, "The newest event is %lu\n", GetNewestId());
        SetEvent(Stop);
        WaitForSingleObject(Thread, INFINITE);
        CloseHandle(Thread);
    }
    CloseEventLog(Log);
    CloseHandle(Change);
    CloseHandle(Stop);
}

static BOOL CreateLog(void)
{
    DWORD Disposition, Error;
    HKEY Key, SourceKey;

    Error = RegCreateKeyExW(HKEY_LOCAL_MACHINE, LogKey, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &Key, &Disposition);
    if (Error != ERROR_SUCCESS)
    {
        skip("No log of our own: %lu\n", Error);
        return FALSE;
    }
    if (Disposition != REG_CREATED_NEW_KEY)
    {
        ok(FALSE, "%ls exists\n", LogKey);
        RegCloseKey(Key);
        return FALSE;
    }
    Error = RegCreateKeyExW(Key, SourceName, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &SourceKey, NULL);
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    if (Error == ERROR_SUCCESS)
        RegCloseKey(SourceKey);
    RegCloseKey(Key);
    Source = Error == ERROR_SUCCESS ? RegisterEventSourceW(NULL, SourceName) : NULL;
    ok(Source != NULL, "Error %lu\n", GetLastError());
    if (Source != NULL)
        return TRUE;
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, LogKey);
    return FALSE;
}

START_TEST(Subscribe)
{
    swprintf(LogName, ARRAYSIZE(LogName), L"%08lx-%lu-LiberNT", GetTickCount(), GetCurrentProcessId());
    swprintf(SourceName, ARRAYSIZE(SourceName), L"LiberNT-Subscribe-%lu-%lu", GetCurrentProcessId(), GetTickCount());
    swprintf(LogKey, ARRAYSIZE(LogKey), L"SYSTEM\\CurrentControlSet\\Services\\EventLog\\%ls", LogName);
    swprintf(Query, ARRAYSIZE(Query), L"*[System/Provider[@Name='%ls']]", SourceName);
    Delivered = CreateEventW(NULL, FALSE, FALSE, NULL);
    TestParameters();
    TestSession();
    TestTwoSessions();

    /* A log cannot be removed while the service runs */
    if (IsDisposableMachine() && CreateLog())
    {
        TestPull();
        TestPush();
        TestBookmark();
        TestNotify();
        DeregisterEventSource(Source);
        ok(RegDeleteTreeW(HKEY_LOCAL_MACHINE, LogKey) == ERROR_SUCCESS, "%ls stays\n", LogKey);
    }
    CloseHandle(Delivered);
}
