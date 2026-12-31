/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for named request queues and HttpWaitForDemandStart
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

#define PORT 59872
#define NAME L"LiberNT named queue test"

static const HTTPAPI_VERSION version = HTTPAPI_VERSION_2;

static void test_names(void)
{
    WCHAR long_name[MAX_PATH / sizeof(WCHAR) + 2];
    HANDLE queue, second, third;
    SECURITY_DESCRIPTOR sd;
    SECURITY_ATTRIBUTES sa;
    ACL acl;
    ULONG ret, i;

    ret = HttpCreateRequestQueue(version, NAME, NULL, HTTP_CREATE_REQUEST_QUEUE_FLAG_OPEN_EXISTING, &queue);
    ok(ret == ERROR_FILE_NOT_FOUND, "got %lu\n", ret);
    ret = HttpCreateRequestQueue(version, NULL, NULL, HTTP_CREATE_REQUEST_QUEUE_FLAG_OPEN_EXISTING, &queue);
    ok(ret == ERROR_INVALID_PARAMETER, "got %lu\n", ret);
    for (i = 0; i < ARRAYSIZE(long_name) - 1; i++)
        long_name[i] = 'a';
    long_name[i] = 0;
    ret = HttpCreateRequestQueue(version, long_name, NULL, 0, &queue);
    ok(ret == ERROR_INVALID_PARAMETER, "got %lu\n", ret);

    ret = HttpCreateRequestQueue(version, NAME, NULL, 0, &queue);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    if (ret)
        return;
    ret = HttpCreateRequestQueue(version, NAME, NULL, 0, &second);
    ok(ret == ERROR_ALREADY_EXISTS, "got %lu\n", ret);
    ret = HttpCreateRequestQueue(version, NAME, NULL, HTTP_CREATE_REQUEST_QUEUE_FLAG_OPEN_EXISTING |
                                 HTTP_CREATE_REQUEST_QUEUE_FLAG_CONTROLLER, &second);
    ok(ret == ERROR_INVALID_PARAMETER, "got %lu\n", ret);
    ret = HttpCreateRequestQueue(version, NAME, NULL, HTTP_CREATE_REQUEST_QUEUE_FLAG_OPEN_EXISTING, &second);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ret = HttpCreateRequestQueue(version, NAME L" 2", NULL, 0, &third);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    HttpCloseRequestQueue(third);

    HttpCloseRequestQueue(queue);
    HttpCloseRequestQueue(second);
    ret = HttpCreateRequestQueue(version, NAME, NULL, HTTP_CREATE_REQUEST_QUEUE_FLAG_OPEN_EXISTING, &second);
    ok(ret == ERROR_FILE_NOT_FOUND, "got %lu\n", ret);

    InitializeAcl(&acl, sizeof(acl), ACL_REVISION);
    InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION);
    SetSecurityDescriptorDacl(&sd, TRUE, &acl, FALSE);
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = &sd;
    sa.bInheritHandle = FALSE;
    ret = HttpCreateRequestQueue(version, NAME, &sa, 0, &queue);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    if (ret)
        return;
    ret = HttpCreateRequestQueue(version, NAME, NULL, HTTP_CREATE_REQUEST_QUEUE_FLAG_OPEN_EXISTING, &second);
    ok(ret == ERROR_ACCESS_DENIED, "got %lu\n", ret);
    HttpCloseRequestQueue(queue);
}

static SOCKET send_request(const char *text)
{
    struct sockaddr_in address;
    DWORD timeout = 5000;
    SOCKET client;
    int ret;

    client = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, (char *)&timeout, sizeof(timeout));
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(PORT);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ret = connect(client, (struct sockaddr *)&address, sizeof(address));
    ok(!ret, "connect failed, error %d\n", WSAGetLastError());
    ret = send(client, text, strlen(text), 0);
    ok(ret == (int)strlen(text), "send returned %d\n", ret);
    return client;
}

