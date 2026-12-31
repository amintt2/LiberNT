/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the NDR64 form of strings, variants and arrays
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <objbase.h>
#include <oleauto.h>
#include <stdio.h>

typedef struct
{
    ULONG (WINAPI *Size)(ULONG *, ULONG, void *);
    unsigned char *(WINAPI *Marshal)(ULONG *, unsigned char *, void *);
    unsigned char *(WINAPI *Unmarshal)(ULONG *, unsigned char *, void *);
    void (WINAPI *Free)(ULONG *, void *);
} ROUTINES;

static ROUTINES Bstr, Variant, Array;
static USER_MARSHAL_CB Callback;
static MIDL_STUB_MESSAGE Stub;
static __declspec(align(8)) BYTE Wire[4096];
static SIZE_T Written;

static BOOL GetRoutines(ROUTINES *Routines, const char *Type)
{
    static const char *const Names[] = { "Size", "Marshal", "Unmarshal", "Free" };
    FARPROC *Entry = (FARPROC *)Routines;
    char Name[64];
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Names); i++)
    {
        sprintf(Name, "%s_User%s64", Type, Names[i]);
        Entry[i] = GetProcAddress(GetModuleHandleW(L"oleaut32.dll"), Name);
        ok(Entry[i] != NULL, "%s is missing\n", Name);
        if (!Entry[i]) return FALSE;
    }
    return TRUE;
}

static BOOL RoundTrip(const ROUTINES *Routines, const char *Name, void *Source, void *Target)
{
    unsigned char *End;
    ULONG Size, Code = 0;

    memset(Wire, 0xcc, sizeof(Wire));
    Callback.Flags = MAKELONG(MSHCTX_LOCAL, NDR_LOCAL_DATA_REPRESENTATION);
    Callback.pStubMsg = &Stub;
    Callback.Signature = USER_MARSHAL_CB_SIGNATURE;
    _SEH2_TRY
    {
        Size = Routines->Size(&Callback.Flags, 0, Source);
        End = Routines->Marshal(&Callback.Flags, Wire, Source);
        Written = End - Wire;
        ok(Size >= Written && Written && Written < sizeof(Wire), "%s: size %lu, %Iu bytes written\n", Name, Size, Written);
        ok(Wire[Written] == 0xcc, "%s: written behind the end\n", Name);
        End = Routines->Unmarshal(&Callback.Flags, Wire, Target);
        ok(End == Wire + Written, "%s: %Id bytes read, %Iu written\n", Name, End - Wire, Written);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Code = _SEH2_GetExceptionCode();
    }
    _SEH2_END;
    ok(!Code, "%s: exception %#lx\n", Name, Code);
    return !Code;
}

static ULONG UnmarshalCode(const ROUTINES *Routines, void *Target)
{
    ULONG Code = 0;

    _SEH2_TRY
    {
        Routines->Unmarshal(&Callback.Flags, Wire, Target);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Code = _SEH2_GetExceptionCode();
    }
    _SEH2_END;
    return Code;
}

#define CheckUlong(Offset, Value) \
    ok(*(ULONG *)(Wire + (Offset)) == (ULONG)(Value), "offset %u: %#lx, expected %#lx\n", (unsigned)(Offset), \
       *(ULONG *)(Wire + (Offset)), (ULONG)(Value))
#define CheckUlong64(Offset, Value) \
    ok(*(ULONG64 *)(Wire + (Offset)) == (ULONG64)(Value), "offset %u: %#I64x, expected %#I64x\n", (unsigned)(Offset), \
       *(ULONG64 *)(Wire + (Offset)), (ULONG64)(Value))

