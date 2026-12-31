/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test subscriptions, sessions and the end of operations
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <stdio.h>
#include <winbase.h>
#include <winevt.h>

#define WAIT_TIME 15000
#define QUIET_TIME 1500

static HANDLE Source, Delivered;
static WCHAR Query[128];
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
    Result = EvtSubscribe(NULL, Signal, L"Application", Query, NULL, NULL, NULL, EvtSubscribeStartAtOldestRecord);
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
    Result = EvtSubscribe(NULL, NULL, L"Application", Query, NULL, &Marker, Deliver, EvtSubscribeToFutureEvents);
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
    Results = EvtQuery(NULL, L"Application", Query, EvtQueryChannelPath);
    ok(EvtNext(Results, 1, &Event, INFINITE, 0, &Returned), "Error %lu\n", GetLastError());
    ok(EvtUpdateBookmark(Mark, Event), "Error %lu\n", GetLastError());
    EvtClose(Event);
    Result = EvtSubscribe(NULL, Signal, L"Application", Query, Mark, NULL, NULL,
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

static DWORD WINAPI WriteEvents(LPVOID Stop)
{
    do
        Report(20);
    while (WaitForSingleObject((HANDLE)Stop, 500) == WAIT_TIMEOUT);
    return 0;
}

static void TestNotify(void)
{
    HANDLE Log = OpenEventLogW(NULL, L"Application");
    HANDLE Change = CreateEventW(NULL, FALSE, FALSE, NULL), Stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    HANDLE Thread;
    DWORD Wait;

    ok(!NotifyChangeEventLog(Log, NULL), "A missing event was accepted\n");
    ok(NotifyChangeEventLog(Log, Change), "Error %lu\n", GetLastError());
    Thread = CreateThread(NULL, 0, WriteEvents, Stop, 0, NULL);
    Wait = WaitForSingleObject(Change, WAIT_TIME);
    ok(Wait == WAIT_OBJECT_0, "Wait %lu\n", Wait);
    SetEvent(Stop);
    WaitForSingleObject(Thread, INFINITE);
    CloseHandle(Thread);
    CloseEventLog(Log);
    CloseHandle(Change);
    CloseHandle(Stop);
}

START_TEST(Subscribe)
{
    WCHAR Name[64];

    swprintf(Name, ARRAYSIZE(Name), L"LiberNT-Subscribe-%lu-%lu", GetCurrentProcessId(), GetTickCount());
    swprintf(Query, ARRAYSIZE(Query), L"*[System/Provider[@Name='%ls']]", Name);
    Source = RegisterEventSourceW(NULL, Name);
    Delivered = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (Source == NULL)
    {
        skip("No event source: %lu\n", GetLastError());
        return;
    }
    TestParameters();
    TestPull();
    TestPush();
    TestBookmark();
    TestSession();
    TestNotify();
    DeregisterEventSource(Source);
    CloseHandle(Delivered);
}
