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

const char *wine_dbgstr_an(const char *s, int n) { (void)s; (void)n; return ""; }
const char *wine_dbgstr_wn(const WCHAR *s, int n) { (void)s; (void)n; return ""; }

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
    Data[2] = Stack[1] = 0;
    Start(FALSE, TRUE, Stack, 12);
    Memory = NULL;
    Error = Run(NdrConformantVaryingArrayUnmarshall, &Memory, Varying, TRUE);
    Check(!Error && Memory && Stub.Buffer == Stub.BufferEnd, "a varying array without elements", Error);
    Data[2] = 4;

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

/* Union with 8 bytes behind a switch of 4 bytes and padding: LONG, HYPER, unique pointer to LONG, empty default */
static const UCHAR Sized[] =
{
    FC_ENCAPSULATED_UNION, 0x80 | FC_ULONG, S(8), S(3), L(1), S(0x8008), L(2), S(0x800b), L(3), S(4), S(0),
    FC_UP, FC_SIMPLE_POINTER, FC_LONG, FC_PAD
};

static void CheckSize(NDR_MEMORYSIZE Routine, const UCHAR *Format, BOOL Robust, void *Stack, ULONG Fixed,
                      ULONG Referent, ULONG Wire, const char *What)
{
    ULONG Size = 0;
    int Error;

    Start(FALSE, Robust, Stack, Wire);
    if ((Error = setjmp(Raised)) == 0)
        Size = Routine(&Stub, Format);
    Check(!Error && Size == Fixed, What, Error);
    Check(!Error && Stub.MemorySize == Fixed + Referent, What, Error);
    Check(!Error && Stub.Buffer == Stub.BufferStart + Wire, What, Error);
    NdrCorrelationFree(&Stub);
}

static void TestUnionSize(void)
{
    static const UCHAR Legacy[] =
    {
        FC_NON_ENCAPSULATED_UNION, FC_ULONG, TOP_ULONG, 0, S(0), S(2),
        S(8), S(2), L(1), S(0x8008), L(2), S(0x800b), S(0)
    };
    static const UCHAR InStruct[] =
    {
        FC_BOGUS_STRUCT, 7, S(24), S(0), S(0), FC_EMBEDDED_COMPLEX, 0, S(6), FC_LONG, FC_STRUCTPAD4, FC_END, FC_PAD,
        FC_ENCAPSULATED_UNION, 0x80 | FC_ULONG, S(8), S(1), L(1), S(0x8008), S(0)
    };
    ULONG Stack = 1, *Target;
    UCHAR *Memory;
    int Error;

    memset(Data, 0, sizeof(Data));
    Data[0] = 1; Data[1] = 77; Data[2] = 88;
    CheckSize(NdrEncapsulatedUnionMemorySize, Sized, TRUE, NULL, 16, 0, 8, "the size of a LONG arm");
    CheckSize(NdrNonEncapsulatedUnionMemorySize, Legacy, FALSE, &Stack, 8, 0, 8, "the size of a LONG arm, legacy");
    Start(FALSE, FALSE, &Stack, 8);
    Memory = NULL;
    Error = Run(NdrNonEncapsulatedUnionUnmarshall, &Memory, Legacy, TRUE);
    Check(!Error && Memory && *(ULONG *)Memory == 77, "a union with a legacy descriptor", Error);
    Start(FALSE, TRUE, NULL, 12);
    Memory = NULL;
    Error = Run(NdrComplexStructUnmarshall, &Memory, InStruct, TRUE);
    Check(!Error && Memory && *(ULONG *)(Memory + 8) == 77 && *(ULONG *)(Memory + 16) == 88,
          "a field behind a union in a struct", Error);

    Data[0] = 2;
    CheckSize(NdrEncapsulatedUnionMemorySize, Sized, TRUE, NULL, 16, 0, 16, "the size of a HYPER arm");
    CheckSize(NdrNonEncapsulatedUnionMemorySize, Legacy, FALSE, &Stack, 8, 0, 16, "the size of a HYPER arm, legacy");
    Data[0] = 9;
    CheckSize(NdrEncapsulatedUnionMemorySize, Sized, TRUE, NULL, 16, 0, 4, "the size of an empty default arm");
    CheckSize(NdrNonEncapsulatedUnionMemorySize, Legacy, FALSE, &Stack, 8, 0, 4, "the size of an empty default arm, legacy");

    Data[0] = 3; Data[1] = 0;
    CheckSize(NdrEncapsulatedUnionMemorySize, Sized, TRUE, NULL, 16, 0, 8, "the size of a null pointer arm");
    Start(FALSE, TRUE, NULL, 8);
    Memory = NULL;
    Error = Run(NdrEncapsulatedUnionUnmarshall, &Memory, Sized, TRUE);
    Check(!Error && Memory && !*(void **)(Memory + 8), "a null pointer arm", Error);
    Data[1] = 0x20000;
    CheckSize(NdrEncapsulatedUnionMemorySize, Sized, TRUE, NULL, 16, 4, 12, "the size of a pointer arm");
    Start(FALSE, TRUE, NULL, 12);
    Memory = NULL;
    Error = Run(NdrEncapsulatedUnionUnmarshall, &Memory, Sized, TRUE);
    Target = !Error && Memory ? *(ULONG **)(Memory + 8) : NULL;
    Check(Target && *Target == 88, "a pointer arm", Error);
}

