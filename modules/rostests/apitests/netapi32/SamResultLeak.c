/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check who frees the SAM results of the user queries, also when memory runs out
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>

#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <ndk/rtlfuncs.h>
#include <lmcons.h>
#include <lmaccess.h>
#include <lmapibuf.h>
#include <lmerr.h>
#include <ntsam.h>
#include <apitest_iathook.h>

#define MAX_BLOCKS 4096
#define UNKNOWN_RID 0x3FFFFFF0

typedef LPVOID (WINAPI *HEAP_ALLOC)(HANDLE, DWORD, SIZE_T);
typedef BOOL (WINAPI *HEAP_FREE)(HANDLE, DWORD, LPVOID);

/* Every result and every RPC buffer of samlib.dll comes from these two functions */
static HEAP_ALLOC RealAlloc;
static HEAP_FREE RealFree;
static PVOID Blocks[MAX_BLOCKS];
static ULONG Live, Twice, Allocations, FailAt;

static LPVOID WINAPI CountedAlloc(HANDLE Heap, DWORD Flags, SIZE_T Size)
{
    PVOID Block;

    if (++Allocations == FailAt || Live == MAX_BLOCKS)
        return NULL;
    Block = RealAlloc(Heap, Flags, Size);
    if (Block)
        Blocks[Live++] = Block;
    return Block;
}

static BOOL WINAPI CountedFree(HANDLE Heap, DWORD Flags, LPVOID Block)
{
    ULONG i;

    if (!Block)
        return TRUE;
    for (i = 0; i < Live; i++)
    {
        if (Blocks[i] == Block)
        {
            Blocks[i] = Blocks[--Live];
            return RealFree(Heap, Flags, Block);
        }
    }
    /* Freed twice: count it and leave the heap alone */
    Twice++;
    return FALSE;
}

static NET_API_STATUS GetLocalGroups(ULONG Level, PVOID *Buffer)
{
    DWORD Read = 0, Total = 0;

    return NetUserGetLocalGroups(NULL, L"Administrator", Level, 0, (LPBYTE *)Buffer, MAX_PREFERRED_LENGTH, &Read, &Total);
}

static NET_API_STATUS GetModals(ULONG Level, PVOID *Buffer)
{
    return NetUserModalsGet(NULL, Level, (LPBYTE *)Buffer);
}

static NET_API_STATUS QueryDisplay(ULONG Level, PVOID *Buffer)
{
    DWORD Count = 0;

    return NetQueryDisplayInformation(NULL, Level, 0, 100, MAX_PREFERRED_LENGTH, &Count, Buffer);
}

static void TestQuery(PCSTR Name, NET_API_STATUS (*Query)(ULONG, PVOID *), ULONG Level)
{
    NET_API_STATUS Status;
    PVOID Buffer = NULL;

    Live = Twice = Allocations = FailAt = 0;
    Status = Query(Level, &Buffer);
    ok(Status == NERR_Success, "%s(%lu) returned %lu\n", Name, Level, Status);
    if (!Allocations)
        trace("%s(%lu) had no SAM result\n", Name, Level);
    ok(Live == 0, "%s(%lu) kept %lu of %lu SAM blocks\n", Name, Level, Live, Allocations);
    ok(Twice == 0, "%s(%lu) freed %lu SAM blocks twice\n", Name, Level, Twice);
    if (Buffer)
        NetApiBufferFree(Buffer);
}

static void TestQueryNoMemory(void)
{
    NET_API_STATUS Status;
    PVOID Buffer;
    ULONG Fail;

    for (Fail = 1; Fail < MAX_BLOCKS; Fail++)
    {
        Live = Twice = Allocations = 0;
        FailAt = Fail;
        Buffer = NULL;
        Status = GetLocalGroups(0, &Buffer);
        if (Buffer)
            NetApiBufferFree(Buffer);
        if (Allocations < Fail)
            break;
        ok(Status != NERR_Success, "Allocation %lu failed unseen\n", Fail);
        ok(Twice == 0, "Allocation %lu: %lu SAM blocks freed twice\n", Fail, Twice);
    }
    FailAt = 0;
    ok(Fail > 1 && Fail < MAX_BLOCKS, "Stopped at allocation %lu\n", Fail);
    ok_long(Status, NERR_Success);
}

static void TestLookupNoMemory(SAM_HANDLE Domain)
{
    ULONG Rids[] = { DOMAIN_ALIAS_RID_ADMINS, DOMAIN_ALIAS_RID_USERS, UNKNOWN_RID };
    PUNICODE_STRING Names;
    PSID_NAME_USE Use;
    ULONG Fail, i, OwnFailures = 0;
    NTSTATUS Status;

    for (Fail = 1; Fail < MAX_BLOCKS; Fail++)
    {
        Live = Twice = Allocations = 0;
        FailAt = Fail;
        Names = (PVOID)1;
        Use = (PVOID)1;
        Status = SamLookupIdsInDomain(Domain, RTL_NUMBER_OF(Rids), Rids, &Names, &Use);
        if (Allocations < Fail)
            break;
        ok(!NT_SUCCESS(Status), "Allocation %lu: status %08lx\n", Fail, Status);
        ok(Names == NULL && Use == NULL, "Allocation %lu: names %p, use %p\n", Fail, Names, Use);
        ok(Twice == 0, "Allocation %lu: %lu blocks freed twice\n", Fail, Twice);
        if (Status == STATUS_INSUFFICIENT_RESOURCES)
        {
            OwnFailures++;
            ok(Live == 0, "Allocation %lu: %lu blocks kept\n", Fail, Live);
        }
    }
    FailAt = 0;
    ok(OwnFailures == RTL_NUMBER_OF(Rids) + 2, "%lu failures in the copy\n", OwnFailures);
    ok_hex(Status, STATUS_SOME_NOT_MAPPED);
    if (NT_SUCCESS(Status) && Fail < MAX_BLOCKS)
    {
        ok(Use[0] == SidTypeAlias && Use[1] == SidTypeAlias && Use[2] == SidTypeUnknown,
           "Types %d, %d, %d\n", Use[0], Use[1], Use[2]);
        ok(Names[0].Length != 0 && Names[1].Length != 0 && Names[2].Length == 0,
           "Lengths %u, %u, %u\n", Names[0].Length, Names[1].Length, Names[2].Length);
        for (i = 0; i < RTL_NUMBER_OF(Rids); i++)
            SamFreeMemory(Names[i].Buffer);
        SamFreeMemory(Names);
        SamFreeMemory(Use);
        ok(Live == 0 && Twice == 0, "%lu blocks kept, %lu freed twice\n", Live, Twice);
    }
}

