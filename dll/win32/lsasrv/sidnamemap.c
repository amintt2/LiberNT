/*
 * PROJECT:     LiberNT Local Security Authority Server
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     SID to name mappings that trusted programs register
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "lsasrv.h"
#include "sidnamemap_s.h"

static LIST_ENTRY MappingList = { &MappingList, &MappingList };
static RTL_SRWLOCK MappingLock = RTL_SRWLOCK_INIT;

VOID
LsapSidNameMappingInit(VOID)
{
    RPC_STATUS Status;

    Status = RpcServerRegisterIf(sidnamemap_v1_0_s_ifspec, NULL, NULL);
    if (Status != RPC_S_OK)
        WARN("RpcServerRegisterIf() failed (Status %lx)\n", Status);
}

static
NTSTATUS
CheckTcbPrivilege(VOID)
{
    PRIVILEGE_SET Privileges = { 1, PRIVILEGE_SET_ALL_NECESSARY };
    HANDLE Token;
    BOOLEAN Held;
    NTSTATUS Status;

    Status = I_RpcMapWin32Status(RpcImpersonateClient(NULL));
    if (!NT_SUCCESS(Status))
        return Status;
    Status = NtOpenThreadToken(NtCurrentThread(), TOKEN_QUERY, TRUE, &Token);
    RpcRevertToSelf();
    if (!NT_SUCCESS(Status))
        return Status;

    Privileges.Privilege[0].Luid.LowPart = SE_TCB_PRIVILEGE;
    Status = NtPrivilegeCheck(Token, &Privileges, &Held);
    NtClose(Token);
    if (NT_SUCCESS(Status) && !Held)
        Status = STATUS_PRIVILEGE_NOT_HELD;
    return Status;
}

static
BOOLEAN
IsValidName(
    _In_ PRPC_UNICODE_STRING Name)
{
    return Name->Length % sizeof(WCHAR) == 0 && Name->Length <= MAXUSHORT - 1 - sizeof(WCHAR) && (Name->Buffer || !Name->Length);
}

static
PLSAP_SID_MAPPING
FindName(
    _In_opt_ PCUNICODE_STRING DomainName,
    _In_ PCUNICODE_STRING Name)
{
    PLSAP_SID_MAPPING Mapping;
    PLIST_ENTRY ListEntry;

    for (ListEntry = MappingList.Flink; ListEntry != &MappingList; ListEntry = ListEntry->Flink)
    {
        Mapping = CONTAINING_RECORD(ListEntry, LSAP_SID_MAPPING, ListEntry);
        if (!Mapping->Domain == !DomainName && RtlEqualUnicodeString(Name, &Mapping->Name, TRUE) &&
            (!DomainName || RtlEqualUnicodeString(DomainName, &Mapping->Domain->Name, TRUE)))
        {
            return Mapping;
        }
    }
    return NULL;
}

static
PLSAP_SID_MAPPING
FindSid(
    _In_ PSID Sid)
{
    PLSAP_SID_MAPPING Mapping;
    PLIST_ENTRY ListEntry;

    for (ListEntry = MappingList.Flink; ListEntry != &MappingList; ListEntry = ListEntry->Flink)
    {
        Mapping = CONTAINING_RECORD(ListEntry, LSAP_SID_MAPPING, ListEntry);
        if (RtlEqualSid(Sid, Mapping->Sid))
            return Mapping;
    }
    return NULL;
}

/* All names of a request are searched under one lock, so the answer never mixes a removed domain with its successor */
VOID
LsapReferenceMappedNames(
    _In_ ULONG Count,
    _In_reads_(Count) PRPC_UNICODE_STRING DomainNames,
    _In_reads_(Count) PRPC_UNICODE_STRING AccountNames,
    _In_reads_(Count) PLSAPR_TRANSLATED_SID_EX2 Sids,
    _Out_writes_(Count) PLSAP_SID_MAPPING *Mappings)
{
    ULONG i;

    RtlAcquireSRWLockShared(&MappingLock);
    for (i = 0; i < Count; i++)
    {
        Mappings[i] = NULL;
        if (Sids[i].Use == SidTypeUnknown && !IsListEmpty(&MappingList))
            Mappings[i] = FindName(DomainNames[i].Length ? (PUNICODE_STRING)&DomainNames[i] : NULL, (PUNICODE_STRING)&AccountNames[i]);
        if (Mappings[i])
            InterlockedIncrement(&Mappings[i]->References);
    }
    RtlReleaseSRWLockShared(&MappingLock);
}

