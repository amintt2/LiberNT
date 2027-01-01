/*
 * PROJECT:     LiberNT WinSock 2 API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Connecting a socket by host name or by address list
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <ws2_32.h>

#include <ws2tcpip.h>
#include <mswsock.h>

#define NDEBUG
#include <debug.h>

typedef struct _WS_CONNECT_REQUEST
{
    SOCKET Socket;
    LPFN_CONNECTEX ConnectEx;
    HANDLE Event;
    INT AddressFamily;
    INT SocketType;
    INT Protocol;
    INT MinSockAddr;
    LPDWORD LocalAddressLength;
    LPSOCKADDR LocalAddress;
    LPDWORD RemoteAddressLength;
    LPSOCKADDR RemoteAddress;
    ULONGLONG Deadline;
    BOOLEAN HasDeadline;
} WS_CONNECT_REQUEST, *PWS_CONNECT_REQUEST;

static
INT
WsConnectBindIfNeeded(IN PWS_CONNECT_REQUEST Request)
{
    SOCKADDR_STORAGE Address;
    INT AddressLength = sizeof(Address);

    if (getsockname(Request->Socket, (LPSOCKADDR)&Address, &AddressLength) == 0)
        return ERROR_SUCCESS;

    if (WSAGetLastError() != WSAEINVAL)
        return WSAGetLastError();

    RtlZeroMemory(&Address, sizeof(Address));
    Address.ss_family = (ADDRESS_FAMILY)Request->AddressFamily;
    if (bind(Request->Socket, (LPSOCKADDR)&Address, Request->MinSockAddr) != 0)
        return WSAGetLastError();

    return ERROR_SUCCESS;
}

static
INT
WsConnectOpen(OUT PWS_CONNECT_REQUEST Request,
              IN SOCKET Socket,
              IN OUT LPDWORD LocalAddressLength OPTIONAL,
              OUT LPSOCKADDR LocalAddress OPTIONAL,
              IN OUT LPDWORD RemoteAddressLength OPTIONAL,
              OUT LPSOCKADDR RemoteAddress OPTIONAL,
              IN const struct timeval *Timeout OPTIONAL,
              IN LPWSAOVERLAPPED Reserved)
{
    GUID ConnectExGuid = WSAID_CONNECTEX;
    WSAPROTOCOL_INFOW ProtocolInfo;
    INT InfoLength = sizeof(ProtocolInfo);
    DWORD BytesReturned;
    LONGLONG Milliseconds;

    RtlZeroMemory(Request, sizeof(*Request));

    if (Reserved)
        return WSAEINVAL;

    if (getsockopt(Socket, SOL_SOCKET, SO_PROTOCOL_INFOW, (PCHAR)&ProtocolInfo, &InfoLength) != 0)
        return WSAGetLastError();

    if (ProtocolInfo.dwServiceFlags1 & XP1_CONNECTIONLESS)
        return WSAEOPNOTSUPP;

    if ((LocalAddress && (!LocalAddressLength || *LocalAddressLength < (DWORD)ProtocolInfo.iMinSockAddr)) ||
        (RemoteAddress && (!RemoteAddressLength || *RemoteAddressLength < (DWORD)ProtocolInfo.iMinSockAddr)))
    {
        return WSAEFAULT;
    }

    if (Timeout)
    {
        Milliseconds = (LONGLONG)Timeout->tv_sec * 1000 + Timeout->tv_usec / 1000;
        if (Timeout->tv_sec < 0 || Timeout->tv_usec < 0)
            return WSAEINVAL;
        Request->HasDeadline = TRUE;
        Request->Deadline = GetTickCount64() + Milliseconds;
    }

    if (WSAIoctl(Socket,
                 SIO_GET_EXTENSION_FUNCTION_POINTER,
                 &ConnectExGuid,
                 sizeof(ConnectExGuid),
                 &Request->ConnectEx,
                 sizeof(Request->ConnectEx),
                 &BytesReturned,
                 NULL,
                 NULL) != 0)
    {
        return WSAGetLastError();
    }

    Request->Event = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!Request->Event)
        return WSAENOBUFS;

    Request->Socket = Socket;
    Request->AddressFamily = ProtocolInfo.iAddressFamily;
    Request->SocketType = ProtocolInfo.iSocketType;
    Request->Protocol = ProtocolInfo.iProtocol;
    Request->MinSockAddr = ProtocolInfo.iMinSockAddr;
    Request->LocalAddressLength = LocalAddressLength;
    Request->LocalAddress = LocalAddress;
    Request->RemoteAddressLength = RemoteAddressLength;
    Request->RemoteAddress = RemoteAddress;
    return ERROR_SUCCESS;
}

static
BOOL
WsConnectClose(IN PWS_CONNECT_REQUEST Request,
               IN INT ErrorCode)
{
    if (Request->Event)
        CloseHandle(Request->Event);

    SetLastError(ErrorCode);
    return ErrorCode == ERROR_SUCCESS;
}

static
INT
WsConnectReportAddresses(IN PWS_CONNECT_REQUEST Request,
                         IN const SOCKADDR *Remote,
                         IN INT RemoteLength)
{
    INT Length;

    setsockopt(Request->Socket, SOL_SOCKET, SO_UPDATE_CONNECT_CONTEXT, NULL, 0);

    if (Request->LocalAddress)
    {
        Length = (INT)min(*Request->LocalAddressLength, MAXLONG);
        if (getsockname(Request->Socket, Request->LocalAddress, &Length) != 0)
            return WSAGetLastError();
        *Request->LocalAddressLength = Length;
    }

    if (Request->RemoteAddress)
    {
        Length = (INT)min(*Request->RemoteAddressLength, (DWORD)RemoteLength);
        RtlCopyMemory(Request->RemoteAddress, Remote, Length);
        *Request->RemoteAddressLength = Length;
    }

    return ERROR_SUCCESS;
}

static
INT
WsConnectAddress(IN PWS_CONNECT_REQUEST Request,
                 IN const SOCKADDR *Address,
                 IN INT AddressLength)
{
    WSAOVERLAPPED Overlapped;
    DWORD BytesSent, Flags;
    INT ErrorCode;

    if (!Address || AddressLength < Request->MinSockAddr)
        return WSAEFAULT;

    if (Address->sa_family != Request->AddressFamily)
        return WSAEAFNOSUPPORT;

    RtlZeroMemory(&Overlapped, sizeof(Overlapped));
    ResetEvent(Request->Event);

    /* The low bit keeps the completion away from a completion port of the caller */
    Overlapped.hEvent = (HANDLE)((ULONG_PTR)Request->Event | 1);

    if (!Request->ConnectEx(Request->Socket, Address, AddressLength, NULL, 0, &BytesSent, &Overlapped))
    {
        ErrorCode = WSAGetLastError();
        if (ErrorCode != WSA_IO_PENDING)
            return ErrorCode;

        while (WaitForSingleObjectEx(Request->Event, INFINITE, TRUE) == WAIT_IO_COMPLETION);

        if (!WSAGetOverlappedResult(Request->Socket, &Overlapped, &BytesSent, FALSE, &Flags))
            return WSAGetLastError();
    }

    return WsConnectReportAddresses(Request, Address, AddressLength);
}

