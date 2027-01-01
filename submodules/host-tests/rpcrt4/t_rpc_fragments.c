/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The lengths of every RPC fragment are checked before they are used
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

/* The host C library declares its own socket types */
#define fd_set host_fd_set
#define select host_select
#define u_long host_u_long
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef fd_set
#undef select
#undef u_long
#undef FD_CLR
#undef FD_ISSET
#undef FD_SET
#undef FD_SETSIZE
#undef FD_ZERO

#define timeval rpcrt4_timeval
#include "wine/debug.h"

int ros_dbg_log(enum __wine_debug_class cls, struct __wine_debug_channel *channel, const char *file,
                const char *func, const int line, const char *format, ...)
{
    (void)cls; (void)channel; (void)file; (void)func; (void)line; (void)format;
    return 0;
}

const char *wine_dbgstr_an(const char *s, int n) { (void)s; (void)n; return ""; }
const char *wine_dbgstr_wn(const WCHAR *s, int n) { (void)s; (void)n; return ""; }
const char *wine_dbg_sprintf(const char *format, ...) { (void)format; return ""; }

#include "dll/win32/rpcrt4/rpc_message.c"
#undef timeval

#define OBJECT_FLAG RPC_FLG_OBJECT_UUID
#define REQUEST_SIZE sizeof(RpcPktRequestHdr)

static unsigned Checks, Failures;
static UCHAR *Stream;
static ULONG StreamSize, StreamAt, StreamRoom, LargestBuffer;

static void Check(int Condition, const char *What, unsigned Value)
{
    Checks++;
    if (!Condition)
    {
        Failures++;
        printf("check failed: %s: %u\n", What, Value);
    }
}

void *WINAPI I_RpcAllocate(unsigned int Size)
{
    LargestBuffer = max(LargestBuffer, Size);
    return malloc(Size);
}

void WINAPI I_RpcFree(void *Memory) { free(Memory); }
void RPCRT4_SetThreadCurrentConnection(RpcConnection *Connection) { (void)Connection; }

static int ReadStream(RpcConnection *Connection, void *Buffer, unsigned int Count)
{
    (void)Connection;
    Count = min(Count, StreamSize - StreamAt);
    memcpy(Buffer, Stream + StreamAt, Count);
    StreamAt += Count;
    return Count;
}

static BOOL NotAuthorized(RpcConnection *Connection) { (void)Connection; return FALSE; }

static const struct connection_ops Operations = { .name = "test", .read = ReadStream, .is_authorized = NotAuthorized };

static void Reset(void)
{
    StreamSize = StreamAt = LargestBuffer = 0;
}

/* Data is what follows the fixed part of the request header, also the object UUID */
static void Add(UCHAR Type, UCHAR Flags, ULONG Hint, USHORT AuthLength, const UCHAR *Data, ULONG Length)
{
    RpcPktRequestHdr Header = { { RPC_VER_MAJOR, RPC_VER_MINOR, Type, Flags, { 0x10 }, REQUEST_SIZE + Length, AuthLength, 1 }, Hint };

    if (StreamSize + sizeof(Header) + Length > StreamRoom)
    {
        StreamRoom = 2 * StreamRoom + sizeof(Header) + Length;
        Stream = realloc(Stream, StreamRoom);
    }
    memcpy(Stream + StreamSize, &Header, sizeof(Header));
    if (Length)
        memcpy(Stream + StreamSize + sizeof(Header), Data, Length);
    StreamSize += sizeof(Header) + Length;
}

static RPC_STATUS Receive(RPC_MESSAGE *Message)
{
    RpcConnection Connection = { 0 };
    RpcPktHdr *Header;
    unsigned char *Auth;
    ULONG AuthLength;
    RPC_STATUS Status;

    Connection.ops = &Operations;
    memset(Message, 0, sizeof(*Message));
    Status = RPCRT4_ReceiveWithAuth(&Connection, &Header, Message, &Auth, &AuthLength);
    if (Status == RPC_S_OK)
    {
        free(Header);
        free(Auth);
    }
    else
        Check(!Header && !Message->Buffer, "a failed receive leaves something", Status);
    return Status;
}

static void TestHeaders(void)
{
    static const struct { UCHAR FirstFlags, Type, Flags; ULONG Length; RPC_STATUS Expected; const char *What; } Cases[] =
    {
        { 0, PKT_REQUEST, 0, 8, RPC_S_OK, "two fragments" },
        { 0, PKT_REQUEST, 0, 0, RPC_S_OK, "an empty second fragment" },
        { OBJECT_FLAG, PKT_REQUEST, OBJECT_FLAG, 24, RPC_S_OK, "two fragments with an object" },
        { OBJECT_FLAG, PKT_REQUEST, OBJECT_FLAG, 16, RPC_S_OK, "an empty second fragment with an object" },
        { 0, PKT_REQUEST, OBJECT_FLAG, 16, RPC_S_PROTOCOL_ERROR, "an object only in the second fragment, no data" },
        { 0, PKT_REQUEST, OBJECT_FLAG, 24, RPC_S_PROTOCOL_ERROR, "an object only in the second fragment" },
        { OBJECT_FLAG, PKT_REQUEST, 0, 24, RPC_S_PROTOCOL_ERROR, "an object only in the first fragment" },
        { 0, PKT_RESPONSE, 0, 8, RPC_S_PROTOCOL_ERROR, "a response after a request" },
        { 0, PKT_FAULT, 0, 16, RPC_S_PROTOCOL_ERROR, "a fault after a request" },
        { 0, PKT_BIND, 0, 16, RPC_S_PROTOCOL_ERROR, "a bind after a request" }
    };
    UCHAR Data[32], Expected[32];
    RPC_MESSAGE Message;
    RPC_STATUS Status;
    ULONG i, Skip, Length;

    for (i = 0; i < sizeof(Data); i++)
        Data[i] = (UCHAR)(i + 1);
    for (i = 0; i < ARRAYSIZE(Cases); i++)
    {
        Reset();
        Skip = Cases[i].FirstFlags ? 16 : 0;
        Add(PKT_REQUEST, RPC_FLG_FIRST | Cases[i].FirstFlags, 16, 0, Data, Skip + 8);
        Add(Cases[i].Type, RPC_FLG_LAST | Cases[i].Flags, 16, 0, Data, Cases[i].Length);
        Status = Receive(&Message);
        Check(Status == Cases[i].Expected, Cases[i].What, Status);
        if (Status != RPC_S_OK)
            continue;
        Length = Cases[i].Length - Skip;
        memcpy(Expected, Data + Skip, 8);
        memcpy(Expected + 8, Data + Skip, Length);
        Check(Message.BufferLength == 8 + Length && !memcmp(Message.Buffer, Expected, 8 + Length), Cases[i].What, Message.BufferLength);
        free(Message.Buffer);
    }
}

