/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test servers with stubs for several transfer syntaxes and with overlapping calls on a connection
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winsock2.h>
#include <rpc.h>
#include <rpcasync.h>
#include <rpcndr.h>

#define TEST_PORT 53162
#define TEST_TIMEOUT 20000

#define PACKET_REQUEST 0
#define PACKET_RESPONSE 2
#define PACKET_BIND 11
#define PACKET_BIND_ACK 12

/* What MIDL generates for: long Add([in] handle_t Binding, [in] long A, [in] long B); and for its [async] forms */
#define STACK(n) (UCHAR)((n) * sizeof(void *)), 0
#define ASYNC_OFFSET 38
static const UCHAR ProcFormat[] =
{
    0x00, 0x48, 0, 0, 0, 0,         /* explicit handle, flags */
    0, 0, STACK(4),                 /* procedure 0, stack size */
    0x32, 0x00, STACK(0),           /* primitive handle */
    16, 0, 8, 0, 0x04, 3,           /* buffer sizes, returns a value, three parameters */
    0x48, 0x00, STACK(1), 0x08, 0,  /* in, base type FC_LONG */
    0x48, 0x00, STACK(2), 0x08, 0,
    0x70, 0x00, STACK(3), 0x08, 0,  /* out, return value */

    0x00, 0x48, 0, 0, 0, 0,
    1, 0, STACK(5),                 /* the asynchronous call is the first argument */
    0x32, 0x00, STACK(1),
    16, 0, 8, 0, 0x84, 3,
    0x48, 0x00, STACK(2), 0x08, 0,
    0x48, 0x00, STACK(3), 0x08, 0,
    0x70, 0x00, STACK(4), 0x08, 0,

    0x00, 0x48, 0, 0, 0, 0,
    2, 0, STACK(5),
    0x32, 0x01, STACK(1),           /* the routine gets a pointer to the handle */
    16, 0, 8, 0, 0x84, 3,
    0x48, 0x00, STACK(2), 0x08, 0,
    0x48, 0x00, STACK(3), 0x08, 0,
    0x70, 0x00, STACK(4), 0x08, 0,
    0
};
C_ASSERT(sizeof(ProcFormat) == 3 * ASYNC_OFFSET + 1);
static const unsigned short ProcOffsets[] = { 0, ASYNC_OFFSET, 2 * ASYNC_OFFSET };
static const UCHAR TypeFormat[] = { 0, 0, 0 };

#define NDR_SYNTAX \
    { { 0x8a885d04, 0x1ceb, 0x11c9, { 0x9f, 0xe8, 0x08, 0x00, 0x2b, 0x10, 0x48, 0x60 } }, { 2, 0 } }
#define NDR64_SYNTAX \
    { { 0x71710533, 0xbeba, 0x4937, { 0x83, 0x19, 0xb5, 0xdb, 0xef, 0x9c, 0xcc, 0x36 } }, { 1, 0 } }

static const RPC_SYNTAX_IDENTIFIER NdrSyntax = NDR_SYNTAX;
static const RPC_SYNTAX_IDENTIFIER InterfaceId =
    { { 0x5d2f7a90, 0x46c3, 0x4b18, { 0x8e, 0x21, 0x0c, 0x97, 0xd3, 0x5f, 0x6a, 0xb4 } }, { 1, 0 } };

typedef struct _PENDING_CALL
{
    PRPC_ASYNC_STATE Async;
    HANDLE Arrived;
    HANDLE Gone;
    LONG Notified;
    handle_t Binding;
    HANDLE Returned;
} PENDING_CALL;

/* What B tells the asynchronous routine to do */
#define ANSWER_AT_ONCE 0
#define NOTIFY_ROUTINE 1
#define NOTIFY_EVENT 2

static void * __RPC_USER Allocate(SIZE_T Size) { return HeapAlloc(GetProcessHeap(), 0, Size); }
static void __RPC_USER Release(void *Block) { HeapFree(GetProcessHeap(), 0, Block); }

static PENDING_CALL Pending[2];
static LONG AddCount, ForeignCount;

static long
Add(handle_t Binding, long A, long B)
{
    InterlockedIncrement(&AddCount);
    return A + B;
}

