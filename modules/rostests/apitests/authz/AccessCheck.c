/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for client contexts and access checks of the authorization framework
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winreg.h>
#include <authz.h>
#include <sddl.h>
#include <stdio.h>

static AUTHZ_RESOURCE_MANAGER_HANDLE Manager;
static const LUID Id = {0x1234, 0x56};

static PSECURITY_DESCRIPTOR MakeSd(PCWSTR Text)
{
    PSECURITY_DESCRIPTOR Sd = NULL;

    ok(ConvertStringSecurityDescriptorToSecurityDescriptorW(Text, SDDL_REVISION_1, &Sd, NULL),
       "no descriptor for %ls, error %lu\n", Text, GetLastError());
    return Sd;
}

static DWORD Check(AUTHZ_CLIENT_CONTEXT_HANDLE Context, PCWSTR Text, ACCESS_MASK Desired, ACCESS_MASK *Granted)
{
    PSECURITY_DESCRIPTOR Sd = MakeSd(Text);
    AUTHZ_ACCESS_REQUEST Request = {Desired};
    DWORD Error = 0xDEAD, Sacl = 0;
    AUTHZ_ACCESS_REPLY Reply = {1, Granted, &Sacl, &Error};

    *Granted = 0xCCCC;
    if (Sd == NULL)
        return 0xDEAD;
    ok(AuthzAccessCheck(0, Context, &Request, NULL, Sd, NULL, 0, &Reply, NULL), "check of %ls failed: %lu\n", Text,
       GetLastError());
    LocalFree(Sd);
    return Error;
}

#define CHECK(Context, Text, Desired, WantError, WantMask) do { ACCESS_MASK Mask; \
    DWORD Error = Check(Context, Text, Desired, &Mask); \
    ok(Error == (WantError), "%ls: error %lu\n", Text, Error); \
    if ((WantError) == ERROR_SUCCESS) ok(Mask == (WantMask), "%ls: mask 0x%lx\n", Text, Mask); } while (0)

static PVOID Query(AUTHZ_CLIENT_CONTEXT_HANDLE Context, AUTHZ_CONTEXT_INFORMATION_CLASS Class)
{
    DWORD Size = 0, Again = 0;
    PVOID Buffer;

    SetLastError(0xDEAD);
    ok(!AuthzGetInformationFromContext(Context, Class, 0, &Size, NULL), "class %d: no size asked for\n", Class);
    ok(GetLastError() == ERROR_INSUFFICIENT_BUFFER, "class %d: error %lu\n", Class, GetLastError());
    ok(Size != 0, "class %d: no size\n", Class);
    if (Size == 0)
        return NULL;
    Buffer = calloc(1, Size);
    ok(AuthzGetInformationFromContext(Context, Class, Size, &Again, Buffer), "class %d: error %lu\n", Class,
       GetLastError());
    return Buffer;
}

static DWORD CountSid(PTOKEN_GROUPS Groups, PSID Sid)
{
    DWORD Index, Found = 0;

    for (Index = 0; Index < Groups->GroupCount; Index++)
        Found += EqualSid(Groups->Groups[Index].Sid, Sid) != 0;
    return Found;
}

