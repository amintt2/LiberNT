/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test for LsaManageSidNameMapping
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <ndk/psfuncs.h>
#include <ndk/setypes.h>
#include <ntsecapi.h>
#include <sddl.h>
#include <tlhelp32.h>
#include <libernt/lsasidname.h>
#include <lm.h>

#define DOMAIN_NAME L"LNT Test Domain"
#define GROUP_NAME L"LNT Test Group"
#define USER_NAME L"LNT Test User"
#define DOMAIN_SID L"S-1-5-109"
#define GROUP_SID L"S-1-5-109-0"
#define USER_SID L"S-1-5-109-11-22-33-44-55-66"

typedef NTSTATUS (WINAPI *MANAGE_FN)(LSA_SID_NAME_MAPPING_OPERATION_TYPE, PLSA_SID_NAME_MAPPING_OPERATION_INPUT,
                                     PLSA_SID_NAME_MAPPING_OPERATION_OUTPUT *);

#define OTHER_DOMAIN_NAME L"LNT Other Domain"
#define OTHER_DOMAIN_SID L"S-1-5-108"
#define LOOKUP_THREADS 4
#define ROUNDS 300

static MANAGE_FN pManage;
static struct
{
    WCHAR Domain[64];
    WCHAR Account[64];
} Created[16];
static ULONG CreatedCount;

static
NTSTATUS
ManageRaw(
    _In_ LSA_SID_NAME_MAPPING_OPERATION_TYPE Type,
    _In_ PCUNICODE_STRING Domain,
    _In_ PCUNICODE_STRING Account,
    _In_opt_ PSID Sid,
    _Out_ LSA_SID_NAME_MAPPING_OPERATION_ERROR *Error)
{
    LSA_SID_NAME_MAPPING_OPERATION_INPUT Input = { { { 0 } } };
    PLSA_SID_NAME_MAPPING_OPERATION_OUTPUT Output = NULL;
    NTSTATUS Status;

    Input.AddInput.DomainName = *Domain;
    Input.AddInput.AccountName = *Account;
    if (Type == LsaSidNameMappingOperation_Add)
        Input.AddInput.Sid = Sid;
    Status = pManage(Type, &Input, &Output);
    ok(Output != NULL, "No output, status %#lx\n", Status);
    *Error = Output ? Output->AddOutput.ErrorCode : LsaSidNameMappingOperation_NonMappingError;
    if (Output)
        ok(LsaFreeMemory(Output) == STATUS_SUCCESS, "LsaFreeMemory failed\n");
    return Status;
}

/* Records what this run adds: only that may be removed */
static
NTSTATUS
Manage(
    _In_ LSA_SID_NAME_MAPPING_OPERATION_TYPE Type,
    _In_ PCWSTR Domain,
    _In_opt_ PCWSTR Account,
    _In_opt_ PCWSTR SidString,
    _Out_ LSA_SID_NAME_MAPPING_OPERATION_ERROR *Error)
{
    UNICODE_STRING DomainName, AccountName;
    PSID Sid = NULL;
    NTSTATUS Status;
    ULONG i;

    RtlInitUnicodeString(&DomainName, Domain);
    RtlInitUnicodeString(&AccountName, Account);
    if (SidString)
        ok(ConvertStringSidToSidW(SidString, &Sid), "%ls: error %lu\n", SidString, GetLastError());
    Status = ManageRaw(Type, &DomainName, &AccountName, Sid, Error);
    LocalFree(Sid);
    if (!NT_SUCCESS(Status))
        return Status;

    if (Type == LsaSidNameMappingOperation_Add)
    {
        ok(CreatedCount < ARRAYSIZE(Created), "Too many mappings\n");
        if (CreatedCount == ARRAYSIZE(Created))
            return Status;
        StringCchCopyW(Created[CreatedCount].Domain, ARRAYSIZE(Created[0].Domain), Domain);
        StringCchCopyW(Created[CreatedCount++].Account, ARRAYSIZE(Created[0].Account), Account ? Account : L"");
        return Status;
    }
    for (i = CreatedCount; i-- > 0;)
    {
        if (!_wcsicmp(Created[i].Domain, Domain) && (!Account || !_wcsicmp(Created[i].Account, Account)))
            Created[i] = Created[--CreatedCount];
    }
    return Status;
}

static
void
RemoveCreated(void)
{
    LSA_SID_NAME_MAPPING_OPERATION_ERROR Error;
    UNICODE_STRING DomainName, AccountName;
    BOOL Accounts;
    ULONG i;

    for (Accounts = TRUE; Accounts >= FALSE; Accounts--)
    {
        for (i = 0; i < CreatedCount; i++)
        {
            RtlInitUnicodeString(&DomainName, Created[i].Domain);
            RtlInitUnicodeString(&AccountName, Created[i].Account);
            if ((AccountName.Length != 0) == Accounts)
                ManageRaw(LsaSidNameMappingOperation_Remove, &DomainName, &AccountName, NULL, &Error);
        }
    }
    CreatedCount = 0;
}

