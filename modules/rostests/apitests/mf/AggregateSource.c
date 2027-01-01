/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Media source made of several sources: streams, events and data
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <stdio.h>

#include "private_folder.h"

#define SOUND_RATE 48000
#define LONG_FRAMES (SOUND_RATE * 2)
#define SHORT_FRAMES SOUND_RATE
#define LONG_LEVEL 5000
#define SHORT_LEVEL 2000
#define SECOND 10000000ULL
#define WAIT_LIMIT 30000

static HRESULT (WINAPI *pCreateAggregateSource)(IMFCollection *, IMFMediaSource **);

typedef struct
{
    IMFAsyncCallback IMFAsyncCallback_iface;
    IMFMediaEventGenerator *Generator;
    IMFMediaEvent *Event;
    HRESULT Result;
    HANDLE Done;
} WAITER;

static HRESULT WINAPI
WaiterQueryInterface(IMFAsyncCallback *This, REFIID Iid, void **Object)
{
    *Object = NULL;
    if (!IsEqualIID(Iid, &IID_IUnknown) && !IsEqualIID(Iid, &IID_IMFAsyncCallback))
        return E_NOINTERFACE;
    *Object = This;
    return S_OK;
}

static ULONG WINAPI
WaiterReference(IMFAsyncCallback *This)
{
    return 2;
}

static HRESULT WINAPI
WaiterGetParameters(IMFAsyncCallback *This, DWORD *Flags, DWORD *Queue)
{
    return E_NOTIMPL;
}

static HRESULT WINAPI
WaiterInvoke(IMFAsyncCallback *This, IMFAsyncResult *Result)
{
    WAITER *Waiter = CONTAINING_RECORD(This, WAITER, IMFAsyncCallback_iface);

    Waiter->Event = NULL;
    Waiter->Result = IMFMediaEventGenerator_EndGetEvent(Waiter->Generator, Result, &Waiter->Event);
    SetEvent(Waiter->Done);
    return S_OK;
}

static IMFAsyncCallbackVtbl WaiterVtbl =
{
    WaiterQueryInterface, WaiterReference, WaiterReference, WaiterGetParameters, WaiterInvoke
};

static WAITER Waiter = { { &WaiterVtbl } };

/* The next event, which the caller releases. */
static IMFMediaEvent *
NextEvent(IMFMediaEventGenerator *Generator, MediaEventType *Type)
{
    HRESULT hr, Status = S_OK;

    *Type = MEUnknown;
    Waiter.Generator = Generator;
    hr = IMFMediaEventGenerator_BeginGetEvent(Generator, &Waiter.IMFAsyncCallback_iface, NULL);
    ok(hr == S_OK, "BeginGetEvent returned %#lx\n", hr);
    if (FAILED(hr))
        return NULL;
    if (WaitForSingleObject(Waiter.Done, WAIT_LIMIT) != WAIT_OBJECT_0)
    {
        ok(FALSE, "no event in time\n");
        return NULL;
    }
    ok(Waiter.Result == S_OK, "EndGetEvent returned %#lx\n", Waiter.Result);
    if (FAILED(Waiter.Result))
        return NULL;
    IMFMediaEvent_GetType(Waiter.Event, Type);
    IMFMediaEvent_GetStatus(Waiter.Event, &Status);
    ok(Status == S_OK, "event %lu has the status %#lx\n", *Type, Status);
    return Waiter.Event;
}