static void TestToken(HANDLE Token, AUTHZ_CLIENT_CONTEXT_HANDLE Context)
{
    static const PCWSTR Texts[] =
    {
        L"O:BAG:BAD:(A;;0x3;;;WD)", L"O:BAG:BAD:(D;;0x1;;;WD)(A;;0x3;;;WD)", L"O:BAG:BAD:(A;;0x3;;;WD)(D;;0x1;;;WD)",
        L"O:BAG:BAD:(A;;0x7;;;BA)(A;;0x1;;;AU)", L"O:SYG:SYD:(A;;0x7;;;S-1-5-21-1-2-3-4)", L"O:SYG:SYD:",
        L"O:BAG:BAD:(A;IO;0x7;;;WD)", L"O:BAG:BAD:(A;;0x1;;;OW)(A;;0x2;;;WD)", L"O:SYG:SYD:(A;;0x1;;;PS)(A;;0x4;;;WD)",
        L"O:SYG:SYD:(D;;0x4;;;BU)(A;;0x6;;;WD)", L"O:BAG:BAD:(A;;0x10001;;;WD)(D;;RC;;;WD)",
    };
    static const ACCESS_MASK Wanted[] = {1, 2, 3, 4, 7, READ_CONTROL, WRITE_DAC, MAXIMUM_ALLOWED, MAXIMUM_ALLOWED | 1};
    static GENERIC_MAPPING Mapping = {1, 2, 4, STANDARD_RIGHTS_ALL | 0xFF};
    BYTE Buffer[1024];
    PTOKEN_USER User, ContextUser;
    PTOKEN_GROUPS Groups, ContextGroups;
    DWORD Size, Text, Index, Error;
    LARGE_INTEGER *Expiration;
    PLUID Identifier;

    for (Text = 0; Text < RTL_NUMBER_OF(Texts); Text++)
    {
        for (Index = 0; Index < RTL_NUMBER_OF(Wanted); Index++)
        {
            PRIVILEGE_SET Set;
            DWORD SetSize = sizeof(Set), Granted = 0;
            PSECURITY_DESCRIPTOR Sd = MakeSd(Texts[Text]);
            ACCESS_MASK Mask;
            BOOL Status = FALSE;

            if (Sd == NULL)
                continue;
            ok(AccessCheck(Sd, Token, Wanted[Index], &Mapping, &Set, &SetSize, &Granted, &Status),
               "AccessCheck failed: %lu\n", GetLastError());
            LocalFree(Sd);
            Error = Check(Context, Texts[Text], Wanted[Index], &Mask);
            ok((Error == ERROR_SUCCESS) == (Status != FALSE), "%ls 0x%lx: authz %lu, kernel %d\n", Texts[Text],
               Wanted[Index], Error, Status);
            if (Status)
                ok(Mask == Granted, "%ls 0x%lx: authz 0x%lx, kernel 0x%lx\n", Texts[Text], Wanted[Index], Mask, Granted);
        }
    }

    CHECK(Context, L"O:BAG:BAD:(A;;0x3;;;WD)", 0, ERROR_ACCESS_DENIED, 0);
    CHECK(Context, L"O:BAG:BAD:NO_ACCESS_CONTROL", 0x25, ERROR_SUCCESS, 0x25);

    User = (PTOKEN_USER)Buffer;
    ok(GetTokenInformation(Token, TokenUser, User, sizeof(Buffer), &Size), "no user: %lu\n", GetLastError());
    ContextUser = Query(Context, AuthzContextInfoUserSid);
    if (ContextUser)
        ok(EqualSid(ContextUser->User.Sid, User->User.Sid), "another user\n");
    free(ContextUser);

    GetTokenInformation(Token, TokenGroups, NULL, 0, &Size);
    Groups = calloc(1, Size);
    ok(GetTokenInformation(Token, TokenGroups, Groups, Size, &Size), "no groups: %lu\n", GetLastError());
    ContextGroups = Query(Context, AuthzContextInfoGroupsSids);
    if (ContextGroups)
    {
        ok(ContextGroups->GroupCount == Groups->GroupCount, "%lu groups, token has %lu\n", ContextGroups->GroupCount,
           Groups->GroupCount);
        for (Index = 0; Index < Groups->GroupCount; Index++)
            ok(CountSid(ContextGroups, Groups->Groups[Index].Sid) == 1, "group %lu is missing\n", Index);
    }
    free(ContextGroups);
    free(Groups);

    Expiration = Query(Context, AuthzContextInfoExpirationTime);
    if (Expiration)
        ok(Expiration->QuadPart == 0x123456789, "expires at 0x%I64x\n", Expiration->QuadPart);
    free(Expiration);
    Identifier = Query(Context, AuthzContextInfoIdentifier);
    if (Identifier)
        ok(!memcmp(Identifier, &Id, sizeof(Id)), "another identifier\n");
    free(Identifier);
}

