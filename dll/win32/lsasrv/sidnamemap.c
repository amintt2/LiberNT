/*
 * PROJECT:     LiberNT Local Security Authority Server
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     SID to name mappings that trusted programs register
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "lsasrv.h"
#include "sidnamemap_s.h"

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
        return LsapAddSidMapping((PUNICODE_STRING)DomainName, (PUNICODE_STRING)AccountName, Sid, MappingError);
    if (Operation == LsaSidNameMappingOperation_Remove)
        return LsapRemoveSidMapping((PUNICODE_STRING)DomainName, (PUNICODE_STRING)AccountName, MappingError);
    return STATUS_NOT_IMPLEMENTED;
}
