/*
 * PROJECT:     LiberNT Windows Event Log API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Sessions, and the end of long operations
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <wchar.h>
#include "wevtapi_private.h"

#define NDEBUG
#include <libernt/debug.h>

static LONG SessionCancels;

static BOOL
IsLocalServer(PCWSTR Server)
{
    static const COMPUTER_NAME_FORMAT Formats[] =
    {
        ComputerNameNetBIOS, ComputerNameDnsHostname, ComputerNameDnsFullyQualified
    };
    WCHAR Name[256];
    DWORD Index, Size;

    if (Server == NULL || *Server == UNICODE_NULL || wcscmp(Server, L".") == 0 || _wcsicmp(Server, L"localhost") == 0)
        return TRUE;
    for (Index = 0; Index < ARRAYSIZE(Formats); Index++)
    {
        Size = ARRAYSIZE(Name);
        if (GetComputerNameExW(Formats[Index], Name, &Size) && _wcsicmp(Name, Server) == 0)
            return TRUE;
    }
    return FALSE;
}

DWORD
CheckSession(
    _In_opt_ EVT_HANDLE Session)
{
    struct channel_handle *Channel;
    BOOL Remote;

    if (Session == NULL)
        return ERROR_SUCCESS;
    Channel = acquire_channel(Session, CHANNEL_SESSION);
    if (Channel == NULL)
        return ERROR_INVALID_HANDLE;
    Remote = Channel->remote;
    release_channel(Channel);
    /* TODO: reach other computers, and other accounts, over the remote protocol of the event log */
    return Remote ? ERROR_NOT_SUPPORTED : ERROR_SUCCESS;
}

LONG
GetSessionCancels(VOID)
{
    return InterlockedCompareExchange(&SessionCancels, 0, 0);
}

EVT_HANDLE
WINAPI
EvtOpenSession(
    _In_ EVT_LOGIN_CLASS LoginClass,
    _In_ PVOID Login,
    _In_ DWORD Timeout,
    _In_ DWORD Flags)
{
    const EVT_RPC_LOGIN *RpcLogin = Login;
    struct channel_handle *Session;

    if (LoginClass != EvtRpcLogin || Login == NULL || Timeout != 0 || Flags != 0)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    Session = alloc_channel(CHANNEL_SESSION);
    if (Session == NULL)
        return NULL;
    Session->remote = !IsLocalServer(RpcLogin->Server) || RpcLogin->User != NULL;
    return register_channel(Session);
}

BOOL
WINAPI
EvtCancel(
    _In_opt_ EVT_HANDLE Object)
{
    struct channel_handle *Channel;

    if (Object == NULL)
    {
        InterlockedIncrement(&SessionCancels);
        SetLastError(ERROR_SUCCESS);
        return TRUE;
    }
    Channel = acquire_any_channel(Object);
    if (Channel == NULL)
        return FALSE;
    if (Channel->kind == CHANNEL_SESSION)
        InterlockedIncrement(&SessionCancels);
    else if (Channel->query != NULL)
        CancelEventQuery(Channel->query);
    release_channel(Channel);
    SetLastError(ERROR_SUCCESS);
    return TRUE;
}