static void TestSids(PSID UserSid)
{
    AUTHZ_CLIENT_CONTEXT_HANDLE Context = NULL, More = NULL, Copy = NULL, Account = NULL;
    SID_AND_ATTRIBUTES Items[2];
    PTOKEN_GROUPS Groups;
    AUTHZ_SID_OPERATION Operation;
    TOKEN_GROUPS One;
    PSID World, Made;

    ConvertStringSidToSidW(L"S-1-1-0", &World);
    ConvertStringSidToSidW(L"S-1-5-21-1-2-3-4", &Made);

    SetLastError(0xDEAD);
    ok(!AuthzInitializeContextFromSid(0x1000, Made, Manager, NULL, Id, NULL, &Context) &&
       GetLastError() == ERROR_INVALID_PARAMETER, "unknown flag taken, error %lu\n", GetLastError());
    ok(!AuthzInitializeContextFromSid(0, Made, Manager, NULL, Id, NULL, &Context), "groups of nobody found\n");

    ok(AuthzInitializeContextFromSid(AUTHZ_SKIP_TOKEN_GROUPS, Made, Manager, NULL, Id, NULL, &Context),
       "no context for a made up SID: %lu\n", GetLastError());
    if (Context == NULL)
        return;
    CHECK(Context, L"O:SYG:SYD:(A;;0x3;;;S-1-5-21-1-2-3-4)(A;;0x4;;;WD)", MAXIMUM_ALLOWED, ERROR_SUCCESS, 3);
    CHECK(Context, L"O:SYG:SYD:(A;;0x4;;;WD)", 4, ERROR_ACCESS_DENIED, 0);
    CHECK(Context, L"O:SYG:SYD:(A;;0x4;;;WD)", ACCESS_SYSTEM_SECURITY, ERROR_PRIVILEGE_NOT_HELD, 0);
    CHECK(Context, L"O:S-1-5-21-1-2-3-4G:SYD:", MAXIMUM_ALLOWED, ERROR_SUCCESS, READ_CONTROL | WRITE_DAC);

    Items[0].Sid = World;
    Items[0].Attributes = SE_GROUP_ENABLED;
    ok(AuthzAddSidsToContext(Context, Items, 1, NULL, 0, &More), "AuthzAddSidsToContext: %lu\n", GetLastError());
    CHECK(More, L"O:SYG:SYD:(A;;0x4;;;WD)", 4, ERROR_SUCCESS, 4);
    CHECK(Context, L"O:SYG:SYD:(A;;0x4;;;WD)", 4, ERROR_ACCESS_DENIED, 0);
    ok(AuthzFreeContext(More), "AuthzFreeContext: %lu\n", GetLastError());

    Items[0].Attributes = SE_GROUP_USE_FOR_DENY_ONLY;
    ok(AuthzAddSidsToContext(Context, Items, 1, NULL, 0, &More), "AuthzAddSidsToContext: %lu\n", GetLastError());
    CHECK(More, L"O:SYG:SYD:(A;;0x4;;;WD)", 4, ERROR_ACCESS_DENIED, 0);
    CHECK(More, L"O:SYG:SYD:(D;;0x1;;;WD)(A;;0x3;;;S-1-5-21-1-2-3-4)", MAXIMUM_ALLOWED, ERROR_SUCCESS, 2);
    AuthzFreeContext(More);

    Items[0].Attributes = SE_GROUP_ENABLED;
    ok(AuthzAddSidsToContext(Context, NULL, 0, Items, 1, &More), "restricted: %lu\n", GetLastError());
    CHECK(More, L"O:SYG:SYD:(A;;0x3;;;S-1-5-21-1-2-3-4)(A;;0x5;;;WD)", MAXIMUM_ALLOWED, ERROR_SUCCESS, 1);
    ok(AuthzInitializeContextFromAuthzContext(0, More, NULL, Id, NULL, &Copy), "copy: %lu\n", GetLastError());
    AuthzFreeContext(More);
    CHECK(Copy, L"O:SYG:SYD:(A;;0x3;;;S-1-5-21-1-2-3-4)(A;;0x5;;;WD)", MAXIMUM_ALLOWED, ERROR_SUCCESS, 1);
    AuthzFreeContext(Copy);

    One.GroupCount = 1;
    One.Groups[0] = Items[0];
    Operation = AUTHZ_SID_OPERATION_DELETE;
    ok(!AuthzModifySids(Context, AuthzContextInfoGroupsSids, &Operation, &One), "deleted an absent group\n");
    Operation = AUTHZ_SID_OPERATION_ADD;
    ok(AuthzModifySids(Context, AuthzContextInfoGroupsSids, &Operation, &One), "add: %lu\n", GetLastError());
    ok(!AuthzModifySids(Context, AuthzContextInfoGroupsSids, &Operation, &One), "added a group twice\n");
    CHECK(Context, L"O:SYG:SYD:(A;;0x4;;;WD)", 4, ERROR_SUCCESS, 4);
    Operation = AUTHZ_SID_OPERATION_DELETE;
    ok(AuthzModifySids(Context, AuthzContextInfoGroupsSids, &Operation, &One), "delete: %lu\n", GetLastError());
    CHECK(Context, L"O:SYG:SYD:(A;;0x4;;;WD)", 4, ERROR_ACCESS_DENIED, 0);
    AuthzFreeContext(Context);

    if (IsWellKnownSid(UserSid, WinLocalSystemSid))
    {
        skip("the test runs as the system\n");
        return;
    }
    ok(AuthzInitializeContextFromSid(0, UserSid, Manager, NULL, Id, NULL, &Account), "own account: %lu\n",
       GetLastError());
    if (Account == NULL)
        return;
    Groups = Query(Account, AuthzContextInfoGroupsSids);
    if (Groups)
        ok(CountSid(Groups, World) == 1, "the account is not part of everyone\n");
    free(Groups);
    CHECK(Account, L"O:SYG:SYD:(A;;0x5;;;WD)", 5, ERROR_SUCCESS, 5);
    CHECK(Account, L"O:SYG:SYD:(A;;0x5;;;S-1-5-21-1-2-3-4)", 5, ERROR_ACCESS_DENIED, 0);
    AuthzFreeContext(Account);
    LocalFree(World);
    LocalFree(Made);
}

