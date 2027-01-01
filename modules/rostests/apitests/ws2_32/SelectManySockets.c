/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     select() takes more than FD_SETSIZE sockets, in one set and spread over the sets
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ws2_32.h"

#define SOCKETS 200

typedef struct _MANY_SOCKETS
{
    u_int Count;
    SOCKET Sockets[SOCKETS + 1];
} MANY_SOCKETS;

static SOCKET Sockets[SOCKETS];
static MANY_SOCKETS Read, Write, Except;

static void
FillSet(MANY_SOCKETS *Set, ULONG First, ULONG Count)
{
    Set->Count = Count;
    CopyMemory(Set->Sockets, &Sockets[First], Count * sizeof(SOCKET));
}

static void
CheckSet(const char *Name, const char *SetName, const MANY_SOCKETS *Set, ULONG First, ULONG Count)
{
    ULONG Index, Wrong = 0;

    ok(Set->Count == Count, "%s: %u sockets are left in the %s set, expected %lu\n", Name, Set->Count, SetName, Count);
    for (Index = 0; Index < min(Set->Count, Count); Index++)
        Wrong += Set->Sockets[Index] != Sockets[First + Index];
    ok(Wrong == 0, "%s: %lu sockets in the %s set are wrong\n", Name, Wrong, SetName);
}

static void
CheckSelect(const char *Name, LONG Seconds, INT Expected, INT ExpectedError)
{
    struct timeval Timeout = { Seconds, 0 };
    INT Result, Error;

    WSASetLastError(0xbad);
    Result = select(0, Read.Count ? (fd_set *)&Read : NULL, Write.Count ? (fd_set *)&Write : NULL,
                    Except.Count ? (fd_set *)&Except : NULL, &Timeout);
    Error = WSAGetLastError();
    ok(Result == Expected, "%s: returned %d, expected %d\n", Name, Result, Expected);
    if (Expected == SOCKET_ERROR)
        ok(Error == ExpectedError, "%s: the error is %d, expected %d\n", Name, Error, ExpectedError);
}

static void
CheckCounts(void)
{
    static const ULONG Counts[] = { 1, 63, 64, 65, 100, 200 };
    CHAR Name[40];
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Counts); Index++)
    {
        sprintf(Name, "%lu writable sockets", Counts[Index]);
        FillSet(&Read, 0, 0);
        FillSet(&Write, 0, Counts[Index]);
        FillSet(&Except, 0, 0);
        CheckSelect(Name, 0, Counts[Index], 0);
        CheckSet(Name, "write", &Write, 0, Counts[Index]);

        sprintf(Name, "%lu silent sockets", Counts[Index]);
        FillSet(&Read, 0, Counts[Index]);
        FillSet(&Write, 0, 0);
        CheckSelect(Name, 0, 0, 0);
        CheckSet(Name, "read", &Read, 0, 0);
    }
}

static void
CheckSeparateSets(void)
{
    FillSet(&Read, 0, 40);
    FillSet(&Write, 40, 40);
    FillSet(&Except, 0, 0);
    CheckSelect("40 to read and 40 to write", 0, 40, 0);
    CheckSet("40 to read and 40 to write", "read", &Read, 0, 0);
    CheckSet("40 to read and 40 to write", "write", &Write, 40, 40);

    FillSet(&Read, 0, 64);
    FillSet(&Write, 0, 0);
    FillSet(&Except, 64, 1);
    CheckSelect("64 to read and an exception", 0, 0, 0);
    CheckSet("64 to read and an exception", "read", &Read, 0, 0);
    CheckSet("64 to read and an exception", "exception", &Except, 0, 0);

    FillSet(&Read, 0, 64);
    FillSet(&Write, 64, 64);
    FillSet(&Except, 128, 64);
    CheckSelect("64 in each set", 0, 64, 0);
    CheckSet("64 in each set", "read", &Read, 0, 0);
    CheckSet("64 in each set", "write", &Write, 64, 64);
    CheckSet("64 in each set", "exception", &Except, 0, 0);
}

