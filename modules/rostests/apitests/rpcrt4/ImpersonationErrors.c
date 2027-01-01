/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test that a server never takes itself for a client that it cannot impersonate
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <apitest.h>
#include <stdio.h>
#include <rpc.h>
#include <rpcdcep.h>

#define ENDPOINT "\\pipe\\LiberNTImpersonationErrors"
#define PACKET_REQUEST 0
#define PACKET_RESPONSE 2
#define PACKET_BIND 11
#define PACKET_BIND_ACK 12
#define BIND_SIZE 72
#define NO_LEVEL 0xffff

/* What the server sees in a call */
typedef struct
{
    ULONG TokenBefore;  /* OpenThreadToken before the impersonation */
    LONG Impersonate;
    ULONG TokenInside;
    ULONG Level;
    ULONG SameUser;
    LONG Revert;
    ULONG TokenAfter;
    ULONG ThreadId;
} REPORT;

typedef union { TOKEN_USER User; BYTE Space[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]; } USER_BUFFER;

/* Read before any impersonation: a thread that only identifies its client cannot open the process token */
static USER_BUFFER ProcessUser;

static BOOL
ReadProcessUser(VOID)
{
    HANDLE Token;
    DWORD Size;
    BOOL Result;

    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &Token))
        return FALSE;
    Result = GetTokenInformation(Token, TokenUser, &ProcessUser, sizeof(ProcessUser), &Size);
    CloseHandle(Token);
    return Result;
}

static ULONG
QueryThreadToken(PULONG Level, PULONG SameUser)
{
    USER_BUFFER Client;
    SECURITY_IMPERSONATION_LEVEL Found;
    HANDLE Token;
    DWORD Size;

    if (!OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &Token))
        return GetLastError();
    if (Level && GetTokenInformation(Token, TokenImpersonationLevel, &Found, sizeof(Found), &Size))
        *Level = Found;
    if (SameUser)
    {
        *SameUser = GetTokenInformation(Token, TokenUser, &Client, sizeof(Client), &Size) &&
                    EqualSid(Client.User.User.Sid, ProcessUser.User.User.Sid);
    }
    CloseHandle(Token);
    return ERROR_SUCCESS;
}

static void
Answer(PRPC_MESSAGE Message, BOOL GoBack)
{
    REPORT Report = { 0 };

    Report.Level = NO_LEVEL;
    Report.ThreadId = GetCurrentThreadId();
    Report.TokenBefore = QueryThreadToken(NULL, NULL);
    Report.Impersonate = RpcImpersonateClient(NULL);
    Report.TokenInside = QueryThreadToken(&Report.Level, &Report.SameUser);
    if (GoBack)
    {
        Report.Revert = RpcRevertToSelf();
        Report.TokenAfter = QueryThreadToken(NULL, NULL);
    }
    Message->BufferLength = sizeof(Report);
    if (I_RpcGetBuffer(Message) == RPC_S_OK)
        memcpy(Message->Buffer, &Report, sizeof(Report));
}

static void __RPC_STUB Ask(PRPC_MESSAGE Message) { Answer(Message, TRUE); }
static void __RPC_STUB Stay(PRPC_MESSAGE Message) { Answer(Message, FALSE); }

static RPC_DISPATCH_FUNCTION Functions[] = { Ask, Stay };
static RPC_DISPATCH_TABLE DispatchTable = { ARRAYSIZE(Functions), Functions, 0 };

#define INTERFACE_ID { { 0x61c0a9f4, 0x0d2e, 0x4b87, { 0x8f, 0x15, 0x3e, 0xa6, 0xc2, 0x70, 0x9b, 0x44 } }, { 1, 0 } }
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

static VOID
FillHeader(PBYTE Packet, BYTE Type, USHORT Length)
{
    Packet[0] = 5;
    Packet[2] = Type;
    Packet[3] = 3; /* first and last fragment */
    Packet[4] = 0x10; /* little endian */
    *(PUSHORT)(Packet + 8) = Length;
    *(PULONG)(Packet + 12) = 1;
}