static
BOOL
CheckResult(
    _In_ int Line,
    _In_ LSA_SID_NAME_MAPPING_OPERATION_TYPE Type,
    _In_ PCWSTR Domain,
    _In_opt_ PCWSTR Account,
    _In_opt_ PCWSTR SidString,
    _In_ NTSTATUS ExpectedStatus,
    _In_ LSA_SID_NAME_MAPPING_OPERATION_ERROR ExpectedError)
{
    LSA_SID_NAME_MAPPING_OPERATION_ERROR Error;
    NTSTATUS Status = Manage(Type, Domain, Account, SidString, &Error);

    ok_(__FILE__, Line)(Status == ExpectedStatus, "status %#lx instead of %#lx\n", Status, ExpectedStatus);
    ok_(__FILE__, Line)(Error == ExpectedError, "mapping error %d instead of %d\n", Error, ExpectedError);
    return NT_SUCCESS(Status);
}

#define ADD(Domain, Account, Sid, Status, Error) \
    CheckResult(__LINE__, LsaSidNameMappingOperation_Add, Domain, Account, Sid, Status, LsaSidNameMappingOperation_##Error)
#define REMOVE(Domain, Account, Status, Error) \
    CheckResult(__LINE__, LsaSidNameMappingOperation_Remove, Domain, Account, NULL, Status, LsaSidNameMappingOperation_##Error)

static
void
CheckLookup(
    _In_ int Line,
    _In_ PCWSTR SidString,
    _In_ PCWSTR QualifiedName,
    _In_opt_ PCWSTR ExpectedName)
{
    WCHAR Name[64] = L"", Domain[64] = L"";
    BYTE Buffer[SECURITY_MAX_SID_SIZE];
    DWORD NameLength = ARRAYSIZE(Name), DomainLength = ARRAYSIZE(Domain), SidLength = sizeof(Buffer);
    SID_NAME_USE Use;
    PSID Sid = NULL;
    BOOL Ret;

    ok_(__FILE__, Line)(ConvertStringSidToSidW(SidString, &Sid), "error %lu\n", GetLastError());
    Ret = LookupAccountSidW(NULL, Sid, Name, &NameLength, Domain, &DomainLength, &Use);
    ok_(__FILE__, Line)(Ret == (ExpectedName != NULL), "LookupAccountSid returned %d, error %lu\n", Ret, GetLastError());
    ok_(__FILE__, Line)(!wcscmp(Name, ExpectedName ? ExpectedName : L""), "name %ls\n", Name);
    ok_(__FILE__, Line)(!wcscmp(Domain, ExpectedName ? DOMAIN_NAME : L""), "domain %ls\n", Domain);

    DomainLength = ARRAYSIZE(Domain);
    Ret = LookupAccountNameW(NULL, QualifiedName, Buffer, &SidLength, Domain, &DomainLength, &Use);
    ok_(__FILE__, Line)(Ret == (ExpectedName != NULL), "LookupAccountName returned %d, error %lu\n", Ret, GetLastError());
    ok_(__FILE__, Line)(!Ret || EqualSid(Buffer, Sid), "LookupAccountName found another SID\n");
    LocalFree(Sid);
}

#define LOOKUP(Sid, Name, Expected) CheckLookup(__LINE__, Sid, Name, Expected)

/* Microsoft documents STATUS_INVALID_PARAMETER for conflicts. The other failure codes and the cascade are not confirmed on Windows. */
static
void
TestMappings(void)
{
    LOOKUP(USER_SID, DOMAIN_NAME L"\\" USER_NAME, NULL);
    ADD(DOMAIN_NAME, USER_NAME, USER_SID, STATUS_NO_SUCH_DOMAIN, DomainNotFound);

    ADD(DOMAIN_NAME, NULL, L"S-1-5-79", STATUS_INVALID_PARAMETER, NonMappingError);
    ADD(DOMAIN_NAME, NULL, L"S-1-5-112", STATUS_INVALID_PARAMETER, NonMappingError);
    ADD(DOMAIN_NAME, NULL, L"S-1-15-109", STATUS_INVALID_PARAMETER, NonMappingError);
    ADD(DOMAIN_NAME, NULL, NULL, STATUS_INVALID_PARAMETER, NonMappingError);

    if (!ADD(DOMAIN_NAME, NULL, DOMAIN_SID, STATUS_SUCCESS, Success))
        return;
    ADD(DOMAIN_NAME, NULL, OTHER_DOMAIN_SID, STATUS_INVALID_PARAMETER, NameCollision);
    ADD(OTHER_DOMAIN_NAME, NULL, DOMAIN_SID, STATUS_INVALID_PARAMETER, SidCollision);
    ADD(DOMAIN_NAME, USER_NAME, L"S-1-5-108-1", STATUS_INVALID_SID, DomainSidPrefixMismatch);

    ADD(DOMAIN_NAME, GROUP_NAME, GROUP_SID, STATUS_SUCCESS, Success);
    ADD(DOMAIN_NAME, USER_NAME, USER_SID, STATUS_SUCCESS, Success);
    ADD(DOMAIN_NAME, USER_NAME, L"S-1-5-109-7", STATUS_INVALID_PARAMETER, NameCollision);
    ADD(DOMAIN_NAME, L"LNT Other User", USER_SID, STATUS_INVALID_PARAMETER, SidCollision);
    LOOKUP(GROUP_SID, DOMAIN_NAME L"\\" GROUP_NAME, GROUP_NAME);
    LOOKUP(USER_SID, DOMAIN_NAME L"\\" USER_NAME, USER_NAME);

    REMOVE(DOMAIN_NAME, USER_NAME, STATUS_SUCCESS, Success);
    REMOVE(DOMAIN_NAME, USER_NAME, STATUS_NOT_FOUND, MappingNotFound);
    LOOKUP(USER_SID, DOMAIN_NAME L"\\" USER_NAME, NULL);
    LOOKUP(GROUP_SID, DOMAIN_NAME L"\\" GROUP_NAME, GROUP_NAME);

    /* Unconfirmed on Windows: the domain takes the remaining account with it */
    REMOVE(DOMAIN_NAME, NULL, STATUS_SUCCESS, Success);
    LOOKUP(GROUP_SID, DOMAIN_NAME L"\\" GROUP_NAME, NULL);
    REMOVE(DOMAIN_NAME, GROUP_NAME, STATUS_NOT_FOUND, MappingNotFound);
    REMOVE(DOMAIN_NAME, NULL, STATUS_NOT_FOUND, MappingNotFound);
    if (ADD(DOMAIN_NAME, NULL, DOMAIN_SID, STATUS_SUCCESS, Success))
    {
        LOOKUP(GROUP_SID, DOMAIN_NAME L"\\" GROUP_NAME, NULL);
        REMOVE(DOMAIN_NAME, NULL, STATUS_SUCCESS, Success);
    }
}

static
void
TestInvalidInput(void)
{
    static WCHAR Text[] = DOMAIN_NAME;
    static SID ValidSid = { SID_REVISION, 1, { SECURITY_NT_AUTHORITY }, { 109 } };
    static SID NoSubAuthority = { SID_REVISION, 0, { SECURITY_NT_AUTHORITY }, { 109 } };
    static SID BadRevision = { SID_REVISION + 1, 1, { SECURITY_NT_AUTHORITY }, { 109 } };
    struct { SID Sid; ULONG More[SID_MAX_SUB_AUTHORITIES]; } TooLong = { { SID_REVISION, SID_MAX_SUB_AUTHORITIES + 1, { SECURITY_NT_AUTHORITY }, { 109 } } };
    UNICODE_STRING Good = RTL_CONSTANT_STRING(Text), Empty = { 0 };
    struct
    {
        const char *Name;
        UNICODE_STRING Domain, Account;
        PSID Sid;
    } Tests[] =
    {
        { "no domain name", Empty, Empty, &ValidSid },
        { "account without a domain name", Empty, Good, &ValidSid },
        { "domain name without a buffer", { 8, 8, NULL }, Empty, &ValidSid },
        { "account name without a buffer", Good, { 8, 8, NULL }, &ValidSid },
        { "domain name with an odd length", { 7, 8, Text }, Empty, &ValidSid },
        { "account name with an odd length", Good, { 7, 8, Text }, &ValidSid },
        { "no SID", Good, Empty, NULL },
        { "SID without a sub-authority", Good, Empty, &NoSubAuthority },
        { "SID with another revision", Good, Empty, &BadRevision },
        { "SID with too many sub-authorities", Good, Empty, &TooLong },
    };
    LSA_SID_NAME_MAPPING_OPERATION_INPUT Input = { { { 0 } } };
    PLSA_SID_NAME_MAPPING_OPERATION_OUTPUT Output;
    LSA_SID_NAME_MAPPING_OPERATION_ERROR Error;
    NTSTATUS Status;
    PWCHAR Long;
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Tests); i++)
    {
        winetest_push_context("%s", Tests[i].Name);
        Status = ManageRaw(LsaSidNameMappingOperation_Add, &Tests[i].Domain, &Tests[i].Account, Tests[i].Sid, &Error);
        ok(!NT_SUCCESS(Status), "status %#lx\n", Status);
        ok(Error == LsaSidNameMappingOperation_NonMappingError, "mapping error %d\n", Error);
        if (NT_SUCCESS(Status))
            ManageRaw(LsaSidNameMappingOperation_Remove, &Tests[i].Domain, &Tests[i].Account, NULL, &Error);
        else
            ok(Status == STATUS_INVALID_PARAMETER, "status %#lx\n", Status);
        winetest_pop_context();
    }

    Long = HeapAlloc(GetProcessHeap(), 0, MAXUSHORT + 1);
    ok(Long != NULL, "Out of memory\n");
    if (Long)
    {
        UNICODE_STRING Name = { MAXUSHORT - 1, MAXUSHORT - 1, Long };

        for (i = 0; i < (MAXUSHORT + 1) / sizeof(WCHAR); i++)
            Long[i] = L'x';
        Status = ManageRaw(LsaSidNameMappingOperation_Add, &Name, &Empty, &ValidSid, &Error);
        ok(Status == STATUS_INVALID_PARAMETER, "status %#lx\n", Status);
        ok(Error == LsaSidNameMappingOperation_NonMappingError, "mapping error %d\n", Error);
        if (NT_SUCCESS(Status))
            ManageRaw(LsaSidNameMappingOperation_Remove, &Name, &Empty, NULL, &Error);
        HeapFree(GetProcessHeap(), 0, Long);
    }

    Input.AddInput.DomainName = Good;
    Input.AddInput.Sid = &ValidSid;
    Output = (PVOID)1;
    Status = pManage((LSA_SID_NAME_MAPPING_OPERATION_TYPE)0x7fff, &Input, &Output);
    ok(Status == STATUS_INVALID_PARAMETER, "status %#lx\n", Status);
    ok(!Output, "output %p\n", Output);
    LOOKUP(DOMAIN_SID, DOMAIN_NAME L"\\" USER_NAME, NULL);
}

