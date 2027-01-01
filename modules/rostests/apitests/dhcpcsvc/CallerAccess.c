/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests that only administrators can change the IP configuration through the DHCP client service
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>

#define WIN32_NO_STATUS
#include <windows.h>
#include <rpc.h>
#include <dhcpcsvc_c.h>

/* No adapter has this name or index, so a call that is let through changes nothing */
static WCHAR MissingAdapter[] = L"{5D3A1C52-0C0E-4B6B-9B0E-6E1F4C7A9D21}";
#define MISSING_INDEX 0x7FFFFFF0

void __RPC_FAR * __RPC_USER MIDL_user_allocate(SIZE_T Length)
{
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Length);
}

void __RPC_USER MIDL_user_free(void __RPC_FAR *Pointer)
{
    HeapFree(GetProcessHeap(), 0, Pointer);
}

handle_t __RPC_USER
PDHCP_SERVER_NAME_bind(PDHCP_SERVER_NAME ServerName)
{
    RPC_WSTR String;
    handle_t Binding = NULL;

    if (RpcStringBindingComposeW(NULL, (RPC_WSTR)L"ncacn_np", (RPC_WSTR)ServerName, (RPC_WSTR)L"\\pipe\\dhcpcsvc",
                                 NULL, &String) != RPC_S_OK)
        return NULL;
    RpcBindingFromStringBindingW(String, &Binding);
    RpcStringFreeW(&String);
    return Binding;
}

void __RPC_USER
PDHCP_SERVER_NAME_unbind(PDHCP_SERVER_NAME ServerName, handle_t Binding)
{
    RpcBindingFree(&Binding);
}

static
DWORD
CallService(ULONG Function)
{
    DHCPCAPI_PARAMS_ARRAY Params = { 0 };
    LPDHCPCAPI_RESULT_ARRAY Results = NULL;
    DWORD Error;

    RpcTryExcept
    {
        switch (Function)
        {
            case 0:
                Error = EnableDhcp(NULL, MissingAdapter, TRUE);
                break;
            case 1:
                Error = AcquireParameters(NULL, MissingAdapter);
                break;
            case 3:
                Error = ReleaseParameters(NULL, MissingAdapter);
                break;
            case 4:
                Error = FallbackRefreshParams(NULL, MissingAdapter);
                break;
            case 5:
                Error = StaticRefreshParams(NULL, MISSING_INDEX, 0x016433C6, 0x00FFFFFF);
                break;
            case 7:
                Error = RequestParams(NULL, MissingAdapter, NULL, NULL, &Params, &Results);
                break;
            case 8:
                Error = AcquireParametersV6(NULL, MissingAdapter);
                break;
            case 9:
                Error = ReleaseParametersV6(NULL, MissingAdapter);
                break;
            default:
                Error = ERROR_INVALID_FUNCTION;
                break;
        }
    }
    RpcExcept(EXCEPTION_EXECUTE_HANDLER)
    {
        Error = RpcExceptionCode();
    }
    RpcEndExcept;

    return Error;
}

static
VOID
TestCaller(PCSTR Caller, DWORD ChangeError)
{
    static const ULONG Changes[] = { 0, 1, 3, 4, 5, 8, 9 };
    DWORD Error;
    ULONG i;

    for (i = 0; i < RTL_NUMBER_OF(Changes); i++)
    {
        Error = CallService(Changes[i]);
        ok(Error == ChangeError, "%s: function %lu returned %lu, expected %lu\n", Caller, Changes[i], Error, ChangeError);
    }
    Error = CallService(7);
    ok(Error == ERROR_FILE_NOT_FOUND, "%s: the query returned %lu\n", Caller, Error);
}

START_TEST(CallerAccess)
{
    BYTE Admins[SECURITY_MAX_SID_SIZE];
    SID_AND_ATTRIBUTES DenyOnly = { Admins, 0 };
    HANDLE Token, Restricted = NULL;
    DWORD Size = sizeof(Admins);
    BOOL Member = FALSE;
    DWORD Error;

    ok(CreateWellKnownSid(WinBuiltinAdministratorsSid, NULL, Admins, &Size), "CreateWellKnownSid failed with %lu\n",
       GetLastError());
    if (!CheckTokenMembership(NULL, Admins, &Member) || !Member)
    {
        skip("The test needs an administrator\n");
        return;
    }
    Error = CallService(7);
    if (Error != ERROR_FILE_NOT_FOUND)
    {
        skip("The DHCP client service does not answer: %lu\n", Error);
        return;
    }

    TestCaller("Administrator", ERROR_FILE_NOT_FOUND);

    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE | TOKEN_QUERY, &Token))
    {
        ok(FALSE, "OpenProcessToken failed with %lu\n", GetLastError());
        return;
    }
    ok(CreateRestrictedToken(Token, DISABLE_MAX_PRIVILEGE, 1, &DenyOnly, 0, NULL, 0, NULL, &Restricted),
       "CreateRestrictedToken failed with %lu\n", GetLastError());
    CloseHandle(Token);
    if (!Restricted)
        return;

    if (ImpersonateLoggedOnUser(Restricted))
    {
        TestCaller("Ordinary user", ERROR_ACCESS_DENIED);
        ok(RevertToSelf(), "RevertToSelf failed with %lu\n", GetLastError());
    }
    else
    {
        ok(FALSE, "ImpersonateLoggedOnUser failed with %lu\n", GetLastError());
    }
    CloseHandle(Restricted);

    TestCaller("Administrator again", ERROR_FILE_NOT_FOUND);
    /* TODO: a caller in Network Configuration Operators needs an account of its own */
}
