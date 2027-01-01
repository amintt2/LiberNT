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
static ULONG StreamSize, StreamAt, StreamRoom, LargestBuffer, CallId = 1;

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

/* The signature is the sum of header and data, so a wrong length of either shows */
static UCHAR Sum(const void *Data, ULONG Length)
{
    const UCHAR *Bytes = Data;
    UCHAR Result = 0;

    while (Length--)
        Result = Result * 3 + *Bytes++;
    return Result;
}

static ULONG Verified, Decrypted;

/* header, data, verifier and token, as RPCRT4_default_secure_packet hands them over */
static SECURITY_STATUS CheckBuffers(PSecBufferDesc Message)
{
    const UCHAR *Token = Message->pBuffers[3].pvBuffer;

    if (Message->cBuffers != 4 || Message->pBuffers[3].cbBuffer != 2 ||
        Token[0] != Sum(Message->pBuffers[0].pvBuffer, Message->pBuffers[0].cbBuffer) ||
        Token[1] != Sum(Message->pBuffers[1].pvBuffer, Message->pBuffers[1].cbBuffer))
        return SEC_E_MESSAGE_ALTERED;
    return SEC_E_OK;
}

SECURITY_STATUS WINAPI VerifySignature(PCtxtHandle Context, PSecBufferDesc Message, ULONG Number, PULONG Quality)
{
    (void)Context; (void)Number; (void)Quality;
    Verified++;
    return CheckBuffers(Message);
}

SECURITY_STATUS WINAPI DecryptMessage(PCtxtHandle Context, PSecBufferDesc Message, ULONG Number, PULONG Quality)
{
    (void)Context; (void)Number; (void)Quality;
    Decrypted++;
    return CheckBuffers(Message);
}

enum { SERVICE = RPC_C_AUTHN_WINNT, AUTH_CONTEXT = 0x1234567 };

static const struct connection_ops SignedOperations =
{
    .name = "signed", .read = ReadStream, .is_authorized = RPCRT4_default_is_authorized, .secure_packet = RPCRT4_default_secure_packet
};
static RpcAuthInfo SignedInfo = { .AuthnLevel = RPC_C_AUTHN_LEVEL_PKT_INTEGRITY, .AuthnSvc = SERVICE };
/* What the next verifier says */
static RpcAuthVerifier NextVerifier = { SERVICE, RPC_C_AUTHN_LEVEL_PKT_INTEGRITY, 0, 0, AUTH_CONTEXT };

static void Connect(RpcConnection *Connection, const struct connection_ops *Ops)
{
    memset(Connection, 0, sizeof(*Connection));
    Connection->ops = Ops;
    SecInvalidateHandle(&Connection->ctx);
    if (Ops == &SignedOperations)
    {
        Connection->AuthInfo = &SignedInfo;
        Connection->auth_context_id = AUTH_CONTEXT;
        Connection->ctx.dwLower = Connection->ctx.dwUpper = 1;
        Connection->LoginComplete = TRUE;
    }
}

static void Reset(void)
{
    StreamSize = StreamAt = LargestBuffer = 0;
}

