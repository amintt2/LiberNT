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
const char *wine_dbg_sprintf(const char *format, ...) { (void)format; return ""; }

#include "dll/win32/rpcrt4/ndr_marshall.c"
#undef timeval

static unsigned Checks, Failures;
static jmp_buf Raised;

DECLSPEC_NORETURN void RPC_ENTRY RpcRaiseException(RPC_STATUS Error) { longjmp(Raised, (int)Error); }

#define S(Value) (UCHAR)((Value) & 0xff), (UCHAR)(((Value) >> 8) & 0xff)
#define L(Value) S(Value), S((Value) >> 16)
#define TOP_ULONG (FC_TOP_LEVEL_CONFORMANCE | FC_ULONG)
#define FIELD_ULONG (FC_POINTER_CONFORMANCE | FC_ULONG)

static SIZE_T Allocated;
static void *RPC_ENTRY Allocate(SIZE_T Size) { Allocated += Size; return calloc(1, Size); }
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
static ULONG Data[256];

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
    Allocated = 0;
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

    Format[24] = 8 + sizeof(void *);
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
static void TestPointerLayout(void)
{
    static const UCHAR One[] = { FC_PP, FC_PAD, FC_NO_REPEAT, FC_PAD, S(0), S(0), FC_UP, FC_SIMPLE_POINTER, FC_LONG, FC_PAD, FC_END, FC_LONG, FC_END };
    static const UCHAR Sent[] =
    {
        FC_PP, FC_PAD, FC_NO_REPEAT, FC_PAD, S(0), S(0), FC_UP, FC_SIMPLE_POINTER, FC_LONG, FC_PAD,
        FC_VARIABLE_REPEAT, FC_VARIABLE_OFFSET, S(4), S(0), S(0), FC_END
    };
    static const UCHAR All[] =
    {
        FC_PP, FC_PAD, FC_NO_REPEAT, FC_PAD, S(0), S(0), FC_UP, FC_SIMPLE_POINTER, FC_LONG, FC_PAD,
        FC_VARIABLE_REPEAT, FC_FIXED_OFFSET, S(4), S(0), S(0), FC_END
    };

    Check(!has_pointers_in_all_elements(One), "a pointer that is not repeated", 0);
    Check(!has_pointers_in_all_elements(Sent), "pointers in the sent elements behind one that is not repeated", 0);
    Check(has_pointers_in_all_elements(All), "pointers in all elements behind one that is not repeated", 0);
}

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

/* Layouts: the compiler says where the fields of a union are, and the format strings are built from that */
typedef DECLSPEC_ALIGN(8) ULONGLONG HYPER8;
typedef struct { USHORT First; USHORT Second; USHORT Third; } SIMPLE;
typedef struct { ULONG First; HYPER8 Second; BYTE Third; } COMPLEX;
typedef struct { BYTE Bytes[9]; } BYTES;
typedef struct { USHORT Tag; union { HYPER8 Arm; } u; } NESTED;
typedef struct { ULONG Tag; union { BYTE Arm; } u; } NESTED_SMALL;
typedef struct { NESTED_SMALL Elements[3]; BYTE Last; } WITH_ARRAY;

static UCHAR Built[1024];
static ULONG Used;

static ULONG Put(const void *Bytes, ULONG Size)
{
    memcpy(Built + Used, Bytes, Size);
    Used += Size;
    return Used - Size;
}
static ULONG Put16(ULONG Value) { USHORT Short = (USHORT)Value; return Put(&Short, 2); }
#define PUT(...) Put((const UCHAR[]){ __VA_ARGS__ }, sizeof((const UCHAR[]){ __VA_ARGS__ }))

/* Kind is a base type, or 0 for the type at Type */
typedef struct { UCHAR Kind; ULONG Type; ULONG Offset; ULONG Size; } PART;

static void PutArm(PART Arm)
{
    Put16(Arm.Kind ? 0x8000 | Arm.Kind : Arm.Type - Used);
}

static ULONG BuildUnion(UCHAR Switch, ULONG Increment, ULONG Storage, PART Arm)
{
    ULONG Start = PUT(FC_ENCAPSULATED_UNION, (UCHAR)(Increment << 4 | Switch), S(Storage), S(1), L(1));

    PutArm(Arm);
    PUT(S(0));
    return Start;
}

static ULONG BuildStruct(ULONG Align, ULONG Size, const PART *Parts, ULONG Count)
{
    ULONG Start = PUT(FC_BOGUS_STRUCT, (UCHAR)(Align - 1), S(Size), S(0), S(0)), End = 0, i;

    for (i = 0; i < Count; End = Parts[i].Offset + Parts[i].Size, i++)
    {
        if (Parts[i].Kind)
        {
            for (; End < Parts[i].Offset; End++)
                PUT(FC_STRUCTPAD1);
            PUT(Parts[i].Kind);
        }
        else
        {
            PUT(FC_EMBEDDED_COMPLEX, (UCHAR)(Parts[i].Offset - End));
            Put16(Parts[i].Type - Used);
        }
    }
    for (; End < Size; End++)
        PUT(FC_STRUCTPAD1);
    PUT(FC_END);
    return Start;
}

