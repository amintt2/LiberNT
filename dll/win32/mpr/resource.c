/*
 * PROJECT:     LiberNT Multiple Provider Router
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Parents and speed of network resources, connections with provider options
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#include <winnls.h>

#include "wnetpriv.h"

static DWORD Finish(DWORD Status)
{
    if (Status != WN_SUCCESS)
        SetLastError(Status);
    return Status;
}

static BOOL IsEmpty(LPCWSTR String)
{
    return !String || !*String;
}

/* Next provider that has the capability and the function, among those that the caller allows */
static FARPROC NextProvider(DWORD *Index, LPCWSTR Wanted, DWORD Class, DWORD Capability, LPCSTR Function)
{
    PF_NPGetCaps GetCaps;
    HMODULE Module;
    LPCWSTR Name;
    FARPROC Address;

    while (wnetGetProvider((*Index)++, &Module, &Name, &GetCaps))
    {
        if (!IsEmpty(Wanted) && lstrcmpW(Wanted, Name) != 0)
            continue;
        if (!(GetCaps(Class) & Capability))
            continue;
        Address = GetProcAddress(Module, Function);
        if (Address)
            return Address;
    }
    return NULL;
}

static DWORD CheckProvider(LPCWSTR Wanted)
{
    PF_NPGetCaps GetCaps;
    HMODULE Module;
    LPCWSTR Name;
    DWORD Index = 0;

    if (!wnetGetProvider(0, &Module, &Name, &GetCaps))
        return WN_NO_NETWORK;
    if (IsEmpty(Wanted))
        return WN_SUCCESS;
    while (wnetGetProvider(Index++, &Module, &Name, &GetCaps))
    {
        if (!lstrcmpW(Wanted, Name))
            return WN_SUCCESS;
    }
    return WN_BAD_PROVIDER;
}

static void FreeNetResource(NETRESOURCEW *Resource)
{
    free(Resource->lpLocalName);
    free(Resource->lpRemoteName);
    free(Resource->lpComment);
    free(Resource->lpProvider);
}

static BOOL ConvertResource(const NETRESOURCEA *Source, NETRESOURCEW *Target)
{
    Target->dwScope = Source->dwScope;
    Target->dwType = Source->dwType;
    Target->dwDisplayType = Source->dwDisplayType;
    Target->dwUsage = Source->dwUsage;
    Target->lpLocalName = strdupFromAnsi(Source->lpLocalName);
    Target->lpRemoteName = strdupFromAnsi(Source->lpRemoteName);
    Target->lpComment = NULL;
    Target->lpProvider = strdupFromAnsi(Source->lpProvider);
    if ((Source->lpLocalName && !Target->lpLocalName) || (Source->lpRemoteName && !Target->lpRemoteName) ||
        (Source->lpProvider && !Target->lpProvider))
    {
        FreeNetResource(Target);
        return FALSE;
    }
    return TRUE;
}

DWORD WINAPI WNetGetResourceParentW(LPNETRESOURCEW lpNetResource, LPVOID lpBuffer, LPDWORD lpBufferSize)
{
    PF_NPGetResourceParent GetParent;
    DWORD Status, Index = 0;

    if (!lpNetResource || !lpBufferSize || (!lpBuffer && *lpBufferSize))
        return Finish(WN_BAD_POINTER);

    Status = CheckProvider(lpNetResource->lpProvider);
    if (Status != WN_SUCCESS)
        return Finish(Status);
    if (IsEmpty(lpNetResource->lpRemoteName))
        return Finish(WN_BAD_NETNAME);

    Status = WN_BAD_NETNAME;
    while ((GetParent = (PF_NPGetResourceParent)NextProvider(&Index, lpNetResource->lpProvider, WNNC_DIALOG,
                                                             WNNC_DLG_GETRESOURCEPARENT, "NPGetResourceParent")))
    {
        Status = GetParent(lpNetResource, lpBuffer, lpBufferSize);
        if (Status == WN_SUCCESS || Status == WN_MORE_DATA)
            break;
    }
    return Finish(Status);
}