/* Data is what follows the fixed part of the request header, also the object UUID */
static void Add(UCHAR Type, UCHAR Flags, ULONG Hint, USHORT AuthLength, const UCHAR *Data, ULONG Length)
{
    RpcPktRequestHdr Header = { { RPC_VER_MAJOR, RPC_VER_MINOR, Type, Flags, { 0x10 }, REQUEST_SIZE + Length, AuthLength, CallId }, Hint };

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

/* As Add, with a signature that fits */
static void AddSigned(UCHAR Type, UCHAR Flags, ULONG HeaderSize, const UCHAR *Data, ULONG Length)
{
    UCHAR Packet[128] = { 0 };
    ULONG Start = StreamSize, Size = HeaderSize - REQUEST_SIZE + Length;
    RpcAuthVerifier *Verifier = (RpcAuthVerifier *)(Packet + Size);

    memcpy(Packet, Data, Size);
    *Verifier = NextVerifier;
    Add(Type, Flags, 16, 2, Packet, Size + sizeof(*Verifier) + 2);
    Stream[StreamSize - 2] = Sum(Stream + Start, HeaderSize);
    Stream[StreamSize - 1] = Sum(Stream + Start + HeaderSize, Length);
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
        { OBJECT_FLAG, PKT_REQUEST, 0, 24, RPC_S_OK, "an object only in the first fragment" },
        { OBJECT_FLAG, PKT_REQUEST, 0, 0, RPC_S_OK, "an object only in the first fragment, no more data" },
        { 0, PKT_RESPONSE, 0, 8, RPC_S_PROTOCOL_ERROR, "a response after a request" },
        { 0, PKT_FAULT, 0, 16, RPC_S_PROTOCOL_ERROR, "a fault after a request" },
        { 0, PKT_BIND, 0, 16, RPC_S_PROTOCOL_ERROR, "a bind after a request" }
    };
    UCHAR Data[32], Expected[32];
    RPC_MESSAGE Message;
    RPC_STATUS Status;
    ULONG i, FirstSkip, Skip, Length;

    for (i = 0; i < sizeof(Data); i++)
        Data[i] = (UCHAR)(i + 1);
    for (i = 0; i < ARRAYSIZE(Cases); i++)
    {
        Reset();
        FirstSkip = Cases[i].FirstFlags ? 16 : 0;
        Skip = Cases[i].Flags ? 16 : 0;
        Add(PKT_REQUEST, RPC_FLG_FIRST | Cases[i].FirstFlags, 16, 0, Data, FirstSkip + 8);
        Add(Cases[i].Type, RPC_FLG_LAST | Cases[i].Flags, 16, 0, Data, Cases[i].Length);
        Status = Receive(&Message);
        Check(Status == Cases[i].Expected, Cases[i].What, Status);
        if (Status != RPC_S_OK)
            continue;
        Length = Cases[i].Length - Skip;
        memcpy(Expected, Data + FirstSkip, 8);
        memcpy(Expected + 8, Data + Skip, Length);
        Check(Message.BufferLength == 8 + Length && !memcmp(Message.Buffer, Expected, 8 + Length), Cases[i].What, Message.BufferLength);
        free(Message.Buffer);
    }
}

static RPC_STATUS ReceiveReply(const struct connection_ops *Ops, BOOL *Reusable)
{
    RpcConnection Connection;
    RPC_MESSAGE Message = { 0 };
    RPC_STATUS Status;

    Connect(&Connection, Ops);
    Status = receive_reply(&Connection, &Message, Reusable);
    free(Message.Buffer);
    return Status;
}