static VOID TestBstr(VOID)
{
    BSTR Source = SysAllocString(L"abc"), Odd = SysAllocStringByteLen("12345", 5), Null = NULL, Out = NULL;

    if (RoundTrip(&Bstr, "BSTR", &Source, &Out))
    {
        ok(Written == 22 && Out && !wcscmp(Out, L"abc"), "%Iu bytes, %S\n", Written, Out);
        CheckUlong64(0, 3);
        CheckUlong(8, 6);
        CheckUlong(12, 3);
        ok(!memcmp(Wire + 16, L"abc", 6), "wrong text\n");
        *(ULONG *)(Wire + 12) = 4;
        ok(UnmarshalCode(&Bstr, &Out) == RPC_X_BAD_STUB_DATA, "wrong length accepted\n");
        *(ULONG *)(Wire + 12) = 3;
        *(ULONG *)(Wire + 8) = 60;
        ok(UnmarshalCode(&Bstr, &Out) == RPC_X_BAD_STUB_DATA, "too many bytes accepted\n");
    }
    if (RoundTrip(&Bstr, "odd BSTR", &Odd, &Out))
        ok(Written == 22 && SysStringByteLen(Out) == 5 && !memcmp(Out, "12345", 5), "%Iu bytes, length %u\n", Written,
           SysStringByteLen(Out));
    if (RoundTrip(&Bstr, "NULL BSTR", &Null, &Out))
    {
        ok(Written == 16 && !Out, "%Iu bytes, %p\n", Written, Out);
        CheckUlong(8, ~0u);
    }
    Bstr.Free(&Callback.Flags, &Out);
    SysFreeString(Source);
    SysFreeString(Odd);
}

static VOID TestScalars(VOID)
{
    static const VARTYPE Types[] = { VT_EMPTY, VT_NULL, VT_I1, VT_UI1, VT_I2, VT_UI2, VT_BOOL, VT_I4, VT_UI4, VT_INT,
                                     VT_UINT, VT_ERROR, VT_R4, VT_I8, VT_UI8, VT_R8, VT_DATE, VT_CY };
    VARIANT Source, Out;
    LONG64 Value = 0x1122334455667788;
    DECIMAL Decimal;
    char Name[32];
    ULONG i;

    VariantInit(&Out);
    for (i = 0; i < ARRAYSIZE(Types); i++)
    {
        memset(&Source, 0, sizeof(Source));
        V_VT(&Source) = Types[i];
        if (Types[i] > VT_NULL) V_I8(&Source) = Types[i] == VT_I8 || Types[i] == VT_UI8 ? Value : 0x41;
        sprintf(Name, "type %u", Types[i]);
        if (!RoundTrip(&Variant, Name, &Source, &Out)) continue;
        ok(V_VT(&Out) == Types[i] && V_I8(&Out) == V_I8(&Source), "%s: type %u, value %#I64x\n", Name, V_VT(&Out),
           V_I8(&Out));
        ok(Written == (Types[i] > VT_NULL ? 32 : 24), "%s: %Iu bytes\n", Name, Written);
        CheckUlong(0, Written / 8);
        CheckUlong(16, Types[i]);
    }

    /* A reference: the value goes to the memory that the target already points to */
    memset(&Source, 0, sizeof(Source));
    V_VT(&Source) = VT_I8 | VT_BYREF;
    V_I8REF(&Source) = &Value;
    if (RoundTrip(&Variant, "VT_I8 reference", &Source, &Out))
    {
        PVOID Memory = V_BYREF(&Out);

        ok(V_VT(&Out) == (VT_I8 | VT_BYREF) && Memory && Memory != &Value && *V_I8REF(&Out) == Value, "wrong value\n");
        Value = 5;
        if (RoundTrip(&Variant, "second VT_I8 reference", &Source, &Out))
            ok(V_BYREF(&Out) == Memory && *V_I8REF(&Out) == 5, "%p, expected %p\n", V_BYREF(&Out), Memory);
        Variant.Free(&Callback.Flags, &Out);
    }

    VariantInit(&Out);
    ok(VarDecFromR8(-12.75, &Decimal) == S_OK, "VarDecFromR8 failed\n");
    V_DECIMAL(&Source) = Decimal;
    V_VT(&Source) = VT_DECIMAL;
    if (RoundTrip(&Variant, "VT_DECIMAL", &Source, &Out))
        ok(!memcmp(&Out, &Source, sizeof(DECIMAL)), "wrong decimal, type %u\n", V_VT(&Out));

    memset(Wire, 0, 64);
    *(USHORT *)(Wire + 8) = VT_LPWSTR;
    *(ULONG *)(Wire + 16) = VT_LPWSTR;
    ok(UnmarshalCode(&Variant, &Out) == RPC_X_BAD_STUB_DATA, "VT_LPWSTR accepted\n");
}

