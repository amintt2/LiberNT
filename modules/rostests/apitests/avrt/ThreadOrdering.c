/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the thread ordering groups of avrt.dll
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <avrt.h>

#define MS          10000LL
#define WAIT_LIMIT  30000
#define ROUNDS      40
#define LOG_SIZE    256

static BOOL (WINAPI *pCreate)(PHANDLE, PLARGE_INTEGER, GUID *, PLARGE_INTEGER);
static BOOL (WINAPI *pCreateExA)(PHANDLE, PLARGE_INTEGER, GUID *, PLARGE_INTEGER, LPCSTR);
static BOOL (WINAPI *pCreateExW)(PHANDLE, PLARGE_INTEGER, GUID *, PLARGE_INTEGER, LPCWSTR);
static BOOL (WINAPI *pJoin)(PHANDLE, GUID *, BOOL);
static BOOL (WINAPI *pWait)(HANDLE);
static BOOL (WINAPI *pLeave)(HANDLE);
static BOOL (WINAPI *pDelete)(HANDLE);

typedef struct _CLIENT
{
    GUID *Guid;
    BOOL Before;
    CHAR Letter;
    HANDLE Joined;
    HANDLE Ran;
    HANDLE Continue;
    BOOL JoinResult;
    BOOL WaitResult;
    DWORD WaitError;
    BOOL LeaveResult;
    DWORD LeaveError;
} CLIENT;

static CHAR Log[LOG_SIZE];
static LONG LogLength;
static LONG Inside;
static LONG Overlaps;

static BOOL
CreateGroup(
    HANDLE *Context,
    GUID *Guid,
    LONGLONG Period,
    LONGLONG Timeout)
{
    LARGE_INTEGER PeriodValue, TimeoutValue;

    PeriodValue.QuadPart = Period;
    TimeoutValue.QuadPart = Timeout;
    return pCreate(Context, &PeriodValue, Guid, Timeout ? &TimeoutValue : NULL);
}

static VOID
LogTurn(CHAR Letter)
{
    LONG Index;

    if (InterlockedIncrement(&Inside) != 1)
        InterlockedIncrement(&Overlaps);
    Index = InterlockedIncrement(&LogLength) - 1;
    if (Index < LOG_SIZE)
        Log[Index] = Letter;
    SwitchToThread();
    InterlockedDecrement(&Inside);
}

static DWORD WINAPI
OrderedThread(PVOID Parameter)
{
    CLIENT *Client = Parameter;
    HANDLE Context;

    Client->JoinResult = pJoin(&Context, Client->Guid, Client->Before);
    SetEvent(Client->Joined);
    if (!Client->JoinResult)
        return 0;
    while (pWait(Context))
        LogTurn(Client->Letter);
    Client->WaitError = GetLastError();
    Client->LeaveResult = pLeave(Context);
    Client->LeaveError = GetLastError();
    return 0;
}

static DWORD WINAPI
LateThread(PVOID Parameter)
{
    CLIENT *Client = Parameter;
    HANDLE Context;

    Client->JoinResult = pJoin(&Context, Client->Guid, Client->Before);
    SetEvent(Client->Joined);
    if (!Client->JoinResult)
        return 0;
    Client->WaitResult = pWait(Context);
    SetEvent(Client->Ran);
    WaitForSingleObject(Client->Continue, WAIT_LIMIT);
    SetLastError(0xdeadbeef);
    Client->WaitResult = Client->WaitResult && !pWait(Context);
    Client->WaitError = GetLastError();
    SetLastError(0xdeadbeef);
    Client->LeaveResult = pLeave(Context);
    Client->LeaveError = GetLastError();
    return 0;
}

static DWORD WINAPI
DeleteThread(PVOID Parameter)
{
    SetLastError(0xdeadbeef);
    return pDelete(Parameter) ? ERROR_SUCCESS : GetLastError();
}

static HANDLE
StartClient(
    CLIENT *Client,
    LPTHREAD_START_ROUTINE Routine)
{
    HANDLE Thread;

    Client->Joined = CreateEventW(NULL, TRUE, FALSE, NULL);
    Client->Ran = CreateEventW(NULL, TRUE, FALSE, NULL);
    Client->Continue = CreateEventW(NULL, TRUE, FALSE, NULL);
    Thread = CreateThread(NULL, 0, Routine, Client, 0, NULL);
    ok(Thread != NULL, "CreateThread failed with %lu\n", GetLastError());
    ok(WaitForSingleObject(Client->Joined, WAIT_LIMIT) == WAIT_OBJECT_0, "the client did not start\n");
    ok(Client->JoinResult, "the client could not join\n");
    return Thread;
}

static VOID
EndClient(
    CLIENT *Client,
    HANDLE Thread)
{
    ok(WaitForSingleObject(Thread, WAIT_LIMIT) == WAIT_OBJECT_0, "a client hangs\n");
    CloseHandle(Thread);
    CloseHandle(Client->Joined);
    CloseHandle(Client->Ran);
    CloseHandle(Client->Continue);
}

