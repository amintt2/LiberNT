/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for proxy resolver handles, stored proxy settings and proxy change notifications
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

#define TEST_CONNECTION L"LiberNTProxyTest"
#define FAIL_TIMEOUT 60000

static DWORD (WINAPI *pGetSettings)(HINTERNET, WINHTTP_PROXY_SETTINGS_TYPE, PWINHTTP_PROXY_SETTINGS_PARAM, DWORD_PTR);
static DWORD (WINAPI *pGetSettingsResult)(HINTERNET, PVOID);
static DWORD (WINAPI *pFreeSettings)(WINHTTP_PROXY_SETTINGS_TYPE, PVOID);
static DWORD (WINAPI *pRegister)(ULONGLONG, WINHTTP_PROXY_CHANGE_CALLBACK, PVOID, WINHTTP_PROXY_CHANGE_REGISTRATION_HANDLE *);
static DWORD (WINAPI *pUnregister)(WINHTTP_PROXY_CHANGE_REGISTRATION_HANDLE);

static const WCHAR ConnectionsPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings\\Connections";
static SOCKET Listener;
static USHORT Port;
static LONG ScriptRequests;
static HANDLE Hanging, Release, Completed, Changed;
static DWORD LastStatus, LastApi, LastError;
static DWORD_PTR LastContext;
static WINHTTP_PROXY_CHANGE_REGISTRATION_HANDLE Registration;
static ULONGLONG ChangeFlags;
static DWORD UnregisterError;

static DWORD WINAPI Serve(void *Context)
{
    static const char Script[] =
        "function FindProxyForURL(url, host) { if (host == \"direct.test\") return \"DIRECT\"; "
        "return \"PROXY one.test:81; HTTPS two.test; SOCKS three.test:1081; DIRECT\"; }";
    static const char Broken[] = "function FindProxyForURL(url, host) { return (";
    char Request[2048], Response[1024];
    const char *Body;
    int Received, Result;
    SOCKET Client;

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
        Body = NULL;
        if (!strncmp(Request, "GET /good.pac ", 14))
        {
            InterlockedIncrement(&ScriptRequests);
            Body = Script;
        }
        else if (!strncmp(Request, "GET /broken.pac ", 16))
            Body = Broken;
        else if (!strncmp(Request, "GET /hang.pac ", 14))
        {
            SetEvent(Hanging);
            WaitForSingleObject(Release, INFINITE);
        }
        if (Body)
            _snprintf(Response, sizeof(Response), "HTTP/1.1 200 OK\r\nContent-Type: application/x-ns-proxy-autoconfig\r\n"
                      "Content-Length: %u\r\nConnection: close\r\n\r\n%s", (UINT)strlen(Body), Body);
        else
            strcpy(Response, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        send(Client, Response, strlen(Response), 0);
        shutdown(Client, SD_SEND);
        while (recv(Client, Request, sizeof(Request), 0) > 0)
            ;
        closesocket(Client);
    }
    return 0;
}

static void CALLBACK StatusCallback(HINTERNET Handle, DWORD_PTR Context, DWORD Status, LPVOID Information, DWORD Length)
{
    WINHTTP_ASYNC_RESULT *Result = Information;

    LastStatus = Status;
    LastContext = Context;
    LastApi = Status == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR ? Result->dwResult : 0;
    LastError = Status == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR ? Result->dwError : ERROR_SUCCESS;
    SetEvent(Completed);
}

static DWORD Start(HINTERNET Resolver, PCWSTR Url, PCWSTR Script, DWORD_PTR Context)
{
    WINHTTP_AUTOPROXY_OPTIONS Options = { WINHTTP_AUTOPROXY_CONFIG_URL };
    WCHAR ScriptUrl[64];

    swprintf(ScriptUrl, _countof(ScriptUrl), L"http://127.0.0.1:%u/%s", Port, Script);
    Options.lpszAutoConfigUrl = ScriptUrl;
    return WinHttpGetProxyForUrlEx(Resolver, Url, &Options, Context);
}