/* A client of the pipe that allows this much. Raw packets, so that no login replaces the identity of the pipe. */
static BOOL
CallPipe(DWORD Flags, USHORT Operation, REPORT *Report)
{
    BYTE Packet[BIND_SIZE] = { 0 }, Reply[512] = { 0 };
    DWORD Mode = PIPE_READMODE_MESSAGE, Done = 0;
    BOOL Result = FALSE;
    HANDLE Pipe;

    WaitNamedPipeA("\\\\." ENDPOINT, 5000);
    Pipe = CreateFileA("\\\\." ENDPOINT, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, SECURITY_SQOS_PRESENT | Flags, NULL);
    ok(Pipe != INVALID_HANDLE_VALUE, "flags %lx: CreateFile: %lu\n", Flags, GetLastError());
    if (Pipe == INVALID_HANDLE_VALUE)
        return FALSE;
    SetNamedPipeHandleState(Pipe, &Mode, NULL, NULL);

    FillHeader(Packet, PACKET_BIND, BIND_SIZE);
    *(PUSHORT)(Packet + 16) = *(PUSHORT)(Packet + 18) = 0x16d0;
    Packet[24] = 1; /* one context with one syntax */
    Packet[30] = 1;
    memcpy(Packet + 32, &Server.InterfaceId, sizeof(Server.InterfaceId));
    memcpy(Packet + 52, &Server.TransferSyntax, sizeof(Server.TransferSyntax));
    if (TransactNamedPipe(Pipe, Packet, BIND_SIZE, Reply, sizeof(Reply), &Done, NULL) && Reply[2] == PACKET_BIND_ACK)
    {
        memset(Packet, 0, sizeof(Packet));
        FillHeader(Packet, PACKET_REQUEST, 24);
        *(PUSHORT)(Packet + 22) = Operation;
        if (TransactNamedPipe(Pipe, Packet, 24, Reply, sizeof(Reply), &Done, NULL) && Reply[2] == PACKET_RESPONSE &&
            Done >= 24 + sizeof(*Report))
        {
            memcpy(Report, Reply + 24, sizeof(*Report));
            Result = TRUE;
        }
    }
    ok(Result, "flags %lx: no answer, type %u, %lu bytes, error %lu\n", Flags, Reply[2], Done, GetLastError());
    CloseHandle(Pipe);
    return Result;
}

/* A client without login over TCP: there is nobody to impersonate */
static BOOL
CallSocket(RPC_CSTR Endpoint, REPORT *Report)
{
    RPC_MESSAGE Message = { 0 };
    RPC_BINDING_HANDLE Binding = NULL;
    RPC_CSTR String;
    RPC_STATUS Status;
    BOOL Result = FALSE;

    Status = RpcStringBindingComposeA(NULL, (RPC_CSTR)"ncacn_ip_tcp", (RPC_CSTR)"127.0.0.1", Endpoint, NULL, &String);
    ok(Status == RPC_S_OK, "RpcStringBindingCompose: %ld\n", Status);
    if (Status != RPC_S_OK)
        return FALSE;
    Status = RpcBindingFromStringBindingA(String, &Binding);
    RpcStringFreeA(&String);
    ok(Status == RPC_S_OK, "RpcBindingFromStringBinding: %ld\n", Status);
    if (Status != RPC_S_OK)
        return FALSE;
    Message.Handle = Binding;
    Message.DataRepresentation = 0x10;
    Message.BufferLength = 16;
    Message.RpcInterfaceInformation = &Client;
    Status = I_RpcGetBuffer(&Message);
    if (Status == RPC_S_OK)
    {
        memset(Message.Buffer, 0, 16);
        Status = I_RpcSendReceive(&Message);
    }
    ok(Status == RPC_S_OK, "the call over TCP: %ld\n", Status);
    if (Status == RPC_S_OK)
    {
        Result = Message.BufferLength >= sizeof(*Report);
        ok(Result, "%u bytes\n", Message.BufferLength);
        if (Result)
            memcpy(Report, Message.Buffer, sizeof(*Report));
        I_RpcFreeBuffer(&Message);
    }
    RpcBindingFree(&Binding);
    return Result;
}

