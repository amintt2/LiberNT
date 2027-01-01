/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test for QueueUserAPC2
 * COPYRIGHT:   Copyright 2026 LiberNT contributors
 */

/*
 * Expected values: the documentation of QueueUserAPC2 and QUEUE_USER_APC_FLAGS.
 * A special user APC runs even if the thread is not in an alertable state; it
 * interrupts user-mode code and alertable waits, and runs after a wait that is
 * not alertable has finished.
 */

#include "precomp.h"

#define SPECIAL_WITH_DATA ((QUEUE_USER_APC_FLAGS)(QUEUE_USER_APC_FLAGS_SPECIAL_USER_APC | QUEUE_USER_APC_CALLBACK_DATA_CONTEXT))
#define APC_COUNT 200

typedef BOOL (WINAPI *PFN_QUEUEUSERAPC2)(PAPCFUNC, HANDLE, ULONG_PTR, QUEUE_USER_APC_FLAGS);

static PFN_QUEUEUSERAPC2 pQueueUserAPC2;
static volatile LONG SpecialRuns, NormalRuns, Stop, Broken;
static HANDLE ReadyEvent, GoEvent;
static volatile DWORD WaitResult;

static struct
{
    ULONG_PTR Parameter;
    ULONG_PTR Reserved0, Reserved1;
    ULONG_PTR StackPointer, StackLow, StackHigh;
    ULONG ContextFlags;
    DWORD ThreadId;
} Seen;

static VOID CALLBACK SpecialApc(ULONG_PTR Parameter)
{
    volatile double Values[8];
    ULONG i;

    /* Leaves something else in the floating point registers */
    for (i = 0; i < _countof(Values); i++)
        Values[i] = (double)(LONG_PTR)Parameter / (i + 3);

#if defined(_M_AMD64) && defined(__clang__)
    if (IsProcessorFeaturePresent(PF_AVX_INSTRUCTIONS_AVAILABLE))
        __asm__ __volatile__("vzeroupper" ::: "memory");
#endif

    InterlockedIncrement(&SpecialRuns);
}

static VOID CALLBACK NormalApc(ULONG_PTR Parameter)
{
    InterlockedIncrement(&NormalRuns);
}

static VOID CALLBACK DataApc(ULONG_PTR Parameter)
{
    PAPC_CALLBACK_DATA Data = (PAPC_CALLBACK_DATA)Parameter;
    PNT_TIB Tib = (PNT_TIB)NtCurrentTeb();

    Seen.Parameter = Data->Parameter;
    Seen.Reserved0 = Data->Reserved0;
    Seen.Reserved1 = Data->Reserved1;
    Seen.StackLow = (ULONG_PTR)Tib->StackLimit;
    Seen.StackHigh = (ULONG_PTR)Tib->StackBase;
    Seen.ThreadId = GetCurrentThreadId();
    if (Data->ContextRecord)
    {
        Seen.ContextFlags = Data->ContextRecord->ContextFlags;
#if defined(_M_AMD64)
        Seen.StackPointer = Data->ContextRecord->Rsp;
#elif defined(_M_IX86)
        Seen.StackPointer = Data->ContextRecord->Esp;
#else
        Seen.StackPointer = Data->ContextRecord->Sp;
#endif
    }
    InterlockedIncrement(&SpecialRuns);
}

/* Waits by polling: neither side enters an alertable wait */
static BOOL WaitForCount(volatile LONG *Counter, LONG Count)
{
    ULONG i;

    for (i = 0; i < 500 && *Counter < Count; i++)
        Sleep(10);
    return *Counter >= Count;
}

static DWORD WINAPI SpinThread(PVOID Parameter)
{
    ULONGLONG a, b, c, d, e, f;
    double x, y, z;
    ULONG i;

    SetEvent(ReadyEvent);
    while (!Stop)
    {
        a = 1; b = 2; c = 3; d = 4; e = 5; f = 6;
        x = 1.0; y = 2.0; z = 0.0;
        for (i = 0; i < 1000; i++)
        {
            a += b; b ^= c; c += d; d ^= e; e += f; f += i;
            x += 0.5; y += x; z += 1.0;
        }
        /* x is 1 + n / 2 and y is 2 + the sum of x, all of them exact */
        if (x != 501.0 || y != 2.0 + 1000.0 + 0.25 * 1000.0 * 1001.0 || z != 1000.0)
            InterlockedIncrement(&Broken);
        if (f != 6 + 999 * 1000 / 2)
            InterlockedIncrement(&Broken);
        if (Parameter)
            *(volatile ULONGLONG *)Parameter = a ^ b ^ c ^ d ^ e;
    }
    return 0;
}

