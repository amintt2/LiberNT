/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for WinHttpAddRequestHeadersEx, WinHttpQueryHeadersEx, WinHttpReadDataEx and response trailers
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <stdio.h>
#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <winsock2.h>
#include <winhttp.h>

static DWORD (WINAPI *pAddHeaders)(HINTERNET, DWORD, ULONGLONG, ULONGLONG, DWORD, WINHTTP_EXTENDED_HEADER *);
static DWORD (WINAPI *pQueryHeaders)(HINTERNET, DWORD, ULONGLONG, UINT, DWORD *, WINHTTP_HEADER_NAME *, void *, DWORD *,
                                     WINHTTP_EXTENDED_HEADER **, DWORD *);
static DWORD (WINAPI *pReadData)(HINTERNET, void *, DWORD, DWORD *, ULONGLONG, DWORD, void *);

static SOCKET Listener;
static HANDLE FirstPartRead;
static char Requests[3][2048];

static const char FirstPart[] =
    "HTTP/1.1 200 OK\r\nX-One: first\r\nSet-Cookie: a=1; path=/\r\nSet-Cookie: b=2; path=/\r\n"
    "X-Big: 5000000000\r\nX-Latin: caf\xe9\r\nTransfer-Encoding: chunked\r\nTrailer: X-Sum\r\n\r\n5\r\nhello\r\n";
static const char SecondPart[] = "6\r\n world\r\n0\r\nX-Sum: 42\r\nX-Second: two\r\n\r\n";
static const char LastResponse[] = "HTTP/1.1 200 OK\r\nX-Last: yes\r\nContent-Length: 4\r\nConnection: close\r\n\r\nlast";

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
    SOCKET Client = accept(Listener, NULL, NULL);

    if (ReceiveRequest(Client, Requests[0], sizeof(Requests[0])))
    {
        send(Client, FirstPart, sizeof(FirstPart) - 1, 0);
        WaitForSingleObject(FirstPartRead, INFINITE);
        send(Client, SecondPart, sizeof(SecondPart) - 1, 0);
    }
    if (ReceiveRequest(Client, Requests[1], sizeof(Requests[1])))
        send(Client, LastResponse, sizeof(LastResponse) - 1, 0);
    shutdown(Client, SD_SEND);
    while (recv(Client, Requests[2], sizeof(Requests[2]), 0) > 0)
        ;
    closesocket(Client);
    return 0;
}

static void TestAdd(HINTERNET Session, HINTERNET Request)
{
    WINHTTP_EXTENDED_HEADER Wide[3], Narrow[1];
    WCHAR Buffer[64];
    DWORD Size, Error;

    Wide[0].pwszName = L"X-Wide";
    Wide[0].pwszValue = L"one: two";
    Wide[1].pwszName = L"X-Other";
    Wide[1].pwszValue = L"three";
    Error = pAddHeaders(Request, WINHTTP_ADDREQ_FLAG_ADD, WINHTTP_EXTENDED_HEADER_FLAG_UNICODE, 0, 2, Wide);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);

    Narrow[0].pszName = "X-Narrow";
    Narrow[0].pszValue = "four";
    Error = pAddHeaders(Request, WINHTTP_ADDREQ_FLAG_ADD, 0, 0, 1, Narrow);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);

    Error = pAddHeaders(Request, WINHTTP_ADDREQ_FLAG_ADD_IF_NEW, WINHTTP_EXTENDED_HEADER_FLAG_UNICODE, 0, 1, Wide);
    ok(Error == ERROR_WINHTTP_HEADER_ALREADY_EXISTS, "error %lu\n", Error);

    Wide[1].pwszValue = L"";
    Error = pAddHeaders(Request, WINHTTP_ADDREQ_FLAG_REPLACE, WINHTTP_EXTENDED_HEADER_FLAG_UNICODE, 0, 1, &Wide[1]);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
    Size = sizeof(Buffer);
    ok(!WinHttpQueryHeaders(Request, WINHTTP_QUERY_CUSTOM | WINHTTP_QUERY_FLAG_REQUEST_HEADERS, L"X-Other", Buffer, &Size,
                            WINHTTP_NO_HEADER_INDEX), "X-Other was not removed\n");
    ok(GetLastError() == ERROR_WINHTTP_HEADER_NOT_FOUND, "error %lu\n", GetLastError());

    Wide[2].pwszName = L"X-Split";
    Wide[2].pwszValue = L"a\r\nX-Injected: b";
    Error = pAddHeaders(Request, WINHTTP_ADDREQ_FLAG_ADD, WINHTTP_EXTENDED_HEADER_FLAG_UNICODE, 0, 1, &Wide[2]);
    ok(Error != ERROR_SUCCESS, "a value with a line break was accepted\n");

    Error = pAddHeaders(Session, WINHTTP_ADDREQ_FLAG_ADD, WINHTTP_EXTENDED_HEADER_FLAG_UNICODE, 0, 1, Wide);
    ok(Error == ERROR_WINHTTP_INCORRECT_HANDLE_TYPE, "error %lu\n", Error);
}

