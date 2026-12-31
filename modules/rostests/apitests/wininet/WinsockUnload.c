/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Unloading Winsock gives back its TLS index and its handles
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>

#define ROUNDS 20

static UINT
CountFreeTlsIndexes(VOID)
{
    static DWORD Indexes[TLS_MINIMUM_AVAILABLE + 1024];
    UINT Count = 0, Index;

    while (Count < _countof(Indexes) && (Indexes[Count] = TlsAlloc()) != TLS_OUT_OF_INDEXES)
        ++Count;
    for (Index = 0; Index < Count; ++Index)
        TlsFree(Indexes[Index]);
    return Count;
}

static BOOL
LoadAndUnload(UINT Round)
{
    HMODULE Module = LoadLibraryW(L"ws2_32.dll");

    ok(Module != NULL, "Round %u: not loaded: %lu\n", Round, GetLastError());
    if (!Module)
        return FALSE;
    ok(FreeLibrary(Module), "Round %u: not freed: %lu\n", Round, GetLastError());
    Module = GetModuleHandleW(L"ws2_32.dll");
    ok(Module == NULL, "Round %u: still loaded\n", Round);
    return Module == NULL;
}

START_TEST(WinsockUnload)
{
    DWORD HandlesBefore = 0, HandlesAfter = 0;
    UINT IndexesBefore, IndexesAfter, Round;

    if (GetModuleHandleW(L"ws2_32.dll"))
    {
        skip("Winsock is loaded already\n");
        return;
    }
    if (!LoadAndUnload(0))
        return;
    IndexesBefore = CountFreeTlsIndexes();
    GetProcessHandleCount(GetCurrentProcess(), &HandlesBefore);
    for (Round = 1; Round <= ROUNDS; ++Round)
    {
        if (!LoadAndUnload(Round))
            return;
    }
    IndexesAfter = CountFreeTlsIndexes();
    GetProcessHandleCount(GetCurrentProcess(), &HandlesAfter);
    ok(IndexesAfter == IndexesBefore, "%u of %u TLS indexes are left\n", IndexesAfter, IndexesBefore);
    ok(HandlesAfter < HandlesBefore + ROUNDS, "%lu handles became %lu\n", HandlesBefore, HandlesAfter);
}