static void TestLengths(void)
{
    UCHAR Data[32] = { 1, 2, 3 };
    RPC_MESSAGE Message;
    RPC_STATUS Status;

    Reset();
    Add(PKT_REQUEST, RPC_FLG_FIRST | RPC_FLG_LAST, ~0u, 0, Data, 8);
    Status = Receive(&Message);
    Check(Status == RPC_S_OK && Message.BufferLength == 8 && !memcmp(Message.Buffer, Data, 8), "a hint of 4 GB", Status);
    Check(LargestBuffer <= 0x100000, "memory for a hint of 4 GB", LargestBuffer);
    if (Status == RPC_S_OK)
        free(Message.Buffer);

    Reset();
    Add(PKT_REQUEST, RPC_FLG_FIRST | RPC_FLG_LAST, 8, 0xffff, Data, 16);
    Status = Receive(&Message);
    Check(Status == RPC_S_PROTOCOL_ERROR && !LargestBuffer, "more authentication than packet", Status);

    /* Without a hint the length of the data is computed from the same fields */
    Reset();
    Add(PKT_BIND, RPC_FLG_FIRST | RPC_FLG_LAST, 0, 0xffff, Data, 16);
    Status = Receive(&Message);
    Check(Status == RPC_S_PROTOCOL_ERROR && !LargestBuffer, "a bind with more authentication than packet", Status);

    Reset();
    Add(PKT_REQUEST, RPC_FLG_FIRST, 16, 0, Data, 8);
    Add(PKT_REQUEST, RPC_FLG_LAST, 16, 4, Data, 8);
    Status = Receive(&Message);
    Check(Status == RPC_S_PROTOCOL_ERROR, "authentication only in the second fragment", Status);
}

/* A large call passes, whatever its hint says */
static void TestLargeCall(void)
{
    enum { PIECE = 5800, TOTAL = 20 * 1024 * 1024 + 123 };
    static const ULONG Hints[] = { TOTAL, 0, 1000, TOTAL - 1, TOTAL + 1, ~0u };
    UCHAR *Data = malloc(TOTAL);
    RPC_MESSAGE Message;
    RPC_STATUS Status;
    ULONG i, At, Length;

    for (i = 0; i < TOTAL; i++)
        Data[i] = (UCHAR)(i * 7 + (i >> 11));
    for (i = 0; i < ARRAYSIZE(Hints); i++)
    {
        Reset();
        for (At = 0; At < TOTAL; At += Length)
        {
            Length = min(PIECE, TOTAL - At);
            Add(PKT_REQUEST, (At ? 0 : RPC_FLG_FIRST) | (At + Length == TOTAL ? RPC_FLG_LAST : 0), Hints[i], 0, Data + At, Length);
        }
        Status = Receive(&Message);
        Check(Status == RPC_S_OK && Message.BufferLength == TOTAL && !memcmp(Message.Buffer, Data, TOTAL), "a large call", i);
        if (Status == RPC_S_OK)
            free(Message.Buffer);
    }
    free(Data);
}

/* Any fields at all: only the sanitizer can complain */
static void TestRandom(void)
{
    static const UCHAR Types[] = { PKT_REQUEST, PKT_RESPONSE, PKT_FAULT, PKT_BIND, PKT_AUTH3 };
    UCHAR Data[80] = { 0 };
    RPC_MESSAGE Message;
    ULONG i, k, Count, Accepted = 0;

    srand(1);
    for (i = 0; i < 100000; i++)
    {
        UCHAR Type = Types[rand() % ARRAYSIZE(Types)], Object = rand() % 2 ? OBJECT_FLAG : 0;

        Reset();
        Count = 1 + rand() % 3;
        for (k = 0; k < Count; k++)
            Add(rand() % 8 ? Type : Types[rand() % ARRAYSIZE(Types)],
                (k ? 0 : RPC_FLG_FIRST) | (k + 1 == Count ? RPC_FLG_LAST : 0) | (rand() % 8 ? Object : Object ^ OBJECT_FLAG),
                rand() % 200, rand() % 4 ? 0 : rand() % 40, Data, rand() % sizeof(Data));
        if (Receive(&Message) == RPC_S_OK)
        {
            Accepted++;
            free(Message.Buffer);
        }
    }
    Check(Accepted > 1000 && Accepted < i, "random packets", Accepted);
}

int main(void)
{
    TestHeaders();
    TestLengths();
    TestLargeCall();
    TestRandom();
    free(Stream);
    printf("%u checks, %u failures\n", Checks, Failures);
    return Failures != 0;
}
