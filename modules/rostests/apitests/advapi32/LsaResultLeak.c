/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check that one LsaFreeMemory releases everything an LSA call returned
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <ntsecapi.h>
#include <sddl.h>
#include <strsafe.h>
#include <disposable.h>
#include <leakcheck.h>
#include <apitest_iathook.h>

static LSA_HANDLE Policy;
static PSID Administrators;

static void CheckInside(int Line, PVOID Root, PVOID Part, SIZE_T Size)
{
    SIZE_T Block = HeapSize(GetProcessHeap(), 0, Root);

    ok_(__FILE__, Line)(Block != (SIZE_T)-1 &&
                        (PUCHAR)Part >= (PUCHAR)Root &&
                        (PUCHAR)Part + Size <= (PUCHAR)Root + Block,
                        "%p is not part of the %Iu bytes at %p\n", Part, Block, Root);
}

#define ok_inside(Root, Part, Size) CheckInside(__LINE__, Root, Part, Size)

static void CheckDomains(PLSA_REFERENCED_DOMAIN_LIST Domains)
{
    ok(Domains != NULL && Domains->Entries == 1, "no domain\n");
    if (!Domains || Domains->Entries != 1)
        return;
    ok_inside(Domains, Domains->Domains, sizeof(*Domains->Domains));
    ok_inside(Domains, Domains->Domains[0].Name.Buffer, Domains->Domains[0].Name.Length);
    ok_inside(Domains, Domains->Domains[0].Sid, GetLengthSid(Domains->Domains[0].Sid));
    ok(IsValidSid(Domains->Domains[0].Sid), "bad domain SID\n");
}

static void LookupSids(void *Context)
{
    PLSA_REFERENCED_DOMAIN_LIST Domains = NULL;
    PLSA_TRANSLATED_NAME Names = NULL;

    ok_ntstatus(LsaLookupSids(Policy, 1, &Administrators, &Domains, &Names), STATUS_SUCCESS);
    CheckDomains(Domains);
    if (Names)
    {
        ok(Names[0].Use == SidTypeAlias, "Use %d\n", Names[0].Use);
        ok(Names[0].Name.Length != 0, "no name\n");
        ok_inside(Names, Names[0].Name.Buffer, Names[0].Name.Length);
    }
    LsaFreeMemory(Domains);
    LsaFreeMemory(Names);
}

static void LookupSids2(void *Context)
{
    PLSA_REFERENCED_DOMAIN_LIST Domains = NULL;
    PLSA_TRANSLATED_NAME Names = NULL;

    ok_ntstatus(LsaLookupSids2(Policy, 0, 1, &Administrators, &Domains, &Names), STATUS_SUCCESS);
    CheckDomains(Domains);
    LsaFreeMemory(Domains);
    LsaFreeMemory(Names);
}

static void LookupUnknownSid(void *Context)
{
    PLSA_REFERENCED_DOMAIN_LIST Domains = NULL;
    PLSA_TRANSLATED_NAME Names = NULL;
    PSID Sid = Context;

    ok_ntstatus(LsaLookupSids(Policy, 1, &Sid, &Domains, &Names), STATUS_NONE_MAPPED);
    LsaFreeMemory(Domains);
    LsaFreeMemory(Names);
}

static void LookupNames(void *Context)
{
    PLSA_REFERENCED_DOMAIN_LIST Domains = NULL;
    PLSA_TRANSLATED_SID Sids = NULL;
    PLSA_TRANSLATED_SID2 Sids2 = NULL;
    LSA_UNICODE_STRING Name;

    RtlInitUnicodeString(&Name, L"SYSTEM");
    ok_ntstatus(LsaLookupNames(Policy, 1, &Name, &Domains, &Sids), STATUS_SUCCESS);
    CheckDomains(Domains);
    LsaFreeMemory(Domains);
    LsaFreeMemory(Sids);

    Domains = NULL;
    ok_ntstatus(LsaLookupNames2(Policy, 0, 1, &Name, &Domains, &Sids2), STATUS_SUCCESS);
    CheckDomains(Domains);
    if (Sids2)
    {
        ok(IsWellKnownSid(Sids2[0].Sid, WinLocalSystemSid), "not the SYSTEM SID\n");
        ok_inside(Sids2, Sids2[0].Sid, GetLengthSid(Sids2[0].Sid));
    }
    LsaFreeMemory(Domains);
    LsaFreeMemory(Sids2);
}

