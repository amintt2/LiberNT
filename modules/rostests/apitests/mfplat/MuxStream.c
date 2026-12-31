/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test multiplexed streams and combined samples
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <initguid.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>

static HRESULT (WINAPI *pMFCreateMuxStreamAttributes)(IMFCollection *, IMFAttributes **);
static HRESULT (WINAPI *pMFCreateMuxStreamMediaType)(IMFCollection *, IMFMediaType **);
static HRESULT (WINAPI *pMFCreateMuxStreamSample)(IMFCollection *, IMFSample **);
static HRESULT (WINAPI *pMFCombineSamples)(IMFSample *, IMFSample *, DWORD, BOOL *);
static HRESULT (WINAPI *pMFSplitSample)(IMFSample *, IMFSample **, DWORD, DWORD *);

static IMFSample *
CreateTestSample(LONGLONG Time, LONGLONG Duration, BYTE Fill, DWORD Length)
{
    IMFMediaBuffer *Buffer;
    IMFSample *Sample;
    BYTE *Data;

    ok(MFCreateSample(&Sample) == S_OK, "MFCreateSample failed\n");
    ok(MFCreateMemoryBuffer(Length, &Buffer) == S_OK, "MFCreateMemoryBuffer failed\n");
    IMFMediaBuffer_Lock(Buffer, &Data, NULL, NULL);
    FillMemory(Data, Length, Fill);
    IMFMediaBuffer_Unlock(Buffer);
    IMFMediaBuffer_SetCurrentLength(Buffer, Length);
    IMFSample_AddBuffer(Sample, Buffer);
    IMFMediaBuffer_Release(Buffer);
    IMFSample_SetSampleTime(Sample, Time);
    IMFSample_SetSampleDuration(Sample, Duration);
    IMFSample_SetUINT32(Sample, &MFSampleExtension_CleanPoint, Fill);
    return Sample;
}

static void
CheckSample_(int Line, IMFSample *Sample, LONGLONG ExpectedTime, LONGLONG ExpectedDuration, BYTE Fill, DWORD ExpectedLength)
{
    LONGLONG Time = -1, Duration = -1;
    IMFMediaBuffer *Buffer;
    DWORD Length = 0;
    UINT32 CleanPoint = 0;
    BYTE *Data;

    IMFSample_GetSampleTime(Sample, &Time);
    IMFSample_GetSampleDuration(Sample, &Duration);
    IMFSample_GetTotalLength(Sample, &Length);
    IMFSample_GetUINT32(Sample, &MFSampleExtension_CleanPoint, &CleanPoint);
    ok_(__FILE__, Line)(Time == ExpectedTime && Duration == ExpectedDuration, "time %I64d, duration %I64d\n", Time, Duration);
    ok_(__FILE__, Line)(Length == ExpectedLength, "length %lu, expected %lu\n", Length, ExpectedLength);
    ok_(__FILE__, Line)(CleanPoint == Fill, "attribute %u, expected %u\n", CleanPoint, Fill);
    if (IMFSample_GetBufferByIndex(Sample, 0, &Buffer) == S_OK)
    {
        IMFMediaBuffer_Lock(Buffer, &Data, NULL, NULL);
        ok_(__FILE__, Line)(Data[0] == Fill, "data %#x, expected %#x\n", Data[0], Fill);
        IMFMediaBuffer_Unlock(Buffer);
        IMFMediaBuffer_Release(Buffer);
    }
}
#define CheckSample(Sample, Time, Duration, Fill, Length) CheckSample_(__LINE__, Sample, Time, Duration, Fill, Length)