/* A fault ends a response at any place, and only its status is left */
static void TestFaults(void)
{
    enum { BOTH = RPC_FLG_FIRST | RPC_FLG_LAST };
    static const struct { UCHAR Flags, Call; ULONG Status, Length; RPC_STATUS Expected; BOOL Reusable; const char *What; } Cases[] =
    {
        { BOTH, 1, NCA_S_FAULT_CONTEXT_MISMATCH, 8, ERROR_INVALID_HANDLE, TRUE, "a fault in a response" },
        { BOTH, 1, NCA_S_FAULT_CONTEXT_MISMATCH, 20, ERROR_INVALID_HANDLE, TRUE, "a fault with data in a response" },
        { BOTH, 1, NCA_S_SERVER_TOO_BUSY, 8, RPC_S_SERVER_TOO_BUSY, TRUE, "another fault in a response" },
        { BOTH, 1, 0xe0001234, 8, 0xe0001234, TRUE, "an exception in a response" },
        { BOTH, 1, NCA_S_FAULT_UNSPEC, 8, RPC_S_CALL_FAILED, FALSE, "a fault that ends the connection" },
        { BOTH, 1, STATUS_ACCESS_VIOLATION, 8, RPC_S_PROTOCOL_ERROR, FALSE, "a disallowed status" },
        { BOTH, 1, ERROR_SUCCESS, 8, RPC_S_PROTOCOL_ERROR, FALSE, "a fault without a status" },
        { BOTH, 1, STATUS_ASSERTION_FAILURE, 8, RPC_S_PROTOCOL_ERROR, FALSE, "the last disallowed status" },
        { BOTH, 2, NCA_S_FAULT_CONTEXT_MISMATCH, 8, RPC_S_PROTOCOL_ERROR, FALSE, "a fault of another call" },
        { RPC_FLG_LAST, 1, NCA_S_FAULT_CONTEXT_MISMATCH, 8, RPC_S_PROTOCOL_ERROR, FALSE, "a fault without a start" },
        { BOTH | OBJECT_FLAG, 1, NCA_S_FAULT_CONTEXT_MISMATCH, 20, RPC_S_CALL_FAILED, FALSE, "a fault shorter than its header" }
    };
    UCHAR Data[32] = { 1, 2, 3, 4, 5, 6, 7, 8 }, Fault[32] = { 0 };
    RPC_STATUS Status;
    BOOL Reusable;
    ULONG i, Before, Signed;

    for (i = 0; i < ARRAYSIZE(Cases); i++)
    {
        memcpy(Fault, &Cases[i].Status, sizeof(ULONG));
        for (Before = 0; Before < 3; Before++)
        {
            for (Signed = 0; Signed < 2; Signed++)
            {
                /* Alone it has nothing to be compared with, and the signed ones have one length */
                if ((!Before && Cases[i].Call != 1) || (Signed && (Cases[i].Flags & OBJECT_FLAG)))
                    continue;
                Reset();
                for (ULONG k = 0; k < Before; k++)
                {
                    if (Signed)
                        AddSigned(PKT_RESPONSE, k ? 0 : RPC_FLG_FIRST, sizeof(RpcPktResponseHdr), Data, 8);
                    else
                        Add(PKT_RESPONSE, k ? 0 : RPC_FLG_FIRST, 64, 0, Data, 8);
                }
                CallId = Cases[i].Call;
                if (Signed)
                    AddSigned(PKT_FAULT, Cases[i].Flags, sizeof(RpcPktFaultHdr), Fault, Cases[i].Length - 8);
                else
                    Add(PKT_FAULT, Cases[i].Flags, 0, 0, Fault, Cases[i].Length);
                CallId = 1;
                Reusable = 2;
                Status = ReceiveReply(Signed ? &SignedOperations : &Operations, &Reusable);
                if (Cases[i].Flags & OBJECT_FLAG)
                    Check(Status != RPC_S_OK && !Reusable, Cases[i].What, Status);
                else
                    Check(Status == Cases[i].Expected && Reusable == Cases[i].Reusable, Cases[i].What, Status);
                Check(StreamAt == StreamSize || Status == RPC_S_PROTOCOL_ERROR, "the connection has bytes left", i);
            }
        }
    }

    /* A wrong signature of the fault, and a signature it does not have room for */
    memcpy(Fault, &Cases[0].Status, sizeof(ULONG));
    Reset();
    AddSigned(PKT_RESPONSE, RPC_FLG_FIRST, sizeof(RpcPktResponseHdr), Data, 8);
    AddSigned(PKT_FAULT, BOTH, sizeof(RpcPktFaultHdr), Fault, 0);
    Stream[StreamSize - 2] ^= 1;
    Status = ReceiveReply(&SignedOperations, &Reusable);
    Check(Status == RPC_S_SEC_PKG_ERROR && !Reusable, "a fault with a wrong signature", Status);
    Reset();
    Add(PKT_RESPONSE, RPC_FLG_FIRST, 64, 0, Data, 8);
    Add(PKT_FAULT, BOTH, 0, 0xfff0, Fault, 8);
    Status = ReceiveReply(&Operations, &Reusable);
    Check(Status == RPC_S_PROTOCOL_ERROR && !Reusable, "a fault with more authentication than packet", Status);

    /* What a server makes of an exception is never disallowed */
    Check(RPC2NCA_STATUS(STATUS_STACK_OVERFLOW) == NCA_S_FAULT_UNSPEC, "a stack overflow", RPC2NCA_STATUS(STATUS_STACK_OVERFLOW));
    Check(RPC2NCA_STATUS(0) == NCA_S_FAULT_UNSPEC, "an exception without a code", RPC2NCA_STATUS(0));
}

