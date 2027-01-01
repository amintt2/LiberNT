/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check that a deleted critical section releases its debug information
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <leakcheck.h>

static RTL_CRITICAL_SECTION Held[64];

static void InitializeAndDelete(void *Context)
{
    RTL_CRITICAL_SECTION Section;

    ok_ntstatus(RtlInitializeCriticalSectionEx(&Section, 0, RTL_CRITICAL_SECTION_FLAG_FORCE_DEBUG_INFO), STATUS_SUCCESS);
    if (Context)
        Section.DebugInfo->Spare[0] = (ULONG_PTR)Context;
    RtlDeleteCriticalSection(&Section);
}

static void DeleteStatic(void)
{
    RTL_CRITICAL_SECTION Section;
    PRTL_CRITICAL_SECTION_DEBUG Debug;
    LIST_ENTRY Foreign;
    ULONG i;

    Debug = RtlAllocateHeap(RtlGetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Debug));
    ok(Debug != NULL, "no memory\n");
    if (!Debug)
        return;
    /* A static section brings debug information of its own, in no list or in a list of its owner, and it stays there */
    for (i = 0; i < 3; i++)
    {
        RtlInitializeCriticalSection(&Section);
        Section.DebugInfo = Debug;
        Debug->CriticalSection = &Section;
        if (i == 1)
            InitializeListHead(&Debug->ProcessLocksList);
        InitializeListHead(&Foreign);
        if (i == 2)
            InsertTailList(&Foreign, &Debug->ProcessLocksList);
        ok_ntstatus(RtlDeleteCriticalSection(&Section), STATUS_SUCCESS);
        ok_ptr(Foreign.Flink, i == 2 ? &Debug->ProcessLocksList : &Foreign);
        ok_size_t(RtlSizeHeap(RtlGetProcessHeap(), 0, Debug), sizeof(*Debug));
    }
    ok(RtlFreeHeap(RtlGetProcessHeap(), 0, Debug), "the debug information was already freed\n");
}

START_TEST(CriticalSectionLeak)
{
    ULONG i;

    /* The first sections do not take their debug information from the heap */
    for (i = 0; i < ARRAYSIZE(Held); i++)
        RtlInitializeCriticalSectionEx(&Held[i], 0, RTL_CRITICAL_SECTION_FLAG_FORCE_DEBUG_INFO);

    ok_no_leak(InitializeAndDelete, NULL);
    ok_no_leak(InitializeAndDelete, "a name that fills the pointer");
    DeleteStatic();

    for (i = 0; i < ARRAYSIZE(Held); i++)
        RtlDeleteCriticalSection(&Held[i]);
}