static DWORD Resolve(HINTERNET Resolver, PCWSTR Url, PCWSTR Script, DWORD_PTR Context)
{
    DWORD Error = Start(Resolver, Url, Script, Context);

    ok(Error == ERROR_IO_PENDING, "%s: error %lu\n", wine_dbgstr_w(Script), Error);
    if (Error != ERROR_IO_PENDING)
        return Error;
    ok(WaitForSingleObject(Completed, FAIL_TIMEOUT) == WAIT_OBJECT_0, "%s: no callback\n", wine_dbgstr_w(Script));
    ok(LastContext == Context, "%s: context %Ix\n", wine_dbgstr_w(Script), LastContext);
    if (LastStatus == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR)
        ok(LastApi == API_GET_PROXY_FOR_URL, "%s: function %lu\n", wine_dbgstr_w(Script), LastApi);
    else
        ok(LastStatus == WINHTTP_CALLBACK_STATUS_GETPROXYFORURL_COMPLETE, "%s: status %#lx\n", wine_dbgstr_w(Script), LastStatus);
    return LastError;
}

static void TestHandles(HINTERNET Session)
{
    HINTERNET Sync = WinHttpOpen(L"LiberNT", WINHTTP_ACCESS_TYPE_NO_PROXY, NULL, NULL, 0), Resolver = NULL;
    WINHTTP_PROXY_RESULT Result;
    DWORD Error;

    Error = WinHttpCreateProxyResolver(NULL, &Resolver);
    ok(Error == ERROR_INVALID_HANDLE, "error %lu\n", Error);
    Error = WinHttpCreateProxyResolver(Sync, &Resolver);
    ok(Error == ERROR_WINHTTP_INCORRECT_HANDLE_TYPE, "error %lu\n", Error);
    Error = WinHttpCreateProxyResolver(Session, &Resolver);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
    Error = WinHttpGetProxyResult(Resolver, &Result);
    ok(Error == ERROR_WINHTTP_INCORRECT_HANDLE_STATE, "error %lu\n", Error);
    Error = WinHttpGetProxyResult(Session, &Result);
    ok(Error == ERROR_WINHTTP_INCORRECT_HANDLE_TYPE, "error %lu\n", Error);
    Error = Start(Session, L"http://any.test/", L"good.pac", 0);
    ok(Error == ERROR_WINHTTP_INCORRECT_HANDLE_TYPE, "error %lu\n", Error);
    Error = WinHttpResetAutoProxy(NULL, WINHTTP_RESET_ALL | WINHTTP_RESET_OUT_OF_PROC);
    ok(Error == ERROR_INVALID_HANDLE, "error %lu\n", Error);
    Error = WinHttpResetAutoProxy(Resolver, WINHTTP_RESET_ALL | WINHTTP_RESET_OUT_OF_PROC);
    ok(Error == ERROR_WINHTTP_INCORRECT_HANDLE_TYPE, "error %lu\n", Error);
    WinHttpCloseHandle(Resolver);
    WinHttpCloseHandle(Sync);
}

