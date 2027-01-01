/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the serialization of attributes and presentation descriptors
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <initguid.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>

DEFINE_GUID(KEY_UINT32, 0x7d3a1b01, 0x1111, 0x4000, 0x80, 0, 0, 0, 0, 0, 0, 1);
DEFINE_GUID(KEY_UINT64, 0x7d3a1b01, 0x1111, 0x4000, 0x80, 0, 0, 0, 0, 0, 0, 2);
DEFINE_GUID(KEY_DOUBLE, 0x7d3a1b01, 0x1111, 0x4000, 0x80, 0, 0, 0, 0, 0, 0, 3);
DEFINE_GUID(KEY_GUID, 0x7d3a1b01, 0x1111, 0x4000, 0x80, 0, 0, 0, 0, 0, 0, 4);
DEFINE_GUID(KEY_STRING, 0x7d3a1b01, 0x1111, 0x4000, 0x80, 0, 0, 0, 0, 0, 0, 5);
DEFINE_GUID(KEY_BLOB, 0x7d3a1b01, 0x1111, 0x4000, 0x80, 0, 0, 0, 0, 0, 0, 6);
DEFINE_GUID(KEY_UNKNOWN, 0x7d3a1b01, 0x1111, 0x4000, 0x80, 0, 0, 0, 0, 0, 0, 7);
DEFINE_GUID(KEY_OLD, 0x7d3a1b01, 0x1111, 0x4000, 0x80, 0, 0, 0, 0, 0, 0, 8);

static void
Rewind(IStream *Stream)
{
    LARGE_INTEGER Zero = {{0}};

    ok(IStream_Seek(Stream, Zero, STREAM_SEEK_SET, NULL) == S_OK, "Seek failed\n");
}

static IMFAttributes *
CreateFilledAttributes(IUnknown *Unknown)
{
    static const UINT8 Blob[] = { 1, 2, 3, 4, 5 };
    IMFAttributes *Attributes;

    ok(MFCreateAttributes(&Attributes, 0) == S_OK, "MFCreateAttributes failed\n");
    IMFAttributes_SetUINT32(Attributes, &KEY_UINT32, 0x12345678);
    IMFAttributes_SetUINT64(Attributes, &KEY_UINT64, 0x123456789abcdef0ULL);
    IMFAttributes_SetDouble(Attributes, &KEY_DOUBLE, 1.5);
    IMFAttributes_SetGUID(Attributes, &KEY_GUID, &MFMediaType_Video);
    IMFAttributes_SetString(Attributes, &KEY_STRING, L"Media Foundation");
    IMFAttributes_SetBlob(Attributes, &KEY_BLOB, Blob, sizeof(Blob));
    if (Unknown)
        IMFAttributes_SetUnknown(Attributes, &KEY_UNKNOWN, Unknown);
    return Attributes;
}