/* Stubs without /robust have descriptors of four bytes and no flags */
static void TestLegacy(void)
{
    static const UCHAR Array[] = { FC_CARRAY, 0, S(1), TOP_ULONG, 0, S(0), FC_BYTE, FC_END };
    static const UCHAR Varying[] = { FC_CVARRAY, 0, S(1), TOP_ULONG, 0, S(0), TOP_ULONG, 0, S(4), FC_BYTE, FC_END };
    static const UCHAR WithArray[] =
    {
        FC_BOGUS_STRUCT, 3, S(4), S(6), S(0), FC_LONG, FC_END,
        FC_CARRAY, 0, S(1), FC_ULONG, 0, S(-4), FC_BYTE, FC_END
    };
    ULONG Stack[2] = { 8, 4 };
    UCHAR *Memory;
    int Error;

    memset(Data, 0, sizeof(Data));
    Data[0] = 8; Data[1] = 0x04030201;
    Start(FALSE, FALSE, Stack, 12);
    Memory = NULL;
    Error = Run(NdrConformantArrayUnmarshall, &Memory, Array, TRUE);
    Check(!Error && Memory && Memory[3] == 4 && Stub.Buffer == Stub.BufferEnd, "a legacy array", Error);
    Data[1] = 0; Data[2] = 4; Data[3] = 0x04030201;
    Start(FALSE, FALSE, Stack, 16);
    Memory = NULL;
    Error = Run(NdrConformantVaryingArrayUnmarshall, &Memory, Varying, TRUE);
    Check(!Error && Memory && Memory[3] == 4 && Stub.Buffer == Stub.BufferEnd, "a legacy varying array", Error);
    Data[2] = Stack[1] = 0;
    Start(FALSE, FALSE, Stack, 12);
    Memory = NULL;
    Error = Run(NdrConformantVaryingArrayUnmarshall, &Memory, Varying, TRUE);
    Check(!Error && Memory && Stub.Buffer == Stub.BufferEnd, "a legacy varying array without elements", Error);

    Data[0] = Data[1] = 4; Data[2] = 0x04030201;
    Start(FALSE, FALSE, NULL, 12);
    Memory = NULL;
    Error = Run(NdrComplexStructUnmarshall, &Memory, WithArray, TRUE);
    Check(!Error && Memory && Memory[7] == 4 && Stub.Buffer == Stub.BufferEnd, "a legacy struct with an array", Error);
    Data[1] = 400;
    Start(FALSE, FALSE, NULL, 12);
    Memory = NULL;
    Error = Run(NdrComplexStructUnmarshall, &Memory, WithArray, TRUE);
    Check(Error == RPC_S_INVALID_BOUND, "a legacy struct with a count above the array", Error);
}

/* [in, out] ULONG *Count, [out, size_is(*Count)] BYTE *Bytes: the reply has the array before the new count */
static void TestReply(void)
{
    static const UCHAR Later[] = { FC_CARRAY, 0, S(1), TOP_ULONG, 0, S(0), S(0), FC_BYTE, FC_END };
    ULONG Count, New;
    UCHAR Given[8], *Memory;
    int Error;

    for (New = 4; New <= 5; New++)
    {
        memset(Data, 0, sizeof(Data));
        Data[0] = 4; Data[1] = 0x04030201;
        memset(Given, 0x55, sizeof(Given));
        Count = 8;
        Start(TRUE, TRUE, &Count, 8);
        Memory = Given;
        Error = Run(NdrConformantArrayUnmarshall, &Memory, Later, FALSE);
        Check(!Error && Memory == Given && Given[3] == 4 && Given[4] == 0x55, "a shorter reply", Error);
        Count = New;
        if ((Error = setjmp(Raised)) == 0)
            NdrCorrelationPass(&Stub);
        Check(Error == (New == 4 ? 0 : RPC_S_INVALID_BOUND), "the count behind the reply", Error);
    }
}

