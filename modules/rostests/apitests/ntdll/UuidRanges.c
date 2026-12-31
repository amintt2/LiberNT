/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check that time-based names stay unique in a burst
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <evntprov.h>

#define NAMES 25000

static int __cdecl CompareGuids(const void *A, const void *B)
{
    return memcmp(A, B, sizeof(GUID));
}

static DWORD WINAPI CreateNames(PVOID Parameter)
{
    ULONG (WINAPI *Control)(ULONG, LPGUID) = (PVOID)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "EtwEventActivityIdControl");
    GUID *Names = Parameter;
    ULONG i, Failed = 0, Last = 0, Error;

    if (!Control)
        return 1;
    for (i = 0; i < NAMES; i++)
    {
        Error = Control(EVENT_ACTIVITY_CTRL_CREATE_ID, &Names[i]);
        if (Error)
        {
            Failed++;
            Last = Error;
        }
    }
    ok(!Failed, "%lu of %u names failed, the last with %lu\n", Failed, NAMES, Last);
    return 0;
}

static void TestActivityIds(void)
{
    HANDLE Threads[2];
    GUID *Names;
    ULONG i, Same = 0;

    Names = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, ARRAYSIZE(Threads) * NAMES * sizeof(*Names));
    ok(Names != NULL, "no memory\n");
    if (!Names)
        return;
    for (i = 0; i < ARRAYSIZE(Threads); i++)
        Threads[i] = CreateThread(NULL, 0, CreateNames, Names + i * NAMES, 0, NULL);
    for (i = 0; i < ARRAYSIZE(Threads); i++)
    {
        WaitForSingleObject(Threads[i], INFINITE);
        CloseHandle(Threads[i]);
    }
    qsort(Names, ARRAYSIZE(Threads) * NAMES, sizeof(*Names), CompareGuids);
    for (i = 1; i < ARRAYSIZE(Threads) * NAMES; i++)
        Same += !CompareGuids(&Names[i - 1], &Names[i]);
    ok(!Same, "%lu names came twice\n", Same);
    HeapFree(GetProcessHeap(), 0, Names);
}

static void TestRanges(void)
{
    ULONG Minimum, Maximum, Current, Range, Sequence, i, Overlaps = 0;
    ULARGE_INTEGER Time, Next = { { 0 } };
    LARGE_INTEGER Delay = { { 0 } };
    UCHAR Seed[6];
    NTSTATUS Status;

    /* A fine clock moves by less than one range */
    NtQueryTimerResolution(&Maximum, &Minimum, &Current);
    NtSetTimerResolution(Minimum, TRUE, &Current);
    for (i = 0; i < 50; i++)
    {
        while ((Status = NtAllocateUuids(&Time, &Range, &Sequence, Seed)) == STATUS_RETRY)
            NtDelayExecution(FALSE, &Delay);
        ok_ntstatus(Status, STATUS_SUCCESS);
        if (!NT_SUCCESS(Status))
            break;
        Overlaps += Time.QuadPart < Next.QuadPart;
        Next.QuadPart = Time.QuadPart + Range;
    }
    NtSetTimerResolution(Minimum, FALSE, &Current);
    ok(!Overlaps, "%lu ranges overlap the one before at a resolution of %lu\n", Overlaps, Minimum);
}