static void QueryPolicy(void *Context)
{
    static const POLICY_INFORMATION_CLASS Classes[] =
    {
        PolicyAuditEventsInformation,
        PolicyPrimaryDomainInformation,
        PolicyAccountDomainInformation,
        PolicyLsaServerRoleInformation,
        PolicyDnsDomainInformation,
    };
    PPOLICY_ACCOUNT_DOMAIN_INFO Info;
    PVOID Buffer;
    NTSTATUS Status;
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Classes); i++)
    {
        Buffer = NULL;
        Status = LsaQueryInformationPolicy(Policy, Classes[i], &Buffer);
        ok(Status == STATUS_SUCCESS, "class %d: 0x%08lx\n", Classes[i], Status);
        if (Status == STATUS_SUCCESS && Classes[i] == PolicyAccountDomainInformation)
        {
            Info = Buffer;
            ok(IsValidSid(Info->DomainSid), "bad SID\n");
            ok_inside(Info, Info->DomainSid, GetLengthSid(Info->DomainSid));
            ok_inside(Info, Info->DomainName.Buffer, Info->DomainName.Length);
        }
        LsaFreeMemory(Buffer);
    }
}

static void Enumerate(void *Context)
{
    LSA_ENUMERATION_HANDLE Next = 0;
    PLSA_UNICODE_STRING Rights = NULL;
    PLSA_ENUMERATION_INFORMATION Accounts = NULL;
    LSA_UNICODE_STRING Right;
    PPOLICY_PRIVILEGE_DEFINITION Privileges = NULL;
    ULONG Count = 0, i;

    ok_ntstatus(LsaEnumeratePrivileges(Policy, &Next, (PVOID *)&Privileges, 0x10000, &Count), STATUS_SUCCESS);
    ok(Count > 20, "%lu privileges\n", Count);
    for (i = 0; i < Count; i++)
        ok_inside(Privileges, Privileges[i].Name.Buffer, Privileges[i].Name.Length);
    LsaFreeMemory(Privileges);

    ok_ntstatus(LsaEnumerateAccountRights(Policy, Administrators, &Rights, &Count), STATUS_SUCCESS);
    ok(Count != 0, "no rights\n");
    for (i = 0; i < Count; i++)
        ok_inside(Rights, Rights[i].Buffer, Rights[i].Length);
    LsaFreeMemory(Rights);

    RtlInitUnicodeString(&Right, L"SeBackupPrivilege");
    ok_ntstatus(LsaEnumerateAccountsWithUserRight(Policy, &Right, (PVOID *)&Accounts, &Count), STATUS_SUCCESS);
    ok(Count != 0, "no accounts\n");
    for (i = 0; i < Count; i++)
        ok_inside(Accounts, Accounts[i].Sid, GetLengthSid(Accounts[i].Sid));
    LsaFreeMemory(Accounts);
}

static void ReadPrivateData(void *Context)
{
    LSA_UNICODE_STRING Data;
    PLSA_UNICODE_STRING Read = NULL;

    RtlInitUnicodeString(&Data, L"value");
    ok_ntstatus(LsaRetrievePrivateData(Policy, Context, &Read), STATUS_SUCCESS);
    ok(Read != NULL, "no value\n");
    if (Read)
        ok(RtlEqualUnicodeString((PUNICODE_STRING)Read, (PUNICODE_STRING)&Data, FALSE), "got %wZ\n", Read);
    LsaFreeMemory(Read);
}

static NTSTATUS QueryPrivateData(PLSA_UNICODE_STRING Key)
{
    PLSA_UNICODE_STRING Read = NULL;
    NTSTATUS Status = LsaRetrievePrivateData(Policy, Key, &Read);

    LsaFreeMemory(Read);
    return Status;
}

