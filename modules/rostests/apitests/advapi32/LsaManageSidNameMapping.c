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

#define DOMAIN_NAME L"LNT Test Domain"
#define GROUP_NAME L"LNT Test Group"
#define USER_NAME L"LNT Test User"
#define DOMAIN_SID L"S-1-5-109"
#define GROUP_SID L"S-1-5-109-0"
#define USER_SID L"S-1-5-109-11-22-33-44-55-66"

typedef NTSTATUS (WINAPI *MANAGE_FN)(LSA_SID_NAME_MAPPING_OPERATION_TYPE, PLSA_SID_NAME_MAPPING_OPERATION_INPUT,
                                     PLSA_SID_NAME_MAPPING_OPERATION_OUTPUT *);

static MANAGE_FN pManage;

static
NTSTATUS
Manage(
    _In_ LSA_SID_NAME_MAPPING_OPERATION_TYPE Type,
    _In_ PCWSTR Domain,
    _In_opt_ PCWSTR Account,
    _In_opt_ PCWSTR SidString,
    _Out_ LSA_SID_NAME_MAPPING_OPERATION_ERROR *Error)
{
    LSA_SID_NAME_MAPPING_OPERATION_INPUT Input = { { { 0 } } };
    PLSA_SID_NAME_MAPPING_OPERATION_OUTPUT Output = NULL;
    PSID Sid = NULL;
    NTSTATUS Status;

    RtlInitUnicodeString(&Input.AddInput.DomainName, Domain);
    RtlInitUnicodeString(&Input.AddInput.AccountName, Account);
    if (SidString)
    {
        ok(ConvertStringSidToSidW(SidString, &Sid), "%ls: error %lu\n", SidString, GetLastError());
        Input.AddInput.Sid = Sid;
    }
    *Error = LsaSidNameMappingOperation_NonMappingError;
    Status = pManage(Type, &Input, &Output);
    if (Output)
    {
        *Error = Output->AddOutput.ErrorCode;
        ok(LsaFreeMemory(Output) == STATUS_SUCCESS, "LsaFreeMemory failed\n");
    }
    LocalFree(Sid);
    return Status;
}

static
void
CheckResult(
    _In_ int Line,
    _In_ LSA_SID_NAME_MAPPING_OPERATION_TYPE Type,
    _In_ PCWSTR Domain,
    _In_opt_ PCWSTR Account,
    _In_opt_ PCWSTR SidString,
    _In_ LSA_SID_NAME_MAPPING_OPERATION_ERROR Expected)
{
    LSA_SID_NAME_MAPPING_OPERATION_ERROR Error;
    NTSTATUS Status = Manage(Type, Domain, Account, SidString, &Error);

    ok_(__FILE__, Line)((Status == STATUS_SUCCESS) == (Expected == LsaSidNameMappingOperation_Success), "status %#lx\n", Status);
    ok_(__FILE__, Line)(Error == Expected, "mapping error %d instead of %d, status %#lx\n", Error, Expected, Status);
}

#define ADD(Domain, Account, Sid, Expected) \
    CheckResult(__LINE__, LsaSidNameMappingOperation_Add, Domain, Account, Sid, LsaSidNameMappingOperation_##Expected)
#define REMOVE(Domain, Account, Expected) \
    CheckResult(__LINE__, LsaSidNameMappingOperation_Remove, Domain, Account, NULL, LsaSidNameMappingOperation_##Expected)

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

static
void
TestMappings(void)
{
    LOOKUP(USER_SID, DOMAIN_NAME L"\\" USER_NAME, NULL);
    ADD(DOMAIN_NAME, USER_NAME, USER_SID, DomainNotFound);

    ADD(DOMAIN_NAME, NULL, L"S-1-5-79", NonMappingError);
    ADD(DOMAIN_NAME, NULL, L"S-1-5-112", NonMappingError);
    ADD(DOMAIN_NAME, NULL, L"S-1-15-109", NonMappingError);
    ADD(DOMAIN_NAME, NULL, NULL, NonMappingError);

    ADD(DOMAIN_NAME, NULL, DOMAIN_SID, Success);
    ADD(DOMAIN_NAME, NULL, L"S-1-5-108", NameCollision);
    ADD(L"LNT Other Domain", NULL, DOMAIN_SID, SidCollision);
    ADD(DOMAIN_NAME, USER_NAME, L"S-1-5-108-1", DomainSidPrefixMismatch);

    ADD(DOMAIN_NAME, GROUP_NAME, GROUP_SID, Success);
    ADD(DOMAIN_NAME, USER_NAME, USER_SID, Success);
    ADD(DOMAIN_NAME, USER_NAME, L"S-1-5-109-7", NameCollision);
    ADD(DOMAIN_NAME, L"LNT Other User", USER_SID, SidCollision);
    LOOKUP(GROUP_SID, DOMAIN_NAME L"\\" GROUP_NAME, GROUP_NAME);
    LOOKUP(USER_SID, DOMAIN_NAME L"\\" USER_NAME, USER_NAME);

    REMOVE(DOMAIN_NAME, USER_NAME, Success);
    REMOVE(DOMAIN_NAME, USER_NAME, MappingNotFound);
    LOOKUP(USER_SID, DOMAIN_NAME L"\\" USER_NAME, NULL);
    LOOKUP(GROUP_SID, DOMAIN_NAME L"\\" GROUP_NAME, GROUP_NAME);
    REMOVE(DOMAIN_NAME, GROUP_NAME, Success);
    REMOVE(DOMAIN_NAME, NULL, Success);
    REMOVE(DOMAIN_NAME, NULL, MappingNotFound);
    LOOKUP(GROUP_SID, DOMAIN_NAME L"\\" GROUP_NAME, NULL);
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
    NTSTATUS Status;
    char **Arguments;

    pManage = (MANAGE_FN)GetProcAddress(GetModuleHandleW(L"advapi32.dll"), "LsaManageSidNameMapping");
    ok(pManage != NULL, "advapi32 lacks LsaManageSidNameMapping\n");
    if (!pManage)
        return;

    if (winetest_get_mainargs(&Arguments) > 2 && !strcmp(Arguments[2], "system"))
    {
        TestMappings();
        return;
    }

    Status = Manage(LsaSidNameMappingOperation_Add, DOMAIN_NAME, NULL, DOMAIN_SID, &Error);
    ok(!NT_SUCCESS(Status), "An administrator without the TCB privilege got status %#lx\n", Status);
    LOOKUP(DOMAIN_SID, DOMAIN_NAME L"\\" USER_NAME, NULL);
    RunAsSystem();
}
