/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests the security descriptor of a named pipe endpoint, supplied by its server or not
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <apitest.h>
#include <windows.h>
#include <rpc.h>
#include <aclapi.h>
#include <sddl.h>

/* A server that is no administrator, as one that runs as NetworkService, cannot give its pipe to Administrators */
static
VOID
TestDefaultOwner(VOID)
{
    BYTE Admins[SECURITY_MAX_SID_SIZE];
    SID_AND_ATTRIBUTES Disabled = { Admins, 0 };
    DWORD Length = sizeof(Admins);
    HANDLE Token, Restricted = NULL;
    RPC_STATUS Status;

    ok(CreateWellKnownSid(WinBuiltinAdministratorsSid, NULL, Admins, &Length), "CreateWellKnownSid failed with %lu\n",
       GetLastError());
    ok(OpenProcessToken(GetCurrentProcess(), TOKEN_ALL_ACCESS, &Token), "OpenProcessToken failed with %lu\n", GetLastError());
    ok(CreateRestrictedToken(Token, DISABLE_MAX_PRIVILEGE, 1, &Disabled, 0, NULL, 0, NULL, &Restricted),
       "CreateRestrictedToken failed with %lu\n", GetLastError());
    CloseHandle(Token);
    if (!Restricted)
        return;
    ok(ImpersonateLoggedOnUser(Restricted), "ImpersonateLoggedOnUser failed with %lu\n", GetLastError());
    Status = RpcServerUseProtseqEpW((RPC_WSTR)L"ncacn_np", RPC_C_PROTSEQ_MAX_REQS_DEFAULT,
                                    (RPC_WSTR)L"\\pipe\\LiberNTEndpointDefaultOwner", NULL);
    RevertToSelf();
    ok(Status == RPC_S_OK, "RpcServerUseProtseqEp without administrator rights returned %ld\n", Status);
    CloseHandle(Restricted);
}

static
HANDLE
AddInstance(PCWSTR Name)
{
    return CreateNamedPipeW(Name, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED, PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE,
                            PIPE_UNLIMITED_INSTANCES, 4096, 4096, 5000, NULL);
}