static void TestCache(AUTHZ_CLIENT_CONTEXT_HANDLE Context)
{
    PSECURITY_DESCRIPTOR Sd = MakeSd(L"O:SYG:SYD:(D;;0x2;;;WD)(A;;0x7;;;WD)");
    AUTHZ_ACCESS_CHECK_RESULTS_HANDLE Results = NULL;
    AUTHZ_ACCESS_REQUEST Request = {1};
    ACCESS_MASK Mask = 0;
    DWORD Error = 0xDEAD, Sacl = 0;
    AUTHZ_ACCESS_REPLY Reply = {1, &Mask, &Sacl, &Error};

    if (Sd == NULL)
        return;
    ok(AuthzAccessCheck(0, Context, &Request, NULL, Sd, NULL, 0, &Reply, &Results), "check: %lu\n", GetLastError());
    ok(Results != NULL, "no results kept\n");
    memset(Sd, 0xFF, GetSecurityDescriptorLength(Sd));
    LocalFree(Sd);
    if (Results == NULL)
        return;

    Request.DesiredAccess = 5;
    ok(AuthzCachedAccessCheck(0, Results, &Request, NULL, &Reply), "cached: %lu\n", GetLastError());
    ok(Error == ERROR_SUCCESS && Mask == 5, "cached: error %lu mask 0x%lx\n", Error, Mask);
    Request.DesiredAccess = 2;
    ok(AuthzCachedAccessCheck(0, Results, &Request, NULL, &Reply), "cached: %lu\n", GetLastError());
    ok(Error == ERROR_ACCESS_DENIED, "cached: error %lu\n", Error);
    Request.DesiredAccess = MAXIMUM_ALLOWED;
    ok(AuthzCachedAccessCheck(0, Results, &Request, NULL, &Reply), "cached: %lu\n", GetLastError());
    ok(Error == ERROR_SUCCESS && Mask == 5, "cached: error %lu mask 0x%lx\n", Error, Mask);
    ok(AuthzFreeHandle(Results), "AuthzFreeHandle: %lu\n", GetLastError());
}

