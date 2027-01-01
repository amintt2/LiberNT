/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Sizes from the sender that are larger than the received buffer
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#define WIN32_NO_STATUS
#include <apitest.h>
#include <objbase.h>
#include <oleauto.h>
#include <pseh/pseh2.h>
#include <ntstatus.h>
#include <strsafe.h>

typedef unsigned char *(__RPC_USER *UNMARSHAL_ROUTINE)(ULONG *, unsigned char *, void *);

unsigned char * __RPC_USER HMETAFILE_UserUnmarshal(ULONG *, unsigned char *, HMETAFILE *);
unsigned char * __RPC_USER HENHMETAFILE_UserUnmarshal(ULONG *, unsigned char *, HENHMETAFILE *);

#define DATA_SIZE 0x10000
#define VARIANT_IN_VARIANT (VT_BYREF | VT_VARIANT)

static BYTE *Area;

/* The data ends where the readable memory ends, so a read behind it is an access violation */
static DWORD
Unmarshal(
    _In_ UNMARSHAL_ROUTINE Routine,
    _In_reads_bytes_(Size) const void *Data,
    _In_ ULONG Size,
    _Inout_ void *Object,
    _Out_ LONG *Used)
{
    RPC_MESSAGE Message = { 0 };
    MIDL_STUB_MESSAGE Stub = { 0 };
    USER_MARSHAL_CB Callback = { 0 };
    BYTE *Buffer = Area + DATA_SIZE - Size, *End = NULL;
    DWORD Code = 0;

    memcpy(Buffer, Data, Size);
    Message.Buffer = Buffer;
    Message.BufferLength = Size;
    Stub.RpcMsg = &Message;
    Stub.Buffer = Stub.BufferStart = Buffer;
    Stub.BufferEnd = Buffer + Size;
    Stub.BufferLength = Size;
    Stub.pfnAllocate = CoTaskMemAlloc;
    Stub.pfnFree = CoTaskMemFree;
    Callback.Flags = MAKELONG(MSHCTX_DIFFERENTMACHINE, NDR_LOCAL_DATA_REPRESENTATION);
    Callback.pStubMsg = &Stub;
    Callback.Signature = USER_MARSHAL_CB_SIGNATURE;
    Callback.CBType = USER_MARSHAL_CB_UNMARSHALL;

    _SEH2_TRY
    {
        End = Routine(&Callback.Flags, Buffer, Object);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Code = _SEH2_GetExceptionCode();
    }
    _SEH2_END;
    *Used = Code ? -1 : (LONG)(End - Buffer);
    return Code;
}

/* Real Windows may use another code, but never an access violation */
#define ok_refused(Routine, Data, Size, Object, What) \
    do { \
        LONG Used_; \
        DWORD Code_ = Unmarshal((UNMARSHAL_ROUTINE)Routine, Data, Size, Object, &Used_); \
        ok(Code_ != 0 && Code_ != EXCEPTION_ACCESS_VIOLATION, "%s: code 0x%lx, %ld bytes used\n", What, Code_, Used_); \
    } while (0)

#define ok_taken(Routine, Data, Size, Object, What) \
    do { \
        LONG Used_; \
        DWORD Code_ = Unmarshal((UNMARSHAL_ROUTINE)Routine, Data, Size, Object, &Used_); \
        ok(Code_ == 0 && Used_ == (LONG)(Size), "%s: code 0x%lx, %ld bytes used\n", What, Code_, Used_); \
    } while (0)

