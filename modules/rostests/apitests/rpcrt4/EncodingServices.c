/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the encoding of primitive types and of procedures
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <rpc.h>
#include <midles.h>
#include <pseh/pseh2.h>

#define EXCEPTION_OF(Code, Expression) \
    _SEH2_TRY { Code = 0; Expression; } \
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER) { Code = _SEH2_GetExceptionCode(); } \
    _SEH2_END

/* What MIDL generates for: [encode, decode] void Swap([in] handle_t Handle, [in, out] long *A, [in, out] short *B); */
#define STACK(n) (UCHAR)((n) * sizeof(void *)), 0
static const UCHAR ProcFormat[] =
{
    0x00, 0x48, 0, 0, 0, 0,         /* explicit handle, flags */
    7, 0, STACK(3),                 /* procedure 7, stack size */
    0x32, 0x00, STACK(0),           /* primitive handle */
    0, 0, 0, 0, 0x00, 2,            /* no extensions, two parameters */
    0x58, 0x01, STACK(1), 0x08, 0,  /* in, out, simple reference to FC_LONG */
    0x58, 0x01, STACK(2), 0x06, 0,  /* in, out, simple reference to FC_SHORT */
    0
};
static const UCHAR TypeFormat[] = { 0, 0, 0 };

static RPC_CLIENT_INTERFACE Interface =
{
    sizeof(Interface),
    { { 0x7d1f0c52, 0x91ab, 0x4e0d, { 0x83, 0x22, 0x5b, 0x40, 0x19, 0xe6, 0xd7, 0x3c } }, { 2, 1 } },
    { { 0x8a885d04, 0x1ceb, 0x11c9, { 0x9f, 0xe8, 0x08, 0x00, 0x2b, 0x10, 0x48, 0x60 } }, { 2, 0 } }
};

static void * __RPC_USER Allocate(SIZE_T Size) { return HeapAlloc(GetProcessHeap(), 0, Size); }
static void __RPC_USER Release(void *Block) { HeapFree(GetProcessHeap(), 0, Block); }

/* Blocks of these two allocators have a header that names the owner, so none can free those of another one. */
#define PRIVATE_MAGIC 0x4c425250
#define OTHER_MAGIC 0x4c42524f
static LONG PrivateBlocks, PrivateCalls, OtherBlocks, OtherCalls;

static void *
AllocateOwned(SIZE_T Size, ULONG Magic, LONG *Blocks, LONG *Calls)
{
    ULONGLONG *Block = HeapAlloc(GetProcessHeap(), 0, Size + 2 * sizeof(*Block));

    if (!Block)
        return NULL;
    Block[0] = Magic;
    ++*Blocks;
    ++*Calls;
    return Block + 2;
}

static void
ReleaseOwned(void *Memory, ULONG Magic, LONG *Blocks)
{
    ULONGLONG *Block = (ULONGLONG *)Memory - 2;

    ok(Block[0] == Magic, "the block of %lx was freed by %lx\n", (ULONG)Block[0], Magic);
    if (Block[0] != Magic)
        return;
    Block[0] = 0;
    --*Blocks;
    HeapFree(GetProcessHeap(), 0, Block);
}

static void * __RPC_USER
PrivateAllocate(SIZE_T Size)
{
    return AllocateOwned(Size, PRIVATE_MAGIC, &PrivateBlocks, &PrivateCalls);
}

static void __RPC_USER
PrivateRelease(void *Memory)
{
    ReleaseOwned(Memory, PRIVATE_MAGIC, &PrivateBlocks);
}

static void * __RPC_USER
OtherAllocate(SIZE_T Size)
{
    return AllocateOwned(Size, OTHER_MAGIC, &OtherBlocks, &OtherCalls);
}

static void __RPC_USER
OtherRelease(void *Memory)
{
    ReleaseOwned(Memory, OTHER_MAGIC, &OtherBlocks);
}

static MIDL_STUB_DESC StubDesc;