typedef struct _RESOLVED
{
    BOOL Found;
    SID_NAME_USE Use;
    WCHAR Domain[64];
    BYTE Sid[SECURITY_MAX_SID_SIZE];
} RESOLVED;

static
void
Resolve(
    _In_ PCWSTR Name,
    _Out_ RESOLVED *Result)
{
    DWORD DomainLength = ARRAYSIZE(Result->Domain), SidLength = sizeof(Result->Sid);

    ZeroMemory(Result, sizeof(*Result));
    Result->Found = LookupAccountNameW(NULL, Name, Result->Sid, &SidLength, Result->Domain, &DomainLength, &Result->Use);
}

static
void
TestExistingNames(void)
{
    static const WCHAR *const Fixed[] = { L"SYSTEM", L"Everyone", L"NT AUTHORITY", L"NT SERVICE", L"BUILTIN", L"Administrators",
                                          L"Mandatory Label", L"Administrator", L"Guest" };
    WCHAR Computer[MAX_COMPUTERNAME_LENGTH + 1], Qualified[2][128];
    LSA_SID_NAME_MAPPING_OPERATION_ERROR Error;
    DWORD Length = ARRAYSIZE(Computer);
    RESOLVED Before[2], After[2], Mapped;
    PSID AccountSid = NULL;
    NTSTATUS Status;
    PCWSTR Name;
    ULONG i;

    ok(GetComputerNameW(Computer, &Length), "error %lu\n", GetLastError());
    ok(ConvertStringSidToSidW(L"S-1-5-109-7", &AccountSid), "error %lu\n", GetLastError());
    if (!ADD(DOMAIN_NAME, NULL, DOMAIN_SID, STATUS_SUCCESS, Success))
        return;
    for (i = 0; i <= ARRAYSIZE(Fixed); i++)
    {
        Name = i < ARRAYSIZE(Fixed) ? Fixed[i] : Computer;
        winetest_push_context("%ls", Name);
        Resolve(Name, &Before[0]);
        ok(Before[0].Found || !wcscmp(Name, L"Mandatory Label"), "The name does not resolve\n");
        StringCchPrintfW(Qualified[0], ARRAYSIZE(Qualified[0]), L"%ls\\%ls", Before[0].Domain, Name);
        StringCchPrintfW(Qualified[1], ARRAYSIZE(Qualified[1]), DOMAIN_NAME L"\\%ls", Name);
        Resolve(Qualified[0], &Before[1]);

        ADD(DOMAIN_NAME, Name, L"S-1-5-109-7", STATUS_SUCCESS, Success);
        Resolve(Qualified[1], &Mapped);
        ok(Mapped.Found && EqualSid(Mapped.Sid, AccountSid), "The added name does not resolve\n");
        Resolve(Name, &After[0]);
        Resolve(Qualified[0], &After[1]);
        ok(!memcmp(Before, After, sizeof(Before)), "An account with this name changed the result\n");
        REMOVE(DOMAIN_NAME, Name, STATUS_SUCCESS, Success);

        /* A domain may be refused, but if it is added it must not hide the account */
        Status = Manage(LsaSidNameMappingOperation_Add, Name, NULL, OTHER_DOMAIN_SID, &Error);
        ok(Status == STATUS_SUCCESS ? Error == LsaSidNameMappingOperation_Success
                                    : Status == STATUS_INVALID_PARAMETER && Error == LsaSidNameMappingOperation_NameCollision,
           "status %#lx, mapping error %d\n", Status, Error);
        Resolve(Name, &After[0]);
        Resolve(Qualified[0], &After[1]);
        ok(!memcmp(Before, After, sizeof(Before)), "A domain with this name changed the result\n");
        if (NT_SUCCESS(Status))
            REMOVE(Name, NULL, STATUS_SUCCESS, Success);
        winetest_pop_context();
    }
    REMOVE(DOMAIN_NAME, NULL, STATUS_SUCCESS, Success);
    LocalFree(AccountSid);
}

