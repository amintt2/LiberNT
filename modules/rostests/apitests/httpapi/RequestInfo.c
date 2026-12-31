/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for HttpPrepareUrl, HttpFindUrlGroupId, HttpDeclarePush and HttpReceiveClientCertificate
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

#define PORT 59874
#define BASE L"http://127.0.0.1:59874/"

static void test_prepare_url(void)
{
    static const WCHAR *const invalid[] =
    {
        L"", L"example.com", L"ftp://example.com/", L"http://", L"http://example.com:0/",
        L"http://example.com:70000/", L"http://example.com:x/",
    };
    WCHAR *url;
    ULONG ret, i;

    ret = HttpPrepareUrl(NULL, 0, NULL, &url);
    ok(ret == ERROR_INVALID_PARAMETER, "got %lu\n", ret);
    ret = HttpPrepareUrl(NULL, 1, L"http://example.com:80/", &url);
    ok(ret == ERROR_INVALID_PARAMETER, "got %lu\n", ret);
    ret = HttpPrepareUrl((void *)1, 0, L"http://example.com:80/", &url);
    ok(ret == ERROR_INVALID_PARAMETER, "got %lu\n", ret);
    for (i = 0; i < ARRAYSIZE(invalid); i++)
    {
        ret = HttpPrepareUrl(NULL, 0, invalid[i], &url);
        ok(ret != NO_ERROR, "%ls was accepted\n", invalid[i]);
    }

    url = NULL;
    ret = HttpPrepareUrl(NULL, 0, L"http://example.com:8080/path/", &url);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ok(url && !wcscmp(url, L"http://example.com:8080/path/"), "got %ls\n", url ? url : L"(null)");
    HeapFree(GetProcessHeap(), 0, url);

    url = NULL;
    ret = HttpPrepareUrl(NULL, 0, L"HTTP://b\x00fc" L"cher.example:80/", &url);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ok(url && !wcsncmp(url, L"http://", 7), "got %ls\n", url ? url : L"(null)");
    HeapFree(GetProcessHeap(), 0, url);
}

static void test_find_group(HANDLE queue, HANDLE other, HTTP_URL_GROUP_ID first, HTTP_URL_GROUP_ID second)
{
    HTTP_URL_GROUP_ID id;
    ULONG ret;

    id = 0;
    ret = HttpFindUrlGroupId(BASE L"first/", queue, &id);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ok(id == first, "got %I64x\n", id);
    ret = HttpFindUrlGroupId(BASE L"first/second/", queue, &id);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ok(id == second, "got %I64x\n", id);
    ret = HttpFindUrlGroupId(BASE L"third/", queue, &id);
    ok(ret != NO_ERROR, "an unknown URL was found\n");
    ret = HttpFindUrlGroupId(BASE L"first/", other, &id);
    ok(ret != NO_ERROR, "the URL of another queue was found\n");
}

static void check_group(HANDLE queue, const WCHAR *url, HTTP_URL_GROUP_ID expected)
{
    HTTP_URL_GROUP_ID id = 0;
    ULONG ret;

    ret = HttpFindUrlGroupId(url, queue, &id);
    if (expected)
        ok(ret == NO_ERROR, "%ls: got %lu\n", url, ret);
    else
        ok(ret != NO_ERROR, "%ls was found\n", url);
    ok(id == expected, "%ls: got %I64x, expected %I64x\n", url, id, expected);
}

/* The lookup follows the delivery: the strong wildcard, then the named host, then the weak wildcard */
static void test_find_wildcard_group(HTTP_SERVER_SESSION_ID session, HANDLE queue)
{
    static const WCHAR *const urls[] =
    {
        L"http://+:59874/strong/", L"http://localhost:59874/", L"http://*:59874/", L"http://*:59874/weak/long/",
        L"http://localhost:59874/strong/longer/",
    };
    HTTP_URL_GROUP_ID groups[ARRAYSIZE(urls)];
    HTTP_BINDING_INFO binding;
    ULONG ret, i;

    binding.Flags.Present = 1;
    binding.RequestQueueHandle = queue;
    for (i = 0; i < ARRAYSIZE(urls); i++)
    {
        groups[i] = 0;
        ret = HttpCreateUrlGroup(session, &groups[i], 0);
        ok(ret == NO_ERROR, "got %lu\n", ret);
        ret = HttpSetUrlGroupProperty(groups[i], HttpServerBindingProperty, &binding, sizeof(binding));
        ok(ret == NO_ERROR, "got %lu\n", ret);
        ret = HttpAddUrlToUrlGroup(groups[i], urls[i], 0, 0);
        ok(ret == NO_ERROR, "%ls: got %lu\n", urls[i], ret);
    }

    check_group(queue, L"http://localhost:59874/strong/a", groups[0]);
    check_group(queue, L"http://localhost:59874/strong/longer/a", groups[0]);
    check_group(queue, L"http://other.example:59874/strong/", groups[0]);
    check_group(queue, L"http://LOCALHOST:59874/weak/long/a?b=/strong/", groups[1]);
    check_group(queue, L"http://other.example:59874/weak/long/a", groups[3]);
    check_group(queue, L"http://other.example:59874/weak/", groups[2]);
    check_group(queue, L"http://other.example:59875/weak/", 0);

    for (i = 0; i < ARRAYSIZE(urls); i++)
        HttpCloseUrlGroup(groups[i]);
}