static void
SwapWith(handle_t Handle, const MIDL_STUB_DESC *Description, LONG *A, SHORT *B)
{
#ifdef _M_IX86
    void *Arguments[] = { Handle, A, B };
    NdrMesProcEncodeDecode(Handle, Description, ProcFormat, (unsigned char *)Arguments);
#else
    NdrMesProcEncodeDecode(Handle, Description, ProcFormat, Handle, A, B);
#endif
}

static void
Swap(handle_t Handle, LONG *A, SHORT *B)
{
    SwapWith(Handle, &StubDesc, A, B);
}

static void
TestSimple(void)
{
    static const UCHAR Expected[24] =
    {
        0x01, 0x10, 0x08, 0x00, 0xcc, 0xcc, 0xcc, 0xcc, 0x44, 0x33, 0x22, 0x11, 0, 0, 0, 0, 0x66, 0x55, 0, 0, 0, 0, 0, 0
    };
    DECLSPEC_ALIGN(8) char Buffer[24];
    LONG Long = 0x11223344;
    SHORT Short = 0x5566;
    ULONG Encoded = 0;
    handle_t Handle;
    RPC_STATUS Status;
    SIZE_T Size;
    LONG Code;

    memset(Buffer, 0xee, sizeof(Buffer));
    Status = MesEncodeFixedBufferHandleCreate(Buffer, sizeof(Buffer), &Encoded, &Handle);
    ok(Status == RPC_S_OK, "got %ld\n", Status);
    Size = NdrMesSimpleTypeAlignSize(Handle);
    ok(Size == 16, "the first size is %Iu\n", Size);
    NdrMesSimpleTypeEncode(Handle, &StubDesc, &Long, sizeof(Long));
    ok(Encoded == 16, "%lu bytes\n", Encoded);
    Size = NdrMesSimpleTypeAlignSize(Handle);
    ok(Size == 8, "the second size is %Iu\n", Size);
    NdrMesSimpleTypeEncode(Handle, &StubDesc, &Short, sizeof(Short));
    ok(Encoded == 24, "%lu bytes\n", Encoded);
    ok(!memcmp(Buffer, Expected, 16), "the first value is wrong\n");
    ok(!memcmp(Buffer + 16, Expected + 16, 2), "the second value is wrong\n");
    EXCEPTION_OF(Code, NdrMesSimpleTypeEncode(Handle, &StubDesc, &Short, sizeof(Short)));
    ok(Code != 0, "a value was written behind the buffer\n");
    MesHandleFree(Handle);

    Long = Short = 0;
    Status = MesDecodeBufferHandleCreate(Buffer, sizeof(Buffer), &Handle);
    ok(Status == RPC_S_OK, "got %ld\n", Status);
    NdrMesSimpleTypeDecode(Handle, &Long, sizeof(Long));
    NdrMesSimpleTypeDecode(Handle, &Short, sizeof(Short));
    ok(Long == 0x11223344 && Short == 0x5566, "got %lx, %x\n", Long, Short);
    EXCEPTION_OF(Code, NdrMesSimpleTypeDecode(Handle, &Long, sizeof(Long)));
    ok(Code != 0, "a value was read behind the buffer\n");
    MesHandleFree(Handle);
}