static VOID
TestIdentifier(VOID)
{
    static const GUID Null;
    GUID Guid = Null, Other = Null;
    HANDLE Context, Second, Thread;
    LARGE_INTEGER Period;
    DWORD Code;

    ok(CreateGroup(&Context, &Guid, 10 * MS, 10000 * MS), "create failed with %lu\n", GetLastError());
    ok(!IsEqualGUID(&Guid, &Null), "no identifier was generated\n");

    SetLastError(0xdeadbeef);
    ok(!CreateGroup(&Second, &Guid, 10 * MS, 10000 * MS), "the identifier was used twice\n");
    ok(GetLastError() == ERROR_ALREADY_EXISTS, "error %lu\n", GetLastError());

    ok(CreateGroup(&Second, &Other, 10 * MS, 10000 * MS), "a second group failed with %lu\n", GetLastError());
    ok(!IsEqualGUID(&Guid, &Other), "two groups have the same identifier\n");
    ok(pDelete(Second), "delete failed with %lu\n", GetLastError());

    Thread = CreateThread(NULL, 0, DeleteThread, Context, 0, NULL);
    ok(WaitForSingleObject(Thread, WAIT_LIMIT) == WAIT_OBJECT_0, "delete hangs\n");
    Code = 0xdeadbeef;
    GetExitCodeThread(Thread, &Code);
    ok(Code == ERROR_INVALID_FUNCTION, "delete by another thread: %lu\n", Code);
    CloseHandle(Thread);

    ok(!pJoin(&Second, &Guid, TRUE), "the parent joined its own group\n");
    ok(pDelete(Context), "delete failed with %lu\n", GetLastError());
    ok(!pJoin(&Second, &Guid, TRUE), "joined a deleted group\n");
    ok(CreateGroup(&Context, &Guid, 10 * MS, 0), "the identifier is not free again: %lu\n", GetLastError());
    ok(pDelete(Context), "delete failed with %lu\n", GetLastError());

    Period.QuadPart = 10 * MS;
    Guid = Null;
    ok(pCreateExW(&Context, &Period, &Guid, THREAD_ORDER_GROUP_INFINITE_TIMEOUT, L"Audio"),
       "create with a task failed with %lu\n", GetLastError());
    ok(pWait(Context), "wait failed with %lu\n", GetLastError());
    ok(pDelete(Context), "delete failed with %lu\n", GetLastError());
    Guid = Null;
    ok(pCreateExA(&Context, &Period, &Guid, NULL, "Audio"), "create with a task failed with %lu\n", GetLastError());
    ok(pDelete(Context), "delete failed with %lu\n", GetLastError());
}

static VOID
TestOrder(VOID)
{
    CLIENT Clients[4] = {{ 0 }};
    LARGE_INTEGER Period, Start, End, Frequency;
    HANDLE Context, Threads[4];
    LONG Index, Count, First, Position;
    LONGLONG Elapsed;
    GUID Guid = { 0 };
    CHAR Expected[] = "ab-cd";

    LogLength = Inside = Overlaps = 0;
    Period.QuadPart = 10 * MS;
    ok(pCreate(&Context, &Period, &Guid, THREAD_ORDER_GROUP_INFINITE_TIMEOUT), "create failed with %lu\n", GetLastError());

    /* The successors join first. */
    for (Index = 3; Index >= 0; Index--)
    {
        Clients[Index].Guid = &Guid;
        Clients[Index].Before = Index < 2;
        Clients[Index].Letter = "abcd"[Index];
        Threads[Index] = StartClient(&Clients[Index], OrderedThread);
    }

    QueryPerformanceCounter(&Start);
    for (Index = 0; Index < ROUNDS; Index++)
    {
        ok(pWait(Context), "wait %ld failed with %lu\n", Index, GetLastError());
        LogTurn('-');
    }
    QueryPerformanceCounter(&End);
    QueryPerformanceFrequency(&Frequency);
    Elapsed = (End.QuadPart - Start.QuadPart) * 1000 / Frequency.QuadPart;
    ok(Elapsed >= (ROUNDS - 2) * 10, "%d periods of 10 ms took only %I64d ms\n", ROUNDS, Elapsed);

    ok(pDelete(Context), "delete failed with %lu\n", GetLastError());
    for (Index = 0; Index < 4; Index++)
    {
        EndClient(&Clients[Index], Threads[Index]);
        ok(Clients[Index].WaitError == ERROR_ACCESS_DENIED, "client %ld: error %lu\n", Index, Clients[Index].WaitError);
    }
    ok(Overlaps == 0, "%ld turns overlapped\n", Overlaps);

    Count = min(LogLength, LOG_SIZE - 1);
    Log[Count] = 0;
    trace("%s\n", Log);

    /* The order of two predecessors is not documented. Look only at the periods after every client has run. */
    for (Index = 0, First = 0; Index < 4; Index++)
    {
        for (Position = 0; Position < Count && Log[Position] != Expected[Index < 2 ? Index : Index + 1]; Position++)
            ;
        First = max(First, Position);
    }
    while (First < Count && Log[First] != '-')
        First++;
    First++;
    ok(First + 5 * 5 < Count, "only %ld turns, all clients take part from turn %ld\n", Count, First);
    for (Index = First; Index + 4 < Count; Index++)
    {
        Position = (Index - First) % 5;
        /* After the parent: two successors, then two predecessors, then the parent */
        if (Position < 2)
            ok(Log[Index] == Expected[3] || Log[Index] == Expected[4], "turn %ld is %c, expected a successor\n", Index, Log[Index]);
        else if (Position < 4)
            ok(Log[Index] == Expected[0] || Log[Index] == Expected[1], "turn %ld is %c, expected a predecessor\n", Index, Log[Index]);
        else
            ok(Log[Index] == '-', "turn %ld is %c, expected the parent\n", Index, Log[Index]);
        if (Position == 1 || Position == 3)
            ok(Log[Index] != Log[Index - 1], "turn %ld: %c ran twice in a period\n", Index, Log[Index]);
    }
}