static DWORD WINAPI BlockedThread(PVOID Parameter)
{
    SetEvent(ReadyEvent);
    WaitResult = WaitForSingleObjectEx(GoEvent, 10000, Parameter != NULL);
    return 0;
}

static DWORD WINAPI ReturnThread(PVOID Parameter)
{
    return 0;
}

static HANDLE StartThread(LPTHREAD_START_ROUTINE Routine, PVOID Parameter)
{
    HANDLE Thread;

    SpecialRuns = NormalRuns = Stop = Broken = 0;
    WaitResult = 0xdeadbeef;
    ResetEvent(ReadyEvent);
    ResetEvent(GoEvent);
    Thread = CreateThread(NULL, 0, Routine, Parameter, 0, NULL);
    ok(Thread != NULL, "CreateThread failed with %lu\n", GetLastError());
    if (Thread)
        ok_long(WaitForSingleObject(ReadyEvent, 5000), WAIT_OBJECT_0);
    return Thread;
}

static void EndThread(HANDLE Thread)
{
    InterlockedExchange(&Stop, 1);
    SetEvent(GoEvent);
    ok_long(WaitForSingleObject(Thread, 10000), WAIT_OBJECT_0);
    CloseHandle(Thread);
}

static void Test_Parameters(void)
{
    HANDLE Thread;

    SetLastError(0xdeadbeef);
    ok_int(pQueueUserAPC2(SpecialApc, GetCurrentThread(), 0, (QUEUE_USER_APC_FLAGS)2), FALSE);
    ok_long(GetLastError(), ERROR_INVALID_PARAMETER);

    SetLastError(0xdeadbeef);
    ok_int(pQueueUserAPC2(SpecialApc, NULL, 0, QUEUE_USER_APC_FLAGS_NONE), FALSE);
    ok_long(GetLastError(), ERROR_INVALID_HANDLE);

    SetLastError(0xdeadbeef);
    ok_int(pQueueUserAPC2(SpecialApc, NULL, 0, QUEUE_USER_APC_FLAGS_SPECIAL_USER_APC), FALSE);
    ok_long(GetLastError(), ERROR_INVALID_HANDLE);

    /* The handle needs THREAD_SET_CONTEXT */
    Thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, GetCurrentThreadId());
    ok(Thread != NULL, "OpenThread failed with %lu\n", GetLastError());
    SetLastError(0xdeadbeef);
    ok_int(pQueueUserAPC2(SpecialApc, Thread, 0, QUEUE_USER_APC_FLAGS_SPECIAL_USER_APC), FALSE);
    ok_long(GetLastError(), ERROR_ACCESS_DENIED);
    CloseHandle(Thread);

    Thread = CreateThread(NULL, 0, ReturnThread, NULL, 0, NULL);
    ok(Thread != NULL, "CreateThread failed with %lu\n", GetLastError());
    ok_long(WaitForSingleObject(Thread, 5000), WAIT_OBJECT_0);
    ok_int(pQueueUserAPC2(SpecialApc, Thread, 0, QUEUE_USER_APC_FLAGS_SPECIAL_USER_APC), FALSE);
    CloseHandle(Thread);
    ok_long(SpecialRuns, 0);
}

static void Test_NoFlags(void)
{
    NormalRuns = 0;
    ok_int(pQueueUserAPC2(NormalApc, GetCurrentThread(), 0, QUEUE_USER_APC_FLAGS_NONE), TRUE);
    Sleep(0);
    ok_long(NormalRuns, 0);
    ok_long(SleepEx(0, TRUE), WAIT_IO_COMPLETION);
    ok_long(NormalRuns, 1);

    /* The context is available to an ordinary APC as well */
    SpecialRuns = 0;
    ZeroMemory(&Seen, sizeof(Seen));
    ok_int(pQueueUserAPC2(DataApc, GetCurrentThread(), 0x1234, QUEUE_USER_APC_CALLBACK_DATA_CONTEXT), TRUE);
    Sleep(0);
    ok_long(SpecialRuns, 0);
    ok_long(SleepEx(0, TRUE), WAIT_IO_COMPLETION);
    ok_long(SpecialRuns, 1);
    ok(Seen.Parameter == 0x1234, "Got %Ix\n", (UINT_PTR)Seen.Parameter);
    ok(Seen.StackPointer > Seen.StackLow && Seen.StackPointer < Seen.StackHigh,
       "%Ix is not in %Ix-%Ix\n", (UINT_PTR)Seen.StackPointer, (UINT_PTR)Seen.StackLow, (UINT_PTR)Seen.StackHigh);
}