static ULONG BuildArray(ULONG Align, ULONG Count, ULONG Type)
{
    ULONG Start = PUT(FC_BOGUS_ARRAY, (UCHAR)(Align - 1), S(Count), L(-1), S(0), L(-1), S(0), FC_EMBEDDED_COMPLEX, 0);

    Put16(Type - Used);
    PUT(FC_PAD, FC_END);
    return Start;
}

#define FIELD(Kind, Type, Struct, Name) { Kind, Type, FIELD_OFFSET(Struct, Name), sizeof(((Struct *)0)->Name) }

/* Every routine has to find each field where the compiler has put it, and to count the memory once */
static void CheckLayout(ULONG Type, const void *Object, ULONG Size, const char *Switch, const char *Arm, const char *Where)
{
    const UCHAR *Format = Built + Type;
    static HYPER8 Source[128];
    ULONG Wire = 0, Length = 0, Counted = 0, Expected;
    UCHAR *Memory = NULL;
    char What[160];
    int Error;

    snprintf(What, sizeof(What), "switch %s, arm %s, %s", Switch, Arm, Where);
    memset(Source, 0xee, sizeof(Source));
    memcpy(Source, Object, Size);
    memset(Data, 0xcc, sizeof(Data));
    Start(TRUE, TRUE, NULL, sizeof(Data));
    NdrAllocate(&Stub, Size);
    Expected = Allocated;
    Check(EmbeddedComplexSize(&Stub, Format) == Size, What, EmbeddedComplexSize(&Stub, Format));
    if ((Error = setjmp(Raised)) == 0)
    {
        NdrMarshaller[*Format & NDR_TABLE_MASK](&Stub, (UCHAR *)Source, Format);
        Wire = Stub.Buffer - Stub.BufferStart;
        Stub.BufferLength = 0;
        NdrBufferSizer[*Format & NDR_TABLE_MASK](&Stub, (UCHAR *)Source, Format);
        Length = Stub.BufferLength;
    }
    Check(!Error && Wire && Length >= Wire, What, Error);

    Start(FALSE, TRUE, NULL, Wire);
    if ((Error = setjmp(Raised)) == 0)
    {
        ULONG Returned = NdrMemorySizer[*Format & NDR_TABLE_MASK](&Stub, Format);

        Counted = Stub.MemorySize;
        Check(Returned == Size, What, Returned);
    }
    Check(!Error && Counted == Size, What, Error ? Error : (int)Counted);
    Check(!Error && Stub.Buffer == Stub.BufferEnd, What, Error);

    Start(FALSE, TRUE, NULL, Wire);
    Error = Run(NdrUnmarshaller[*Format & NDR_TABLE_MASK], &Memory, Format, TRUE);
    Check(!Error && Allocated == Expected, What, Error ? Error : (int)Allocated);
    Check(!Error && Allocated >= Expected && !memcmp(Memory, Object, Size), What, Error);
    Check(!Error && Stub.Buffer == Stub.BufferEnd, What, Error);
}