static void TestPrivateData(void)
{
    LSA_UNICODE_STRING Key, Data;
    LARGE_INTEGER Counter;
    WCHAR Name[80];
    NTSTATUS Status;

    if (!IsDisposableMachine())
        return;

    QueryPerformanceCounter(&Counter);
    StringCchPrintfW(Name, ARRAYSIZE(Name), L"L$LsaResultLeak-%lx-%lx-%I64x", GetCurrentProcessId(), GetTickCount(), Counter.QuadPart);
    RtlInitUnicodeString(&Key, Name);
    RtlInitUnicodeString(&Data, L"value");

    /* Only a name that did not exist is ours to write and delete */
    Status = QueryPrivateData(&Key);
    ok_ntstatus(Status, STATUS_OBJECT_NAME_NOT_FOUND);
    if (Status != STATUS_OBJECT_NAME_NOT_FOUND)
        return;

    Status = LsaStorePrivateData(Policy, &Key, &Data);
    ok_ntstatus(Status, STATUS_SUCCESS);
    if (NT_SUCCESS(Status))
        ok_no_leak(ReadPrivateData, &Key);

    /* A failed store can leave a part behind */
    Status = LsaStorePrivateData(Policy, &Key, NULL);
    ok(Status == STATUS_SUCCESS || Status == STATUS_OBJECT_NAME_NOT_FOUND, "%ls was not deleted: 0x%08lx\n", Name, Status);
    ok_ntstatus(QueryPrivateData(&Key), STATUS_OBJECT_NAME_NOT_FOUND);
}

static void AccountNames(void *Context)
{
    WCHAR Name[256], Domain[256];
    BYTE Sid[SECURITY_MAX_SID_SIZE];
    DWORD NameSize = ARRAYSIZE(Name), DomainSize = ARRAYSIZE(Domain), SidSize = sizeof(Sid), Language;
    SID_NAME_USE Use;
    LUID Luid;

    ok(LookupAccountSidW(NULL, Administrators, Name, &NameSize, Domain, &DomainSize, &Use), "error %lu\n", GetLastError());
    DomainSize = ARRAYSIZE(Domain);
    ok(LookupAccountNameW(NULL, L"SYSTEM", Sid, &SidSize, Domain, &DomainSize, &Use), "error %lu\n", GetLastError());
    NameSize = ARRAYSIZE(Name);
    ok(GetUserNameW(Name, &NameSize), "error %lu\n", GetLastError());

    ok(LookupPrivilegeValueW(NULL, L"SeBackupPrivilege", &Luid), "error %lu\n", GetLastError());
    NameSize = ARRAYSIZE(Name);
    ok(LookupPrivilegeNameW(NULL, &Luid, Name, &NameSize), "error %lu\n", GetLastError());
    ok(!wcscmp(Name, L"SeBackupPrivilege"), "got %ls\n", Name);
    NameSize = ARRAYSIZE(Name);
    ok(LookupPrivilegeDisplayNameW(NULL, L"SeBackupPrivilege", Name, &NameSize, &Language), "error %lu\n", GetLastError());
    ok(Name[0] != 0, "no display name\n");
}

/* All results of advapi32.dll come from HeapAlloc. LsaFreeMemory uses RtlFreeHeap, its own cleanup uses HeapFree. */
#define MAX_BLOCKS 4096

static LPVOID (WINAPI *RealAlloc)(HANDLE, DWORD, SIZE_T);
static BOOL (WINAPI *RealFree)(HANDLE, DWORD, LPVOID);
static BOOLEAN (NTAPI *RealRtlFree)(PVOID, ULONG, PVOID);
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

static BOOL Forget(HANDLE Heap, PVOID Block)
{
    ULONG i;

    if (!Block)
        return TRUE;
    for (i = 0; i < Live; i++)
    {
        if (Blocks[i] == Block)
        {
            Blocks[i] = Blocks[--Live];
            return TRUE;
        }
    }
    if (HeapValidate(Heap, 0, Block))
        return TRUE;
    Twice++;
    return FALSE;
}