static void
TestAttributes(void)
{
    IMFAttributes *Source, *Copy;
    LARGE_INTEGER Offset;
    IUnknown *Object, *Loaded;
    IStream *Stream;
    UINT32 Count, Value, References;
    BOOL Equal;
    HRESULT hr;

    ok(MFCreateCollection((IMFCollection **)&Object) == S_OK, "MFCreateCollection failed\n");
    Source = CreateFilledAttributes(Object);
    ok(CreateStreamOnHGlobal(NULL, TRUE, &Stream) == S_OK, "CreateStreamOnHGlobal failed\n");

    hr = MFSerializeAttributesToStream(Source, 0, Stream);
    ok(hr == S_OK, "MFSerializeAttributesToStream: 0x%lx\n", hr);
    Rewind(Stream);
    ok(MFCreateAttributes(&Copy, 0) == S_OK, "MFCreateAttributes failed\n");
    IMFAttributes_SetUINT32(Copy, &KEY_OLD, 1);
    hr = MFDeserializeAttributesFromStream(Copy, 0, Stream);
    ok(hr == S_OK, "MFDeserializeAttributesFromStream: 0x%lx\n", hr);
    Count = 0;
    IMFAttributes_GetCount(Copy, &Count);
    ok(Count == 6, "%u attributes, expected all but the object\n", Count);
    ok(IMFAttributes_GetUINT32(Copy, &KEY_OLD, &Value) == MF_E_ATTRIBUTENOTFOUND, "an old attribute was kept\n");
    IMFAttributes_DeleteItem(Source, &KEY_UNKNOWN);
    Equal = FALSE;
    hr = IMFAttributes_Compare(Source, Copy, MF_ATTRIBUTES_MATCH_ALL_ITEMS, &Equal);
    ok(hr == S_OK && Equal, "the attributes differ: 0x%lx\n", hr);

    Offset.QuadPart = 0;
    IStream_Seek(Stream, Offset, STREAM_SEEK_SET, NULL);
    IMFAttributes_SetUnknown(Source, &KEY_UNKNOWN, Object);
    hr = MFSerializeAttributesToStream(Source, MF_ATTRIBUTE_SERIALIZE_UNKNOWN_BYREF, Stream);
    ok(hr == S_OK, "with an object: 0x%lx\n", hr);

    /* Without the flag the object is not touched, and neither are the attributes. */
    Rewind(Stream);
    IMFAttributes_SetUINT32(Copy, &KEY_OLD, 1);
    IUnknown_AddRef(Object);
    References = IUnknown_Release(Object);
    hr = MFDeserializeAttributesFromStream(Copy, 0, Stream);
    ok(hr == E_INVALIDARG, "an object without the flag: 0x%lx\n", hr);
    Value = 0;
    hr = IMFAttributes_GetUINT32(Copy, &KEY_OLD, &Value);
    ok(hr == S_OK && Value == 1, "the attributes were changed: 0x%lx, %u\n", hr, Value);
    ok(IMFAttributes_GetItem(Copy, &KEY_UNKNOWN, NULL) == MF_E_ATTRIBUTENOTFOUND, "the object was loaded\n");
    IUnknown_AddRef(Object);
    Count = IUnknown_Release(Object);
    ok(Count == References, "%u references, expected %u\n", Count, References);

    Rewind(Stream);
    hr = MFDeserializeAttributesFromStream(Copy, MF_ATTRIBUTE_SERIALIZE_UNKNOWN_BYREF, Stream);
    ok(hr == S_OK, "with an object: 0x%lx\n", hr);
    Loaded = NULL;
    hr = IMFAttributes_GetUnknown(Copy, &KEY_UNKNOWN, &IID_IUnknown, (void **)&Loaded);
    ok(hr == S_OK && Loaded == Object, "object 0x%lx, %p, expected %p\n", hr, Loaded, Object);
    if (Loaded)
        IUnknown_Release(Loaded);

    IStream_Release(Stream);
    ok(CreateStreamOnHGlobal(NULL, TRUE, &Stream) == S_OK, "CreateStreamOnHGlobal failed\n");
    hr = MFDeserializeAttributesFromStream(Copy, 0, Stream);
    ok(FAILED(hr), "empty stream: 0x%lx\n", hr);
    Count = 0;
    IMFAttributes_GetCount(Copy, &Count);
    trace("%u attributes after a failure\n", Count);

    IStream_Release(Stream);
    IMFAttributes_Release(Copy);
    IMFAttributes_Release(Source);
    ok(IUnknown_Release(Object) == 0, "the object is still referenced\n");
}