#define LAYOUT(SwitchType, SwitchFc, Arms, ArmKind, ArmType, ...) \
do { \
    typedef struct { SwitchType Tag; union { Arms Arm; } u; } ALONE; \
    typedef struct { ALONE Union; BYTE After; } FOLLOWED; \
    typedef struct { BYTE Before; ALONE One; BYTE After; ALONE Array[3]; USHORT Last; } MIXED; \
    typedef struct { ULONG Tag; union { ALONE Arm; } u; } OUTER; \
    typedef struct { BYTE Tag; union { FOLLOWED Arm; } u; } OUTER_STRUCT; \
    static const Arms Value = __VA_ARGS__; \
    const PART Arm = { ArmKind, ArmType, 0, 0 }; \
    ULONG Keep = Used, Union, Followed, Mixed, Array, Outer, OuterStruct, Tag; \
    Union = BuildUnion(SwitchFc, FIELD_OFFSET(ALONE, u), sizeof(((ALONE *)0)->u), Arm); \
    Array = BuildArray(__alignof__(ALONE), 3, Union); \
    Followed = BuildStruct(__alignof__(FOLLOWED), sizeof(FOLLOWED), \
                           (PART[]){ FIELD(0, Union, FOLLOWED, Union), FIELD(FC_BYTE, 0, FOLLOWED, After) }, 2); \
    Mixed = BuildStruct(__alignof__(MIXED), sizeof(MIXED), \
                        (PART[]){ FIELD(FC_BYTE, 0, MIXED, Before), FIELD(0, Union, MIXED, One), \
                                  FIELD(FC_BYTE, 0, MIXED, After), FIELD(0, Array, MIXED, Array), \
                                  FIELD(FC_USHORT, 0, MIXED, Last) }, 5); \
    Outer = BuildUnion(FC_ULONG, FIELD_OFFSET(OUTER, u), sizeof(((OUTER *)0)->u), (PART){ 0, Union }); \
    OuterStruct = BuildUnion(FC_USMALL, FIELD_OFFSET(OUTER_STRUCT, u), sizeof(((OUTER_STRUCT *)0)->u), (PART){ 0, Followed }); \
    for (Tag = 1; Tag <= 9; Tag += 8) \
    { \
        const char *Name = Tag == 1 ? #Arms : #Arms " (empty default)"; \
        struct { ALONE Alone; ALONE Array[3]; FOLLOWED Followed; MIXED Mixed; OUTER Outer; OUTER_STRUCT OuterStruct; } Object; \
        int i; \
        memset(&Object, 0, sizeof(Object)); \
        Object.Alone.Tag = Tag; \
        if (Tag == 1) \
            memcpy(&Object.Alone.u.Arm, &Value, sizeof(Value)); \
        for (i = 0; i < 3; i++) \
            Object.Array[i] = Object.Mixed.Array[i] = Object.Alone; \
        Object.Followed.Union = Object.Mixed.One = Object.Outer.u.Arm = Object.OuterStruct.u.Arm.Union = Object.Alone; \
        Object.Followed.After = Object.Mixed.After = Object.OuterStruct.u.Arm.After = 0xa5; \
        Object.Mixed.Before = 0x5a; \
        Object.Mixed.Last = 0x1234; \
        Object.Outer.Tag = Object.OuterStruct.Tag = 1; \
        CheckLayout(Union, &Object.Alone, sizeof(Object.Alone), #SwitchType, Name, "alone"); \
        CheckLayout(Array, Object.Array, sizeof(Object.Array), #SwitchType, Name, "in an array"); \
        CheckLayout(Followed, &Object.Followed, sizeof(Object.Followed), #SwitchType, Name, "with a field behind it"); \
        CheckLayout(Mixed, &Object.Mixed, sizeof(Object.Mixed), #SwitchType, Name, "in a struct with an array"); \
        CheckLayout(Outer, &Object.Outer, sizeof(Object.Outer), #SwitchType, Name, "in a union"); \
        CheckLayout(OuterStruct, &Object.OuterStruct, sizeof(Object.OuterStruct), #SwitchType, Name, "in a struct in a union"); \
    } \
    Used = Keep; \
} while (0)

/* struct { Tag; [switch_is(Tag)] union; BYTE After; } */
#define LAYOUT_PLAIN(SwitchType, SwitchFc, Arms, ArmKind, ArmType, ...) \
do { \
    typedef struct { SwitchType Tag; union { Arms Arm; } u; BYTE After; } PLAIN; \
    static const Arms Value = __VA_ARGS__; \
    ULONG Keep = Used, Union, Plain, Tag; \
    Union = PUT(FC_NON_ENCAPSULATED_UNION, SwitchFc, SwitchFc == FC_ENUM16 ? FC_SHORT : SwitchFc, 0, S(-FIELD_OFFSET(PLAIN, u)), S(1), S(2), \
                S(sizeof(((PLAIN *)0)->u)), S(1), L(1)); \
    PutArm((PART){ ArmKind, ArmType }); \
    PUT(S(0)); \
    Plain = BuildStruct(__alignof__(PLAIN), sizeof(PLAIN), \
                        (PART[]){ FIELD(SwitchFc, 0, PLAIN, Tag), FIELD(0, Union, PLAIN, u), \
                                  FIELD(FC_BYTE, 0, PLAIN, After) }, 3); \
    for (Tag = 1; Tag <= 9; Tag += 8) \
    { \
        PLAIN Object; \
        memset(&Object, 0, sizeof(Object)); \
        Object.Tag = Tag; \
        if (Tag == 1) \
            memcpy(&Object.u.Arm, &Value, sizeof(Value)); \
        Object.After = 0xa5; \
        CheckLayout(Plain, &Object, sizeof(Object), #SwitchType, Tag == 1 ? #Arms : #Arms " (empty default)", \
                    "switch outside of the union"); \
    } \
    Used = Keep; \
} while (0)

#define EVERY_ARM(Macro, SwitchType, SwitchFc) \
do { \
    Macro(SwitchType, SwitchFc, BYTE, FC_BYTE, 0, 0x11); \
    Macro(SwitchType, SwitchFc, USHORT, FC_USHORT, 0, 0x1122); \
    Macro(SwitchType, SwitchFc, ULONG, FC_ULONG, 0, 0x11223344); \
    Macro(SwitchType, SwitchFc, HYPER8, FC_HYPER, 0, 0x1122334455667788ULL); \
    Macro(SwitchType, SwitchFc, PVOID, 0, Pointer, NULL); \
    Macro(SwitchType, SwitchFc, BYTES, 0, Bytes, { { 1, 2, 3, 4, 5, 6, 7, 8, 9 } }); \
    Macro(SwitchType, SwitchFc, SIMPLE, 0, Simple, { 1, 2, 3 }); \
    Macro(SwitchType, SwitchFc, COMPLEX, 0, Complex, { 1, 2, 3 }); \
    Macro(SwitchType, SwitchFc, NESTED, 0, Nested, { 1, { 2 } }); \
    Macro(SwitchType, SwitchFc, NESTED_SMALL, 0, NestedSmall, { 1, { 2 } }); \
    Macro(SwitchType, SwitchFc, WITH_ARRAY, 0, WithArray, { { { 1, { 2 } }, { 1, { 3 } }, { 1, { 4 } } }, 5 }); \
} while (0)

static void TestLayout(void)
{
    ULONG Pointer, Bytes, Simple, Complex, Nested, NestedSmall, WithArray, Array;

    Used = 0;
    Pointer = PUT(FC_UP, FC_SIMPLE_POINTER, FC_LONG, FC_PAD);
    Bytes = PUT(FC_SMFARRAY, 0, S(9), FC_BYTE, FC_END);
    Simple = PUT(FC_STRUCT, 1, S(6), FC_SHORT, FC_SHORT, FC_SHORT, FC_END);
    Complex = BuildStruct(__alignof__(COMPLEX), sizeof(COMPLEX),
                          (PART[]){ FIELD(FC_ULONG, 0, COMPLEX, First), FIELD(FC_HYPER, 0, COMPLEX, Second),
                                    FIELD(FC_BYTE, 0, COMPLEX, Third) }, 3);
    Nested = BuildUnion(FC_USHORT, FIELD_OFFSET(NESTED, u), sizeof(((NESTED *)0)->u), (PART){ FC_HYPER });
    NestedSmall = BuildUnion(FC_ULONG, FIELD_OFFSET(NESTED_SMALL, u), sizeof(((NESTED_SMALL *)0)->u), (PART){ FC_BYTE });
    Array = BuildArray(__alignof__(NESTED_SMALL), 3, NestedSmall);
    WithArray = BuildStruct(__alignof__(WITH_ARRAY), sizeof(WITH_ARRAY),
                            (PART[]){ FIELD(0, Array, WITH_ARRAY, Elements), FIELD(FC_BYTE, 0, WITH_ARRAY, Last) }, 2);

    EVERY_ARM(LAYOUT, BYTE, FC_USMALL);
    EVERY_ARM(LAYOUT, USHORT, FC_USHORT);
    EVERY_ARM(LAYOUT, ULONG, FC_ULONG);
    EVERY_ARM(LAYOUT, UINT, FC_ENUM16);
    EVERY_ARM(LAYOUT, HYPER8, FC_HYPER);
    EVERY_ARM(LAYOUT_PLAIN, BYTE, FC_USMALL);
    EVERY_ARM(LAYOUT_PLAIN, USHORT, FC_USHORT);
    EVERY_ARM(LAYOUT_PLAIN, ULONG, FC_ULONG);
    EVERY_ARM(LAYOUT_PLAIN, UINT, FC_ENUM16);
}

/* What the arms point to is counted on top of the memory of the union, and only once */
static void TestReferents(void)
{
    typedef struct { ULONG Tag; union { ULONG *Arm; } u; } ALONE;
    typedef struct { ALONE Array[2]; BYTE After; } HOLDER;
    typedef struct { BYTE Tag; union { HOLDER Arm; } u; } OUTER;
    ULONG Pointer, Union, Array, Holder, Outer, Values[2] = { 77, 88 }, Wire;
    HOLDER Object;
    OUTER Whole;
    UCHAR *Memory = NULL;
    int Error, i;

    Used = 0;
    Pointer = PUT(FC_UP, FC_SIMPLE_POINTER, FC_LONG, FC_PAD);
    Union = BuildUnion(FC_ULONG, FIELD_OFFSET(ALONE, u), sizeof(((ALONE *)0)->u), (PART){ 0, Pointer });
    Array = BuildArray(__alignof__(ALONE), 2, Union);
    Holder = BuildStruct(__alignof__(HOLDER), sizeof(HOLDER),
                         (PART[]){ FIELD(0, Array, HOLDER, Array), FIELD(FC_BYTE, 0, HOLDER, After) }, 2);
    Outer = BuildUnion(FC_USMALL, FIELD_OFFSET(OUTER, u), sizeof(((OUTER *)0)->u), (PART){ 0, Holder });

    memset(&Object, 0, sizeof(Object));
    Object.Array[0].Tag = Object.Array[1].Tag = 1;
    Object.Array[0].u.Arm = &Values[0];
    Object.Array[1].u.Arm = &Values[1];
    Object.After = 0xa5;
    memset(&Whole, 0, sizeof(Whole));
    Whole.Tag = 1;
    Whole.u.Arm = Object;

    memset(Data, 0, sizeof(Data));
    Start(TRUE, TRUE, NULL, sizeof(Data));
    if ((Error = setjmp(Raised)) == 0)
        NdrEncapsulatedUnionMarshall(&Stub, (UCHAR *)&Whole, Built + Outer);
    Wire = Stub.Buffer - Stub.BufferStart;
    Start(FALSE, TRUE, NULL, Wire);
    Error = Error ? Error : Run(NdrEncapsulatedUnionUnmarshall, &Memory, Built + Outer, TRUE);
    Check(!Error && Memory && ((OUTER *)Memory)->u.Arm.After == 0xa5 && *((OUTER *)Memory)->u.Arm.Array[0].u.Arm == 77 &&
          *((OUTER *)Memory)->u.Arm.Array[1].u.Arm == 88, "pointers in unions in an array in a struct in a union", Error);

    /* Two unions with pointers in an array, each number right behind its pointer. A union starts at a multiple of its increment. */
    memset(Data, 0, sizeof(Data));
    Data[0] = 1; Data[1] = 0x20000; Data[2] = 77;
    i = sizeof(void *) == 8 ? 4 : 3;
    Data[i] = 1; Data[i + 1] = 0x20004; Data[i + 2] = 88;
    Start(FALSE, TRUE, NULL, sizeof(Data));
    if ((Error = setjmp(Raised)) == 0)
        NdrComplexArrayMemorySize(&Stub, Built + Array);
    Check(!Error && Stub.MemorySize == 2 * sizeof(ALONE) + 2 * sizeof(ULONG), "the size of two pointer arms",
          Error ? Error : (int)Stub.MemorySize);
}

/* The reply is written over the counts of the client before the array comes: the old counts say how much room there is */
static void TestCallerCounts(void)
{
    static const UCHAR Types[] =
    {
        FC_CARRAY, 0, S(1), TOP_ULONG, FC_DEREFERENCE, S(0), S(1), FC_BYTE, FC_END,
    };
    static const NDR_PARAM_OIF Both[] =
    {
        { { .IsIn = 1, .IsOut = 1, .IsBasetype = 1, .IsSimpleRef = 1 }, 0, { .type_format_char = FC_ULONG } },
        { { .IsOut = 1, .IsSimpleRef = 1 }, sizeof(void *), { .type_offset = 0 } }
    };
    static const NDR_PARAM_OIF OnlyOut[] =
    {
        { { .IsOut = 1, .IsBasetype = 1, .IsSimpleRef = 1 }, 0, { .type_format_char = FC_ULONG } },
        { { .IsOut = 1, .IsSimpleRef = 1 }, sizeof(void *), { .type_offset = 0 } }
    };
    UCHAR Given[16], *Memory;
    ULONG Count, New;
    struct { ULONG *Count; UCHAR *Bytes; } Stack = { &Count, Given };
    int Error;

    Desc.pFormatTypes = Types;
    for (New = 3; New <= 5; New++)
    {
        Count = 4;
        memset(Given, 0x55, sizeof(Given));
        memset(Data, 0, sizeof(Data));
        Data[0] = New;
        Start(TRUE, TRUE, &Stack, 12);
        ndr_save_param_counts(&Stub, Both, 2);
        Count = New;
        Memory = Given;
        Error = Run(NdrConformantArrayUnmarshall, &Memory, Types, TRUE);
        Check(New <= 4 ? !Error && Given[New - 1] == 0 : Error == RPC_S_INVALID_BOUND && Given[0] == 0x55,
              "an array behind its [in, out] count", Error);
        Check(!((struct late_list *)Stub.pCorrInfo)->params, "the saved counts are freed", 0);
    }
    Count = 0;
    Start(TRUE, TRUE, &Stack, 12);
    ndr_save_param_counts(&Stub, OnlyOut, 2);
    Count = Data[0] = 4;
    Memory = Given;
    Error = Run(NdrConformantArrayUnmarshall, &Memory, Types, TRUE);
    Check(!Error && !Given[3], "an array behind a count that is [out] only", Error);
    Desc.pFormatTypes = NULL;
}

/* [in, out] struct { ULONG Count; [size_is(Count)] BYTE *Bytes; }, complex and simple, and with a pointer to the count */
static void TestCallerStruct(void)
{
    enum { P = sizeof(void *) };
    static const UCHAR Complex[] =
    {
        FC_BOGUS_STRUCT, 3, S(2 * P), S(0), S(6), FC_LONG, P == 8 ? FC_ALIGNM8 : FC_ALIGNM4, FC_POINTER, FC_END,
        FC_UP, 0, S(2),
        FC_CARRAY, 0, S(1), FIELD_ULONG, 0, S(0), S(1), FC_BYTE, FC_END
    };
    static const UCHAR Simple[] =
    {
        FC_PSTRUCT, 3, S(2 * P), FC_PP, FC_PAD, FC_NO_REPEAT, FC_PAD, S(P), S(P), FC_UP, 0, S(4), FC_END, FC_END,
        FC_CARRAY, 0, S(1), FIELD_ULONG, 0, S(0), S(1), FC_BYTE, FC_END
    };
    static const UCHAR Behind[] =
    {
        FC_BOGUS_STRUCT, 3, S(2 * P), S(0), S(5), FC_POINTER, FC_POINTER, FC_END,
        FC_UP, FC_SIMPLE_POINTER, FC_LONG, FC_PAD,
        FC_UP, 0, S(2),
        FC_CARRAY, 0, S(1), FIELD_ULONG, FC_DEREFERENCE, S(0), S(0), FC_BYTE, FC_END
    };
    struct { ULONG Count; UCHAR *Bytes; } Object;
    struct { ULONG *Count; UCHAR *Bytes; } Pointers;
    UCHAR Given[16], *Memory;
    ULONG New, Kind, i, Count;
    BOOL In;
    int Error;

    Check(sizeof(Object) == 2 * P, "the size of the struct", sizeof(Object));
    for (Kind = 0; Kind < 3; Kind++)
    {
        for (New = 3; New <= 5; New++)
        {
            for (In = FALSE; In <= TRUE; In++)
            {
                memset(Given, 0x55, sizeof(Given));
                memset(Data, 0, sizeof(Data));
                Object.Count = Count = 4;
                Object.Bytes = Pointers.Bytes = Given;
                Pointers.Count = &Count;
                i = 0;
                if (Kind == 0)
                {
                    Data[i++] = New; Data[i++] = 1;
                }
                else if (Kind == 1)
                {
                    Data[0] = New; Data[P / 4] = 1; i = 2 * P / 4;
                }
                else
                {
                    Data[i++] = 1; Data[i++] = 2; Data[i++] = New;
                }
                Data[i++] = New;
                Start(TRUE, TRUE, NULL, sizeof(Data));
                ndr_set_in_param(&Stub, In);
                Memory = Kind == 2 ? (UCHAR *)&Pointers : (UCHAR *)&Object;
                Error = Run(Kind == 1 ? NdrSimpleStructUnmarshall : NdrComplexStructUnmarshall, &Memory,
                            Kind == 0 ? Complex : Kind == 1 ? Simple : Behind, TRUE);
                if (New > 4 && In)
                    Check(Error == RPC_S_INVALID_BOUND && Given[0] == 0x55, "a struct with more than its memory", Error);
                else
                    Check(!Error && !Given[New - 1] && Given[New] == 0x55 &&
                          (Kind == 2 ? Pointers.Bytes == Given && Count == New : Object.Bytes == Given && Object.Count == New),
                          "a struct whose memory is used again", Error ? Error : (int)Kind);
                Check(!((struct late_list *)Stub.pCorrInfo)->fields, "the saved fields are freed", 0);
            }
        }
    }

    /* No memory of the client: any count is right */
    memset(Data, 0, sizeof(Data));
    Data[0] = 9; Data[1] = 1; Data[2] = 9;
    Object.Count = 0;
    Object.Bytes = NULL;
    Start(TRUE, TRUE, NULL, sizeof(Data));
    ndr_set_in_param(&Stub, TRUE);
    Memory = (UCHAR *)&Object;
    Error = Run(NdrComplexStructUnmarshall, &Memory, Complex, TRUE);
    Check(!Error && Object.Bytes && Object.Count == 9, "a new array in a struct", Error);
}

/* struct { ULONG Count; BYTE Bytes[Count]; } */
static void TestCallerTail(void)
{
    static const UCHAR Simple[] =
    {
        FC_CSTRUCT, 3, S(4), S(4), FC_LONG, FC_END, FC_CARRAY, 0, S(1), FC_ULONG, 0, S(-4), S(1), FC_BYTE, FC_END
    };
    static const UCHAR Complex[] =
    {
        FC_BOGUS_STRUCT, 3, S(4), S(6), S(0), FC_LONG, FC_END, FC_CARRAY, 0, S(1), FC_ULONG, 0, S(-4), S(1), FC_BYTE, FC_END
    };
    static const UCHAR Varying[] =
    {
        FC_CVSTRUCT, 3, S(4), S(4), FC_LONG, FC_END,
        FC_CVARRAY, 0, S(1), FC_ULONG, 0, S(-4), S(1), FC_ULONG, 0, S(-4), S(1), FC_BYTE, FC_END
    };
    static const struct { NDR_UNMARSHALL Routine; const UCHAR *Format; } Cases[] =
    {
        { NdrConformantStructUnmarshall, Simple }, { NdrComplexStructUnmarshall, Complex },
        { NdrConformantVaryingStructUnmarshall, Varying }
    };
    struct { ULONG Count; UCHAR Bytes[12]; } Object;
    UCHAR *Memory;
    ULONG New, i;
    int Error;

    for (i = 0; i < ARRAYSIZE(Cases); i++)
    {
        for (New = 3; New <= 5; New++)
        {
            memset(Data, 0, sizeof(Data));
            Data[0] = Data[1] = New;
            if (i == 2)
                Data[3] = New;
            memset(&Object, 0x55, sizeof(Object));
            Object.Count = 4;
            Start(TRUE, TRUE, NULL, sizeof(Data));
            ndr_set_in_param(&Stub, TRUE);
            Memory = (UCHAR *)&Object;
            Error = Run(Cases[i].Routine, &Memory, Cases[i].Format, TRUE);
            Check(New <= 4 ? !Error && Object.Count == New && !Object.Bytes[New - 1] && Object.Bytes[New] == 0x55 :
                             Error == RPC_S_INVALID_BOUND && Object.Bytes[0] == 0x55,
                  "a struct that ends with an array of the client", Error ? Error : (int)i);
        }
    }
}

/* The server answers with another arm: a number of the client must not become a pointer */
static void TestCallerUnion(void)
{
    enum { P = sizeof(void *) };
    static const UCHAR Inside[] =
    {
        FC_ENCAPSULATED_UNION, P << 4 | FC_ULONG, S(P), S(2), L(1), S(0x8008), L(2), S(4), S(0xffff),
        FC_UP, FC_SIMPLE_POINTER, FC_LONG, FC_PAD
    };
    static const UCHAR Outside[] =
    {
        FC_BOGUS_STRUCT, 3, S(2 * P), S(0), S(0), FC_LONG, FC_EMBEDDED_COMPLEX, P - 4, S(3), FC_END,
        FC_NON_ENCAPSULATED_UNION, FC_ULONG, FC_ULONG, 0, S(-P), S(1), S(2),
        S(P), S(2), L(1), S(0x8008), L(2), S(4), S(0xffff),
        FC_UP, FC_SIMPLE_POINTER, FC_LONG, FC_PAD
    };
    struct { ULONG Tag; union { ULONG Number; ULONG *Pointer; } u; } Object;
    ULONG Kind, Value;
    UCHAR *Memory;
    int Error;

    for (Kind = 0; Kind < 2; Kind++)
    {
        memset(Data, 0, sizeof(Data));
        Data[0] = 2; Data[1] = 1; Data[2] = 77;
        if (Kind == 1)
        {
            Data[1] = 2; Data[2] = 1; Data[3] = 77;
        }
        memset(&Object, 0, sizeof(Object));
        Object.Tag = 1;
        Object.u.Number = 0x10;
        Start(TRUE, TRUE, NULL, sizeof(Data));
        ndr_set_in_param(&Stub, TRUE);
        Memory = (UCHAR *)&Object;
        Error = Run(Kind ? NdrComplexStructUnmarshall : NdrEncapsulatedUnionUnmarshall, &Memory, Kind ? Outside : Inside, TRUE);
        Check(!Error && Object.Tag == 2 && (ULONG_PTR)Object.u.Pointer > 0x10 && *Object.u.Pointer == 77,
              "another arm than the client has", Error);

        Value = 5;
        Object.u.Pointer = &Value;
        Start(TRUE, TRUE, NULL, sizeof(Data));
        ndr_set_in_param(&Stub, TRUE);
        Memory = (UCHAR *)&Object;
        Error = Run(Kind ? NdrComplexStructUnmarshall : NdrEncapsulatedUnionUnmarshall, &Memory, Kind ? Outside : Inside, TRUE);
        Check(!Error && Object.u.Pointer == &Value && Value == 77, "the arm that the client has", Error);
    }
}

/* Several switch values can select one arm: the client keeps its pointer and gets the new value behind it */
static void TestCallerSharedArm(void)
{
    enum { P = sizeof(void *) };
#define SHARED_ARMS S(P), S(4), L(1), S(0x8008), L(2), S(16), L(3), S(10), L(4), S(8), S(2), \
        FC_UP, FC_SIMPLE_POINTER, FC_LONG, FC_PAD, FC_UP, FC_SIMPLE_POINTER, FC_SHORT, FC_PAD
    static const UCHAR Inside[] = { FC_ENCAPSULATED_UNION, P << 4 | FC_ULONG, SHARED_ARMS };
    static const UCHAR Outside[] =
    {
        FC_BOGUS_STRUCT, 3, S(2 * P), S(0), S(0), FC_LONG, FC_EMBEDDED_COMPLEX, P - 4, S(3), FC_END,
        FC_NON_ENCAPSULATED_UNION, FC_ULONG, FC_ULONG, 0, S(-P), S(1), S(2), SHARED_ARMS
    };
    /* 7 and 9 have no label, the default arm has the description of 2 and 3 */
    static const struct { ULONG Old, New; BOOL Same; } Cases[] =
    {
        { 2, 2, TRUE }, { 2, 3, TRUE }, { 3, 2, TRUE }, { 7, 9, TRUE }, { 9, 9, TRUE }, { 2, 7, TRUE }, { 7, 3, TRUE },
        { 1, 3, FALSE }, { 1, 7, FALSE }, { 2, 4, FALSE }, { 4, 9, FALSE }
    };
    struct { ULONG Tag; union { ULONG Number; ULONG *Pointer; } u; } Object;
    ULONG Kind, Value, i;
    UCHAR *Memory;
    int Error;

    for (Kind = 0; Kind < 2; Kind++)
    {
        for (i = 0; i < ARRAYSIZE(Cases); i++)
        {
            memset(Data, 0, sizeof(Data));
            Data[0] = Data[Kind] = Cases[i].New;
            Data[Kind + 1] = 1; Data[Kind + 2] = 77;
            memset(&Object, 0, sizeof(Object));
            Object.Tag = Cases[i].Old;
            Value = 5;
            if (Cases[i].Old == 1)
                Object.u.Number = 0x10;
            else
                Object.u.Pointer = &Value;
            Start(TRUE, TRUE, NULL, sizeof(Data));
            ndr_set_in_param(&Stub, TRUE);
            Memory = (UCHAR *)&Object;
            Error = Run(Kind ? NdrComplexStructUnmarshall : NdrEncapsulatedUnionUnmarshall, &Memory,
                        Kind ? Outside : Inside, TRUE);
            if (Cases[i].Same)
                Check(!Error && Object.Tag == Cases[i].New && Object.u.Pointer == &Value && Value == 77,
                      "another value for the same arm", Error ? Error : (int)(Kind * 100 + i));
            else
                Check(!Error && Object.Tag == Cases[i].New && Object.u.Pointer != &Value &&
                      (ULONG_PTR)Object.u.Pointer > 0x10 && *(USHORT *)Object.u.Pointer == 77 && Value == 5,
                      "a value for another arm", Error ? Error : (int)(Kind * 100 + i));
        }
    }
#undef SHARED_ARMS
}

/* struct { BYTE *First; BYTE *Second; } Array[2], the arrays behind First change the counts of the stub */
static void TestRepeatedPointers(void)
{
    enum { P = sizeof(void *) };
    static const UCHAR Format[] =
    {
        FC_CARRAY, 3, S(2 * P), TOP_ULONG, 0, S(0), S(1),
        FC_PP, FC_PAD,
        FC_VARIABLE_REPEAT, FC_FIXED_OFFSET, S(2 * P), S(0), S(1), S(0), S(0), FC_UP, 0, S(20),
        FC_VARIABLE_REPEAT, FC_FIXED_OFFSET, S(2 * P), S(0), S(1), S(P), S(P), FC_UP, 0, S(4),
        FC_END, FC_END,
        FC_CARRAY, 3, S(4), FC_CONSTANT_CONFORMANCE, 0, S(1), S(1), FC_LONG, FC_END
    };
    ULONG Stack = 2, i, k, At, *Found[4];
    UCHAR *Memory = NULL;
    int Error;

    memset(Data, 0, sizeof(Data));
    Data[0] = 2;
    At = 1;
    for (i = 0; i < 4; i++, At += P / 4)
        Data[At] = i + 1;
    for (i = 0; i < 4; i++)
    {
        Data[At++] = 1;
        Data[At++] = 100 + i;
    }
    Start(FALSE, TRUE, &Stack, At * 4);
    Error = Run(NdrConformantArrayUnmarshall, &Memory, Format, TRUE);
    Check(!Error && Memory && Stub.Buffer == Stub.BufferEnd, "the pointers in two elements", Error);
    if (!Error && Memory && Stub.Buffer == Stub.BufferEnd)
    {
        memcpy(Found, Memory, 4 * P);
        for (k = 0; k < 4; k++)
            Check(*Found[k] == 100 + k / 2 + k % 2 * 2, "a pointer in an element", k);
    }
}

static void TestUnknownSwitch(void)
{
    static const UCHAR Format[] =
    {
        FC_NON_ENCAPSULATED_UNION, FC_HYPER, TOP_ULONG, 0, S(0), S(1), S(2), S(8), S(1), L(1), S(0x8008), S(0)
    };
    ULONG Stack = 1;
    UCHAR *Memory = NULL;
    int Error;

    Start(FALSE, TRUE, &Stack, 16);
    Error = Run(NdrNonEncapsulatedUnionUnmarshall, &Memory, Format, TRUE);
    Check(Error == RPC_X_BAD_STUB_DATA && !Memory, "a switch of a type that is not known", Error);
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
    TestPointerLayout();
    TestLayout();
    TestReferents();
    TestCallerCounts();
    TestCallerStruct();
    TestCallerTail();
    TestCallerUnion();
    TestCallerSharedArm();
    TestRepeatedPointers();
    TestUnknownSwitch();
    printf("%u checks, %u failures\n", Checks, Failures);
    return Failures != 0;
}