typedef enum _LOOKUP_KIND
{
    LookupBySid,
    LookupByName,
    LookupSystem,
    LookupKinds
} LOOKUP_KIND;

static LONG Wrong[LookupKinds], FirstError[LookupKinds], Hits, Misses;
static LONG volatile Stop;
static HANDLE StartEvent;

static
void
CountLookup(
    _In_ LOOKUP_KIND Kind,
    _In_ BOOL Found,
    _In_ BOOL Right)
{
    LONG Error = Found ? ERROR_SUCCESS : GetLastError();

    if (Found && Right)
        InterlockedIncrement(&Hits);
    else if (Error == ERROR_NONE_MAPPED && Kind != LookupSystem)
        InterlockedIncrement(&Misses);
    else if (InterlockedIncrement(&Wrong[Kind]) == 1)
        FirstError[Kind] = Error;
}

static
DWORD
WINAPI
LookupThread(
    _In_ PVOID Unused)
{
    static const PCWSTR Sids[] = { L"S-1-5-109-7", L"S-1-5-108-7" };
    PSID Expected[2] = { NULL, NULL };
    WCHAR Name[64], Domain[64];
    BYTE Sid[SECURITY_MAX_SID_SIZE];
    DWORD NameLength, DomainLength, SidLength;
    SID_NAME_USE Use;
    BOOL Found;
    ULONG i;

    for (i = 0; i < 2; i++)
        ConvertStringSidToSidW(Sids[i], &Expected[i]);
    WaitForSingleObject(StartEvent, INFINITE);
    for (i = 0; !Stop; i++)
    {
        NameLength = ARRAYSIZE(Name);
        DomainLength = ARRAYSIZE(Domain);
        Found = LookupAccountSidW(NULL, Expected[i % 2], Name, &NameLength, Domain, &DomainLength, &Use);
        CountLookup(LookupBySid, Found, Found && !wcscmp(Name, USER_NAME) && !wcscmp(Domain, DOMAIN_NAME) && Use == SidTypeWellKnownGroup);

        DomainLength = ARRAYSIZE(Domain);
        SidLength = sizeof(Sid);
        Found = LookupAccountNameW(NULL, DOMAIN_NAME L"\\" USER_NAME, Sid, &SidLength, Domain, &DomainLength, &Use);
        CountLookup(LookupByName, Found, Found && (EqualSid(Sid, Expected[0]) || EqualSid(Sid, Expected[1])) && !wcscmp(Domain, DOMAIN_NAME));

        DomainLength = ARRAYSIZE(Domain);
        SidLength = sizeof(Sid);
        Found = LookupAccountNameW(NULL, L"SYSTEM", Sid, &SidLength, Domain, &DomainLength, &Use);
        CountLookup(LookupSystem, Found, Found && IsWellKnownSid(Sid, WinLocalSystemSid));
    }
    LocalFree(Expected[0]);
    LocalFree(Expected[1]);
    return 0;
}

