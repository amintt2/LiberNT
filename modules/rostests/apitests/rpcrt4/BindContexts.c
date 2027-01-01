/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Raw packets to an RPC server: context elements of a bind and headers of fragments
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <apitest.h>
#include <rpc.h>
#include <rpcdcep.h>

#define ENDPOINT "\\pipe\\LiberNTBindContexts"
#define PACKET_REQUEST 0
#define PACKET_RESPONSE 2
#define PACKET_BIND 11
#define PACKET_BIND_ACK 12
#define HEADER_SIZE 28
#define ELEMENT_SIZE 24
#define SYNTAX_SIZE 20
#define FLAG_FIRST 1
#define FLAG_LAST 2
#define FLAG_OBJECT 0x80

C_ASSERT(sizeof(RPC_SYNTAX_IDENTIFIER) == SYNTAX_SIZE);

static const UUID Object = { 0x5b7d02e6, 0x91c8, 0x4f3a, { 0xa2, 0x6c, 0x08, 0xd3, 0x4e, 0x17, 0xf9, 0x6b } };

/* Answers with what arrived: the length, a sum that depends on the order, and whether the call is for Object */
static void __RPC_STUB
Function(PRPC_MESSAGE Message)
{
    PBYTE Data = Message->Buffer;
    ULONG Length = Message->BufferLength, Sum = 0, Index;
    UUID Called;
    PULONG Answer;

    for (Index = 0; Index < Length; Index++)
        Sum = Sum * 31 + Data[Index];
    Message->BufferLength = 3 * sizeof(ULONG);
    if (I_RpcGetBuffer(Message) != RPC_S_OK)
        return;
    Answer = Message->Buffer;
    Answer[0] = Length;
    Answer[1] = Sum;
    Answer[2] = RpcBindingInqObject(Message->Handle, &Called) == RPC_S_OK && IsEqualGUID(&Called, &Object);
}

static RPC_DISPATCH_FUNCTION Functions[] = { Function };
static RPC_DISPATCH_TABLE DispatchTable = { 1, Functions, 0 };
static RPC_SERVER_INTERFACE Interface =
{
    sizeof(RPC_SERVER_INTERFACE),
    { { 0x8a1f6c20, 0x37d5, 0x4c19, { 0xb4, 0x0e, 0x5d, 0x92, 0x71, 0xea, 0x36, 0xcf } }, { 1, 0 } },
    { { 0x8a885d04, 0x1ceb, 0x11c9, { 0x9f, 0xe8, 0x08, 0x00, 0x2b, 0x10, 0x48, 0x60 } }, { 2, 0 } },
    &DispatchTable, 0, NULL, NULL, NULL, 0
};