static VOID
TestGlobal(VOID)
{
    static const ULONG Sizes[] = { 9, 0x1000, 0x7fffffff, 0xfffffff0, 0xffffffff };
    ULONG Data[7] = { WDT_REMOTE_CALL, 1, 8, 1, 8, 0x11111111, 0x22222222 }, Index, Length;
    HGLOBAL Global = NULL;

    ok_taken(HGLOBAL_UserUnmarshal, Data, sizeof(Data), &Global, "HGLOBAL");
    ok(Global != NULL && GlobalSize(Global) >= 8, "No memory\n");
    if (Global)
    {
        const ULONG *Memory = GlobalLock(Global);

        ok(Memory && Memory[0] == 0x11111111 && Memory[1] == 0x22222222, "Wrong data\n");
        GlobalUnlock(Global);
        GlobalFree(Global);
    }

    for (Index = 0; Index < ARRAYSIZE(Sizes); Index++)
    {
        Data[2] = Data[4] = Sizes[Index];
        Global = NULL;
        ok_refused(HGLOBAL_UserUnmarshal, Data, sizeof(Data), &Global, "HGLOBAL with too large a size");
    }
    Data[2] = Data[4] = 8;
    for (Length = 4; Length < sizeof(Data); Length += 4)
    {
        Global = NULL;
        ok_refused(HGLOBAL_UserUnmarshal, Data, Length, &Global, "HGLOBAL cut off");
    }
}

static VOID
TestOthers(VOID)
{
    ULONG Meta[5] = { WDT_REMOTE_CALL, 1, 0x1000, 0x1000, 0 };
    ULONG Format[7] = { WDT_REMOTE_CALL, 0xc123, 0x1000, 0, 0x1000, 0x00410041, 0x00410041 };
    ULONG String[4] = { 2, 4, 2, 0x00420041 };
    ULONG Names[4] = { 2, 2, 2, 0x00410041 };
    ULONG File[7] = { TYMED_FILE, 1, 0, 0x1000, 0, 0x1000, 0x00410041 };
    struct
    {
        ULONG Context, Handle, Size;
        LONG Type, Width, Height, WidthBytes;
        WORD Planes, BitsPixel;
        ULONG Bits[2];
    } Bitmap = { WDT_REMOTE_CALL, 1, 8, 0, 2, 1, 8, 1, 32, { 1, 2 } };
    HMETAFILE MetaFile = NULL;
    HENHMETAFILE EnhMetaFile = NULL;
    HBITMAP Handle = NULL;
    CLIPFORMAT Clip = 0;
    STGMEDIUM Medium = { 0 };
    BSTR Text = NULL;
    SNB Strings = NULL;

    ok_refused(HMETAFILE_UserUnmarshal, Meta, sizeof(Meta), &MetaFile, "HMETAFILE");
    ok_refused(HENHMETAFILE_UserUnmarshal, Meta, sizeof(Meta), &EnhMetaFile, "HENHMETAFILE");
    ok_refused(CLIPFORMAT_UserUnmarshal, Format, sizeof(Format), &Clip, "CLIPFORMAT");
    Format[2] = Format[4] = 0;
    ok_refused(CLIPFORMAT_UserUnmarshal, Format, sizeof(Format), &Clip, "CLIPFORMAT without a name");
    ok_refused(STGMEDIUM_UserUnmarshal, File, sizeof(File), &Medium, "STGMEDIUM with a file name");

    ok_refused(SNB_UserUnmarshal, Names, sizeof(Names), &Strings, "SNB with strings that do not end");
    Names[0] = Names[2] = 0x1000;
    ok_refused(SNB_UserUnmarshal, Names, sizeof(Names), &Strings, "SNB");

    ok_taken(HBITMAP_UserUnmarshal, &Bitmap, sizeof(Bitmap), &Handle, "HBITMAP");
    if (Handle)
        DeleteObject(Handle);
    Bitmap.Height = 2000;
    ok_refused(HBITMAP_UserUnmarshal, &Bitmap, sizeof(Bitmap), &Handle, "HBITMAP with more lines than data");
    Bitmap.Height = 1;
    Bitmap.Size = 0x10000;
    ok_refused(HBITMAP_UserUnmarshal, &Bitmap, sizeof(Bitmap), &Handle, "HBITMAP with too large a size");

    ok_taken(BSTR_UserUnmarshal, String, sizeof(String), &Text, "BSTR");
    ok(Text && SysStringLen(Text) == 2 && Text[0] == L'A' && Text[1] == L'B', "Wrong string\n");
    String[0] = String[2] = 0x7ffffff0;
    ok_refused(BSTR_UserUnmarshal, String, sizeof(String), &Text, "BSTR");
    SysFreeString(Text);
}

