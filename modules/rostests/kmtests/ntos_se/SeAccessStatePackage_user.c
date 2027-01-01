/*
 * PROJECT:     LiberNT kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Runs the checks against captured token state as a package and as a less privileged one
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <kmt_test.h>
#include <ndk/psfuncs.h>
#include <ndk/sefuncs.h>

#ifndef SE_TCB_PRIVILEGE
#define SE_TCB_PRIVILEGE 7
#endif

#define TOKEN_ATTRIBUTE_ADD 2

/* What NtSetInformationToken takes for TokenSecurityAttributes */
typedef struct
{
    UNICODE_STRING Name;
    USHORT ValueType;
    USHORT Reserved;
    ULONG Flags;
    ULONG ValueCount;
    PULONG64 Values;
} TOKEN_ATTRIBUTE;

typedef struct
{
    USHORT Version;
    USHORT Reserved;
    ULONG AttributeCount;
    TOKEN_ATTRIBUTE *Attributes;
} TOKEN_ATTRIBUTES;

typedef struct
{
    TOKEN_ATTRIBUTES *Attributes;
    PULONG Operations;
} TOKEN_ATTRIBUTES_AND_OPERATIONS;

static
VOID
RunAs(
    _In_ PCSTR Test,
    _In_ HANDLE Token)
{
    SECURITY_QUALITY_OF_SERVICE Qos = {sizeof(Qos), SecurityImpersonation, SECURITY_STATIC_TRACKING, FALSE};
    OBJECT_ATTRIBUTES Attributes;
    HANDLE Copy, None = NULL;
    NTSTATUS Status;
    DWORD Error;

    InitializeObjectAttributes(&Attributes, NULL, 0, NULL, NULL);
    Attributes.SecurityQualityOfService = &Qos;
    Status = NtDuplicateToken(Token, TOKEN_IMPERSONATE | TOKEN_QUERY, &Attributes, FALSE, TokenImpersonation, &Copy);
    ok(Status == STATUS_SUCCESS, "%s: NtDuplicateToken %08lx\n", Test, Status);
    if (!NT_SUCCESS(Status)) return;

    Status = NtSetInformationThread(NtCurrentThread(), ThreadImpersonationToken, &Copy, sizeof(Copy));
    ok(Status == STATUS_SUCCESS, "%s: ThreadImpersonationToken %08lx\n", Test, Status);
    if (NT_SUCCESS(Status))
    {
        Error = KmtRunKernelTest(Test);
        Status = NtSetInformationThread(NtCurrentThread(), ThreadImpersonationToken, &None, sizeof(None));
        ok(Status == STATUS_SUCCESS, "%s: back to the process %08lx\n", Test, Status);
        ok(Error == ERROR_SUCCESS, "%s: error %lu\n", Test, Error);
    }
    NtClose(Copy);
}

START_TEST(SeAccessStatePackage)
{
    static SID_IDENTIFIER_AUTHORITY Authority = {SECURITY_APP_PACKAGE_AUTHORITY};
    ULONG Add = TOKEN_ATTRIBUTE_ADD;
    ULONG64 Yes = 1;
    TOKEN_ATTRIBUTE Mark = {RTL_CONSTANT_STRING(L"WIN://NOALLAPPPKG"), CLAIM_SECURITY_ATTRIBUTE_TYPE_UINT64, 0, 0, 1, &Yes};
    TOKEN_ATTRIBUTES List = {CLAIM_SECURITY_ATTRIBUTES_INFORMATION_VERSION_V1, 0, 1, &Mark};
    TOKEN_ATTRIBUTES_AND_OPERATIONS Change = {&List, &Add};
    HANDLE Process, Container;
    BOOLEAN Enabled;
    NTSTATUS Status;
    PSID Package;

    if (skip(sizeof(PVOID) == sizeof(ULONG64), "the kernel exports the check for 64-bit only\n"))
        return;

    Status = RtlAllocateAndInitializeSid(&Authority, SECURITY_APP_PACKAGE_RID_COUNT, SECURITY_APP_PACKAGE_BASE_RID,
                                         1, 2, 3, 4, 5, 6, 7, &Package);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status)) return;

    Status = NtOpenProcessToken(NtCurrentProcess(), TOKEN_DUPLICATE | TOKEN_QUERY, &Process);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (NT_SUCCESS(Status))
    {
        Status = NtCreateLowBoxToken(&Container, Process, TOKEN_ALL_ACCESS, NULL, Package, 0, NULL, 0, NULL);
        ok_eq_hex(Status, STATUS_SUCCESS);
        if (NT_SUCCESS(Status))
        {
            RunAs("SeAccessStatePackage", Container);

            Status = RtlAdjustPrivilege(SE_TCB_PRIVILEGE, TRUE, FALSE, &Enabled);
            if (!skip(NT_SUCCESS(Status), "only a holder of SeTcbPrivilege can mark a token: %08lx\n", Status))
            {
                Status = NtSetInformationToken(Container, TokenSecurityAttributes, &Change, sizeof(Change));
                ok_eq_hex(Status, STATUS_SUCCESS);
                if (NT_SUCCESS(Status)) RunAs("SeAccessStateLpac", Container);
                if (!Enabled) RtlAdjustPrivilege(SE_TCB_PRIVILEGE, FALSE, FALSE, &Enabled);
            }
            NtClose(Container);
        }
        NtClose(Process);
    }
    RtlFreeSid(Package);
}