static DWORD AnsiSize(LPCWSTR String)
{
    return String ? WideCharToMultiByte(CP_ACP, 0, String, -1, NULL, 0, NULL, NULL) : 0;
}

static LPSTR StoreAnsi(LPCWSTR String, LPSTR *Next)
{
    LPSTR Target = *Next;
    DWORD Size = AnsiSize(String);

    if (!String)
        return NULL;
    WideCharToMultiByte(CP_ACP, 0, String, -1, Target, Size, NULL, NULL);
    *Next += Size;
    return Target;
}

DWORD WINAPI WNetGetResourceParentA(LPNETRESOURCEA lpNetResource, LPVOID lpBuffer, LPDWORD lpBufferSize)
{
    NETRESOURCEW Resource, *Parent = NULL, *Larger;
    NETRESOURCEA *Result = lpBuffer;
    DWORD Status, Size = 1024, Previous, Needed;
    LPSTR Next;

    if (!lpNetResource || !lpBufferSize || (!lpBuffer && *lpBufferSize))
        return Finish(WN_BAD_POINTER);
    if (!ConvertResource(lpNetResource, &Resource))
        return Finish(WN_OUT_OF_MEMORY);

    do
    {
        Larger = realloc(Parent, Size);
        if (!Larger)
        {
            Status = WN_OUT_OF_MEMORY;
            break;
        }
        Parent = Larger;
        Previous = Size;
        Status = WNetGetResourceParentW(&Resource, Parent, &Size);
    } while (Status == WN_MORE_DATA && Size > Previous);

    if (Status == WN_SUCCESS)
    {
        Needed = sizeof(*Result) + AnsiSize(Parent->lpRemoteName) + AnsiSize(Parent->lpProvider);
        if (*lpBufferSize < Needed)
        {
            *lpBufferSize = Needed;
            Status = WN_MORE_DATA;
        }
        else
        {
            Next = (LPSTR)(Result + 1);
            ZeroMemory(Result, sizeof(*Result));
            Result->dwType = Parent->dwType;
            Result->dwDisplayType = Parent->dwDisplayType;
            Result->dwUsage = Parent->dwUsage;
            Result->lpRemoteName = StoreAnsi(Parent->lpRemoteName, &Next);
            Result->lpProvider = StoreAnsi(Parent->lpProvider, &Next);
        }
    }

    free(Parent);
    FreeNetResource(&Resource);
    return Finish(Status);
}

DWORD WINAPI MultinetGetConnectionPerformanceW(LPNETRESOURCEW lpNetResource, LPNETCONNECTINFOSTRUCT lpNetConnectInfoStruct)
{
    PF_NPGetConnectionPerformance GetPerformance;
    LPWSTR Remote = NULL, Larger;
    LPCWSTR Name;
    DWORD Status, Index = 0, Length = MAX_PATH, Previous;

    if (!lpNetResource || !lpNetConnectInfoStruct)
        return Finish(ERROR_INVALID_ADDRESS);
    if (lpNetConnectInfoStruct->cbStructure != sizeof(*lpNetConnectInfoStruct))
        return Finish(ERROR_INVALID_PARAMETER);

    Status = CheckProvider(lpNetResource->lpProvider);
    if (Status != WN_SUCCESS)
        return Finish(Status);

    Name = lpNetResource->lpRemoteName;
    if (!IsEmpty(lpNetResource->lpLocalName))
    {
        do
        {
            Larger = realloc(Remote, Length * sizeof(WCHAR));
            if (!Larger)
            {
                free(Remote);
                return Finish(WN_OUT_OF_MEMORY);
            }
            Remote = Larger;
            Previous = Length;
            Status = WNetGetConnectionW(lpNetResource->lpLocalName, Remote, &Length);
        } while (Status == WN_MORE_DATA && Length > Previous);
        if (Status != WN_SUCCESS)
        {
            free(Remote);
            return Finish(Status);
        }
        Name = Remote;
    }

    Status = WN_NOT_SUPPORTED;
    if (IsEmpty(Name))
        Status = WN_BAD_NETNAME;
    while (Status != WN_SUCCESS && !IsEmpty(Name) &&
           (GetPerformance = (PF_NPGetConnectionPerformance)NextProvider(&Index, lpNetResource->lpProvider, WNNC_CONNECTION,
                                                                         WNNC_CON_GETPERFORMANCE, "NPGetConnectionPerformance")))
    {
        Status = GetPerformance(Name, lpNetConnectInfoStruct);
    }

    free(Remote);
    return Finish(Status);
}