static VOID TestVariantPointers(IStream *Stream)
{
    VARIANT Source, Inner, Out;
    STATSTG Stat;
    IStream *Read = NULL;

    VariantInit(&Out);
    VariantInit(&Inner);
    V_VT(&Inner) = VT_BSTR;
    V_BSTR(&Inner) = SysAllocString(L"inner");
    if (RoundTrip(&Variant, "VT_BSTR", &Inner, &Out))
    {
        ok(V_VT(&Out) == VT_BSTR && V_BSTR(&Out) && !wcscmp(V_BSTR(&Out), L"inner"), "type %u\n", V_VT(&Out));
        CheckUlong64(32, 5);
        CheckUlong(40, 10);
    }

    V_VT(&Source) = VT_VARIANT | VT_BYREF;
    V_VARIANTREF(&Source) = &Inner;
    if (RoundTrip(&Variant, "VT_VARIANT reference", &Source, &Out))
    {
        ok(V_VT(&Out) == (VT_VARIANT | VT_BYREF) && V_VARIANTREF(&Out) != &Inner && V_VT(V_VARIANTREF(&Out)) == VT_BSTR &&
           !wcscmp(V_BSTR(V_VARIANTREF(&Out)), L"inner"), "type %u\n", V_VT(&Out));
        Variant.Free(&Callback.Flags, &Out);
    }
    VariantClear(&Inner);

    VariantInit(&Out);
    V_VT(&Source) = VT_UNKNOWN;
    V_UNKNOWN(&Source) = (IUnknown *)Stream;
    if (RoundTrip(&Variant, "VT_UNKNOWN", &Source, &Out))
    {
        ok(V_VT(&Out) == VT_UNKNOWN && V_UNKNOWN(&Out) &&
           IUnknown_QueryInterface(V_UNKNOWN(&Out), &IID_IStream, (void **)&Read) == S_OK, "no stream\n");
        if (Read)
        {
            ok(IStream_Stat(Read, &Stat, STATFLAG_NONAME) == S_OK && Stat.cbSize.QuadPart == 3, "wrong stream\n");
            IStream_Release(Read);
        }
    }
    V_UNKNOWN(&Source) = NULL;
    if (RoundTrip(&Variant, "NULL VT_UNKNOWN", &Source, &Out))
        ok(V_VT(&Out) == VT_UNKNOWN && !V_UNKNOWN(&Out) && Written == 32, "%p, %Iu bytes\n", V_UNKNOWN(&Out), Written);
}

