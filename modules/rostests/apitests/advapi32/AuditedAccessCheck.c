/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test access checks that also write to the audit log
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <sddl.h>

#define NODES 2

static GUID ObjectGuid = {0x12345678, 0x1234, 0x5678, {1, 2, 3, 4, 5, 6, 7, 8}};
static GUID ChildGuid = {0x23456789, 0x2345, 0x6789, {2, 3, 4, 5, 6, 7, 8, 9}};
static OBJECT_TYPE_LIST Types[NODES] = {{ACCESS_OBJECT_GUID, 0, &ObjectGuid}, {ACCESS_PROPERTY_SET_GUID, 0, &ChildGuid}};
static GENERIC_MAPPING Mapping = {1, 2, 4, 7};

static void TestSingle(PSECURITY_DESCRIPTOR Descriptor, BOOL Ansi)
{
    DWORD Granted;
    BOOL Result, Allowed, Generate;
    DWORD Desired;

    for (Desired = 1; Desired <= 4; Desired *= 2)
    {
        Granted = 0x55;
        Allowed = 0x55;
        Generate = 0x55;
        SetLastError(0xdeadbeef);
        if (Ansi)
            Result = AccessCheckByTypeAndAuditAlarmA("Test", NULL, "Thing", "Name", Descriptor, NULL, Desired,
                                                     AuditEventObjectAccess, AUDIT_ALLOW_NO_PRIVILEGE, NULL, 0,
                                                     &Mapping, FALSE, &Granted, &Allowed, &Generate);
        else
            Result = AccessCheckByTypeAndAuditAlarmW(L"Test", NULL, L"Thing", L"Name", Descriptor, NULL, Desired,
                                                     AuditEventObjectAccess, AUDIT_ALLOW_NO_PRIVILEGE, NULL, 0,
                                                     &Mapping, FALSE, &Granted, &Allowed, &Generate);
        ok(Result, "Access %lu: error %lu\n", Desired, GetLastError());
        ok(Allowed == (Desired == 1), "Access %lu: allowed %d\n", Desired, Allowed);
        ok(Generate == FALSE, "Access %lu: generate %d\n", Desired, Generate);
        if (Desired == 1)
            ok(Granted == 1, "Granted %#lx\n", Granted);
        else
            ok(GetLastError() == ERROR_ACCESS_DENIED, "Access %lu: error %lu\n", Desired, GetLastError());
    }
}

static void CheckList(PSECURITY_DESCRIPTOR Descriptor, HANDLE Client, BOOL Ansi, DWORD Desired, DWORD RootError,
                      DWORD ChildError)
{
    DWORD Granted[NODES] = {0x55, 0x55}, Errors[NODES] = {0x55, 0x55};
    BOOL Result, Generate = 0x55;

    SetLastError(0xdeadbeef);
    if (Client != NULL && Ansi)
        Result = AccessCheckByTypeResultListAndAuditAlarmByHandleA("Test", NULL, Client, "Thing", "Name", Descriptor,
                                                                   NULL, Desired, AuditEventObjectAccess,
                                                                   AUDIT_ALLOW_NO_PRIVILEGE, Types, NODES, &Mapping,
                                                                   FALSE, Granted, Errors, &Generate);
    else if (Client != NULL)
        Result = AccessCheckByTypeResultListAndAuditAlarmByHandleW(L"Test", NULL, Client, L"Thing", L"Name", Descriptor,
                                                                   NULL, Desired, AuditEventObjectAccess,
                                                                   AUDIT_ALLOW_NO_PRIVILEGE, Types, NODES, &Mapping,
                                                                   FALSE, Granted, Errors, &Generate);
    else if (Ansi)
        Result = AccessCheckByTypeResultListAndAuditAlarmA("Test", NULL, "Thing", "Name", Descriptor, NULL, Desired,
                                                           AuditEventObjectAccess, AUDIT_ALLOW_NO_PRIVILEGE, Types,
                                                           NODES, &Mapping, FALSE, Granted, Errors, &Generate);
    else
        Result = AccessCheckByTypeResultListAndAuditAlarmW(L"Test", NULL, L"Thing", L"Name", Descriptor, NULL, Desired,
                                                           AuditEventObjectAccess, AUDIT_ALLOW_NO_PRIVILEGE, Types,
                                                           NODES, &Mapping, FALSE, Granted, Errors, &Generate);
    ok(Result, "Access %lu: error %lu\n", Desired, GetLastError());
    ok(Errors[0] == RootError, "Access %lu: object error %lu\n", Desired, Errors[0]);
    ok(Errors[1] == ChildError, "Access %lu: child error %lu\n", Desired, Errors[1]);
    if (RootError == ERROR_SUCCESS)
        ok(Granted[0] == Desired, "Granted %#lx on the object\n", Granted[0]);
    if (ChildError == ERROR_SUCCESS)
        ok(Granted[1] == Desired, "Granted %#lx on the child\n", Granted[1]);
    ok(Generate == FALSE, "Generate %d\n", Generate);
}

START_TEST(AuditedAccessCheck)
{
    PSECURITY_DESCRIPTOR Descriptor;
    DWORD Granted;
    BOOL Allowed, Generate, Result;
    HANDLE Client = NULL;
    ULONG i;

    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"O:WDG:WDD:(A;;0x1;;;WD)(OA;;0x2;23456789-2345-6789-0203-040506070809;;WD)", SDDL_REVISION_1, &Descriptor,
            NULL))
    {
        skip("No security descriptor: %lu\n", GetLastError());
        return;
    }

    SetLastError(0xdeadbeef);
    Result = AccessCheckByTypeAndAuditAlarmW(L"Test", NULL, L"Thing", L"Name", Descriptor, NULL, 1,
                                             AuditEventObjectAccess, AUDIT_ALLOW_NO_PRIVILEGE, NULL, 0, &Mapping,
                                             FALSE, &Granted, &Allowed, &Generate);
    ok(!Result && GetLastError() == ERROR_NO_IMPERSONATION_TOKEN, "Result %d, error %lu\n", Result, GetLastError());

    ok(ImpersonateSelf(SecurityImpersonation), "Error %lu\n", GetLastError());
    ok(OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &Client), "Error %lu\n", GetLastError());
    for (i = 0; i < 2; i++)
    {
        TestSingle(Descriptor, i != 0);
        CheckList(Descriptor, NULL, i != 0, 1, ERROR_SUCCESS, ERROR_SUCCESS);
        CheckList(Descriptor, NULL, i != 0, 2, ERROR_ACCESS_DENIED, ERROR_SUCCESS);
        CheckList(Descriptor, NULL, i != 0, 4, ERROR_ACCESS_DENIED, ERROR_ACCESS_DENIED);
        CheckList(Descriptor, Client, i != 0, 1, ERROR_SUCCESS, ERROR_SUCCESS);
        CheckList(Descriptor, Client, i != 0, 2, ERROR_ACCESS_DENIED, ERROR_SUCCESS);
        CheckList(Descriptor, Client, i != 0, 4, ERROR_ACCESS_DENIED, ERROR_ACCESS_DENIED);
    }
    CloseHandle(Client);
    RevertToSelf();
    LocalFree(Descriptor);
}