/* The signature covers the header of its own fragment */
static void TestSignedFragments(void)
{
    UCHAR Data[32];
    RpcConnection Connection;
    RPC_MESSAGE Message;
    RpcPktHdr *Header;
    RPC_STATUS Status;
    ULONG i, Skip;

    for (i = 0; i < sizeof(Data); i++)
        Data[i] = (UCHAR)(i + 1);
    Connect(&Connection, &SignedOperations);
    for (Skip = 0; Skip <= 16; Skip += 16)
    {
        Reset();
        AddSigned(PKT_REQUEST, RPC_FLG_FIRST | OBJECT_FLAG, REQUEST_SIZE + 16, Data, 8);
        AddSigned(PKT_REQUEST, RPC_FLG_LAST | (Skip ? OBJECT_FLAG : 0), REQUEST_SIZE + Skip, Data, 16);
        memset(&Message, 0, sizeof(Message));
        Status = RPCRT4_Receive(&Connection, &Header, &Message);
        Check(Status == RPC_S_OK, "signed fragments", Status);
        if (Status != RPC_S_OK)
            continue;
        Check(Message.BufferLength == 24 && !memcmp(Message.Buffer, Data + 16, 8) &&
              !memcmp((UCHAR *)Message.Buffer + 8, Data + Skip, 16), "data of signed fragments", Message.BufferLength);
        Check(!memcmp(&Header->request + 1, Data, 16), "the object of the first fragment", Skip);
        free(Message.Buffer);
        free(Header);
    }
}