static void TestQueryRequest(HINTERNET Request)
{
    DECLSPEC_ALIGN(16) BYTE Buffer[2048];
    WINHTTP_EXTENDED_HEADER *Headers = NULL;
    WINHTTP_HEADER_NAME Name;
    DWORD Size = sizeof(Buffer), Count = 0, Error;

    Name.pwszName = L"x-wide";
    Error = pQueryHeaders(Request, WINHTTP_QUERY_CUSTOM | WINHTTP_QUERY_FLAG_REQUEST_HEADERS, 0, 0, NULL, &Name, Buffer,
                          &Size, &Headers, &Count);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
    ok(Count == 1, "%lu headers\n", Count);
    if (Error == ERROR_SUCCESS && Count == 1)
    {
        ok(!wcscmp(Headers[0].pwszName, L"X-Wide"), "name %s\n", wine_dbgstr_w(Headers[0].pwszName));
        ok(!wcscmp(Headers[0].pwszValue, L"one: two"), "value %s\n", wine_dbgstr_w(Headers[0].pwszValue));
    }
}

static void TestQueryResponse(HINTERNET Request)
{
    static const WCHAR *const Names[] =
        { L"X-One", L"Set-Cookie", L"Set-Cookie", L"X-Big", L"X-Latin", L"Transfer-Encoding", L"Trailer" };
    static const DWORD Refused[] =
    {
        WINHTTP_QUERY_VERSION, WINHTTP_QUERY_STATUS_CODE, WINHTTP_QUERY_STATUS_TEXT, WINHTTP_QUERY_RAW_HEADERS_CRLF,
        WINHTTP_QUERY_EX_ALL_HEADERS | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_QUERY_EX_ALL_HEADERS | WINHTTP_QUERY_FLAG_NUMBER64,
        WINHTTP_QUERY_EX_ALL_HEADERS | WINHTTP_QUERY_FLAG_SYSTEMTIME
    };
    DECLSPEC_ALIGN(16) BYTE Buffer[2048];
    WINHTTP_EXTENDED_HEADER *Headers;
    WINHTTP_HEADER_NAME Name;
    DWORD Size, Required, Count, Index, Error;
    ULONGLONG Number;
    char Narrow[32];

    for (Index = 0; Index < _countof(Refused); Index++)
    {
        Size = sizeof(Buffer);
        Error = pQueryHeaders(Request, Refused[Index], 0, 0, NULL, NULL, Buffer, &Size, &Headers, &Count);
        ok(Error == ERROR_INVALID_PARAMETER, "level 0x%lx: error %lu\n", Refused[Index], Error);
    }

    Required = 0;
    Error = pQueryHeaders(Request, WINHTTP_QUERY_EX_ALL_HEADERS, 0, 0, NULL, NULL, NULL, &Required, &Headers, &Count);
    ok(Error == ERROR_INSUFFICIENT_BUFFER, "error %lu\n", Error);
    ok(Required > 0 && Required <= sizeof(Buffer), "size %lu\n", Required);
    Size = min(Required, sizeof(Buffer));
    FillMemory(Buffer, sizeof(Buffer), 0xcc);
    Headers = NULL;
    Count = 0;
    Error = pQueryHeaders(Request, WINHTTP_QUERY_EX_ALL_HEADERS, 0, 0, NULL, NULL, Buffer, &Size, &Headers, &Count);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
    ok(Count == _countof(Names), "%lu headers\n", Count);
    ok(Required >= sizeof(Buffer) || Buffer[Required] == 0xcc, "the buffer was overrun\n");
    for (Index = 0; Error == ERROR_SUCCESS && Index < min(Count, _countof(Names)); Index++)
        ok(!wcscmp(Headers[Index].pwszName, Names[Index]), "header %lu: %s\n", Index, wine_dbgstr_w(Headers[Index].pwszName));

    Index = 1;
    Size = sizeof(Buffer);
    Error = pQueryHeaders(Request, WINHTTP_QUERY_SET_COOKIE, 0, 0, &Index, NULL, Buffer, &Size, &Headers, &Count);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
    ok(Index == 2, "index %lu\n", Index);
    if (Error == ERROR_SUCCESS)
        ok(!wcscmp(Headers[0].pwszValue, L"b=2; path=/"), "value %s\n", wine_dbgstr_w(Headers[0].pwszValue));
    Size = sizeof(Buffer);
    Error = pQueryHeaders(Request, WINHTTP_QUERY_SET_COOKIE, 0, 0, &Index, NULL, Buffer, &Size, &Headers, &Count);
    ok(Error == ERROR_WINHTTP_HEADER_NOT_FOUND, "error %lu\n", Error);

    Name.pszName = "X-Latin";
    Size = sizeof(Buffer);
    Error = pQueryHeaders(Request, WINHTTP_QUERY_CUSTOM | WINHTTP_QUERY_FLAG_WIRE_ENCODING, 0, 0, NULL, &Name, Buffer, &Size,
                          &Headers, &Count);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
    if (Error == ERROR_SUCCESS)
    {
        ok(!strcmp(Headers[0].pszName, "X-Latin"), "name %s\n", Headers[0].pszName);
        ok(!memcmp(Headers[0].pszValue, "caf", 3), "value %s\n", Headers[0].pszValue);
        if (GetACP() == 1252)
            ok(!strcmp(Headers[0].pszValue, "caf\xe9"), "value %s\n", Headers[0].pszValue);
    }

    Size = sizeof(Number);
    Number = 0;
    ok(WinHttpQueryHeaders(Request, WINHTTP_QUERY_CUSTOM | WINHTTP_QUERY_FLAG_NUMBER64, L"X-Big", &Number, &Size,
                           WINHTTP_NO_HEADER_INDEX), "error %lu\n", GetLastError());
    ok(Number == 5000000000ULL, "number %I64u\n", Number);
    ok(Size == sizeof(Number), "size %lu\n", Size);

    Size = sizeof(Narrow);
    ok(WinHttpQueryHeaders(Request, WINHTTP_QUERY_CUSTOM | WINHTTP_QUERY_FLAG_WIRE_ENCODING, L"X-One", Narrow, &Size,
                           WINHTTP_NO_HEADER_INDEX), "error %lu\n", GetLastError());
    ok(Size == 5 && !strcmp(Narrow, "first"), "size %lu, value %.5s\n", Size, Narrow);
}

