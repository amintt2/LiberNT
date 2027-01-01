/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Packets of an authenticated RPC connection whose authentication is changed on the way
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <apitest.h>
#include <stdio.h>
#include <winsock2.h>
#include <rpc.h>
#include <rpcdcep.h>

#define PACKET_REQUEST 0
#define PACKET_RESPONSE 2
#define PACKET_FAULT 3
#define PACKET_AUTH3 16
#define HEADER_SIZE 16
#define TRAILER_SIZE 8
#define TEST_EXCEPTION 0xE0001234
#define TIMEOUT_MS 10000

typedef enum _CHANGE
{
    ChangeNothing,
    ChangeStrip, /* no trailer, auth_len 0 */
    ChangeLevel  /* the trailer says RPC_C_AUTHN_LEVEL_NONE */
} CHANGE;

typedef struct _RELAY
{
    SOCKET From;
    SOCKET To;
    PCSTR Name;
} RELAY;

static SOCKET Listener;
static USHORT ServerPort;
static volatile LONG Change, ChangeType, Changed, Executed, Show, DropLogin;

static void __RPC_STUB
Echo(PRPC_MESSAGE Message)
{
    InterlockedIncrement(&Executed);
    Message->BufferLength = 16;
    if (I_RpcGetBuffer(Message) == RPC_S_OK)
        memset(Message->Buffer, 0x5a, 16);
}

static void __RPC_STUB
Raise(PRPC_MESSAGE Message)
{
    InterlockedIncrement(&Executed);
    RpcRaiseException(TEST_EXCEPTION);
}

static RPC_DISPATCH_FUNCTION Functions[] = { Echo, Raise };
static RPC_DISPATCH_TABLE DispatchTable = { ARRAYSIZE(Functions), Functions, 0 };

#define INTERFACE_ID { { 0x2f6e8d13, 0x6a47, 0x4db2, { 0x9b, 0x31, 0xc4, 0x0a, 0x77, 0x5e, 0x12, 0xd8 } }, { 1, 0 } }
#define NDR_SYNTAX { { 0x8a885d04, 0x1ceb, 0x11c9, { 0x9f, 0xe8, 0x08, 0x00, 0x2b, 0x10, 0x48, 0x60 } }, { 2, 0 } }

static RPC_SERVER_INTERFACE Server =
{
    sizeof(RPC_SERVER_INTERFACE), INTERFACE_ID, NDR_SYNTAX, &DispatchTable, 0, NULL, NULL, NULL, 0
};
static RPC_CLIENT_INTERFACE Client =
{
    sizeof(RPC_CLIENT_INTERFACE), INTERFACE_ID, NDR_SYNTAX, NULL, 0, NULL, 0, NULL, 0
};

/* Without it Windows itself refuses calls that have no authentication */
static RPC_STATUS CALLBACK
AllowAll(RPC_IF_HANDLE Interface, void *Context)
{
    return RPC_S_OK;
}

static BOOL
ReceiveAll(SOCKET Socket, PBYTE Data, INT Size)
{
    INT Done;

    for (; Size; Data += Done, Size -= Done)
    {
        Done = recv(Socket, (PCHAR)Data, Size, 0);
        if (Done <= 0)
            return FALSE;
    }
    return TRUE;
}

/* Changes the packet and returns its new length */
static USHORT
ChangePacket(PBYTE Packet, USHORT Length)
{
    USHORT Auth = *(PUSHORT)(Packet + 10);
    PBYTE Trailer = Packet + Length - Auth - TRAILER_SIZE;

    if (Change == ChangeNothing || Packet[2] != ChangeType || !Auth || Length < HEADER_SIZE + TRAILER_SIZE + Auth)
        return Length;
    InterlockedIncrement(&Changed);
    if (Change == ChangeLevel)
    {
        Trailer[1] = RPC_C_AUTHN_LEVEL_NONE;
        return Length;
    }
    Length = (USHORT)(Trailer - Packet - Trailer[2]);
    *(PUSHORT)(Packet + 8) = Length;
    *(PUSHORT)(Packet + 10) = 0;
    return Length;
}