static void
CheckData(void)
{
    static const ULONG Targets[] = { 0, 63, 64, 150 };
    struct sockaddr_in Address;
    ULONG Index, Target;
    CHAR Name[40], Data;
    INT Length;

    for (Index = 0; Index < ARRAYSIZE(Targets); Index++)
    {
        Target = Targets[Index];
        sprintf(Name, "data for socket %lu", Target);
        Length = sizeof(Address);
        getsockname(Sockets[Target], (struct sockaddr *)&Address, &Length);
        ok(sendto(Sockets[1], "x", 1, 0, (struct sockaddr *)&Address, Length) == 1, "%s: not sent, %d\n", Name,
           WSAGetLastError());
        FillSet(&Read, 0, SOCKETS);
        FillSet(&Write, 0, 0);
        FillSet(&Except, 0, 0);
        CheckSelect(Name, 5, 1, 0);
        CheckSet(Name, "read", &Read, Target, 1);
        FillSet(&Read, 0, SOCKETS);
        FillSet(&Write, Target, 1);
        CheckSelect(Name, 5, 2, 0);
        CheckSet(Name, "read", &Read, Target, 1);
        CheckSet(Name, "write", &Write, Target, 1);
        ok(recv(Sockets[Target], &Data, 1, 0) == 1, "%s: not received, %d\n", Name, WSAGetLastError());
    }
}

static void
CheckInvalid(void)
{
    static const ULONG Places[] = { 0, 63, 64, 99 };
    CHAR Name[40];
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Places); Index++)
    {
        sprintf(Name, "a bad socket at %lu", Places[Index]);
        FillSet(&Read, 0, 0);
        FillSet(&Write, 0, 100);
        FillSet(&Except, 0, 0);
        Write.Sockets[Places[Index]] = 0xdead0;
        CheckSelect(Name, 0, SOCKET_ERROR, WSAENOTSOCK);
        ok(Write.Count == 100, "%s: %u sockets are left\n", Name, Write.Count);
    }

    FillSet(&Write, 0, 2);
    Write.Sockets[1] = Sockets[0];
    CheckSelect("the same socket twice", 0, 1, 0);
    CheckSet("the same socket twice", "write", &Write, 0, 1);
    FillSet(&Write, 0, 0);
    CheckSelect("no sockets", 0, SOCKET_ERROR, WSAEINVAL);
}

static DWORD WINAPI
CloseLater(PVOID Parameter)
{
    Sleep(200);
    return closesocket((SOCKET)Parameter);
}

static void
CheckClosed(ULONG Count)
{
    struct sockaddr_in Address = { AF_INET };
    struct timeval Timeout = { 3, 0 };
    SOCKET Socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    ULONGLONG Start;
    HANDLE Thread;
    INT Result;

    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ok(bind(Socket, (struct sockaddr *)&Address, sizeof(Address)) == 0, "The socket is not bound, %d\n", WSAGetLastError());
    FillSet(&Read, 0, Count);
    Read.Sockets[Count - 1] = Socket;
    Thread = CreateThread(NULL, 0, CloseLater, (PVOID)Socket, 0, NULL);
    Start = GetTickCount64();
    Result = select(0, (fd_set *)&Read, NULL, NULL, &Timeout);
    ok(Result == 1, "a closed socket of %lu: returned %d, error %d\n", Count, Result, WSAGetLastError());
    ok(Read.Count == 1 && Read.Sockets[0] == Socket, "a closed socket of %lu: the set has %u sockets\n", Count, Read.Count);
    ok(GetTickCount64() - Start < 2500, "a closed socket of %lu: the wait went on\n", Count);
    WaitForSingleObject(Thread, INFINITE);
    CloseHandle(Thread);
}

#define READABLE 100
#define IDLE 100
#define REFUSED 100
#define MIXED (READABLE + IDLE + REFUSED)
#define CAPACITY (MIXED + 1)
#define GUARD ((SOCKET)0x5A5A5A5A)

/* The layout of an fd_set that was built with a larger FD_SETSIZE */
typedef struct _GUARDED_SET
{
    u_int Count;
    SOCKET Sockets[CAPACITY];
} GUARDED_SET;

/* Sockets with a datagram, then without one, then with a connect that was refused */
static SOCKET Mixed[MIXED];

