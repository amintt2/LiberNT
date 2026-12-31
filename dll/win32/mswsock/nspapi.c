/*
 * PROJECT:     LiberNT WinSock DLL
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Winsock 1.1 name space and protocol functions
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#include <winnls.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <nspapi.h>
#include <svcguid.h>

#define PROTOCOL_SERVICE_FLAGS (XP_CONNECTIONLESS | XP_GUARANTEED_DELIVERY | XP_GUARANTEED_ORDER | \
                                XP_MESSAGE_ORIENTED | XP_PSEUDO_STREAM | XP_GRACEFUL_CLOSE | \
                                XP_EXPEDITED_DATA | XP_CONNECT_DATA | XP_DISCONNECT_DATA | \
                                XP_SUPPORTS_BROADCAST | XP_SUPPORTS_MULTICAST)

typedef struct _SERVICE_ENDPOINT
{
    USHORT Port;
    BOOLEAN Tcp;
    BOOLEAN Udp;
} SERVICE_ENDPOINT, *PSERVICE_ENDPOINT;

typedef struct _CSADDR_ENTRY
{
    SOCKADDR_IN Local;
    SOCKADDR_IN Remote;
} CSADDR_ENTRY, *PCSADDR_ENTRY;

static
BOOL
StartWinsock(VOID)
{
    WSADATA Data;
    INT Error = WSAStartup(MAKEWORD(2, 2), &Data);

    if (Error)
        SetLastError(Error);
    return Error == 0;
}

static
INT
StopWinsock(INT Result, DWORD Error)
{
    WSACleanup();
    if (Result == SOCKET_ERROR)
        SetLastError(Error);
    return Result;
}

static
BOOL
IsProtocolWanted(const INT *Protocols, INT Protocol)
{
    if (!Protocols)
        return TRUE;

    for (; *Protocols; Protocols++)
    {
        if (*Protocols == Protocol)
            return TRUE;
    }
    return FALSE;
}

static
LPWSTR
DuplicateAnsi(LPCSTR String)
{
    INT Length = MultiByteToWideChar(CP_ACP, 0, String, -1, NULL, 0);
    LPWSTR Wide = HeapAlloc(GetProcessHeap(), 0, Length * sizeof(WCHAR));

    if (Wide)
        MultiByteToWideChar(CP_ACP, 0, String, -1, Wide, Length);
    return Wide;
}

static
LPSTR
DuplicateWide(LPCWSTR String)
{
    INT Length = WideCharToMultiByte(CP_ACP, 0, String, -1, NULL, 0, NULL, NULL);
    LPSTR Ansi = HeapAlloc(GetProcessHeap(), 0, Length);

    if (Ansi)
        WideCharToMultiByte(CP_ACP, 0, String, -1, Ansi, Length, NULL, NULL);
    return Ansi;
}

static
INT
QueryProtocols(LPWSAPROTOCOL_INFOW *Protocols, LPDWORD Error)
{
    LPWSAPROTOCOL_INFOW Buffer = NULL;
    DWORD Length = 0;
    INT Count;

    for (;;)
    {
        Count = WSAEnumProtocolsW(NULL, Buffer, &Length);
        if (Count != SOCKET_ERROR && (Buffer || !Count))
            break;

        *Error = (Count == SOCKET_ERROR) ? WSAGetLastError() : WSAENOBUFS;
        if (Buffer)
            HeapFree(GetProcessHeap(), 0, Buffer);
        if (*Error != WSAENOBUFS)
            return SOCKET_ERROR;

        Buffer = HeapAlloc(GetProcessHeap(), 0, Length);
        if (!Buffer)
        {
            *Error = ERROR_NOT_ENOUGH_MEMORY;
            return SOCKET_ERROR;
        }
    }

    *Protocols = Buffer;
    return Count;
}

static
SIZE_T
GetProtocolNameSize(LPCWSTR Name, BOOL Unicode)
{
    if (Unicode)
        return (wcslen(Name) + 1) * sizeof(WCHAR);
    return WideCharToMultiByte(CP_ACP, 0, Name, -1, NULL, 0, NULL, NULL);
}

static
INT
EnumProtocolsInternal(LPINT ProtocolList, LPVOID ProtocolBuffer, LPDWORD BufferLength, BOOL Unicode)
{
    LPWSAPROTOCOL_INFOW Protocols = NULL;
    PPROTOCOL_INFOW Info = ProtocolBuffer;
    SIZE_T Needed = 0, NameSize;
    PBYTE Name;
    DWORD Error = ERROR_SUCCESS;
    INT Count, Used = 0, i;

    C_ASSERT(sizeof(PROTOCOL_INFOA) == sizeof(PROTOCOL_INFOW));

    if (!BufferLength)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return SOCKET_ERROR;
    }
    if (!StartWinsock())
        return SOCKET_ERROR;

    Count = QueryProtocols(&Protocols, &Error);
    if (Count == SOCKET_ERROR)
        return StopWinsock(SOCKET_ERROR, Error);

    for (i = 0; i < Count; i++)
    {
        if (!IsProtocolWanted(ProtocolList, Protocols[i].iProtocol))
            continue;
        Needed += sizeof(PROTOCOL_INFOW) + GetProtocolNameSize(Protocols[i].szProtocol, Unicode);
        Used++;
    }

    if (Needed > *BufferLength || (Used && !ProtocolBuffer))
    {
        *BufferLength = (DWORD)Needed;
        if (Protocols)
            HeapFree(GetProcessHeap(), 0, Protocols);
        return StopWinsock(SOCKET_ERROR, ERROR_INSUFFICIENT_BUFFER);
    }

    Name = (PBYTE)(Info + Used);
    for (i = 0; i < Count; i++)
    {
        if (!IsProtocolWanted(ProtocolList, Protocols[i].iProtocol))
            continue;

        Info->dwServiceFlags = Protocols[i].dwServiceFlags1 & PROTOCOL_SERVICE_FLAGS;
        Info->iAddressFamily = Protocols[i].iAddressFamily;
        Info->iMaxSockAddr = Protocols[i].iMaxSockAddr;
        Info->iMinSockAddr = Protocols[i].iMinSockAddr;
        Info->iSocketType = Protocols[i].iSocketType;
        Info->iProtocol = Protocols[i].iProtocol;
        Info->dwMessageSize = Protocols[i].dwMessageSize;
        Info->lpProtocol = (LPWSTR)Name;

        NameSize = GetProtocolNameSize(Protocols[i].szProtocol, Unicode);
        if (Unicode)
            CopyMemory(Name, Protocols[i].szProtocol, NameSize);
        else
            WideCharToMultiByte(CP_ACP, 0, Protocols[i].szProtocol, -1, (LPSTR)Name, (INT)NameSize, NULL, NULL);
        Name += NameSize;
        Info++;
    }

    *BufferLength = (DWORD)Needed;
    if (Protocols)
        HeapFree(GetProcessHeap(), 0, Protocols);
    return StopWinsock(Used, ERROR_SUCCESS);
}

INT
WINAPI
EnumProtocolsA(LPINT lpiProtocols, LPVOID lpProtocolBuffer, LPDWORD lpdwBufferLength)
{
    return EnumProtocolsInternal(lpiProtocols, lpProtocolBuffer, lpdwBufferLength, FALSE);
}

INT
WINAPI
EnumProtocolsW(LPINT lpiProtocols, LPVOID lpProtocolBuffer, LPDWORD lpdwBufferLength)
{
    return EnumProtocolsInternal(lpiProtocols, lpProtocolBuffer, lpdwBufferLength, TRUE);
}

static
BOOL
GetServiceEndpoint(const GUID *ServiceType, PSERVICE_ENDPOINT Endpoint)
{
    static const GUID HostTypes[] =
    {
        SVCID_HOSTNAME,
        SVCID_INET_HOSTADDRBYINETSTRING,
        SVCID_INET_HOSTADDRBYNAME
    };
    UINT i;

    Endpoint->Port = 0;
    Endpoint->Tcp = TRUE;
    Endpoint->Udp = TRUE;

    if (IS_SVCID_TCP(ServiceType))
    {
        Endpoint->Port = PORT_FROM_SVCID_TCP(ServiceType);
        Endpoint->Udp = FALSE;
        return TRUE;
    }
    if (IS_SVCID_UDP(ServiceType))
    {
        Endpoint->Port = PORT_FROM_SVCID_UDP(ServiceType);
        Endpoint->Tcp = FALSE;
        return TRUE;
    }

    for (i = 0; i < ARRAYSIZE(HostTypes); i++)
    {
        if (IsEqualGUID(ServiceType, &HostTypes[i]))
            return TRUE;
    }
    return FALSE;
}

static
VOID
StoreAddress(PCSADDR_INFO Info,
             PCSADDR_ENTRY Entry,
             const SOCKADDR_IN *Local,
             const SOCKADDR_IN *Remote,
             BOOL Tcp)
{
    Entry->Local = *Local;
    Entry->Remote = *Remote;
    Info->LocalAddr.lpSockaddr = (LPSOCKADDR)&Entry->Local;
    Info->LocalAddr.iSockaddrLength = sizeof(Entry->Local);
    Info->RemoteAddr.lpSockaddr = (LPSOCKADDR)&Entry->Remote;
    Info->RemoteAddr.iSockaddrLength = sizeof(Entry->Remote);
    Info->iSocketType = Tcp ? SOCK_STREAM : SOCK_DGRAM;
    Info->iProtocol = Tcp ? IPPROTO_TCP : IPPROTO_UDP;
}

static
DWORD
StoreAlias(LPCWSTR Name, LPVOID AliasBuffer, LPDWORD AliasLength, BOOL Unicode)
{
    DWORD Available = *AliasLength, Length;

    if (!Name)
        Name = L"";

    if (Unicode)
        Length = (DWORD)wcslen(Name) + 1;
    else
        Length = WideCharToMultiByte(CP_ACP, 0, Name, -1, NULL, 0, NULL, NULL);

    *AliasLength = Length + 1;
    if (Available < Length + 1)
        return ERROR_INSUFFICIENT_BUFFER;

    if (Unicode)
    {
        CopyMemory(AliasBuffer, Name, Length * sizeof(WCHAR));
        ((LPWSTR)AliasBuffer)[Length] = UNICODE_NULL;
    }
    else
    {
        WideCharToMultiByte(CP_ACP, 0, Name, -1, AliasBuffer, Length, NULL, NULL);
        ((LPSTR)AliasBuffer)[Length] = ANSI_NULL;
    }
    return ERROR_SUCCESS;
}

static
INT
GetAddressByNameInternal(DWORD NameSpace,
                         LPGUID ServiceType,
                         LPCWSTR ServiceName,
                         LPINT Protocols,
                         DWORD Resolution,
                         LPSERVICE_ASYNC_INFO AsyncInfo,
                         LPVOID Buffer,
                         LPDWORD BufferLength,
                         LPVOID AliasBuffer,
                         LPDWORD AliasLength,
                         BOOL Unicode)
{
    SERVICE_ENDPOINT Endpoint;
    SOCKADDR_IN Any = {0}, Address;
    ADDRINFOW Hints = {0}, *Result = NULL, *Info;
    PCSADDR_INFO CsAddr = Buffer;
    PCSADDR_ENTRY Entry;
    BOOL Bind = !ServiceName || (Resolution & RES_SERVICE);
    INT AddressCount = 0, Count;
    DWORD Error, Needed;

    if (!ServiceType || !BufferLength || AsyncInfo || (AliasBuffer && !AliasLength))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return SOCKET_ERROR;
    }
    if (NameSpace != NS_DEFAULT && NameSpace != NS_DNS)
    {
        SetLastError(ERROR_NOT_SUPPORTED);
        return SOCKET_ERROR;
    }
    if (!GetServiceEndpoint(ServiceType, &Endpoint))
    {
        SetLastError(ERROR_SERVICE_DOES_NOT_EXIST);
        return SOCKET_ERROR;
    }
    if (!StartWinsock())
        return SOCKET_ERROR;

    Endpoint.Tcp = Endpoint.Tcp && IsProtocolWanted(Protocols, IPPROTO_TCP);
    Endpoint.Udp = Endpoint.Udp && IsProtocolWanted(Protocols, IPPROTO_UDP);
    Any.sin_family = AF_INET;

    if (Bind)
    {
        AddressCount = 1;
    }
    else
    {
        Hints.ai_family = AF_INET;
        Hints.ai_socktype = SOCK_STREAM;
        Hints.ai_flags = AI_CANONNAME;
        Error = GetAddrInfoW(ServiceName, NULL, &Hints, &Result);
        if (Error)
            return StopWinsock(SOCKET_ERROR, Error);
        for (Info = Result; Info; Info = Info->ai_next)
            AddressCount++;
    }

    Count = AddressCount * (Endpoint.Tcp + Endpoint.Udp);
    Needed = Count * (sizeof(*CsAddr) + sizeof(*Entry));
    Error = ERROR_SUCCESS;

    if (AliasBuffer)
        Error = StoreAlias(Result ? Result->ai_canonname : NULL, AliasBuffer, AliasLength, Unicode);
    if (*BufferLength < Needed || (Needed && !Buffer))
        Error = ERROR_INSUFFICIENT_BUFFER;
    *BufferLength = Needed;

    if (Error == ERROR_SUCCESS)
    {
        Entry = (PCSADDR_ENTRY)(CsAddr + Count);
        Info = Result;
        while (AddressCount--)
        {
            Address = Info ? *(PSOCKADDR_IN)Info->ai_addr : Any;
            Address.sin_port = htons(Endpoint.Port);
            if (Endpoint.Tcp)
                StoreAddress(CsAddr++, Entry++, Bind ? &Address : &Any, Bind ? &Any : &Address, TRUE);
            if (Endpoint.Udp)
                StoreAddress(CsAddr++, Entry++, Bind ? &Address : &Any, Bind ? &Any : &Address, FALSE);
            if (Info)
                Info = Info->ai_next;
        }
    }

    if (Result)
        FreeAddrInfoW(Result);
    return StopWinsock(Error == ERROR_SUCCESS ? Count : SOCKET_ERROR, Error);
}

INT
WINAPI
GetAddressByNameW(DWORD dwNameSpace,
                  LPGUID lpServiceType,
                  LPWSTR lpServiceName,
                  LPINT lpiProtocols,
                  DWORD dwResolution,
                  LPSERVICE_ASYNC_INFO lpServiceAsyncInfo,
                  LPVOID lpCsaddrBuffer,
                  LPDWORD lpdwBufferLength,
                  LPWSTR lpAliasBuffer,
                  LPDWORD lpdwAliasBufferLength)
{
    return GetAddressByNameInternal(dwNameSpace,
                                    lpServiceType,
                                    lpServiceName,
                                    lpiProtocols,
                                    dwResolution,
                                    lpServiceAsyncInfo,
                                    lpCsaddrBuffer,
                                    lpdwBufferLength,
                                    lpAliasBuffer,
                                    lpdwAliasBufferLength,
                                    TRUE);
}

INT
WINAPI
GetAddressByNameA(DWORD dwNameSpace,
                  LPGUID lpServiceType,
                  LPSTR lpServiceName,
                  LPINT lpiProtocols,
                  DWORD dwResolution,
                  LPSERVICE_ASYNC_INFO lpServiceAsyncInfo,
                  LPVOID lpCsaddrBuffer,
                  LPDWORD lpdwBufferLength,
                  LPSTR lpAliasBuffer,
                  LPDWORD lpdwAliasBufferLength)
{
    LPWSTR ServiceName = NULL;
    DWORD Error;
    INT Result;

    if (lpServiceName && !(ServiceName = DuplicateAnsi(lpServiceName)))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return SOCKET_ERROR;
    }

    Result = GetAddressByNameInternal(dwNameSpace,
                                      lpServiceType,
                                      ServiceName,
                                      lpiProtocols,
                                      dwResolution,
                                      lpServiceAsyncInfo,
                                      lpCsaddrBuffer,
                                      lpdwBufferLength,
                                      lpAliasBuffer,
                                      lpdwAliasBufferLength,
                                      FALSE);
    Error = GetLastError();
    if (ServiceName)
        HeapFree(GetProcessHeap(), 0, ServiceName);
    SetLastError(Error);
    return Result;
}

INT
WINAPI
GetTypeByNameA(LPSTR lpServiceName, LPGUID lpServiceType)
{
    struct servent *Service;
    USHORT Port;

    if (!lpServiceName || !lpServiceType)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return SOCKET_ERROR;
    }
    if (!StartWinsock())
        return SOCKET_ERROR;

    Service = getservbyname(lpServiceName, "tcp");
    if (Service)
    {
        Port = ntohs((USHORT)Service->s_port);
        SET_TCP_SVCID(lpServiceType, Port);
        return StopWinsock(0, ERROR_SUCCESS);
    }

    Service = getservbyname(lpServiceName, "udp");
    if (Service)
    {
        Port = ntohs((USHORT)Service->s_port);
        SET_UDP_SVCID(lpServiceType, Port);
        return StopWinsock(0, ERROR_SUCCESS);
    }

    /* TODO: service types registered with SetService */
    return StopWinsock(SOCKET_ERROR, ERROR_SERVICE_DOES_NOT_EXIST);
}

