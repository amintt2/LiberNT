/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests WSAConnectByName, WSAConnectByList, GetAddrInfoExA and SetAddrInfoEx
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ws2_32.h"

#include <mswsock.h>

typedef BOOL (PASCAL *PWSACONNECTBYLIST)(SOCKET, PSOCKET_ADDRESS_LIST, LPDWORD, LPSOCKADDR, LPDWORD, LPSOCKADDR,
                                         const struct timeval *, LPWSAOVERLAPPED);
typedef BOOL (PASCAL *PWSACONNECTBYNAMEA)(SOCKET, LPCSTR, LPCSTR, LPDWORD, LPSOCKADDR, LPDWORD, LPSOCKADDR,
                                          const struct timeval *, LPWSAOVERLAPPED);
typedef BOOL (PASCAL *PWSACONNECTBYNAMEW)(SOCKET, LPCWSTR, LPCWSTR, LPDWORD, LPSOCKADDR, LPDWORD, LPSOCKADDR,
                                          const struct timeval *, LPWSAOVERLAPPED);
typedef INT (WSAAPI *PGETADDRINFOEXA)(PCSTR, PCSTR, DWORD, LPGUID, const ADDRINFOEXA *, PADDRINFOEXA *,
                                      struct timeval *, LPOVERLAPPED, LPLOOKUPSERVICE_COMPLETION_ROUTINE, LPHANDLE);
typedef VOID (WSAAPI *PFREEADDRINFOEX)(PADDRINFOEXA);
typedef INT (WSAAPI *PSETADDRINFOEXW)(PCWSTR, PCWSTR, SOCKET_ADDRESS *, DWORD, LPBLOB, DWORD, DWORD, LPGUID,
                                      struct timeval *, LPOVERLAPPED, LPLOOKUPSERVICE_COMPLETION_ROUTINE, LPHANDLE);

static PWSACONNECTBYLIST pWSAConnectByList;
static PWSACONNECTBYNAMEA pWSAConnectByNameA;
static PWSACONNECTBYNAMEW pWSAConnectByNameW;
static PGETADDRINFOEXA pGetAddrInfoExA;
static PFREEADDRINFOEX pFreeAddrInfoEx;
static PSETADDRINFOEXW pSetAddrInfoExW;

static
SOCKET
OpenPort(SOCKADDR_IN *Address, BOOL Listen)
{
    SOCKET Socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    INT Length = sizeof(*Address);

    ok(Socket != INVALID_SOCKET, "socket failed %d\n", WSAGetLastError());
    ZeroMemory(Address, sizeof(*Address));
    Address->sin_family = AF_INET;
    Address->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ok(bind(Socket, (LPSOCKADDR)Address, sizeof(*Address)) == 0, "bind failed %d\n", WSAGetLastError());
    ok(getsockname(Socket, (LPSOCKADDR)Address, &Length) == 0, "getsockname failed %d\n", WSAGetLastError());
    if (Listen)
        ok(listen(Socket, SOMAXCONN) == 0, "listen failed %d\n", WSAGetLastError());
    return Socket;
}

/* A failed connection must not leave the test waiting for ever */
static
BOOL
WaitReadable(SOCKET Socket)
{
    struct timeval Timeout = {10, 0};
    fd_set Set;
    INT Result;

    FD_ZERO(&Set);
    FD_SET(Socket, &Set);
    Result = select(0, &Set, NULL, NULL, &Timeout);
    ok(Result == 1, "select returned %d, error %d\n", Result, WSAGetLastError());
    return Result == 1;
}

static
SOCKET
AcceptConnection(SOCKET Listener, LPSOCKADDR Peer, LPINT Length)
{
    SOCKET Accepted;

    if (!WaitReadable(Listener))
        return INVALID_SOCKET;
    Accepted = accept(Listener, Peer, Length);
    ok(Accepted != INVALID_SOCKET, "accept failed %d\n", WSAGetLastError());
    return Accepted;
}

static
VOID
CheckConnection(SOCKET Socket, SOCKET Listener, const SOCKADDR_IN *Local, DWORD LocalLength)
{
    SOCKADDR_IN Peer;
    INT Length = sizeof(Peer);
    SOCKET Accepted;
    CHAR Byte = 0;

    ok_dec(setsockopt(Socket, SOL_SOCKET, SO_UPDATE_CONNECT_CONTEXT, NULL, 0), 0);

    Accepted = AcceptConnection(Listener, (LPSOCKADDR)&Peer, &Length);
    if (Accepted == INVALID_SOCKET)
        return;
    ok_dec(LocalLength, (DWORD)sizeof(*Local));
    ok_dec(Local->sin_family, AF_INET);
    ok_dec(ntohs(Local->sin_port), ntohs(Peer.sin_port));
    ok_hex(ntohl(Local->sin_addr.s_addr), INADDR_LOOPBACK);

    ok_dec(send(Socket, "x", 1, 0), 1);
    if (WaitReadable(Accepted))
        ok_dec(recv(Accepted, &Byte, 1, 0), 1);
    ok_dec(Byte, 'x');
    closesocket(Accepted);
}