static BOOL
WriteWave(const WCHAR *Path, DWORD Frames, SHORT Level)
{
    static SHORT Sound[SOUND_RATE * 2][2];
    struct
    {
        char Riff[4];
        DWORD RiffSize;
        char Wave[8];
        DWORD FormatSize;
        PCMWAVEFORMAT Format;
        char Data[4];
        DWORD DataSize;
    } Header = { "RIFF", sizeof(Header) - 8 + Frames * 4, "WAVEfmt ", sizeof(PCMWAVEFORMAT),
                 { { WAVE_FORMAT_PCM, 2, SOUND_RATE, SOUND_RATE * 4, 4 }, 16 }, "data", Frames * 4 };
    DWORD Written, i;
    HANDLE File;
    BOOL Success;

    memcpy(Header.Riff, "RIFF", 4);
    memcpy(Header.Data, "data", 4);
    /* A square wave of 480 Hz has the same level everywhere. */
    for (i = 0; i < Frames; i++)
        Sound[i][0] = Sound[i][1] = i / 50 % 2 ? Level : -Level;
    File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    ok(File != INVALID_HANDLE_VALUE, "the sound file was not created, error %lu\n", GetLastError());
    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    Success = WriteFile(File, &Header, sizeof(Header), &Written, NULL) && WriteFile(File, Sound, Frames * 4, &Written, NULL);
    ok(Success, "the sound file was not written, error %lu\n", GetLastError());
    CloseHandle(File);
    return Success;
}

static IMFMediaSource *
OpenSource(const WCHAR *Path)
{
    IMFSourceResolver *Resolver;
    IMFMediaSource *Source = NULL;
    MF_OBJECT_TYPE Type;
    IUnknown *Object;
    HRESULT hr;

    hr = MFCreateSourceResolver(&Resolver);
    ok(hr == S_OK, "MFCreateSourceResolver returned %#lx\n", hr);
    if (FAILED(hr))
        return NULL;
    hr = IMFSourceResolver_CreateObjectFromURL(Resolver, Path, MF_RESOLUTION_MEDIASOURCE, NULL, &Type, &Object);
    ok(hr == S_OK, "CreateObjectFromURL returned %#lx\n", hr);
    if (SUCCEEDED(hr))
    {
        hr = IUnknown_QueryInterface(Object, &IID_IMFMediaSource, (void **)&Source);
        ok(hr == S_OK, "no media source: %#lx\n", hr);
        IUnknown_Release(Object);
    }
    IMFSourceResolver_Release(Resolver);
    return Source;
}

/* Releases the sources. */
static IMFMediaSource *
AggregateSources(IMFMediaSource *Sources[2])
{
    IMFMediaSource *Aggregate = NULL;
    IMFCollection *Collection;
    HRESULT hr;
    UINT i;

    MFCreateCollection(&Collection);
    for (i = 0; i < 2; i++)
    {
        if (Sources[i])
        {
            IMFCollection_AddElement(Collection, (IUnknown *)Sources[i]);
            IMFMediaSource_Release(Sources[i]);
        }
    }
    hr = pCreateAggregateSource(Collection, &Aggregate);
    ok(hr == S_OK && Aggregate, "MFCreateAggregateSource returned %#lx\n", hr);
    IMFCollection_Release(Collection);
    return Aggregate;
}

static IMFMediaSource *
CreateAggregate(const WCHAR *First, const WCHAR *Second)
{
    IMFMediaSource *Sources[2] = { OpenSource(First), OpenSource(Second) };

    return AggregateSources(Sources);
}

static void
Test_Arguments(void)
{
    IMFMediaSource *Source = (IMFMediaSource *)0xdead;
    IMFCollection *Collection;
    HRESULT hr;

    MFCreateCollection(&Collection);
    hr = pCreateAggregateSource(Collection, &Source);
    ok(hr == E_INVALIDARG, "an empty collection: %#lx\n", hr);
    IMFCollection_AddElement(Collection, (IUnknown *)Collection);
    hr = pCreateAggregateSource(Collection, &Source);
    ok(FAILED(hr), "a collection as a source: %#lx\n", hr);
    /* The collection contains itself. */
    IMFCollection_RemoveAllElements(Collection);
    IMFCollection_Release(Collection);
}

