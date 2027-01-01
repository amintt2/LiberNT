/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the thread pool and timer queue helpers of kernel32
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>

static HANDLE Event, Mutex, Semaphore, Go;
static CRITICAL_SECTION Section;
static volatile LONG Runs, Cleanups;

static void WaitForRuns(int Line, LONG Expected)
{
    int i;

    for (i = 0; i < 200 && Runs < Expected; i++) Sleep(10);
    ok_(__FILE__, Line)(Runs == Expected, "%ld runs, expected %ld\n", Runs, Expected);
}

/* The objects are released when the callback has returned, not before */
static VOID CALLBACK ReleaseAll(PTP_CALLBACK_INSTANCE Instance, PVOID Context, PTP_WORK Work)
{
    WaitForSingleObject(Mutex, INFINITE);
    EnterCriticalSection(&Section);
    SetEventWhenCallbackReturns(Instance, Event);
    ReleaseMutexWhenCallbackReturns(Instance, Mutex);
    ReleaseSemaphoreWhenCallbackReturns(Instance, Semaphore, 2);
    LeaveCriticalSectionWhenCallbackReturns(Instance, &Section);
    ok(WaitForSingleObject(Event, 50) == WAIT_TIMEOUT, "the event is set inside of the callback\n");
    ok(WaitForSingleObject(Semaphore, 0) == WAIT_TIMEOUT, "the semaphore is released inside of the callback\n");
}

static VOID CALLBACK Disassociate(PTP_CALLBACK_INSTANCE Instance, PVOID Context, PTP_WORK Work)
{
    DisassociateCurrentThreadFromCallback(Instance);
    InterlockedIncrement(&Runs);
    WaitForSingleObject(Go, 5000);
    InterlockedIncrement(&Runs);
}

static VOID CALLBACK Count(PTP_CALLBACK_INSTANCE Instance, PVOID Context, PTP_WORK Work) { InterlockedIncrement(&Runs); }
static VOID CALLBACK CountTimer(PTP_CALLBACK_INSTANCE Instance, PVOID Context, PTP_TIMER Timer) { InterlockedIncrement(&Runs); }
static VOID CALLBACK CountWait(PTP_CALLBACK_INSTANCE Instance, PVOID Context, PTP_WAIT Wait, TP_WAIT_RESULT Result)
{
    ok(Result == (TP_WAIT_RESULT)(ULONG_PTR)Context, "result %lu\n", Result);
    InterlockedIncrement(&Runs);
}
static VOID CALLBACK CountCleanup(PVOID Object, PVOID Context) { ok(Object == &Runs && Context == &Cleanups, "other parameters\n"); Cleanups++; }
static VOID CALLBACK CountQueue(PVOID Context, BOOLEAN Fired) { ok(Fired == (Context == NULL), "fired %d\n", Fired); InterlockedIncrement(&Runs); }

static void TestCallbacks(void)
{
    PTP_WORK Work = CreateThreadpoolWork(ReleaseAll, NULL, NULL);
    BOOL Acquired;

    SubmitThreadpoolWork(Work);
    ok(WaitForSingleObject(Event, 5000) == WAIT_OBJECT_0, "the event is not set\n");
    WaitForThreadpoolWorkCallbacks(Work, FALSE);
    Acquired = WaitForSingleObject(Mutex, 1000) == WAIT_OBJECT_0;
    ok(Acquired, "the mutex is not free\n");
    if (Acquired) ReleaseMutex(Mutex);
    ok(WaitForSingleObject(Semaphore, 1000) == WAIT_OBJECT_0 && WaitForSingleObject(Semaphore, 1000) == WAIT_OBJECT_0, "the semaphore has not two counts\n");
    ok(WaitForSingleObject(Semaphore, 0) == WAIT_TIMEOUT, "the semaphore has a third count\n");
    Acquired = TryEnterCriticalSection(&Section);
    ok(Acquired, "the critical section is not free\n");
    if (Acquired) LeaveCriticalSection(&Section);
    CloseThreadpoolWork(Work);

    /* The wait does not include a callback that is no longer associated with its thread */
    Runs = 0;
    Work = CreateThreadpoolWork(Disassociate, NULL, NULL);
    SubmitThreadpoolWork(Work);
    WaitForRuns(__LINE__, 1);
    WaitForThreadpoolWorkCallbacks(Work, FALSE);
    ok_int(Runs, 1);
    SetEvent(Go);
    WaitForRuns(__LINE__, 2);
    CloseThreadpoolWork(Work);
}