static void
ClientIsGone(PRPC_ASYNC_STATE Async, void *Context, RPC_ASYNC_EVENT Event)
{
    ULONG i;

    ok(Event == RpcClientDisconnect, "event %d\n", Event);
    for (i = 0; i < _countof(Pending); i++)
    {
        if (Pending[i].Async == Async)
        {
            InterlockedIncrement(&Pending[i].Notified);
            SetEvent(Pending[i].Gone);
            return;
        }
    }
    InterlockedIncrement(&ForeignCount);
}

/* Unless it answers at once, A tells which of the two pending calls this is. */
static void
AddAsync(PRPC_ASYNC_STATE Async, handle_t Binding, long A, long B)
{
    RPC_ASYNC_NOTIFICATION_INFO Info = { { 0 } };
    RPC_STATUS Status;
    long Reply = A;
    DWORD Wait;

    if (B == ANSWER_AT_ONCE || A < 0 || A >= (long)_countof(Pending))
    {
        Status = RpcAsyncCompleteCall(Async, &Reply);
        ok(Status == RPC_S_OK, "RpcAsyncCompleteCall returned %ld\n", Status);
        return;
    }

    /* Both calls are here before one of them subscribes. */
    Pending[A].Async = Async;
    Pending[A].Binding = Binding;
    SetEvent(Pending[A].Arrived);
    Wait = WaitForSingleObject(Pending[!A].Arrived, TEST_TIMEOUT);
    ok(Wait == WAIT_OBJECT_0, "the other call did not arrive: %lu\n", Wait);

    if (B == NOTIFY_EVENT)
        Info.hEvent = Pending[A].Gone;
    else
        Info.NotificationRoutine = ClientIsGone;
    Status = RpcServerSubscribeForNotification(Binding, RpcNotificationClientDisconnect,
                                               B == NOTIFY_EVENT ? RpcNotificationTypeEvent :
                                                                   RpcNotificationTypeCallback, &Info);
    ok(Status == RPC_S_OK, "call %ld: RpcServerSubscribeForNotification returned %ld\n", A, Status);
    if (Status != RPC_S_OK)
        SetEvent(Pending[A].Gone);
}

/* Tells when the stub of an asynchronous call is back, which its routine cannot know. */
static RPC_DISPATCH_FUNCTION AsyncStub;

static void __RPC_STUB
DispatchAsync(PRPC_MESSAGE Message)
{
    HANDLE Returned = NULL;
    LONG *Arguments = Message->Buffer;

    if (Message->BufferLength >= 2 * sizeof(LONG) && Arguments[1] == NOTIFY_EVENT &&
        Arguments[0] >= 0 && Arguments[0] < (LONG)_countof(Pending))
    {
        Returned = Pending[Arguments[0]].Returned;
    }
    AsyncStub(Message);
    if (Returned)
        SetEvent(Returned);
}

static struct
{
    PRPC_ASYNC_STATE Async;
    handle_t Expected;
    handle_t *Binding;
    HANDLE Returned;
} PointerCall;

static void
AddAsyncPointer(PRPC_ASYNC_STATE Async, handle_t *Binding, long A, long B)
{
    ok(A == 1200 && B == 34, "got %ld and %ld\n", A, B);
    ok(Binding != NULL, "no pointer to the binding\n");
    if (Binding)
        ok(*Binding == PointerCall.Expected, "the binding is %p, expected %p\n", *Binding, PointerCall.Expected);
    PointerCall.Binding = Binding;
    PointerCall.Async = Async;
}

static void __RPC_STUB
DispatchAsyncPointer(PRPC_MESSAGE Message)
{
    PointerCall.Expected = Message->Handle;
    AsyncStub(Message);
    SetEvent(PointerCall.Returned);
}

static const SERVER_ROUTINE Routines[] =
{
    (SERVER_ROUTINE)Add, (SERVER_ROUTINE)AddAsync, (SERVER_ROUTINE)AddAsyncPointer
};

static BOOL
SendAll(SOCKET Socket, const void *Data, int Size)
{
    return send(Socket, Data, Size, 0) == Size;
}

static BOOL
ReceiveAll(SOCKET Socket, BYTE *Data, int Size)
{
    int Received;

    for (; Size; Data += Received, Size -= Received)
    {
        Received = recv(Socket, (char *)Data, Size, 0);
        if (Received <= 0)
            return FALSE;
    }
    return TRUE;
}

