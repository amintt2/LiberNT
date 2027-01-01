/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for WINHTTP_OPTION_PROXY, proxy lists, bypass lists and refused tunnels
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <stdio.h>
#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <winsock2.h>
#include <winhttp.h>

#define MAX_REQUESTS 16

static SOCKET Listener;
static char Requests[MAX_REQUESTS][2048];
static LONG RequestCount;
static USHORT Port, DeadPort;

static BOOL ReceiveRequest(SOCKET Client, char *Buffer, int Size)
{
    int Received = 0, Result;

    do
    {
        Result = recv(Client, Buffer + Received, Size - 1 - Received, 0);
        if (Result <= 0)
            return FALSE;
        Received += Result;
        Buffer[Received] = 0;
    } while (!strstr(Buffer, "\r\n\r\n"));
    return TRUE;
}

static DWORD WINAPI Serve(void *Context)
{
    static const char Challenge[] = "HTTP/1.1 407 Proxy Authentication Required\r\nProxy-Authenticate: Basic realm=\"test\"\r\n"
                                    "Content-Length: 4\r\nConnection: close\r\n\r\nauth";
    static const char Refused[] = "HTTP/1.1 403 Forbidden\r\nContent-Length: 6\r\nConnection: close\r\n\r\ndenied";
    static const char Success[] = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok";
    char Rest[64], Moved[160], *Request;
    const char *Response;
    SOCKET Client;

    sprintf(Moved, "HTTP/1.1 302 Found\r\nLocation: http://127.0.0.1:%u/final\r\nContent-Length: 0\r\n"
            "Connection: close\r\n\r\n", Port);
    while ((Client = accept(Listener, NULL, NULL)) != INVALID_SOCKET)
    {
        Request = Requests[RequestCount % MAX_REQUESTS];
        if (ReceiveRequest(Client, Request, sizeof(Requests[0])))
        {
            RequestCount++;
            if (!strncmp(Request, "GET http://redirect.test/", 25))
                Response = strstr(Request, "\r\nProxy-Authorization:") ? Moved : Challenge;
            else if (strncmp(Request, "CONNECT ", 8))
                Response = Success;
            else if (!strncmp(Request, "CONNECT auth.test", 17) && !strstr(Request, "\r\nProxy-Authorization:"))
                Response = Challenge;
            else
                Response = Refused;
            send(Client, Response, strlen(Response), 0);
            shutdown(Client, SD_SEND);
            while (recv(Client, Rest, sizeof(Rest), 0) > 0)
                ;
        }
        closesocket(Client);
    }
    return 0;
}

static BOOL SetProxy(HINTERNET Handle, PCWSTR Format, PCWSTR Bypass, BOOL DeadFirst)
{
    WINHTTP_PROXY_INFO Info = { WINHTTP_ACCESS_TYPE_NAMED_PROXY };
    WCHAR List[128];

    swprintf(List, _countof(List), Format, DeadFirst ? DeadPort : Port, DeadFirst ? Port : DeadPort);
    Info.lpszProxy = List;
    Info.lpszProxyBypass = (PWSTR)Bypass;
    return WinHttpSetOption(Handle, WINHTTP_OPTION_PROXY, &Info, sizeof(Info));
}

static DWORD Send(HINTERNET Request, DWORD *Status)
{
    DWORD Size = sizeof(*Status);

    *Status = 0;
    if (!WinHttpSendRequest(Request, NULL, 0, NULL, 0, 0, 0) || !WinHttpReceiveResponse(Request, NULL))
        return GetLastError();
    if (!WinHttpQueryHeaders(Request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, Status, &Size, NULL))
        return GetLastError();
    return ERROR_SUCCESS;
}