static void test_request(HANDLE queue)
{
    static const char text[] = "GET /first/ HTTP/1.1\r\nHost: 127.0.0.1:59874\r\n\r\n";
    char DECLSPEC_ALIGN(8) buffer[4096];
    HTTP_REQUEST *request = (HTTP_REQUEST *)buffer;
    HTTP_SSL_CLIENT_CERT_INFO info;
    HTTP_REQUEST_HEADERS headers;
    struct sockaddr_in address;
    HTTP_REQUEST_ID id;
    SOCKET client;
    ULONG ret, size;

    client = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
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
    send(client, text, sizeof(text) - 1, 0);
    ret = HttpReceiveHttpRequest(queue, HTTP_NULL_ID, 0, request, sizeof(buffer), NULL, NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    id = request->s.RequestId;

    ret = HttpReceiveClientCertificate(queue, request->s.ConnectionId, 0, &info, sizeof(info), &size, NULL);
    ok(ret == ERROR_NOT_FOUND, "got %lu\n", ret);
    ret = HttpReceiveClientCertificate(queue, request->s.ConnectionId, 0, NULL, sizeof(info), &size, NULL);
    ok(ret == ERROR_INVALID_PARAMETER, "got %lu\n", ret);
    ret = HttpReceiveClientCertificate(queue, request->s.ConnectionId, 0, &info, sizeof(info), NULL, NULL);
    ok(ret == ERROR_INVALID_PARAMETER, "got %lu\n", ret);

    ret = HttpDeclarePush(queue, id, HttpVerbGET, L"/first/style.css", NULL, NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ret = HttpDeclarePush(queue, id, HttpVerbPOST, L"/first/style.css", NULL, NULL);
    ok(ret != NO_ERROR, "a POST was pushed\n");
    ret = HttpDeclarePush(queue, id + 1000, HttpVerbGET, L"/first/style.css", NULL, NULL);
    ok(ret != NO_ERROR, "a push for an unknown request was accepted\n");
    memset(&headers, 0, sizeof(headers));
    headers.KnownHeaders[HttpHeaderContentLength].pRawValue = "5";
    headers.KnownHeaders[HttpHeaderContentLength].RawValueLength = 1;
    ret = HttpDeclarePush(queue, id, HttpVerbGET, L"/first/style.css", NULL, &headers);
    ok(ret != NO_ERROR, "a push with an entity body was accepted\n");

    HttpCancelHttpRequest(queue, id, NULL);
    closesocket(client);
}

START_TEST(RequestInfo)
{
    HTTPAPI_VERSION version = HTTPAPI_VERSION_2;
    HTTP_URL_GROUP_ID groups[2];
    HTTP_SERVER_SESSION_ID session;
    HTTP_BINDING_INFO binding;
    HANDLE queue, other;
    WSADATA data;
    ULONG ret, i;

    WSAStartup(MAKEWORD(2, 2), &data);
    ret = HttpInitialize(version, HTTP_INITIALIZE_SERVER, NULL);
    ok(ret == NO_ERROR, "HttpInitialize returned %lu\n", ret);
    if (ret)
        return;
    test_prepare_url();
    ok(!HttpIsFeatureSupported(HttpFeatureUnknown), "an unknown feature is supported\n");

    ret = HttpCreateServerSession(version, &session, 0);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ret = HttpCreateRequestQueue(version, NULL, NULL, 0, &queue);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ret = HttpCreateRequestQueue(version, NULL, NULL, 0, &other);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    binding.Flags.Present = 1;
    binding.RequestQueueHandle = queue;
    for (i = 0; i < 2; i++)
    {
        ret = HttpCreateUrlGroup(session, &groups[i], 0);
        ok(ret == NO_ERROR, "got %lu\n", ret);
        ret = HttpSetUrlGroupProperty(groups[i], HttpServerBindingProperty, &binding, sizeof(binding));
        ok(ret == NO_ERROR, "got %lu\n", ret);
        ret = HttpAddUrlToUrlGroup(groups[i], i ? BASE L"first/second/" : BASE L"first/", 0, 0);
        ok(ret == NO_ERROR, "got %lu\n", ret);
    }

    test_find_group(queue, other, groups[0], groups[1]);
    if (!ret)
        test_request(queue);
    test_find_wildcard_group(session, other);

    HttpCloseServerSession(session);
    HttpCloseRequestQueue(other);
    HttpCloseRequestQueue(queue);
    HttpTerminate(HTTP_INITIALIZE_SERVER, NULL);
    WSACleanup();
}