static DWORD WINAPI
RelayThread(PVOID Parameter)
{
    RELAY *Relay = Parameter;
    BYTE *Packet = malloc(0x10000);
    USHORT Length, Auth;

    while (Packet && ReceiveAll(Relay->From, Packet, HEADER_SIZE))
    {
        Length = *(PUSHORT)(Packet + 8);
        Auth = *(PUSHORT)(Packet + 10);
        if (Length < HEADER_SIZE || !ReceiveAll(Relay->From, Packet + HEADER_SIZE, Length - HEADER_SIZE))
            break;
        if (Show)
        {
            if (Auth && Length >= HEADER_SIZE + TRAILER_SIZE + Auth)
            {
                PBYTE Trailer = Packet + Length - Auth - TRAILER_SIZE;

                trace("%s: type %u, flags %02x, %u bytes, auth_len %u, service %u, level %u, pad %u, context %lx\n", Relay->Name,
                      Packet[2], Packet[3], Length, Auth, Trailer[0], Trailer[1], Trailer[2], *(PULONG)(Trailer + 4));
            }
            else
                trace("%s: type %u, flags %02x, %u bytes, auth_len %u\n", Relay->Name, Packet[2], Packet[3], Length, Auth);
        }
        if (DropLogin && Packet[2] == PACKET_AUTH3)
        {
            InterlockedIncrement(&Changed);
            continue;
        }
        Length = ChangePacket(Packet, Length);
        if (send(Relay->To, (PCHAR)Packet, Length, 0) != Length)
            break;
    }
    free(Packet);
    shutdown(Relay->From, SD_BOTH);
    shutdown(Relay->To, SD_BOTH);
    return 0;
}

static DWORD WINAPI
ConnectionThread(PVOID Parameter)
{
    SOCKET Near = (SOCKET)Parameter, Far = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    RELAY Up = { Near, Far, "client" }, Down = { Far, Near, "server" };
    struct sockaddr_in Address = { AF_INET };
    DWORD Timeout = TIMEOUT_MS;
    HANDLE Thread;

    Address.sin_port = htons(ServerPort);
    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    /* A side that says nothing to a changed packet ends the connection too */
    setsockopt(Near, SOL_SOCKET, SO_RCVTIMEO, (PCHAR)&Timeout, sizeof(Timeout));
    setsockopt(Far, SOL_SOCKET, SO_RCVTIMEO, (PCHAR)&Timeout, sizeof(Timeout));
    if (connect(Far, (struct sockaddr *)&Address, sizeof(Address)) == 0)
    {
        Thread = CreateThread(NULL, 0, RelayThread, &Up, 0, NULL);
        RelayThread(&Down);
        WaitForSingleObject(Thread, INFINITE);
        CloseHandle(Thread);
    }
    closesocket(Far);
    closesocket(Near);
    return 0;
}

static DWORD WINAPI
AcceptThread(PVOID Parameter)
{
    SOCKET Accepting = (SOCKET)Parameter, Socket;

    while ((Socket = accept(Accepting, NULL, NULL)) != INVALID_SOCKET)
        CloseHandle(CreateThread(NULL, 0, ConnectionThread, (PVOID)Socket, 0, NULL));
    return 0;
}

/* A socket on a free port of this machine */
static SOCKET
BindSocket(PUSHORT Port)
{
    SOCKET Socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    struct sockaddr_in Address = { AF_INET };
    INT Length = sizeof(Address);

    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(Socket, (struct sockaddr *)&Address, sizeof(Address));
    getsockname(Socket, (struct sockaddr *)&Address, &Length);
    *Port = ntohs(Address.sin_port);
    return Socket;
}