static void TestRead(HINTERNET Request)
{
    DECLSPEC_ALIGN(16) BYTE Headers[512];
    WINHTTP_EXTENDED_HEADER *Trailers = NULL;
    char Buffer[64];
    WCHAR Value[16];
    DWORD Read = 1234, Size, Count = 0, Error;

    Error = pReadData(Request, Buffer, sizeof(Buffer), &Read, 0x80000000, 0, NULL);
    ok(Error == ERROR_INVALID_PARAMETER, "error %lu\n", Error);
    ok(Read == 0, "%lu bytes\n", Read);

    Error = pReadData(Request, Buffer, sizeof(Buffer), &Read, 0, 0, NULL);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
    ok(Read > 0 && Read <= 5 && !memcmp(Buffer, "hello", Read), "%lu bytes\n", Read);

    Size = sizeof(Value);
    ok(!WinHttpQueryHeaders(Request, WINHTTP_QUERY_CUSTOM | WINHTTP_QUERY_FLAG_TRAILERS, L"X-Sum", Value, &Size,
                            WINHTTP_NO_HEADER_INDEX), "the trailers are there before the end of the body\n");
    trace("trailers before the end: error %lu\n", GetLastError());
    SetEvent(FirstPartRead);

    Count = Read;
    Error = pReadData(Request, Buffer + Count, sizeof(Buffer) - Count, &Read, WINHTTP_READ_DATA_EX_FLAG_FILL_BUFFER, 0, NULL);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
    ok(Count + Read == 11 && !memcmp(Buffer, "hello world", 11), "%lu bytes\n", Count + Read);
    Error = pReadData(Request, Buffer, sizeof(Buffer), &Read, 0, 0, NULL);
    ok(Error == ERROR_SUCCESS && Read == 0, "error %lu, %lu bytes\n", Error, Read);

    Size = sizeof(Value);
    ok(WinHttpQueryHeaders(Request, WINHTTP_QUERY_CUSTOM | WINHTTP_QUERY_FLAG_TRAILERS, L"X-Sum", Value, &Size,
                           WINHTTP_NO_HEADER_INDEX), "error %lu\n", GetLastError());
    ok(Size == 2 * sizeof(WCHAR) && !wcsncmp(Value, L"42", 2), "size %lu\n", Size);
    Size = sizeof(Value);
    ok(!WinHttpQueryHeaders(Request, WINHTTP_QUERY_CUSTOM, L"X-Sum", Value, &Size, WINHTTP_NO_HEADER_INDEX),
       "the trailer is also a header\n");

    Size = sizeof(Headers);
    Count = 0;
    Error = pQueryHeaders(Request, WINHTTP_QUERY_EX_ALL_HEADERS | WINHTTP_QUERY_FLAG_TRAILERS, 0, 0, NULL, NULL, Headers, &Size,
                          &Trailers, &Count);
    ok(Error == ERROR_SUCCESS, "error %lu\n", Error);
    ok(Count == 2, "%lu trailers\n", Count);
    if (Error == ERROR_SUCCESS && Count == 2)
        ok(!wcscmp(Trailers[1].pwszName, L"X-Second") && !wcscmp(Trailers[1].pwszValue, L"two"), "trailer %s: %s\n",
           wine_dbgstr_w(Trailers[1].pwszName), wine_dbgstr_w(Trailers[1].pwszValue));
}

