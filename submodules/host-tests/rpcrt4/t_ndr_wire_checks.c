/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Counts and union arms in an RPC buffer have to agree with the parameters
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

/* The host C library declares its own socket types */
#define fd_set host_fd_set
#define select host_select
#define u_long host_u_long
#include <setjmp.h>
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

#include "dll/win32/rpcrt4/ndr_marshall.c"
#undef timeval

static unsigned Checks, Failures;
static jmp_buf Raised;

DECLSPEC_NORETURN void RPC_ENTRY RpcRaiseException(RPC_STATUS Error) { longjmp(Raised, (int)Error); }

#define S(Value) (UCHAR)((Value) & 0xff), (UCHAR)(((Value) >> 8) & 0xff)
#define L(Value) S(Value), S((Value) >> 16)
#define TOP_ULONG (FC_TOP_LEVEL_CONFORMANCE | FC_ULONG)
#define FIELD_ULONG (FC_POINTER_CONFORMANCE | FC_ULONG)

static void *RPC_ENTRY Allocate(SIZE_T Size) { return calloc(1, Size); }
static void RPC_ENTRY Release(void *Memory) { (void)Memory; }

static void Check(int Condition, const char *What, int Error)
{
    Checks++;
    if (!Condition)
    {
        Failures++;
        printf("check failed: %s: error %d\n", What, Error);
    }
}

static MIDL_STUB_MESSAGE Stub;
static RPC_MESSAGE Message;
static MIDL_STUB_DESC Desc;
static ULONG_PTR Cache[256];
static ULONG Data[64];

static void CALLBACK HalfOfStack(PMIDL_STUB_MESSAGE Msg)
{
    Msg->Offset = 0;
    Msg->MaxCount = (*(ULONG *)Msg->StackTop + 1) / 2;
}
static const EXPR_EVAL Evaluate[] = { HalfOfStack };

static void Start(BOOL Client, BOOL Robust, void *StackTop, ULONG Size)
{
    memset(&Stub, 0, sizeof(Stub));
    memset(&Message, 0, sizeof(Message));
    Desc.apfnExprEval = Evaluate;
    Message.Buffer = Data;
    Message.BufferLength = Size;
    Stub.RpcMsg = &Message;
    Stub.StubDesc = &Desc;
    Stub.IsClient = Client;
    Stub.Buffer = Stub.BufferStart = (UCHAR *)Data;
    Stub.BufferEnd = Stub.Buffer + Size;
    Stub.BufferLength = Size;
    Stub.pfnAllocate = Allocate;
    Stub.pfnFree = Release;
    Stub.StackTop = StackTop;
    if (Robust)
        NdrCorrelationInitialize(&Stub, Cache, sizeof(Cache), 0);
}

static int Run(NDR_UNMARSHALL Routine, unsigned char **Memory, const UCHAR *Format, BOOL Pass)
{
    int Error = setjmp(Raised);

    if (!Error)
    {
        Routine(&Stub, Memory, Format, FALSE);
        if (Pass)
            NdrCorrelationPass(&Stub);
    }
    else
    {
        NdrCorrelationFree(&Stub);
    }
    return Error;
}

