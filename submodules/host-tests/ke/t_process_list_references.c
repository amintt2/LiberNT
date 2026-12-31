/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A process list query keeps no reference to a thread that starts while it runs
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ntos/ex/exsysproc.c"
#include <hostrt.h>

#define THREADS 3

static EPROCESS Process, Idle;
PEPROCESS PsIdleProcess = &Idle;
ULONG KeMaximumIncrement = 156250;
static ETHREAD Threads[THREADS];
static LONG References[THREADS];
static ULONG Visible;

static VOID AddThread(VOID)
{
    InsertTailList(&Process.ThreadListHead, &Threads[Visible++].ThreadListEntry);
}

PEPROCESS NTAPI PsGetNextProcess(PEPROCESS OldProcess)
{
    return (OldProcess == NULL) ? &Process : NULL;
}

PETHREAD NTAPI PsGetNextProcessThread(PEPROCESS Owner, PETHREAD Thread)
{
    PLIST_ENTRY Entry = (Thread == NULL) ? Owner->ThreadListHead.Flink : Thread->ThreadListEntry.Flink;

    if (Thread != NULL)
        References[Thread - Threads]--;
    if (Entry == &Owner->ThreadListHead)
        return NULL;
    Thread = CONTAINING_RECORD(Entry, ETHREAD, ThreadListEntry);
    References[Thread - Threads]++;
    return Thread;
}

LONG_PTR FASTCALL ObfDereferenceObject(PVOID Object)
{
    PETHREAD Thread = Object;

    HOST_CHECK(Thread >= Threads && Thread < Threads + THREADS);
    return --References[Thread - Threads];
}

/* The record is filled between the count and the walk of the threads */
VOID NTAPI MmUpdateProcessCounters(PEPROCESS Target)
{
    if (Target == &Process)
        AddThread();
}

ULONG NTAPI PsGetProcessSessionId(PEPROCESS Target)
{
    return (Target == &Idle) ? 1 : 0;
}

VOID NTAPI MmQueryProcessVirtualSize(PEPROCESS Target, PSIZE_T Size, PSIZE_T Peak)
{
    (void)Target;
    *Size = *Peak = 0;
}

ULONG NTAPI ObGetProcessHandleCount(PEPROCESS Target)
{
    (void)Target;
    return 0;
}

int main(void)
{
    static ULONGLONG Buffer[0x1000];
    PSYSTEM_PROCESS_INFORMATION Info = (PSYSTEM_PROCESS_INFORMATION)Buffer;
    ULONG Length, i;

    InitializeListHead(&Process.ThreadListHead);
    AddThread();
    AddThread();
    HOST_CHECK(ExpQueryProcessInformation(Buffer, sizeof(Buffer), &Length, FALSE, FALSE, 0, TRUE) == STATUS_SUCCESS);
    while (Info->NextEntryOffset != 0)
        Info = (PSYSTEM_PROCESS_INFORMATION)((PUCHAR)Info + Info->NextEntryOffset);
    HOST_CHECK_MSG(Info->NumberOfThreads == 2, "%u threads", (unsigned)Info->NumberOfThreads);
    for (i = 0; i < THREADS; i++)
        HOST_CHECK_MSG(References[i] == 0, "thread %u keeps %d references", (unsigned)i, (int)References[i]);
    return HOST_CHECK_DONE();
}
