/*
 * PROJECT:     LiberNT IF Monitor DLL
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The http context of netsh: the IP listen list
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#include <guiddef.h>
#include <http.h>

#include "guid.h"
#include "httpres.h"

static FN_HANDLE_CMD AddListenAddress;
static FN_HANDLE_CMD DeleteListenAddress;
static FN_HANDLE_CMD ShowListenList;

static CMD_ENTRY AddCommands[] =
{
    {L"iplisten", AddListenAddress, IDS_HTTP_ADD_IPLISTEN, IDS_HTTP_ADD_IPLISTEN_USAGE, 0}
};

static CMD_ENTRY DeleteCommands[] =
{
    {L"iplisten", DeleteListenAddress, IDS_HTTP_DELETE_IPLISTEN, IDS_HTTP_DELETE_IPLISTEN_USAGE, 0}
};

static CMD_ENTRY ShowCommands[] =
{
    {L"iplisten", ShowListenList, IDS_HTTP_SHOW_IPLISTEN, IDS_HTTP_SHOW_IPLISTEN_USAGE, 0}
};

/* TODO: cacheparam, flushbuffer, servicestate, setting, sslcert, timeout, urlacl */
static CMD_GROUP_ENTRY HttpGroups[] =
{
    {L"add", IDS_HTTP_ADD, ARRAYSIZE(AddCommands), 0, AddCommands, NULL},
    {L"delete", IDS_HTTP_DELETE, ARRAYSIZE(DeleteCommands), 0, DeleteCommands, NULL},
    {L"show", IDS_HTTP_SHOW, ARRAYSIZE(ShowCommands), 0, ShowCommands, NULL}
};

static BOOL
ParseAddress(PCWSTR Text, PSOCKADDR_STORAGE Address)
{
    PSOCKADDR_IN6 Six = (PSOCKADDR_IN6)Address;
    PSOCKADDR_IN Four = (PSOCKADDR_IN)Address;
    ULONG Scope;
    USHORT Port;

    ZeroMemory(Address, sizeof(*Address));
    if (!RtlIpv4StringToAddressExW(Text, TRUE, &Four->sin_addr, &Port) && !Port)
    {
        Four->sin_family = AF_INET;
        return TRUE;
    }
    ZeroMemory(Address, sizeof(*Address));
    if (!RtlIpv6StringToAddressExW(Text, &Six->sin6_addr, &Scope, &Port) && !Port && !Scope)
    {
        Six->sin6_family = AF_INET6;
        return TRUE;
    }
    return FALSE;
}

static DWORD
ChangeListenList(LPWSTR *Arguments, DWORD Current, DWORD Count, BOOL Add)
{
    TAG_TYPE Tags[] = {{L"ipaddress", NS_REQ_PRESENT, FALSE}};
    HTTPAPI_VERSION Version = HTTPAPI_VERSION_1;
    HTTP_SERVICE_CONFIG_IP_LISTEN_PARAM Param;
    SOCKADDR_STORAGE Address;
    DWORD TagType, Error;

    if (Count - Current != ARRAYSIZE(Tags))
        return ERROR_SHOW_USAGE;
    Error = PreprocessCommand(hDllInstance, Arguments, Current, Count, Tags, ARRAYSIZE(Tags), ARRAYSIZE(Tags),
                              ARRAYSIZE(Tags), &TagType);
    if (Error != ERROR_SUCCESS)
        return Error;
    if (!ParseAddress(Arguments[Current], &Address))
    {
        PrintMessageFromModule(hDllInstance, IDS_HTTP_BAD_ADDRESS, Arguments[Current]);
        return ERROR_SUPPRESS_OUTPUT;
    }

    Error = HttpInitialize(Version, HTTP_INITIALIZE_CONFIG, NULL);
    if (Error == NO_ERROR)
    {
        Param.pAddress = (PSOCKADDR)&Address;
        Param.AddrLength = Address.ss_family == AF_INET ? sizeof(SOCKADDR_IN) : sizeof(SOCKADDR_IN6);
        if (Add)
            Error = HttpSetServiceConfiguration(NULL, HttpServiceConfigIPListenList, &Param, sizeof(Param), NULL);
        else
            Error = HttpDeleteServiceConfiguration(NULL, HttpServiceConfigIPListenList, &Param, sizeof(Param), NULL);
        HttpTerminate(HTTP_INITIALIZE_CONFIG, NULL);
    }
    if (Error != NO_ERROR)
    {
        PrintMessageFromModule(hDllInstance, Add ? IDS_HTTP_ADD_FAILED : IDS_HTTP_DELETE_FAILED, Error);
        PrintError(NULL, Error);
        return ERROR_SUPPRESS_OUTPUT;
    }
    PrintMessageFromModule(hDllInstance, Add ? IDS_HTTP_ADDED : IDS_HTTP_DELETED);
    return ERROR_SUCCESS;
}