static void
TestProcedure(void)
{
    RPC_SYNTAX_IDENTIFIER Id;
    DECLSPEC_ALIGN(8) char Fixed[128];
    ULONG Encoded = 0, DynamicSize = 0, Number;
    char *Dynamic = NULL;
    handle_t Handle;
    RPC_STATUS Status;
    LONG A = 0x01020304, Code;
    SHORT B = 0x0506;

    Status = MesEncodeFixedBufferHandleCreate(Fixed, sizeof(Fixed), &Encoded, &Handle);
    ok(Status == RPC_S_OK, "got %ld\n", Status);
    Status = MesInqProcEncodingId(Handle, &Id, &Number);
    ok(Status == RPC_X_INVALID_ES_ACTION, "nothing encoded: got %ld\n", Status);
    Swap(Handle, &A, &B);
    ok(Encoded >= 56 + 6 && Encoded <= sizeof(Fixed), "%lu bytes\n", Encoded);
    Number = 0;
    Status = MesInqProcEncodingId(Handle, &Id, &Number);
    ok(Status == RPC_S_OK && Number == 7, "got %ld, procedure %lu\n", Status, Number);
    MesHandleFree(Handle);

    Status = MesEncodeDynBufferHandleCreate(&Dynamic, &DynamicSize, &Handle);
    ok(Status == RPC_S_OK, "got %ld\n", Status);
    EXCEPTION_OF(Code, Swap(Handle, &A, &B));
    ok(Code == 0, "exception %lx\n", Code);
    ok(DynamicSize == Encoded && Dynamic && !memcmp(Dynamic, Fixed, Encoded), "%lu bytes at %p\n",
       DynamicSize, Dynamic);
    MesHandleFree(Handle);
    if (Dynamic)
        Release(Dynamic);

    /* The identity can be asked for before the arguments are decoded. */
    Status = MesDecodeBufferHandleCreate(Fixed, Encoded, &Handle);
    ok(Status == RPC_S_OK, "got %ld\n", Status);
    memset(&Id, 0, sizeof(Id));
    Number = 0;
    Status = MesInqProcEncodingId(Handle, &Id, &Number);
    ok(Status == RPC_S_OK && Number == 7, "got %ld, procedure %lu\n", Status, Number);
    ok(!memcmp(&Id, &Interface.InterfaceId, sizeof(Id)), "the interface differs\n");
    A = B = 0;
    Swap(Handle, &A, &B);
    ok(A == 0x01020304 && B == 0x0506, "got %lx, %x\n", A, B);
    MesHandleFree(Handle);

    Status = MesDecodeBufferHandleCreate(Fixed, 60, &Handle);
    ok(Status == RPC_S_OK, "got %ld\n", Status);
    EXCEPTION_OF(Code, Swap(Handle, &A, &B));
    ok(Code != 0, "a short buffer was decoded\n");
    MesHandleFree(Handle);

    Status = MesEncodeFixedBufferHandleCreate(Fixed, 60, &Encoded, &Handle);
    ok(Status == RPC_S_OK, "got %ld\n", Status);
    EXCEPTION_OF(Code, Swap(Handle, &A, &B));
    ok(Code != 0, "the arguments were written behind the buffer\n");
    MesHandleFree(Handle);
}

/* The stub gives the buffer, from the memory functions of the program. */
static void
TestDynamicBuffer(void)
{
    /* A simple structure of two FC_LONG */
    static const UCHAR StructFormat[] = { 0x15, 0x03, 8, 0, 0x08, 0x08, 0x5c, 0x5b };
    MIDL_STUB_DESC Private = StubDesc;
    LONG Long = 0x11223344, Pair[2] = { 0x01020304, 0x05060708 };
    ULONG Encoded = 0, First;
    char *Buffer = NULL;
    handle_t Handle;
    RPC_STATUS Status;
    LONG Code;

    Private.pfnAllocate = PrivateAllocate;
    Private.pfnFree = PrivateRelease;
    Private.pFormatTypes = StructFormat;

    PrivateBlocks = PrivateCalls = 0;
    Status = MesEncodeDynBufferHandleCreate(&Buffer, &Encoded, &Handle);
    ok(Status == RPC_S_OK, "got %ld\n", Status);
    EXCEPTION_OF(Code, NdrMesSimpleTypeEncode(Handle, &Private, &Long, sizeof(Long)));
    ok(Code == 0, "exception %lx\n", Code);
    ok(PrivateBlocks == 1 && Buffer != NULL, "%ld blocks, buffer %p\n", PrivateBlocks, Buffer);
    First = Encoded;
    EXCEPTION_OF(Code, NdrMesTypeEncode2(Handle, NULL, &Private, StructFormat, Pair));
    ok(Code == 0, "exception %lx\n", Code);
    ok(PrivateBlocks == 1 && PrivateCalls == 2, "%ld blocks after %ld calls\n", PrivateBlocks, PrivateCalls);
    ok(First == 16 && Encoded == 32, "%lu, then %lu bytes\n", First, Encoded);
    if (PrivateBlocks == 1 && Encoded == 32)
    {
        ok(*(LONG *)(Buffer + 8) == Long, "the first value is %lx\n", *(LONG *)(Buffer + 8));
        ok(!memcmp(Buffer + 24, Pair, sizeof(Pair)), "the structure is wrong\n");
        PrivateRelease(Buffer);
    }
    MesHandleFree(Handle);
    ok(PrivateBlocks == 0, "%ld blocks are left\n", PrivateBlocks);
}