static void
WriteHeader(BYTE *Packet, BYTE Type, BYTE Flags, USHORT Size, ULONG CallId)
{
    memset(Packet, 0, Size);
    Packet[0] = 5;
    Packet[2] = Type;
    Packet[3] = Flags;
    Packet[4] = 0x10;
    *(USHORT *)(Packet + 8) = Size;
    *(ULONG *)(Packet + 12) = CallId;
}

/* Returns the type of the packet, or -1. */
static int
ReceivePacket(SOCKET Socket, BYTE *Packet, USHORT Size)
{
    USHORT Length;

    if (!ReceiveAll(Socket, Packet, 16))
        return -1;
    Length = *(USHORT *)(Packet + 8);
    if (Length < 16 || Length > Size || !ReceiveAll(Socket, Packet + 16, Length - 16))
        return -1;
    return Packet[2];
}

static SOCKET
Connect(void)
{
    DWORD Timeout = TEST_TIMEOUT;
    struct sockaddr_in Address;
    BYTE Packet[512];
    SOCKET Socket;
    int Type;

    Socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    ok(Socket != INVALID_SOCKET, "socket failed: %d\n", WSAGetLastError());
    if (Socket == INVALID_SOCKET)
        return Socket;
    setsockopt(Socket, SOL_SOCKET, SO_RCVTIMEO, (const char *)&Timeout, sizeof(Timeout));
    memset(&Address, 0, sizeof(Address));
    Address.sin_family = AF_INET;
    Address.sin_port = htons(TEST_PORT);
    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    /* First and last fragment, several calls at once */
    WriteHeader(Packet, PACKET_BIND, 0x13, 72, 1);
    *(USHORT *)(Packet + 16) = 4096;
    *(USHORT *)(Packet + 18) = 4096;
    Packet[24] = 1;
    Packet[30] = 1;
    memcpy(Packet + 32, &InterfaceId, sizeof(InterfaceId));
    memcpy(Packet + 52, &NdrSyntax, sizeof(NdrSyntax));
    Type = -1;
    if (!connect(Socket, (struct sockaddr *)&Address, sizeof(Address)) && SendAll(Socket, Packet, 72))
        Type = ReceivePacket(Socket, Packet, sizeof(Packet));
    ok(Type == PACKET_BIND_ACK, "the server answered the bind with %d\n", Type);
    if (Type != PACKET_BIND_ACK)
    {
        closesocket(Socket);
        return INVALID_SOCKET;
    }
    return Socket;
}

static BOOL
SendCall(SOCKET Socket, ULONG CallId, USHORT Procedure, LONG A, LONG B)
{
    BYTE Packet[32];

    WriteHeader(Packet, PACKET_REQUEST, 0x03, sizeof(Packet), CallId);
    *(ULONG *)(Packet + 16) = 8;
    *(USHORT *)(Packet + 22) = Procedure;
    *(LONG *)(Packet + 24) = A;
    *(LONG *)(Packet + 28) = B;
    return SendAll(Socket, Packet, sizeof(Packet));
}

static void
TestAnswer(USHORT Procedure, LONG A, LONG B, LONG Expected)
{
    BYTE Packet[512] = { 0 };
    SOCKET Socket = Connect();
    int Type;

    if (Socket == INVALID_SOCKET)
        return;
    ok(SendCall(Socket, 2, Procedure, A, B), "send failed: %d\n", WSAGetLastError());
    Type = ReceivePacket(Socket, Packet, sizeof(Packet));
    ok(Type == PACKET_RESPONSE, "procedure %u: packet %d, status %lx\n", Procedure, Type, *(ULONG *)(Packet + 24));
    if (Type == PACKET_RESPONSE)
    {
        ok(*(USHORT *)(Packet + 8) >= 28, "procedure %u: %u bytes\n", Procedure, *(USHORT *)(Packet + 8));
        ok(*(LONG *)(Packet + 24) == Expected, "procedure %u: got %ld\n", Procedure, *(LONG *)(Packet + 24));
    }
    closesocket(Socket);
}

