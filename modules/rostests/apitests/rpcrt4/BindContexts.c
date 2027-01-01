/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A bind packet whose context elements are cut off is refused
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <apitest.h>
#include <rpc.h>
#include <rpcdcep.h>

#define ENDPOINT "\\pipe\\LiberNTBindContexts"
#define PACKET_BIND 11
#define PACKET_BIND_ACK 12
#define HEADER_SIZE 28
#define ELEMENT_SIZE 24
#define SYNTAX_SIZE 20

C_ASSERT(sizeof(RPC_SYNTAX_IDENTIFIER) == SYNTAX_SIZE);

static RPC_DISPATCH_TABLE DispatchTable = { 0, NULL, 0 };
static RPC_SERVER_INTERFACE Interface =
{
    sizeof(RPC_SERVER_INTERFACE),
    { { 0x8a1f6c20, 0x37d5, 0x4c19, { 0xb4, 0x0e, 0x5d, 0x92, 0x71, 0xea, 0x36, 0xcf } }, { 1, 0 } },
    { { 0x8a885d04, 0x1ceb, 0x11c9, { 0x9f, 0xe8, 0x08, 0x00, 0x2b, 0x10, 0x48, 0x60 } }, { 2, 0 } },
    &DispatchTable, 0, NULL, NULL, NULL, 0
};

/* Sends a bind with this many elements, of which only the first bytes are there. Returns the type of the answer, 0 for none. */
static BYTE
SendBind(BYTE Elements, BYTE Syntaxes, ULONG Length)
{
    static BYTE Packet[HEADER_SIZE + 1024];
    BYTE Answer[1024] = { 0 };
    DWORD Mode = PIPE_READMODE_MESSAGE, Done = 0;
    PBYTE Element = Packet + HEADER_SIZE;
    HANDLE Pipe;
    ULONG Index;

    memset(Packet, 0, sizeof(Packet));
    Packet[0] = 5;
    Packet[2] = PACKET_BIND;
    Packet[3] = 3; /* first and last fragment */
    Packet[4] = 0x10; /* little endian */
    *(PUSHORT)(Packet + 8) = (USHORT)(HEADER_SIZE + Length);
    *(PULONG)(Packet + 12) = 1;
    *(PUSHORT)(Packet + 16) = 0x16d0;
    *(PUSHORT)(Packet + 18) = 0x16d0;
    Packet[24] = Elements;
    for (Index = 0; Index < Elements; Index++)
    {
        *(PUSHORT)Element = (USHORT)Index;
        Element[2] = Syntaxes;
        memcpy(Element + 4, &Interface.InterfaceId, SYNTAX_SIZE);
        memcpy(Element + ELEMENT_SIZE, &Interface.TransferSyntax, SYNTAX_SIZE);
        Element += ELEMENT_SIZE + SYNTAX_SIZE;
    }

    WaitNamedPipeA("\\\\." ENDPOINT, 5000);
    Pipe = CreateFileA("\\\\." ENDPOINT, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    ok(Pipe != INVALID_HANDLE_VALUE, "CreateFile: %lu\n", GetLastError());
    if (Pipe == INVALID_HANDLE_VALUE)
        return 0;
    SetNamedPipeHandleState(Pipe, &Mode, NULL, NULL);
    if (!TransactNamedPipe(Pipe, Packet, HEADER_SIZE + Length, Answer, sizeof(Answer), &Done, NULL))
        Done = 0;
    CloseHandle(Pipe);
    return Done > 2 ? Answer[2] : 0;
}

START_TEST(BindContexts)
{
    const ULONG Full = ELEMENT_SIZE + SYNTAX_SIZE;
    RPC_STATUS Status;
    ULONG Length;
    BYTE Type;

    Status = RpcServerUseProtseqEpA((RPC_CSTR)"ncacn_np", RPC_C_PROTSEQ_MAX_REQS_DEFAULT, (RPC_CSTR)ENDPOINT, NULL);
    ok(Status == RPC_S_OK, "RpcServerUseProtseqEp: %ld\n", Status);
    Status = RpcServerRegisterIf(&Interface, NULL, NULL);
    ok(Status == RPC_S_OK, "RpcServerRegisterIf: %ld\n", Status);
    Status = RpcServerListen(1, RPC_C_LISTEN_MAX_CALLS_DEFAULT, TRUE);
    ok(Status == RPC_S_OK, "RpcServerListen: %ld\n", Status);
    if (Status != RPC_S_OK)
        return;

    Type = SendBind(1, 1, Full);
    ok(Type == PACKET_BIND_ACK, "one element: %u\n", Type);
    Type = SendBind(2, 1, 2 * Full);
    ok(Type == PACKET_BIND_ACK, "two elements: %u\n", Type);

    for (Length = 0; Length < Full; Length++)
    {
        Type = SendBind(1, 1, Length);
        ok(Type != PACKET_BIND_ACK, "one element, %lu bytes: accepted\n", Length);
        Type = SendBind(2, 1, Full + Length);
        ok(Type != PACKET_BIND_ACK, "two elements, %lu bytes: accepted\n", Full + Length);
    }
    Type = SendBind(1, 255, Full);
    ok(Type != PACKET_BIND_ACK, "255 syntaxes: accepted\n");

    /* The server still answers */
    Type = SendBind(1, 1, Full);
    ok(Type == PACKET_BIND_ACK, "one element again: %u\n", Type);

    RpcMgmtStopServerListening(NULL);
    RpcMgmtWaitServerListen();
    RpcServerUnregisterIf(&Interface, NULL, FALSE);
}
