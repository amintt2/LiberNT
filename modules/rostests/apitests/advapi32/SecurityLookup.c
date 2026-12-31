/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the lookup of descriptor parts, privilege names, domain credentials and operations
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <aclapi.h>
#include <sddl.h>
#include <wincred.h>
#include <ntsecapi.h>

typedef BOOL (WINAPI *PFN_OPERATION)(PVOID);

static void GetName(WELL_KNOWN_SID_TYPE Type, PWSTR Text)
{
    BYTE Sid[SECURITY_MAX_SID_SIZE];
    WCHAR Name[128], Domain[128];
    DWORD Size = sizeof(Sid), NameLength = _countof(Name), DomainLength = _countof(Domain);
    SID_NAME_USE Use;

    ok(CreateWellKnownSid(Type, NULL, Sid, &Size), "CreateWellKnownSid: %lu\n", GetLastError());
    ok(LookupAccountSidW(NULL, Sid, Name, &NameLength, Domain, &DomainLength, &Use), "No name: %lu\n", GetLastError());
    swprintf(Text, 260, *Domain ? L"%ls\\%ls" : L"%ls%ls", Domain, Name);
}

static BOOL EndsWithName(PCWSTR Full, PCWSTR Name)
{
    PCWSTR Account = wcschr(Name, L'\\');

    return !_wcsicmp(Full, Name) || (Account != NULL && !_wcsicmp(Full, Account + 1));
}

static void TestParts(void)
{
    static const WCHAR Text[] = L"O:BAG:SYD:(D;;0x2;;;WD)(A;CI;0x3;;;SY)S:(AU;SAFA;0x4;;;WD)";
    WCHAR Admins[260], System[260], World[260], Wide[260];
    PEXPLICIT_ACCESS_W Access = NULL, Audit = NULL;
    PEXPLICIT_ACCESS_A AccessA = NULL;
    PTRUSTEE_W Owner = NULL, Group = NULL;
    PTRUSTEE_A OwnerA = NULL;
    ULONG AccessCount = 99, AuditCount = 99;
    SECURITY_DESCRIPTOR Absolute;
    PSECURITY_DESCRIPTOR Descriptor;
    DWORD Error;

    GetName(WinBuiltinAdministratorsSid, Admins);
    GetName(WinLocalSystemSid, System);
    GetName(WinWorldSid, World);
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(Text, SDDL_REVISION_1, &Descriptor, NULL))
    {
        ok(FALSE, "No descriptor: %lu\n", GetLastError());
        return;
    }

    Error = LookupSecurityDescriptorPartsW(&Owner, &Group, &AccessCount, &Access, &AuditCount, &Audit, Descriptor);
    ok(Error == ERROR_SUCCESS, "Parts: %lu\n", Error);
    if (Error == ERROR_SUCCESS)
    {
        ok(Owner->TrusteeForm == TRUSTEE_IS_NAME && EndsWithName(Owner->ptstrName, Admins), "Owner: %ls\n",
           Owner->ptstrName);
        ok(Group->TrusteeForm == TRUSTEE_IS_NAME && EndsWithName(Group->ptstrName, System), "Group: %ls\n",
           Group->ptstrName);
        ok(AccessCount == 2, "%lu access entries\n", AccessCount);
        ok(Access[0].grfAccessMode == DENY_ACCESS && Access[0].grfAccessPermissions == 2 &&
           Access[0].Trustee.TrusteeForm == TRUSTEE_IS_NAME && EndsWithName(Access[0].Trustee.ptstrName, World),
           "Entry 0: %d, %lx\n", Access[0].grfAccessMode, Access[0].grfAccessPermissions);
        ok(Access[1].grfAccessMode == GRANT_ACCESS && Access[1].grfAccessPermissions == 3 &&
           Access[1].grfInheritance == CONTAINER_INHERIT_ACE && EndsWithName(Access[1].Trustee.ptstrName, System),
           "Entry 1: %d, %lx\n", Access[1].grfAccessMode, Access[1].grfAccessPermissions);
        ok(AuditCount >= 1 && Audit[0].grfAccessPermissions == 4 && EndsWithName(Audit[0].Trustee.ptstrName, World),
           "%lu audit entries\n", AuditCount);
        LocalFree(Owner);
        LocalFree(Group);
        LocalFree(Access);
        LocalFree(Audit);
    }

    Error = LookupSecurityDescriptorPartsA(&OwnerA, NULL, &AccessCount, &AccessA, NULL, NULL, Descriptor);
    ok(Error == ERROR_SUCCESS, "Parts A: %lu\n", Error);
    if (Error == ERROR_SUCCESS)
    {
        MultiByteToWideChar(CP_ACP, 0, OwnerA->ptstrName, -1, Wide, _countof(Wide));
        ok(EndsWithName(Wide, Admins), "Owner A: %s\n", OwnerA->ptstrName);
        MultiByteToWideChar(CP_ACP, 0, AccessA[1].Trustee.ptstrName, -1, Wide, _countof(Wide));
        ok(EndsWithName(Wide, System), "Entry A: %s\n", AccessA[1].Trustee.ptstrName);
        LocalFree(OwnerA);
        LocalFree(AccessA);
    }

    Error = LookupSecurityDescriptorPartsW(NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    ok(Error != ERROR_SUCCESS, "No descriptor is accepted\n");
    if (is_reactos())
    {
        Error = LookupSecurityDescriptorPartsW(NULL, NULL, &AccessCount, NULL, NULL, NULL, Descriptor);
        ok(Error == ERROR_INVALID_PARAMETER, "A count without a list: %lu\n", Error);
    }
    LocalFree(Descriptor);
    InitializeSecurityDescriptor(&Absolute, SECURITY_DESCRIPTOR_REVISION);
    Error = LookupSecurityDescriptorPartsW(&Owner, NULL, NULL, NULL, NULL, NULL, &Absolute);
    ok(Error != ERROR_SUCCESS, "An absolute descriptor is accepted\n");
}