static void
TestCombine(void)
{
    IMFSample *Samples[3], *Output[4] = { NULL };
    LONGLONG Duration = 0;
    DWORD Count, Index;
    BOOL Merged;
    HRESULT hr;

    /* 40 ms each */
    for (Index = 0; Index < 3; Index++)
        Samples[Index] = CreateTestSample(Index * 400000, 400000, Index + 1, 8 * (Index + 1));

    Merged = 0xdeadbeef;
    hr = pMFCombineSamples(Samples[0], Samples[1], 79, &Merged);
    ok(hr == S_OK && Merged == FALSE, "too long: 0x%lx, %d\n", hr, Merged);
    CheckSample(Samples[0], 0, 400000, 1, 8);

    Merged = FALSE;
    hr = pMFCombineSamples(Samples[0], Samples[1], 80, &Merged);
    ok(hr == S_OK && Merged == TRUE, "combine: 0x%lx, %d\n", hr, Merged);
    hr = pMFCombineSamples(Samples[0], Samples[2], 1000, &Merged);
    ok(hr == S_OK && Merged == TRUE, "combine again: 0x%lx, %d\n", hr, Merged);
    Count = 0;
    IMFSample_GetBufferCount(Samples[0], &Count);
    ok(Count == 3, "%lu buffers\n", Count);
    Count = 0;
    IMFSample_GetTotalLength(Samples[0], &Count);
    ok(Count == 48, "total length %lu\n", Count);
    IMFSample_GetSampleDuration(Samples[0], &Duration);
    ok(Duration == 1200000, "duration %I64d\n", Duration);

    Count = 0xdeadbeef;
    hr = pMFSplitSample(Samples[0], Output, 2, &Count);
    ok(FAILED(hr), "short array: 0x%lx, %lu\n", hr, Count);
    Count = 0;
    hr = pMFSplitSample(Samples[0], Output, ARRAYSIZE(Output), &Count);
    ok(hr == S_OK && Count == 3, "split: 0x%lx, %lu\n", hr, Count);
    if (SUCCEEDED(hr) && Count == 3)
    {
        for (Index = 0; Index < 3; Index++)
        {
            CheckSample(Output[Index], Index * 400000, 400000, Index + 1, 8 * (Index + 1));
            IMFSample_Release(Output[Index]);
        }
    }

    ok(IMFSample_Release(Samples[0]) == 0, "the combined sample is still referenced\n");
    ok(IMFSample_Release(Samples[1]) == 0, "an added sample is still referenced\n");
    ok(IMFSample_Release(Samples[2]) == 0, "an added sample is still referenced\n");
}

static HRESULT WINAPI
FailSetSampleDuration(IMFSample *This, LONGLONG Duration)
{
    return E_ABORT;
}

/* A sample that refuses its new duration keeps the parts it had before. */
static void
TestCombineFailure(void)
{
    IMFSample *Samples[3], *Output[4] = { NULL };
    const IMFSampleVtbl *Original;
    IMFSampleVtbl Failing;
    DWORD Count, Index, Round;
    BOOL Merged;
    HRESULT hr;

    for (Index = 0; Index < 3; Index++)
        Samples[Index] = CreateTestSample(Index * 400000, 400000, Index + 1, 8 * (Index + 1));
    Original = Samples[0]->lpVtbl;
    Failing = *Original;
    Failing.SetSampleDuration = FailSetSampleDuration;

    /* First a sample that was never combined, then one of two parts */
    for (Round = 1; Round <= 2; Round++)
    {
        Samples[0]->lpVtbl = &Failing;
        Merged = TRUE;
        hr = pMFCombineSamples(Samples[0], Samples[Round], 1000, &Merged);
        Samples[0]->lpVtbl = (IMFSampleVtbl *)Original;
        ok(hr == E_ABORT && Merged == FALSE, "round %lu: 0x%lx, %d\n", Round, hr, Merged);
        Count = 0;
        IMFSample_GetBufferCount(Samples[0], &Count);
        ok(Count == Round, "round %lu: %lu buffers\n", Round, Count);

        Count = 0;
        hr = pMFSplitSample(Samples[0], Output, ARRAYSIZE(Output), &Count);
        ok(hr == S_OK && Count == Round, "round %lu: split: 0x%lx, %lu\n", Round, hr, Count);
        for (Index = 0; SUCCEEDED(hr) && Index < Count; Index++)
        {
            CheckSample(Output[Index], Index * 400000, 400000, Index + 1, 8 * (Index + 1));
            IMFSample_Release(Output[Index]);
        }

        if (Round == 1)
        {
            hr = pMFCombineSamples(Samples[0], Samples[1], 1000, &Merged);
            ok(hr == S_OK && Merged == TRUE, "combine: 0x%lx, %d\n", hr, Merged);
        }
    }

    ok(IMFSample_Release(Samples[0]) == 0, "the combined sample is still referenced\n");
    ok(IMFSample_Release(Samples[1]) == 0, "an added sample is still referenced\n");
    ok(IMFSample_Release(Samples[2]) == 0, "a refused sample is still referenced\n");
}

