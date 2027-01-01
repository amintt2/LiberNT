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
#include <iptypes.h>
#include <iphlpapi.h>
#include <dhcpcsvc_c.h>
#include <disposable.h>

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
DWORD
QueryOptions(PWSTR AdapterName, DHCPCAPI_PARAMS_ARRAY *Send, DHCPCAPI_PARAMS_ARRAY *Params, PULONG Count)
{
    LPDHCPCAPI_RESULT_ARRAY Results = NULL;
    DWORD Error;

    *Count = 0;
    RpcTryExcept
    {
        Error = RequestParams(NULL, AdapterName, NULL, Send, Params, &Results);
    }
    RpcExcept(EXCEPTION_EXECUTE_HANDLER)
    {
        Error = RpcExceptionCode();
    }
    RpcEndExcept;

    if (Results)
    {
        *Count = Results->ResultsCount;
        if (Results->Results)
            MIDL_user_free(Results->Results);
        if (Results->Data)
            MIDL_user_free(Results->Data);
        MIDL_user_free(Results);
    }
    return Error;
}

static
BOOL
FindLeasedAdapter(PWSTR Name, INT NameLength)
{
    PIP_ADAPTER_INFO Info, Adapter;
    DHCPCAPI_PARAMS_ARRAY None = { 0 };
    ULONG Size = 0, Count;
    BOOL Found = FALSE;

    if (GetAdaptersInfo(NULL, &Size) != ERROR_BUFFER_OVERFLOW)
        return FALSE;
    Info = HeapAlloc(GetProcessHeap(), 0, Size);
    if (!Info)
        return FALSE;
    if (GetAdaptersInfo(Info, &Size) == NO_ERROR)
    {
        for (Adapter = Info; Adapter && !Found; Adapter = Adapter->Next)
        {
            Found = Adapter->DhcpEnabled &&
                    MultiByteToWideChar(CP_ACP, 0, Adapter->AdapterName, -1, Name, NameLength) &&
                    QueryOptions(Name, NULL, &None, &Count) == ERROR_SUCCESS;
        }
    }
    HeapFree(GetProcessHeap(), 0, Info);
    return Found;
}

static
VOID
TestParams(PCSTR Caller, PWSTR AdapterName, DWORD ValidError)
{
    static DHCPCAPI_PARAMS List[513];
    DHCPCAPI_PARAMS_ARRAY Params, Few = { 1, List };
    ULONG i, Count;
    DWORD Error;

    /* The server always sends the option with the type of the message */
    for (i = 0; i < RTL_NUMBER_OF(List); i++)
        List[i].OptionId = 53;

    Params.nParams = 1;
    Params.Params = NULL;
    Error = QueryOptions(AdapterName, NULL, &Params, &Count);
    ok(Error == ERROR_INVALID_PARAMETER, "%s: a count without a list returned %lu\n", Caller, Error);
    Error = QueryOptions(AdapterName, &Params, &Few, &Count);
    ok(Error == ERROR_INVALID_PARAMETER, "%s: a count to send without a list returned %lu\n", Caller, Error);

    Params.nParams = 513;
    Params.Params = List;
    Error = QueryOptions(AdapterName, NULL, &Params, &Count);
    ok(Error == ERROR_INVALID_PARAMETER, "%s: 513 parameters returned %lu\n", Caller, Error);

    Params.nParams = 512;
    Error = QueryOptions(AdapterName, NULL, &Params, &Count);
    ok(Error == ValidError, "%s: 512 parameters returned %lu, expected %lu\n", Caller, Error, ValidError);
    if (Error == ERROR_SUCCESS)
        ok(Count == 512, "%s: 512 parameters gave %lu results\n", Caller, Count);
}

static
VOID
TestCaller(PCSTR Caller, DWORD ChangeError)
{
    static const ULONG Changes[] = { 0, 1, 3, 4, 5, 8, 9 };
    WCHAR Leased[MAX_ADAPTER_NAME_LENGTH + 4];
    DWORD Error;
    ULONG i;

    for (i = 0; i < RTL_NUMBER_OF(Changes); i++)
    {
        Error = CallService(Changes[i]);
        ok(Error == ChangeError, "%s: function %lu returned %lu, expected %lu\n", Caller, Changes[i], Error, ChangeError);
    }
    Error = CallService(7);
    ok(Error == ERROR_FILE_NOT_FOUND, "%s: the query returned %lu\n", Caller, Error);

    TestParams(Caller, MissingAdapter, ERROR_FILE_NOT_FOUND);
    /* A service without the checks crashes with the lock held */
    if (!IsDisposableMachine())
        return;
    if (FindLeasedAdapter(Leased, RTL_NUMBER_OF(Leased)))
        TestParams(Caller, Leased, ERROR_SUCCESS);
    else
        skip("%s: no adapter has a lease\n", Caller);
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