static void TestResolve(HINTERNET Session)
{
    static const struct
    {
        BOOL Proxy;
        INTERNET_SCHEME Scheme;
        PCWSTR Name;
        INTERNET_PORT Port;
    } Expected[] =
    {
        { TRUE, INTERNET_SCHEME_HTTP, L"one.test", 81 },
        { TRUE, INTERNET_SCHEME_HTTPS, L"two.test", 443 },
        { TRUE, INTERNET_SCHEME_SOCKS, L"three.test", 1081 },
        { FALSE },
    };
    WINHTTP_PROXY_RESULT_EX ResultEx;
    WINHTTP_PROXY_RESULT Result;
    HINTERNET Resolver;
    DWORD Error, Index;

    ok(WinHttpCreateProxyResolver(Session, &Resolver) == ERROR_SUCCESS, "no resolver\n");
    Error = Resolve(Resolver, L"http://any.test/", L"good.pac", 0x1234);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
    Error = WinHttpGetProxyResult(Resolver, &Result);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
    if (Error == ERROR_SUCCESS)
    {
        ok(Result.cEntries == _countof(Expected), "%lu entries\n", Result.cEntries);
        for (Index = 0; Index < min(Result.cEntries, _countof(Expected)); Index++)
        {
            WINHTTP_PROXY_RESULT_ENTRY *Entry = &Result.pEntries[Index];

            ok(!Entry->fProxy == !Expected[Index].Proxy, "%lu: proxy %d\n", Index, Entry->fProxy);
            if (!Expected[Index].Proxy || !Entry->fProxy)
                continue;
            ok(Entry->ProxyScheme == Expected[Index].Scheme, "%lu: scheme %d\n", Index, Entry->ProxyScheme);
            ok(!wcscmp(Entry->pwszProxy, Expected[Index].Name), "%lu: name %s\n", Index, wine_dbgstr_w(Entry->pwszProxy));
            ok(Entry->ProxyPort == Expected[Index].Port, "%lu: port %u\n", Index, Entry->ProxyPort);
        }
        WinHttpFreeProxyResult(&Result);
    }

    Error = Resolve(Resolver, L"http://direct.test/", L"good.pac", 0x5678);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
    ok(ScriptRequests == 1, "the script was read %ld times\n", ScriptRequests);
    Error = WinHttpGetProxyResultEx(Resolver, &ResultEx);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
    if (Error == ERROR_SUCCESS)
    {
        ok(ResultEx.cEntries == 1 && !ResultEx.pEntries[0].fProxy, "%lu entries\n", ResultEx.cEntries);
        WinHttpFreeProxyResultEx(&ResultEx);
    }

    Error = WinHttpResetAutoProxy(Session, WINHTTP_RESET_ALL | WINHTTP_RESET_OUT_OF_PROC);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
    Error = Resolve(Resolver, L"http://direct.test/", L"good.pac", 1);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
    ok(ScriptRequests == 2, "the script was read %ld times\n", ScriptRequests);

    Error = Resolve(Resolver, L"http://any.test/", L"missing.pac", 2);
    ok(Error == ERROR_WINHTTP_UNABLE_TO_DOWNLOAD_SCRIPT, "error %lu\n", Error);
    Error = WinHttpGetProxyResult(Resolver, &Result);
    ok(Error == ERROR_WINHTTP_INCORRECT_HANDLE_STATE, "error %lu\n", Error);
    Error = Resolve(Resolver, L"http://any.test/", L"broken.pac", 3);
    ok(Error == ERROR_WINHTTP_BAD_AUTO_PROXY_SCRIPT, "error %lu\n", Error);

    Error = Start(Resolver, L"http://any.test/", L"hang.pac", 4);
    ok(Error == ERROR_IO_PENDING, "error %lu\n", Error);
    ok(WaitForSingleObject(Hanging, FAIL_TIMEOUT) == WAIT_OBJECT_0, "the script was not requested\n");
    WinHttpCloseHandle(Resolver);
    ok(WaitForSingleObject(Completed, FAIL_TIMEOUT) == WAIT_OBJECT_0, "no callback\n");
    ok(LastError == ERROR_WINHTTP_OPERATION_CANCELLED && LastContext == 4, "error %lu, context %Ix\n", LastError, LastContext);
    SetEvent(Release);
}

static DWORD AddText(BYTE *Buffer, DWORD Offset, PCSTR Text)
{
    DWORD Length = strlen(Text);

    memcpy(Buffer + Offset, &Length, sizeof(Length));
    memcpy(Buffer + Offset + sizeof(Length), Text, Length);
    return Offset + sizeof(Length) + Length;
}

static LONG StoreSettings(HKEY Key, PCWSTR Name, DWORD Version, DWORD Flags)
{
    BYTE Buffer[256] = { 0 };
    DWORD Header[3] = { 0x46, Version, Flags }, Offset = sizeof(Header);

    memcpy(Buffer, Header, sizeof(Header));
    Offset = AddText(Buffer, Offset, "http=web.test:8080;https=safe.test:8443");
    Offset = AddText(Buffer, Offset, "*.one.test;<local>");
    Offset = AddText(Buffer, Offset, "http://pac.test/proxy.pac");
    return RegSetValueExW(Key, Name, 0, REG_BINARY, Buffer, Offset + 32);
}

