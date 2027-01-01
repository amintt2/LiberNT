/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test that only administrators get raw sockets, and that everybody can ping
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <icmpapi.h>

static const int RawProtocols[] = { IPPROTO_ICMP, IPPROTO_TCP, IPPROTO_UDP, IPPROTO_RAW };

static
VOID
TestSockets(
    _In_ PCSTR Caller,
    _In_ BOOL Allowed)
{
    DWORD Header = TRUE;
    SOCKET Socket;
    int Error, Result;
    ULONG i;

    for (i = 0; i < RTL_NUMBER_OF(RawProtocols); i++)
    {
        Socket = socket(AF_INET, SOCK_RAW, RawProtocols[i]);
        Error = WSAGetLastError();
        if (Allowed)
            ok(Socket != INVALID_SOCKET, "%s: protocol %d failed with %d\n", Caller, RawProtocols[i], Error);
        else
            ok(Socket == INVALID_SOCKET && Error == WSAEACCES, "%s: protocol %d gave %p with %d\n",
               Caller, RawProtocols[i], (PVOID)Socket, Error);
        if (Socket == INVALID_SOCKET)
            continue;
        Result = setsockopt(Socket, IPPROTO_IP, IP_HDRINCL, (const char *)&Header, sizeof(Header));
        ok(Result == 0, "%s: IP_HDRINCL failed with %d\n", Caller, WSAGetLastError());
        ok(AfdBindLoopback((HANDLE)Socket) == STATUS_SUCCESS, "%s: the bind of protocol %d failed\n", Caller, RawProtocols[i]);
        closesocket(Socket);
    }

    for (i = 0; i < 2; i++)
    {
        struct sockaddr_in Address = { 0 };

        Socket = socket(AF_INET, i ? SOCK_STREAM : SOCK_DGRAM, 0);
        ok(Socket != INVALID_SOCKET, "%s: an ordinary socket failed with %d\n", Caller, WSAGetLastError());
        if (Socket == INVALID_SOCKET)
            continue;
        Address.sin_family = AF_INET;
        Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        Result = bind(Socket, (const struct sockaddr *)&Address, sizeof(Address));
        ok(Result == 0, "%s: the bind of an ordinary socket failed with %d\n", Caller, WSAGetLastError());
        Result = setsockopt(Socket, IPPROTO_IP, IP_HDRINCL, (const char *)&Header, sizeof(Header));
        ok(Result == SOCKET_ERROR, "%s: an ordinary socket took IP_HDRINCL\n", Caller);
        closesocket(Socket);
    }
}

static
VOID
TestTransports(
    _In_ PCSTR Caller,
    _In_ BOOL Allowed)
{
    static const struct
    {
        PCWSTR Name;
        ULONG Flags;
    } Direct[] =
    {
        { L"\\Device\\RawIp\\1", AFD_ENDPOINT_CONNECTIONLESS | AFD_ENDPOINT_RAW },
        { L"\\Device\\RawIp\\1", AFD_ENDPOINT_CONNECTIONLESS },
        { L"\\DEVICE\\rawip\\1", AFD_ENDPOINT_CONNECTIONLESS },
        { L"\\Device\\RawIp6\\1", AFD_ENDPOINT_CONNECTIONLESS },
        { L"\\Device\\Udp", AFD_ENDPOINT_CONNECTIONLESS | AFD_ENDPOINT_RAW },
    };
    NTSTATUS Expected = Allowed ? STATUS_SUCCESS : STATUS_ACCESS_DENIED;
    UNICODE_STRING DeviceName = RTL_CONSTANT_STRING(L"\\Device\\RawIp\\1");
    OBJECT_ATTRIBUTES ObjectAttributes;
    IO_STATUS_BLOCK IoStatus;
    NTSTATUS Status;
    HANDLE Socket;
    ULONG i;

    for (i = 0; i < RTL_NUMBER_OF(Direct); i++)
    {
        Status = AfdOpenTransport(Direct[i].Name, Direct[i].Flags, &Socket);
        ok(Status == Expected, "%s: %S with flags %#lx returned %#lx\n", Caller, Direct[i].Name, Direct[i].Flags, Status);
        if (NT_SUCCESS(Status))
            NtClose(Socket);
    }

    InitializeObjectAttributes(&ObjectAttributes, &DeviceName, OBJ_CASE_INSENSITIVE, NULL, NULL);
    Status = NtOpenFile(&Socket, FILE_READ_DATA | FILE_WRITE_DATA | SYNCHRONIZE, &ObjectAttributes, &IoStatus,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, 0);
    ok(Status == Expected, "%s: the raw device returned %#lx\n", Caller, Status);
    if (NT_SUCCESS(Status))
        NtClose(Socket);
}