static
void
TestThreads(void)
{
    static const PCWSTR DomainSids[] = { DOMAIN_SID, OTHER_DOMAIN_SID }, AccountSids[] = { L"S-1-5-109-7", L"S-1-5-108-7" };
    HANDLE Threads[LOOKUP_THREADS];
    LSA_SID_NAME_MAPPING_OPERATION_ERROR Error;
    ULONG i, Started, Kind, Failures = 0;

    StartEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    for (Started = 0; Started < LOOKUP_THREADS; Started++)
    {
        Threads[Started] = CreateThread(NULL, 0, LookupThread, NULL, 0, NULL);
        ok(Threads[Started] != NULL, "error %lu\n", GetLastError());
        if (!Threads[Started])
            break;
    }
    SetEvent(StartEvent);
    for (i = 0; i < ROUNDS; i++)
    {
        if (Manage(LsaSidNameMappingOperation_Add, DOMAIN_NAME, NULL, DomainSids[i % 2], &Error) != STATUS_SUCCESS)
        {
            Failures++;
            break;
        }
        if (Manage(LsaSidNameMappingOperation_Add, DOMAIN_NAME, USER_NAME, AccountSids[i % 2], &Error) != STATUS_SUCCESS)
            Failures++;
        if (i % 4 < 2 && Manage(LsaSidNameMappingOperation_Remove, DOMAIN_NAME, USER_NAME, NULL, &Error) != STATUS_SUCCESS)
            Failures++;
        if (Manage(LsaSidNameMappingOperation_Remove, DOMAIN_NAME, NULL, NULL, &Error) != STATUS_SUCCESS)
            Failures++;
    }
    InterlockedExchange(&Stop, TRUE);
    WaitForMultipleObjects(Started, Threads, TRUE, INFINITE);
    while (Started)
        CloseHandle(Threads[--Started]);
    CloseHandle(StartEvent);
    ok(!Failures, "%lu changes failed\n", Failures);
    for (Kind = 0; Kind < LookupKinds; Kind++)
        ok(!Wrong[Kind], "Kind %lu: %ld wrong answers, the first with error %ld\n", Kind, Wrong[Kind], FirstError[Kind]);
    trace("%lu rounds, %ld lookups found the name and %ld did not\n", i, Hits, Misses);
}

#define FIRST_ACCOUNT L"LNT First User"
#define SECOND_ACCOUNT L"LNT Second User"
#define FIRST_SID L"S-1-5-109-1"
#define SECOND_SID L"S-1-5-109-2"
/* Long enough for a whole change of the domain between the first and the last entry */
#define BATCH 1000