static void TestRoute(HINTERNET Session, PCWSTR Host, USHORT HostPort, PCWSTR Proxy, PCWSTR Bypass, BOOL DeadFirst,
                      PCSTR Expected)
{
    HINTERNET Connect = WinHttpConnect(Session, Host, HostPort, 0);
    HINTERNET Request = WinHttpOpenRequest(Connect, NULL, L"/path", NULL, NULL, NULL, 0);
    LONG First = RequestCount;
    DWORD Status, Error;

    ok(Request != NULL, "WinHttpOpenRequest failed with %lu\n", GetLastError());
    if (Proxy)
        ok(SetProxy(Request, Proxy, Bypass, DeadFirst), "%s: error %lu\n", wine_dbgstr_w(Proxy), GetLastError());
    Error = Send(Request, &Status);
    ok(Error == ERROR_SUCCESS, "%s: error %lu\n", wine_dbgstr_w(Proxy), Error);
    ok(Status == 200, "%s: status %lu\n", wine_dbgstr_w(Proxy), Status);
    ok(RequestCount == First + 1, "%s: %ld requests\n", wine_dbgstr_w(Proxy), RequestCount - First);
    if (RequestCount > First)
        ok(!strncmp(Requests[First % MAX_REQUESTS], Expected, strlen(Expected)), "%s: request %s\n", wine_dbgstr_w(Proxy),
           Requests[First % MAX_REQUESTS]);
    WinHttpCloseHandle(Request);
    WinHttpCloseHandle(Connect);
}

static void TestOption(HINTERNET Session)
{
    WINHTTP_PROXY_INFO Info = { WINHTTP_ACCESS_TYPE_NAMED_PROXY };
    HINTERNET Connect, Request;
    DWORD Size;

    SetLastError(ERROR_SUCCESS);
    ok(!WinHttpSetOption(Session, WINHTTP_OPTION_PROXY, &Info, sizeof(Info)), "a named proxy without a name was accepted\n");
    ok(GetLastError() == ERROR_INVALID_PARAMETER, "error %lu\n", GetLastError());
    SetLastError(ERROR_SUCCESS);
    ok(!WinHttpSetOption(Session, WINHTTP_OPTION_PROXY, &Info, sizeof(Info) - 1), "a short structure was accepted\n");
    ok(GetLastError() == ERROR_INSUFFICIENT_BUFFER, "error %lu\n", GetLastError());

    ok(SetProxy(Session, L"session.test:%u", L"*.local", FALSE), "error %lu\n", GetLastError());
    Connect = WinHttpConnect(Session, L"origin.test", 80, 0);
    Request = WinHttpOpenRequest(Connect, NULL, L"/", NULL, NULL, NULL, 0);
    Info.lpszProxy = L"request.test";
    Info.lpszProxyBypass = NULL;
    ok(WinHttpSetOption(Request, WINHTTP_OPTION_PROXY, &Info, sizeof(Info)), "error %lu\n", GetLastError());

    memset(&Info, 0, sizeof(Info));
    Size = sizeof(Info);
    ok(WinHttpQueryOption(Request, WINHTTP_OPTION_PROXY, &Info, &Size), "error %lu\n", GetLastError());
    ok(Info.dwAccessType == WINHTTP_ACCESS_TYPE_NAMED_PROXY, "access type %lu\n", Info.dwAccessType);
    ok(Info.lpszProxy && !wcscmp(Info.lpszProxy, L"request.test"), "proxy %s\n", wine_dbgstr_w(Info.lpszProxy));
    GlobalFree(Info.lpszProxy);
    GlobalFree(Info.lpszProxyBypass);

    memset(&Info, 0, sizeof(Info));
    Size = sizeof(Info);
    ok(WinHttpQueryOption(Session, WINHTTP_OPTION_PROXY, &Info, &Size), "error %lu\n", GetLastError());
    ok(Info.dwAccessType == WINHTTP_ACCESS_TYPE_NAMED_PROXY, "access type %lu\n", Info.dwAccessType);
    ok(Info.lpszProxy && !wcsncmp(Info.lpszProxy, L"session.test:", 13), "proxy %s\n", wine_dbgstr_w(Info.lpszProxy));
    ok(Info.lpszProxyBypass && !wcscmp(Info.lpszProxyBypass, L"*.local"), "bypass %s\n", wine_dbgstr_w(Info.lpszProxyBypass));
    GlobalFree(Info.lpszProxy);
    GlobalFree(Info.lpszProxyBypass);

    memset(&Info, 0, sizeof(Info));
    Info.dwAccessType = WINHTTP_ACCESS_TYPE_NO_PROXY;
    ok(WinHttpSetOption(Session, WINHTTP_OPTION_PROXY, &Info, sizeof(Info)), "error %lu\n", GetLastError());
    WinHttpCloseHandle(Request);
    WinHttpCloseHandle(Connect);
}

