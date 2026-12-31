/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for sessions with automatic proxies and with secure defaults
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <stdio.h>
#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <winreg.h>
#include <winsock2.h>
#include <winhttp.h>

static const WCHAR ConnectionsPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings\\Connections";
static const WCHAR ValueName[] = L"DefaultConnectionSettings";
static SOCKET Listener;
static USHORT Port, DeadPort;
static char LastRequest[2048];
static LONG RequestCount;

static DWORD WINAPI Serve(void *Context)
{
    char Request[2048], Response[512], Script[256];
    int Received, Result;
    SOCKET Client;

    _snprintf(Script, sizeof(Script), "function FindProxyForURL(url, host) { return \"PROXY 127.0.0.1:%u; PROXY 127.0.0.1:%u\"; }",
              DeadPort, Port);
    while ((Client = accept(Listener, NULL, NULL)) != INVALID_SOCKET)
    {
        Received = 0;
        Request[0] = 0;
        while (!strstr(Request, "\r\n\r\n") &&
               (Result = recv(Client, Request + Received, sizeof(Request) - 1 - Received, 0)) > 0)
        {
            Received += Result;
            Request[Received] = 0;
        }
        if (strncmp(Request, "GET /test.pac ", 14))
        {
            strcpy(LastRequest, Request);
            RequestCount++;
        }
        _snprintf(Response, sizeof(Response), "HTTP/1.1 200 OK\r\nContent-Length: %u\r\nConnection: close\r\n\r\n%s",
                  (UINT)strlen(Script), Script);
        send(Client, Response, strlen(Response), 0);
        shutdown(Client, SD_SEND);
        while (recv(Client, Request, sizeof(Request), 0) > 0)
            ;
        closesocket(Client);
    }
    return 0;
}

static DWORD AddText(BYTE *Buffer, DWORD Offset, PCSTR Text)
{
    DWORD Length = strlen(Text);

    memcpy(Buffer + Offset, &Length, sizeof(Length));
    memcpy(Buffer + Offset + sizeof(Length), Text, Length);
    return Offset + sizeof(Length) + Length;
}

static void StoreSettings(HKEY Key, DWORD Flags)
{
    DWORD Header[3] = { 0x46, 1, WINHTTP_PROXY_TYPE_DIRECT | Flags }, Offset = sizeof(Header);
    BYTE Buffer[256] = { 0 };
    char Text[64];

    memcpy(Buffer, Header, sizeof(Header));
    _snprintf(Text, sizeof(Text), "127.0.0.1:%u", Port);
    Offset = AddText(Buffer, Offset, Text);
    Offset = AddText(Buffer, Offset, "");
    _snprintf(Text, sizeof(Text), "http://127.0.0.1:%u/test.pac", Port);
    Offset = AddText(Buffer, Offset, Text);
    ok(!RegSetValueExW(Key, ValueName, 0, REG_BINARY, Buffer, Offset + 32), "the settings were not stored\n");
}

static void Get(PCWSTR Host, USHORT HostPort, PCSTR Expected)
{
    HINTERNET Session = WinHttpOpen(L"LiberNT", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, NULL, NULL, 0), Connect, Request;
    LONG First = RequestCount;

    ok(Session != NULL, "WinHttpOpen failed with %lu\n", GetLastError());
    Connect = WinHttpConnect(Session, Host, HostPort, 0);
    Request = WinHttpOpenRequest(Connect, NULL, L"/path", NULL, NULL, NULL, 0);
    ok(WinHttpSendRequest(Request, NULL, 0, NULL, 0, 0, 0) && WinHttpReceiveResponse(Request, NULL), "%s: error %lu\n", Expected,
       GetLastError());
    ok(RequestCount == First + 1, "%s: %ld requests\n", Expected, RequestCount - First);
    ok(!strncmp(LastRequest, Expected, strlen(Expected)), "%s: request %s\n", Expected, LastRequest);
    WinHttpCloseHandle(Request);
    WinHttpCloseHandle(Connect);
    WinHttpCloseHandle(Session);
}