static LONG BatchAnswers[2], BatchMixed;

/* The accounts belong to two domains that have the same SID one after the other */
static
void
CheckBatch(
    _In_ const BOOLEAN Found[2],
    _In_ const BOOLEAN WrongDomain[2])
{
    ULONG i;

    for (i = 0; i < 2; i++)
    {
        if (Found[i])
            InterlockedIncrement(&BatchAnswers[i]);
    }
    if ((Found[0] && Found[1]) || WrongDomain[0] || WrongDomain[1])
        InterlockedIncrement(&BatchMixed);
}

static
BOOLEAN
IsDomainName(
    _In_ PLSA_REFERENCED_DOMAIN_LIST Domains,
    _In_ LONG Index,
    _In_ PCWSTR Name)
{
    UNICODE_STRING Expected;

    RtlInitUnicodeString(&Expected, Name);
    return Index >= 0 && (ULONG)Index < Domains->Entries && RtlEqualUnicodeString(&Domains->Domains[Index].Name, &Expected, FALSE);
}

static
DWORD
WINAPI
BatchThread(
    _In_ PVOID Policy)
{
    static const PCWSTR DomainNames[] = { DOMAIN_NAME, OTHER_DOMAIN_NAME };
    UNICODE_STRING Qualified[2], *Names;
    PLSA_REFERENCED_DOMAIN_LIST Domains;
    PLSA_TRANSLATED_NAME Accounts;
    PLSA_TRANSLATED_SID2 Translated;
    BOOLEAN Found[2], WrongDomain[2];
    PSID Expected[2] = { NULL, NULL }, *Sids;
    NTSTATUS Status;
    ULONG i;

    Names = HeapAlloc(GetProcessHeap(), 0, BATCH * sizeof(*Names));
    Sids = HeapAlloc(GetProcessHeap(), 0, BATCH * sizeof(*Sids));
    if (!Names || !Sids)
        return 1;
    ConvertStringSidToSidW(FIRST_SID, &Expected[0]);
    ConvertStringSidToSidW(SECOND_SID, &Expected[1]);
    RtlInitUnicodeString(&Qualified[0], DOMAIN_NAME L"\\" FIRST_ACCOUNT);
    RtlInitUnicodeString(&Qualified[1], OTHER_DOMAIN_NAME L"\\" SECOND_ACCOUNT);
    for (i = 0; i < BATCH; i++)
    {
        Sids[i] = Expected[i % 2];
        Names[i] = Qualified[i % 2];
    }
    while (!Stop)
    {
        ZeroMemory(Found, sizeof(Found));
        ZeroMemory(WrongDomain, sizeof(WrongDomain));
        Domains = NULL;
        Accounts = NULL;
        Status = LsaLookupSids(Policy, BATCH, Sids, &Domains, &Accounts);
        for (i = 0; NT_SUCCESS(Status) && i < BATCH; i++)
        {
            if (Accounts[i].Use != SidTypeWellKnownGroup)
                continue;
            Found[i % 2] = TRUE;
            WrongDomain[i % 2] |= !IsDomainName(Domains, Accounts[i].DomainIndex, DomainNames[i % 2]);
        }
        CheckBatch(Found, WrongDomain);
        LsaFreeMemory(Domains);
        LsaFreeMemory(Accounts);

        ZeroMemory(Found, sizeof(Found));
        ZeroMemory(WrongDomain, sizeof(WrongDomain));
        Domains = NULL;
        Translated = NULL;
        Status = LsaLookupNames2(Policy, 0, BATCH, Names, &Domains, &Translated);
        for (i = 0; NT_SUCCESS(Status) && i < BATCH; i++)
        {
            if (Translated[i].Use != SidTypeWellKnownGroup)
                continue;
            Found[i % 2] = TRUE;
            WrongDomain[i % 2] |= !IsDomainName(Domains, Translated[i].DomainIndex, DomainNames[i % 2]);
        }
        CheckBatch(Found, WrongDomain);
        LsaFreeMemory(Domains);
        LsaFreeMemory(Translated);
    }
    LocalFree(Expected[0]);
    LocalFree(Expected[1]);
    HeapFree(GetProcessHeap(), 0, Names);
    HeapFree(GetProcessHeap(), 0, Sids);
    return 0;
}