static void
TestDamagedBlob(void)
{
    IMFAttributes *Attributes, *Copy;
    UINT32 Size, Index;
    UINT8 *Blob;
    HRESULT hr;

    ok(MFCreateAttributes(&Attributes, 0) == S_OK, "MFCreateAttributes failed\n");
    ok(MFCreateAttributes(&Copy, 0) == S_OK, "MFCreateAttributes failed\n");
    IMFAttributes_SetString(Attributes, &KEY_STRING, L"ab");
    ok(MFGetAttributesAsBlobSize(Attributes, &Size) == S_OK, "MFGetAttributesAsBlobSize failed\n");
    Blob = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Size);
    ok(MFGetAttributesAsBlob(Attributes, Blob, Size) == S_OK, "MFGetAttributesAsBlob failed\n");
    hr = MFInitAttributesFromBlob(Copy, Blob, Size);
    ok(hr == S_OK, "MFInitAttributesFromBlob: 0x%lx\n", hr);

    /* The number of items comes after the signature. */
    (*(UINT32 *)(Blob + sizeof(UINT32)))++;
    hr = MFInitAttributesFromBlob(Copy, Blob, Size);
    ok(FAILED(hr), "an item too many: 0x%lx\n", hr);
    *(UINT32 *)(Blob + sizeof(UINT32)) = 0x10000000;
    hr = MFInitAttributesFromBlob(Copy, Blob, Size);
    ok(FAILED(hr) && hr != E_OUTOFMEMORY, "a huge number of items: 0x%lx\n", hr);
    *(UINT32 *)(Blob + sizeof(UINT32)) = 1;

    /* The text is the last part, take its terminator away. */
    for (Index = Size - sizeof(WCHAR); Index < Size; Index++)
        Blob[Index] = 'c';
    hr = MFInitAttributesFromBlob(Copy, Blob, Size);
    ok(FAILED(hr), "text without an end: 0x%lx\n", hr);

    HeapFree(GetProcessHeap(), 0, Blob);
    IMFAttributes_Release(Copy);
    IMFAttributes_Release(Attributes);
}

