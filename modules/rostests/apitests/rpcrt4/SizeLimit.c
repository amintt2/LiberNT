/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the largest request that an RPC server takes, and from whom
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <apitest.h>
#include <rpc.h>
#include <rpcdcep.h>

#define SMALL_LIMIT 1000
#define FRAGMENTED_LIMIT 20000 /* several fragments */
/* Ours for clients that have not logged in to an interface without a limit. Windows documents none. */
#define DEFAULT_LIMIT 0x400000
#define PIPE_ENDPOINT "\\pipe\\LiberNTSizeLimit"
#define LOCAL_ENDPOINT "LiberNTSizeLimit"

static void __RPC_STUB
Count(PRPC_MESSAGE Message)
{
    ULONG Length = Message->BufferLength;

    Message->BufferLength = sizeof(Length);
    if (I_RpcGetBuffer(Message) == RPC_S_OK)
        *(PULONG)Message->Buffer = Length;
}

/* Whether the login says who the client is. Without credentials of the network it is anonymous. */
static void __RPC_STUB
Identify(PRPC_MESSAGE Message)
{
    union { TOKEN_USER User; BYTE Space[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]; } Client;
    ULONG Known = FALSE;
    HANDLE Token;
    DWORD Size;

    if (RpcImpersonateClient(NULL) == RPC_S_OK)
    {
        if (OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &Token))
        {
            Known = GetTokenInformation(Token, TokenUser, &Client, sizeof(Client), &Size) &&
                    !IsWellKnownSid(Client.User.User.Sid, WinAnonymousSid);
            CloseHandle(Token);
        }
        RpcRevertToSelf();
    }
    Message->BufferLength = sizeof(Known);
    if (I_RpcGetBuffer(Message) == RPC_S_OK)
        *(PULONG)Message->Buffer = Known;
}

static RPC_DISPATCH_FUNCTION Functions[] = { Count, Identify };
static RPC_DISPATCH_TABLE DispatchTable = { ARRAYSIZE(Functions), Functions, 0 };

#define INTERFACE_ID(Number) { { 0xd3475a10 + Number, 0x58be, 0x4c06, { 0x9d, 0x72, 0x10, 0xe8, 0x3b, 0xf5, 0x6a, 0xc1 } }, { 1, 0 } }
#define NDR_SYNTAX { { 0x8a885d04, 0x1ceb, 0x11c9, { 0x9f, 0xe8, 0x08, 0x00, 0x2b, 0x10, 0x48, 0x60 } }, { 2, 0 } }
#define SERVER(Number) { sizeof(RPC_SERVER_INTERFACE), INTERFACE_ID(Number), NDR_SYNTAX, &DispatchTable, 0, NULL, NULL, NULL, 0 }
#define CLIENT(Number) { sizeof(RPC_CLIENT_INTERFACE), INTERFACE_ID(Number), NDR_SYNTAX, NULL, 0, NULL, 0, NULL, 0 }

enum { Limited, NoneGiven, Unlimited, Fragmented, INTERFACES };
static RPC_SERVER_INTERFACE Servers[INTERFACES] = { SERVER(0), SERVER(1), SERVER(2), SERVER(3) };
static RPC_CLIENT_INTERFACE Clients[INTERFACES] = { CLIENT(0), CLIENT(1), CLIENT(2), CLIENT(3) };

/* Without it Windows itself refuses calls that have no authentication */
static RPC_STATUS CALLBACK
AllowAll(RPC_IF_HANDLE Interface, void *Context)
{
    return RPC_S_OK;
}

static RPC_STATUS
Call(RPC_BINDING_HANDLE Binding, ULONG Interface, ULONG Size)
{
    RPC_MESSAGE Message = { 0 };
    RPC_STATUS Status;

    Message.Handle = Binding;
    Message.DataRepresentation = 0x10;
    Message.BufferLength = Size;
    Message.RpcInterfaceInformation = &Clients[Interface];
    Status = I_RpcGetBuffer(&Message);
    if (Status != RPC_S_OK)
        return Status;
    memset(Message.Buffer, 0x5a, Size);
    Status = I_RpcSendReceive(&Message);
    if (Status == RPC_S_OK)
    {
        ok(Message.BufferLength >= sizeof(ULONG) && *(PULONG)Message.Buffer >= Size && *(PULONG)Message.Buffer < Size + 16,
           "interface %lu: not all of %lu bytes arrived\n", Interface, Size);
        if (is_reactos())
            ok(*(PULONG)Message.Buffer == Size, "interface %lu: %lu bytes, padding included: %lu\n", Interface, Size, *(PULONG)Message.Buffer);
        I_RpcFreeBuffer(&Message);
    }
    return Status;
}