INT
WINAPI
GetTypeByNameW(LPWSTR lpServiceName, LPGUID lpServiceType)
{
    LPSTR Name;
    DWORD Error;
    INT Result;

    if (!lpServiceName || !lpServiceType)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return SOCKET_ERROR;
    }

    Name = DuplicateWide(lpServiceName);
    if (!Name)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return SOCKET_ERROR;
    }

    Result = GetTypeByNameA(Name, lpServiceType);
    Error = GetLastError();
    HeapFree(GetProcessHeap(), 0, Name);
    SetLastError(Error);
    return Result;
}

static
INT
GetNameByTypeInternal(LPGUID ServiceType, LPVOID ServiceName, DWORD NameSize, BOOL Unicode)
{
    SERVICE_ENDPOINT Endpoint;
    struct servent *Service;
    DWORD Length;

    if (!ServiceType || !ServiceName)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return SOCKET_ERROR;
    }
    if (!GetServiceEndpoint(ServiceType, &Endpoint) || Endpoint.Tcp == Endpoint.Udp)
    {
        SetLastError(ERROR_SERVICE_DOES_NOT_EXIST);
        return SOCKET_ERROR;
    }
    if (!StartWinsock())
        return SOCKET_ERROR;

    Service = getservbyport(htons(Endpoint.Port), Endpoint.Tcp ? "tcp" : "udp");
    if (!Service)
        return StopWinsock(SOCKET_ERROR, ERROR_SERVICE_DOES_NOT_EXIST);

    Length = (DWORD)strlen(Service->s_name) + 1;
    if (Length * (Unicode ? sizeof(WCHAR) : sizeof(CHAR)) > NameSize)
        return StopWinsock(SOCKET_ERROR, ERROR_INSUFFICIENT_BUFFER);

    if (Unicode)
        MultiByteToWideChar(CP_ACP, 0, Service->s_name, -1, ServiceName, NameSize / sizeof(WCHAR));
    else
        CopyMemory(ServiceName, Service->s_name, Length);
    return StopWinsock(0, ERROR_SUCCESS);
}

INT
WINAPI
GetNameByTypeA(LPGUID lpServiceType, LPSTR lpServiceName, DWORD dwNameLength)
{
    return GetNameByTypeInternal(lpServiceType, lpServiceName, dwNameLength, FALSE);
}

INT
WINAPI
GetNameByTypeW(LPGUID lpServiceType, LPWSTR lpServiceName, DWORD dwNameLength)
{
    return GetNameByTypeInternal(lpServiceType, lpServiceName, dwNameLength, TRUE);
}

int
WINAPI
WSARecvEx(SOCKET s, char *buf, int len, int *flags)
{
    WSABUF Buffer;
    DWORD Received = 0, Flags = 0;

    Buffer.buf = buf;
    Buffer.len = len;

    if (WSARecv(s, &Buffer, 1, &Received, &Flags, NULL, NULL) == 0)
    {
        *flags = Flags & MSG_PARTIAL;
        return (int)Received;
    }

    if (WSAGetLastError() != WSAEMSGSIZE)
        return SOCKET_ERROR;

    *flags = MSG_PARTIAL;
    return len;
}