static void
TestAttributes(void)
{
    IMFMuxStreamAttributesManager *Manager = NULL;
    IMFAttributes *Streams[2], *Mux = NULL, *Stream = NULL;
    IMFCollection *Collection;
    UINT32 Value = 0;
    DWORD Index, Count = 0;
    HRESULT hr;

    hr = pMFCreateMuxStreamAttributes(NULL, &Mux);
    ok(hr == E_INVALIDARG, "no collection: 0x%lx\n", hr);

    MFCreateCollection(&Collection);
    for (Index = 0; Index < 2; Index++)
    {
        MFCreateAttributes(&Streams[Index], 1);
        IMFAttributes_SetUINT32(Streams[Index], &MF_MT_SAMPLE_SIZE, Index + 10);
        IMFCollection_AddElement(Collection, (IUnknown *)Streams[Index]);
    }
    hr = pMFCreateMuxStreamAttributes(Collection, &Mux);
    ok(hr == S_OK, "MFCreateMuxStreamAttributes: 0x%lx\n", hr);
    if (SUCCEEDED(hr))
    {
        hr = IMFAttributes_GetUnknown(Mux, &MF_DEVICESTREAM_MULTIPLEXED_MANAGER, &IID_IMFMuxStreamAttributesManager,
                                      (void **)&Manager);
        ok(hr == S_OK, "manager: 0x%lx\n", hr);
        if (SUCCEEDED(hr))
        {
            hr = IMFMuxStreamAttributesManager_GetStreamCount(Manager, &Count);
            ok(hr == S_OK && Count == 2, "stream count: 0x%lx, %lu\n", hr, Count);
            hr = IMFMuxStreamAttributesManager_GetAttributes(Manager, 1, &Stream);
            ok(hr == S_OK && Stream, "stream 1: 0x%lx\n", hr);
            if (Stream)
            {
                IMFAttributes_GetUINT32(Stream, &MF_MT_SAMPLE_SIZE, &Value);
                ok(Value == 11, "value %u\n", Value);
                IMFAttributes_Release(Stream);
            }
            hr = IMFMuxStreamAttributesManager_GetAttributes(Manager, 2, &Stream);
            ok(hr == MF_E_INVALIDSTREAMNUMBER, "stream 2: 0x%lx\n", hr);
            IMFMuxStreamAttributesManager_Release(Manager);
        }
        IMFAttributes_Release(Mux);
    }
    IMFCollection_Release(Collection);
    IMFAttributes_Release(Streams[0]);
    IMFAttributes_Release(Streams[1]);
}