static void
Test_Events(const WCHAR *First, const WCHAR *Second)
{
    IMFMediaSource *Source = CreateAggregate(First, Second), *Owner;
    IMFMediaEventGenerator *Generator = (IMFMediaEventGenerator *)Source;
    IMFPresentationDescriptor *Presentation;
    IMFStreamDescriptor *Descriptor;
    IMFMediaStream *Stream;
    PROPVARIANT Start = { VT_EMPTY }, Value;
    DWORD Count = 0, Id, Ids[2] = { 0 }, i, New = 0, Seen = 0;
    UINT64 Duration = 0;
    MediaEventType Type;
    IMFMediaEvent *Event;
    BOOL Selected;
    HRESULT hr;

    if (!Source)
        return;
    hr = IMFMediaSource_CreatePresentationDescriptor(Source, &Presentation);
    ok(hr == S_OK, "CreatePresentationDescriptor returned %#lx\n", hr);
    if (FAILED(hr))
        goto Exit;
    IMFPresentationDescriptor_GetStreamDescriptorCount(Presentation, &Count);
    ok(Count == 2, "%lu streams\n", Count);
    hr = IMFPresentationDescriptor_GetUINT64(Presentation, &MF_PD_DURATION, &Duration);
    ok(hr == S_OK && Duration > 2 * SECOND - SECOND / 10 && Duration < 2 * SECOND + SECOND / 10,
       "the duration is %lu ms, %#lx\n", (ULONG)(Duration / 10000), hr);
    for (i = 0; i < min(Count, 2); i++)
    {
        IMFPresentationDescriptor_GetStreamDescriptorByIndex(Presentation, i, &Selected, &Descriptor);
        IMFStreamDescriptor_GetStreamIdentifier(Descriptor, &Ids[i]);
        IMFStreamDescriptor_Release(Descriptor);
        ok(Selected, "stream %lu is not selected\n", i);
    }
    ok(Ids[0] != Ids[1], "both streams have the identifier %lu\n", Ids[0]);

    hr = IMFMediaSource_Pause(Source);
    ok(hr == MF_E_INVALID_STATE_TRANSITION, "Pause of a stopped source returned %#lx\n", hr);
    hr = IMFMediaSource_Start(Source, Presentation, &GUID_NULL, &Start);
    ok(hr == S_OK, "Start returned %#lx\n", hr);
    do
    {
        if (!(Event = NextEvent(Generator, &Type)))
            break;
        if (Type == MENewStream)
        {
            New++;
            IMFMediaEvent_GetValue(Event, &Value);
            hr = IUnknown_QueryInterface(V_UNKNOWN(&Value), &IID_IMFMediaStream, (void **)&Stream);
            ok(hr == S_OK, "no stream in the event: %#lx\n", hr);
            if (SUCCEEDED(hr))
            {
                hr = IMFMediaStream_GetMediaSource(Stream, &Owner);
                ok(hr == S_OK && Owner == Source, "the stream belongs to %p, %#lx\n", Owner, hr);
                if (SUCCEEDED(hr))
                    IMFMediaSource_Release(Owner);
                hr = IMFMediaStream_GetStreamDescriptor(Stream, &Descriptor);
                ok(hr == S_OK, "GetStreamDescriptor returned %#lx\n", hr);
                if (SUCCEEDED(hr))
                {
                    IMFStreamDescriptor_GetStreamIdentifier(Descriptor, &Id);
                    Seen |= Id == Ids[0] ? 1 : Id == Ids[1] ? 2 : 4;
                    IMFStreamDescriptor_Release(Descriptor);
                }
                IMFMediaStream_Release(Stream);
            }
            PropVariantClear(&Value);
        }
        IMFMediaEvent_Release(Event);
    } while (Type != MESourceStarted);
    ok(New == 2 && Seen == 3, "%lu new streams, mask %#lx\n", New, Seen);

    hr = IMFMediaSource_Pause(Source);
    ok(hr == S_OK, "Pause returned %#lx\n", hr);
    if ((Event = NextEvent(Generator, &Type)))
        IMFMediaEvent_Release(Event);
    ok(Type == MESourcePaused, "event %lu after Pause\n", Type);
    hr = IMFMediaSource_Stop(Source);
    ok(hr == S_OK, "Stop returned %#lx\n", hr);
    if ((Event = NextEvent(Generator, &Type)))
        IMFMediaEvent_Release(Event);
    ok(Type == MESourceStopped, "event %lu after Stop\n", Type);

    /* Only the second stream: one updated or new stream, then one start event. */
    IMFPresentationDescriptor_DeselectStream(Presentation, 0);
    hr = IMFMediaSource_Start(Source, Presentation, &GUID_NULL, &Start);
    ok(hr == S_OK, "Start returned %#lx\n", hr);
    for (i = 0; i < 2; i++)
    {
        if ((Event = NextEvent(Generator, &Type)))
            IMFMediaEvent_Release(Event);
        if (!i)
            ok(Type == MEUpdatedStream || Type == MENewStream, "event %lu comes first\n", Type);
        else
            ok(Type == MESourceStarted, "event %lu after one stream\n", Type);
    }
    IMFPresentationDescriptor_Release(Presentation);
Exit:
    hr = IMFMediaSource_Shutdown(Source);
    ok(hr == S_OK, "Shutdown returned %#lx\n", hr);
    hr = IMFMediaSource_Stop(Source);
    ok(hr == MF_E_SHUTDOWN, "Stop after Shutdown returned %#lx\n", hr);
    IMFMediaSource_Release(Source);
}