typedef struct
{
    ULONG Pointer, Dims;
    USHORT Dims2, Features;
    ULONG ElementSize, Locks, Type, Cells, Data;
    SAFEARRAYBOUND Bound;
    ULONG Cells2, Values[4];
} WIRE_ARRAY;

static VOID
TestArray(VOID)
{
    const WIRE_ARRAY Good =
    {
        1, 1, 1, FADF_HAVEVARTYPE, 4, VT_I4 << 16, SF_I4, 4, 2, { 4, 0 }, 4, { 1, 2, 3, 4 }
    };
    WIRE_ARRAY Wire = Good;
    SAFEARRAY *Array = NULL;

    ok_taken(LPSAFEARRAY_UserUnmarshal, &Wire, sizeof(Wire), &Array, "SAFEARRAY");
    ok(Array && Array->cDims == 1 && Array->rgsabound[0].cElements == 4, "Wrong array\n");
    SafeArrayDestroy(Array);

    Array = NULL;
    Wire.Cells = Wire.Cells2 = Wire.Bound.cElements = 0x10000;
    ok_refused(LPSAFEARRAY_UserUnmarshal, &Wire, sizeof(Wire), &Array, "SAFEARRAY with too many cells");

    Wire = Good;
    Wire.Bound.cElements = 400;
    Array = NULL;
    ok_refused(LPSAFEARRAY_UserUnmarshal, &Wire, sizeof(Wire), &Array, "SAFEARRAY with other bounds");

    /* One byte for each cell, but the data are strings */
    Wire = Good;
    Wire.Locks = VT_I1 << 16;
    Wire.Type = SF_BSTR;
    Array = NULL;
    ok_refused(LPSAFEARRAY_UserUnmarshal, &Wire, sizeof(Wire), &Array, "SAFEARRAY with two types");

    Wire = Good;
    Wire.Dims = Wire.Dims2 = 0xffff;
    Array = NULL;
    ok_refused(LPSAFEARRAY_UserUnmarshal, &Wire, sizeof(Wire), &Array, "SAFEARRAY with too many dimensions");
}