/* A second, or an hour, is far more than the wait for a new range may take */
static void TestClockSetBack(LONGLONG Back)
{
    ULONG (WINAPI *Control)(ULONG, LPGUID) = (PVOID)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "EtwEventActivityIdControl");
    LARGE_INTEGER Start, Set, Now, Ticks, End, Frequency, Delay;
    ULARGE_INTEGER Before = { { 0 } }, After = { { 0 } };
    ULONG Range, Sequence = 0, NextSequence = 0, i, Failed = 0;
    GUID Names[2];
    NTSTATUS Status, SetStatus;
    BOOLEAN Enabled;
    UCHAR Seed[6];

    Status = RtlAdjustPrivilege(SE_SYSTEMTIME_PRIVILEGE, TRUE, FALSE, &Enabled);
    if (!NT_SUCCESS(Status))
    {
        skip("may not set the clock, 0x%08lx\n", Status);
        return;
    }
    Delay.QuadPart = -10000;
    while ((Status = NtAllocateUuids(&Before, &Range, &Sequence, Seed)) == STATUS_RETRY)
        NtDelayExecution(FALSE, &Delay);
    ok_ntstatus(Status, STATUS_SUCCESS);

    NtQueryPerformanceCounter(&Ticks, &Frequency);
    NtQuerySystemTime(&Start);
    Set.QuadPart = Start.QuadPart - Back;
    SetStatus = NtSetSystemTime(&Set, NULL);
    ok_ntstatus(SetStatus, STATUS_SUCCESS);

    for (i = 0; i < 100; i++)
    {
        Status = NtAllocateUuids(&After, &Range, &NextSequence, Seed);
        if (Status != STATUS_RETRY)
            break;
        NtDelayExecution(FALSE, &Delay);
    }
    /* More names than one range holds, so that a new one has to be fetched */
    for (i = 0; i < NAMES; i++)
        Failed += Control && Control(EVENT_ACTIVITY_CTRL_CREATE_ID, &Names[i & 1]) != ERROR_SUCCESS;

    if (NT_SUCCESS(SetStatus))
    {
        NtQueryPerformanceCounter(&End, NULL);
        Now.QuadPart = Start.QuadPart + (End.QuadPart - Ticks.QuadPart) * 10000000 / Frequency.QuadPart;
        ok_ntstatus(NtSetSystemTime(&Now, NULL), STATUS_SUCCESS);
    }
    RtlAdjustPrivilege(SE_SYSTEMTIME_PRIVILEGE, Enabled, FALSE, &Enabled);

    ok_ntstatus(Status, STATUS_SUCCESS);
    ok(After.QuadPart < Before.QuadPart, "the clock did not go back\n");
    ok(NextSequence != Sequence, "both ranges have sequence number %lu\n", Sequence);
    ok(!Failed, "%lu of %u names failed\n", Failed, NAMES);
}

static DWORD WINAPI CreateOneName(PVOID Parameter)
{
    ULONG (WINAPI *Control)(ULONG, LPGUID) = Parameter;
    GUID Name;

    return Control(EVENT_ACTIVITY_CTRL_CREATE_ID, &Name);
}

/* The memory for a name faults. Others still get names after that. */
static void TestFault(void)
{
    ULONG (WINAPI *Control)(ULONG, LPGUID) = (PVOID)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "EtwEventActivityIdControl");
    GUID *Guarded = VirtualAlloc(NULL, sizeof(*Guarded), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE | PAGE_GUARD);
    NTSTATUS Status = STATUS_SUCCESS;
    DWORD Wait, Error = ~0u;
    HANDLE Thread;

    ok(Guarded != NULL, "error %lu\n", GetLastError());
    if (!Control || !Guarded)
        return;
    _SEH2_TRY
    {
        Control(EVENT_ACTIVITY_CTRL_CREATE_ID, Guarded);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;
    ok_ntstatus(Status, STATUS_GUARD_PAGE_VIOLATION);
    Thread = CreateThread(NULL, 0, CreateOneName, Control, 0, NULL);
    ok(Thread != NULL, "error %lu\n", GetLastError());
    if (Thread)
    {
        Wait = WaitForSingleObject(Thread, 10000);
        ok(Wait == WAIT_OBJECT_0, "the next name does not come, wait 0x%lx\n", Wait);
        if (Wait == WAIT_OBJECT_0)
            GetExitCodeThread(Thread, &Error);
        ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
        CloseHandle(Thread);
    }
    VirtualFree(Guarded, 0, MEM_RELEASE);
}

START_TEST(UuidRanges)
{
    TestActivityIds();
    TestRanges();
    TestClockSetBack(10000000);
    TestClockSetBack(36000000000);
    TestActivityIds();
    /* Last, because a lock that stays held would stop the others */
    TestFault();
}