static const IMFMediaSourceVtbl *SourceVtbl;
static LONG Pauses, Stops;

static HRESULT WINAPI
CountPause(IMFMediaSource *This)
{
    InterlockedIncrement(&Pauses);
    return SourceVtbl->Pause(This);
}

static HRESULT WINAPI
FailPause(IMFMediaSource *This)
{
    InterlockedIncrement(&Pauses);
    return E_ABORT;
}

static HRESULT WINAPI
CountStop(IMFMediaSource *This)
{
    InterlockedIncrement(&Stops);
    return SourceVtbl->Stop(This);
}

/* Starts the source, checks that it delivers a sample of every stream, and leaves it started. */
static BOOL
PlaySource(IMFMediaSource *Source, IMFPresentationDescriptor *Presentation)
{
    IMFMediaStream *Streams[2] = { NULL };
    PROPVARIANT Start = { VT_EMPTY }, Value;
    MediaEventType Type;
    IMFMediaEvent *Event;
    DWORD Count = 0, i;
    BOOL Success;
    HRESULT hr;

    hr = IMFMediaSource_Start(Source, Presentation, &GUID_NULL, &Start);
    ok(hr == S_OK, "Start returned %#lx\n", hr);
    if (FAILED(hr))
        return FALSE;
    do
    {
        if (!(Event = NextEvent((IMFMediaEventGenerator *)Source, &Type)))
            break;
        if ((Type == MENewStream || Type == MEUpdatedStream) && Count < 2)
        {
            IMFMediaEvent_GetValue(Event, &Value);
            if (SUCCEEDED(IUnknown_QueryInterface(V_UNKNOWN(&Value), &IID_IMFMediaStream, (void **)&Streams[Count])))
                Count++;
            PropVariantClear(&Value);
        }
        ok(Type == MENewStream || Type == MEUpdatedStream || Type == MESourceStarted, "event %lu during the start\n", Type);
        IMFMediaEvent_Release(Event);
    } while (Type != MESourceStarted);
    ok(Type == MESourceStarted && Count == 2, "%lu streams started\n", Count);
    Success = Type == MESourceStarted && Count == 2;
    for (i = 0; i < Count; i++)
    {
        hr = IMFMediaStream_RequestSample(Streams[i], NULL);
        ok(hr == S_OK, "RequestSample returned %#lx for stream %lu\n", hr, i);
        Type = MEUnknown;
        while (SUCCEEDED(hr) && Type != MEMediaSample && (Event = NextEvent((IMFMediaEventGenerator *)Streams[i], &Type)))
            IMFMediaEvent_Release(Event);
        ok(Type == MEMediaSample, "stream %lu has no sample\n", i);
        Success = Success && Type == MEMediaSample;
        IMFMediaStream_Release(Streams[i]);
    }
    return Success;
}