static void
TestPresentationDescriptor(void)
{
    IMFPresentationDescriptor *Descriptor, *Copy = NULL;
    IMFStreamDescriptor *Streams[2], *Stream;
    IMFMediaTypeHandler *Handler;
    IMFMediaType *Types[2], *Type;
    DWORD Size = 0, Count, Id, Flags;
    BYTE *Data = NULL;
    UINT64 Duration;
    BOOL Selected;
    HRESULT hr;
    GUID Subtype;

    MFCreateMediaType(&Types[0]);
    IMFMediaType_SetGUID(Types[0], &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
    IMFMediaType_SetGUID(Types[0], &MF_MT_SUBTYPE, &MFVideoFormat_NV12);
    MFCreateMediaType(&Types[1]);
    IMFMediaType_SetGUID(Types[1], &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
    IMFMediaType_SetGUID(Types[1], &MF_MT_SUBTYPE, &MFVideoFormat_YUY2);

    ok(MFCreateStreamDescriptor(7, 2, Types, &Streams[0]) == S_OK, "MFCreateStreamDescriptor failed\n");
    ok(MFCreateStreamDescriptor(9, 1, Types, &Streams[1]) == S_OK, "MFCreateStreamDescriptor failed\n");
    IMFStreamDescriptor_SetString(Streams[1], &MF_SD_LANGUAGE, L"fr");
    IMFStreamDescriptor_GetMediaTypeHandler(Streams[0], &Handler);
    ok(IMFMediaTypeHandler_SetCurrentMediaType(Handler, Types[1]) == S_OK, "SetCurrentMediaType failed\n");
    IMFMediaTypeHandler_Release(Handler);
    ok(MFCreatePresentationDescriptor(2, Streams, &Descriptor) == S_OK, "MFCreatePresentationDescriptor failed\n");
    IMFPresentationDescriptor_SetUINT64(Descriptor, &MF_PD_DURATION, 123456789);
    IMFPresentationDescriptor_SelectStream(Descriptor, 1);
    IMFPresentationDescriptor_DeselectStream(Descriptor, 0);

    hr = MFSerializePresentationDescriptor(Descriptor, &Size, &Data);
    ok(hr == S_OK && Size && Data, "MFSerializePresentationDescriptor: 0x%lx, %lu, %p\n", hr, Size, Data);
    if (FAILED(hr))
        goto Cleanup;

    hr = MFDeserializePresentationDescriptor(Size, Data, &Copy);
    ok(hr == S_OK && Copy, "MFDeserializePresentationDescriptor: 0x%lx\n", hr);
    if (SUCCEEDED(hr))
    {
        Duration = 0;
        IMFPresentationDescriptor_GetUINT64(Copy, &MF_PD_DURATION, &Duration);
        ok(Duration == 123456789, "duration %I64u\n", Duration);
        Count = 0;
        IMFPresentationDescriptor_GetStreamDescriptorCount(Copy, &Count);
        ok(Count == 2, "%lu streams\n", Count);

        hr = IMFPresentationDescriptor_GetStreamDescriptorByIndex(Copy, 0, &Selected, &Stream);
        ok(hr == S_OK && !Selected, "stream 0: 0x%lx, selected %d\n", hr, Selected);
        IMFStreamDescriptor_GetStreamIdentifier(Stream, &Id);
        ok(Id == 7, "stream 0 has the identifier %lu\n", Id);
        IMFStreamDescriptor_GetMediaTypeHandler(Stream, &Handler);
        Count = 0;
        IMFMediaTypeHandler_GetMediaTypeCount(Handler, &Count);
        ok(Count == 2, "%lu media types\n", Count);
        ok(IMFMediaTypeHandler_GetCurrentMediaType(Handler, &Type) == S_OK, "GetCurrentMediaType failed\n");
        IMFMediaType_GetGUID(Type, &MF_MT_SUBTYPE, &Subtype);
        ok(IsEqualGUID(&Subtype, &MFVideoFormat_YUY2), "current subtype %s\n", wine_dbgstr_guid(&Subtype));
        IMFMediaType_Release(Type);
        ok(IMFMediaTypeHandler_GetMediaTypeByIndex(Handler, 0, &Type) == S_OK, "GetMediaTypeByIndex failed\n");
        ok(IMFMediaType_IsEqual(Type, Types[0], &Flags) == S_OK, "media type 0 differs\n");
        IMFMediaType_Release(Type);
        IMFMediaTypeHandler_Release(Handler);
        IMFStreamDescriptor_Release(Stream);

        hr = IMFPresentationDescriptor_GetStreamDescriptorByIndex(Copy, 1, &Selected, &Stream);
        ok(hr == S_OK && Selected, "stream 1: 0x%lx, selected %d\n", hr, Selected);
        Count = 0;
        hr = IMFStreamDescriptor_GetStringLength(Stream, &MF_SD_LANGUAGE, (UINT32 *)&Count);
        ok(hr == S_OK && Count == 2, "language 0x%lx, %lu\n", hr, Count);
        IMFStreamDescriptor_Release(Stream);
        IMFPresentationDescriptor_Release(Copy);
    }

    hr = MFDeserializePresentationDescriptor(Size / 2, Data, &Copy);
    ok(FAILED(hr), "half of the data: 0x%lx\n", hr);
    CoTaskMemFree(Data);

Cleanup:
    IMFPresentationDescriptor_Release(Descriptor);
    IMFStreamDescriptor_Release(Streams[0]);
    IMFStreamDescriptor_Release(Streams[1]);
    IMFMediaType_Release(Types[0]);
    IMFMediaType_Release(Types[1]);
}

START_TEST(SerializeAttributes)
{
    ok(CoInitializeEx(NULL, COINIT_MULTITHREADED) == S_OK, "CoInitializeEx failed\n");
    ok(MFStartup(MF_VERSION, MFSTARTUP_FULL) == S_OK, "MFStartup failed\n");

    TestAttributes();
    TestDamagedBlob();
    TestPresentationDescriptor();

    MFShutdown();
    CoUninitialize();
}