static DWORD
WINAPI
AddListenAddress(
    _In_ LPCWSTR Machine,
    _Inout_ LPWSTR *Arguments,
    _In_ DWORD Current,
    _In_ DWORD Count,
    _In_ DWORD Flags,
    _In_ LPCVOID Data,
    _Out_ BOOL *Done)
{
    return ChangeListenList(Arguments, Current, Count, TRUE);
}

static DWORD
WINAPI
DeleteListenAddress(
    _In_ LPCWSTR Machine,
    _Inout_ LPWSTR *Arguments,
    _In_ DWORD Current,
    _In_ DWORD Count,
    _In_ DWORD Flags,
    _In_ LPCVOID Data,
    _Out_ BOOL *Done)
{
    return ChangeListenList(Arguments, Current, Count, FALSE);
}

static VOID
PrintListenAddress(const SOCKADDR_STORAGE *Address)
{
    WCHAR Text[INET6_ADDRSTRLEN];
    ULONG Length = ARRAYSIZE(Text);
    NTSTATUS Status;

    if (Address->ss_family == AF_INET)
        Status = RtlIpv4AddressToStringExW(&((const SOCKADDR_IN *)Address)->sin_addr, 0, Text, &Length);
    else
        Status = RtlIpv6AddressToStringExW(&((const SOCKADDR_IN6 *)Address)->sin6_addr, 0, 0, Text, &Length);
    if (!Status)
        PrintMessageFromModule(hDllInstance, IDS_HTTP_LIST_ROW, Text);
}

static DWORD
WINAPI
ShowListenList(
    _In_ LPCWSTR Machine,
    _Inout_ LPWSTR *Arguments,
    _In_ DWORD Current,
    _In_ DWORD Count,
    _In_ DWORD Flags,
    _In_ LPCVOID Data,
    _Out_ BOOL *Done)
{
    HTTPAPI_VERSION Version = HTTPAPI_VERSION_1;
    PHTTP_SERVICE_CONFIG_IP_LISTEN_QUERY List = NULL;
    ULONG Size = 0, Error, Index;

    if (Count != Current)
        return ERROR_SHOW_USAGE;
    Error = HttpInitialize(Version, HTTP_INITIALIZE_CONFIG, NULL);
    if (Error != NO_ERROR)
        return Error;
    while ((Error = HttpQueryServiceConfiguration(NULL, HttpServiceConfigIPListenList, NULL, 0, List, Size, &Size,
                                                  NULL)) == ERROR_INSUFFICIENT_BUFFER)
    {
        if (List)
            HeapFree(GetProcessHeap(), 0, List);
        List = HeapAlloc(GetProcessHeap(), 0, Size);
        if (List == NULL)
        {
            Error = ERROR_NOT_ENOUGH_MEMORY;
            break;
        }
    }
    if (Error == NO_ERROR)
    {
        PrintMessageFromModule(hDllInstance, IDS_HTTP_LIST_HEADER);
        for (Index = 0; Index < List->AddrCount; Index++)
            PrintListenAddress(&List->AddrList[Index]);
        PrintMessage(L"\n");
    }
    if (List)
        HeapFree(GetProcessHeap(), 0, List);
    HttpTerminate(HTTP_INITIALIZE_CONFIG, NULL);
    return Error;
}

static DWORD
WINAPI
StartHttpContext(
    _In_ const GUID *Parent,
    _In_ DWORD Version)
{
    NS_CONTEXT_ATTRIBUTES Context;

    ZeroMemory(&Context, sizeof(Context));
    Context.dwVersion = 1;
    Context.pwszContext = L"http";
    Context.guidHelper = GUID_IFMON_HTTP;
    Context.ulNumGroups = ARRAYSIZE(HttpGroups);
    Context.pCmdGroups = HttpGroups;
    return RegisterContext(&Context);
}

DWORD
WINAPI
RegisterHttpHelper(VOID)
{
    NS_HELPER_ATTRIBUTES Helper;

    ZeroMemory(&Helper, sizeof(Helper));
    Helper.dwVersion = 1;
    Helper.guidHelper = GUID_IFMON_HTTP;
    Helper.pfnStart = StartHttpContext;
    return RegisterHelper(NULL, &Helper);
}