/* A relay on a port of its own */
static SOCKET
StartRelay(PUSHORT Port)
{
    SOCKET Socket = BindSocket(Port);

    ok(listen(Socket, SOMAXCONN) == 0, "listen: %d\n", WSAGetLastError());
    CloseHandle(CreateThread(NULL, 0, AcceptThread, (PVOID)Socket, 0, NULL));
    return Socket;
}

static RPC_STATUS
Call(USHORT Port, ULONG Level, ULONG Operation)
{
    RPC_MESSAGE Message = { 0 };
    RPC_BINDING_HANDLE Binding = NULL;
    RPC_CSTR String;
    RPC_STATUS Status;
    CHAR Endpoint[8];

    sprintf(Endpoint, "%u", Port);
    Status = RpcStringBindingComposeA(NULL, (RPC_CSTR)"ncacn_ip_tcp", (RPC_CSTR)"127.0.0.1", (RPC_CSTR)Endpoint, NULL, &String);
    if (Status != RPC_S_OK)
        return Status;
    Status = RpcBindingFromStringBindingA(String, &Binding);
    RpcStringFreeA(&String);
    if (Status != RPC_S_OK)
        return Status;
    Status = RpcBindingSetAuthInfoA(Binding, NULL, Level, RPC_C_AUTHN_WINNT, NULL, RPC_C_AUTHZ_NONE);
    if (Status == RPC_S_OK)
    {
        Message.Handle = Binding;
        Message.DataRepresentation = 0x10;
        Message.BufferLength = 16;
        Message.ProcNum = Operation;
        Message.RpcInterfaceInformation = &Client;
        Status = I_RpcGetBuffer(&Message);
    }
    if (Status == RPC_S_OK)
    {
        memset(Message.Buffer, 0xa5, 16);
        Status = I_RpcSendReceive(&Message);
        if (Status == RPC_S_OK)
            I_RpcFreeBuffer(&Message);
    }
    RpcBindingFree(&Binding);
    return Status;
}

static VOID
TestChange(USHORT Port, ULONG Level, LONG Type, CHANGE Kind)
{
    static const PCSTR Kinds[] = { "nothing", "no trailer", "level NONE" };
    LONG Before = Executed;
    RPC_STATUS Status;
    BOOL Accepted;

    ChangeType = Type;
    Changed = 0;
    Change = Kind;
    Status = Call(Port, Level, Type == PACKET_FAULT);
    Change = ChangeNothing;
    if (!Changed)
    {
        trace("level %lu, type %ld, %s: no packet with a trailer, status %ld\n", Level, Type, Kinds[Kind], Status);
        return;
    }
    if (Type == PACKET_REQUEST)
        Accepted = Executed != Before;
    else
        Accepted = Status == (Type == PACKET_FAULT ? TEST_EXCEPTION : RPC_S_OK);
    /* Not decided by this test: what Windows does here is what has to be known */
    if (Type == PACKET_FAULT || Level == RPC_C_AUTHN_LEVEL_CONNECT)
        trace("MEASURED level %lu, type %ld, %s: %s, status %ld\n", Level, Type, Kinds[Kind], Accepted ? "accepted" : "refused", Status);
    else
        ok(!Accepted, "level %lu, type %ld, %s: accepted, status %ld\n", Level, Type, Kinds[Kind], Status);
}

/* The last packet of the login does not arrive, so the server does not know who calls */
static VOID
TestUnfinishedLogin(USHORT Port, ULONG Level)
{
    LONG Before = Executed;
    RPC_STATUS Status;

    Changed = 0;
    DropLogin = TRUE;
    Status = Call(Port, Level, 0);
    DropLogin = FALSE;
    ok(Changed != 0, "level %lu: the login has no third packet\n", Level);
    if (!Changed)
        return;
    ok(Status != RPC_S_OK, "level %lu, unfinished login: %ld\n", Level, Status);
    ok(Executed == Before, "level %lu, unfinished login: the call ran\n", Level);
    if (is_reactos())
        ok(Status == ERROR_ACCESS_DENIED, "level %lu, unfinished login: %ld\n", Level, Status);
}