/* Stubs with different memory functions write to one handle. The output belongs to the last one that succeeded. */
static void
TestTwoAllocators(void)
{
    MIDL_STUB_DESC First = StubDesc, Second = StubDesc;
    LONG Values[3] = { 0x11223344, 0x55667788, 0x01020304 }, A = 0x0a0b0c0d, Code;
    SHORT B = 0x0e0f;
    ULONG Encoded = 0;
    char *Buffer = NULL, *Kept;
    handle_t Handle;
    RPC_STATUS Status;

    First.pfnAllocate = PrivateAllocate;
    First.pfnFree = PrivateRelease;
    Second.pfnAllocate = OtherAllocate;
    Second.pfnFree = OtherRelease;
    PrivateBlocks = PrivateCalls = OtherBlocks = OtherCalls = 0;

    Status = MesEncodeDynBufferHandleCreate(&Buffer, &Encoded, &Handle);
    ok(Status == RPC_S_OK, "got %ld\n", Status);
    EXCEPTION_OF(Code, NdrMesSimpleTypeEncode(Handle, &First, &Values[0], sizeof(Values[0])));
    ok(Code == 0, "exception %lx\n", Code);
    ok(PrivateBlocks == 1 && OtherBlocks == 0, "%ld and %ld blocks\n", PrivateBlocks, OtherBlocks);

    /* A failure does not change the output or its owner. */
    Kept = Buffer;
    EXCEPTION_OF(Code, NdrMesSimpleTypeEncode(Handle, &Second, NULL, sizeof(Values[0])));
    ok(Code != 0, "a missing value was encoded\n");
    ok(Buffer == Kept && Encoded == 16 && PrivateBlocks == 1, "%lu bytes at %p instead of %p, %ld blocks\n", Encoded,
       Buffer, Kept, PrivateBlocks);

    EXCEPTION_OF(Code, NdrMesSimpleTypeEncode(Handle, &Second, &Values[1], sizeof(Values[1])));
    ok(Code == 0, "exception %lx\n", Code);
    ok(PrivateBlocks == 0 && OtherBlocks == 1, "%ld and %ld blocks\n", PrivateBlocks, OtherBlocks);
    EXCEPTION_OF(Code, NdrMesSimpleTypeEncode(Handle, &First, &Values[2], sizeof(Values[2])));
    ok(Code == 0, "exception %lx\n", Code);
    ok(PrivateBlocks == 1 && OtherBlocks == 0, "%ld and %ld blocks\n", PrivateBlocks, OtherBlocks);
    ok(Encoded == 32, "%lu bytes\n", Encoded);
    if (Encoded == 32 && Buffer)
    {
        ok(*(LONG *)(Buffer + 8) == Values[0], "the first value is %lx\n", *(LONG *)(Buffer + 8));
        ok(*(LONG *)(Buffer + 16) == Values[1], "the second value is %lx\n", *(LONG *)(Buffer + 16));
        ok(*(LONG *)(Buffer + 24) == Values[2], "the third value is %lx\n", *(LONG *)(Buffer + 24));
    }

    /* The program takes the output over, and the handle starts again. */
    Kept = Buffer;
    Buffer = NULL;
    Status = MesBufferHandleReset(Handle, MES_DYNAMIC_BUFFER_HANDLE, MES_ENCODE, &Buffer, 0, &Encoded);
    ok(Status == RPC_S_OK, "got %ld\n", Status);
    EXCEPTION_OF(Code, NdrMesSimpleTypeEncode(Handle, &Second, &Values[0], sizeof(Values[0])));
    ok(Code == 0, "exception %lx\n", Code);
    ok(PrivateBlocks == 1 && OtherBlocks == 1, "%ld and %ld blocks\n", PrivateBlocks, OtherBlocks);
    if (PrivateBlocks == 1)
        PrivateRelease(Kept);
    if (OtherBlocks == 1)
        OtherRelease(Buffer);
    MesHandleFree(Handle);
    ok(PrivateBlocks == 0 && OtherBlocks == 0, "%ld and %ld blocks are left\n", PrivateBlocks, OtherBlocks);

    /* Procedures take the same way. */
    Buffer = NULL;
    Status = MesEncodeDynBufferHandleCreate(&Buffer, &Encoded, &Handle);
    ok(Status == RPC_S_OK, "got %ld\n", Status);
    EXCEPTION_OF(Code, SwapWith(Handle, &First, &A, &B));
    ok(Code == 0, "exception %lx\n", Code);
    EXCEPTION_OF(Code, SwapWith(Handle, &Second, &A, &B));
    ok(Code == 0, "exception %lx\n", Code);
    ok(PrivateBlocks == 0 && OtherBlocks == 1, "%ld and %ld blocks\n", PrivateBlocks, OtherBlocks);
    if (OtherBlocks == 1)
    {
        ok(Encoded % 2 == 0 && !memcmp(Buffer, Buffer + Encoded / 2, Encoded / 2), "the procedures differ\n");
        OtherRelease(Buffer);
    }
    MesHandleFree(Handle);
    ok(PrivateBlocks == 0 && OtherBlocks == 0, "%ld and %ld blocks are left\n", PrivateBlocks, OtherBlocks);
}