static BOOL WINAPI CountedFree(HANDLE Heap, DWORD Flags, LPVOID Block)
{
    return Forget(Heap, Block) && RealFree(Heap, Flags, Block);
}

static BOOLEAN NTAPI CountedRtlFree(PVOID Heap, ULONG Flags, PVOID Block)
{
    return Forget(Heap, Block) && RealRtlFree(Heap, Flags, Block);
}

static LSA_ENUMERATION_HANDLE Next;

static NTSTATUS SidsCall(PVOID *First, PVOID *Second)
{
    return LsaLookupSids(Policy, 1, &Administrators, (PLSA_REFERENCED_DOMAIN_LIST *)First, (PLSA_TRANSLATED_NAME *)Second);
}

static NTSTATUS Sids2Call(PVOID *First, PVOID *Second)
{
    return LsaLookupSids2(Policy, 0, 1, &Administrators, (PLSA_REFERENCED_DOMAIN_LIST *)First, (PLSA_TRANSLATED_NAME *)Second);
}

static NTSTATUS NamesCall(PVOID *First, PVOID *Second)
{
    LSA_UNICODE_STRING Name;

    RtlInitUnicodeString(&Name, L"SYSTEM");
    return LsaLookupNames(Policy, 1, &Name, (PLSA_REFERENCED_DOMAIN_LIST *)First, (PLSA_TRANSLATED_SID *)Second);
}

static NTSTATUS Names2Call(PVOID *First, PVOID *Second)
{
    LSA_UNICODE_STRING Name;

    RtlInitUnicodeString(&Name, L"SYSTEM");
    return LsaLookupNames2(Policy, 0, 1, &Name, (PLSA_REFERENCED_DOMAIN_LIST *)First, (PLSA_TRANSLATED_SID2 *)Second);
}

static NTSTATUS PolicyCall(PVOID *First, PVOID *Second)
{
    return LsaQueryInformationPolicy(Policy, PolicyAccountDomainInformation, First);
}

static NTSTATUS PrivilegesCall(PVOID *First, PVOID *Second)
{
    ULONG Count;

    Next = 0;
    return LsaEnumeratePrivileges(Policy, &Next, First, 0x10000, &Count);
}

static NTSTATUS RightsCall(PVOID *First, PVOID *Second)
{
    ULONG Count;

    return LsaEnumerateAccountRights(Policy, Administrators, (PLSA_UNICODE_STRING *)First, &Count);
}

static NTSTATUS UserCall(PVOID *First, PVOID *Second)
{
    return LsaGetUserName((PUNICODE_STRING *)First, (PUNICODE_STRING *)Second);
}

static const struct
{
    PCSTR Name;
    NTSTATUS (*Call)(PVOID *First, PVOID *Second);
    ULONG Packed; /* results that advapi32.dll builds after the RPC call */
} Calls[] =
{
    { "LsaLookupSids", SidsCall, 2 },
    { "LsaLookupSids2", Sids2Call, 2 },
    { "LsaLookupNames", NamesCall, 1 },
    { "LsaLookupNames2", Names2Call, 2 },
    { "LsaQueryInformationPolicy", PolicyCall, 1 },
    { "LsaEnumeratePrivileges", PrivilegesCall, 1 },
    { "LsaEnumerateAccountRights", RightsCall, 1 },
    { "LsaGetUserName", UserCall, 2 },
};