static void TestLookupUnknown(SAM_HANDLE Domain)
{
    UNICODE_STRING Name = RTL_CONSTANT_STRING(L"No such alias");
    ULONG Rid = UNKNOWN_RID;
    PUNICODE_STRING Names = (PVOID)1;
    PSID_NAME_USE Use = (PVOID)1;
    PULONG Rids = (PVOID)1;

    Live = Twice = Allocations = FailAt = 0;
    ok_hex(SamLookupIdsInDomain(Domain, 1, &Rid, &Names, &Use), STATUS_NONE_MAPPED);
    ok(Names == NULL && Use == NULL, "Names %p, use %p\n", Names, Use);
    Use = (PVOID)1;
    ok_hex(SamLookupNamesInDomain(Domain, 1, &Name, &Rids, &Use), STATUS_NONE_MAPPED);
    ok(Rids == NULL && Use == NULL, "RIDs %p, use %p\n", Rids, Use);
    ok(Live == 0 && Twice == 0, "%lu blocks kept, %lu freed twice\n", Live, Twice);
}

static void TestLookupNamesNoMemory(SAM_HANDLE Domain)
{
    UNICODE_STRING Name = RTL_CONSTANT_STRING(L"Administrators");
    PSID_NAME_USE Use;
    PULONG Rids;
    ULONG Fail;
    NTSTATUS Status;

    for (Fail = 1; Fail < MAX_BLOCKS; Fail++)
    {
        Live = Twice = Allocations = 0;
        FailAt = Fail;
        Rids = (PVOID)1;
        Use = (PVOID)1;
        Status = SamLookupNamesInDomain(Domain, 1, &Name, &Rids, &Use);
        if (Allocations < Fail)
            break;
        ok(!NT_SUCCESS(Status), "Allocation %lu: status %08lx\n", Fail, Status);
        ok(Rids == NULL && Use == NULL, "Allocation %lu: RIDs %p, use %p\n", Fail, Rids, Use);
        ok(Twice == 0, "Allocation %lu: %lu blocks freed twice\n", Fail, Twice);
    }
    FailAt = 0;
    ok_hex(Status, STATUS_SUCCESS);
    if (NT_SUCCESS(Status) && Fail < MAX_BLOCKS)
    {
        ok_long(Rids[0], DOMAIN_ALIAS_RID_ADMINS);
        SamFreeMemory(Rids);
        SamFreeMemory(Use);
    }
}

START_TEST(SamResultLeak)
{
    SID BuiltinSid = { SID_REVISION, 1, { SECURITY_NT_AUTHORITY }, { SECURITY_BUILTIN_DOMAIN_RID } };
    HMODULE Samlib = GetModuleHandleW(L"samlib.dll");
    SAM_HANDLE Server = NULL, Domain = NULL;
    NTSTATUS Status;
    ULONG Level;

    if (!RedirectIat(Samlib, "kernel32.dll", "HeapAlloc", (ULONG_PTR)CountedAlloc, (ULONG_PTR *)&RealAlloc))
    {
        skip("The allocations of samlib.dll cannot be counted\n");
        return;
    }
    if (!RedirectIat(Samlib, "kernel32.dll", "HeapFree", (ULONG_PTR)CountedFree, (ULONG_PTR *)&RealFree))
    {
        skip("The frees of samlib.dll cannot be counted\n");
        RestoreIat(Samlib, "kernel32.dll", "HeapAlloc", (ULONG_PTR)RealAlloc);
        return;
    }

    TestQuery("NetUserGetLocalGroups", GetLocalGroups, 0);
    for (Level = 0; Level < 4; Level++)
        TestQuery("NetUserModalsGet", GetModals, Level);
    for (Level = 1; Level < 4; Level++)
        TestQuery("NetQueryDisplayInformation", QueryDisplay, Level);
    TestQueryNoMemory();

    Status = SamConnect(NULL, &Server, SAM_SERVER_CONNECT | SAM_SERVER_LOOKUP_DOMAIN, NULL);
    ok_hex(Status, STATUS_SUCCESS);
    if (NT_SUCCESS(Status))
    {
        Status = SamOpenDomain(Server, DOMAIN_LOOKUP, &BuiltinSid, &Domain);
        ok_hex(Status, STATUS_SUCCESS);
    }
    if (NT_SUCCESS(Status))
    {
        TestLookupNoMemory(Domain);
        TestLookupUnknown(Domain);
        TestLookupNamesNoMemory(Domain);
    }
    if (Domain)
        SamCloseHandle(Domain);
    if (Server)
        SamCloseHandle(Server);

    RestoreIat(Samlib, "kernel32.dll", "HeapFree", (ULONG_PTR)RealFree);
    RestoreIat(Samlib, "kernel32.dll", "HeapAlloc", (ULONG_PTR)RealAlloc);
}