static void
TestAllSyntaxes(void)
{
    typedef size_t (WINAPI *PFN_SIZE)(handle_t, const MIDL_STUBLESS_PROXY_INFO *);
    typedef void (WINAPI *PFN_ENCODE)(handle_t, const MIDL_STUBLESS_PROXY_INFO *, const void *, short);
    HMODULE Module = GetModuleHandleW(L"rpcrt4.dll");
    PFN_SIZE pSize = (PFN_SIZE)GetProcAddress(Module, "NdrMesSimpleTypeAlignSizeAll");
    PFN_ENCODE pEncode = (PFN_ENCODE)GetProcAddress(Module, "NdrMesSimpleTypeEncodeAll");
    MIDL_SYNTAX_INFO Syntax = { { { 0 } } };
    MIDL_STUBLESS_PROXY_INFO Info = { 0 };
    DECLSPEC_ALIGN(8) char Buffer[16];
    LONG Value = 0x55667788;
    ULONG Encoded = 0;
    handle_t Handle;

    /* 32-bit Windows does not export them. */
    if (!pSize || !pEncode)
    {
        skip("No functions for several syntaxes\n");
        return;
    }

    Syntax.TransferSyntax = Interface.TransferSyntax;
    Info.pStubDesc = &StubDesc;
    Info.pTransferSyntax = &Interface.TransferSyntax;
    Info.nCount = 1;
    Info.pSyntaxInfo = &Syntax;

    MesEncodeFixedBufferHandleCreate(Buffer, sizeof(Buffer), &Encoded, &Handle);
    ok(pSize(Handle, &Info) == 16, "got %Iu\n", (SIZE_T)pSize(Handle, &Info));
    pEncode(Handle, &Info, &Value, sizeof(Value));
    ok(Encoded == 16 && *(LONG *)(Buffer + 8) == Value, "%lu bytes, value %lx\n", Encoded, *(LONG *)(Buffer + 8));
    MesHandleFree(Handle);
}

START_TEST(EncodingServices)
{
    StubDesc.RpcInterfaceInformation = &Interface;
    StubDesc.pfnAllocate = Allocate;
    StubDesc.pfnFree = Release;
    StubDesc.pFormatTypes = TypeFormat;
    StubDesc.fCheckBounds = 1;
    StubDesc.Version = 0x50002;
    StubDesc.MIDLVersion = 0x8010274;
    StubDesc.mFlags = 1;

    TestSimple();
    TestProcedure();
    TestDynamicBuffer();
    TestTwoAllocators();
    TestAllSyntaxes();
}