static void TestNoMemory(void)
{
    PVOID First, Second;
    NTSTATUS Status;
    ULONG Total, Fail, i;

    for (i = 0; i < ARRAYSIZE(Calls); i++)
    {
        First = Second = NULL;
        Live = Twice = Allocations = FailAt = 0;
        Status = Calls[i].Call(&First, &Second);
        Total = Allocations;
        ok(Status == STATUS_SUCCESS, "%s: 0x%08lx\n", Calls[i].Name, Status);
        ok(Total > Calls[i].Packed, "%s: %lu allocations\n", Calls[i].Name, Total);
        LsaFreeMemory(First);
        LsaFreeMemory(Second);
        ok(Live == 0 && Twice == 0, "%s: %lu blocks kept, %lu freed twice\n", Calls[i].Name, Live, Twice);

        for (Fail = 1; Fail <= Total; Fail++)
        {
            First = Second = NULL;
            Live = Twice = Allocations = 0;
            FailAt = Fail;
            Status = Calls[i].Call(&First, &Second);
            FailAt = 0;
            ok(!NT_SUCCESS(Status), "%s, allocation %lu of %lu: 0x%08lx\n", Calls[i].Name, Fail, Total, Status);
            ok(!First && !Second, "%s, allocation %lu of %lu: results %p, %p\n", Calls[i].Name, Fail, Total, First, Second);
            ok(Twice == 0, "%s, allocation %lu of %lu: %lu blocks freed twice\n", Calls[i].Name, Fail, Total, Twice);
            if (Fail > Total - Calls[i].Packed)
            {
                ok_ntstatus(Status, STATUS_NO_MEMORY);
                ok(Live == 0, "%s, allocation %lu of %lu: %lu blocks kept\n", Calls[i].Name, Fail, Total, Live);
                if (Calls[i].Call == PrivilegesCall)
                    ok(Next == 0, "the enumeration went on to %lu without a result\n", Next);
            }
            else if (Live)
            {
                trace("%s, allocation %lu of %lu: %lu blocks kept by the RPC call\n", Calls[i].Name, Fail, Total, Live);
            }
        }
    }
}

static void HookNoMemory(void)
{
    HMODULE Advapi = GetModuleHandleW(L"advapi32.dll");
    BOOL Alloc, Free, RtlFree;

    Alloc = RedirectIat(Advapi, "kernelbase.dll", "HeapAlloc", (ULONG_PTR)CountedAlloc, (ULONG_PTR *)&RealAlloc);
    Free = RedirectIat(Advapi, "kernelbase.dll", "HeapFree", (ULONG_PTR)CountedFree, (ULONG_PTR *)&RealFree);
    RtlFree = RedirectIat(Advapi, "ntdll.dll", "RtlFreeHeap", (ULONG_PTR)CountedRtlFree, (ULONG_PTR *)&RealRtlFree);
    if (Alloc && Free && RtlFree)
        TestNoMemory();
    else
        skip("The allocations of advapi32.dll cannot be counted\n");
    if (Alloc)
        RestoreIat(Advapi, "kernelbase.dll", "HeapAlloc", (ULONG_PTR)RealAlloc);
    if (Free)
        RestoreIat(Advapi, "kernelbase.dll", "HeapFree", (ULONG_PTR)RealFree);
    if (RtlFree)
        RestoreIat(Advapi, "ntdll.dll", "RtlFreeHeap", (ULONG_PTR)RealRtlFree);
}

START_TEST(LsaResultLeak)
{
    LSA_OBJECT_ATTRIBUTES Attributes = { sizeof(Attributes) };
    PSID Unknown = NULL;

    ok_ntstatus(LsaOpenPolicy(NULL, &Attributes, POLICY_ALL_ACCESS, &Policy), STATUS_SUCCESS);
    ok(ConvertStringSidToSidW(L"S-1-5-32-544", &Administrators), "error %lu\n", GetLastError());
    ok(ConvertStringSidToSidW(L"S-1-15-2-3", &Unknown), "error %lu\n", GetLastError());
    if (!Policy || !Administrators || !Unknown)
        return;

    ok_no_leak(LookupSids, NULL);
    ok_no_leak(LookupSids2, NULL);
    ok_no_leak(LookupUnknownSid, Unknown);
    ok_no_leak(LookupNames, NULL);
    ok_no_leak(QueryPolicy, NULL);
    ok_no_leak(Enumerate, NULL);
    ok_no_leak(AccountNames, NULL);
    HookNoMemory();
    TestPrivateData();

    LocalFree(Unknown);
    LocalFree(Administrators);
    LsaClose(Policy);
}