static
BOOLEAN
WsConnectExpired(IN PWS_CONNECT_REQUEST Request)
{
    return Request->HasDeadline && GetTickCount64() >= Request->Deadline;
}

static
INT
WsConnectResolve(IN PWS_CONNECT_REQUEST Request,
                 IN PCWSTR NodeName,
                 IN PCWSTR ServiceName,
                 OUT PADDRINFOW *Result)
{
    ADDRINFOW Hints;
    DWORD V6Only = TRUE;
    INT Length = sizeof(V6Only);

    RtlZeroMemory(&Hints, sizeof(Hints));
    Hints.ai_family = Request->AddressFamily;
    Hints.ai_socktype = Request->SocketType;
    Hints.ai_protocol = Request->Protocol;

    if (Request->AddressFamily == AF_INET6 &&
        getsockopt(Request->Socket, IPPROTO_IPV6, IPV6_V6ONLY, (PCHAR)&V6Only, &Length) == 0 &&
        !V6Only)
    {
        Hints.ai_family = AF_UNSPEC;
    }

    return GetAddrInfoW(NodeName, ServiceName, &Hints, Result);
}

static
INT
WsConnectResolved(IN PWS_CONNECT_REQUEST Request,
                  IN const ADDRINFOW *Info)
{
    const SOCKADDR_IN *Address4;
    SOCKADDR_IN6 Mapped;

    if (Request->AddressFamily != AF_INET6 || Info->ai_family != AF_INET)
        return WsConnectAddress(Request, Info->ai_addr, (INT)Info->ai_addrlen);

    Address4 = (const SOCKADDR_IN *)Info->ai_addr;
    RtlZeroMemory(&Mapped, sizeof(Mapped));
    Mapped.sin6_family = AF_INET6;
    Mapped.sin6_port = Address4->sin_port;
    Mapped.sin6_addr.s6_addr[10] = 0xFF;
    Mapped.sin6_addr.s6_addr[11] = 0xFF;
    RtlCopyMemory(&Mapped.sin6_addr.s6_addr[12], &Address4->sin_addr, sizeof(Address4->sin_addr));
    return WsConnectAddress(Request, (LPSOCKADDR)&Mapped, sizeof(Mapped));
}