/* Without a descriptor everybody can connect, but only the user of the server, SYSTEM and administrators can serve */
static
VOID
TestDefaultAccess(VOID)
{
    static const WCHAR Name[] = L"\\\\.\\pipe\\LiberNTEndpointDefaultAccess";
    BYTE World[SECURITY_MAX_SID_SIZE], Code[SECURITY_MAX_SID_SIZE];
    SID_AND_ATTRIBUTES Restricting[] = { { World, 0 }, { Code, 0 } };
    DWORD Length = sizeof(World), Error;
    HANDLE Token, Restricted = NULL, Sandbox = NULL, Pipe, Other;
    RPC_STATUS Status;

    Status = RpcServerUseProtseqEpW((RPC_WSTR)L"ncacn_np", RPC_C_PROTSEQ_MAX_REQS_DEFAULT,
                                    (RPC_WSTR)L"\\pipe\\LiberNTEndpointDefaultAccess", NULL);
    ok(Status == RPC_S_OK, "RpcServerUseProtseqEp returned %ld\n", Status);
    if (Status != RPC_S_OK)
        return;

    /* This token has only the rights of Everyone, as another user would */
    ok(CreateWellKnownSid(WinWorldSid, NULL, World, &Length), "CreateWellKnownSid failed with %lu\n", GetLastError());
    Length = sizeof(Code);
    ok(CreateWellKnownSid(WinRestrictedCodeSid, NULL, Code, &Length), "CreateWellKnownSid failed with %lu\n", GetLastError());
    ok(OpenProcessToken(GetCurrentProcess(), TOKEN_ALL_ACCESS, &Token), "OpenProcessToken failed with %lu\n", GetLastError());
    ok(CreateRestrictedToken(Token, 0, 0, NULL, 0, NULL, 1, Restricting, &Restricted),
       "CreateRestrictedToken failed with %lu\n", GetLastError());
    ok(CreateRestrictedToken(Token, 0, 0, NULL, 0, NULL, 2, Restricting, &Sandbox),
       "CreateRestrictedToken failed with %lu\n", GetLastError());
    CloseHandle(Token);
    if (!Restricted || !Sandbox)
        return;

    /* A sandboxed server has RESTRICTED in addition */
    ok(ImpersonateLoggedOnUser(Sandbox), "ImpersonateLoggedOnUser failed with %lu\n", GetLastError());
    Pipe = AddInstance(Name);
    Error = Pipe == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
    RevertToSelf();
    CloseHandle(Sandbox);
    ok(Error == ERROR_SUCCESS, "A sandboxed server cannot add an instance: %lu\n", Error);
    if (Pipe != INVALID_HANDLE_VALUE)
        CloseHandle(Pipe);

    ok(ImpersonateLoggedOnUser(Restricted), "ImpersonateLoggedOnUser failed with %lu\n", GetLastError());
    Other = AddInstance(L"\\\\.\\pipe\\LiberNTEndpointOwnName");
    Error = Other == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
    Pipe = AddInstance(Name);
    Length = Pipe == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
    RevertToSelf();
    ok(Error == ERROR_SUCCESS, "Everyone cannot create a pipe at all: %lu\n", Error);
    ok(Length == ERROR_ACCESS_DENIED, "Everyone adds an instance: %lu\n", Length);
    if (Other != INVALID_HANDLE_VALUE)
        CloseHandle(Other);
    if (Pipe != INVALID_HANDLE_VALUE)
        CloseHandle(Pipe);

    Pipe = AddInstance(Name);
    ok(Pipe != INVALID_HANDLE_VALUE, "The user of the server cannot add an instance: %lu\n", GetLastError());

    ok(ImpersonateLoggedOnUser(Restricted), "ImpersonateLoggedOnUser failed with %lu\n", GetLastError());
    Other = CreateFileW(Name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    Error = Other == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
    RevertToSelf();
    ok(Error == ERROR_SUCCESS, "Everyone cannot connect: %lu\n", Error);
    if (Other != INVALID_HANDLE_VALUE)
        CloseHandle(Other);
    if (Pipe != INVALID_HANDLE_VALUE)
        CloseHandle(Pipe);
    CloseHandle(Restricted);
}

START_TEST(EndpointSecurity)
{
    PSECURITY_DESCRIPTOR Supplied = NULL, Applied = NULL;
    PACL Dacl = NULL, Sacl = NULL;
    ACCESS_ALLOWED_ACE *Allowed;
    SYSTEM_MANDATORY_LABEL_ACE *Label;
    PSID Everyone = NULL, Admins = NULL, Untrusted = NULL;
    RPC_STATUS Status;
    HANDLE Pipe;
    DWORD Error;

    TestDefaultOwner();
    TestDefaultAccess();

    ok(ConvertStringSecurityDescriptorToSecurityDescriptorW(
           L"O:BAD:(A;;0x12019b;;;WD)(A;;FA;;;BA)S:(ML;;NW;;;S-1-16-0)", SDDL_REVISION_1, &Supplied, NULL),
       "ConvertStringSecurityDescriptorToSecurityDescriptor failed with %lu\n", GetLastError());
    ok(ConvertStringSidToSidW(L"WD", &Everyone) && ConvertStringSidToSidW(L"BA", &Admins) &&
       ConvertStringSidToSidW(L"S-1-16-0", &Untrusted), "ConvertStringSidToSid failed with %lu\n", GetLastError());
    if (!Supplied || !Everyone || !Admins || !Untrusted)
        return;

    Status = RpcServerUseProtseqEpW((RPC_WSTR)L"ncacn_np", RPC_C_PROTSEQ_MAX_REQS_DEFAULT,
                                    (RPC_WSTR)L"\\pipe\\LiberNTEndpointSecurity", Supplied);
    ok(Status == RPC_S_OK, "RpcServerUseProtseqEp returned %ld\n", Status);
    if (Status != RPC_S_OK)
        return;

    Pipe = CreateFileW(L"\\\\.\\pipe\\LiberNTEndpointSecurity", READ_CONTROL, 0, NULL, OPEN_EXISTING, 0, NULL);
    ok(Pipe != INVALID_HANDLE_VALUE, "Opening the endpoint pipe failed with %lu\n", GetLastError());
    if (Pipe == INVALID_HANDLE_VALUE)
        return;
    Error = GetSecurityInfo(Pipe, SE_KERNEL_OBJECT, DACL_SECURITY_INFORMATION | LABEL_SECURITY_INFORMATION,
                            NULL, NULL, &Dacl, &Sacl, &Applied);
    ok(Error == ERROR_SUCCESS, "GetSecurityInfo failed with %lu\n", Error);
    CloseHandle(Pipe);
    if (Error != ERROR_SUCCESS)
        return;

    ok(Dacl && Dacl->AceCount == 2, "The pipe DACL has %u entries, expected 2\n", Dacl ? Dacl->AceCount : 0);
    if (Dacl && Dacl->AceCount == 2 && GetAce(Dacl, 0, (void **)&Allowed))
    {
        ok(Allowed->Header.AceType == ACCESS_ALLOWED_ACE_TYPE && Allowed->Mask == 0x12019b &&
           EqualSid((PSID)&Allowed->SidStart, Everyone), "First entry is type %u mask %#lx\n",
           Allowed->Header.AceType, Allowed->Mask);
        ok(GetAce(Dacl, 1, (void **)&Allowed) && Allowed->Header.AceType == ACCESS_ALLOWED_ACE_TYPE &&
           Allowed->Mask == FILE_ALL_ACCESS && EqualSid((PSID)&Allowed->SidStart, Admins),
           "Second entry is type %u mask %#lx\n", Allowed->Header.AceType, Allowed->Mask);
    }
    ok(Sacl && Sacl->AceCount == 1, "The pipe has %u label entries, expected 1\n", Sacl ? Sacl->AceCount : 0);
    if (Sacl && Sacl->AceCount == 1 && GetAce(Sacl, 0, (void **)&Label))
    {
        ok(Label->Header.AceType == SYSTEM_MANDATORY_LABEL_ACE_TYPE && Label->Mask == SYSTEM_MANDATORY_LABEL_NO_WRITE_UP &&
           EqualSid((PSID)&Label->SidStart, Untrusted), "The label entry is type %u mask %#lx\n",
           Label->Header.AceType, Label->Mask);
    }

    LocalFree(Applied);
    LocalFree(Supplied);
    LocalFree(Everyone);
    LocalFree(Admins);
    LocalFree(Untrusted);
}