static HANDLE
Connect(VOID)
{
    DWORD Mode = PIPE_READMODE_MESSAGE;
    HANDLE Pipe;

    WaitNamedPipeA("\\\\." ENDPOINT, 5000);
    Pipe = CreateFileA("\\\\." ENDPOINT, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    ok(Pipe != INVALID_HANDLE_VALUE, "CreateFile: %lu\n", GetLastError());
    if (Pipe != INVALID_HANDLE_VALUE)
        SetNamedPipeHandleState(Pipe, &Mode, NULL, NULL);
    return Pipe;
}

static VOID
FillHeader(PBYTE Packet, BYTE Type, BYTE Flags, ULONG Length)
{
    Packet[0] = 5;
    Packet[2] = Type;
    Packet[3] = Flags;
    Packet[4] = 0x10; /* little endian */
    *(PUSHORT)(Packet + 8) = (USHORT)Length;
    *(PULONG)(Packet + 12) = 1;
    if (Type == PACKET_BIND)
    {
        *(PUSHORT)(Packet + 16) = 0x16d0;
        *(PUSHORT)(Packet + 18) = 0x16d0;
    }
}

/* Sends a bind with this many elements, of which only the first bytes are there. Returns the type of the answer, 0 for none. */
static BYTE
SendBind(BYTE Elements, BYTE Syntaxes, ULONG Length)
{
    static BYTE Packet[HEADER_SIZE + 1024];
    BYTE Answer[1024] = { 0 };
    DWORD Done = 0;
    PBYTE Element = Packet + HEADER_SIZE;
    HANDLE Pipe;
    ULONG Index;

    memset(Packet, 0, sizeof(Packet));
    FillHeader(Packet, PACKET_BIND, FLAG_FIRST | FLAG_LAST, HEADER_SIZE + Length);
    Packet[24] = Elements;
    for (Index = 0; Index < Elements; Index++)
    {
        *(PUSHORT)Element = (USHORT)Index;
        Element[2] = Syntaxes;
        memcpy(Element + 4, &Interface.InterfaceId, SYNTAX_SIZE);
        memcpy(Element + ELEMENT_SIZE, &Interface.TransferSyntax, SYNTAX_SIZE);
        Element += ELEMENT_SIZE + SYNTAX_SIZE;
    }

    Pipe = Connect();
    if (Pipe == INVALID_HANDLE_VALUE)
        return 0;
    if (!TransactNamedPipe(Pipe, Packet, HEADER_SIZE + Length, Answer, sizeof(Answer), &Done, NULL))
        Done = 0;
    CloseHandle(Pipe);
    return Done > 2 ? Answer[2] : 0;
}

/* One element: the server takes the syntax it knows, wherever it stands, and names it in the answer */
static VOID
TestSyntaxes(ULONG Count, ULONG Known)
{
    BYTE Packet[HEADER_SIZE + ELEMENT_SIZE + 4 * SYNTAX_SIZE] = { 0 }, Answer[1024] = { 0 };
    ULONG Length = HEADER_SIZE + ELEMENT_SIZE + Count * SYNTAX_SIZE, Index, Position;
    PBYTE Element = Packet + HEADER_SIZE;
    RPC_SYNTAX_IDENTIFIER Syntax, None = { { 0 } };
    HANDLE Pipe;
    DWORD Done = 0;

    FillHeader(Packet, PACKET_BIND, FLAG_FIRST | FLAG_LAST, Length);
    Packet[24] = 1;
    Element[2] = (BYTE)Count;
    memcpy(Element + 4, &Interface.InterfaceId, SYNTAX_SIZE);
    for (Index = 0; Index < Count; Index++)
    {
        Syntax = Interface.TransferSyntax;
        if (Index != Known)
            Syntax.SyntaxGUID.Data1 += Index + 1;
        memcpy(Element + ELEMENT_SIZE + Index * SYNTAX_SIZE, &Syntax, SYNTAX_SIZE);
    }
    Pipe = Connect();
    if (Pipe == INVALID_HANDLE_VALUE)
        return;
    ok(TransactNamedPipe(Pipe, Packet, Length, Answer, sizeof(Answer), &Done, NULL), "TransactNamedPipe: %lu\n", GetLastError());
    CloseHandle(Pipe);

    ok(Done > 26 && Answer[2] == PACKET_BIND_ACK, "%lu syntaxes, known %lu: %lu bytes, type %u\n", Count, Known, Done, Answer[2]);
    if (Done <= 26 || Answer[2] != PACKET_BIND_ACK)
        return;
    /* The results follow the name of the endpoint */
    Position = (26 + *(PUSHORT)(Answer + 24) + 3) & ~3;
    ok(Done >= Position + 8 + SYNTAX_SIZE, "%lu bytes\n", Done);
    if (Done < Position + 8 + SYNTAX_SIZE)
        return;
    ok(Answer[Position] == 1, "%u results\n", Answer[Position]);
    ok(*(PUSHORT)(Answer + Position + 4) == (Known < Count ? 0 : 2), "%lu syntaxes, known %lu: result %u\n", Count, Known,
       *(PUSHORT)(Answer + Position + 4));
    ok(*(PUSHORT)(Answer + Position + 6) == (Known < Count ? 0 : 2), "%lu syntaxes, known %lu: reason %u\n", Count, Known,
       *(PUSHORT)(Answer + Position + 6));
    ok(!memcmp(Answer + Position + 8, Known < Count ? &Interface.TransferSyntax : &None, SYNTAX_SIZE),
       "%lu syntaxes, known %lu: another syntax in the answer\n", Count, Known);
}

/* A call in two fragments on a bound connection. Each has a header of its own, the object of the first one counts. */
static VOID
TestFragments(BYTE FirstFlags, BYTE Type, BYTE Flags, ULONG Length, BOOL Valid)
{
    BYTE Bind[HEADER_SIZE + ELEMENT_SIZE + SYNTAX_SIZE] = { 0 }, First[64] = { 0 }, Second[64] = { 0 }, Answer[1024] = { 0 };
    ULONG FirstHeader = FirstFlags & FLAG_OBJECT ? 40 : 24, Header = Flags & FLAG_OBJECT ? 40 : 24;
    ULONG Sum = 0, Count = 0, Index;
    PBYTE Element = Bind + HEADER_SIZE;
    HANDLE Pipe;
    DWORD Done = 0;
    BOOL Result;

    FillHeader(Bind, PACKET_BIND, FLAG_FIRST | FLAG_LAST, sizeof(Bind));
    Bind[24] = 1;
    Element[2] = 1;
    memcpy(Element + 4, &Interface.InterfaceId, SYNTAX_SIZE);
    memcpy(Element + ELEMENT_SIZE, &Interface.TransferSyntax, SYNTAX_SIZE);

    for (Index = 24; Index < sizeof(First); Index++)
    {
        First[Index] = (BYTE)Index;
        Second[Index] = (BYTE)(Index + 100);
    }
    FillHeader(First, PACKET_REQUEST, FLAG_FIRST | FirstFlags, 48);
    FillHeader(Second, Type, FLAG_LAST | Flags, Length);
    if (FirstFlags & FLAG_OBJECT)
        memcpy(First + 24, &Object, sizeof(Object));
    if (Flags & FLAG_OBJECT)
        memcpy(Second + 24, &Object, sizeof(Object));
    for (Index = FirstHeader; Index < 48; Index++, Count++)
        Sum = Sum * 31 + First[Index];
    for (Index = Header; Index < Length; Index++, Count++)
        Sum = Sum * 31 + Second[Index];

    Pipe = Connect();
    if (Pipe == INVALID_HANDLE_VALUE)
        return;
    Result = TransactNamedPipe(Pipe, Bind, sizeof(Bind), Answer, sizeof(Answer), &Done, NULL);
    ok(Result && Answer[2] == PACKET_BIND_ACK, "bind: error %lu, type %u\n", GetLastError(), Answer[2]);
    ok(WriteFile(Pipe, First, 48, &Done, NULL) && Done == 48, "the first fragment: %lu\n", GetLastError());
    ok(WriteFile(Pipe, Second, Length, &Done, NULL) && Done == Length, "the second fragment: %lu\n", GetLastError());
    Done = 0;
    memset(Answer, 0xff, sizeof(Answer));
    Result = ReadFile(Pipe, Answer, sizeof(Answer), &Done, NULL);
    CloseHandle(Pipe);
    if (!Valid)
    {
        ok(!Result || Answer[2] != PACKET_RESPONSE, "flags %x, type %u, flags %x: a response\n", FirstFlags, Type, Flags);
        return;
    }
    ok(Result && Done >= 36 && Answer[2] == PACKET_RESPONSE, "flags %x, flags %x: %lu bytes, type %u\n", FirstFlags, Flags, Done, Answer[2]);
    if (!Result || Done < 36 || Answer[2] != PACKET_RESPONSE)
        return;
    ok(*(PULONG)(Answer + 24) == Count, "flags %x, flags %x: %lu bytes of %lu\n", FirstFlags, Flags, *(PULONG)(Answer + 24), Count);
    ok(*(PULONG)(Answer + 28) == Sum, "flags %x, flags %x: other data\n", FirstFlags, Flags);
    ok(*(PULONG)(Answer + 32) == !!FirstFlags, "flags %x, flags %x: object %lu\n", FirstFlags, Flags, *(PULONG)(Answer + 32));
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

    TestSyntaxes(1, 0);
    TestSyntaxes(3, 0);
    TestSyntaxes(3, 1);
    TestSyntaxes(3, 2);
    TestSyntaxes(3, 3);

    TestFragments(0, PACKET_REQUEST, 0, 40, TRUE);
    TestFragments(0, PACKET_REQUEST, 0, 24, TRUE);
    TestFragments(FLAG_OBJECT, PACKET_REQUEST, FLAG_OBJECT, 56, TRUE);
    TestFragments(FLAG_OBJECT, PACKET_REQUEST, 0, 40, TRUE);
    TestFragments(FLAG_OBJECT, PACKET_REQUEST, 0, 24, TRUE);
    TestFragments(0, PACKET_REQUEST, FLAG_OBJECT, 40, FALSE);
    TestFragments(0, PACKET_REQUEST, FLAG_OBJECT, 48, FALSE);
    TestFragments(0, PACKET_BIND, 0, 40, FALSE);

    /* The server still answers */
    Type = SendBind(1, 1, Full);
    ok(Type == PACKET_BIND_ACK, "one element again: %u\n", Type);

    RpcMgmtStopServerListening(NULL);
    RpcMgmtWaitServerListen();
    RpcServerUnregisterIf(&Interface, NULL, FALSE);
}
