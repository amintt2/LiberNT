/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Counts the heap allocations of one thread and lets one of them fail
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

static PVOID (WINAPI *RealAlloc)(HANDLE, ULONG, SIZE_T);
static PVOID (WINAPI *RealReAlloc)(HANDLE, ULONG, PVOID, SIZE_T);
static BOOL (WINAPI *RealFree)(HANDLE, ULONG, PVOID);

static PVOID Live[4096];
static ULONG LiveCount, AllocationCount, FailingAllocation, CountedThread;
static BOOL HasFailed;

static BOOL MustFail(void)
{
    if (GetCurrentThreadId() != CountedThread || ++AllocationCount != FailingAllocation)
        return FALSE;
    HasFailed = TRUE;
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return TRUE;
}

static void Remember(PVOID Block)
{
    if (Block && GetCurrentThreadId() == CountedThread && LiveCount < RTL_NUMBER_OF(Live))
        Live[LiveCount++] = Block;
}

static void Forget(PVOID Block)
{
    ULONG Index;

    if (!Block || GetCurrentThreadId() != CountedThread)
        return;
    for (Index = LiveCount; Index-- > 0;)
    {
        if (Live[Index] == Block)
        {
            Live[Index] = Live[--LiveCount];
            return;
        }
    }
}

static PVOID WINAPI CountingAlloc(HANDLE Heap, ULONG Flags, SIZE_T Size)
{
    PVOID Block = MustFail() ? NULL : RealAlloc(Heap, Flags, Size);

    Remember(Block);
    return Block;
}

static PVOID WINAPI CountingReAlloc(HANDLE Heap, ULONG Flags, PVOID Old, SIZE_T Size)
{
    PVOID Block = MustFail() ? NULL : RealReAlloc(Heap, Flags, Old, Size);

    if (Block)
    {
        Forget(Old);
        Remember(Block);
    }
    return Block;
}

static BOOL WINAPI CountingFree(HANDLE Heap, ULONG Flags, PVOID Block)
{
    Forget(Block);
    return RealFree(Heap, Flags, Block);
}

/* Sends the heap calls of a module to the functions above */
static ULONG WatchModule(HMODULE Module)
{
    static const struct { const char *Name; PVOID Function; } Calls[] = {
        { "HeapAlloc", CountingAlloc }, { "RtlAllocateHeap", CountingAlloc }, { "HeapReAlloc", CountingReAlloc },
        { "RtlReAllocateHeap", CountingReAlloc }, { "HeapFree", CountingFree }, { "RtlFreeHeap", CountingFree } };
    BYTE *Base = (BYTE *)Module;
    IMAGE_NT_HEADERS *Headers;
    IMAGE_IMPORT_DESCRIPTOR *Import;
    IMAGE_THUNK_DATA *Name, *Entry;
    ULONG Index, Count = 0;
    DWORD Old;

    if (!Module)
        return 0;
    Headers = (IMAGE_NT_HEADERS *)(Base + ((IMAGE_DOS_HEADER *)Base)->e_lfanew);
    if (!Headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress)
        return 0;
    Import = (IMAGE_IMPORT_DESCRIPTOR *)(Base + Headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    for (; Import->Name; Import++)
    {
        if (!Import->OriginalFirstThunk)
            continue;
        Name = (IMAGE_THUNK_DATA *)(Base + Import->OriginalFirstThunk);
        Entry = (IMAGE_THUNK_DATA *)(Base + Import->FirstThunk);
        for (; Name->u1.AddressOfData; Name++, Entry++)
        {
            if (IMAGE_SNAP_BY_ORDINAL(Name->u1.Ordinal))
                continue;
            for (Index = 0; Index < RTL_NUMBER_OF(Calls); Index++)
            {
                if (strcmp((char *)((IMAGE_IMPORT_BY_NAME *)(Base + Name->u1.AddressOfData))->Name, Calls[Index].Name))
                    continue;
                if (VirtualProtect(Entry, sizeof(*Entry), PAGE_READWRITE, &Old))
                {
                    Entry->u1.Function = (ULONG_PTR)Calls[Index].Function;
                    VirtualProtect(Entry, sizeof(*Entry), Old, &Old);
                    Count++;
                }
            }
        }
    }
    return Count;
}

static BOOL WatchAllocations(void)
{
    HMODULE Ntdll = GetModuleHandleW(L"ntdll.dll");
    ULONG Count;

    RealAlloc = (PVOID)GetProcAddress(Ntdll, "RtlAllocateHeap");
    RealReAlloc = (PVOID)GetProcAddress(Ntdll, "RtlReAllocateHeap");
    RealFree = (PVOID)GetProcAddress(Ntdll, "RtlFreeHeap");
    Count = WatchModule(GetModuleHandleW(L"wldap32.dll")) + WatchModule(GetModuleHandleW(L"msvcrt.dll")) + WatchModule(GetModuleHandleW(L"ucrtbase.dll"));
    return Count >= 2;
}

/* The allocation with this number fails; 0 for none */
static void StartCounting(ULONG Failing)
{
    LiveCount = AllocationCount = 0;
    FailingAllocation = Failing;
    HasFailed = FALSE;
    CountedThread = GetCurrentThreadId();
}

static void StopCounting(void)
{
    CountedThread = 0;
}