/* A server that needs more room announces the size and sends less */
static void TestTooSmall(void)
{
    static const UCHAR String[] = { FC_C_CSTRING, FC_STRING_SIZED, TOP_ULONG, 0, S(0), S(0) };
    static const UCHAR WideString[] = { FC_C_WSTRING, FC_STRING_SIZED, TOP_ULONG, 0, S(0), S(0) };
    static const UCHAR Varying[] = { FC_CVARRAY, 0, S(1), TOP_ULONG, 0, S(0), S(0), TOP_ULONG, 0, S(4), S(0), FC_BYTE, FC_END };
    static const UCHAR Complex[] = { FC_BOGUS_ARRAY, 0, S(0), TOP_ULONG, 0, S(0), S(0), TOP_ULONG, 0, S(4), S(0), FC_BYTE, FC_END };
    static const UCHAR Pointers[] =
    {
        FC_CVARRAY, 3, S(4), TOP_ULONG, 0, S(0), S(0), TOP_ULONG, 0, S(4), S(0),
        FC_PP, FC_PAD, FC_VARIABLE_REPEAT, FC_FIXED_OFFSET, S(4), S(0), S(0), FC_END, FC_PAD, FC_LONG, FC_END
    };
    static const struct { NDR_UNMARSHALL Routine; const UCHAR *Format; ULONG Width; const char *Name; } Cases[] =
    {
        { NdrConformantStringUnmarshall, String, 1, "a string" },
        { NdrConformantStringUnmarshall, WideString, 2, "a wide string" },
        { NdrConformantVaryingArrayUnmarshall, Varying, 1, "a varying array" },
        { NdrComplexArrayUnmarshall, Complex, 1, "a complex array" },
    };
    ULONG Stack[2], i, k, Count;
    UCHAR Given[96], *Memory, *Bytes;
    int Error;

    for (i = 0; i < ARRAYSIZE(Cases); i++)
    {
        for (Count = 1; Count <= 4; Count += 3)
        {
            memset(Data, 0, sizeof(Data));
            Data[0] = 21; Data[2] = Count;
            Bytes = (UCHAR *)&Data[3];
            for (k = 0; k + 1 < Count; k++)
                Bytes[k * Cases[i].Width] = 'a';
            memset(Given, 0x55, sizeof(Given));
            Stack[0] = 3; Stack[1] = 1;
            Start(TRUE, TRUE, Stack, 12 + Count * Cases[i].Width);
            Memory = Given;
            Error = Run(Cases[i].Routine, &Memory, Cases[i].Format, FALSE);
            if (Count == 1)
            {
                Check(!Error && Memory == Given && !Given[0] && Given[Cases[i].Width] == 0x55, Cases[i].Name, Error);
                Stack[0] = 21;
                if ((Error = setjmp(Raised)) == 0)
                    NdrCorrelationPass(&Stub);
                Check(!Error, Cases[i].Name, Error);
            }
            else
            {
                for (k = 0; k < sizeof(Given) && Given[k] == 0x55; k++);
                Check(Error == RPC_S_INVALID_BOUND && k == sizeof(Given), Cases[i].Name, Error);
            }
        }
    }

    /* The offset counts too */
    memset(Data, 0, sizeof(Data));
    Data[0] = 21; Data[1] = 3; Data[2] = 1;
    memset(Given, 0x55, sizeof(Given));
    Stack[0] = 3; Stack[1] = 1;
    Start(TRUE, TRUE, Stack, 13);
    Memory = Given;
    Error = Run(NdrConformantVaryingArrayUnmarshall, &Memory, Varying, FALSE);
    Check(Error == RPC_S_INVALID_BOUND && Given[3] == 0x55, "an element behind the memory of the client", Error);

    /* The pointers of all 21 elements would be written */
    Data[1] = 0;
    Start(TRUE, TRUE, Stack, 16);
    Memory = Given;
    Error = Run(NdrConformantVaryingArrayUnmarshall, &Memory, Pointers, FALSE);
    Check(Error == RPC_S_INVALID_BOUND, "pointers in all announced elements", Error);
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
}

int main(void)
{
    setbuf(stdout, NULL);
    TestTopLevel();
    TestVariance();
    TestComplexStruct();
    TestConformantStruct();
    TestUnion();
    TestUnionSize();
    TestLegacy();
    TestReply();
    TestTooSmall();
    printf("%u checks, %u failures\n", Checks, Failures);
    return Failures != 0;
}