START_TEST(ExtendedHeaders)
{
    HMODULE Module = GetModuleHandleW(L"winhttp.dll");
    struct sockaddr_in Address = { AF_INET };
    HINTERNET Session, Connect, Request;
    DWORD Size, Count, Read, Error;
    int Length = sizeof(Address);
    char Buffer[16];
    HANDLE Thread;
    WSADATA Data;

    if (!Module)
        Module = LoadLibraryW(L"winhttp.dll");
    pAddHeaders = (void *)GetProcAddress(Module, "WinHttpAddRequestHeadersEx");
    pQueryHeaders = (void *)GetProcAddress(Module, "WinHttpQueryHeadersEx");
    pReadData = (void *)GetProcAddress(Module, "WinHttpReadDataEx");
    ok(pAddHeaders != NULL, "WinHttpAddRequestHeadersEx is not exported\n");
    ok(pQueryHeaders != NULL, "WinHttpQueryHeadersEx is not exported\n");
    ok(pReadData != NULL, "WinHttpReadDataEx is not exported\n");
    if (!pAddHeaders || !pQueryHeaders || !pReadData)
        return;

    ok(WSAStartup(MAKEWORD(2, 2), &Data) == 0, "WSAStartup failed\n");
    Listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ok(!bind(Listener, (struct sockaddr *)&Address, sizeof(Address)), "bind failed with %d\n", WSAGetLastError());
    ok(!listen(Listener, SOMAXCONN), "listen failed with %d\n", WSAGetLastError());
    getsockname(Listener, (struct sockaddr *)&Address, &Length);
    FirstPartRead = CreateEventW(NULL, FALSE, FALSE, NULL);
    Thread = CreateThread(NULL, 0, Serve, NULL, 0, NULL);

    Session = WinHttpOpen(L"LiberNT", WINHTTP_ACCESS_TYPE_NO_PROXY, NULL, NULL, 0);
    Connect = WinHttpConnect(Session, L"127.0.0.1", ntohs(Address.sin_port), 0);
    Request = WinHttpOpenRequest(Connect, NULL, L"/", NULL, NULL, NULL, 0);
    ok(Request != NULL, "WinHttpOpenRequest failed with %lu\n", GetLastError());
    TestAdd(Session, Request);
    TestQueryRequest(Request);

    Size = 0;
    Error = pQueryHeaders(Request, WINHTTP_QUERY_EX_ALL_HEADERS, 0, 0, NULL, NULL, NULL, &Size, NULL, &Count);
    ok(Error == ERROR_WINHTTP_INCORRECT_HANDLE_STATE, "error %lu\n", Error);
    Error = pReadData(Request, Buffer, sizeof(Buffer), &Read, 0, 0, NULL);
    ok(Error == ERROR_WINHTTP_INCORRECT_HANDLE_STATE, "error %lu\n", Error);

    ok(WinHttpSendRequest(Request, NULL, 0, NULL, 0, 0, 0), "error %lu\n", GetLastError());
    ok(WinHttpReceiveResponse(Request, NULL), "error %lu\n", GetLastError());
    ok(strstr(Requests[0], "\r\nX-Wide: one: two\r\n") != NULL, "X-Wide was not sent\n");
    ok(strstr(Requests[0], "\r\nX-Narrow: four\r\n") != NULL, "X-Narrow was not sent\n");
    ok(strstr(Requests[0], "X-Injected") == NULL, "X-Injected was sent\n");
    TestQueryResponse(Request);
    TestRead(Request);
    WinHttpCloseHandle(Request);

    Request = WinHttpOpenRequest(Connect, NULL, L"/again", NULL, NULL, NULL, 0);
    ok(WinHttpSendRequest(Request, NULL, 0, NULL, 0, 0, 0), "error %lu\n", GetLastError());
    ok(WinHttpReceiveResponse(Request, NULL), "error %lu\n", GetLastError());
    Error = pReadData(Request, Buffer, sizeof(Buffer), &Read, WINHTTP_READ_DATA_EX_FLAG_FILL_BUFFER, 0, NULL);
    ok(Error == ERROR_SUCCESS && Read == 4 && !memcmp(Buffer, "last", 4), "error %lu, %lu bytes\n", Error, Read);
    WinHttpCloseHandle(Request);
    WinHttpCloseHandle(Connect);
    WinHttpCloseHandle(Session);

    WaitForSingleObject(Thread, INFINITE);
    ok(strstr(Requests[1], "GET /again ") == Requests[1], "the connection was not used again after the trailers\n");
    CloseHandle(Thread);
    CloseHandle(FirstPartRead);
    closesocket(Listener);
    WSACleanup();
}