static void TestClaims(AUTHZ_CLIENT_CONTEXT_HANDLE Context)
{
    PWSTR Texts[] = {L"Finance", L"Sales"};
    LONG64 Number = -7;
    AUTHZ_SECURITY_ATTRIBUTE_V1 Claims[2] = {{L"Team", AUTHZ_SECURITY_ATTRIBUTE_TYPE_STRING, 0, 0, 2},
                                             {L"Level", AUTHZ_SECURITY_ATTRIBUTE_TYPE_INT64, 0, 0, 1}};
    AUTHZ_SECURITY_ATTRIBUTES_INFORMATION Information = {AUTHZ_SECURITY_ATTRIBUTES_INFORMATION_VERSION_V1, 0, 2};
    AUTHZ_SECURITY_ATTRIBUTE_OPERATION Operations[2] = {AUTHZ_SECURITY_ATTRIBUTE_OPERATION_ADD,
                                                        AUTHZ_SECURITY_ATTRIBUTE_OPERATION_ADD};
    PAUTHZ_SECURITY_ATTRIBUTES_INFORMATION Back;
    PAUTHZ_SECURITY_ATTRIBUTE_V1 Attribute;
    ULONG Index;

    Claims[0].Values.ppString = Texts;
    Claims[1].Values.pInt64 = &Number;
    Information.Attribute.pAttributeV1 = Claims;
    ok(!AuthzModifyClaims(Context, AuthzContextInfoGroupsSids, Operations, &Information), "groups are not claims\n");
    ok(AuthzModifyClaims(Context, AuthzContextInfoUserClaims, Operations, &Information), "add: %lu\n", GetLastError());
    ok(!AuthzModifyClaims(Context, AuthzContextInfoUserClaims, Operations, &Information), "values added twice\n");

    Back = Query(Context, AuthzContextInfoUserClaims);
    if (Back)
    {
        ok(Back->AttributeCount == 2, "%lu claims\n", Back->AttributeCount);
        for (Index = 0; Index < Back->AttributeCount; Index++)
        {
            Attribute = &Back->Attribute.pAttributeV1[Index];
            if (!_wcsicmp(Attribute->pName, L"Level"))
                ok(Attribute->ValueCount == 1 && Attribute->Values.pInt64[0] == -7, "wrong number\n");
            else
                ok(Attribute->ValueCount == 2 && !wcscmp(Attribute->Values.ppString[0], L"Finance") &&
                   !wcscmp(Attribute->Values.ppString[1], L"Sales"), "wrong text\n");
        }
    }
    free(Back);

    Operations[0] = AUTHZ_SECURITY_ATTRIBUTE_OPERATION_REPLACE_ALL;
    ok(AuthzModifyClaims(Context, AuthzContextInfoUserClaims, Operations, NULL), "delete: %lu\n", GetLastError());
    Back = Query(Context, AuthzContextInfoUserClaims);
    if (Back)
        ok(Back->AttributeCount == 0, "%lu claims left\n", Back->AttributeCount);
    free(Back);
}

/* A condition has to see the attributes that the token itself carries */
static void TestLocalAttributes(HANDLE Token, AUTHZ_CLIENT_CONTEXT_HANDLE Context)
{
    AUTHZ_SECURITY_ATTRIBUTE_OPERATION Operation = AUTHZ_SECURITY_ATTRIBUTE_OPERATION_ADD;
    ULONG64 Number = 1;
    AUTHZ_SECURITY_ATTRIBUTE_V1 Attribute = {L"ApitestLevel", AUTHZ_SECURITY_ATTRIBUTE_TYPE_UINT64, 0, 0, 1};
    AUTHZ_SECURITY_ATTRIBUTES_INFORMATION Information = {AUTHZ_SECURITY_ATTRIBUTES_INFORMATION_VERSION_V1, 0, 1};
    PAUTHZ_SECURITY_ATTRIBUTES_INFORMATION Back;
    PSECURITY_DESCRIPTOR Sd;
    PULONG Own;
    DWORD Size = 0;

    GetTokenInformation(Token, TokenSecurityAttributes, NULL, 0, &Size);
    Own = calloc(1, Size + 2 * sizeof(ULONG));
    if (!GetTokenInformation(Token, TokenSecurityAttributes, Own, Size, &Size))
    {
        skip("the token does not tell its attributes: %lu\n", GetLastError());
        free(Own);
        return;
    }
    Back = Query(Context, AuthzContextInfoSecurityAttributes);
    if (Back)
        ok(Back->AttributeCount == Own[1], "%lu attributes, the token has %lu\n", Back->AttributeCount, Own[1]);
    free(Back);
    free(Own);

    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(XA;;0x4;;;WD;(Exists ApitestLevel))",
                                                              SDDL_REVISION_1, &Sd, NULL))
    {
        skip("conditions cannot be written as text: %lu\n", GetLastError());
        return;
    }
    LocalFree(Sd);

    CHECK(Context, L"O:SYG:SYD:(XA;;0x4;;;WD;(Exists ApitestLevel))", 4, ERROR_ACCESS_DENIED, 0);
    CHECK(Context, L"O:SYG:SYD:(XA;;0x4;;;WD;(Not_Exists ApitestLevel))", 4, ERROR_SUCCESS, 4);
    Attribute.Values.pUint64 = &Number;
    Information.Attribute.pAttributeV1 = &Attribute;
    ok(AuthzModifySecurityAttributes(Context, &Operation, &Information), "add: %lu\n", GetLastError());
    CHECK(Context, L"O:SYG:SYD:(XA;;0x4;;;WD;(Exists ApitestLevel))", 4, ERROR_SUCCESS, 4);
    CHECK(Context, L"O:SYG:SYD:(XD;;0x4;;;WD;(Exists ApitestLevel))(A;;0x4;;;WD)", 4, ERROR_ACCESS_DENIED, 0);
    CHECK(Context, L"O:SYG:SYD:(XA;;0x4;;;WD;(Not_Exists ApitestLevel))", 4, ERROR_ACCESS_DENIED, 0);
    Operation = AUTHZ_SECURITY_ATTRIBUTE_OPERATION_DELETE;
    ok(AuthzModifySecurityAttributes(Context, &Operation, &Information), "delete: %lu\n", GetLastError());
}