static void TestSecureDefaults(void)
{
    HINTERNET Session = WinHttpOpen(L"LiberNT", WINHTTP_ACCESS_TYPE_NO_PROXY, NULL, NULL, WINHTTP_FLAG_SECURE_DEFAULTS), Resolver;
    DWORD Protocols, Error;

    ok(Session != NULL, "WinHttpOpen failed with %lu\n", GetLastError());
    if (!Session)
        return;
    Protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_1 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
    SetLastError(ERROR_SUCCESS);
    ok(!WinHttpSetOption(Session, WINHTTP_OPTION_SECURE_PROTOCOLS, &Protocols, sizeof(Protocols)), "TLS 1.1 was enabled\n");
    ok(GetLastError() == ERROR_ACCESS_DENIED, "error %lu\n", GetLastError());
    Protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
    ok(WinHttpSetOption(Session, WINHTTP_OPTION_SECURE_PROTOCOLS, &Protocols, sizeof(Protocols)), "error %lu\n", GetLastError());
    Error = WinHttpCreateProxyResolver(Session, &Resolver);
    ok(Error == ERROR_SUCCESS, "the session is not asynchronous, error %lu\n", Error);
    if (Error == ERROR_SUCCESS)
        WinHttpCloseHandle(Resolver);
    WinHttpCloseHandle(Session);
}

static USHORT Bind(SOCKET Socket)
{
    struct sockaddr_in Address = { AF_INET };
    int Length = sizeof(Address);

    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ok(!bind(Socket, (struct sockaddr *)&Address, sizeof(Address)), "bind failed with %d\n", WSAGetLastError());
    getsockname(Socket, (struct sockaddr *)&Address, &Length);
    return ntohs(Address.sin_port);
}

START_TEST(SessionModes)
{
    static const char Proxied[] = "GET http://origin.test/path HTTP/1.1\r\n";
    BYTE *Saved = NULL;
    DWORD Size = 0;
    HANDLE Thread;
    LONG Missing;
    SOCKET Dead;
    WSADATA Data;
    HKEY Key;

    TestSecureDefaults();

    ok(WSAStartup(MAKEWORD(2, 2), &Data) == 0, "WSAStartup failed\n");
    Listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Port = Bind(Listener);
    ok(!listen(Listener, SOMAXCONN), "listen failed with %d\n", WSAGetLastError());
    Dead = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    DeadPort = Bind(Dead);
    Thread = CreateThread(NULL, 0, Serve, NULL, 0, NULL);

    ok(!RegCreateKeyExW(HKEY_CURRENT_USER, ConnectionsPath, 0, NULL, 0, KEY_READ | KEY_WRITE, NULL, &Key, NULL), "no key\n");
    Missing = RegQueryValueExW(Key, ValueName, NULL, NULL, NULL, &Size);
    if (!Missing)
    {
        Saved = HeapAlloc(GetProcessHeap(), 0, Size);
        RegQueryValueExW(Key, ValueName, NULL, NULL, Saved, &Size);
    }

    StoreSettings(Key, WINHTTP_PROXY_TYPE_PROXY);
    Get(L"origin.test", 80, Proxied);
    Get(L"127.0.0.1", Port, "GET /path HTTP/1.1\r\n");
    StoreSettings(Key, WINHTTP_PROXY_TYPE_AUTO_PROXY_URL);
    Get(L"origin.test", 80, Proxied);

    if (Missing)
        RegDeleteValueW(Key, ValueName);
    else
        RegSetValueExW(Key, ValueName, 0, REG_BINARY, Saved, Size);
    HeapFree(GetProcessHeap(), 0, Saved);
    RegCloseKey(Key);
    closesocket(Listener);
    WaitForSingleObject(Thread, INFINITE);
    CloseHandle(Thread);
    closesocket(Dead);
    WSACleanup();
}