static void
FillGuardedSet(GUARDED_SET *Set, u_int First, u_int Count)
{
    u_int i;

    for (i = 0; i < CAPACITY; i++)
        Set->Sockets[i] = i < Count ? Mixed[First + i] : GUARD;
    Set->Count = Count;
}

static int
Select(GUARDED_SET *Read, GUARDED_SET *Write, GUARDED_SET *Except)
{
    struct timeval Now = { 0 };
    int Result;

    WSASetLastError(0xdead);
    Result = select(0, (fd_set *)Read, (fd_set *)Write, (fd_set *)Except, &Now);
    ok(HeapValidate(GetProcessHeap(), 0, NULL), "the heap is damaged\n");
    return Result;
}

static void
CheckResult_(int Line, int Result, int Expected)
{
    ok_(__FILE__, Line)(Result == Expected, "select returned %d, expected %d, error %d\n", Result, Expected, WSAGetLastError());
}
#define CheckResult(Result, Expected) CheckResult_(__LINE__, Result, Expected)

/* The set holds Count sockets from First on, in this order, and nothing was written after its first Passed sockets */
static void
CheckGuardedSet_(int Line, const GUARDED_SET *Set, u_int First, u_int Count, u_int Passed)
{
    u_int i;

    ok_(__FILE__, Line)(Set->Count == Count, "the set has %u sockets, expected %u\n", Set->Count, Count);
    for (i = 0; i < Count && i < Set->Count && Set->Sockets[i] == Mixed[First + i]; i++);
    ok_(__FILE__, Line)(i == Count, "socket %u is not the expected one\n", i);
    for (i = Passed; i < CAPACITY && Set->Sockets[i] == GUARD; i++);
    ok_(__FILE__, Line)(i == CAPACITY, "entry %u after the set was written\n", i);
}
#define CheckGuardedSet(Set, First, Count, Passed) CheckGuardedSet_(__LINE__, Set, First, Count, Passed)

static void
TestOneSet(void)
{
    static const u_int Counts[] = { 1, 63, 64, 65, READABLE };
    GUARDED_SET Set;
    u_int i;

    for (i = 0; i < _countof(Counts); i++)
    {
        winetest_push_context("%u sockets", Counts[i]);
        FillGuardedSet(&Set, 0, Counts[i]);
        CheckResult(Select(&Set, NULL, NULL), Counts[i]);
        CheckGuardedSet(&Set, 0, Counts[i], Counts[i]);
        FillGuardedSet(&Set, 0, Counts[i]);
        CheckResult(Select(NULL, &Set, NULL), Counts[i]);
        CheckGuardedSet(&Set, 0, Counts[i], Counts[i]);
        FillGuardedSet(&Set, READABLE + IDLE, Counts[i]);
        CheckResult(Select(NULL, NULL, &Set), Counts[i]);
        CheckGuardedSet(&Set, READABLE + IDLE, Counts[i], Counts[i]);
        FillGuardedSet(&Set, READABLE, Counts[i]);
        CheckResult(Select(&Set, NULL, NULL), 0);
        CheckGuardedSet(&Set, READABLE, 0, Counts[i]);
        winetest_pop_context();
    }
}