static void TestSettings(HINTERNET Session, HKEY Key)
{
    WINHTTP_PROXY_SETTINGS_PARAM Parameter = { 0, TEST_CONNECTION };
    WINHTTP_PROXY_SETTINGS_EX Extended;
    WINHTTP_PROXY_SETTINGS Settings;
    DWORD Version = 0, Error;
    BOOL Defaults = TRUE;
    HINTERNET Resolver;

    ok(!StoreSettings(Key, TEST_CONNECTION, 7, WINHTTP_PROXY_TYPE_DIRECT | WINHTTP_PROXY_TYPE_PROXY), "no test settings\n");
    Error = WinHttpReadProxySettings(Session, TEST_CONNECTION, FALSE, FALSE, &Version, &Defaults, &Settings);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
    if (Error == ERROR_SUCCESS)
    {
        ok(Version == 7, "version %lu\n", Version);
        ok(!Defaults, "default settings were returned\n");
        ok(Settings.dwFlags == (WINHTTP_PROXY_TYPE_DIRECT | WINHTTP_PROXY_TYPE_PROXY), "flags %#lx\n", Settings.dwFlags);
        ok(Settings.pwszProxy && !wcscmp(Settings.pwszProxy, L"http=web.test:8080;https=safe.test:8443"), "proxy %s\n",
           wine_dbgstr_w(Settings.pwszProxy));
        ok(Settings.pwszProxyBypass && !wcscmp(Settings.pwszProxyBypass, L"*.one.test;<local>"), "bypass %s\n",
           wine_dbgstr_w(Settings.pwszProxyBypass));
        ok(Settings.pwszAutoconfigUrl && !wcscmp(Settings.pwszAutoconfigUrl, L"http://pac.test/proxy.pac"), "script %s\n",
           wine_dbgstr_w(Settings.pwszAutoconfigUrl));
        WinHttpFreeProxySettings(&Settings);
    }

    if (pGetSettings && pGetSettingsResult && pFreeSettings)
    {
        ok(WinHttpCreateProxyResolver(Session, &Resolver) == ERROR_SUCCESS, "no resolver\n");
        Error = pGetSettingsResult(Resolver, &Extended);
        ok(Error == ERROR_WINHTTP_INCORRECT_HANDLE_STATE, "error %lu\n", Error);
        Error = pGetSettings(Resolver, WinHttpProxySettingsTypeWsl, &Parameter, 5);
        ok(Error == ERROR_IO_PENDING, "error %lu\n", Error);
        if (Error == ERROR_IO_PENDING)
        {
            ok(WaitForSingleObject(Completed, FAIL_TIMEOUT) == WAIT_OBJECT_0, "no callback\n");
            ok(LastStatus == WINHTTP_CALLBACK_STATUS_GETPROXYSETTINGS_COMPLETE && LastContext == 5, "status %#lx, context %Ix\n",
               LastStatus, LastContext);
            Error = pGetSettingsResult(Resolver, &Extended);
            ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
        }
        if (Error == ERROR_SUCCESS)
        {
            ok(Extended.pcwszProxy && !wcscmp(Extended.pcwszProxy, L"http://web.test:8080"), "proxy %s\n",
               wine_dbgstr_w(Extended.pcwszProxy));
            ok(Extended.pcwszSecureProxy && !wcscmp(Extended.pcwszSecureProxy, L"http://safe.test:8443"), "secure proxy %s\n",
               wine_dbgstr_w(Extended.pcwszSecureProxy));
            ok(Extended.cProxyBypasses == 2, "%lu bypasses\n", Extended.cProxyBypasses);
            if (Extended.cProxyBypasses == 2)
                ok(!wcscmp(Extended.rgpcwszProxyBypasses[0], L"*.one.test") && !wcscmp(Extended.rgpcwszProxyBypasses[1], L"<local>"),
                   "bypasses %s %s\n", wine_dbgstr_w(Extended.rgpcwszProxyBypasses[0]),
                   wine_dbgstr_w(Extended.rgpcwszProxyBypasses[1]));
            pFreeSettings(WinHttpProxySettingsTypeWsl, &Extended);
        }
        WinHttpCloseHandle(Resolver);
    }
    else
        skip("no extended proxy settings\n");

    RegDeleteValueW(Key, TEST_CONNECTION);
    Error = WinHttpReadProxySettings(Session, TEST_CONNECTION, FALSE, FALSE, &Version, &Defaults, &Settings);
    ok(Error != ERROR_SUCCESS, "settings of a missing connection were returned\n");
    Error = WinHttpReadProxySettings(Session, TEST_CONNECTION, TRUE, TRUE, &Version, &Defaults, &Settings);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
    if (Error == ERROR_SUCCESS)
    {
        ok(Defaults, "default settings were not reported\n");
        ok(Settings.dwFlags & WINHTTP_PROXY_TYPE_AUTO_DETECT, "flags %#lx\n", Settings.dwFlags);
        WinHttpFreeProxySettings(&Settings);
    }
}

static void CALLBACK ChangeCallback(ULONGLONG Flags, PVOID Context)
{
    ChangeFlags = Flags;
    if (Context)
        UnregisterError = pUnregister(Registration);
    SetEvent(Changed);
}