static void
TestOverlappingCalls(void)
{
    long Reply = 0;
    SOCKET Socket;
    DWORD Wait;
    ULONG i;

    for (i = 0; i < _countof(Pending); i++)
    {
        Pending[i].Arrived = CreateEventW(NULL, TRUE, FALSE, NULL);
        Pending[i].Gone = CreateEventW(NULL, TRUE, FALSE, NULL);
    }

    Socket = Connect();
    if (Socket != INVALID_SOCKET)
    {
        ok(SendCall(Socket, 2, 1, 0, NOTIFY_ROUTINE) && SendCall(Socket, 3, 1, 1, NOTIFY_ROUTINE),
           "send failed: %d\n", WSAGetLastError());
        for (i = 0; i < _countof(Pending); i++)
        {
            Wait = WaitForSingleObject(Pending[i].Arrived, TEST_TIMEOUT);
            ok(Wait == WAIT_OBJECT_0, "call %lu did not arrive: %lu\n", i, Wait);
        }
        closesocket(Socket);

        for (i = 0; i < _countof(Pending); i++)
        {
            if (!Pending[i].Async)
                continue;
            Wait = WaitForSingleObject(Pending[i].Gone, TEST_TIMEOUT);
            ok(Wait == WAIT_OBJECT_0, "call %lu got no notification: %lu\n", i, Wait);
            ok(Pending[i].Notified == 1, "call %lu got %ld notifications\n", i, Pending[i].Notified);
        }
        ok(ForeignCount == 0, "%ld notifications had no call\n", ForeignCount);
        ok(!Pending[0].Async || Pending[0].Async != Pending[1].Async, "both calls have the state %p\n",
           Pending[0].Async);
        for (i = 0; i < _countof(Pending); i++)
        {
            if (Pending[i].Async)
                RpcAsyncCompleteCall(Pending[i].Async, &Reply);
        }
    }

    for (i = 0; i < _countof(Pending); i++)
    {
        CloseHandle(Pending[i].Arrived);
        CloseHandle(Pending[i].Gone);
    }
}

/* The handle stays where the routine found it until the call is answered. */
static void
TestBindingPointer(void)
{
    BYTE Packet[512] = { 0 };
    long Reply = 1234;
    RPC_STATUS Status;
    SOCKET Socket;
    DWORD Wait;
    int Type;

    PointerCall.Returned = CreateEventW(NULL, TRUE, FALSE, NULL);
    ok(PointerCall.Returned != NULL, "CreateEventW failed: %lu\n", GetLastError());
    if (!PointerCall.Returned)
        return;
    Socket = Connect();
    if (Socket == INVALID_SOCKET)
    {
        CloseHandle(PointerCall.Returned);
        return;
    }

    ok(SendCall(Socket, 2, 2, 1200, 34), "send failed: %d\n", WSAGetLastError());
    Wait = WaitForSingleObject(PointerCall.Returned, TEST_TIMEOUT);
    ok(Wait == WAIT_OBJECT_0, "the stub did not return: %lu\n", Wait);
    if (Wait == WAIT_OBJECT_0)
    {
        ok(PointerCall.Async != NULL, "the routine was not called\n");
        if (PointerCall.Async)
        {
            if (PointerCall.Binding)
            {
                ok(*PointerCall.Binding == PointerCall.Expected, "the binding is %p, expected %p\n",
                   *PointerCall.Binding, PointerCall.Expected);
            }
            Status = RpcAsyncCompleteCall(PointerCall.Async, &Reply);
            ok(Status == RPC_S_OK, "RpcAsyncCompleteCall returned %ld\n", Status);
            Type = ReceivePacket(Socket, Packet, sizeof(Packet));
            ok(Type == PACKET_RESPONSE, "the server answered with %d\n", Type);
            ok(*(LONG *)(Packet + 24) == 1234, "got %ld\n", *(LONG *)(Packet + 24));
        }
        /* A call that is still on its way uses the event. */
        CloseHandle(PointerCall.Returned);
    }
    closesocket(Socket);
}

typedef struct _UNSUBSCRIPTION
{
    handle_t Binding;
    RPC_STATUS Status[2];
    unsigned long Queued;
} UNSUBSCRIPTION;

static DWORD WINAPI
UnsubscribeThread(void *Context)
{
    UNSUBSCRIPTION *Work = Context;
    unsigned long Queued;

    Work->Status[0] = RpcServerUnsubscribeForNotification(Work->Binding, RpcNotificationClientDisconnect,
                                                          &Work->Queued);
    Work->Status[1] = RpcServerUnsubscribeForNotification(Work->Binding, RpcNotificationClientDisconnect, &Queued);
    return 0;
}