static void Test_CurrentThread(void)
{
    SpecialRuns = NormalRuns = 0;

    ok_int(pQueueUserAPC2(NormalApc, GetCurrentThread(), 0, QUEUE_USER_APC_FLAGS_NONE), TRUE);
    ok_int(pQueueUserAPC2(SpecialApc, GetCurrentThread(), 7, QUEUE_USER_APC_FLAGS_SPECIAL_USER_APC), TRUE);
    Sleep(0);
    ok_long(SpecialRuns, 1);

    /* The ordinary one, although older, still waits for the thread to be alertable */
    ok_long(NormalRuns, 0);
    ok_long(SleepEx(0, TRUE), WAIT_IO_COMPLETION);
    ok_long(NormalRuns, 1);
    ok_long(SpecialRuns, 1);
    ok_long(SleepEx(0, TRUE), 0);
}

static void Test_RunningThread(void)
{
    HANDLE Thread = StartThread(SpinThread, NULL);
    ULONG i;

    if (!Thread)
        return;

    for (i = 0; i < APC_COUNT; i++)
    {
        if (!pQueueUserAPC2(SpecialApc, Thread, i, QUEUE_USER_APC_FLAGS_SPECIAL_USER_APC))
            break;
        if (i % 16 == 0)
            Sleep(1);
    }
    ok_long(i, APC_COUNT);
    ok(WaitForCount(&SpecialRuns, APC_COUNT), "Only %ld APCs ran\n", SpecialRuns);
    ok_long(Broken, 0);

    ZeroMemory(&Seen, sizeof(Seen));
    SpecialRuns = 0;
    ok_int(pQueueUserAPC2(DataApc, Thread, 0x5678, SPECIAL_WITH_DATA), TRUE);
    ok(WaitForCount(&SpecialRuns, 1), "The APC did not run\n");
    ok(Seen.Parameter == 0x5678, "Got %Ix\n", (UINT_PTR)Seen.Parameter);
    ok(Seen.Reserved0 == 0 && Seen.Reserved1 == 0, "Got %Ix, %Ix\n", (UINT_PTR)Seen.Reserved0, (UINT_PTR)Seen.Reserved1);
    ok_long(Seen.ThreadId, GetThreadId(Thread));
    ok((Seen.ContextFlags & CONTEXT_FULL) == CONTEXT_FULL, "Got flags %lx\n", Seen.ContextFlags);
    ok(Seen.StackPointer > Seen.StackLow && Seen.StackPointer < Seen.StackHigh,
       "%Ix is not in %Ix-%Ix\n", (UINT_PTR)Seen.StackPointer, (UINT_PTR)Seen.StackLow, (UINT_PTR)Seen.StackHigh);

    EndThread(Thread);
}

static void Test_BlockedThread(void)
{
    HANDLE Thread;

    /* A wait that is not alertable goes on; the APC runs after it */
    Thread = StartThread(BlockedThread, NULL);
    if (Thread)
    {
        Sleep(100);
        ok_int(pQueueUserAPC2(SpecialApc, Thread, 0, QUEUE_USER_APC_FLAGS_SPECIAL_USER_APC), TRUE);
        Sleep(200);
        ok_long(SpecialRuns, 0);
        ok_long(WaitResult, 0xdeadbeef);
        EndThread(Thread);
        ok_long(SpecialRuns, 1);
        ok_long(WaitResult, WAIT_OBJECT_0);
    }

    /* An alertable one ends at once */
    Thread = StartThread(BlockedThread, &Thread);
    if (Thread)
    {
        Sleep(100);
        ok_int(pQueueUserAPC2(SpecialApc, Thread, 0, QUEUE_USER_APC_FLAGS_SPECIAL_USER_APC), TRUE);
        ok_long(WaitForSingleObject(Thread, 5000), WAIT_OBJECT_0);
        ok_long(SpecialRuns, 1);
        ok_long(WaitResult, WAIT_IO_COMPLETION);
        EndThread(Thread);
    }
}

