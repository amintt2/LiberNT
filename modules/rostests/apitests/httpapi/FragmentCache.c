/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the HTTP Server API fragment cache
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <windef.h>
#include <winbase.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <http.h>

#include <wine/test.h>

#define PORT 59871
#define BASE L"http://127.0.0.1:59871/frag/"

static ULONG add_text(HANDLE queue, const WCHAR *url, const char *text, HTTP_CACHE_POLICY_TYPE type, ULONG seconds)
{
    HTTP_CACHE_POLICY policy = { type, seconds };
    HTTP_DATA_CHUNK chunk;

    memset(&chunk, 0, sizeof(chunk));
    chunk.DataChunkType = HttpDataChunkFromMemory;
    chunk.FromMemory.pBuffer = (void *)text;
    chunk.FromMemory.BufferLength = strlen(text);
    return HttpAddFragmentToCache(queue, url, &chunk, &policy, NULL);
}

static void check_text_(int line, HANDLE queue, const WCHAR *url, const char *expected)
{
    char buffer[64] = "";
    ULONG ret, size = 0xdead;

    ret = HttpReadFragmentFromCache(queue, url, NULL, buffer, sizeof(buffer), &size, NULL);
    if (!expected)
    {
        ok_(__FILE__, line)(ret != NO_ERROR, "%ls is still cached\n", url);
        return;
    }
    ok_(__FILE__, line)(ret == NO_ERROR, "%ls: got %lu\n", url, ret);
    ok_(__FILE__, line)(size == strlen(expected) && !memcmp(buffer, expected, size),
                        "%ls: got %lu bytes, %.*s\n", url, size, (int)min(size, sizeof(buffer)), buffer);
}
#define check_text(queue, url, expected) check_text_(__LINE__, queue, url, expected)

static void test_parameters(HANDLE queue)
{
    HTTP_CACHE_POLICY policy = { HttpCachePolicyUserInvalidates, 0 };
    HTTP_DATA_CHUNK chunk;
    char buffer[8];
    ULONG ret, size;

    memset(&chunk, 0, sizeof(chunk));
    chunk.DataChunkType = HttpDataChunkFromMemory;
    chunk.FromMemory.pBuffer = buffer;
    chunk.FromMemory.BufferLength = sizeof(buffer);

    ret = HttpAddFragmentToCache(queue, NULL, &chunk, &policy, NULL);
    ok(ret == ERROR_INVALID_PARAMETER, "got %lu\n", ret);
    ret = HttpAddFragmentToCache(queue, BASE L"a", NULL, &policy, NULL);
    ok(ret == ERROR_INVALID_PARAMETER, "got %lu\n", ret);
    ret = HttpAddFragmentToCache(queue, BASE L"a", &chunk, NULL, NULL);
    ok(ret == ERROR_INVALID_PARAMETER, "got %lu\n", ret);
    ret = HttpReadFragmentFromCache(queue, NULL, NULL, buffer, sizeof(buffer), &size, NULL);
    ok(ret == ERROR_INVALID_PARAMETER, "got %lu\n", ret);
    ret = HttpReadFragmentFromCache(queue, BASE L"a", NULL, buffer, sizeof(buffer), NULL, NULL);
    ok(ret == ERROR_INVALID_PARAMETER, "got %lu\n", ret);
    ret = HttpFlushResponseCache(queue, NULL, 0, NULL);
    ok(ret == ERROR_INVALID_PARAMETER, "got %lu\n", ret);

    ret = add_text(queue, L"http://127.0.0.1:59871/other/a", "x", HttpCachePolicyUserInvalidates, 0);
    ok(ret != NO_ERROR, "a name outside the registered URLs was cached\n");
}