static void TestTunnel(HINTERNET Session)
{
    HINTERNET Connect = WinHttpConnect(Session, L"auth.test", INTERNET_DEFAULT_PORT, 0), Request;
    BOOL Receive = TRUE, FromProxy = FALSE;
    LONG First = RequestCount, Index;
    DWORD Status, Error, Read, Size;
    char Buffer[16];

    Request = WinHttpOpenRequest(Connect, NULL, L"/secret-path", NULL, NULL, NULL, WINHTTP_FLAG_SECURE);
    ok(SetProxy(Request, L"127.0.0.1:%u", NULL, FALSE), "error %lu\n", GetLastError());
    ok(WinHttpSetCredentials(Request, WINHTTP_AUTH_TARGET_PROXY, WINHTTP_AUTH_SCHEME_BASIC, L"user", L"pass", NULL), "error %lu\n",
       GetLastError());
    ok(WinHttpAddRequestHeaders(Request, L"Authorization: Bearer token\r\nX-Secret: value\r\nCookie: a=b", -1,
                                WINHTTP_ADDREQ_FLAG_ADD), "error %lu\n", GetLastError());
    Error = Send(Request, &Status);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
    ok(Status == 403, "status %lu\n", Status);
    ok(RequestCount == First + 2, "%ld requests\n", RequestCount - First);
    for (Index = First; Index < RequestCount; Index++)
    {
        PCSTR Text = Requests[Index % MAX_REQUESTS];

        ok(!strncmp(Text, "CONNECT auth.test:443 HTTP/1.1\r\n", 32), "request %s\n", Text);
        ok(!strstr(Text, "\r\nAuthorization:") && !strstr(Text, "X-Secret") && !strstr(Text, "Cookie") && !strstr(Text, "secret-path"),
           "the proxy received %s\n", Text);
    }
    if (RequestCount == First + 2)
        ok(strstr(Requests[(First + 1) % MAX_REQUESTS], "\r\nProxy-Authorization: Basic dXNlcjpwYXNz\r\n") != NULL, "request %s\n",
           Requests[(First + 1) % MAX_REQUESTS]);
    Read = 1;
    ok(WinHttpReadData(Request, Buffer, sizeof(Buffer), &Read), "error %lu\n", GetLastError());
    ok(Read == 0, "%lu bytes\n", Read);
    WinHttpCloseHandle(Request);

    Request = WinHttpOpenRequest(Connect, NULL, L"/", NULL, NULL, NULL, WINHTTP_FLAG_SECURE);
    ok(SetProxy(Request, L"127.0.0.1:%u", NULL, FALSE), "error %lu\n", GetLastError());
    ok(WinHttpSetOption(Request, WINHTTP_OPTION_RECEIVE_PROXY_CONNECT_RESPONSE, &Receive, sizeof(Receive)), "error %lu\n",
       GetLastError());
    Error = Send(Request, &Status);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
    ok(Status == 407, "status %lu\n", Status);
    Size = sizeof(FromProxy);
    ok(WinHttpQueryOption(Request, WINHTTP_OPTION_IS_PROXY_CONNECT_RESPONSE, &FromProxy, &Size), "error %lu\n", GetLastError());
    ok(FromProxy, "the response does not come from the proxy\n");
    Read = 0;
    ok(WinHttpReadData(Request, Buffer, sizeof(Buffer), &Read), "error %lu\n", GetLastError());
    ok(Read == 4 && !memcmp(Buffer, "auth", 4), "%lu bytes\n", Read);
    WinHttpCloseHandle(Request);
    WinHttpCloseHandle(Connect);
}