static
VOID
TestList(VOID)
{
    struct
    {
        SOCKET_ADDRESS_LIST List;
        SOCKET_ADDRESS More[1];
    } Addresses;
    SOCKADDR_IN Refused, Good, Local, Remote;
    DWORD LocalLength = sizeof(Local), RemoteLength = sizeof(Remote);
    SOCKET RefusedSocket, Listener, Socket;
    struct timeval Timeout = {30, 0};
    WSAOVERLAPPED Overlapped = {0};
    ULONG NonBlocking = 1;
    BOOL Connected;

    RefusedSocket = OpenPort(&Refused, FALSE);
    Listener = OpenPort(&Good, TRUE);

    Addresses.List.iAddressCount = 2;
    Addresses.List.Address[0].lpSockaddr = (LPSOCKADDR)&Refused;
    Addresses.List.Address[0].iSockaddrLength = sizeof(Refused);
    Addresses.List.Address[1].lpSockaddr = (LPSOCKADDR)&Good;
    Addresses.List.Address[1].iSockaddrLength = sizeof(Good);

    Socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    WSASetLastError(0);
    ok_dec(pWSAConnectByList(Socket, &Addresses.List, NULL, NULL, NULL, NULL, NULL, &Overlapped), FALSE);
    ok_dec(WSAGetLastError(), WSAEINVAL);

    ok_dec(ioctlsocket(Socket, FIONBIO, &NonBlocking), 0);
    ZeroMemory(&Local, sizeof(Local));
    ZeroMemory(&Remote, sizeof(Remote));
    Connected = pWSAConnectByList(Socket, &Addresses.List, &LocalLength, (LPSOCKADDR)&Local,
                                  &RemoteLength, (LPSOCKADDR)&Remote, &Timeout, NULL);
    ok(Connected, "WSAConnectByList failed %d\n", WSAGetLastError());
    if (Connected)
    {
        ok_dec(RemoteLength, (DWORD)sizeof(Remote));
        ok_dec(ntohs(Remote.sin_port), ntohs(Good.sin_port));
        CheckConnection(Socket, Listener, &Local, LocalLength);
    }
    closesocket(Socket);

    Addresses.List.iAddressCount = 1;
    Socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    WSASetLastError(0);
    ok_dec(pWSAConnectByList(Socket, &Addresses.List, NULL, NULL, NULL, NULL, NULL, NULL), FALSE);
    ok_dec(WSAGetLastError(), WSAECONNREFUSED);
    closesocket(Socket);

    WSASetLastError(0);
    ok_dec(pWSAConnectByList(INVALID_SOCKET, &Addresses.List, NULL, NULL, NULL, NULL, NULL, NULL), FALSE);
    ok_dec(WSAGetLastError(), WSAENOTSOCK);

    closesocket(Listener);
    closesocket(RefusedSocket);
}