static
void
TestBatches(void)
{
    static const PCWSTR DomainNames[] = { DOMAIN_NAME, OTHER_DOMAIN_NAME }, AccountNames[] = { FIRST_ACCOUNT, SECOND_ACCOUNT },
                        AccountSids[] = { FIRST_SID, SECOND_SID };
    LSA_OBJECT_ATTRIBUTES Attributes = { sizeof(Attributes) };
    HANDLE Threads[LOOKUP_THREADS];
    LSA_SID_NAME_MAPPING_OPERATION_ERROR Error;
    LSA_HANDLE Policy;
    NTSTATUS Status;
    ULONG i, Started, Failures = 0;

    Status = LsaOpenPolicy(NULL, &Attributes, POLICY_LOOKUP_NAMES, &Policy);
    ok(Status == STATUS_SUCCESS, "status %#lx\n", Status);
    if (!NT_SUCCESS(Status))
        return;
    InterlockedExchange(&Stop, FALSE);
    for (Started = 0; Started < LOOKUP_THREADS; Started++)
    {
        Threads[Started] = CreateThread(NULL, 0, BatchThread, Policy, 0, NULL);
        ok(Threads[Started] != NULL, "error %lu\n", GetLastError());
        if (!Threads[Started])
            break;
    }
    for (i = 0; i < ROUNDS * 4; i++)
    {
        if (Manage(LsaSidNameMappingOperation_Add, DomainNames[i % 2], NULL, DOMAIN_SID, &Error) != STATUS_SUCCESS)
        {
            Failures++;
            break;
        }
        if (Manage(LsaSidNameMappingOperation_Add, DomainNames[i % 2], AccountNames[i % 2], AccountSids[i % 2], &Error) != STATUS_SUCCESS)
            Failures++;
        if (Manage(LsaSidNameMappingOperation_Remove, DomainNames[i % 2], NULL, NULL, &Error) != STATUS_SUCCESS)
            Failures++;
    }
    InterlockedExchange(&Stop, TRUE);
    WaitForMultipleObjects(Started, Threads, TRUE, INFINITE);
    while (Started)
        CloseHandle(Threads[--Started]);
    LsaClose(Policy);
    ok(!Failures, "%lu changes failed\n", Failures);
    ok(!BatchMixed, "%ld answers mix two domains with the same SID\n", BatchMixed);
    trace("%lu rounds, %ld requests found the first account and %ld the second\n", i, BatchAnswers[0], BatchAnswers[1]);
}

static
void
TestCase(void)
{
    if (!ADD(L"LNT TEST domain", NULL, DOMAIN_SID, STATUS_SUCCESS, Success))
        return;
    ADD(DOMAIN_NAME, NULL, OTHER_DOMAIN_SID, STATUS_INVALID_PARAMETER, NameCollision);
    REMOVE(DOMAIN_NAME, NULL, STATUS_SUCCESS, Success);

    if (!ADD(DOMAIN_NAME, NULL, DOMAIN_SID, STATUS_SUCCESS, Success))
        return;
    ADD(L"lnt test DOMAIN", USER_NAME, USER_SID, STATUS_SUCCESS, Success);
    ADD(DOMAIN_NAME, L"lnt TEST user", L"S-1-5-109-7", STATUS_INVALID_PARAMETER, NameCollision);
    LOOKUP(USER_SID, L"LNT test DOMAIN\\lnt TEST user", USER_NAME);
    REMOVE(L"LNT TEST DOMAIN", L"LNT TEST USER", STATUS_SUCCESS, Success);
    LOOKUP(USER_SID, DOMAIN_NAME L"\\" USER_NAME, NULL);
    REMOVE(L"lnt test domain", NULL, STATUS_SUCCESS, Success);
}

/* An account that appears later wins over an added domain with the same name */
static
void
TestLaterAccount(void)
{
    WCHAR Name[UNLEN + 1], Password[] = L"Lnt-4711-Later";
    RESOLVED Domain, Account;
    USER_INFO_1 Info = { Name, Password, 0, USER_PRIV_USER, NULL, NULL, UF_SCRIPT | UF_ACCOUNTDISABLE, NULL };
    PSID Sid = NULL;
    DWORD Error;

    StringCchPrintfW(Name, ARRAYSIZE(Name), L"lnt%08lx%08lx", GetCurrentProcessId(), GetTickCount());
    if (!ADD(Name, NULL, DOMAIN_SID, STATUS_SUCCESS, Success))
        return;
    ok(ConvertStringSidToSidW(DOMAIN_SID, &Sid), "error %lu\n", GetLastError());
    Resolve(Name, &Domain);
    ok(Domain.Found && Domain.Use == SidTypeDomain && EqualSid(Domain.Sid, Sid), "The added domain does not resolve\n");

    Error = NetUserAdd(NULL, 1, (LPBYTE)&Info, NULL);
    ok(Error == NERR_Success, "NetUserAdd returned %lu\n", Error);
    if (Error == NERR_Success)
    {
        Resolve(Name, &Account);
        ok(Account.Found && Account.Use == SidTypeUser && !EqualSid(Account.Sid, Sid), "The domain hides the new account\n");
        Error = NetUserDel(NULL, Name);
        ok(Error == NERR_Success, "NetUserDel returned %lu\n", Error);
    }
    Resolve(Name, &Domain);
    ok(Domain.Found && Domain.Use == SidTypeDomain && EqualSid(Domain.Sid, Sid), "The added domain does not resolve\n");
    REMOVE(Name, NULL, STATUS_SUCCESS, Success);
    LocalFree(Sid);
}