DWORD WINAPI MultinetGetConnectionPerformanceA(LPNETRESOURCEA lpNetResource, LPNETCONNECTINFOSTRUCT lpNetConnectInfoStruct)
{
    NETRESOURCEW Resource;
    DWORD Status;

    if (!lpNetResource || !lpNetConnectInfoStruct)
        return Finish(ERROR_INVALID_ADDRESS);
    if (!ConvertResource(lpNetResource, &Resource))
        return Finish(WN_OUT_OF_MEMORY);
    Status = MultinetGetConnectionPerformanceW(&Resource, lpNetConnectInfoStruct);
    FreeNetResource(&Resource);
    return Status;
}

/* Only a provider knows the format of the authentication and option buffers */
static DWORD ConnectWithBuffers(HWND Owner, NETRESOURCEW *Resource, PVOID AuthBuffer, DWORD AuthSize, DWORD Flags,
                                PBYTE Options, DWORD OptionsSize)
{
    PF_NPAddConnection4 AddConnection;
    DWORD Status, Index = 0;

    if (!Resource)
        return ERROR_INVALID_PARAMETER;
    Status = CheckProvider(Resource->lpProvider);
    if (Status != WN_SUCCESS)
        return Status;

    /* TODO: remember a connection whose credentials are in a provider buffer, and choose its local device */
    if (IsEmpty(Resource->lpLocalName) ? Flags & CONNECT_REDIRECT : Flags & CONNECT_UPDATE_PROFILE)
        return WN_NOT_SUPPORTED;

    Status = WN_NOT_SUPPORTED;
    while (Status != WN_SUCCESS &&
           (AddConnection = (PF_NPAddConnection4)NextProvider(&Index, Resource->lpProvider, WNNC_CONNECTION,
                                                              WNNC_CON_ADDCONNECTION4, "NPAddConnection4")))
    {
        Status = AddConnection(Owner, Resource, AuthBuffer, AuthSize, Flags, Options, OptionsSize);
    }
    return Status;
}

DWORD WINAPI WNetAddConnection4W(HWND hwndOwner, LPNETRESOURCEW lpNetResource, PVOID pAuthBuffer, DWORD cbAuthBuffer,
                                 DWORD dwFlags, PBYTE lpUseOptions, DWORD cbUseOptions)
{
    if (!pAuthBuffer && !lpUseOptions)
        return WNetAddConnection3W(hwndOwner, lpNetResource, NULL, NULL, dwFlags);
    return Finish(ConnectWithBuffers(hwndOwner, lpNetResource, pAuthBuffer, cbAuthBuffer, dwFlags, lpUseOptions, cbUseOptions));
}

DWORD WINAPI WNetAddConnection4A(HWND hwndOwner, LPNETRESOURCEA lpNetResource, PVOID pAuthBuffer, DWORD cbAuthBuffer,
                                 DWORD dwFlags, PBYTE lpUseOptions, DWORD cbUseOptions)
{
    NETRESOURCEW Resource;
    DWORD Status;

    if (!pAuthBuffer && !lpUseOptions)
        return WNetAddConnection3A(hwndOwner, lpNetResource, NULL, NULL, dwFlags);
    if (!lpNetResource)
        return Finish(ERROR_INVALID_PARAMETER);
    if (!ConvertResource(lpNetResource, &Resource))
        return Finish(WN_OUT_OF_MEMORY);
    Status = WNetAddConnection4W(hwndOwner, &Resource, pAuthBuffer, cbAuthBuffer, dwFlags, lpUseOptions, cbUseOptions);
    FreeNetResource(&Resource);
    return Status;
}