static void test_controller(HANDLE controller)
{
    static const char text[] = "GET /queue/ HTTP/1.1\r\nHost: 127.0.0.1:59872\r\nConnection: close\r\n\r\n";
    char DECLSPEC_ALIGN(8) buffer[4096];
    HTTP_REQUEST *request = (HTTP_REQUEST *)buffer;
    OVERLAPPED ovl = {0}, ovl2 = {0}, receive = {0};
    HTTP_RESPONSE response;
    HANDLE worker, worker2;
    char reply[1024];
    SOCKET client;
    ULONG ret, length = 10;
    DWORD size;
    int received;

    ovl.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    ovl2.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    receive.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);

    ret = HttpCreateRequestQueue(version, NAME, NULL, HTTP_CREATE_REQUEST_QUEUE_FLAG_OPEN_EXISTING, &worker);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    if (ret)
        return;
    ret = HttpWaitForDemandStart(worker, NULL);
    ok(ret == ERROR_INVALID_ID_AUTHORITY, "got %lu\n", ret);
    ret = HttpReceiveHttpRequest(controller, HTTP_NULL_ID, 0, request, sizeof(buffer), NULL, NULL);
    ok(ret != NO_ERROR, "a controller received a request\n");
    ret = HttpSetRequestQueueProperty(controller, HttpServerQueueLengthProperty, &length, sizeof(length), 0, NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ret = HttpSetRequestQueueProperty(worker, HttpServerQueueLengthProperty, &length, sizeof(length), 0, NULL);
    ok(ret != NO_ERROR, "a worker changed a queue property\n");

    ret = HttpWaitForDemandStart(controller, &ovl);
    ok(ret == ERROR_IO_PENDING, "got %lu\n", ret);
    ret = HttpWaitForDemandStart(controller, &ovl2);
    ok(ret == ERROR_ALREADY_EXISTS, "got %lu\n", ret);
    ok(CancelIoEx(controller, &ovl), "CancelIoEx failed, error %lu\n", GetLastError());
    ok(!GetOverlappedResult(controller, &ovl, &size, TRUE) && GetLastError() == ERROR_OPERATION_ABORTED,
       "got error %lu\n", GetLastError());

    ResetEvent(ovl.hEvent);
    ret = HttpWaitForDemandStart(controller, &ovl);
    ok(ret == ERROR_IO_PENDING, "got %lu\n", ret);
    client = send_request(text);
    ret = WaitForSingleObject(ovl.hEvent, 5000);
    ok(ret == WAIT_OBJECT_0, "no demand start notification\n");
    if (ret)
        CancelIoEx(controller, &ovl);
    GetOverlappedResult(controller, &ovl, &size, TRUE);

    ret = HttpReceiveHttpRequest(worker, HTTP_NULL_ID, 0, request, sizeof(buffer), NULL, NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    memset(&response, 0, sizeof(response));
    response.s.StatusCode = 204;
    response.s.pReason = "Empty";
    response.s.ReasonLength = 5;
    ret = HttpSendHttpResponse(worker, request->s.RequestId, 0, &response, NULL, NULL, NULL, 0, NULL, NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    received = recv(client, reply, sizeof(reply) - 1, 0);
    ok(received > 12 && !memcmp(reply, "HTTP/1.1 204", 12), "got %d bytes\n", received);
    closesocket(client);

    ret = HttpCreateRequestQueue(version, NAME, NULL, HTTP_CREATE_REQUEST_QUEUE_FLAG_OPEN_EXISTING, &worker2);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ret = HttpReceiveHttpRequest(worker2, HTTP_NULL_ID, 0, request, sizeof(buffer), NULL, &receive);
    ok(ret == ERROR_IO_PENDING, "got %lu\n", ret);
    ret = HttpShutdownRequestQueue(worker);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    HttpCloseRequestQueue(worker);
    ok(!HasOverlappedIoCompleted(&receive), "closing one handle ended the receive of another\n");

    client = send_request(text);
    ret = WaitForSingleObject(receive.hEvent, 5000);
    ok(ret == WAIT_OBJECT_0, "the second worker got no request\n");
    if (ret)
        CancelIoEx(worker2, &receive);
    HttpCloseRequestQueue(worker2);
    received = recv(client, reply, sizeof(reply), 0);
    ok(received <= 0 && WSAGetLastError() != WSAETIMEDOUT, "the request of a closed worker is still open, got %d\n",
       received);
    closesocket(client);

    CloseHandle(ovl.hEvent);
    CloseHandle(ovl2.hEvent);
    CloseHandle(receive.hEvent);
}

START_TEST(NamedQueue)
{
    HTTP_SERVER_SESSION_ID session;
    HTTP_URL_GROUP_ID group;
    HTTP_BINDING_INFO binding;
    HANDLE controller;
    WSADATA data;
    ULONG ret;

    WSAStartup(MAKEWORD(2, 2), &data);
    ret = HttpInitialize(version, HTTP_INITIALIZE_SERVER, NULL);
    ok(ret == NO_ERROR, "HttpInitialize returned %lu\n", ret);
    if (ret)
        return;

    test_names();

    ret = HttpCreateServerSession(version, &session, 0);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ret = HttpCreateUrlGroup(session, &group, 0);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ret = HttpCreateRequestQueue(version, NAME, NULL, HTTP_CREATE_REQUEST_QUEUE_FLAG_CONTROLLER, &controller);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    if (!ret)
    {
        binding.Flags.Present = 1;
        binding.RequestQueueHandle = controller;
        ret = HttpSetUrlGroupProperty(group, HttpServerBindingProperty, &binding, sizeof(binding));
        ok(ret == NO_ERROR, "got %lu\n", ret);
        ret = HttpAddUrlToUrlGroup(group, L"http://127.0.0.1:59872/queue/", 0, 0);
        ok(ret == NO_ERROR, "got %lu\n", ret);
        if (!ret)
            test_controller(controller);
        HttpCloseUrlGroup(group);
        HttpCloseRequestQueue(controller);
    }
    HttpCloseServerSession(session);
    HttpTerminate(HTTP_INITIALIZE_SERVER, NULL);
    WSACleanup();
}
