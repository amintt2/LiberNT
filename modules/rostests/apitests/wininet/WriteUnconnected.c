/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Tests InternetWriteFile on a request that has no connection
 * COPYRIGHT:   Copyright 2026 amintt2
 */

#include <apitest.h>
#include <winsock2.h>
#include <wininet.h>

static USHORT GetClosedPort(void)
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

static void TestWrite(HINTERNET Request, PCSTR When)
{
    DWORD Written = 0xdeadbeef;
    BOOL Ret;

    SetLastError(0xdeadbeef);
    Ret = InternetWriteFile(Request, "x", 1, &Written);
    ok(!Ret, "%s: InternetWriteFile succeeded\n", When);
    ok(GetLastError() != 0xdeadbeef && GetLastError() != ERROR_SUCCESS, "%s: no error\n", When);
    ok(Written == 0, "%s: %lu bytes written\n", When, Written);
    trace("%s: error %lu\n", When, GetLastError());
}

START_TEST(WriteUnconnected)
{
    INTERNET_BUFFERSA Buffers = { sizeof(Buffers) };
    HINTERNET Session, Connection, Request;
    WSADATA Data;
    DWORD Limit = 1;

    ok(WSAStartup(MAKEWORD(2, 2), &Data) == 0, "WSAStartup failed\n");
    Session = InternetOpenA("LiberNT", INTERNET_OPEN_TYPE_DIRECT, NULL, NULL, 0);
    ok(Session != NULL, "InternetOpenA failed: %lu\n", GetLastError());
    InternetSetOptionA(Session, INTERNET_OPTION_CONNECT_RETRIES, &Limit, sizeof(Limit));
    Connection = InternetConnectA(Session, "127.0.0.1", GetClosedPort(), NULL, NULL, INTERNET_SERVICE_HTTP, 0, 0);
    ok(Connection != NULL, "InternetConnectA failed: %lu\n", GetLastError());
    Request = HttpOpenRequestA(Connection, "POST", "/", NULL, NULL, NULL, INTERNET_FLAG_NO_CACHE_WRITE, 0);
    ok(Request != NULL, "HttpOpenRequestA failed: %lu\n", GetLastError());

    TestWrite(Request, "before the request");

    Buffers.dwBufferTotal = 1;
    ok(!HttpSendRequestExA(Request, &Buffers, NULL, 0, 0), "HttpSendRequestExA succeeded\n");
    ok(GetLastError() == ERROR_INTERNET_CANNOT_CONNECT, "HttpSendRequestExA: error %lu\n", GetLastError());
    TestWrite(Request, "after a failed request");

    InternetCloseHandle(Request);
    InternetCloseHandle(Connection);
    InternetCloseHandle(Session);
    WSACleanup();
}