static void
TestSeveralSets(void)
{
    GUARDED_SET Read, Write, Except;

    /* No set is larger than 64, all of them together are */
    FillGuardedSet(&Read, READABLE - 25, 50);
    FillGuardedSet(&Write, READABLE + IDLE - 50, 50);
    FillGuardedSet(&Except, READABLE + IDLE, 50);
    CheckResult(Select(&Read, &Write, &Except), 125);
    CheckGuardedSet(&Read, READABLE - 25, 25, 50);
    CheckGuardedSet(&Write, READABLE + IDLE - 50, 50, 50);
    CheckGuardedSet(&Except, READABLE + IDLE, 50, 50);

    /* The 65th socket is in one set only */
    FillGuardedSet(&Read, READABLE, 64);
    FillGuardedSet(&Write, 0, 1);
    CheckResult(Select(&Read, &Write, NULL), 1);
    CheckGuardedSet(&Read, READABLE, 0, 64);
    CheckGuardedSet(&Write, 0, 1, 1);
    FillGuardedSet(&Read, READABLE, 64);
    FillGuardedSet(&Except, READABLE + IDLE, 1);
    CheckResult(Select(&Read, NULL, &Except), 1);
    CheckGuardedSet(&Read, READABLE, 0, 64);
    CheckGuardedSet(&Except, READABLE + IDLE, 1, 1);

    /* Every socket in every set */
    FillGuardedSet(&Read, 0, MIXED);
    FillGuardedSet(&Write, 0, MIXED);
    FillGuardedSet(&Except, 0, MIXED);
    CheckResult(Select(&Read, &Write, &Except), READABLE + READABLE + IDLE + REFUSED);
    CheckGuardedSet(&Read, 0, READABLE, MIXED);
    CheckGuardedSet(&Write, 0, READABLE + IDLE, MIXED);
    CheckGuardedSet(&Except, READABLE + IDLE, REFUSED, MIXED);

    /* The results keep the order of the caller, also when another set starts with a later socket */
    FillGuardedSet(&Read, READABLE - 25, 25);
    FillGuardedSet(&Write, 0, READABLE);
    CheckResult(Select(&Read, &Write, NULL), 25 + READABLE);
    CheckGuardedSet(&Read, READABLE - 25, 25, 25);
    CheckGuardedSet(&Write, 0, READABLE, READABLE);

    /* The same set twice */
    FillGuardedSet(&Read, 0, READABLE + IDLE);
    CheckResult(Select(&Read, &Read, NULL), READABLE + IDLE);
    CheckGuardedSet(&Read, 0, READABLE + IDLE, READABLE + IDLE);
}

static void
TestRepeatedSocket(void)
{
    GUARDED_SET Read, Write;
    u_int i;

    FillGuardedSet(&Read, 0, READABLE);
    for (i = 0; i < READABLE; i++)
        Read.Sockets[i] = Mixed[i / 2];
    Write = Read;
    CheckResult(Select(&Read, &Write, NULL), READABLE / 2 + READABLE / 2);
    CheckGuardedSet(&Read, 0, READABLE / 2, READABLE);
    CheckGuardedSet(&Write, 0, READABLE / 2, READABLE);
}

static void
TestInvalidSocket(void)
{
    GUARDED_SET Set, Before;
    u_int i;
    int Result;

    for (i = 0; i < 3; i++)
    {
        winetest_push_context("set %u", i);
        FillGuardedSet(&Set, 0, READABLE);
        Set.Sockets[70] = INVALID_SOCKET;
        Before = Set;
        Result = Select(i == 0 ? &Set : NULL, i == 1 ? &Set : NULL, i == 2 ? &Set : NULL);
        ok(Result == SOCKET_ERROR && WSAGetLastError() == WSAENOTSOCK, "select returned %d, error %d\n", Result, WSAGetLastError());
        ok(Set.Count == Before.Count && !memcmp(Set.Sockets, Before.Sockets, sizeof(Set.Sockets)), "the set was changed\n");
        winetest_pop_context();
    }
}

static void
TestHugeCount(void)
{
    static const u_int Counts[] = { 0x10000000, 0xFFFFFFFF };
    GUARDED_SET Set;
    u_int i, j;
    int Result;

    for (i = 0; i < _countof(Counts); i++)
    {
        for (j = 0; j < 3; j++)
        {
            winetest_push_context("count 0x%x, set %u", Counts[i], j);
            FillGuardedSet(&Set, 0, READABLE);
            Set.Count = Counts[i];
            Result = Select(j == 0 ? &Set : NULL, j == 1 ? &Set : NULL, j == 2 ? &Set : NULL);
            ok(Result == SOCKET_ERROR && WSAGetLastError() == WSAENOBUFS, "select returned %d, error %d\n", Result, WSAGetLastError());
            ok(Set.Count == Counts[i], "the set has %u sockets\n", Set.Count);
            winetest_pop_context();
        }
    }
}