static VOID
TestLateClient(VOID)
{
    CLIENT Client = { 0 };
    HANDLE Context, Thread;
    GUID Guid = { 0 };
    ULONG Round;

    ok(CreateGroup(&Context, &Guid, 10 * MS, 500 * MS), "create failed with %lu\n", GetLastError());
    Client.Guid = &Guid;
    Thread = StartClient(&Client, LateThread);
    for (Round = 0; Round < 1000 && WaitForSingleObject(Client.Ran, 0) != WAIT_OBJECT_0; Round++)
    {
        if (!pWait(Context))
            break;
    }
    ok(WaitForSingleObject(Client.Ran, 0) == WAIT_OBJECT_0, "the client never ran\n");

    /* The parent gets two more turns only after the client was removed. */
    ok(pWait(Context), "wait failed with %lu\n", GetLastError());
    ok(pWait(Context), "wait failed with %lu\n", GetLastError());
    SetEvent(Client.Continue);
    EndClient(&Client, Thread);
    ok(Client.WaitResult, "the late client was not removed\n");
    ok(Client.WaitError == ERROR_ACCESS_DENIED, "wait of the late client: %lu\n", Client.WaitError);
    ok(!Client.LeaveResult && Client.LeaveError == ERROR_INVALID_PARAMETER, "leave of the late client: %d, %lu\n",
       Client.LeaveResult, Client.LeaveError);
    ok(pDelete(Context), "delete failed with %lu\n", GetLastError());
}

static VOID
TestLateParent(VOID)
{
    CLIENT Client = { 0 };
    HANDLE Context, Thread;
    GUID Guid = { 0 };

    ok(CreateGroup(&Context, &Guid, 10 * MS, 1000 * MS), "create failed with %lu\n", GetLastError());
    Client.Guid = &Guid;
    Client.Before = TRUE;
    Client.Letter = 'x';
    Thread = StartClient(&Client, OrderedThread);
    EndClient(&Client, Thread);
    ok(Client.WaitError == ERROR_ACCESS_DENIED, "wait in a destroyed group: %lu\n", Client.WaitError);

    SetLastError(0xdeadbeef);
    ok(!pWait(Context), "the late parent goes on\n");
    ok(GetLastError() == ERROR_ACCESS_DENIED, "wait of the late parent: %lu\n", GetLastError());
    SetLastError(0xdeadbeef);
    ok(!pDelete(Context), "the late parent deleted the group\n");
    ok(GetLastError() == ERROR_INVALID_PARAMETER, "delete by the late parent: %lu\n", GetLastError());
}

START_TEST(ThreadOrdering)
{
    HMODULE Module = LoadLibraryW(L"avrt.dll");

    pCreate = (PVOID)GetProcAddress(Module, "AvRtCreateThreadOrderingGroup");
    pCreateExA = (PVOID)GetProcAddress(Module, "AvRtCreateThreadOrderingGroupExA");
    pCreateExW = (PVOID)GetProcAddress(Module, "AvRtCreateThreadOrderingGroupExW");
    pJoin = (PVOID)GetProcAddress(Module, "AvRtJoinThreadOrderingGroup");
    pWait = (PVOID)GetProcAddress(Module, "AvRtWaitOnThreadOrderingGroup");
    pLeave = (PVOID)GetProcAddress(Module, "AvRtLeaveThreadOrderingGroup");
    pDelete = (PVOID)GetProcAddress(Module, "AvRtDeleteThreadOrderingGroup");
    ok(pCreate && pCreateExA && pCreateExW && pJoin && pWait && pLeave && pDelete, "a function is missing\n");
    if (!pCreate || !pCreateExA || !pCreateExW || !pJoin || !pWait || !pLeave || !pDelete)
        return;

    TestIdentifier();
    TestOrder();
    TestLateClient();
    TestLateParent();
}