static void TestPrivilege(void)
{
    WCHAR Wide[256], Converted[256];
    CHAR Text[256];
    DWORD WideLength = _countof(Wide), Length = 1, Needed, Language;

    ok(LookupPrivilegeDisplayNameW(NULL, L"SeShutdownPrivilege", Wide, &WideLength, &Language),
       "W: %lu\n", GetLastError());
    SetLastError(0xdeadbeef);
    ok(!LookupPrivilegeDisplayNameA(NULL, "SeShutdownPrivilege", Text, &Length, &Language) &&
       GetLastError() == ERROR_INSUFFICIENT_BUFFER, "Short buffer: %lu\n", GetLastError());
    Needed = Length;
    ok(Needed > 1, "Needed: %lu\n", Needed);
    Length = sizeof(Text);
    ok(LookupPrivilegeDisplayNameA(NULL, "SeShutdownPrivilege", Text, &Length, &Language), "A: %lu\n", GetLastError());
    ok(Length == strlen(Text) && Length < Needed, "Length %lu, needed %lu\n", Length, Needed);
    MultiByteToWideChar(CP_ACP, 0, Text, -1, Converted, _countof(Converted));
    ok(!wcscmp(Wide, Converted), "%ls is not %ls\n", Converted, Wide);
    Length = sizeof(Text);
    SetLastError(0xdeadbeef);
    ok(!LookupPrivilegeDisplayNameA(NULL, "SeNoSuchPrivilege", Text, &Length, &Language) &&
       GetLastError() == ERROR_NO_SUCH_PRIVILEGE, "Unknown: %lu\n", GetLastError());
}

static BOOL Store(PWSTR Target, PWSTR User)
{
    CREDENTIALW Credential = {0};

    Credential.Type = CRED_TYPE_DOMAIN_PASSWORD;
    Credential.TargetName = Target;
    Credential.UserName = User;
    Credential.CredentialBlob = (PBYTE)L"pw";
    Credential.CredentialBlobSize = 4;
    Credential.Persist = CRED_PERSIST_SESSION;
    return CredWriteW(&Credential, 0);
}

static void ExpectUser(PCREDENTIAL_TARGET_INFORMATIONW Info, PCWSTR User)
{
    PCREDENTIALW *Credentials;
    DWORD Count;
    BOOL Result;

    SetLastError(0xdeadbeef);
    Result = CredReadDomainCredentialsW(Info, 0, &Count, &Credentials);
    if (User == NULL)
    {
        ok(!Result && GetLastError() == ERROR_NOT_FOUND && Count == 0 && Credentials == NULL,
           "%d, %lu, count %lu\n", Result, GetLastError(), Count);
        return;
    }
    ok(Result, "%ls: %lu\n", User, GetLastError());
    if (!Result)
        return;
    ok(Count == 1 && !wcscmp(Credentials[0]->UserName, User), "%ls: %lu, %ls\n", User, Count, Credentials[0]->UserName);
    CredFree(Credentials);
}