VOID
LsapReferenceMappedSids(
    _In_ PLSAPR_SID_ENUM_BUFFER Sids,
    _In_ PLSAPR_TRANSLATED_NAME_EX Names,
    _Out_writes_(Sids->Entries) PLSAP_SID_MAPPING *Mappings)
{
    ULONG i;

    RtlAcquireSRWLockShared(&MappingLock);
    for (i = 0; i < Sids->Entries; i++)
    {
        Mappings[i] = NULL;
        if (Names[i].Use == SidTypeUnknown && !IsListEmpty(&MappingList))
            Mappings[i] = FindSid(Sids->SidInfo[i].Sid);
        if (Mappings[i])
            InterlockedIncrement(&Mappings[i]->References);
    }
    RtlReleaseSRWLockShared(&MappingLock);
}

VOID
LsapDereferenceMapping(
    _In_ PLSAP_SID_MAPPING Mapping)
{
    PLSAP_SID_MAPPING Domain;

    while (Mapping && !InterlockedDecrement(&Mapping->References))
    {
        Domain = Mapping->Domain;
        RtlFreeHeap(RtlGetProcessHeap(), 0, Mapping);
        Mapping = Domain;
    }
}

static
NTSTATUS
InsertMapping(
    _Inout_ PLSAP_SID_MAPPING Mapping,
    _In_ PUNICODE_STRING DomainName,
    _In_ BOOLEAN IsAccount,
    _Out_ DWORD *MappingError)
{
    PLSAP_SID_MAPPING Domain = NULL;

    if (IsAccount)
    {
        Domain = FindName(NULL, DomainName);
        if (!Domain)
        {
            *MappingError = LsaSidNameMappingOperation_DomainNotFound;
            return STATUS_NO_SUCH_DOMAIN;
        }
        if (!LsapIsPrefixSid(Domain->Sid, Mapping->Sid))
        {
            *MappingError = LsaSidNameMappingOperation_DomainSidPrefixMismatch;
            return STATUS_INVALID_SID;
        }
    }
    if (FindName(IsAccount ? DomainName : NULL, &Mapping->Name))
    {
        *MappingError = LsaSidNameMappingOperation_NameCollision;
        return STATUS_INVALID_PARAMETER;
    }
    if (FindSid(Mapping->Sid))
    {
        *MappingError = LsaSidNameMappingOperation_SidCollision;
        return STATUS_INVALID_PARAMETER;
    }

    if (Domain)
        InterlockedIncrement(&Domain->References);
    Mapping->Domain = Domain;
    InsertTailList(&MappingList, &Mapping->ListEntry);
    *MappingError = LsaSidNameMappingOperation_Success;
    return STATUS_SUCCESS;
}

