/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test INTERNET_OPTION_HSTS and HttpIsHostHstsEnabled
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winsock2.h>
#include <wininet.h>
#include <stdio.h>

#ifndef INTERNET_OPTION_HSTS
#define INTERNET_OPTION_HSTS 157
#endif

typedef DWORD (WINAPI *PISHSTS)(PCWSTR, PBOOL);

static const WCHAR StoreKey[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings\\5.0\\Cache\\Hsts";

static PISHSTS IsHsts;
static SOCKET Listener;
static USHORT Port;
static LONG PlainRequests;
static WCHAR Redirect[256];

static DWORD WINAPI
ServerThread(void *Parameter)
{
    static const char Answer[] = "HTTP/1.1 200 OK\r\nStrict-Transport-Security: max-age=1000\r\n"
                                 "Content-Length: 2\r\nConnection: close\r\n\r\nok";
    char Request[4096];
    SOCKET Client;
    int Length, Read;

    while ((Client = accept(Listener, NULL, NULL)) != INVALID_SOCKET)
    {
        Length = 0;
        while (Length < (int)sizeof(Request) - 1
               && (Read = recv(Client, Request + Length, sizeof(Request) - 1 - Length, 0)) > 0)
        {
            Length += Read;
            Request[Length] = 0;
            if (Request[0] != 'G')
                break;
            if (!strstr(Request, "\r\n\r\n"))
                continue;
            PlainRequests++;
            send(Client, Answer, sizeof(Answer) - 1, 0);
            break;
        }
        shutdown(Client, SD_SEND);
        closesocket(Client);
    }
    return 0;
}

static void CALLBACK
StatusCallback(HINTERNET Handle, DWORD_PTR Context, DWORD Status, void *Info, DWORD Length)
{
    if (Status == INTERNET_STATUS_REDIRECT)
        lstrcpynW(Redirect, Info, ARRAYSIZE(Redirect));
}

static BOOL
Request(HINTERNET Session)
{
    HINTERNET Connection, Handle;
    BOOL Ret;

    Redirect[0] = 0;
    Connection = InternetConnectW(Session, L"localhost", Port, NULL, NULL, INTERNET_SERVICE_HTTP, 0, 1);
    ok(Connection != NULL, "error %lu\n", GetLastError());
    Handle = HttpOpenRequestW(Connection, NULL, L"/page", NULL, NULL, NULL,
                              INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_NO_UI, 1);
    ok(Handle != NULL, "error %lu\n", GetLastError());
    Ret = HttpSendRequestW(Handle, NULL, 0, NULL, 0);
    InternetCloseHandle(Handle);
    InternetCloseHandle(Connection);
    return Ret;
}

static void
TestRequests(HINTERNET Session)
{
    struct { ULONGLONG Expires; DWORD Subdomains, Reserved; } Entry = { MAXLONGLONG, 0, 0 };
    WCHAR Expected[64];
    BOOL Enabled = TRUE;
    HANDLE Thread;
    HKEY Key;

    Thread = CreateThread(NULL, 0, ServerThread, NULL, 0, NULL);
    InternetSetStatusCallbackW(Session, StatusCallback);

    ok(Request(Session), "error %lu\n", GetLastError());
    ok_dec(PlainRequests, 1);
    ok_dec(IsHsts(L"http://localhost/", &Enabled), ERROR_SUCCESS);
    ok(!Enabled, "The header of a plain HTTP response was followed\n");

    if (RegOpenKeyExW(HKEY_CURRENT_USER, StoreKey, 0, KEY_SET_VALUE, &Key)
        && RegCreateKeyExW(HKEY_CURRENT_USER, StoreKey, 0, NULL, 0, KEY_SET_VALUE, NULL, &Key, NULL))
        skip("No store\n");
    else
    {
        RegSetValueExW(Key, L"localhost", 0, REG_BINARY, (BYTE *)&Entry, sizeof(Entry));
        RegSetValueExW(Key, L"plain-libernt.test", 0, REG_BINARY, (BYTE *)&Entry, sizeof(Entry));
        Entry.Subdomains = 1;
        RegSetValueExW(Key, L"sub-libernt.test", 0, REG_BINARY, (BYTE *)&Entry, sizeof(Entry));
        Entry.Expires = 1;
        RegSetValueExW(Key, L"old-libernt.test", 0, REG_BINARY, (BYTE *)&Entry, sizeof(Entry));

        IsHsts(L"http://LOCALHOST/", &Enabled);
        ok(Enabled, "The stored host is not known (this part knows the store of LiberNT only)\n");
        IsHsts(L"http://a.plain-libernt.test/", &Enabled);
        ok(!Enabled, "A subdomain is known without includeSubDomains\n");
        IsHsts(L"http://a.b.sub-libernt.test/", &Enabled);
        ok(Enabled, "A subdomain is not known\n");
        IsHsts(L"http://old-libernt.test/", &Enabled);
        ok(!Enabled, "An expired entry is used\n");

        ok(!Request(Session), "The request was not made with TLS\n");
        ok_dec(PlainRequests, 1);
        swprintf(Expected, ARRAYSIZE(Expected), L"https://localhost:%u/page", Port);
        ok_wstr(Redirect, Expected);

        Enabled = FALSE;
        ok(InternetSetOptionW(Session, INTERNET_OPTION_HSTS, &Enabled, sizeof(Enabled)), "error %lu\n", GetLastError());
        ok(Request(Session), "error %lu\n", GetLastError());
        ok_dec(PlainRequests, 2);

        RegDeleteValueW(Key, L"localhost");
        RegDeleteValueW(Key, L"plain-libernt.test");
        RegDeleteValueW(Key, L"sub-libernt.test");
        RegDeleteValueW(Key, L"old-libernt.test");
        RegCloseKey(Key);
    }

    closesocket(Listener);
    WaitForSingleObject(Thread, INFINITE);
    CloseHandle(Thread);
}

START_TEST(StrictTransport)
{
    struct sockaddr_in Address = { 0 };
    int Length = sizeof(Address);
    HINTERNET Session;
    BOOL Enabled = TRUE;
    DWORD Size = sizeof(Enabled);
    WSADATA Data;

    IsHsts = (PISHSTS)GetProcAddress(LoadLibraryW(L"wininet.dll"), "HttpIsHostHstsEnabled");
    ok(IsHsts != NULL, "HttpIsHostHstsEnabled is not exported\n");
    if (!IsHsts || WSAStartup(MAKEWORD(2, 2), &Data))
        return;

    ok_dec(IsHsts(L"http://never-seen-libernt.test/", &Enabled), ERROR_SUCCESS);
    ok(!Enabled, "An unknown host is enabled\n");
    ok(IsHsts(NULL, &Enabled) != ERROR_SUCCESS, "No URL is accepted\n");

    Session = InternetOpenW(L"test", INTERNET_OPEN_TYPE_DIRECT, NULL, NULL, 0);
    ok(Session != NULL, "error %lu\n", GetLastError());
    Enabled = TRUE;
    ok(InternetQueryOptionW(Session, INTERNET_OPTION_HSTS, &Enabled, &Size), "error %lu\n", GetLastError());
    ok(!Enabled, "The option is on by default\n");
    Enabled = TRUE;
    ok(InternetSetOptionW(Session, INTERNET_OPTION_HSTS, &Enabled, sizeof(Enabled)), "error %lu\n", GetLastError());
    Enabled = FALSE;
    ok(InternetQueryOptionW(Session, INTERNET_OPTION_HSTS, &Enabled, &Size), "error %lu\n", GetLastError());
    ok(Enabled, "The option was not set\n");

    Listener = socket(AF_INET, SOCK_STREAM, 0);
    Address.sin_family = AF_INET;
    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(Listener, (struct sockaddr *)&Address, sizeof(Address)) || listen(Listener, 5)
        || getsockname(Listener, (struct sockaddr *)&Address, &Length))
        skip("No server socket\n");
    else
    {
        Port = ntohs(Address.sin_port);
        TestRequests(Session);
    }
    InternetCloseHandle(Session);
    WSACleanup();
}