/* The count is to be read before the call is answered, which ends the subscription and the binding. */
static void
TestWorker(ULONG Call, ULONG Expected)
{
    UNSUBSCRIPTION Work = { Pending[Call].Binding, { RPC_S_INTERNAL_ERROR, RPC_S_INTERNAL_ERROR }, 0x5555 };
    HANDLE Thread = CreateThread(NULL, 0, UnsubscribeThread, &Work, 0, NULL);

    ok(Thread != NULL, "CreateThread failed: %lu\n", GetLastError());
    if (!Thread)
        return;
    WaitForSingleObject(Thread, INFINITE);
    CloseHandle(Thread);
    ok(Work.Status[0] == RPC_S_OK, "call %lu: the worker got %ld\n", Call, Work.Status[0]);
    ok(Work.Queued == Expected, "call %lu: %lu notifications, expected %lu\n", Call, Work.Queued, Expected);
    ok(Work.Status[1] != RPC_S_OK, "call %lu: the worker removed two subscriptions\n", Call);
}

/* The routines of two calls on one connection return, and then another thread unsubscribes and answers. */
static void
TestDeferredCalls(void)
{
    BYTE Packet[512] = { 0 };
    BOOL Back = TRUE;
    long Reply = 4321;
    RPC_STATUS Status;
    SOCKET Socket;
    DWORD Wait;
    ULONG i;
    int Type;

    memset(Pending, 0, sizeof(Pending));
    for (i = 0; i < _countof(Pending); i++)
    {
        Pending[i].Arrived = CreateEventW(NULL, TRUE, FALSE, NULL);
        Pending[i].Gone = CreateEventW(NULL, TRUE, FALSE, NULL);
        Pending[i].Returned = CreateEventW(NULL, TRUE, FALSE, NULL);
    }

    Socket = Connect();
    if (Socket != INVALID_SOCKET)
    {
        ok(SendCall(Socket, 2, 1, 0, NOTIFY_EVENT) && SendCall(Socket, 3, 1, 1, NOTIFY_EVENT),
           "send failed: %d\n", WSAGetLastError());
        for (i = 0; i < _countof(Pending); i++)
        {
            Wait = WaitForSingleObject(Pending[i].Returned, 2 * TEST_TIMEOUT);
            ok(Wait == WAIT_OBJECT_0, "the stub of call %lu did not return: %lu\n", i, Wait);
            Back = Back && Wait == WAIT_OBJECT_0 && Pending[i].Async;
        }
        if (Back)
        {
            ok(Pending[0].Binding != Pending[1].Binding, "both calls have the binding %p\n", Pending[0].Binding);

            TestWorker(0, 0);
            Status = RpcAsyncCompleteCall(Pending[0].Async, &Reply);
            ok(Status == RPC_S_OK, "RpcAsyncCompleteCall returned %ld\n", Status);
            Type = ReceivePacket(Socket, Packet, sizeof(Packet));
            ok(Type == PACKET_RESPONSE, "the server answered with %d\n", Type);
            ok(*(LONG *)(Packet + 24) == 4321, "got %ld\n", *(LONG *)(Packet + 24));
        }
        closesocket(Socket);
        if (Back)
        {
            /* The other call still has its subscription. */
            Wait = WaitForSingleObject(Pending[1].Gone, TEST_TIMEOUT);
            ok(Wait == WAIT_OBJECT_0, "the client is gone, but the wait returned %lu\n", Wait);
            Wait = WaitForSingleObject(Pending[0].Gone, 0);
            ok(Wait == WAIT_TIMEOUT, "a removed subscription was used: %lu\n", Wait);
            TestWorker(1, 1);
            Status = RpcAsyncCompleteCall(Pending[1].Async, &Reply);
            ok(Status == RPC_S_OK, "RpcAsyncCompleteCall returned %ld\n", Status);
        }
    }

    /* A call that is still on its way uses the events. */
    for (i = 0; Back && i < _countof(Pending); i++)
    {
        CloseHandle(Pending[i].Arrived);
        CloseHandle(Pending[i].Gone);
        CloseHandle(Pending[i].Returned);
    }
}