static void Test_NewThread(void)
{
    HANDLE Thread;
    ULONG i;

    SpecialRuns = 0;
    Thread = CreateThread(NULL, 0, ReturnThread, NULL, CREATE_SUSPENDED, NULL);
    ok(Thread != NULL, "CreateThread failed with %lu\n", GetLastError());
    if (!Thread)
        return;

    for (i = 0; i < 3; i++)
        ok_int(pQueueUserAPC2(SpecialApc, Thread, i, QUEUE_USER_APC_FLAGS_SPECIAL_USER_APC), TRUE);
    ok_long(SpecialRuns, 0);
    ResumeThread(Thread);
    ok_long(WaitForSingleObject(Thread, 5000), WAIT_OBJECT_0);
    ok_long(SpecialRuns, 3);
    CloseHandle(Thread);
}

#if defined(_M_AMD64) && defined(__clang__)
static DECLSPEC_ALIGN(32) ULONG VectorIn[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };

static DWORD WINAPI VectorThread(PVOID Parameter)
{
    DECLSPEC_ALIGN(32) ULONG VectorOut[8];
    LONG Start;

    SetEvent(ReadyEvent);
    while (!Stop)
    {
        Start = SpecialRuns;
        ZeroMemory(VectorOut, sizeof(VectorOut));

        /* Holds a value in all of YMM6 and YMM15 until an APC has run or the test ends */
        __asm__ __volatile__("vmovdqu %[in], %%ymm6\n\t"
                             "vmovdqu %[in], %%ymm15\n\t"
                             "1: pause\n\t"
                             "cmpl $0, %[stop]\n\t"
                             "jne 2f\n\t"
                             "cmpl %[start], %[runs]\n\t"
                             "je 1b\n\t"
                             "2: vpermilps $0xe4, %%ymm6, %%ymm6\n\t"
                             "vandps %%ymm15, %%ymm6, %%ymm6\n\t"
                             "vmovdqu %%ymm6, %[out]\n\t"
                             "vzeroupper\n\t"
                             : [out] "=m" (VectorOut)
                             : [in] "m" (VectorIn), [stop] "m" (Stop), [runs] "m" (SpecialRuns), [start] "r" (Start)
                             : "xmm6", "xmm15", "cc", "memory");
        if (memcmp(VectorIn, VectorOut, sizeof(VectorIn)))
            InterlockedIncrement(&Broken);
    }
    return 0;
}

static void Test_VectorState(void)
{
    HANDLE Thread;
    LONG i;

    if (!IsProcessorFeaturePresent(PF_AVX_INSTRUCTIONS_AVAILABLE))
    {
        skip("The processor has no AVX\n");
        return;
    }

    Thread = StartThread(VectorThread, NULL);
    if (!Thread)
        return;

    for (i = 0; i < 50; i++)
    {
        if (!pQueueUserAPC2(SpecialApc, Thread, i, QUEUE_USER_APC_FLAGS_SPECIAL_USER_APC) ||
            !WaitForCount(&SpecialRuns, i + 1))
        {
            break;
        }
    }
    ok_long(i, 50);
    EndThread(Thread);
    ok_long(Broken, 0);
}
#endif

START_TEST(QueueUserAPC2)
{
    pQueueUserAPC2 = (PFN_QUEUEUSERAPC2)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "QueueUserAPC2");
    if (!pQueueUserAPC2)
    {
        skip("QueueUserAPC2 is not available\n");
        return;
    }

    ReadyEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    GoEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    ok(ReadyEvent && GoEvent, "CreateEventW failed with %lu\n", GetLastError());

    Test_NoFlags();

    if (!pQueueUserAPC2(SpecialApc, GetCurrentThread(), 0, QUEUE_USER_APC_FLAGS_SPECIAL_USER_APC) &&
        GetLastError() == ERROR_NOT_SUPPORTED)
    {
        skip("Special user APCs are not supported for this process\n");
        goto Cleanup;
    }
    SpecialRuns = 0;

    Test_Parameters();
    Test_CurrentThread();
    Test_RunningThread();
    Test_BlockedThread();
    Test_NewThread();
#if defined(_M_AMD64) && defined(__clang__)
    Test_VectorState();
#endif

Cleanup:
    CloseHandle(ReadyEvent);
    CloseHandle(GoEvent);
}