START_TEST(ImpersonationErrors)
{
    RPC_BINDING_VECTOR *Bindings = NULL;
    RPC_CSTR String, Protocol, Port = NULL;
    REPORT Report;
    RPC_STATUS Status;
    ULONG Index, Other, Reused = 0, Threads[20];

    if (!ReadProcessUser())
    {
        ok(FALSE, "the user of the process: %lu\n", GetLastError());
        return;
    }

    /* An error without a status of its own must not look like success */
    ok_hex(I_RpcMapWin32Status(RPC_S_SEC_PKG_ERROR), (LONG)0xc0000001); /* STATUS_UNSUCCESSFUL */

    Status = RpcServerUseProtseqEpA((RPC_CSTR)"ncacn_np", RPC_C_PROTSEQ_MAX_REQS_DEFAULT, (RPC_CSTR)ENDPOINT, NULL);
    ok(Status == RPC_S_OK, "RpcServerUseProtseqEp: %ld\n", Status);
    Status = RpcServerUseProtseqA((RPC_CSTR)"ncacn_ip_tcp", RPC_C_PROTSEQ_MAX_REQS_DEFAULT, NULL);
    ok(Status == RPC_S_OK, "RpcServerUseProtseq: %ld\n", Status);
    Status = RpcServerRegisterIf2(&Server, NULL, NULL, RPC_IF_ALLOW_CALLBACKS_WITH_NO_AUTH, RPC_C_LISTEN_MAX_CALLS_DEFAULT,
                                  (unsigned int)-1, AllowAll);
    ok(Status == RPC_S_OK, "RpcServerRegisterIf2: %ld\n", Status);
    Status = RpcServerListen(1, RPC_C_LISTEN_MAX_CALLS_DEFAULT, TRUE);
    ok(Status == RPC_S_OK, "RpcServerListen: %ld\n", Status);
    if (Status != RPC_S_OK)
        return;

    if (CallPipe(SECURITY_IMPERSONATION, 0, &Report))
    {
        ok(Report.Impersonate == RPC_S_OK, "impersonate: %ld\n", Report.Impersonate);
        ok(Report.TokenInside == ERROR_SUCCESS && Report.Level == SecurityImpersonation && Report.SameUser,
           "impersonate: error %lu, level %lu, same user %lu\n", Report.TokenInside, Report.Level, Report.SameUser);
        ok(Report.Revert == RPC_S_OK, "impersonate: RpcRevertToSelf: %ld\n", Report.Revert);
        ok(Report.TokenAfter == ERROR_NO_TOKEN, "impersonate: the thread keeps a token: %lu\n", Report.TokenAfter);
    }
    if (CallPipe(SECURITY_IDENTIFICATION, 0, &Report))
    {
        ok(Report.Impersonate == RPC_S_OK, "identify: %ld\n", Report.Impersonate);
        ok(Report.TokenInside == ERROR_SUCCESS && Report.Level == SecurityIdentification && Report.SameUser,
           "identify: error %lu, level %lu, same user %lu\n", Report.TokenInside, Report.Level, Report.SameUser);
        ok(Report.TokenAfter == ERROR_NO_TOKEN, "identify: the thread keeps a token: %lu\n", Report.TokenAfter);
    }
    /* Either an error, or a token that says nothing. Success without a token would be the server itself. */
    if (CallPipe(SECURITY_ANONYMOUS, 0, &Report))
    {
        trace("anonymous: RpcImpersonateClient %ld, OpenThreadToken %lu\n", Report.Impersonate, Report.TokenInside);
        ok(Report.TokenInside != ERROR_SUCCESS, "anonymous: the server has a token, same user %lu\n", Report.SameUser);
        ok((Report.Impersonate == RPC_S_OK) == (Report.TokenInside != ERROR_NO_TOKEN),
           "anonymous: RpcImpersonateClient %ld, OpenThreadToken %lu\n", Report.Impersonate, Report.TokenInside);
        ok(Report.TokenAfter == ERROR_NO_TOKEN, "anonymous: the thread keeps a token: %lu\n", Report.TokenAfter);
    }

    /* A call that does not go back leaves nothing to the next one. The threads are shared, so try some. */
    for (Index = 0; Index < ARRAYSIZE(Threads); Index++)
    {
        if (!CallPipe(SECURITY_IMPERSONATION, 1, &Report))
            break;
        ok(Report.TokenBefore == ERROR_NO_TOKEN, "call %lu starts with the token of another: %lu\n", Index, Report.TokenBefore);
        ok(Report.Impersonate == RPC_S_OK && Report.TokenInside == ERROR_SUCCESS, "call %lu does not impersonate: %ld, %lu\n", Index,
           Report.Impersonate, Report.TokenInside);
        for (Other = 0; Other < Index && Threads[Other] != Report.ThreadId; Other++);
        Reused += Other < Index;
        Threads[Index] = Report.ThreadId;
        trace("call %lu on thread %lx\n", Index, Report.ThreadId);
    }
    if (!Reused)
        skip("no thread served two calls\n");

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
    if (Port && CallSocket(Port, &Report))
    {
        ok(Report.Impersonate != RPC_S_OK, "TCP without login: impersonated\n");
        ok(Report.TokenInside == ERROR_NO_TOKEN, "TCP without login: a token: %lu\n", Report.TokenInside);
    }
    if (Port)
        RpcStringFreeA(&Port);

    RpcMgmtStopServerListening(NULL);
    RpcMgmtWaitServerListen();
    RpcServerUnregisterIf(&Server, NULL, FALSE);
}