static void test_add_read_flush(HANDLE queue, HANDLE other)
{
    HTTP_BYTE_RANGE range;
    char buffer[16];
    ULONG ret, size;

    ret = add_text(queue, BASE L"one", "0123456789", HttpCachePolicyUserInvalidates, 0);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    check_text(queue, BASE L"one", "0123456789");
    check_text(queue, BASE L"on", NULL);
    check_text(other, BASE L"one", NULL);

    size = 0;
    memset(buffer, '#', sizeof(buffer));
    ret = HttpReadFragmentFromCache(queue, BASE L"one", NULL, buffer, 4, &size, NULL);
    ok(ret == ERROR_MORE_DATA, "got %lu\n", ret);
    ok(size == 10, "got size %lu\n", size);
    ok(buffer[4] == '#' && buffer[9] == '#', "the buffer was written past its end\n");

    range.StartingOffset.QuadPart = 3;
    range.Length.QuadPart = 4;
    size = 0;
    ret = HttpReadFragmentFromCache(queue, BASE L"one", &range, buffer, sizeof(buffer), &size, NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ok(size == 4 && !memcmp(buffer, "3456", 4), "got %lu bytes\n", size);

    range.Length.QuadPart = HTTP_BYTE_RANGE_TO_EOF;
    ret = HttpReadFragmentFromCache(queue, BASE L"one", &range, buffer, sizeof(buffer), &size, NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ok(size == 7 && !memcmp(buffer, "3456789", 7), "got %lu bytes\n", size);

    ret = add_text(queue, BASE L"one", "new", HttpCachePolicyTimeToLive, 3600);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    check_text(queue, BASE L"one", "new");

    ret = add_text(queue, BASE L"expired", "old", HttpCachePolicyTimeToLive, 0);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    check_text(queue, BASE L"expired", NULL);

    ret = add_text(queue, BASE L"dir", "dir", HttpCachePolicyUserInvalidates, 0);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ret = add_text(queue, BASE L"dir/sub", "sub", HttpCachePolicyUserInvalidates, 0);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ret = add_text(queue, BASE L"directory", "similar", HttpCachePolicyUserInvalidates, 0);
    ok(ret == NO_ERROR, "got %lu\n", ret);

    ret = HttpFlushResponseCache(queue, BASE L"dir", 0, NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    check_text(queue, BASE L"dir", NULL);
    check_text(queue, BASE L"dir/sub", "sub");

    ret = HttpFlushResponseCache(queue, BASE L"dir", HTTP_FLUSH_RESPONSE_FLAG_RECURSIVE, NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    check_text(queue, BASE L"dir/sub", NULL);
    check_text(queue, BASE L"directory", "similar");
    check_text(queue, BASE L"one", "new");
}

static void test_file_fragment(HANDLE queue)
{
    HTTP_CACHE_POLICY policy = { HttpCachePolicyUserInvalidates, 0 };
    WCHAR path[MAX_PATH], name[MAX_PATH];
    HTTP_DATA_CHUNK chunk;
    HANDLE file;
    DWORD written;
    ULONG ret;

    GetTempPathW(MAX_PATH, path);
    GetTempFileNameW(path, L"frg", 0, name);
    file = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, NULL);
    ok(file != INVALID_HANDLE_VALUE, "CreateFileW failed, error %lu\n", GetLastError());
    if (file == INVALID_HANDLE_VALUE)
        return;
    WriteFile(file, "file contents", 13, &written, NULL);

    memset(&chunk, 0, sizeof(chunk));
    chunk.DataChunkType = HttpDataChunkFromFileHandle;
    chunk.FromFileHandle.FileHandle = file;
    chunk.FromFileHandle.ByteRange.StartingOffset.QuadPart = 5;
    chunk.FromFileHandle.ByteRange.Length.QuadPart = HTTP_BYTE_RANGE_TO_EOF;
    ret = HttpAddFragmentToCache(queue, BASE L"file", &chunk, &policy, NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    CloseHandle(file);
    check_text(queue, BASE L"file", "contents");
}

static void test_response(HANDLE queue)
{
    static const char request_text[] =
        "GET /frag/page HTTP/1.1\r\nHost: 127.0.0.1:59871\r\nConnection: close\r\n\r\n";
    char DECLSPEC_ALIGN(8) request_buffer[4096];
    HTTP_REQUEST *request = (HTTP_REQUEST *)request_buffer;
    struct sockaddr_in address;
    HTTP_DATA_CHUNK chunks[3];
    HTTP_RESPONSE response;
    char reply[2048], *body;
    DWORD timeout = 5000;
    int received, length = 0;
    SOCKET client;
    ULONG ret;

    ret = add_text(queue, BASE L"head", "<head>", HttpCachePolicyUserInvalidates, 0);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ret = add_text(queue, BASE L"tail", "xx<tail>yy", HttpCachePolicyUserInvalidates, 0);
    ok(ret == NO_ERROR, "got %lu\n", ret);

    client = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, (char *)&timeout, sizeof(timeout));
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(PORT);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ret = connect(client, (struct sockaddr *)&address, sizeof(address));
    ok(!ret, "connect failed, error %d\n", WSAGetLastError());
    if (ret)
    {
        closesocket(client);
        return;
    }
    send(client, request_text, sizeof(request_text) - 1, 0);

    ret = HttpReceiveHttpRequest(queue, HTTP_NULL_ID, 0, request, sizeof(request_buffer), NULL, NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);

    memset(chunks, 0, sizeof(chunks));
    chunks[0].DataChunkType = HttpDataChunkFromFragmentCache;
    chunks[0].FromFragmentCache.pFragmentName = BASE L"missing";
    chunks[0].FromFragmentCache.FragmentNameLength = wcslen(BASE L"missing") * sizeof(WCHAR);
    memset(&response, 0, sizeof(response));
    response.s.StatusCode = 200;
    response.s.pReason = "OK";
    response.s.ReasonLength = 2;
    response.s.EntityChunkCount = 1;
    response.s.pEntityChunks = chunks;
    ret = HttpSendHttpResponse(queue, request->s.RequestId, 0, &response, NULL, NULL, NULL, 0, NULL, NULL);
    ok(ret != NO_ERROR, "a response with a missing fragment was sent\n");

    chunks[0].FromFragmentCache.pFragmentName = BASE L"head";
    chunks[0].FromFragmentCache.FragmentNameLength = wcslen(BASE L"head") * sizeof(WCHAR);
    chunks[1].DataChunkType = HttpDataChunkFromMemory;
    chunks[1].FromMemory.pBuffer = (void *)"middle";
    chunks[1].FromMemory.BufferLength = 6;
    chunks[2].DataChunkType = HttpDataChunkFromFragmentCacheEx;
    chunks[2].FromFragmentCacheEx.pFragmentName = BASE L"tail";
    chunks[2].FromFragmentCacheEx.ByteRange.StartingOffset.QuadPart = 2;
    chunks[2].FromFragmentCacheEx.ByteRange.Length.QuadPart = 6;
    response.s.EntityChunkCount = 3;
    ret = HttpSendHttpResponse(queue, request->s.RequestId, 0, &response, NULL, NULL, NULL, 0, NULL, NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);

    while (length < (int)sizeof(reply) - 1 &&
           (received = recv(client, reply + length, sizeof(reply) - 1 - length, 0)) > 0)
        length += received;
    reply[length] = 0;
    closesocket(client);

    ok(strstr(reply, "\r\nContent-Length: 18\r\n") != NULL, "got %s\n", reply);
    body = strstr(reply, "\r\n\r\n");
    ok(body && !strcmp(body + 4, "<head>middle<tail>"), "got %s\n", reply);
}

START_TEST(FragmentCache)
{
    HTTPAPI_VERSION version = HTTPAPI_VERSION_1;
    HANDLE queue, other;
    WSADATA data;
    ULONG ret;

    WSAStartup(MAKEWORD(2, 2), &data);
    ret = HttpInitialize(version, HTTP_INITIALIZE_SERVER, NULL);
    ok(ret == NO_ERROR, "HttpInitialize returned %lu\n", ret);
    if (ret)
        return;
    ret = HttpCreateHttpHandle(&queue, 0);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ret = HttpCreateHttpHandle(&other, 0);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ret = HttpAddUrl(queue, BASE, NULL);
    ok(ret == NO_ERROR, "HttpAddUrl returned %lu\n", ret);
    if (!ret)
    {
        test_parameters(queue);
        test_add_read_flush(queue, other);
        test_file_fragment(queue);
        test_response(queue);
    }
    CloseHandle(other);
    CloseHandle(queue);
    HttpTerminate(HTTP_INITIALIZE_SERVER, NULL);
    WSACleanup();
}