static
VOID
TestName(VOID)
{
    SOCKADDR_IN Good, Local, Remote;
    SOCKADDR_IN6 Remote6;
    DWORD LocalLength, RemoteLength;
    SOCKET Listener, Socket, Accepted;
    WCHAR PortW[8];
    CHAR PortA[8];
    DWORD V6Only = 0;
    BOOL Connected;

    Listener = OpenPort(&Good, TRUE);
    sprintf(PortA, "%u", ntohs(Good.sin_port));
    swprintf(PortW, ARRAYSIZE(PortW), L"%u", ntohs(Good.sin_port));

    Socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    WSASetLastError(0);
    ok_dec(pWSAConnectByNameW(Socket, NULL, PortW, NULL, NULL, NULL, NULL, NULL, NULL), FALSE);
    ok_dec(WSAGetLastError(), WSAEINVAL);
    WSASetLastError(0);
    ok_dec(pWSAConnectByNameW(Socket, L"127.0.0.1", NULL, NULL, NULL, NULL, NULL, NULL, NULL), FALSE);
    ok_dec(WSAGetLastError(), WSAEINVAL);

    LocalLength = sizeof(Local);
    RemoteLength = sizeof(Remote);
    Connected = pWSAConnectByNameW(Socket, L"127.0.0.1", PortW, &LocalLength, (LPSOCKADDR)&Local,
                                   &RemoteLength, (LPSOCKADDR)&Remote, NULL, NULL);
    ok(Connected, "WSAConnectByNameW failed %d\n", WSAGetLastError());
    if (Connected)
    {
        ok_dec(RemoteLength, (DWORD)sizeof(Remote));
        ok_dec(ntohs(Remote.sin_port), ntohs(Good.sin_port));
        CheckConnection(Socket, Listener, &Local, LocalLength);
    }
    closesocket(Socket);

    Socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    LocalLength = sizeof(Local);
    Connected = pWSAConnectByNameA(Socket, "localhost", PortA, &LocalLength, (LPSOCKADDR)&Local, NULL, NULL, NULL, NULL);
    ok(Connected, "WSAConnectByNameA failed %d\n", WSAGetLastError());
    if (Connected)
        CheckConnection(Socket, Listener, &Local, LocalLength);
    closesocket(Socket);

    Socket = socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP);
    if (Socket == INVALID_SOCKET)
    {
        skip("No IPv6\n");
    }
    else
    {
        ok_dec(setsockopt(Socket, IPPROTO_IPV6, IPV6_V6ONLY, (PCHAR)&V6Only, sizeof(V6Only)), 0);
        RemoteLength = sizeof(Remote6);
        ZeroMemory(&Remote6, sizeof(Remote6));
        Connected = pWSAConnectByNameW(Socket, L"127.0.0.1", PortW, NULL, NULL, &RemoteLength, (LPSOCKADDR)&Remote6, NULL, NULL);
        ok(Connected, "WSAConnectByNameW failed %d\n", WSAGetLastError());
        if (Connected)
        {
            ok_dec(RemoteLength, (DWORD)sizeof(Remote6));
            ok_dec(Remote6.sin6_family, AF_INET6);
            ok(IN6_IS_ADDR_V4MAPPED(&Remote6.sin6_addr), "The address is not IPv4-mapped\n");
            Accepted = AcceptConnection(Listener, NULL, NULL);
            if (Accepted != INVALID_SOCKET)
                closesocket(Accepted);
        }
        closesocket(Socket);
    }

    closesocket(Listener);
}

static
VOID
TestAddrInfo(VOID)
{
    ADDRINFOEXA Hints = {0}, *Result = (PADDRINFOEXA)(ULONG_PTR)1;
    struct timeval Timeout = {1, 0};
    SOCKADDR_IN *Address;

    Hints.ai_family = AF_INET;
    Hints.ai_socktype = SOCK_STREAM;
    Hints.ai_flags = AI_NUMERICHOST | AI_CANONNAME;
    ok_dec(pGetAddrInfoExA("127.0.0.1", "80", NS_DNS, NULL, &Hints, &Result, NULL, NULL, NULL, NULL), 0);
    ok(Result != NULL, "Result is NULL\n");
    if (Result)
    {
        Address = (SOCKADDR_IN *)Result->ai_addr;
        ok_dec(ntohs(Address->sin_port), 80);
        ok_hex(ntohl(Address->sin_addr.s_addr), INADDR_LOOPBACK);
        ok(Result->ai_canonname != NULL, "ai_canonname is NULL\n");
        if (Result->ai_canonname)
            ok_str(Result->ai_canonname, "127.0.0.1");
        pFreeAddrInfoEx(Result);
    }

    ok_dec(pSetAddrInfoExW(L"libernt.invalid", NULL, NULL, 0, NULL, 0, NS_DNS, NULL, &Timeout, NULL, NULL, NULL),
           WSAEINVAL);
    ok(pSetAddrInfoExW(L"libernt.invalid", NULL, NULL, 0, NULL, 0, NS_DNS, NULL, NULL, NULL, NULL, NULL) != 0,
       "The DNS name space does not register names\n");
}

START_TEST(ConnectByName)
{
    HMODULE Module = GetModuleHandleW(L"ws2_32.dll");
    WSADATA Data;

    pWSAConnectByList = (PVOID)GetProcAddress(Module, "WSAConnectByList");
    pWSAConnectByNameA = (PVOID)GetProcAddress(Module, "WSAConnectByNameA");
    pWSAConnectByNameW = (PVOID)GetProcAddress(Module, "WSAConnectByNameW");
    pGetAddrInfoExA = (PVOID)GetProcAddress(Module, "GetAddrInfoExA");
    pFreeAddrInfoEx = (PVOID)GetProcAddress(Module, "FreeAddrInfoEx");
    pSetAddrInfoExW = (PVOID)GetProcAddress(Module, "SetAddrInfoExW");
    if (!pWSAConnectByList || !pWSAConnectByNameA || !pWSAConnectByNameW ||
        !pGetAddrInfoExA || !pFreeAddrInfoEx || !pSetAddrInfoExW)
    {
        skip("The functions are not exported\n");
        return;
    }

    ok(WSAStartup(MAKEWORD(2, 2), &Data) == 0, "WSAStartup failed\n");
    TestList();
    TestName();
    TestAddrInfo();
    WSACleanup();
}
