/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     select when the driver fails the request
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ws2_32.h"

static SOCKET OpenBoundSocket(void)
{
    struct sockaddr_in Address = { AF_INET };
    SOCKET Socket;

    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    Socket = socket(AF_INET, SOCK_DGRAM, 0);
    ok(Socket != INVALID_SOCKET, "socket failed with %d\n", WSAGetLastError());
    ok(!bind(Socket, (struct sockaddr *)&Address, sizeof(Address)), "bind failed with %d\n", WSAGetLastError());
    return Socket;
}

static void TestClosedHandle(void)
{
    struct timeval Now = { 0 };
    SOCKET Open, Closed;
    fd_set Set, Before;
    int Order, Kind, Result;

    for (Order = 0; Order < 3; Order++)
    {
        for (Kind = 0; Kind < 3; Kind++)
        {
            winetest_push_context("order %d, set %d", Order, Kind);
            Open = OpenBoundSocket();
            Closed = OpenBoundSocket();
            FD_ZERO(&Set);
            if (Order == 1)
                FD_SET(Open, &Set);
            FD_SET(Closed, &Set);
            if (Order == 2)
                FD_SET(Open, &Set);
            Before = Set;
            ok(CloseHandle((HANDLE)Closed), "CloseHandle failed with %lu\n", GetLastError());

            WSASetLastError(0xdead);
            Result = select(0, Kind == 0 ? &Set : NULL, Kind == 1 ? &Set : NULL, Kind == 2 ? &Set : NULL, &Now);
            ok(Result == SOCKET_ERROR, "select returned %d\n", Result);
            ok(WSAGetLastError() == WSAENOTSOCK, "the error is %d\n", WSAGetLastError());
            ok(Set.fd_count == Before.fd_count, "the set has %u sockets\n", Set.fd_count);
            ok(!memcmp(Set.fd_array, Before.fd_array, Before.fd_count * sizeof(SOCKET)), "the set was changed\n");

            closesocket(Open);
            winetest_pop_context();
        }
    }
}

typedef struct _SELECT_CALL
{
    SOCKET Socket;
    fd_set Set;
    int Result;
    int Error;
} SELECT_CALL;

static DWORD WINAPI SelectThread(void *Parameter)
{
    SELECT_CALL *Call = Parameter;
    /* Only for a request that can be neither cancelled nor woken: the test then fails instead of waiting forever */
    struct timeval Limit = { 30 };

    WSASetLastError(0xdead);
    Call->Result = select(0, &Call->Set, NULL, NULL, &Limit);
    Call->Error = WSAGetLastError();
    return 0;
}

static void TestCancelledRequest(void)
{
    struct sockaddr_in Address;
    int Length = sizeof(Address);
    SELECT_CALL Call;
    HANDLE Thread;
    DWORD Error;

    Call.Socket = OpenBoundSocket();
    FD_ZERO(&Call.Set);
    FD_SET(Call.Socket, &Call.Set);
    Thread = CreateThread(NULL, 0, SelectThread, &Call, 0, NULL);
    ok(Thread != NULL, "CreateThread failed with %lu\n", GetLastError());
    if (Thread)
    {
        /* there is nothing to cancel until the thread has sent its request */
        while (!CancelIoEx((HANDLE)Call.Socket, NULL))
        {
            Error = GetLastError();
            if (Error != ERROR_NOT_FOUND)
            {
                ok(FALSE, "CancelIoEx failed with %lu\n", Error);
                /* a datagram ends the select that could not be cancelled */
                ok(!getsockname(Call.Socket, (struct sockaddr *)&Address, &Length) &&
                   sendto(Call.Socket, "x", 1, 0, (struct sockaddr *)&Address, Length) == 1,
                   "cannot wake the thread, error %d\n", WSAGetLastError());
                break;
            }
            if (WaitForSingleObject(Thread, 0) == WAIT_OBJECT_0)
            {
                ok(FALSE, "select ended without a request to cancel\n");
                break;
            }
            SwitchToThread();
        }
        WaitForSingleObject(Thread, INFINITE);
        CloseHandle(Thread);
        ok(Call.Result == SOCKET_ERROR, "select returned %d\n", Call.Result);
        ok(Call.Error == WSAEINTR, "the error is %d\n", Call.Error);
        ok(Call.Set.fd_count == 1 && Call.Set.fd_array[0] == Call.Socket, "the set was changed\n");
    }
    closesocket(Call.Socket);
}

START_TEST(SelectFailures)
{
    WSADATA Data;
    int Result;

    Result = WSAStartup(MAKEWORD(2, 2), &Data);
    ok(!Result, "WSAStartup failed with %d\n", Result);
    if (Result)
        return;
    TestClosedHandle();
    TestCancelledRequest();
    WSACleanup();
}