START_TEST(ServerCallAll)
{
    static RPC_DISPATCH_FUNCTION Functions[4];
    static RPC_DISPATCH_TABLE DispatchTable = { 3, Functions };
    static RPC_SERVER_INTERFACE Interface;
    static MIDL_STUB_DESC StubDesc;
    static MIDL_SERVER_INFO Server;
#ifdef _WIN64
    static MIDL_SYNTAX_INFO Syntaxes[2] = { { NDR64_SYNTAX }, { NDR_SYNTAX } };
    HMODULE Module = GetModuleHandleW(L"rpcrt4.dll");
#endif
    RPC_STATUS Status;
    WSADATA Data;

    StubDesc.RpcInterfaceInformation = &Interface;
    StubDesc.pfnAllocate = Allocate;
    StubDesc.pfnFree = Release;
    StubDesc.fCheckBounds = 1;
    StubDesc.Version = 0x50002;
    StubDesc.MIDLVersion = 0x8010274;
    StubDesc.mFlags = 1;
    Server.pStubDesc = &StubDesc;
    Server.DispatchTable = Routines;

#ifdef _WIN64
    /* Only the entry for NDR describes the procedures, and it is not the first one. */
    Functions[0] = (RPC_DISPATCH_FUNCTION)GetProcAddress(Module, "NdrServerCallAll");
    Functions[1] = (RPC_DISPATCH_FUNCTION)GetProcAddress(Module, "Ndr64AsyncServerCallAll");
    Syntaxes[1].ProcString = ProcFormat;
    Syntaxes[1].FmtStringOffset = ProcOffsets;
    Syntaxes[1].TypeString = TypeFormat;
    Server.pTransferSyntax = (RPC_SYNTAX_IDENTIFIER *)&NdrSyntax;
    Server.nCount = _countof(Syntaxes);
    Server.pSyntaxInfo = Syntaxes;
#else
    /* 32-bit Windows has no stubs for several syntaxes. */
    Functions[0] = NdrServerCall2;
    Functions[1] = NdrAsyncServerCall;
    StubDesc.pFormatTypes = TypeFormat;
    Server.ProcString = ProcFormat;
    Server.FmtStringOffset = ProcOffsets;
#endif
    ok(Functions[0] && Functions[1], "the server functions are %p and %p\n", Functions[0], Functions[1]);
    if (!Functions[0] || !Functions[1])
        return;

    AsyncStub = Functions[1];
    Functions[1] = DispatchAsync;
    Functions[2] = DispatchAsyncPointer;

    Interface.Length = sizeof(Interface);
    Interface.InterfaceId = InterfaceId;
    Interface.TransferSyntax = NdrSyntax;
    Interface.DispatchTable = &DispatchTable;
    Interface.InterpreterInfo = &Server;
    Interface.Flags = 0x04000000;

    WSAStartup(MAKEWORD(2, 2), &Data);
    Status = RpcServerUseProtseqEpW((RPC_WSTR)L"ncacn_ip_tcp", RPC_C_PROTSEQ_MAX_REQS_DEFAULT, (RPC_WSTR)L"53162",
                                    NULL);
    ok(Status == RPC_S_OK, "RpcServerUseProtseqEpW returned %ld\n", Status);
    Status = RpcServerRegisterIfEx(&Interface, NULL, NULL, RPC_IF_ALLOW_CALLBACKS_WITH_NO_AUTH,
                                   RPC_C_LISTEN_MAX_CALLS_DEFAULT, NULL);
    ok(Status == RPC_S_OK, "RpcServerRegisterIfEx returned %ld\n", Status);
    Status = RpcServerListen(1, RPC_C_LISTEN_MAX_CALLS_DEFAULT, TRUE);
    ok(Status == RPC_S_OK, "RpcServerListen returned %ld\n", Status);

    TestAnswer(0, 1200, 34, 1234);
    ok(AddCount == 1, "the routine ran %ld times\n", AddCount);
    TestAnswer(1, 77, 0, 77);
    TestBindingPointer();
    TestOverlappingCalls();
    TestDeferredCalls();

    Status = RpcMgmtStopServerListening(NULL);
    ok(Status == RPC_S_OK, "RpcMgmtStopServerListening returned %ld\n", Status);
    Status = RpcMgmtWaitServerListen();
    ok(Status == RPC_S_OK, "RpcMgmtWaitServerListen returned %ld\n", Status);
    Status = RpcServerUnregisterIf(&Interface, NULL, TRUE);
    ok(Status == RPC_S_OK, "RpcServerUnregisterIf returned %ld\n", Status);
    WSACleanup();
}