static void TestTimersAndWaits(void)
{
    PTP_TIMER Timer = CreateThreadpoolTimer(CountTimer, NULL, NULL);
    PTP_WAIT Wait = CreateThreadpoolWait(CountWait, (void *)WAIT_OBJECT_0, NULL);
    LARGE_INTEGER Due;

    ok(!IsThreadpoolTimerSet(Timer), "a new timer is set\n");
    Due.QuadPart = -600 * 10000000LL;
    ok(!SetThreadpoolTimerEx(Timer, (FILETIME *)&Due, 0, 0), "the timer was set before\n");
    ok(IsThreadpoolTimerSet(Timer), "the timer is not set\n");
    /* TRUE: the timer was set and is cancelled */
    ok(SetThreadpoolTimerEx(Timer, NULL, 0, 0), "the timer was not set before\n");
    ok(!IsThreadpoolTimerSet(Timer), "the timer is still set\n");
    Runs = 0;
    Due.QuadPart = -10000;
    SetThreadpoolTimerEx(Timer, (FILETIME *)&Due, 0, 0);
    WaitForRuns(__LINE__, 1);
    CloseThreadpoolTimer(Timer);

    ResetEvent(Event);
    Runs = 0;
    ok(!SetThreadpoolWaitEx(Wait, Event, NULL, NULL), "the wait was set before\n");
    ok(SetThreadpoolWaitEx(Wait, NULL, NULL, NULL), "the wait was not set before\n");
    SetEvent(Event);
    Sleep(50);
    ok_int(Runs, 0);
    SetThreadpoolWaitEx(Wait, Event, NULL, NULL);
    WaitForRuns(__LINE__, 1);
    CloseThreadpoolWait(Wait);
}

static void TestGroups(void)
{
    PTP_POOL Pool = CreateThreadpool(NULL);
    PTP_CLEANUP_GROUP Group = CreateThreadpoolCleanupGroup();
    TP_CALLBACK_ENVIRON Environment = { 1 };
    TP_POOL_STACK_INFORMATION Stack = { 0x80000, 0x10000 }, Read = { 0 };
    PTP_WORK Work;

    ok(Group != NULL, "no group, error %lu\n", GetLastError());
    ok(SetThreadpoolStackInformation(Pool, &Stack), "error %lu\n", GetLastError());
    ok(QueryThreadpoolStackInformation(Pool, &Read), "error %lu\n", GetLastError());
    ok(Read.StackReserve == 0x80000 && Read.StackCommit == 0x10000, "%Ix, %Ix\n", (UINT_PTR)Read.StackReserve, (UINT_PTR)Read.StackCommit);

    Environment.Pool = Pool;
    Environment.CleanupGroup = Group;
    Environment.CleanupGroupCancelCallback = CountCleanup;
    Runs = Cleanups = 0;
    Work = CreateThreadpoolWork(Count, (void *)&Runs, &Environment);
    SubmitThreadpoolWork(Work);
    /* Waits for the callbacks and closes the work object. The cleanup callback runs for each object when they are cancelled. */
    CloseThreadpoolCleanupGroupMembers(Group, FALSE, (void *)&Cleanups);
    ok_int(Runs, 1);
    ok_int(Cleanups, 0);
    Work = CreateThreadpoolWork(Count, (void *)&Runs, &Environment);
    CloseThreadpoolCleanupGroupMembers(Group, TRUE, (void *)&Cleanups);
    ok_int(Runs, 1);
    ok_int(Cleanups, 1);
    CloseThreadpoolCleanupGroup(Group);
    CloseThreadpool(Pool);
}

static void TestQueues(void)
{
    HANDLE Queue = CreateTimerQueue(), Timer = NULL, Wait;

    Runs = 0;
    ok(CreateTimerQueueTimer(&Timer, Queue, CountQueue, NULL, 600000, 0, 0), "error %lu\n", GetLastError());
    ok(SetTimerQueueTimer(Queue, CountQueue, NULL, 10, 0, FALSE) != NULL, "error %lu\n", GetLastError());
    WaitForRuns(__LINE__, 1);

    /* A timer that is cancelled and a timer whose queue is deleted do not run */
    ok(CreateTimerQueueTimer(&Timer, Queue, CountQueue, NULL, 300, 0, 0), "error %lu\n", GetLastError());
    ok(CancelTimerQueueTimer(Queue, Timer), "error %lu\n", GetLastError());
    Sleep(600);
    ok_int(Runs, 1);
    ok(CreateTimerQueueTimer(&Timer, Queue, CountQueue, NULL, 300, 0, 0), "error %lu\n", GetLastError());
    ok(DeleteTimerQueue(Queue), "error %lu\n", GetLastError());
    Sleep(600);
    ok_int(Runs, 1);

    ResetEvent(Event);
    Runs = 0;
    Wait = RegisterWaitForSingleObjectEx(Event, CountQueue, (void *)1, INFINITE, WT_EXECUTEONLYONCE);
    ok(Wait != NULL, "error %lu\n", GetLastError());
    SetEvent(Event);
    WaitForRuns(__LINE__, 1);
    UnregisterWaitEx(Wait, INVALID_HANDLE_VALUE);
}

START_TEST(ThreadpoolHelpers)
{
    Event = CreateEventW(NULL, TRUE, FALSE, NULL);
    Go = CreateEventW(NULL, TRUE, FALSE, NULL);
    Mutex = CreateMutexW(NULL, FALSE, NULL);
    Semaphore = CreateSemaphoreW(NULL, 0, 10, NULL);
    InitializeCriticalSection(&Section);
    TestCallbacks();
    TestTimersAndWaits();
    TestGroups();
    TestQueues();
    DeleteCriticalSection(&Section);
    CloseHandle(Semaphore);
    CloseHandle(Mutex);
    CloseHandle(Go);
    CloseHandle(Event);
}
