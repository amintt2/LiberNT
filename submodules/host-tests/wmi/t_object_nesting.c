/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A forged WMI object uses up neither the stack nor the memory of its reader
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
#define timeval wbemprox_timeval

static unsigned short *_wcsdup(const unsigned short *Text)
{
    size_t Length = 0;
    unsigned short *Copy;

    while (Text[Length++])
        ;
    Copy = malloc(Length * sizeof(*Copy));
    return Copy ? memcpy(Copy, Text, Length * sizeof(*Copy)) : NULL;
}

#include "dll/win32/wbemprox/wmiobject.c"
#include "dll/win32/wbemprox/wmimarshal.c"
#undef timeval

const IID IID_IUnknown = { 0x00000000, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
const IID IID_IMarshal = { 0x00000003, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
const IID IID_IWbemClassObject = { 0xdc12a681, 0x737f, 0x11cf, { 0x88, 0x4d, 0x00, 0xaa, 0x00, 0x4b, 0x2e, 0x24 } };

#define NO_TEXT (~0u)

enum { AS_VALUE, AS_QUALIFIER, AS_IN, AS_OUT, WAYS };

static unsigned Checks, Failures;

static void Check(int Condition, const char *What, unsigned Value)
{
    Checks++;
    if (!Condition)
    {
        Failures++;
        printf("check failed: %s: 0x%x\n", What, Value);
    }
}

/* The parts of oleaut32 that objects without arrays need */
BSTR WINAPI SysAllocString(const OLECHAR *Text)
{
    SIZE_T Size = (wcslen(Text) + 1) * sizeof(WCHAR);
    BSTR Copy = malloc(Size);

    if (Copy)
        memcpy(Copy, Text, Size);
    return Copy;
}

void WINAPI SysFreeString(BSTR Text) { free(Text); }
void WINAPI VariantInit(VARIANT *Value) { V_VT(Value) = VT_EMPTY; }

HRESULT WINAPI VariantClear(VARIANT *Value)
{
    if (V_VT(Value) == VT_BSTR)
        free(V_BSTR(Value));
    else if (V_VT(Value) == VT_UNKNOWN && V_UNKNOWN(Value))
        IUnknown_Release(V_UNKNOWN(Value));
    V_VT(Value) = VT_EMPTY;
    return S_OK;
}

static void PutHeader(WMI_BUFFER *Buffer)
{
    ULONG Index;

    WmiBufferPutUlong(Buffer, WMI_OBJECT_MAGIC);
    WmiBufferPutUlong(Buffer, 1);
    for (Index = 0; Index < 4; Index++)
        WmiBufferPutUlong(Buffer, NO_TEXT);
    WmiBufferPutUlong(Buffer, 0); /* derivation */
}

static void PutEmpty(WMI_BUFFER *Buffer)
{
    PutHeader(Buffer);
    WmiBufferPutUlong(Buffer, 0); /* qualifiers */
    WmiBufferPutUlong(Buffer, 0); /* properties */
    WmiBufferPutUlong(Buffer, 0); /* methods */
}

/* Depth objects, each the only content of the one around it */
static void PutNested(WMI_BUFFER *Buffer, ULONG Depth, ULONG Way)
{
    ULONG Index;

    for (Index = 1; Index < Depth; Index++)
    {
        PutHeader(Buffer);
        if (Way == AS_QUALIFIER)
        {
            WmiBufferPutUlong(Buffer, 1);
            WmiBufferPutString(Buffer, L"q");
            WmiBufferPutUlong(Buffer, 0);
            WmiBufferPutUlong(Buffer, VT_UNKNOWN);
            WmiBufferPutUlong(Buffer, 1);
            continue;
        }
        WmiBufferPutUlong(Buffer, 0);
        WmiBufferPutUlong(Buffer, Way == AS_VALUE);
        if (Way == AS_VALUE)
        {
            WmiBufferPutString(Buffer, L"p");
            WmiBufferPutUlong(Buffer, CIM_OBJECT);
            WmiBufferPutUlong(Buffer, NO_TEXT);
            WmiBufferPutUlong(Buffer, VT_UNKNOWN);
            WmiBufferPutUlong(Buffer, 1);
            continue;
        }
        WmiBufferPutUlong(Buffer, 1);
        WmiBufferPutString(Buffer, L"m");
        WmiBufferPutUlong(Buffer, NO_TEXT);
        WmiBufferPutUlong(Buffer, 0);
        if (Way == AS_OUT)
            WmiBufferPutUlong(Buffer, 0);
        WmiBufferPutUlong(Buffer, 1);
    }
    PutEmpty(Buffer);
    for (Index = 1; Index < Depth; Index++)
    {
        /* What follows the inner object in the one around it */
        if (Way == AS_QUALIFIER)
            WmiBufferPutUlong(Buffer, 0);
        if (Way != AS_OUT)
            WmiBufferPutUlong(Buffer, 0);
        if (Way == AS_VALUE)
            WmiBufferPutUlong(Buffer, 0);
    }
}

static HRESULT Read(const WMI_BUFFER *Buffer, const char *What)
{
    WMI_READER Reader = { Buffer->Data, Buffer->Size };
    IWbemClassObject *Object;
    WMI_BUFFER Again = { 0 };
    HRESULT hr = WmiObjectDeserialize(&Reader, &Object);

    Check(!Reader.Depth, "the depth after reading", Reader.Depth);
    if (FAILED(hr))
    {
        Check(!Object, "an object in spite of the failure", hr);
        return hr;
    }
    Check(Reader.Offset == Reader.Size, What, (unsigned)Reader.Offset);
    Check(WmiObjectSerialize(Object, &Again) == S_OK && Again.Size == Buffer->Size && !memcmp(Again.Data, Buffer->Data, Again.Size),
          What, (unsigned)Again.Size);
    WmiBufferFree(&Again);
    IWbemClassObject_Release(Object);
    return hr;
}

static void TestDepth(void)
{
    static const ULONG Depths[] = { 1, 2, WMI_MAX_DEPTH, WMI_MAX_DEPTH + 1, 300000 };
    WMI_BUFFER Buffer = { 0 };
    ULONG Way, Index;
    HRESULT hr;

    for (Way = 0; Way < WAYS; Way++)
    {
        for (Index = 0; Index < ARRAYSIZE(Depths); Index++)
        {
            PutNested(&Buffer, Depths[Index], Way);
            hr = Read(&Buffer, "a nested object");
            Check(hr == (Depths[Index] <= WMI_MAX_DEPTH ? S_OK : WBEM_E_INVALID_OBJECT), "nesting", Depths[Index] << 4 | Way);
            WmiBufferFree(&Buffer);
        }
    }

    /* Objects side by side do not count */
    PutHeader(&Buffer);
    WmiBufferPutUlong(&Buffer, 0);
    WmiBufferPutUlong(&Buffer, 0);
    WmiBufferPutUlong(&Buffer, 1000);
    for (Index = 0; Index < 1000; Index++)
    {
        WmiBufferPutString(&Buffer, L"m");
        WmiBufferPutUlong(&Buffer, NO_TEXT);
        WmiBufferPutUlong(&Buffer, 0);
        WmiBufferPutUlong(&Buffer, 1);
        PutEmpty(&Buffer);
        WmiBufferPutUlong(&Buffer, 1);
        PutEmpty(&Buffer);
    }
    hr = Read(&Buffer, "objects side by side");
    Check(hr == S_OK, "2000 objects side by side", hr);
    WmiBufferFree(&Buffer);
}

static const BYTE *StreamData;
static ULONG StreamSize, StreamAt, LargestRead;

static HRESULT WINAPI StreamRead(IStream *Stream, void *Data, ULONG Size, ULONG *Done)
{
    (void)Stream;
    LargestRead = max(LargestRead, Size);
    Size = min(Size, StreamSize - StreamAt);
    memcpy(Data, StreamData + StreamAt, Size);
    StreamAt += Size;
    *Done = Size;
    return S_OK;
}

static const IStreamVtbl StreamVtbl = { .Read = StreamRead };
static IStream TestStream = { (IStreamVtbl *)&StreamVtbl };

static HRESULT Unmarshal(const WMI_BUFFER *Buffer, IWbemClassObject **Object)
{
    IMarshal *Marshal;
    HRESULT hr;

    StreamData = Buffer->Data;
    StreamSize = (ULONG)Buffer->Size;
    StreamAt = LargestRead = 0;
    hr = WmiObjectGetMarshal(NULL, (void **)&Marshal);
    if (FAILED(hr))
        return hr;
    hr = IMarshal_UnmarshalInterface(Marshal, &TestStream, &IID_IWbemClassObject, (void **)Object);
    IMarshal_Release(Marshal);
    return hr;
}

static void TestUnmarshal(void)
{
    static const ULONG Lengths[] = { 0, 1, 30000, 32700, 40000, 1000000 };
    WMI_BUFFER Buffer = { 0 };
    IWbemClassObject *Object;
    WCHAR *Text;
    ULONG Index, k, Size;
    HRESULT hr;

    for (Index = 0; Index < ARRAYSIZE(Lengths); Index++)
    {
        Text = malloc((Lengths[Index] + 1) * sizeof(WCHAR));
        for (k = 0; k < Lengths[Index]; k++)
            Text[k] = (WCHAR)(k % 30000 + 1);
        Text[k] = 0;
        WmiBufferPutUlong(&Buffer, 0);
        WmiBufferPutUlong(&Buffer, WMI_OBJECT_MAGIC);
        WmiBufferPutUlong(&Buffer, 1);
        WmiBufferPutString(&Buffer, Text);
        for (k = 0; k < 7; k++)
            WmiBufferPutUlong(&Buffer, k < 3 ? NO_TEXT : 0);
        Size = (ULONG)Buffer.Size - sizeof(ULONG);
        memcpy(Buffer.Data, &Size, sizeof(Size));
        hr = Unmarshal(&Buffer, &Object);
        Check(hr == S_OK && StreamAt == StreamSize, "an object from a stream", hr);
        if (hr == S_OK)
        {
            Check(!wcscmp(WmiObjectClassName(Object), Text), "the class of an object from a stream", Lengths[Index]);
            IWbemClassObject_Release(Object);
        }

        /* One byte is missing, then the size is a lie */
        Size++;
        memcpy(Buffer.Data, &Size, sizeof(Size));
        hr = Unmarshal(&Buffer, &Object);
        Check(hr == STG_E_READFAULT && !Object, "a stream that ends too early", hr);
        Size = ~0u;
        memcpy(Buffer.Data, &Size, sizeof(Size));
        hr = Unmarshal(&Buffer, &Object);
        Check(hr == STG_E_READFAULT && !Object, "a size of 4 GB", hr);
        Check(LargestRead <= max(2 * StreamSize, 0x10000), "memory for a size of 4 GB", LargestRead);
        WmiBufferFree(&Buffer);
        free(Text);
    }

    WmiBufferPutUlong(&Buffer, 0);
    hr = Unmarshal(&Buffer, &Object);
    Check(hr == WBEM_E_INVALID_OBJECT && !Object, "an empty object", hr);
    WmiBufferFree(&Buffer);
}

int main(void)
{
    TestDepth();
    TestUnmarshal();
    printf("%u checks, %u failures\n", Checks, Failures);
    return Failures != 0;
}