BOOL
PASCAL
WSAConnectByList(IN SOCKET s,
                 IN PSOCKET_ADDRESS_LIST SocketAddress,
                 IN OUT LPDWORD LocalAddressLength,
                 OUT LPSOCKADDR LocalAddress,
                 IN OUT LPDWORD RemoteAddressLength,
                 OUT LPSOCKADDR RemoteAddress,
                 IN const struct timeval *timeout,
                 IN LPWSAOVERLAPPED Reserved)
{
    WS_CONNECT_REQUEST Request;
    INT ErrorCode, i;

    DPRINT("WSAConnectByList: %Ix, %p\n", s, SocketAddress);

    if ((ErrorCode = WsQuickProlog()) != ERROR_SUCCESS)
    {
        SetLastError(ErrorCode);
        return FALSE;
    }

    if (!SocketAddress || SocketAddress->iAddressCount <= 0)
    {
        SetLastError(WSAEINVAL);
        return FALSE;
    }

    ErrorCode = WsConnectOpen(&Request,
                              s,
                              LocalAddressLength,
                              LocalAddress,
                              RemoteAddressLength,
                              RemoteAddress,
                              timeout,
                              Reserved);
    if (ErrorCode == ERROR_SUCCESS)
        ErrorCode = WsConnectBindIfNeeded(&Request);
    if (ErrorCode != ERROR_SUCCESS)
        return WsConnectClose(&Request, ErrorCode);

    for (i = 0; i < SocketAddress->iAddressCount; i++)
    {
        if (WsConnectExpired(&Request))
        {
            ErrorCode = WSAETIMEDOUT;
            break;
        }

        ErrorCode = WsConnectAddress(&Request,
                                     SocketAddress->Address[i].lpSockaddr,
                                     SocketAddress->Address[i].iSockaddrLength);
        if (ErrorCode == ERROR_SUCCESS || ErrorCode == WSAEISCONN)
            break;
    }

    return WsConnectClose(&Request, ErrorCode);
}

BOOL
PASCAL
WSAConnectByNameW(IN SOCKET s,
                  IN LPWSTR nodename,
                  IN LPWSTR servicename,
                  IN OUT LPDWORD LocalAddressLength,
                  OUT LPSOCKADDR LocalAddress,
                  IN OUT LPDWORD RemoteAddressLength,
                  OUT LPSOCKADDR RemoteAddress,
                  IN const struct timeval *timeout,
                  IN LPWSAOVERLAPPED Reserved)
{
    WS_CONNECT_REQUEST Request;
    PADDRINFOW Result, Info;
    INT ErrorCode;

    DPRINT("WSAConnectByNameW: %Ix, %S, %S\n", s, nodename, servicename);

    if ((ErrorCode = WsQuickProlog()) != ERROR_SUCCESS)
    {
        SetLastError(ErrorCode);
        return FALSE;
    }

    if (!nodename || !servicename)
    {
        SetLastError(WSAEINVAL);
        return FALSE;
    }

    ErrorCode = WsConnectOpen(&Request,
                              s,
                              LocalAddressLength,
                              LocalAddress,
                              RemoteAddressLength,
                              RemoteAddress,
                              timeout,
                              Reserved);
    if (ErrorCode != ERROR_SUCCESS)
        return WsConnectClose(&Request, ErrorCode);

    ErrorCode = WsConnectResolve(&Request, nodename, servicename, &Result);
    if (ErrorCode != ERROR_SUCCESS)
        return WsConnectClose(&Request, ErrorCode);

    ErrorCode = WsConnectBindIfNeeded(&Request);
    for (Info = (ErrorCode == ERROR_SUCCESS) ? Result : NULL; Info; Info = Info->ai_next)
    {
        if (WsConnectExpired(&Request))
        {
            ErrorCode = WSAETIMEDOUT;
            break;
        }

        ErrorCode = WsConnectResolved(&Request, Info);
        if (ErrorCode == ERROR_SUCCESS || ErrorCode == WSAEISCONN)
            break;
    }

    freeaddrinfo((LPADDRINFO)Result);
    return WsConnectClose(&Request, ErrorCode);
}

BOOL
PASCAL
WSAConnectByNameA(IN SOCKET s,
                  IN LPCSTR nodename,
                  IN LPCSTR servicename,
                  IN OUT LPDWORD LocalAddressLength,
                  OUT LPSOCKADDR LocalAddress,
                  IN OUT LPDWORD RemoteAddressLength,
                  OUT LPSOCKADDR RemoteAddress,
                  IN const struct timeval *timeout,
                  IN LPWSAOVERLAPPED Reserved)
{
    PWSTR NodeNameW, ServiceNameW;
    BOOL Success = FALSE;
    INT ErrorCode = WSAENOBUFS;

    if (!nodename || !servicename)
    {
        ErrorCode = WsQuickProlog();
        SetLastError(ErrorCode != ERROR_SUCCESS ? ErrorCode : WSAEINVAL);
        return FALSE;
    }

    NodeNameW = UnicodeDupFromAnsi(nodename);
    ServiceNameW = UnicodeDupFromAnsi(servicename);
    if (NodeNameW && ServiceNameW)
    {
        Success = WSAConnectByNameW(s,
                                    NodeNameW,
                                    ServiceNameW,
                                    LocalAddressLength,
                                    LocalAddress,
                                    RemoteAddressLength,
                                    RemoteAddress,
                                    timeout,
                                    Reserved);
        ErrorCode = GetLastError();
    }

    if (NodeNameW) HeapFree(WsSockHeap, 0, NodeNameW);
    if (ServiceNameW) HeapFree(WsSockHeap, 0, ServiceNameW);
    SetLastError(ErrorCode);
    return Success;
}