/* MS-OAUT 2.2.30.10: the element types and the union arm that each of them has on the wire */
static VOID
TestArrayTypes(VOID)
{
    static const struct { VARTYPE Type; ULONG Arm, Size; } Types[] =
    {
        { VT_I1, SF_I1, 1 }, { VT_UI1, SF_I1, 1 },
        { VT_I2, SF_I2, 2 }, { VT_UI2, SF_I2, 2 }, { VT_BOOL, SF_I2, 2 },
        { VT_I4, SF_I4, 4 }, { VT_UI4, SF_I4, 4 }, { VT_INT, SF_I4, 4 }, { VT_UINT, SF_I4, 4 },
        { VT_R4, SF_I4, 4 }, { VT_ERROR, SF_I4, 4 },
        { VT_I8, SF_I8, 8 }, { VT_UI8, SF_I8, 8 }, { VT_R8, SF_I8, 8 }, { VT_CY, SF_I8, 8 }, { VT_DATE, SF_I8, 8 },
        /* No cells, only the type counts */
        { VT_BSTR, SF_BSTR, 0 }, { VT_VARIANT, SF_VARIANT, 0 }, { VT_UNKNOWN, SF_UNKNOWN, 0 }, { VT_DISPATCH, SF_DISPATCH, 0 },
    };
    static const ULONG Values[8] = { 0x80004005, 0x8000ffff, 3, 0x80070057, 5, 6, 7, 8 };
    ULONG Wire[32], Flags[2], Storage[8], Index, Cells, Header, Bytes, Length;
    SAFEARRAYBOUND Bound;
    SAFEARRAY *Array;
    HRESULT Result;
    VARTYPE Type;
    CHAR What[64];

    for (Index = 0; Index < ARRAYSIZE(Types); Index++)
    {
        Cells = Types[Index].Size ? 4 : 0;
        Bytes = Cells * Types[Index].Size;
        /* 8-byte elements start at a multiple of 8 */
        Header = Types[Index].Size == 8 ? 12 : 11;
        Length = Header * sizeof(ULONG) + Bytes;

        RtlZeroMemory(Wire, sizeof(Wire));
        Wire[0] = Wire[1] = 1;
        Wire[2] = MAKELONG(1, FADF_HAVEVARTYPE);
        Wire[3] = Types[Index].Size ? Types[Index].Size : Types[Index].Type == VT_VARIANT ? 16 : 4;
        Wire[4] = (ULONG)Types[Index].Type << 16;
        Wire[5] = Types[Index].Arm;
        Wire[6] = Wire[8] = Wire[10] = Cells;
        Wire[7] = 2;
        RtlCopyMemory(&Wire[Header], Values, Bytes);

        Array = NULL;
        StringCchPrintfA(What, ARRAYSIZE(What), "SAFEARRAY of type %u", Types[Index].Type);
        ok_taken(LPSAFEARRAY_UserUnmarshal, Wire, Length, &Array, What);
        ok(Array != NULL, "%s: no array\n", What);
        if (!Array)
            continue;
        Type = VT_EMPTY;
        Result = SafeArrayGetVartype(Array, &Type);
        ok(Result == S_OK && Type == Types[Index].Type, "%s: 0x%lx, type %u\n", What, Result, Type);
        ok(Array->rgsabound[0].cElements == Cells, "%s: %lu cells\n", What, Array->rgsabound[0].cElements);
        if (Cells)
        {
            ok(Array->cbElements == Types[Index].Size, "%s: %lu bytes\n", What, Array->cbElements);
            ok(!memcmp(Array->pvData, Values, Bytes), "%s: wrong values\n", What);

            /* The writer has to choose the same arm */
            Flags[0] = MAKELONG(MSHCTX_DIFFERENTMACHINE, NDR_LOCAL_DATA_REPRESENTATION);
            RtlZeroMemory(Wire, sizeof(Wire));
            LPSAFEARRAY_UserMarshal(Flags, (PBYTE)Wire, &Array);
            ok(Wire[5] == Types[Index].Arm, "%s: sent as %lu\n", What, Wire[5]);
            ok(HIWORD(Wire[4]) == Types[Index].Type, "%s: sent with type %u\n", What, HIWORD(Wire[4]));
        }
        SafeArrayDestroy(Array);
        if (!Cells)
            continue;

        /* The same data for an array whose memory belongs to the caller */
        Array = NULL;
        Result = SafeArrayAllocDescriptorEx(Types[Index].Type, 1, &Array);
        ok(Result == S_OK, "%s: SafeArrayAllocDescriptorEx gave 0x%lx\n", What, Result);
        if (FAILED(Result))
            continue;
        Bound.cElements = Cells;
        Bound.lLbound = 0;
        RtlZeroMemory(Storage, sizeof(Storage));
        Array->rgsabound[0] = Bound;
        Array->cbElements = Types[Index].Size;
        Array->fFeatures |= FADF_STATIC;
        Array->pvData = Storage;
        Wire[2] = MAKELONG(1, FADF_HAVEVARTYPE | FADF_STATIC);
        RtlCopyMemory(&Wire[Header], Values, Bytes);
        ok_taken(LPSAFEARRAY_UserUnmarshal, Wire, Length, &Array, What);
        ok(Array && Array->pvData == Storage && !memcmp(Storage, Values, Bytes), "%s: not in the memory of the caller\n", What);
        if (Array && Array->pvData == Storage)
        {
            Type = VT_EMPTY;
            Result = SafeArrayGetVartype(Array, &Type);
            ok(Result == S_OK && Type == Types[Index].Type, "%s: 0x%lx, type %u\n", What, Result, Type);
            Array->pvData = NULL;
            SafeArrayDestroyDescriptor(Array);
        }
    }

    /* VT_DECIMAL has no arm */
    RtlZeroMemory(Wire, sizeof(Wire));
    Wire[0] = Wire[1] = 1;
    Wire[2] = MAKELONG(1, FADF_HAVEVARTYPE);
    Wire[3] = 16;
    Wire[4] = VT_DECIMAL << 16;
    Wire[5] = SF_ERROR;
    Wire[6] = Wire[8] = Wire[10] = 1;
    Wire[7] = 2;
    Array = NULL;
    ok_refused(LPSAFEARRAY_UserUnmarshal, Wire, 15 * sizeof(ULONG), &Array, "SAFEARRAY of VT_DECIMAL");
}