/* The first source is paused already when the second one refuses: both must be stopped, and play again. */
static void
Test_PauseFailure(const WCHAR *First, const WCHAR *Second)
{
    IMFMediaSource *Sources[2] = { OpenSource(First), OpenSource(Second) }, *Source;
    IMFPresentationDescriptor *Presentation;
    IMFMediaSourceVtbl Counting, Failing;
    IMFMediaEvent *Event;
    MediaEventType Type;
    HRESULT hr;

    if (Sources[0] && Sources[1])
    {
        SourceVtbl = Sources[0]->lpVtbl;
        ok(Sources[1]->lpVtbl == SourceVtbl, "the sources are of two kinds\n");
        Counting = Failing = *SourceVtbl;
        Counting.Pause = CountPause;
        Counting.Stop = Failing.Stop = CountStop;
        Failing.Pause = FailPause;
        Sources[0]->lpVtbl = &Counting;
        Sources[1]->lpVtbl = &Failing;
    }
    else
    {
        SourceVtbl = NULL;
    }
    Source = AggregateSources(Sources);
    if (!Source)
        return;
    hr = IMFMediaSource_CreatePresentationDescriptor(Source, &Presentation);
    ok(hr == S_OK, "CreatePresentationDescriptor returned %#lx\n", hr);
    if (SUCCEEDED(hr))
    {
        if (SourceVtbl && PlaySource(Source, Presentation))
        {
            Pauses = Stops = 0;
            hr = IMFMediaSource_Pause(Source);
            ok(hr == E_ABORT, "Pause returned %#lx\n", hr);
            ok(Pauses == 2, "%ld sources were asked to pause\n", Pauses);
            ok(Stops == 2, "%ld sources were stopped\n", Stops);
            hr = IMFMediaSource_Pause(Source);
            ok(hr == MF_E_INVALID_STATE_TRANSITION, "Pause of the stopped source returned %#lx\n", hr);

            /* Counting stays: it is the vtable that works */
            Sources[1]->lpVtbl = &Counting;
            if (PlaySource(Source, Presentation))
            {
                hr = IMFMediaSource_Pause(Source);
                ok(hr == S_OK, "Pause returned %#lx\n", hr);
                if ((Event = NextEvent((IMFMediaEventGenerator *)Source, &Type)))
                    IMFMediaEvent_Release(Event);
                ok(Type == MESourcePaused, "event %lu after Pause\n", Type);
            }
        }
        IMFPresentationDescriptor_Release(Presentation);
    }
    IMFMediaSource_Shutdown(Source);
    if (SourceVtbl)
        Sources[0]->lpVtbl = Sources[1]->lpVtbl = (IMFMediaSourceVtbl *)SourceVtbl;
    IMFMediaSource_Release(Source);
}