static
HANDLE
OpenSystemToken(void)
{
    PROCESSENTRY32W Entry = { sizeof(Entry) };
    HANDLE Snapshot, Process, Source, Token = NULL;
    BOOLEAN Enabled;
    BOOL More;

    ok(NT_SUCCESS(RtlAdjustPrivilege(SE_DEBUG_PRIVILEGE, TRUE, FALSE, &Enabled)), "No debug privilege\n");
    Snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    for (More = Process32FirstW(Snapshot, &Entry); More && !Token; More = Process32NextW(Snapshot, &Entry))
    {
        if (_wcsicmp(Entry.szExeFile, L"winlogon.exe"))
            continue;
        Process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, Entry.th32ProcessID);
        if (Process && OpenProcessToken(Process, TOKEN_DUPLICATE, &Source))
        {
            DuplicateTokenEx(Source, MAXIMUM_ALLOWED, NULL, SecurityImpersonation, TokenPrimary, &Token);
            CloseHandle(Source);
        }
        CloseHandle(Process);
    }
    CloseHandle(Snapshot);
    return Token;
}

static
void
RunAsSystem(void)
{
    STARTUPINFOW Startup = { sizeof(Startup) };
    WCHAR Command[MAX_PATH + 40], Path[MAX_PATH];
    PROCESS_INFORMATION Process;
    TOKEN_PRIVILEGES Privileges = { 1, { { { SE_ASSIGNPRIMARYTOKEN_PRIVILEGE, 0 }, SE_PRIVILEGE_ENABLED } } };
    HANDLE Token = OpenSystemToken(), Caller = NULL;
    PROCESS_ACCESS_TOKEN Access = { Token, NULL };
    NTSTATUS Status;
    BOOL Ret;

    ok(Token != NULL, "No token of LocalSystem, error %lu\n", GetLastError());
    if (!Token)
        return;
    GetModuleFileNameW(NULL, Path, ARRAYSIZE(Path));
    StringCchPrintfW(Command, ARRAYSIZE(Command), L"\"%s\" LsaManageSidNameMapping system", Path);
    fflush(stdout);
    ok(DuplicateTokenEx(Token, MAXIMUM_ALLOWED, NULL, SecurityImpersonation, TokenImpersonation, &Caller), "error %lu\n", GetLastError());
    ok(AdjustTokenPrivileges(Caller, FALSE, &Privileges, 0, NULL, NULL) && !GetLastError(), "error %lu\n", GetLastError());
    Ret = CreateProcessW(NULL, Command, NULL, NULL, TRUE, CREATE_SUSPENDED, NULL, NULL, &Startup, &Process);
    ok(Ret, "CreateProcess failed, error %lu\n", GetLastError());
    if (Ret)
    {
        ok(SetThreadToken(NULL, Caller), "error %lu\n", GetLastError());
        Status = NtSetInformationProcess(Process.hProcess, ProcessAccessToken, &Access, sizeof(Access));
        RevertToSelf();
        ok(NT_SUCCESS(Status), "The child does not run as LocalSystem, status %#lx\n", Status);
        if (NT_SUCCESS(Status))
            ResumeThread(Process.hThread);
        else
            TerminateProcess(Process.hProcess, 1);
    }
    CloseHandle(Caller);
    CloseHandle(Token);
    if (!Ret)
        return;
    winetest_wait_child_process(Process.hProcess);
    CloseHandle(Process.hThread);
    CloseHandle(Process.hProcess);
}

START_TEST(LsaManageSidNameMapping)
{
    LSA_SID_NAME_MAPPING_OPERATION_ERROR Error;
    WCHAR Unused[64];
    NTSTATUS Status;
    char **Arguments;

    pManage = (MANAGE_FN)GetProcAddress(GetModuleHandleW(L"advapi32.dll"), "LsaManageSidNameMapping");
    ok(pManage != NULL, "advapi32 lacks LsaManageSidNameMapping\n");
    if (!pManage)
        return;

    if (winetest_get_mainargs(&Arguments) > 2 && !strcmp(Arguments[2], "system"))
    {
        TestMappings();
        RemoveCreated();
        TestCase();
        RemoveCreated();
        TestLaterAccount();
        RemoveCreated();
        TestInvalidInput();
        TestExistingNames();
        RemoveCreated();
        TestThreads();
        RemoveCreated();
        TestBatches();
        RemoveCreated();
        return;
    }

    Status = Manage(LsaSidNameMappingOperation_Add, DOMAIN_NAME, NULL, DOMAIN_SID, &Error);
    ok(Status == STATUS_PRIVILEGE_NOT_HELD, "An administrator without the TCB privilege got status %#lx\n", Status);
    ok(Error == LsaSidNameMappingOperation_NonMappingError, "mapping error %d\n", Error);
    RemoveCreated();
    /* A name that nobody else has added */
    StringCchPrintfW(Unused, ARRAYSIZE(Unused), L"LNT Unused %lx %lx", GetCurrentProcessId(), GetTickCount());
    Status = Manage(LsaSidNameMappingOperation_Remove, Unused, NULL, NULL, &Error);
    ok(Status == STATUS_PRIVILEGE_NOT_HELD, "status %#lx\n", Status);
    LOOKUP(DOMAIN_SID, DOMAIN_NAME L"\\" USER_NAME, NULL);
    RunAsSystem();
}