/* FALSE when the socket is not in the state that the tests need */
static BOOL
OpenSocket(u_int Index, const struct sockaddr_in *Refusing)
{
    struct sockaddr_in Address = { AF_INET };
    int Length = sizeof(Address);
    u_long NonBlocking = 1;
    BOOL Refused = Index >= READABLE + IDLE;
    SOCKET Socket;

    Socket = socket(AF_INET, Refused ? SOCK_STREAM : SOCK_DGRAM, 0);
    Mixed[Index] = Socket;
    if (Socket == INVALID_SOCKET)
        return FALSE;
    if (Refused)
    {
        return !ioctlsocket(Socket, FIONBIO, &NonBlocking) &&
               connect(Socket, (const struct sockaddr *)Refusing, sizeof(*Refusing)) == SOCKET_ERROR &&
               WSAGetLastError() == WSAEWOULDBLOCK;
    }
    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(Socket, (struct sockaddr *)&Address, sizeof(Address)) ||
        getsockname(Socket, (struct sockaddr *)&Address, &Length))
    {
        return FALSE;
    }
    return Index >= READABLE || sendto(Socket, "", 1, 0, (struct sockaddr *)&Address, sizeof(Address)) == 1;
}

/* One socket at a time, which does not depend on what is tested */
static BOOL
WaitForSocket(u_int Index)
{
    struct timeval Limit = { 10, 0 };
    fd_set Set;

    FD_ZERO(&Set);
    FD_SET(Mixed[Index], &Set);
    if (Index < READABLE)
        return select(0, &Set, NULL, NULL, &Limit) == 1;
    return Index < READABLE + IDLE || select(0, NULL, NULL, &Set, &Limit) == 1;
}

/* The same calls with guarded sets and with sockets in three states */
static void
TestMixedSockets(void)
{
    struct sockaddr_in Refusing = { AF_INET };
    int Length = sizeof(Refusing);
    SOCKET Bound;
    BOOL Ready;
    u_int i;

    for (i = 0; i < MIXED; i++)
        Mixed[i] = INVALID_SOCKET;

    /* This port stays bound and does not listen */
    Refusing.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    Bound = socket(AF_INET, SOCK_STREAM, 0);
    Ready = Bound != INVALID_SOCKET && !bind(Bound, (struct sockaddr *)&Refusing, sizeof(Refusing)) &&
            !getsockname(Bound, (struct sockaddr *)&Refusing, &Length);
    ok(Ready, "there is no port to refuse on, error %d\n", WSAGetLastError());
    for (i = 0; Ready && i < MIXED; i++)
    {
        Ready = OpenSocket(i, &Refusing);
        ok(Ready, "socket %u is not open, error %d\n", i, WSAGetLastError());
    }
    for (i = 0; Ready && i < MIXED; i++)
    {
        Ready = WaitForSocket(i);
        ok(Ready, "socket %u is not ready, error %d\n", i, WSAGetLastError());
    }
    if (Ready)
    {
        TestOneSet();
        TestSeveralSets();
        TestRepeatedSocket();
        TestInvalidSocket();
        TestHugeCount();
    }

    for (i = 0; i < MIXED; i++)
    {
        if (Mixed[i] != INVALID_SOCKET)
            closesocket(Mixed[i]);
    }
    if (Bound != INVALID_SOCKET)
        closesocket(Bound);
}

START_TEST(SelectManySockets)
{
    struct sockaddr_in Address = { AF_INET };
    WSADATA Data;
    ULONG Index;

    ok(WSAStartup(MAKEWORD(2, 2), &Data) == 0, "The start failed\n");
    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    for (Index = 0; Index < SOCKETS; Index++)
    {
        Sockets[Index] = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (Sockets[Index] == INVALID_SOCKET || bind(Sockets[Index], (struct sockaddr *)&Address, sizeof(Address)) != 0)
        {
            skip("Socket %lu is not usable, error %d\n", Index, WSAGetLastError());
            break;
        }
    }
    if (Index == SOCKETS)
    {
        CheckCounts();
        CheckSeparateSets();
        CheckData();
        CheckInvalid();
        CheckClosed(1);
        CheckClosed(2);
        CheckClosed(100);
    }
    for (Index = 0; Index < SOCKETS; Index++)
    {
        if (Sockets[Index] && Sockets[Index] != INVALID_SOCKET)
            closesocket(Sockets[Index]);
    }
    TestMixedSockets();
    WSACleanup();
}