static BOOL
IsKnown(RPC_BINDING_HANDLE Binding)
{
    RPC_MESSAGE Message = { 0 };
    RPC_STATUS Status;
    BOOL Known = FALSE;

    Message.Handle = Binding;
    Message.DataRepresentation = 0x10;
    Message.BufferLength = 8;
    Message.ProcNum = 1;
    Message.RpcInterfaceInformation = &Clients[NoneGiven];
    Status = I_RpcGetBuffer(&Message);
    if (Status == RPC_S_OK)
    {
        memset(Message.Buffer, 0, 8);
        Status = I_RpcSendReceive(&Message);
    }
    ok(Status == RPC_S_OK, "who is the client: %ld\n", Status);
    if (Status == RPC_S_OK)
    {
        Known = Message.BufferLength >= sizeof(ULONG) && *(PULONG)Message.Buffer;
        I_RpcFreeBuffer(&Message);
    }
    return Known;
}

static RPC_BINDING_HANDLE
Bind(PCSTR Protocol, PCSTR Address, PCSTR Endpoint, BOOL Login)
{
    RPC_BINDING_HANDLE Binding = NULL;
    RPC_STATUS Status;
    RPC_CSTR String;

    Status = RpcStringBindingComposeA(NULL, (RPC_CSTR)Protocol, (RPC_CSTR)Address, (RPC_CSTR)Endpoint, NULL, &String);
    ok(Status == RPC_S_OK, "%s: RpcStringBindingCompose: %ld\n", Protocol, Status);
    if (Status != RPC_S_OK)
        return NULL;
    Status = RpcBindingFromStringBindingA(String, &Binding);
    RpcStringFreeA(&String);
    ok(Status == RPC_S_OK, "%s: RpcBindingFromStringBinding: %ld\n", Protocol, Status);
    if (Status == RPC_S_OK && Login)
    {
        Status = RpcBindingSetAuthInfoA(Binding, NULL, RPC_C_AUTHN_LEVEL_PKT_INTEGRITY, RPC_C_AUTHN_WINNT, NULL, RPC_C_AUTHZ_NONE);
        ok(Status == RPC_S_OK, "%s: RpcBindingSetAuthInfo: %ld\n", Protocol, Status);
    }
    return Binding;
}

/* One byte less, exactly the limit and one byte more. The documentation does not say whether Windows rounds. */
static VOID
TestBoundary(RPC_BINDING_HANDLE Binding, ULONG Interface, ULONG Size, BOOL Limit)
{
    RPC_STATUS Status, Expected;
    ULONG Index;

    for (Index = 0; Index < 3; Index++)
    {
        Status = Call(Binding, Interface, Size - 1 + Index);
        Expected = Limit && Index == 2 ? ERROR_ACCESS_DENIED : RPC_S_OK;
        trace("MEASURED limit %lu, %lu bytes: %ld\n", Size, Size - 1 + Index, Status);
        if (is_reactos())
            ok(Status == Expected, "limit %lu, %lu bytes: %ld, expected %ld\n", Size, Size - 1 + Index, Status, Expected);
    }
}

static VOID
TestClient(PCSTR Protocol, PCSTR Address, PCSTR Endpoint, BOOL Login, ULONG Limit, ULONG Default)
{
    const ULONG Large = DEFAULT_LIMIT + 0x100000;
    RPC_BINDING_HANDLE Binding = Bind(Protocol, Address, Endpoint, Login);
    RPC_STATUS Status;

    if (!Binding)
        return;
    winetest_push_context("%s, login %d", Protocol, Login);

    if (Login && !IsKnown(Binding))
    {
        trace("the login is anonymous, the default limit applies\n");
        Default = TRUE;
    }

    TestBoundary(Binding, Limited, SMALL_LIMIT, Limit);
    TestBoundary(Binding, Fragmented, FRAGMENTED_LIMIT, Limit);
    Status = Call(Binding, Limited, SMALL_LIMIT - 16);
    ok(Status == RPC_S_OK, "below the limit: %ld\n", Status);
    Status = Call(Binding, Limited, SMALL_LIMIT + 8);
    ok(Status == (Limit ? ERROR_ACCESS_DENIED : RPC_S_OK), "just above the limit: %ld\n", Status);
    Status = Call(Binding, Limited, 100 * SMALL_LIMIT);
    ok(Status == (Limit ? ERROR_ACCESS_DENIED : RPC_S_OK), "far above the limit: %ld\n", Status);
    Status = Call(Binding, Limited, 8);
    ok(Status == RPC_S_OK, "a small call afterwards: %ld\n", Status);

    Status = Call(Binding, NoneGiven, DEFAULT_LIMIT - 16);
    ok(Status == RPC_S_OK, "no limit given, below ours: %ld\n", Status);
    Status = Call(Binding, NoneGiven, Large);
    if (Default)
        trace("MEASURED no limit given, no login, %lu bytes: %ld\n", Large, Status);
    else
        ok(Status == RPC_S_OK, "no limit given, large: %ld\n", Status);
    if (Default && is_reactos())
        ok(Status == ERROR_ACCESS_DENIED, "no limit given, no login, large: %ld\n", Status);
    Status = Call(Binding, NoneGiven, 8);
    ok(Status == RPC_S_OK, "a small call afterwards: %ld\n", Status);

    Status = Call(Binding, Unlimited, Large);
    ok(Status == RPC_S_OK, "without a limit: %ld\n", Status);

    winetest_pop_context();
    RpcBindingFree(&Binding);
}

