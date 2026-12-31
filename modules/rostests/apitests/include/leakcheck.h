/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Counts what a call leaves behind when it is repeated
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define LEAK_WARM_UP 16
#define LEAK_REPEATS 64
#define LEAK_ROUNDS 4

typedef struct _LEAK_COUNTS
{
    ULONG Blocks;
    ULONG Handles;
} LEAK_COUNTS;

/* Fails when it cannot see every block, so that a broken heap walk does not pass for a clean result */
static inline BOOL LeakCount(LEAK_COUNTS *Counts)
{
    PROCESS_HEAP_ENTRY Entry;
    HANDLE Heaps[64];
    DWORD Count, Error, i;

    Counts->Blocks = Counts->Handles = 0;
    Count = GetProcessHeaps(ARRAYSIZE(Heaps), Heaps);
    if (!Count || Count > ARRAYSIZE(Heaps))
    {
        ok(FALSE, "%lu heaps\n", Count);
        return FALSE;
    }
    for (i = 0; i < Count; i++)
    {
        if (!HeapLock(Heaps[i]))
        {
            ok(FALSE, "HeapLock failed with %lu\n", GetLastError());
            return FALSE;
        }
        Entry.lpData = NULL;
        SetLastError(ERROR_SUCCESS);
        while (HeapWalk(Heaps[i], &Entry))
        {
            if (Entry.wFlags & PROCESS_HEAP_ENTRY_BUSY)
                Counts->Blocks++;
        }
        Error = GetLastError();
        HeapUnlock(Heaps[i]);
        if (Error != ERROR_NO_MORE_ITEMS)
        {
            ok(FALSE, "HeapWalk ended with %lu\n", Error);
            return FALSE;
        }
    }
    if (!GetProcessHandleCount(GetCurrentProcess(), &Counts->Handles))
    {
        ok(FALSE, "GetProcessHandleCount failed with %lu\n", GetLastError());
        return FALSE;
    }
    return TRUE;
}

/* A leak shows in every round. What another thread or a growing cache keeps does not, so one clean round is enough. */
#define ok_no_leak(Call, Context) ok_no_leak_(__FILE__, __LINE__, Call, Context, #Call)

static inline void ok_no_leak_(const char *File, int Line, void (*Call)(void *), void *Context, const char *Name)
{
    LONG Blocks = MAXLONG, Handles = MAXLONG;
    LEAK_COUNTS Before, After;
    ULONG Round, i;

    for (i = 0; i < LEAK_WARM_UP; i++)
        Call(Context);
    for (Round = 0; Round < LEAK_ROUNDS && (Blocks > 0 || Handles > 0); Round++)
    {
        if (!LeakCount(&Before))
            return;
        for (i = 0; i < LEAK_REPEATS; i++)
            Call(Context);
        if (!LeakCount(&After))
            return;
        Blocks = min(Blocks, (LONG)(After.Blocks - Before.Blocks));
        Handles = min(Handles, (LONG)(After.Handles - Before.Handles));
    }
    ok_(File, Line)(Blocks <= 0, "%s left %ld heap blocks after %u calls\n", Name, Blocks, LEAK_REPEATS);
    ok_(File, Line)(Handles <= 0, "%s left %ld handles after %u calls\n", Name, Handles, LEAK_REPEATS);
}
