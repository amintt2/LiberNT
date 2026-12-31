/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Tests WinHttpWebSocketCompleteUpgrade on a request that has no connection
 * COPYRIGHT:   Copyright 2026 amintt2
 */

#include <apitest.h>

#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <winsock2.h>
#include <winhttp.h>

static INTERNET_PORT GetClosedPort(void)
{
    struct sockaddr_in Address = { AF_INET };
    int Length = sizeof(Address);
    SOCKET Socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ok(bind(Socket, (struct sockaddr *)&Address, sizeof(Address)) == 0, "bind failed: %d\n", WSAGetLastError());
    ok(getsockname(Socket, (struct sockaddr *)&Address, &Length) == 0, "getsockname failed: %d\n", WSAGetLastError());
    closesocket(Socket);
    return ntohs(Address.sin_port);
}

static void TestUpgrade(HINTERNET Request, PCSTR When)
{
    HINTERNET Socket;

    SetLastError(0xdeadbeef);
    Socket = WinHttpWebSocketCompleteUpgrade(Request, 0);
    ok(Socket == NULL, "%s: a socket was returned\n", When);
    ok(GetLastError() != 0xdeadbeef && GetLastError() != ERROR_SUCCESS, "%s: no error\n", When);
    trace("%s: error %lu\n", When, GetLastError());
    if (Socket)
        WinHttpCloseHandle(Socket);
}

START_TEST(UpgradeUnconnected)
{
    HINTERNET Session, Connection, Request;
    WSADATA Data;

    ok(WSAStartup(MAKEWORD(2, 2), &Data) == 0, "WSAStartup failed\n");
    Session = WinHttpOpen(L"LiberNT", WINHTTP_ACCESS_TYPE_NO_PROXY, NULL, NULL, 0);
    ok(Session != NULL, "WinHttpOpen failed: %lu\n", GetLastError());
    Connection = WinHttpConnect(Session, L"127.0.0.1", GetClosedPort(), 0);
    ok(Connection != NULL, "WinHttpConnect failed: %lu\n", GetLastError());
    Request = WinHttpOpenRequest(Connection, L"GET", L"/", NULL, NULL, NULL, 0);
    ok(Request != NULL, "WinHttpOpenRequest failed: %lu\n", GetLastError());
    ok(WinHttpSetOption(Request, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, NULL, 0), "WinHttpSetOption failed: %lu\n",
       GetLastError());

    TestUpgrade(Request, "before the request");

    ok(!WinHttpSendRequest(Request, NULL, 0, NULL, 0, 0, 0), "WinHttpSendRequest succeeded\n");
    ok(GetLastError() == ERROR_WINHTTP_CANNOT_CONNECT, "WinHttpSendRequest: error %lu\n", GetLastError());
    TestUpgrade(Request, "after a failed request");

    WinHttpCloseHandle(Request);
    WinHttpCloseHandle(Connection);
    WinHttpCloseHandle(Session);
    WSACleanup();
}