static
NTSTATUS
AddMapping(
    _In_ PUNICODE_STRING DomainName,
    _In_ PUNICODE_STRING AccountName,
    _In_opt_ PSID Sid,
    _Inout_ DWORD *MappingError)
{
    PUNICODE_STRING Name = AccountName->Length ? AccountName : DomainName;
    PLSAP_SID_MAPPING Mapping;
    ULONG SidLength;
    NTSTATUS Status;

    if (!Sid || !RtlValidSid(Sid) || !*RtlSubAuthorityCountSid(Sid) ||
        !RtlEqualMemory(RtlIdentifierAuthoritySid(Sid), &NtAuthority, sizeof(NtAuthority)) ||
        *RtlSubAuthoritySid(Sid, 0) < SECURITY_SERVICE_ID_BASE_RID || *RtlSubAuthoritySid(Sid, 0) > SECURITY_MAX_BASE_RID)
    {
        return STATUS_INVALID_PARAMETER;
    }
    if (!AccountName->Length && LsapIsReservedDomainName(DomainName))
    {
        *MappingError = LsaSidNameMappingOperation_NameCollision;
        return STATUS_INVALID_PARAMETER;
    }
    if (LsapLookupWellKnownSid(Sid))
    {
        *MappingError = LsaSidNameMappingOperation_SidCollision;
        return STATUS_INVALID_PARAMETER;
    }

    SidLength = RtlLengthSid(Sid);
    Mapping = RtlAllocateHeap(RtlGetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Mapping) + SidLength + Name->Length + sizeof(WCHAR));
    if (!Mapping)
        return STATUS_INSUFFICIENT_RESOURCES;
    Mapping->References = 1;
    Mapping->Sid = Mapping + 1;
    RtlCopySid(SidLength, Mapping->Sid, Sid);
    RtlInitEmptyUnicodeString(&Mapping->Name, (PWCHAR)((PUCHAR)Mapping->Sid + SidLength), Name->Length + sizeof(WCHAR));
    RtlCopyUnicodeString(&Mapping->Name, Name);

    RtlAcquireSRWLockExclusive(&MappingLock);
    Status = InsertMapping(Mapping, DomainName, AccountName->Length != 0, MappingError);
    RtlReleaseSRWLockExclusive(&MappingLock);
    if (!NT_SUCCESS(Status))
        LsapDereferenceMapping(Mapping);
    return Status;
}

static
NTSTATUS
RemoveMapping(
    _In_ PUNICODE_STRING DomainName,
    _In_ PUNICODE_STRING AccountName,
    _Out_ DWORD *MappingError)
{
    LIST_ENTRY Removed, *ListEntry, *Next;
    PLSAP_SID_MAPPING Mapping, Entry;

    InitializeListHead(&Removed);
    RtlAcquireSRWLockExclusive(&MappingLock);
    Mapping = AccountName->Length ? FindName(DomainName, AccountName) : FindName(NULL, DomainName);
    for (ListEntry = MappingList.Flink; Mapping && ListEntry != &MappingList; ListEntry = Next)
    {
        Next = ListEntry->Flink;
        Entry = CONTAINING_RECORD(ListEntry, LSAP_SID_MAPPING, ListEntry);
        if (Entry == Mapping || Entry->Domain == Mapping)
        {
            RemoveEntryList(ListEntry);
            InsertTailList(&Removed, ListEntry);
        }
    }
    RtlReleaseSRWLockExclusive(&MappingLock);

    while (!IsListEmpty(&Removed))
        LsapDereferenceMapping(CONTAINING_RECORD(RemoveHeadList(&Removed), LSAP_SID_MAPPING, ListEntry));
    *MappingError = Mapping ? LsaSidNameMappingOperation_Success : LsaSidNameMappingOperation_MappingNotFound;
    return Mapping ? STATUS_SUCCESS : STATUS_NOT_FOUND;
}

NTSTATUS
__stdcall
LsaprManageSidNameMapping(
    handle_t hBinding,
    DWORD Operation,
    PRPC_UNICODE_STRING DomainName,
    PRPC_UNICODE_STRING AccountName,
    PRPC_SID Sid,
    DWORD *MappingError)
{
    NTSTATUS Status;

    *MappingError = LsaSidNameMappingOperation_NonMappingError;
    Status = CheckTcbPrivilege();
    if (!NT_SUCCESS(Status))
        return Status;
    if (!IsValidName(DomainName) || !IsValidName(AccountName) || !DomainName->Length)
        return STATUS_INVALID_PARAMETER;

    if (Operation == LsaSidNameMappingOperation_Add)
        return AddMapping((PUNICODE_STRING)DomainName, (PUNICODE_STRING)AccountName, Sid, MappingError);
    if (Operation == LsaSidNameMappingOperation_Remove)
        return RemoveMapping((PUNICODE_STRING)DomainName, (PUNICODE_STRING)AccountName, MappingError);
    return STATUS_NOT_IMPLEMENTED;
}