static void TestTopLevel(void)
{
    static const UCHAR Early[] = { FC_CARRAY, 0, S(1), TOP_ULONG, 0, S(0), S(1), FC_BYTE, FC_END };
    static const UCHAR Late[] = { FC_CARRAY, 0, S(1), TOP_ULONG, 0, S(0), S(0), FC_BYTE, FC_END };
    static const UCHAR Deref[] = { FC_CARRAY, 0, S(1), TOP_ULONG, FC_DEREFERENCE, S(8), S(0), FC_BYTE, FC_END };
    static const UCHAR Callback[] = { FC_CARRAY, 0, S(1), FC_TOP_LEVEL_CONFORMANCE, FC_CALLBACK, S(0), S(0), FC_BYTE, FC_END };
    static const UCHAR Ignored[] = { FC_CARRAY, 0, S(1), TOP_ULONG, 0, S(0), S(8), FC_BYTE, FC_END };
    static const UCHAR Constant[] = { FC_CARRAY, 0, S(1), FC_CONSTANT_CONFORMANCE, 0, S(40), S(1), FC_BYTE, FC_END };
    struct { ULONG Count; ULONG Pad; ULONG *Pointer; } Stack = { 8, 0, &Stack.Count };
    UCHAR Given[32], *Memory;
    int Error, i;

    memset(Data, 0, sizeof(Data));
    Data[0] = 8;
    Start(FALSE, TRUE, &Stack, 12);
    Memory = NULL;
    Error = Run(NdrConformantArrayUnmarshall, &Memory, Early, TRUE);
    Check(!Error && Memory, "the right count", Error);
    Start(FALSE, TRUE, &Stack, 12);
    Memory = NULL;
    Error = Run(NdrConformantArrayUnmarshall, &Memory, Late, TRUE);
    Check(!Error, "the right count, known later", Error);
    Start(FALSE, TRUE, &Stack, 12);
    Memory = NULL;
    Error = Run(NdrConformantArrayUnmarshall, &Memory, Deref, TRUE);
    Check(!Error, "the right count behind a pointer", Error);

    Stack.Count = 1000;
    Start(FALSE, TRUE, &Stack, 12);
    Memory = NULL;
    Error = Run(NdrConformantArrayUnmarshall, &Memory, Early, FALSE);
    Check(Error == RPC_S_INVALID_BOUND, "a parameter above the array", Error);
    Start(FALSE, TRUE, &Stack, 12);
    Memory = NULL;
    Error = Run(NdrConformantArrayUnmarshall, &Memory, Late, FALSE);
    Check(!Error, "the later parameter is not read yet", Error);
    Error = Run(NdrConformantArrayUnmarshall, &Memory, Late, TRUE);
    Start(FALSE, TRUE, &Stack, 12);
    Memory = NULL;
    Error = Run(NdrConformantArrayUnmarshall, &Memory, Late, TRUE);
    Check(Error == RPC_S_INVALID_BOUND, "a later parameter above the array", Error);
    Start(FALSE, TRUE, &Stack, 12);
    Memory = NULL;
    Error = Run(NdrConformantArrayUnmarshall, &Memory, Deref, TRUE);
    Check(Error == RPC_S_INVALID_BOUND, "a count behind a pointer above the array", Error);
    Stack.Pointer = NULL;
    Start(FALSE, TRUE, &Stack, 12);
    Memory = NULL;
    Error = Run(NdrConformantArrayUnmarshall, &Memory, Deref, TRUE);
    Check(Error == RPC_S_INVALID_BOUND, "no count, but elements", Error);
    Stack.Pointer = &Stack.Count;
    Start(FALSE, TRUE, &Stack, 12);
    Memory = NULL;
    Error = Run(NdrConformantArrayUnmarshall, &Memory, Ignored, TRUE);
    Check(!Error, "a descriptor that asks for no check", Error);

    Stack.Count = 15;
    Start(FALSE, TRUE, &Stack, 12);
    Memory = NULL;
    Error = Run(NdrConformantArrayUnmarshall, &Memory, Callback, TRUE);
    Check(!Error, "the right count from a routine", Error);
    Stack.Count = 17;
    Start(FALSE, TRUE, &Stack, 12);
    Memory = NULL;
    Error = Run(NdrConformantArrayUnmarshall, &Memory, Callback, TRUE);
    Check(Error == RPC_S_INVALID_BOUND, "another count from a routine", Error);
    Start(FALSE, TRUE, &Stack, 12);
    Memory = NULL;
    Error = Run(NdrConformantArrayUnmarshall, &Memory, Constant, TRUE);
    Check(Error == RPC_S_INVALID_BOUND, "a count below a constant", Error);

    /* The client has room for 4 bytes, the server sends 8 */
    Stack.Count = 4;
    memset(Given, 0x55, sizeof(Given));
    Start(TRUE, TRUE, &Stack, 12);
    Memory = Given;
    Error = Run(NdrConformantArrayUnmarshall, &Memory, Deref, FALSE);
    Check(Error == RPC_S_INVALID_BOUND && Given[4] == 0x55, "more data than the memory of the client", Error);

    /* More waiting counts than the cache has room for */
    Stack.Count = 8;
    Start(FALSE, TRUE, &Stack, 12);
    for (i = 0, Error = 0; i < 1000 && !Error; i++)
    {
        Stub.Buffer = Stub.BufferStart;
        Memory = NULL;
        Error = Run(NdrConformantArrayUnmarshall, &Memory, Late, FALSE);
    }
    Check(!Error, "1000 waiting counts", Error);
    Stack.Count = 9;
    if ((Error = setjmp(Raised)) == 0)
        NdrCorrelationPass(&Stub);
    Check(Error == RPC_S_INVALID_BOUND, "the waiting counts are compared", Error);
}

