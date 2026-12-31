/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Counts what a call leaves behind when it is repeated
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define LEAK_WARM_UP 16
#define LEAK_REPEATS 64

typedef struct _LEAK_COUNTS
{
    ULONG Blocks;
    ULONG Handles;
} LEAK_COUNTS;

static inline LEAK_COUNTS LeakCount(void)
{
    LEAK_COUNTS Counts = { 0, 0 };
    PROCESS_HEAP_ENTRY Entry;
    HANDLE Heaps[64];
    DWORD Count, i;

    Count = GetProcessHeaps(ARRAYSIZE(Heaps), Heaps);
    ok(Count && Count <= ARRAYSIZE(Heaps), "%lu heaps\n", Count);
    for (i = 0; i < Count && i < ARRAYSIZE(Heaps); i++)
    {
        HeapLock(Heaps[i]);
        Entry.lpData = NULL;
        while (HeapWalk(Heaps[i], &Entry))
        {
            if (Entry.wFlags & PROCESS_HEAP_ENTRY_BUSY)
                Counts.Blocks++;
        }
        HeapUnlock(Heaps[i]);
    }
    ok(GetProcessHandleCount(GetCurrentProcess(), &Counts.Handles), "GetProcessHandleCount failed with %lu\n", GetLastError());
    return Counts;
}

/* One block or handle per call is a leak. Half of that leaves room for what other threads keep. */
#define ok_no_leak(Call, Context) ok_no_leak_(__FILE__, __LINE__, Call, Context, #Call)

static inline void ok_no_leak_(const char *File, int Line, void (*Call)(void *), void *Context, const char *Name)
{
    LEAK_COUNTS Before, After;
    LONG Blocks, Handles;
    ULONG i;

    for (i = 0; i < LEAK_WARM_UP; i++)
        Call(Context);
    Before = LeakCount();
    for (i = 0; i < LEAK_REPEATS; i++)
        Call(Context);
    After = LeakCount();
    Blocks = (LONG)(After.Blocks - Before.Blocks);
    Handles = (LONG)(After.Handles - Before.Handles);
    ok_(File, Line)(Blocks < LEAK_REPEATS / 2, "%s left %ld heap blocks after %u calls\n", Name, Blocks, LEAK_REPEATS);
    ok_(File, Line)(Handles < LEAK_REPEATS / 2, "%s left %ld handles after %u calls\n", Name, Handles, LEAK_REPEATS);
}