static VOID TestArrays(VOID)
{
    /* Different bounds in both dimensions show a wrong order */
    SAFEARRAYBOUND Bounds[2] = { { 2, -1 }, { 3, 10 } }, One = { 2, 0 };
    SAFEARRAY *Source = SafeArrayCreate(VT_I4, 2, Bounds), *Out = NULL, *Null = NULL;
    VARIANT Holder, HolderOut, *Items;
    LONG Index[2], Lower, Upper, Value;
    VARTYPE Type = 0;
    BSTR Text;

    Index[0] = 0;
    Index[1] = 12;
    Value = 77;
    ok(SafeArrayPutElement(Source, Index, &Value) == S_OK, "SafeArrayPutElement failed\n");
    if (RoundTrip(&Array, "VT_I4 array", &Source, &Out))
    {
        ok(SafeArrayGetVartype(Out, &Type) == S_OK && Type == VT_I4, "type %u\n", Type);
        ok(SafeArrayGetLBound(Out, 1, &Lower) == S_OK && SafeArrayGetUBound(Out, 1, &Upper) == S_OK && Lower == -1 &&
           Upper == 0, "first dimension %ld to %ld\n", Lower, Upper);
        ok(SafeArrayGetLBound(Out, 2, &Lower) == S_OK && SafeArrayGetUBound(Out, 2, &Upper) == S_OK && Lower == 10 &&
           Upper == 12, "second dimension %ld to %ld\n", Lower, Upper);
        Value = 0;
        ok(SafeArrayGetElement(Out, Index, &Value) == S_OK && Value == 77, "element %ld\n", Value);
        CheckUlong64(8, 2);
        CheckUlong(20, 4);
        CheckUlong(32, SF_I4);
        CheckUlong(40, 6);
        CheckUlong(56, 2);
        CheckUlong(60, -1);
        CheckUlong64(72, 6);
        ok(Written == 80 + 6 * sizeof(LONG), "%Iu bytes\n", Written);

        *(ULONG64 *)(Wire + 72) = 7;
        ok(UnmarshalCode(&Array, &Out) == RPC_S_INVALID_BOUND, "wrong count accepted\n");
        *(ULONG64 *)(Wire + 72) = 6;
        *(ULONG *)(Wire + 56) = 0x40000000;
        ok(UnmarshalCode(&Array, &Out) == RPC_S_INVALID_BOUND, "too many elements accepted\n");
    }

    /* The same inside a variant */
    VariantInit(&HolderOut);
    V_VT(&Holder) = VT_ARRAY | VT_I4;
    V_ARRAY(&Holder) = Source;
    if (RoundTrip(&Variant, "VT_ARRAY", &Holder, &HolderOut))
    {
        Value = 0;
        ok(V_VT(&HolderOut) == (VT_ARRAY | VT_I4) && SafeArrayGetElement(V_ARRAY(&HolderOut), Index, &Value) == S_OK &&
           Value == 77, "type %#x, element %ld\n", V_VT(&HolderOut), Value);
        CheckUlong(16, VT_ARRAY);
        VariantClear(&HolderOut);
    }
    SafeArrayDestroy(Source);

    if (RoundTrip(&Array, "NULL array", &Null, &Out))
        ok(!Out && Written == 8, "%p, %Iu bytes\n", Out, Written);

    Source = SafeArrayCreate(VT_VARIANT, 1, &One);
    Items = Source->pvData;
    V_VT(&Items[0]) = VT_BSTR;
    V_BSTR(&Items[0]) = SysAllocString(L"text");
    V_VT(&Items[1]) = VT_I2;
    V_I2(&Items[1]) = -3;
    if (RoundTrip(&Array, "VT_VARIANT array", &Source, &Out))
    {
        Items = Out->pvData;
        ok(V_VT(&Items[0]) == VT_BSTR && !wcscmp(V_BSTR(&Items[0]), L"text"), "type %u\n", V_VT(&Items[0]));
        ok(V_VT(&Items[1]) == VT_I2 && V_I2(&Items[1]) == -3, "type %u\n", V_VT(&Items[1]));
    }
    SafeArrayDestroy(Source);

    Source = SafeArrayCreate(VT_BSTR, 1, &One);
    Text = SysAllocString(L"only");
    Index[0] = 1;
    SafeArrayPutElement(Source, Index, Text);
    SysFreeString(Text);
    if (RoundTrip(&Array, "VT_BSTR array", &Source, &Out))
        ok(!((BSTR *)Out->pvData)[0] && ((BSTR *)Out->pvData)[1] && !wcscmp(((BSTR *)Out->pvData)[1], L"only"),
           "wrong strings\n");
    SafeArrayDestroy(Source);
    Array.Free(&Callback.Flags, &Out);
}

START_TEST(AutomationMarshal64)
{
    IStream *Stream;
    HRESULT Result;

    if (sizeof(void *) < 8)
    {
        skip("These functions exist only in 64-bit oleaut32\n");
        return;
    }
    Result = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    ok(SUCCEEDED(Result), "CoInitializeEx returned %#lx\n", Result);
    Stub.pfnAllocate = CoTaskMemAlloc;
    Stub.pfnFree = CoTaskMemFree;
    if (GetRoutines(&Bstr, "BSTR") && GetRoutines(&Variant, "VARIANT") && GetRoutines(&Array, "LPSAFEARRAY"))
    {
        TestBstr();
        TestScalars();
        TestArrays();
        if (SUCCEEDED(CreateStreamOnHGlobal(NULL, TRUE, &Stream)))
        {
            IStream_Write(Stream, "ABC", 3, NULL);
            TestVariantPointers(Stream);
            IStream_Release(Stream);
        }
    }
    if (SUCCEEDED(Result)) CoUninitialize();
}