static void TestNotification(HKEY Key)
{
    static const WCHAR Name[] = L"DefaultConnectionSettings";
    BYTE *Saved = NULL;
    DWORD Size = 0, Error, Round;
    LONG Missing;

    if (!pRegister || !pUnregister)
    {
        skip("no proxy change notification\n");
        return;
    }
    Missing = RegQueryValueExW(Key, Name, NULL, NULL, NULL, &Size);
    if (!Missing)
    {
        Saved = HeapAlloc(GetProcessHeap(), 0, Size);
        RegQueryValueExW(Key, Name, NULL, NULL, Saved, &Size);
    }

    for (Round = 0; Round < 2; Round++)
    {
        Error = pRegister(WINHTTP_PROXY_NOTIFY_CHANGE, ChangeCallback, Round ? &Registration : NULL, &Registration);
        ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
        if (Error != ERROR_SUCCESS)
            break;
        ok(!StoreSettings(Key, Name, 100 + Round, WINHTTP_PROXY_TYPE_DIRECT), "the settings were not changed\n");
        ok(WaitForSingleObject(Changed, FAIL_TIMEOUT) == WAIT_OBJECT_0, "round %lu: no callback\n", Round);
        ok(ChangeFlags == WINHTTP_PROXY_NOTIFY_CHANGE, "flags %I64x\n", ChangeFlags);
        Error = Round ? UnregisterError : pUnregister(Registration);
        ok(Error == ERROR_SUCCESS, "round %lu: error %lu\n", Round, Error);
    }

    if (Missing)
        RegDeleteValueW(Key, Name);
    else
        RegSetValueExW(Key, Name, 0, REG_BINARY, Saved, Size);
    HeapFree(GetProcessHeap(), 0, Saved);
}

START_TEST(ProxyResolver)
{
    struct sockaddr_in Address = { AF_INET };
    int Length = sizeof(Address);
    HMODULE Module = GetModuleHandleW(L"winhttp.dll");
    HINTERNET Session;
    HANDLE Thread;
    WSADATA Data;
    HKEY Key;

    if (!Module)
        Module = LoadLibraryW(L"winhttp.dll");
    pGetSettings = (void *)GetProcAddress(Module, "WinHttpGetProxySettingsEx");
    pGetSettingsResult = (void *)GetProcAddress(Module, "WinHttpGetProxySettingsResultEx");
    pFreeSettings = (void *)GetProcAddress(Module, "WinHttpFreeProxySettingsEx");
    pRegister = (void *)GetProcAddress(Module, "WinHttpRegisterProxyChangeNotification");
    pUnregister = (void *)GetProcAddress(Module, "WinHttpUnregisterProxyChangeNotification");

    ok(WSAStartup(MAKEWORD(2, 2), &Data) == 0, "WSAStartup failed\n");
    Hanging = CreateEventW(NULL, FALSE, FALSE, NULL);
    Release = CreateEventW(NULL, FALSE, FALSE, NULL);
    Completed = CreateEventW(NULL, FALSE, FALSE, NULL);
    Changed = CreateEventW(NULL, FALSE, FALSE, NULL);
    Listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ok(!bind(Listener, (struct sockaddr *)&Address, sizeof(Address)), "bind failed with %d\n", WSAGetLastError());
    ok(!listen(Listener, SOMAXCONN), "listen failed with %d\n", WSAGetLastError());
    getsockname(Listener, (struct sockaddr *)&Address, &Length);
    Port = ntohs(Address.sin_port);
    Thread = CreateThread(NULL, 0, Serve, NULL, 0, NULL);

    Session = WinHttpOpen(L"LiberNT", WINHTTP_ACCESS_TYPE_NO_PROXY, NULL, NULL, WINHTTP_FLAG_ASYNC);
    ok(Session != NULL, "WinHttpOpen failed with %lu\n", GetLastError());
    WinHttpSetStatusCallback(Session, StatusCallback, WINHTTP_CALLBACK_FLAG_REQUEST_ERROR |
                             WINHTTP_CALLBACK_FLAG_GETPROXYFORURL_COMPLETE | WINHTTP_CALLBACK_FLAG_GETPROXYSETTINGS_COMPLETE, 0);

    TestHandles(Session);
    TestResolve(Session);
    ok(!RegCreateKeyExW(HKEY_CURRENT_USER, ConnectionsPath, 0, NULL, 0, KEY_READ | KEY_WRITE, NULL, &Key, NULL), "no key\n");
    TestSettings(Session, Key);
    TestNotification(Key);
    RegCloseKey(Key);

    WinHttpCloseHandle(Session);
    closesocket(Listener);
    WaitForSingleObject(Thread, INFINITE);
    CloseHandle(Thread);
    CloseHandle(Hanging);
    CloseHandle(Release);
    CloseHandle(Completed);
    CloseHandle(Changed);
    WSACleanup();
}