static void TestDirectCredentials(HINTERNET Session)
{
    HINTERNET Connect = WinHttpConnect(Session, L"redirect.test", 80, 0), Request;
    LONG First = RequestCount;
    DWORD Status, Error;
    PCSTR Text;

    Request = WinHttpOpenRequest(Connect, NULL, L"/start", NULL, NULL, NULL, 0);
    ok(SetProxy(Request, L"127.0.0.1:%u", L"127.0.0.1", FALSE), "error %lu\n", GetLastError());
    ok(WinHttpSetCredentials(Request, WINHTTP_AUTH_TARGET_PROXY, WINHTTP_AUTH_SCHEME_BASIC, L"user", L"pass", NULL), "error %lu\n",
       GetLastError());
    Error = Send(Request, &Status);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
    ok(Status == 200, "status %lu\n", Status);
    ok(RequestCount == First + 3, "%ld requests\n", RequestCount - First);
    if (RequestCount == First + 3)
    {
        Text = Requests[(First + 1) % MAX_REQUESTS];
        ok(strstr(Text, "\r\nProxy-Authorization: Basic dXNlcjpwYXNz\r\n") != NULL, "the proxy received %s\n", Text);
        Text = Requests[(First + 2) % MAX_REQUESTS];
        ok(!strncmp(Text, "GET /final HTTP/1.1\r\n", 21), "request %s\n", Text);
        ok(!strstr(Text, "Proxy-Authorization"), "the server received %s\n", Text);
    }
    WinHttpCloseHandle(Request);
    WinHttpCloseHandle(Connect);

    First = RequestCount;
    Connect = WinHttpConnect(Session, L"127.0.0.1", Port, 0);
    Request = WinHttpOpenRequest(Connect, NULL, L"/direct", NULL, NULL, NULL, 0);
    ok(WinHttpAddRequestHeaders(Request, L"Proxy-Authorization: Basic dXNlcjpwYXNz\r\nX-Other: kept", -1,
                                WINHTTP_ADDREQ_FLAG_ADD), "error %lu\n", GetLastError());
    Error = Send(Request, &Status);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
    ok(RequestCount == First + 1, "%ld requests\n", RequestCount - First);
    if (RequestCount == First + 1)
    {
        Text = Requests[First % MAX_REQUESTS];
        ok(!strstr(Text, "Proxy-Authorization") && strstr(Text, "\r\nX-Other: kept\r\n"), "the server received %s\n", Text);
    }
    WinHttpCloseHandle(Request);
    WinHttpCloseHandle(Connect);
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

START_TEST(ProxyOption)
{
    static const char Absolute[] = "GET http://origin.test/path HTTP/1.1\r\n", Direct[] = "GET /path HTTP/1.1\r\n";
    HINTERNET Session;
    HANDLE Thread;
    SOCKET Dead;
    WSADATA Data;

    ok(WSAStartup(MAKEWORD(2, 2), &Data) == 0, "WSAStartup failed\n");
    Listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Port = Bind(Listener);
    ok(!listen(Listener, SOMAXCONN), "listen failed with %d\n", WSAGetLastError());
    Dead = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    DeadPort = Bind(Dead);
    Thread = CreateThread(NULL, 0, Serve, NULL, 0, NULL);

    Session = WinHttpOpen(L"LiberNT", WINHTTP_ACCESS_TYPE_NO_PROXY, NULL, NULL, 0);
    ok(Session != NULL, "WinHttpOpen failed with %lu\n", GetLastError());

    TestOption(Session);
    TestRoute(Session, L"origin.test", 80, L"127.0.0.1:%u", NULL, FALSE, Absolute);
    TestRoute(Session, L"origin.test", 80, L"http://127.0.0.1:%u", NULL, FALSE, Absolute);
    TestRoute(Session, L"origin.test", 80, L"http=127.0.0.1:%u;https=127.0.0.1:%u", NULL, FALSE, Absolute);
    TestRoute(Session, L"origin.test", 80, L"https=127.0.0.1:%u http=127.0.0.1:%u", NULL, TRUE, Absolute);
    TestRoute(Session, L"origin.test", 80, L"127.0.0.1:%u;127.0.0.1:%u", NULL, TRUE, Absolute);
    TestRoute(Session, L"127.0.0.1", Port, L"proxy.test:%u", L"other.test;127.0.*", FALSE, Direct);
    TestRoute(Session, L"localhost", Port, L"proxy.test:%u", L"<local>", FALSE, Direct);
    TestRoute(Session, L"127.0.0.1", Port, NULL, NULL, FALSE, Direct);
    ok(SetProxy(Session, L"127.0.0.1:%u", L"127.0.0.1", FALSE), "error %lu\n", GetLastError());
    TestRoute(Session, L"origin.test", 80, NULL, NULL, FALSE, Absolute);
    TestRoute(Session, L"127.0.0.1", Port, NULL, NULL, FALSE, Direct);
    TestTunnel(Session);
    TestDirectCredentials(Session);

    WinHttpCloseHandle(Session);
    closesocket(Listener);
    WaitForSingleObject(Thread, INFINITE);
    CloseHandle(Thread);
    closesocket(Dead);
    WSACleanup();
}