START_TEST(AuthTrailer)
{
    static const LONG Types[] = { PACKET_REQUEST, PACKET_RESPONSE, PACKET_FAULT };
    SOCKET Fresh[RPC_C_AUTHN_LEVEL_PKT_PRIVACY + 1] = { 0 };
    ULONG Level, Index;
    USHORT Port, FreshPort;
    CHAR Endpoint[8];
    WSADATA Data;
    RPC_STATUS Status;
    SOCKET Socket;

    ok(WSAStartup(MAKEWORD(2, 2), &Data) == 0, "WSAStartup failed\n");
    Socket = BindSocket(&ServerPort);
    closesocket(Socket);
    sprintf(Endpoint, "%u", ServerPort);
    Status = RpcServerUseProtseqEpA((RPC_CSTR)"ncacn_ip_tcp", RPC_C_PROTSEQ_MAX_REQS_DEFAULT, (RPC_CSTR)Endpoint, NULL);
    ok(Status == RPC_S_OK, "RpcServerUseProtseqEp: %ld\n", Status);
    Status = RpcServerRegisterAuthInfoA(NULL, RPC_C_AUTHN_WINNT, NULL, NULL);
    ok(Status == RPC_S_OK, "RpcServerRegisterAuthInfo: %ld\n", Status);
    Status = RpcServerRegisterIf2(&Server, NULL, NULL, RPC_IF_ALLOW_CALLBACKS_WITH_NO_AUTH, RPC_C_LISTEN_MAX_CALLS_DEFAULT,
                                  (unsigned int)-1, AllowAll);
    ok(Status == RPC_S_OK, "RpcServerRegisterIf2: %ld\n", Status);
    Status = RpcServerListen(1, RPC_C_LISTEN_MAX_CALLS_DEFAULT, TRUE);
    ok(Status == RPC_S_OK, "RpcServerListen: %ld\n", Status);
    if (Status != RPC_S_OK)
        return;

    Listener = StartRelay(&Port);

    for (Level = RPC_C_AUTHN_LEVEL_CONNECT; Level <= RPC_C_AUTHN_LEVEL_PKT_PRIVACY; Level++)
    {
        /* The packets as they are: which ones have a trailer, and of what level */
        trace("level %lu\n", Level);
        Show = TRUE;
        Status = Call(Port, Level, 0);
        ok(Status == RPC_S_OK, "level %lu: %ld\n", Level, Status);
        if (Status == RPC_S_OK)
        {
            Status = Call(Port, Level, 1);
            ok(Status == TEST_EXCEPTION, "level %lu, exception: %ld\n", Level, Status);
        }
        Show = FALSE;
        if (Status != TEST_EXCEPTION)
            continue;
        for (Index = 0; Index < ARRAYSIZE(Types); Index++)
        {
            TestChange(Port, Level, Types[Index], ChangeStrip);
            TestChange(Port, Level, Types[Index], ChangeLevel);
        }
        Status = Call(Port, Level, 0);
        ok(Status == RPC_S_OK, "level %lu, afterwards: %ld\n", Level, Status);
        /* The client keeps connections that have logged in, so this one needs an endpoint it does not know */
        Fresh[Level] = StartRelay(&FreshPort);
        TestUnfinishedLogin(FreshPort, Level);
    }

    closesocket(Listener);
    /* Closed only now, so that no later level gets the port again */
    for (Level = RPC_C_AUTHN_LEVEL_CONNECT; Level <= RPC_C_AUTHN_LEVEL_PKT_PRIVACY; Level++)
    {
        if (Fresh[Level])
            closesocket(Fresh[Level]);
    }
    RpcMgmtStopServerListening(NULL);
    RpcMgmtWaitServerListen();
    RpcServerUnregisterIf(&Server, NULL, FALSE);
}