static BOOL CALLBACK ComputeGroups(AUTHZ_CLIENT_CONTEXT_HANDLE Context, PVOID Arguments, PSID_AND_ATTRIBUTES *Sids,
                                   PDWORD Count, PSID_AND_ATTRIBUTES *RestrictedSids, PDWORD RestrictedCount)
{
    *Sids = LocalAlloc(LPTR, sizeof(**Sids));
    (*Sids)->Sid = Arguments;
    (*Sids)->Attributes = SE_GROUP_ENABLED;
    *Count = 1;
    *RestrictedSids = NULL;
    *RestrictedCount = 0;
    return TRUE;
}

static ULONG GroupsFreed;

static VOID CALLBACK FreeGroups(PSID_AND_ATTRIBUTES Sids)
{
    GroupsFreed++;
    LocalFree(Sids);
}

static void TestDynamicGroups(HANDLE Token)
{
    AUTHZ_RESOURCE_MANAGER_HANDLE Dynamic = NULL;
    AUTHZ_CLIENT_CONTEXT_HANDLE Context = NULL;
    PSID Made;

    ConvertStringSidToSidW(L"S-1-5-21-1-2-3-4", &Made);
    ok(AuthzInitializeResourceManager(AUTHZ_RM_FLAG_NO_AUDIT, NULL, ComputeGroups, FreeGroups, NULL, &Dynamic),
       "manager: %lu\n", GetLastError());
    ok(AuthzInitializeContextFromToken(0, Token, Dynamic, NULL, Id, Made, &Context), "context: %lu\n", GetLastError());
    ok(GroupsFreed == 1, "groups freed %lu times\n", GroupsFreed);
    if (Context)
    {
        CHECK(Context, L"O:SYG:SYD:(A;;0x4;;;S-1-5-21-1-2-3-4)", 4, ERROR_SUCCESS, 4);
        AuthzFreeContext(Context);
    }
    AuthzFreeResourceManager(Dynamic);
    LocalFree(Made);
}

static DWORD WINAPI PolicyChanged(PVOID Context)
{
    return 0;
}

static void TestPolicyChange(void)
{
    HMODULE Module = GetModuleHandleW(L"authz.dll");
    BOOL (WINAPI *Register)(PVOID *, LPTHREAD_START_ROUTINE, PVOID);
    BOOL (WINAPI *Unregister)(PVOID);
    PVOID Subscription = (PVOID)(ULONG_PTR)0x5555;
    BOOL Result;

    Register = (PVOID)GetProcAddress(Module, "AuthzRegisterCapChangeNotification");
    Unregister = (PVOID)GetProcAddress(Module, "AuthzUnregisterCapChangeNotification");
    ok(Register != NULL && Unregister != NULL, "a function is not exported\n");
    if (Register == NULL || Unregister == NULL)
        return;
    SetLastError(0xdeadbeef);
    Result = Register(&Subscription, PolicyChanged, NULL);
    if (is_reactos())
    {
        ok(!Result && GetLastError() == ERROR_NOT_SUPPORTED && Subscription == NULL,
           "a subscription that never reports: %d, %lu, %p\n", Result, GetLastError(), Subscription);
        return;
    }
    ok(Result && Subscription != NULL, "register: %lu, %p\n", GetLastError(), Subscription);
    if (Result)
        ok(Unregister(Subscription), "unregister: %lu\n", GetLastError());
}