/* A packet cannot talk its way out of the check of an authenticated connection */
static void TestVerifiers(void)
{
    enum { NONE = RPC_C_AUTHN_LEVEL_NONE, CONNECT = RPC_C_AUTHN_LEVEL_CONNECT, CALL = RPC_C_AUTHN_LEVEL_CALL,
           PKT = RPC_C_AUTHN_LEVEL_PKT, INTEGRITY = RPC_C_AUTHN_LEVEL_PKT_INTEGRITY, PRIVACY = RPC_C_AUTHN_LEVEL_PKT_PRIVACY,
           MISSING = 0xff };
    static const struct { UCHAR Connection, Packet, Service; ULONG Context; BOOL Valid; } Cases[] =
    {
        { CONNECT, CONNECT, SERVICE, AUTH_CONTEXT, TRUE },
        { CONNECT, MISSING, 0, 0, TRUE },
        { CONNECT, NONE, SERVICE, AUTH_CONTEXT, FALSE },
        { CALL, CALL, SERVICE, AUTH_CONTEXT, TRUE },
        { CALL, PKT, SERVICE, AUTH_CONTEXT, TRUE },
        { CALL, MISSING, 0, 0, FALSE },
        { PKT, PKT, SERVICE, AUTH_CONTEXT, TRUE },
        { PKT, CALL, SERVICE, AUTH_CONTEXT, TRUE },
        { PKT, NONE, SERVICE, AUTH_CONTEXT, FALSE },
        { PKT, CONNECT, SERVICE, AUTH_CONTEXT, FALSE },
        { PKT, MISSING, 0, 0, FALSE },
        { INTEGRITY, INTEGRITY, SERVICE, AUTH_CONTEXT, TRUE },
        { INTEGRITY, NONE, SERVICE, AUTH_CONTEXT, FALSE },
        { INTEGRITY, PKT, SERVICE, AUTH_CONTEXT, FALSE },
        { INTEGRITY, 0, SERVICE, AUTH_CONTEXT, FALSE },
        { INTEGRITY, MISSING, 0, 0, FALSE },
        { INTEGRITY, INTEGRITY, RPC_C_AUTHN_GSS_NEGOTIATE, AUTH_CONTEXT, FALSE },
        { INTEGRITY, INTEGRITY, SERVICE, AUTH_CONTEXT + 1, FALSE },
        { PRIVACY, PRIVACY, SERVICE, AUTH_CONTEXT, TRUE },
        { PRIVACY, INTEGRITY, SERVICE, AUTH_CONTEXT, FALSE },
        { PRIVACY, NONE, SERVICE, AUTH_CONTEXT, FALSE },
        { PRIVACY, MISSING, 0, 0, FALSE }
    };
    static const UCHAR Types[] = { PKT_REQUEST, PKT_RESPONSE, PKT_FAULT, PKT_BIND_NACK };
    const RpcAuthVerifier Usual = NextVerifier;
    UCHAR Data[32] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
    RpcConnection Connection;
    RPC_MESSAGE Message;
    RpcPktHdr *Header;
    RPC_STATUS Status;
    ULONG i, k, Place, HeaderSize, Count, Flags;
    BOOL Valid;

    for (i = 0; i < ARRAYSIZE(Cases); i++)
    {
        for (k = 0; k < ARRAYSIZE(Types); k++)
        {
            /* The only packet, or one of three that are right otherwise */
            for (Place = 0; Place < 4; Place++)
            {
                if (Place && Types[k] != PKT_REQUEST && Types[k] != PKT_RESPONSE)
                    continue;
                SignedInfo.AuthnLevel = Cases[i].Connection;
                Connect(&Connection, &SignedOperations);
                Count = Place ? 3 : 1;
                HeaderSize = Types[k] == PKT_FAULT ? sizeof(RpcPktFaultHdr) : sizeof(RpcPktRequestHdr);
                Reset();
                Verified = Decrypted = 0;
                for (ULONG n = 1; n <= Count; n++)
                {
                    Flags = (n == 1 ? RPC_FLG_FIRST : 0) | (n == Count ? RPC_FLG_LAST : 0);
                    NextVerifier = Usual;
                    NextVerifier.auth_level = Cases[i].Connection;
                    if (!Place || n == Place)
                    {
                        NextVerifier.auth_level = Cases[i].Packet;
                        NextVerifier.auth_type = Cases[i].Service;
                        NextVerifier.auth_context_id = Cases[i].Context;
                    }
                    if (NextVerifier.auth_level == MISSING || Types[k] == PKT_BIND_NACK)
                        Add(Types[k], Flags, 24, 0, Data, HeaderSize - REQUEST_SIZE + 8);
                    else
                        AddSigned(Types[k], Flags, HeaderSize, Data, 8);
                }
                NextVerifier = Usual;
                memset(&Message, 0, sizeof(Message));
                Status = RPCRT4_Receive(&Connection, &Header, &Message);
                /* One without a verifier between others never passes, and only a fault or a nack can do without at all */
                Valid = Types[k] == PKT_BIND_NACK || (Cases[i].Packet == MISSING && Types[k] == PKT_FAULT) ||
                        (Cases[i].Valid && !(Place && Cases[i].Packet == MISSING));
                Check((Status == RPC_S_OK) == Valid, "a verifier", i << 8 | k << 4 | Place);
                if (Status != RPC_S_OK)
                    continue;
                if (Types[k] != PKT_BIND_NACK && Cases[i].Packet != MISSING)
                    Check(Cases[i].Connection == PRIVACY ? Decrypted == Count && !Verified : Verified == Count && !Decrypted,
                          "packets that were checked", i << 8 | k << 4 | Place);
                free(Message.Buffer);
                free(Header);
            }
        }
    }
    SignedInfo.AuthnLevel = RPC_C_AUTHN_LEVEL_PKT_INTEGRITY;

    /* A connection without authentication takes a verifier of any kind as before */
    Connect(&Connection, &Operations);
    Reset();
    NextVerifier.auth_level = NONE;
    AddSigned(PKT_REQUEST, RPC_FLG_FIRST | RPC_FLG_LAST, REQUEST_SIZE, Data, 8);
    NextVerifier = Usual;
    memset(&Message, 0, sizeof(Message));
    Status = RPCRT4_Receive(&Connection, &Header, &Message);
    Check(Status == RPC_S_OK, "a verifier without authentication", Status);
    if (Status == RPC_S_OK)
    {
        free(Message.Buffer);
        free(Header);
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

static ULONG Limit = ~0u, Lookups;
static RPC_STATUS LimitStatus;

RPC_STATUS RPCRT4_GetSizeLimit(RpcConnection *Connection, const RpcPktHdr *Header, ULONG Size, ULONG *Result)
{
    (void)Connection; (void)Header; (void)Size;
    Lookups++;
    *Result = Limit;
    return LimitStatus;
}

enum { PAD_NONE, PAD_LAST, PAD_ALL };

/* Size bytes in pieces of 8 on a server connection, then a small call, which must come through */
static void TestLimit(const struct connection_ops *Ops, UCHAR Type, ULONG Size, BOOL Server, ULONG Padding)
{
    static const UCHAR Data[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    BOOL TooLarge = Server && Size > Limit, Signed = Ops == &SignedOperations;
    RpcConnection Connection;
    RPC_MESSAGE Message = { 0 };
    RpcPktHdr *Header;
    RPC_STATUS Status;
    ULONG At, i, Wrong = 0;

    Connect(&Connection, Ops);
    Connection.server = Server;
    Reset();
    for (At = 0; At < Size; At += 8)
    {
        UCHAR Flags = (At ? 0 : RPC_FLG_FIRST) | (At + 8 >= Size ? RPC_FLG_LAST : 0), Piece[24];
        ULONG Length = min(Size - At, 8), Pad = Padding == PAD_ALL || (Padding == PAD_LAST && (Flags & RPC_FLG_LAST)) ? 16 - Length : 0;

        memset(Piece, 0xee, sizeof(Piece));
        memcpy(Piece, Data, Length);
        NextVerifier.auth_pad_length = Pad;
        if (Signed)
            AddSigned(Type, Flags, REQUEST_SIZE, Piece, Length + Pad);
        else
            Add(Type, Flags, Size, 0, Piece, Length);
    }
    NextVerifier.auth_pad_length = 0;
    if (Signed)
        AddSigned(PKT_REQUEST, RPC_FLG_FIRST | RPC_FLG_LAST, REQUEST_SIZE, Data, 8);
    else
        Add(PKT_REQUEST, RPC_FLG_FIRST | RPC_FLG_LAST, 8, 0, Data, 8);

    Verified = Lookups = 0;
    Status = RPCRT4_Receive(&Connection, &Header, &Message);
    if (TooLarge && Type != PKT_REQUEST)
    {
        Check(Status == RPC_S_PROTOCOL_ERROR && !Message.Buffer, "too large before a call", Status);
        return;
    }
    Check(Status == RPC_S_OK, "a call with a limit", Status);
    if (Status != RPC_S_OK)
        return;
    Check(Connection.RequestTooLarge == TooLarge, "whether it is too large", Size);
    Check(TooLarge ? Message.BufferLength <= 8 : Message.BufferLength == Size, "what is kept", Message.BufferLength);
    Check(Lookups == (Server ? 1 + TooLarge : 0), "lookups of the limit", Lookups);
    Check(!Signed || Verified == (Size + 7) / 8, "signatures checked", Verified);
    if (!TooLarge)
        for (i = 0; i < Message.BufferLength; i++)
            Wrong += ((UCHAR *)Message.Buffer)[i] != Data[i % 8];
    Check(!Wrong, "padding in the data", Wrong);
    if (TooLarge && !Signed)
        Check(LargestBuffer <= max(MAX_FIRST_BUFFER, 2 * Limit), "memory for a call that is refused", LargestBuffer);
    free(Message.Buffer);
    free(Header);

    Status = RPCRT4_Receive(&Connection, &Header, &Message);
    Check(Status == RPC_S_OK && Message.BufferLength == 8 && !Connection.RequestTooLarge, "the next call", Status);
    if (Status == RPC_S_OK)
    {
        free(Message.Buffer);
        free(Header);
    }
}

/* The thread cannot go back to itself after it asked who the client is: nothing more is read */
/* A client that has not finished its login has no keys: its request is read but neither checked nor collected */
static void TestLoginPending(void)
{
    static const UCHAR Data[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    RpcConnection Connection;
    RPC_MESSAGE Message;
    RpcPktHdr *Header = NULL;
    RPC_STATUS Status;

    Connect(&Connection, &SignedOperations);
    Connection.server = TRUE;
    Connection.LoginComplete = FALSE;
    Reset();
    AddSigned(PKT_REQUEST, RPC_FLG_FIRST, REQUEST_SIZE, Data, sizeof(Data));
    AddSigned(PKT_REQUEST, RPC_FLG_LAST, REQUEST_SIZE, Data, sizeof(Data));
    memset(&Message, 0, sizeof(Message));
    Verified = Lookups = 0;
    Status = RPCRT4_Receive(&Connection, &Header, &Message);
    Check(Status == RPC_S_OK, "request during the login", Status);
    Check(!Lookups, "lookups during the login", Lookups);
    Check(!Verified, "signatures checked during the login", Verified);
    Check(Message.BufferLength == sizeof(Data), "earlier fragments kept during the login", Message.BufferLength);
    if (Status == RPC_S_OK)
    {
        free(Message.Buffer);
        free(Header);
    }
}

static void TestLimitFails(void)
{
    static const UCHAR Data[8] = { 0 };
    RpcConnection Connection;
    RPC_MESSAGE Message = { 0 };
    RpcPktHdr *Header;
    RPC_STATUS Status;
    ULONG Half;

    Connect(&Connection, &Operations);
    Connection.server = TRUE;
    Reset();
    Add(PKT_REQUEST, RPC_FLG_FIRST, 8, 0, Data, 8);
    Half = StreamSize;
    Add(PKT_REQUEST, RPC_FLG_LAST, 8, 0, Data, 8);
    LimitStatus = RPC_S_NO_CONTEXT_AVAILABLE;
    Status = RPCRT4_Receive(&Connection, &Header, &Message);
    LimitStatus = RPC_S_OK;
    Check(Status == RPC_S_NO_CONTEXT_AVAILABLE && !Message.Buffer && !Header, "a failed lookup of the limit", Status);
    Check(StreamAt == Half, "bytes read after a failed lookup", StreamAt);

    /* More padding than data */
    Connect(&Connection, &SignedOperations);
    Connection.server = TRUE;
    Reset();
    NextVerifier.auth_pad_length = 9;
    AddSigned(PKT_REQUEST, RPC_FLG_FIRST | RPC_FLG_LAST, REQUEST_SIZE, Data, 8);
    NextVerifier.auth_pad_length = 0;
    Status = RPCRT4_Receive(&Connection, &Header, &Message);
    Check(Status == RPC_S_PROTOCOL_ERROR && !Message.Buffer, "more padding than data", Status);
}

static void TestLimits(void)
{
    static const ULONG Sizes[] = { 8, 992, 999, 1000, 1001, 1008, 2000, 800000 };
    ULONG i, Padding;

    Limit = 1000;
    for (i = 0; i < ARRAYSIZE(Sizes); i++)
    {
        TestLimit(&Operations, PKT_REQUEST, Sizes[i], TRUE, PAD_NONE);
        for (Padding = PAD_NONE; Padding <= PAD_ALL; Padding++)
        {
            TestLimit(&SignedOperations, PKT_REQUEST, Sizes[i], TRUE, Padding);
            TestLimit(&SignedOperations, PKT_REQUEST, Sizes[i], FALSE, Padding);
        }
        TestLimit(&Operations, PKT_REQUEST, Sizes[i], FALSE, PAD_NONE);
        if (Sizes[i] > Limit)
            TestLimit(&Operations, PKT_AUTH3, Sizes[i], TRUE, PAD_NONE);
    }
    Limit = ~0u;
    TestLimit(&Operations, PKT_REQUEST, 800000, TRUE, PAD_NONE);
    TestLimitFails();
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
    TestFaults();
    TestSignedFragments();
    TestVerifiers();
    TestLengths();
    TestLargeCall();
    TestLimits();
    TestLoginPending();
    TestRandom();
    free(Stream);
    printf("%u checks, %u failures\n", Checks, Failures);
    return Failures != 0;
}