static void
TestMediaTypes(void)
{
    IMFMuxStreamMediaTypeManager *Manager = NULL;
    IMFMediaType *Streams[3], *Mux = NULL, *Stream = NULL;
    IMFCollection *Collection;
    ULONGLONG Mask = 0;
    DWORD Index, Count;
    HRESULT hr;
    GUID Major;

    hr = pMFCreateMuxStreamMediaType(NULL, &Mux);
    ok(hr == E_INVALIDARG, "no collection: 0x%lx\n", hr);

    MFCreateCollection(&Collection);
    for (Index = 0; Index < 3; Index++)
    {
        MFCreateMediaType(&Streams[Index]);
        IMFMediaType_SetGUID(Streams[Index], &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
        IMFCollection_AddElement(Collection, (IUnknown *)Streams[Index]);
    }
    hr = pMFCreateMuxStreamMediaType(Collection, &Mux);
    ok(hr == S_OK, "MFCreateMuxStreamMediaType: 0x%lx\n", hr);
    if (SUCCEEDED(hr))
    {
        ZeroMemory(&Major, sizeof(Major));
        IMFMediaType_GetGUID(Mux, &MF_MT_MAJOR_TYPE, &Major);
        ok(IsEqualGUID(&Major, &MFMediaType_MultiplexedFrames), "major type %s\n", wine_dbgstr_guid(&Major));
        hr = IMFMediaType_GetUnknown(Mux, &MF_MEDIATYPE_MULTIPLEXED_MANAGER, &IID_IMFMuxStreamMediaTypeManager,
                                     (void **)&Manager);
        ok(hr == S_OK, "manager: 0x%lx\n", hr);
    }
    if (Manager)
    {
        hr = IMFMuxStreamMediaTypeManager_GetStreamCount(Manager, &Count);
        ok(hr == S_OK && Count == 3, "stream count: 0x%lx, %lu\n", hr, Count);
        hr = IMFMuxStreamMediaTypeManager_GetMediaType(Manager, 0, &Stream);
        ok(hr == S_OK && Stream, "stream 0: 0x%lx\n", hr);
        if (Stream)
            IMFMediaType_Release(Stream);

        IMFMuxStreamMediaTypeManager_RemoveStreamConfiguration(Manager, 7);
        ok(IMFMuxStreamMediaTypeManager_AddStreamConfiguration(Manager, 6) == S_OK, "configuration 6\n");
        ok(IMFMuxStreamMediaTypeManager_AddStreamConfiguration(Manager, 1) == S_OK, "configuration 1\n");
        ok(IMFMuxStreamMediaTypeManager_AddStreamConfiguration(Manager, 3) == S_OK, "configuration 3\n");
        ok(IMFMuxStreamMediaTypeManager_AddStreamConfiguration(Manager, 3) == S_FALSE, "configuration 3 again\n");
        hr = IMFMuxStreamMediaTypeManager_AddStreamConfiguration(Manager, 8);
        ok(hr == MF_E_INVALIDREQUEST, "configuration of a missing stream: 0x%lx\n", hr);
        hr = IMFMuxStreamMediaTypeManager_GetStreamConfigurationCount(Manager, &Count);
        ok(hr == S_OK && Count == 3, "configuration count: 0x%lx, %lu\n", hr, Count);
        hr = IMFMuxStreamMediaTypeManager_GetStreamConfiguration(Manager, 0, &Mask);
        ok(hr == S_OK && Mask == 1, "configuration 0: 0x%lx, %I64u\n", hr, Mask);
        hr = IMFMuxStreamMediaTypeManager_GetStreamConfiguration(Manager, 2, &Mask);
        ok(hr == S_OK && Mask == 6, "configuration 2: 0x%lx, %I64u\n", hr, Mask);
        hr = IMFMuxStreamMediaTypeManager_GetStreamConfiguration(Manager, 3, &Mask);
        ok(hr == MF_E_INVALIDINDEX, "configuration 3: 0x%lx\n", hr);
        ok(IMFMuxStreamMediaTypeManager_RemoveStreamConfiguration(Manager, 3) == S_OK, "remove\n");
        ok(IMFMuxStreamMediaTypeManager_RemoveStreamConfiguration(Manager, 3) == S_FALSE, "remove again\n");
        hr = IMFMuxStreamMediaTypeManager_GetStreamConfiguration(Manager, 1, &Mask);
        ok(hr == S_OK && Mask == 6, "configuration 1 after the removal: 0x%lx, %I64u\n", hr, Mask);
        IMFMuxStreamMediaTypeManager_Release(Manager);
    }
    if (Mux)
        IMFMediaType_Release(Mux);
    IMFCollection_Release(Collection);
    for (Index = 0; Index < 3; Index++)
        IMFMediaType_Release(Streams[Index]);
}

static void
TestSamples(void)
{
    IMFMuxStreamSampleManager *Manager = NULL;
    IMFSample *Streams[2], *Mux = NULL, *Stream = NULL;
    IMFCollection *Collection;
    ULONGLONG Mask;
    DWORD Count = 0;
    HRESULT hr;

    hr = pMFCreateMuxStreamSample(NULL, &Mux);
    ok(hr == E_INVALIDARG, "no collection: 0x%lx\n", hr);

    MFCreateCollection(&Collection);
    Streams[0] = CreateTestSample(0, 10, 1, 4);
    Streams[1] = CreateTestSample(0, 10, 2, 4);
    IMFCollection_AddElement(Collection, (IUnknown *)Streams[0]);
    IMFCollection_AddElement(Collection, (IUnknown *)Streams[1]);
    hr = pMFCreateMuxStreamSample(Collection, &Mux);
    ok(hr == S_OK, "MFCreateMuxStreamSample: 0x%lx\n", hr);
    if (SUCCEEDED(hr))
    {
        hr = IMFSample_GetUnknown(Mux, &MFSampleExtension_MULTIPLEXED_MANAGER, &IID_IMFMuxStreamSampleManager,
                                  (void **)&Manager);
        ok(hr == S_OK, "manager: 0x%lx\n", hr);
    }
    if (Manager)
    {
        hr = IMFMuxStreamSampleManager_GetStreamCount(Manager, &Count);
        ok(hr == S_OK && Count == 2, "stream count: 0x%lx, %lu\n", hr, Count);
        Mask = IMFMuxStreamSampleManager_GetStreamConfiguration(Manager);
        ok(Mask == 3, "configuration %I64u\n", Mask);
        hr = IMFMuxStreamSampleManager_GetSample(Manager, 1, &Stream);
        ok(hr == S_OK && Stream, "stream 1: 0x%lx\n", hr);
        if (Stream)
        {
            CheckSample(Stream, 0, 10, 2, 4);
            IMFSample_Release(Stream);
        }
        hr = IMFMuxStreamSampleManager_GetSample(Manager, 2, &Stream);
        ok(hr == MF_E_INVALIDSTREAMNUMBER, "stream 2: 0x%lx\n", hr);
        IMFMuxStreamSampleManager_Release(Manager);
    }
    if (Mux)
        IMFSample_Release(Mux);
    IMFCollection_Release(Collection);
    IMFSample_Release(Streams[0]);
    IMFSample_Release(Streams[1]);
}

START_TEST(MuxStream)
{
    HMODULE Module = GetModuleHandleW(L"mfplat.dll");

    pMFCreateMuxStreamAttributes = (void *)GetProcAddress(Module, "MFCreateMuxStreamAttributes");
    pMFCreateMuxStreamMediaType = (void *)GetProcAddress(Module, "MFCreateMuxStreamMediaType");
    pMFCreateMuxStreamSample = (void *)GetProcAddress(Module, "MFCreateMuxStreamSample");
    pMFCombineSamples = (void *)GetProcAddress(Module, "MFCombineSamples");
    pMFSplitSample = (void *)GetProcAddress(Module, "MFSplitSample");
    ok(MFStartup(MF_VERSION, MFSTARTUP_FULL) == S_OK, "MFStartup failed\n");

    ok(pMFCombineSamples && pMFSplitSample, "no functions for combined samples\n");
    if (pMFCombineSamples && pMFSplitSample)
    {
        TestCombine();
        TestCombineFailure();
    }
    ok(pMFCreateMuxStreamAttributes && pMFCreateMuxStreamMediaType && pMFCreateMuxStreamSample,
       "no functions for multiplexed streams\n");
    if (pMFCreateMuxStreamAttributes && pMFCreateMuxStreamMediaType && pMFCreateMuxStreamSample)
    {
        TestAttributes();
        TestMediaTypes();
        TestSamples();
    }

    MFShutdown();
}