static VOID
TestVariant(VOID)
{
    struct
    {
        ULONG Size, Reserved;
        USHORT Type, Reserved1, Reserved2, Reserved3;
        ULONG Switch, Value;
    } Wire = { 3, 0, VT_I4, 0, 0, 0, VT_I4, 77 }, *Chain;
    VARIANT Value;
    ULONG Index, Count = DATA_SIZE / 32;
    BYTE *Data;

    VariantInit(&Value);
    ok_taken(VARIANT_UserUnmarshal, &Wire, sizeof(Wire), &Value, "VARIANT");
    ok(V_VT(&Value) == VT_I4 && V_I4(&Value) == 77, "Wrong value\n");
    VariantInit(&Value);
    ok_refused(VARIANT_UserUnmarshal, &Wire, 16, &Value, "VARIANT cut off");
    Wire.Type = Wire.Switch = VT_VARIANT;
    VariantInit(&Value);
    ok_refused(VARIANT_UserUnmarshal, &Wire, sizeof(Wire), &Value, "VARIANT with a VARIANT by value");

    /* Each level takes 28 bytes and the next one starts at a multiple of 8 */
    Data = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, DATA_SIZE);
    ok(Data != NULL, "No memory\n");
    if (!Data)
        return;
    for (Index = 0; Index < Count; Index++)
    {
        Chain = (PVOID)(Data + Index * 32);
        Chain->Type = Index + 1 < Count ? VARIANT_IN_VARIANT : VT_EMPTY;
        Chain->Switch = Chain->Type;
        Chain->Value = 1;
    }
    VariantInit(&Value);
    {
        LONG Used;
        DWORD Code = Unmarshal((UNMARSHAL_ROUTINE)VARIANT_UserUnmarshal, Data, Count * 32, &Value, &Used);

        ok(Code != EXCEPTION_STACK_OVERFLOW && Code != EXCEPTION_ACCESS_VIOLATION, "A deep VARIANT gives 0x%lx\n", Code);
        trace("A VARIANT of %lu levels gives 0x%lx\n", Count, Code);
    }
    HeapFree(GetProcessHeap(), 0, Data);
}

START_TEST(UserMarshalBounds)
{
    DWORD Old;

    Area = VirtualAlloc(NULL, 2 * DATA_SIZE, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    ok(Area != NULL, "VirtualAlloc failed: %lu\n", GetLastError());
    if (!Area)
        return;
    if (!VirtualProtect(Area + DATA_SIZE, DATA_SIZE, PAGE_NOACCESS, &Old))
    {
        ok(FALSE, "VirtualProtect failed: %lu\n", GetLastError());
        VirtualFree(Area, 0, MEM_RELEASE);
        return;
    }

    TestGlobal();
    TestOthers();
    TestArray();
    TestArrayTypes();
    TestVariant();
    VirtualFree(Area, 0, MEM_RELEASE);
}