START_TEST(SizeLimit)
{
    RPC_BINDING_VECTOR *Bindings = NULL;
    RPC_CSTR String, Protocol, Port = NULL;
    RPC_STATUS Status;
    ULONG Index;

    Status = RpcServerUseProtseqA((RPC_CSTR)"ncacn_ip_tcp", RPC_C_PROTSEQ_MAX_REQS_DEFAULT, NULL);
    ok(Status == RPC_S_OK, "RpcServerUseProtseq: %ld\n", Status);
    Status = RpcServerUseProtseqEpA((RPC_CSTR)"ncacn_np", RPC_C_PROTSEQ_MAX_REQS_DEFAULT, (RPC_CSTR)PIPE_ENDPOINT, NULL);
    ok(Status == RPC_S_OK, "RpcServerUseProtseqEp, pipe: %ld\n", Status);
    Status = RpcServerUseProtseqEpA((RPC_CSTR)"ncalrpc", RPC_C_PROTSEQ_MAX_REQS_DEFAULT, (RPC_CSTR)LOCAL_ENDPOINT, NULL);
    ok(Status == RPC_S_OK, "RpcServerUseProtseqEp, local: %ld\n", Status);
    Status = RpcServerRegisterAuthInfoA(NULL, RPC_C_AUTHN_WINNT, NULL, NULL);
    ok(Status == RPC_S_OK, "RpcServerRegisterAuthInfo: %ld\n", Status);
    Status = RpcServerRegisterIf2(&Servers[Limited], NULL, NULL, RPC_IF_ALLOW_CALLBACKS_WITH_NO_AUTH,
                                  RPC_C_LISTEN_MAX_CALLS_DEFAULT, SMALL_LIMIT, AllowAll);
    ok(Status == RPC_S_OK, "RpcServerRegisterIf2: %ld\n", Status);
    Status = RpcServerRegisterIf2(&Servers[Fragmented], NULL, NULL, RPC_IF_ALLOW_CALLBACKS_WITH_NO_AUTH,
                                  RPC_C_LISTEN_MAX_CALLS_DEFAULT, FRAGMENTED_LIMIT, AllowAll);
    ok(Status == RPC_S_OK, "RpcServerRegisterIf2: %ld\n", Status);
    Status = RpcServerRegisterIfEx(&Servers[NoneGiven], NULL, NULL, RPC_IF_ALLOW_CALLBACKS_WITH_NO_AUTH,
                                   RPC_C_LISTEN_MAX_CALLS_DEFAULT, AllowAll);
    ok(Status == RPC_S_OK, "RpcServerRegisterIfEx: %ld\n", Status);
    Status = RpcServerRegisterIf2(&Servers[Unlimited], NULL, NULL, RPC_IF_ALLOW_CALLBACKS_WITH_NO_AUTH,
                                  RPC_C_LISTEN_MAX_CALLS_DEFAULT, (unsigned int)-1, AllowAll);
    ok(Status == RPC_S_OK, "RpcServerRegisterIf2: %ld\n", Status);
    Status = RpcServerListen(1, RPC_C_LISTEN_MAX_CALLS_DEFAULT, TRUE);
    ok(Status == RPC_S_OK, "RpcServerListen: %ld\n", Status);
    if (Status != RPC_S_OK)
        return;

    Status = RpcServerInqBindings(&Bindings);
    ok(Status == RPC_S_OK, "RpcServerInqBindings: %ld\n", Status);
    for (Index = 0; Status == RPC_S_OK && !Port && Index < Bindings->Count; Index++)
    {
        if (RpcBindingToStringBindingA(Bindings->BindingH[Index], &String) != RPC_S_OK)
            continue;
        if (RpcStringBindingParseA(String, NULL, &Protocol, NULL, &Port, NULL) == RPC_S_OK)
        {
            if (strcmp((PCSTR)Protocol, "ncacn_ip_tcp"))
                RpcStringFreeA(&Port);
            RpcStringFreeA(&Protocol);
        }
        RpcStringFreeA(&String);
    }
    if (Bindings)
        RpcBindingVectorFree(&Bindings);
    ok(Port != NULL, "no endpoint for TCP\n");
    if (Port)
    {
        TestClient("ncacn_ip_tcp", "127.0.0.1", (PCSTR)Port, FALSE, TRUE, TRUE);
        TestClient("ncacn_ip_tcp", "127.0.0.1", (PCSTR)Port, TRUE, TRUE, FALSE);
        RpcStringFreeA(&Port);
    }
    /* The pipe knows its client without a login, and local calls have no limit at all */
    TestClient("ncacn_np", NULL, PIPE_ENDPOINT, FALSE, TRUE, FALSE);
    TestClient("ncalrpc", NULL, LOCAL_ENDPOINT, FALSE, FALSE, FALSE);

    RpcMgmtStopServerListening(NULL);
    RpcMgmtWaitServerListen();
    for (Index = 0; Index < INTERFACES; Index++)
        RpcServerUnregisterIf(&Servers[Index], NULL, FALSE);
}