static void TestEventSource(void)
{
    static const WCHAR Sources[] = L"SYSTEM\\CurrentControlSet\\Services\\EventLog\\Security\\";
    WCHAR Source[64], Path[160];
    AUTHZ_SOURCE_SCHEMA_REGISTRATION Registration = {0}, *Entries;
    WCHAR Text[MAX_PATH];
    DWORD Size = sizeof(Text), Count = 0, Length = 0, Index, Found = 0;

    swprintf(Source, _countof(Source), L"LiberNT-authz-%08lx-%08lx", GetCurrentProcessId(), GetTickCount());
    swprintf(Path, _countof(Path), L"%ls%ls", Sources, Source);
    Registration.szEventSourceName = Source;
    Registration.szEventMessageFile = L"%SystemRoot%\\System32\\authz.dll";
    if (!AuthzInstallSecurityEventSource(0, &Registration))
    {
        ok(GetLastError() == ERROR_ACCESS_DENIED, "install: %lu\n", GetLastError());
        skip("a security event source needs an administrator\n");
        return;
    }
    ok(RegGetValueW(HKEY_LOCAL_MACHINE, Path, L"EventMessageFile", RRF_RT_REG_SZ, NULL, Text, &Size) == ERROR_SUCCESS &&
       !wcscmp(Text, Registration.szEventMessageFile), "wrong message file\n");
    ok(!AuthzInstallSecurityEventSource(0, &Registration), "installed twice\n");

    ok(!AuthzEnumerateSecurityEventSources(0, NULL, &Count, &Length), "enumerated into nothing\n");
    Entries = calloc(1, Length + 1);
    ok(AuthzEnumerateSecurityEventSources(0, Entries, &Count, &Length), "enumerate: %lu\n", GetLastError());
    for (Index = 0; Index < Count; Index++)
        Found += !wcscmp(Entries[Index].szEventSourceName, Source);
    ok(Found == 1, "source listed %lu times\n", Found);
    free(Entries);

    ok(AuthzUninstallSecurityEventSource(0, Source), "uninstall: %lu\n", GetLastError());
    ok(!AuthzUninstallSecurityEventSource(0, Source), "uninstalled twice\n");
    ok(!AuthzUninstallSecurityEventSource(0, L"a\\b"), "took a path for a name\n");
}

START_TEST(AccessCheck)
{
    LARGE_INTEGER Expiration;
    AUTHZ_CLIENT_CONTEXT_HANDLE Context = NULL;
    HANDLE Process, Token;
    PTOKEN_USER User;

    ok(AuthzInitializeResourceManager(AUTHZ_RM_FLAG_NO_AUDIT, NULL, NULL, NULL, L"apitest", &Manager),
       "manager: %lu\n", GetLastError());
    ok(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_DUPLICATE, &Process), "token: %lu\n", GetLastError());
    ok(DuplicateToken(Process, SecurityImpersonation, &Token), "copy: %lu\n", GetLastError());

    Expiration.QuadPart = 0x123456789;
    ok(AuthzInitializeContextFromToken(0, Token, Manager, &Expiration, Id, NULL, &Context), "context: %lu\n",
       GetLastError());
    if (Context == NULL)
    {
        skip("no client context\n");
        return;
    }
    TestToken(Token, Context);
    User = Query(Context, AuthzContextInfoUserSid);
    if (User)
        TestSids(User->User.Sid);
    free(User);
    TestCache(Context);
    TestClaims(Context);
    TestLocalAttributes(Token, Context);
    TestDynamicGroups(Token);
    TestPolicyChange();
    TestEventSource();
    ok(AuthzFreeContext(Context), "AuthzFreeContext: %lu\n", GetLastError());
    ok(!AuthzFreeContext(NULL), "freed nothing\n");
    AuthzFreeResourceManager(Manager);
    CloseHandle(Token);
    CloseHandle(Process);
}