static void TestVariance(void)
{
    static const UCHAR Varying[] = { FC_CVARRAY, 0, S(1), TOP_ULONG, 0, S(0), S(1), TOP_ULONG, 0, S(4), S(1), FC_BYTE, FC_END };
    ULONG Stack[2] = { 8, 4 };
    UCHAR *Memory;
    int Error;

    memset(Data, 0, sizeof(Data));
    Data[0] = 8; Data[1] = 0; Data[2] = 4;
    Start(FALSE, TRUE, Stack, 16);
    Memory = NULL;
    Error = Run(NdrConformantVaryingArrayUnmarshall, &Memory, Varying, TRUE);
    Check(!Error, "the right length", Error);
    Stack[1] = 8;
    Start(FALSE, TRUE, Stack, 16);
    Memory = NULL;
    Error = Run(NdrConformantVaryingArrayUnmarshall, &Memory, Varying, TRUE);
    Check(Error == RPC_S_INVALID_BOUND, "a length above the data", Error);

    /* Offset and length together are 3 in 32 bits */
    Stack[1] = 4;
    Data[1] = 0xffffffff;
    Start(FALSE, TRUE, Stack, 16);
    Memory = NULL;
    Error = Run(NdrConformantVaryingArrayUnmarshall, &Memory, Varying, TRUE);
    Check(Error == RPC_S_INVALID_BOUND, "an offset that wraps", Error);
}

/* struct { ULONG First; ULONG Pad; BYTE *Bytes; ULONG Last; }, the count is First or Last */
static void TestComplexStruct(void)
{
    UCHAR Format[] =
    {
        FC_BOGUS_STRUCT, 7, S(24), S(0), S(8),
        FC_LONG, FC_LONG, FC_POINTER, FC_LONG, FC_STRUCTPAD4, FC_END,
        FC_UP, 0, S(2),
        FC_CARRAY, 0, S(1), FIELD_ULONG, 0, S(0), S(1), FC_BYTE, FC_END
    };
    static const UCHAR WithArray[] =
    {
        FC_BOGUS_STRUCT, 3, S(4), S(6), S(0), FC_LONG, FC_END,
        FC_CARRAY, 0, S(1), FC_ULONG, 0, S(-4), S(1), FC_BYTE, FC_END
    };
    BOOL Robust;
    UCHAR *Memory;
    int Error;

    for (Robust = FALSE; Robust <= TRUE; Robust++)
    {
        memset(Data, 0, sizeof(Data));
        Data[0] = 4; Data[2] = 1; Data[3] = 4; Data[4] = 4; Data[5] = 0x01020304;
        Format[24] = 0;
        Start(FALSE, TRUE, NULL, 24);
        if (!Robust)
            Stub.pCorrInfo = NULL;
        Memory = NULL;
        Error = Run(NdrComplexStructUnmarshall, &Memory, Format, TRUE);
        Check(!Error && Memory && **(UCHAR **)(Memory + 8) == 4, "a struct with the right count", Error);
        Data[0] = 5;
        Start(FALSE, TRUE, NULL, 24);
        if (!Robust)
            Stub.pCorrInfo = NULL;
        Memory = NULL;
        Error = Run(NdrComplexStructUnmarshall, &Memory, Format, TRUE);
        Check(Error == RPC_S_INVALID_BOUND, "a struct with an earlier count above the array", Error);
    }

    Format[24] = 16;
    Data[3] = 4;
    Start(FALSE, TRUE, NULL, 24);
    Memory = NULL;
    Error = Run(NdrComplexStructUnmarshall, &Memory, Format, TRUE);
    Check(!Error, "a struct with the right count behind the pointer", Error);
    Data[3] = 400;
    Start(FALSE, TRUE, NULL, 24);
    Memory = NULL;
    Error = Run(NdrComplexStructUnmarshall, &Memory, Format, TRUE);
    Check(Error == RPC_S_INVALID_BOUND, "a struct with a later count above the array", Error);
    Check(!Stub.Memory || Error, "the state is restored", Error);

    memset(Data, 0, sizeof(Data));
    Data[0] = 4; Data[1] = 4;
    Start(FALSE, TRUE, NULL, 12);
    Memory = NULL;
    Error = Run(NdrComplexStructUnmarshall, &Memory, WithArray, TRUE);
    Check(!Error && !Stub.Memory && !Stub.pCorrMemory, "a struct that ends with its array", Error);
    Data[1] = 400;
    Start(FALSE, TRUE, NULL, 12);
    Memory = NULL;
    Error = Run(NdrComplexStructUnmarshall, &Memory, WithArray, TRUE);
    Check(Error == RPC_S_INVALID_BOUND, "a struct that ends with a smaller array", Error);
    Data[0] = Data[1] = 0xfffffffe;
    Start(FALSE, TRUE, NULL, 12);
    Memory = NULL;
    Error = Run(NdrComplexStructUnmarshall, &Memory, WithArray, TRUE);
    Check(Error != 0 && !Memory, "a struct whose size wraps", Error);
}