static void
Test_Data(const WCHAR *First, const WCHAR *Second)
{
    static const DWORD Frames[] = { LONG_FRAMES, SHORT_FRAMES }, Levels[] = { LONG_LEVEL, SHORT_LEVEL };
    IMFMediaSource *Source = CreateAggregate(First, Second);
    ULONGLONG Bytes[2] = { 0 }, Level[2] = { 0 };
    DWORD Flags, Stream, Size, i, Ended = 0;
    IMFSourceReader *Reader;
    IMFMediaBuffer *Buffer;
    IMFSample *Sample;
    BYTE *Data;
    HRESULT hr;

    if (!Source)
        return;
    hr = MFCreateSourceReaderFromMediaSource(Source, NULL, &Reader);
    ok(hr == S_OK, "MFCreateSourceReaderFromMediaSource returned %#lx\n", hr);
    if (SUCCEEDED(hr))
    {
        IMFSourceReader_SetStreamSelection(Reader, MF_SOURCE_READER_ALL_STREAMS, TRUE);
        while (Ended != 3)
        {
            Sample = NULL;
            Flags = 0;
            hr = IMFSourceReader_ReadSample(Reader, MF_SOURCE_READER_ANY_STREAM, 0, &Stream, &Flags, NULL, &Sample);
            ok(hr == S_OK && Stream < 2, "ReadSample returned %#lx for stream %lu\n", hr, Stream);
            if (FAILED(hr) || Stream > 1)
                break;
            if (Sample)
            {
                IMFSample_ConvertToContiguousBuffer(Sample, &Buffer);
                IMFMediaBuffer_Lock(Buffer, &Data, NULL, &Size);
                for (i = 0; i < Size / 2; i++)
                    Level[Stream] += abs(((SHORT *)Data)[i]);
                Bytes[Stream] += Size;
                IMFMediaBuffer_Unlock(Buffer);
                IMFMediaBuffer_Release(Buffer);
                IMFSample_Release(Sample);
            }
            if (Flags & MF_SOURCE_READERF_ENDOFSTREAM)
                Ended |= 1 << Stream;
            if (Flags & MF_SOURCE_READERF_ERROR)
                break;
        }
        ok(Ended == 3, "ended streams %#lx\n", Ended);
        for (i = 0; i < 2; i++)
        {
            ok(Bytes[i] == Frames[i] * 4, "stream %lu has %lu bytes\n", i, (ULONG)Bytes[i]);
            if (Bytes[i])
                ok(Level[i] / (Bytes[i] / 2) == Levels[i], "stream %lu has the level %lu\n", i, (ULONG)(Level[i] / (Bytes[i] / 2)));
        }
        IMFSourceReader_Release(Reader);
    }
    IMFMediaSource_Shutdown(Source);
    IMFMediaSource_Release(Source);
}

START_TEST(AggregateSource)
{
    WCHAR Folder[MAX_PATH], First[MAX_PATH], Second[MAX_PATH];
    BOOL HaveFolder;
    HRESULT hr;

    pCreateAggregateSource = (void *)GetProcAddress(GetModuleHandleW(L"mf.dll"), "MFCreateAggregateSource");
    ok(pCreateAggregateSource != NULL, "MFCreateAggregateSource is missing\n");
    if (!pCreateAggregateSource)
        return;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
    ok(hr == S_OK, "MFStartup returned %#lx\n", hr);
    Waiter.Done = CreateEventW(NULL, FALSE, FALSE, NULL);
    Test_Arguments();
    HaveFolder = CreatePrivateFolder(Folder, ARRAYSIZE(Folder));
    if (HaveFolder)
    {
        _snwprintf(First, ARRAYSIZE(First), L"%ls\\first.wav", Folder);
        _snwprintf(Second, ARRAYSIZE(Second), L"%ls\\second.wav", Folder);
    }
    if (HaveFolder && WriteWave(First, LONG_FRAMES, LONG_LEVEL) && WriteWave(Second, SHORT_FRAMES, SHORT_LEVEL))
    {
        Test_Events(First, Second);
        Test_PauseFailure(First, Second);
        Test_Data(First, Second);
    }
    CloseHandle(Waiter.Done);
    MFShutdown();
    if (HaveFolder)
    {
        DeleteFileW(First);
        DeleteFileW(Second);
        ok(RemoveDirectoryW(Folder), "the folder of the test stays, error %lu\n", GetLastError());
    }
    CoUninitialize();
}