DWORD WINAPI WNetUseConnection4W(HWND hwndOwner, LPNETRESOURCEW lpNetResource, PVOID pAuthBuffer, DWORD cbAuthBuffer,
                                 DWORD dwFlags, PBYTE lpUseOptions, DWORD cbUseOptions, LPWSTR lpAccessName,
                                 LPDWORD lpBufferSize, LPDWORD lpResult)
{
    DWORD Status, Length;
    LPCWSTR Name;
    BOOL Redirected;

    if (!pAuthBuffer && !lpUseOptions)
        return WNetUseConnectionW(hwndOwner, lpNetResource, NULL, NULL, dwFlags, lpAccessName, lpBufferSize, lpResult);
    if (!lpNetResource || (lpAccessName && (!lpBufferSize || !*lpBufferSize)))
        return Finish(ERROR_INVALID_PARAMETER);

    Redirected = !IsEmpty(lpNetResource->lpLocalName);
    Name = Redirected ? lpNetResource->lpLocalName : lpNetResource->lpRemoteName;
    if (IsEmpty(Name))
        return Finish(WN_BAD_NETNAME);

    Length = lstrlenW(Name) + 1;
    if (lpAccessName && *lpBufferSize < Length)
    {
        *lpBufferSize = Length;
        return Finish(WN_MORE_DATA);
    }

    Status = ConnectWithBuffers(hwndOwner, lpNetResource, pAuthBuffer, cbAuthBuffer, dwFlags, lpUseOptions, cbUseOptions);
    if (Status == WN_SUCCESS)
    {
        if (lpAccessName)
            CopyMemory(lpAccessName, Name, Length * sizeof(WCHAR));
        if (lpResult)
            *lpResult = Redirected ? CONNECT_LOCALDRIVE : 0;
    }
    return Finish(Status);
}

DWORD WINAPI WNetUseConnection4A(HWND hwndOwner, LPNETRESOURCEA lpNetResource, PVOID pAuthBuffer, DWORD cbAuthBuffer,
                                 DWORD dwFlags, PBYTE lpUseOptions, DWORD cbUseOptions, LPSTR lpAccessName,
                                 LPDWORD lpBufferSize, LPDWORD lpResult)
{
    NETRESOURCEW Resource;
    DWORD Status, Length;
    LPCSTR Name;

    if (!pAuthBuffer && !lpUseOptions)
        return WNetUseConnectionA(hwndOwner, lpNetResource, NULL, NULL, dwFlags, lpAccessName, lpBufferSize, lpResult);
    if (!lpNetResource || (lpAccessName && (!lpBufferSize || !*lpBufferSize)))
        return Finish(ERROR_INVALID_PARAMETER);

    Name = lpNetResource->lpLocalName && *lpNetResource->lpLocalName ? lpNetResource->lpLocalName : lpNetResource->lpRemoteName;
    if (!Name || !*Name)
        return Finish(WN_BAD_NETNAME);
    Length = lstrlenA(Name) + 1;
    if (lpAccessName && *lpBufferSize < Length)
    {
        *lpBufferSize = Length;
        return Finish(WN_MORE_DATA);
    }
    if (!ConvertResource(lpNetResource, &Resource))
        return Finish(WN_OUT_OF_MEMORY);

    Status = WNetUseConnection4W(hwndOwner, &Resource, pAuthBuffer, cbAuthBuffer, dwFlags, lpUseOptions, cbUseOptions,
                                 NULL, NULL, lpResult);
    FreeNetResource(&Resource);
    if (Status == WN_SUCCESS && lpAccessName)
        CopyMemory(lpAccessName, Name, Length);
    return Status;
}