static void TestConformantStruct(void)
{
    static const UCHAR Format[] =
    {
        FC_CSTRUCT, 3, S(4), S(4), FC_LONG, FC_END,
        FC_CARRAY, 0, S(1), FC_ULONG, 0, S(-4), S(1), FC_BYTE, FC_END
    };
    UCHAR *Memory;
    int Error;

    memset(Data, 0, sizeof(Data));
    Data[0] = 4; Data[1] = 4;
    Start(FALSE, TRUE, NULL, 12);
    Memory = NULL;
    Error = Run(NdrConformantStructUnmarshall, &Memory, Format, TRUE);
    Check(!Error, "a simple struct with the right count", Error);
    Data[1] = 400;
    Start(FALSE, TRUE, NULL, 12);
    Memory = NULL;
    Error = Run(NdrConformantStructUnmarshall, &Memory, Format, TRUE);
    Check(Error == RPC_S_INVALID_BOUND, "a simple struct with a count above the array", Error);
}

static void TestUnion(void)
{
    UCHAR Format[] =
    {
        FC_NON_ENCAPSULATED_UNION, FC_ULONG, TOP_ULONG, 0, S(0), S(1), S(2),
        S(8), S(2), L(1), S(0x8008), L(2), S(0x800b), S(0xffff)
    };
    static const UCHAR Encapsulated[] =
    {
        FC_ENCAPSULATED_UNION, 0x80 | FC_ULONG, S(8), S(2), L(1), S(0x8008), L(2), S(0x800b), S(0xffff)
    };
    ULONG Stack = 1;
    UCHAR *Memory;
    int Error;

    memset(Data, 0, sizeof(Data));
    Data[0] = 1; Data[1] = 77;
    Start(FALSE, TRUE, &Stack, 16);
    Memory = NULL;
    Error = Run(NdrNonEncapsulatedUnionUnmarshall, &Memory, Format, TRUE);
    Check(!Error && *(ULONG *)Memory == 77, "the right arm", Error);
    Format[1] = FC_ENUM32;
    Start(FALSE, TRUE, &Stack, 16);
    Memory = NULL;
    Error = Run(NdrNonEncapsulatedUnionUnmarshall, &Memory, Format, TRUE);
    Check(!Error && *(ULONG *)Memory == 77, "the right arm of an enum", Error);
    Format[1] = FC_ULONG;
    Stack = 2;
    Start(FALSE, TRUE, &Stack, 16);
    Memory = NULL;
    Error = Run(NdrNonEncapsulatedUnionUnmarshall, &Memory, Format, TRUE);
    Check(Error == RPC_X_BAD_STUB_DATA, "another arm than the parameter says", Error);
    Format[6] = 0;
    Start(FALSE, TRUE, &Stack, 16);
    Memory = NULL;
    Error = Run(NdrNonEncapsulatedUnionUnmarshall, &Memory, Format, TRUE);
    Check(Error == RPC_X_BAD_STUB_DATA, "another arm than a later parameter says", Error);

    Start(FALSE, TRUE, NULL, 2);
    Memory = NULL;
    Error = Run(NdrEncapsulatedUnionUnmarshall, &Memory, Encapsulated, TRUE);
    Check(Error == RPC_X_BAD_STUB_DATA && !Memory, "a cut off discriminant", Error);
    Start(FALSE, TRUE, NULL, 16);
    if ((Error = setjmp(Raised)) == 0)
        NdrEncapsulatedUnionMemorySize(&Stub, Encapsulated);
    Check(!Error && Stub.Buffer == Stub.BufferStart + 8, "the size of an encapsulated union", Error);
}

int main(void)
{
    setbuf(stdout, NULL);
    TestTopLevel();
    TestVariance();
    TestComplexStruct();
    TestConformantStruct();
    TestUnion();
    printf("%u checks, %u failures\n", Checks, Failures);
    return Failures != 0;
}