static void TestCredentials(void)
{
    static WCHAR Server[] = L"host.liberntapitest.example", Other[] = L"other.liberntapitest.example";
    static WCHAR Outside[] = L"host.liberntoutside.example";
    static WCHAR Wildcard[] = L"*.liberntapitest.example", First[] = L"dom\\first", Second[] = L"dom\\second";
    CREDENTIAL_TARGET_INFORMATIONW Info = {0};
    DWORD Certificate = CRED_TYPE_DOMAIN_CERTIFICATE, Count;
    PCREDENTIALW *Credentials;

    if (!Store(Wildcard, First))
    {
        skip("No credential set: %lu\n", GetLastError());
        return;
    }
    Info.DnsServerName = Server;
    ExpectUser(&Info, First);
    ok(Store(Server, Second), "CredWriteW: %lu\n", GetLastError());
    ExpectUser(&Info, Second);
    Info.CredTypeCount = 1;
    Info.CredTypes = &Certificate;
    ExpectUser(&Info, NULL);
    Info.CredTypeCount = 0;
    Info.DnsServerName = Other;
    ExpectUser(&Info, First);
    Info.DnsServerName = Outside;
    ExpectUser(&Info, NULL);

    SetLastError(0xdeadbeef);
    ok(!CredReadDomainCredentialsW(&Info, 0x80, &Count, &Credentials) && GetLastError() == ERROR_INVALID_FLAGS,
       "Flags: %lu\n", GetLastError());
    Info.DnsServerName = NULL;
    SetLastError(0xdeadbeef);
    ok(!CredReadDomainCredentialsW(&Info, 0, &Count, &Credentials) && GetLastError() == ERROR_INVALID_PARAMETER,
       "No name: %lu\n", GetLastError());

    ok(CredDeleteW(Wildcard, CRED_TYPE_DOMAIN_PASSWORD, 0), "CredDeleteW: %lu\n", GetLastError());
    ok(CredDeleteW(Server, CRED_TYPE_DOMAIN_PASSWORD, 0), "CredDeleteW: %lu\n", GetLastError());
}

static void TestTrustedDomain(void)
{
    static WCHAR Name[] = L"NOSUCHDOMAIN";
    TRUSTED_POSIX_OFFSET_INFO Offset = {5};
    LSA_OBJECT_ATTRIBUTES Attributes = {sizeof(Attributes)};
    LSA_UNICODE_STRING Domain = {sizeof(Name) - sizeof(WCHAR), sizeof(Name), Name};
    BYTE Sid[SECURITY_MAX_SID_SIZE];
    DWORD Size = sizeof(Sid);
    LSA_HANDLE Policy;
    NTSTATUS Status;

    Status = LsaOpenPolicy(NULL, &Attributes, POLICY_VIEW_LOCAL_INFORMATION, &Policy);
    ok(Status == STATUS_SUCCESS, "LsaOpenPolicy: %lx\n", Status);
    if (Status != STATUS_SUCCESS)
        return;
    CreateWellKnownSid(WinBuiltinAdministratorsSid, NULL, Sid, &Size);
    Status = LsaSetTrustedDomainInfoByName(Policy, &Domain, TrustedPosixOffsetInformation, &Offset);
    ok(!NT_SUCCESS(Status), "A domain that does not exist was changed: %lx\n", Status);
    Status = LsaSetTrustedDomainInformation(Policy, Sid, TrustedPosixOffsetInformation, &Offset);
    ok(!NT_SUCCESS(Status), "A domain that does not exist was changed: %lx\n", Status);
    LsaClose(Policy);
}

static void TestOperation(void)
{
    HMODULE Module = GetModuleHandleW(L"advapi32.dll");
    PFN_OPERATION Start = (PFN_OPERATION)GetProcAddress(Module, "OperationStart");
    PFN_OPERATION End = (PFN_OPERATION)GetProcAddress(Module, "OperationEnd");
    OPERATION_START_PARAMETERS Parameters = {OPERATION_API_VERSION, 7, OPERATION_START_TRACE_CURRENT_THREAD};
    OPERATION_END_PARAMETERS EndParameters = {OPERATION_API_VERSION, 7, 0};

    ok(Start != NULL && End != NULL, "OperationStart or OperationEnd is not exported\n");
    if (Start == NULL || End == NULL)
        return;
    if (is_reactos())
    {
        ok(Start(&Parameters), "OperationStart: %lu\n", GetLastError());
        ok(End(&EndParameters), "OperationEnd: %lu\n", GetLastError());
    }
    Parameters.Version = EndParameters.Version = OPERATION_API_VERSION + 100;
    ok(!Start(&Parameters), "OperationStart accepts a wrong version\n");
    ok(!End(&EndParameters), "OperationEnd accepts a wrong version\n");
}

START_TEST(SecurityLookup)
{
    TestParts();
    TestPrivilege();
    TestCredentials();
    TestTrustedDomain();
    TestOperation();
}
