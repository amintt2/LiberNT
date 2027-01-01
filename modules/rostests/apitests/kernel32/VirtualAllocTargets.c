/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test for VirtualAlloc with PAGE_TARGETS_INVALID
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

START_TEST(VirtualAllocTargets)
{
    static const DWORD Protections[] = { PAGE_EXECUTE, PAGE_EXECUTE_READ, PAGE_EXECUTE_READWRITE };
    MEMORY_BASIC_INFORMATION Info;
    PVOID Memory;
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Protections); i++)
    {
        SetLastError(0xdeadbeef);
        Memory = VirtualAlloc(NULL, 0x3000, MEM_RESERVE | MEM_COMMIT, Protections[i] | PAGE_TARGETS_INVALID);
        ok(Memory != NULL, "%#lx: error %lu\n", Protections[i], GetLastError());
        if (!Memory)
            continue;
        ok(VirtualQuery(Memory, &Info, sizeof(Info)) == sizeof(Info), "%#lx: error %lu\n", Protections[i], GetLastError());
        ok_hex(Info.State, MEM_COMMIT);
        ok(Info.RegionSize == 0x3000, "%#lx: %#Ix bytes\n", Protections[i], (UINT_PTR)Info.RegionSize);
        ok(VirtualFree(Memory, 0, MEM_RELEASE), "%#lx: error %lu\n", Protections[i], GetLastError());
    }
}