static
VOID
TestPing(
    _In_ PCSTR Caller)
{
    UCHAR Reply[sizeof(ICMP_ECHO_REPLY) + 64];
    CHAR Data[] = "LiberNT";
    HANDLE Icmp;
    DWORD Count;

    Icmp = IcmpCreateFile();
    ok(Icmp != INVALID_HANDLE_VALUE, "%s: IcmpCreateFile failed with %lu\n", Caller, GetLastError());
    if (Icmp == INVALID_HANDLE_VALUE)
        return;
    Count = IcmpSendEcho(Icmp, htonl(INADDR_LOOPBACK), Data, sizeof(Data), NULL, Reply, sizeof(Reply), 2000);
    ok(Count == 1, "%s: the echo returned %lu with %lu\n", Caller, Count, GetLastError());
    IcmpCloseHandle(Icmp);
}

static
VOID
TestCaller(
    _In_ PCSTR Caller,
    _In_ BOOL Allowed)
{
    TestSockets(Caller, Allowed);
    TestTransports(Caller, Allowed);
    TestPing(Caller);
}

START_TEST(rawaccess)
{
    UCHAR Admins[SECURITY_MAX_SID_SIZE];
    SID_AND_ATTRIBUTES DenyOnly = { Admins, 0 };
    HANDLE Token, Restricted = NULL;
    DWORD Size = sizeof(Admins);
    BOOL Member = FALSE;
    SOCKET Kept;
    WSADATA Data;
    int Result;

    ok(CreateWellKnownSid(WinBuiltinAdministratorsSid, NULL, Admins, &Size), "CreateWellKnownSid failed with %lu\n",
       GetLastError());
    if (!CheckTokenMembership(NULL, Admins, &Member) || !Member)
    {
        skip("The test needs an administrator\n");
        return;
    }
    Result = WSAStartup(MAKEWORD(2, 2), &Data);
    ok(Result == 0, "WSAStartup failed with %d\n", Result);
    if (Result != 0)
        return;

    TestCaller("Administrator", TRUE);

    Kept = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
    ok(Kept != INVALID_SOCKET, "socket failed with %d\n", WSAGetLastError());

    if (OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE | TOKEN_QUERY, &Token))
    {
        ok(CreateRestrictedToken(Token, DISABLE_MAX_PRIVILEGE, 1, &DenyOnly, 0, NULL, 0, NULL, &Restricted),
           "CreateRestrictedToken failed with %lu\n", GetLastError());
        CloseHandle(Token);
    }
    else
    {
        ok(FALSE, "OpenProcessToken failed with %lu\n", GetLastError());
    }

    if (Restricted && ImpersonateLoggedOnUser(Restricted))
    {
        TestCaller("Ordinary user", FALSE);
        if (Kept != INVALID_SOCKET)
            ok(AfdBindLoopback((HANDLE)Kept) == STATUS_SUCCESS, "The raw socket of an administrator did not bind\n");
        ok(RevertToSelf(), "RevertToSelf failed with %lu\n", GetLastError());
    }
    else
    {
        ok(FALSE, "No ordinary user: %lu\n", GetLastError());
    }

    if (Kept != INVALID_SOCKET)
        closesocket(Kept);
    if (Restricted)
        CloseHandle(Restricted);
    WSACleanup();
}
