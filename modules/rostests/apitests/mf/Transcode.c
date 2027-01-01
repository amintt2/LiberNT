/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Transcode profiles, the transcode sink and encoding a sound file with the media session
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
#define SOUND_FRAMES (SOUND_RATE * 2)
#define WAIT_LIMIT 60000

static HRESULT (WINAPI *pCreateProfile)(IMFTranscodeProfile **);
static HRESULT (WINAPI *pCreateSinkActivate)(IMFActivate **);
static HRESULT (WINAPI *pCreateTopology)(IMFMediaSource *, LPCWSTR, IMFTranscodeProfile *, IMFTopology **);
static HRESULT (WINAPI *pCreateTopologyFromByteStream)(IMFMediaSource *, IMFByteStream *, IMFTranscodeProfile *, IMFTopology **);

typedef struct
{
    IMFAsyncCallback IMFAsyncCallback_iface;
    IMFMediaSession *Session;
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
    Waiter->Result = IMFMediaSession_EndGetEvent(Waiter->Session, Result, &Waiter->Event);
    SetEvent(Waiter->Done);
    return S_OK;
}

static IMFAsyncCallbackVtbl WaiterVtbl =
{
    WaiterQueryInterface, WaiterReference, WaiterReference, WaiterGetParameters, WaiterInvoke
};

static WAITER Waiter = { { &WaiterVtbl } };

/* Reads events until the wanted one or one with an error arrives. */
static BOOL
WaitForSession(MediaEventType Wanted)
{
    MediaEventType Type;
    HRESULT hr, Status;

    for (;;)
    {
        hr = IMFMediaSession_BeginGetEvent(Waiter.Session, &Waiter.IMFAsyncCallback_iface, NULL);
        ok(hr == S_OK, "BeginGetEvent returned %#lx\n", hr);
        if (FAILED(hr))
            return FALSE;
        if (WaitForSingleObject(Waiter.Done, WAIT_LIMIT) != WAIT_OBJECT_0)
        {
            ok(FALSE, "no event %lu in time\n", Wanted);
            return FALSE;
        }
        ok(Waiter.Result == S_OK, "EndGetEvent returned %#lx\n", Waiter.Result);
        if (FAILED(Waiter.Result))
            return FALSE;
        IMFMediaEvent_GetType(Waiter.Event, &Type);
        IMFMediaEvent_GetStatus(Waiter.Event, &Status);
        IMFMediaEvent_Release(Waiter.Event);
        ok(Status == S_OK, "event %lu has the status %#lx\n", Type, Status);
        if (FAILED(Status))
            return FALSE;
        if (Type == Wanted)
            return TRUE;
    }
}

static BOOL
RunTopology(IMFTopology *Topology)
{
    PROPVARIANT Start = { VT_EMPTY };
    BOOL Success = FALSE;
    HRESULT hr;

    hr = MFCreateMediaSession(NULL, &Waiter.Session);
    ok(hr == S_OK, "MFCreateMediaSession returned %#lx\n", hr);
    if (FAILED(hr))
        return FALSE;
    hr = IMFMediaSession_SetTopology(Waiter.Session, 0, Topology);
    ok(hr == S_OK, "SetTopology returned %#lx\n", hr);
    if (SUCCEEDED(hr) && WaitForSession(MESessionTopologySet))
    {
        hr = IMFMediaSession_Start(Waiter.Session, &GUID_NULL, &Start);
        ok(hr == S_OK, "Start returned %#lx\n", hr);
        Success = SUCCEEDED(hr) && WaitForSession(MESessionEnded);
    }
    hr = IMFMediaSession_Close(Waiter.Session);
    ok(hr == S_OK, "Close returned %#lx\n", hr);
    if (SUCCEEDED(hr))
        Success = WaitForSession(MESessionClosed) && Success;
    IMFMediaSession_Shutdown(Waiter.Session);
    IMFMediaSession_Release(Waiter.Session);
    return Success;
}

static BOOL
WriteWave(const WCHAR *Path)
{
    static SHORT Sound[SOUND_FRAMES][2];
    struct
    {
        char Riff[4];
        DWORD RiffSize;
        char Wave[8];
        DWORD FormatSize;
        PCMWAVEFORMAT Format;
        char Data[4];
        DWORD DataSize;
    } Header = { "RIFF", sizeof(Header) - 8 + sizeof(Sound), "WAVEfmt ", sizeof(PCMWAVEFORMAT),
                 { { WAVE_FORMAT_PCM, 2, SOUND_RATE, SOUND_RATE * 4, 4 }, 16 }, "data", sizeof(Sound) };
    DWORD Written, i;
    HANDLE File;
    BOOL Success;

    memcpy(Header.Riff, "RIFF", 4);
    memcpy(Header.Data, "data", 4);
    /* A square wave of 480 Hz has the same level everywhere. */
    for (i = 0; i < SOUND_FRAMES; i++)
        Sound[i][0] = Sound[i][1] = i / 50 % 2 ? 5000 : -5000;
    File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    ok(File != INVALID_HANDLE_VALUE, "the sound file was not created, error %lu\n", GetLastError());
    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    Success = WriteFile(File, &Header, sizeof(Header), &Written, NULL) && WriteFile(File, Sound, sizeof(Sound), &Written, NULL);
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

static IMFAttributes *
SoundAttributes(const GUID *Subtype)
{
    BOOL Pcm = IsEqualGUID(Subtype, &MFAudioFormat_PCM);
    IMFAttributes *Attributes;

    MFCreateAttributes(&Attributes, 6);
    IMFAttributes_SetGUID(Attributes, &MF_MT_SUBTYPE, Subtype);
    IMFAttributes_SetUINT32(Attributes, &MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    IMFAttributes_SetUINT32(Attributes, &MF_MT_AUDIO_SAMPLES_PER_SECOND, SOUND_RATE);
    IMFAttributes_SetUINT32(Attributes, &MF_MT_AUDIO_NUM_CHANNELS, 2);
    IMFAttributes_SetUINT32(Attributes, &MF_MT_AUDIO_BLOCK_ALIGNMENT, Pcm ? 4 : 1);
    IMFAttributes_SetUINT32(Attributes, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, Pcm ? SOUND_RATE * 4 : 24000);
    return Attributes;
}

static IMFTranscodeProfile *
CreateProfile(const GUID *Container, const GUID *Sound, BOOL NoEncoder)
{
    IMFTranscodeProfile *Profile = NULL;
    IMFAttributes *Attributes;
    HRESULT hr;

    hr = pCreateProfile(&Profile);
    ok(hr == S_OK && Profile, "MFCreateTranscodeProfile returned %#lx\n", hr);
    if (Container)
    {
        MFCreateAttributes(&Attributes, 1);
        IMFAttributes_SetGUID(Attributes, &MF_TRANSCODE_CONTAINERTYPE, Container);
        hr = IMFTranscodeProfile_SetContainerAttributes(Profile, Attributes);
        ok(hr == S_OK, "SetContainerAttributes returned %#lx\n", hr);
        IMFAttributes_Release(Attributes);
    }
    if (Sound)
    {
        Attributes = SoundAttributes(Sound);
        if (NoEncoder)
            IMFAttributes_SetUINT32(Attributes, &MF_TRANSCODE_DONOT_INSERT_ENCODER, 1);
        hr = IMFTranscodeProfile_SetAudioAttributes(Profile, Attributes);
        ok(hr == S_OK, "SetAudioAttributes returned %#lx\n", hr);
        IMFAttributes_Release(Attributes);
    }
    return Profile;
}

static void
Test_Profile(void)
{
    IMFTranscodeProfile *Profile = CreateProfile(NULL, NULL, FALSE);
    IMFAttributes *Attributes, *Current;
    UINT32 Value;
    HRESULT hr;

    Current = (IMFAttributes *)0xdead;
    hr = IMFTranscodeProfile_GetAudioAttributes(Profile, &Current);
    ok(hr == S_OK && !Current, "audio attributes of a new profile: %#lx, %p\n", hr, Current);
    Current = (IMFAttributes *)0xdead;
    hr = IMFTranscodeProfile_GetContainerAttributes(Profile, &Current);
    ok(hr == S_OK && !Current, "container attributes of a new profile: %#lx, %p\n", hr, Current);

    MFCreateAttributes(&Attributes, 1);
    IMFAttributes_SetUINT32(Attributes, &MF_MT_AVG_BITRATE, 1000);
    hr = IMFTranscodeProfile_SetVideoAttributes(Profile, Attributes);
    ok(hr == S_OK, "SetVideoAttributes returned %#lx\n", hr);
    IMFAttributes_SetUINT32(Attributes, &MF_MT_AVG_BITRATE, 2000);
    hr = IMFTranscodeProfile_GetVideoAttributes(Profile, &Current);
    ok(hr == S_OK && Current, "GetVideoAttributes returned %#lx, %p\n", hr, Current);
    if (Current)
    {
        Value = 0;
        hr = IMFAttributes_GetUINT32(Current, &MF_MT_AVG_BITRATE, &Value);
        ok(hr == S_OK && Value == 1000, "the profile has the bit rate %u, %#lx\n", Value, hr);
        IMFAttributes_Release(Current);
    }
    hr = IMFTranscodeProfile_SetVideoAttributes(Profile, Attributes);
    ok(hr == S_OK, "SetVideoAttributes returned %#lx\n", hr);
    hr = IMFTranscodeProfile_GetVideoAttributes(Profile, &Current);
    if (hr == S_OK && Current)
    {
        Value = 0;
        IMFAttributes_GetUINT32(Current, &MF_MT_AVG_BITRATE, &Value);
        ok(Value == 2000, "the bit rate was not replaced: %u\n", Value);
        IMFAttributes_Release(Current);
    }
    IMFAttributes_Release(Attributes);
    IMFTranscodeProfile_Release(Profile);
}

static void
Test_Sink(const WCHAR *Path)
{
    IMFTranscodeSinkInfoProvider *Provider;
    IMFTranscodeProfile *Profile;
    MF_TRANSCODE_SINK_INFO Info;
    IMFActivate *Activate, *Again;
    IMFMediaSink *Sink;
    GUID Major = { 0 };
    DWORD Count = 0;
    HRESULT hr;

    hr = pCreateSinkActivate(&Activate);
    ok(hr == S_OK, "MFCreateTranscodeSinkActivate returned %#lx\n", hr);
    if (FAILED(hr))
        return;
    hr = IMFActivate_QueryInterface(Activate, &IID_IMFTranscodeSinkInfoProvider, (void **)&Provider);
    ok(hr == S_OK, "no IMFTranscodeSinkInfoProvider: %#lx\n", hr);
    if (FAILED(hr))
    {
        IMFActivate_Release(Activate);
        return;
    }
    hr = IMFTranscodeSinkInfoProvider_QueryInterface(Provider, &IID_IMFActivate, (void **)&Again);
    ok(hr == S_OK && Again == Activate, "the way back gave %#lx, %p\n", hr, Again);
    if (SUCCEEDED(hr))
        IMFActivate_Release(Again);

    hr = IMFTranscodeSinkInfoProvider_GetSinkInfo(Provider, &Info);
    ok(FAILED(hr), "information without a profile: %#lx\n", hr);
    hr = IMFActivate_ActivateObject(Activate, &IID_IMFMediaSink, (void **)&Sink);
    ok(FAILED(hr), "a sink without a profile: %#lx\n", hr);

    Profile = CreateProfile(NULL, &MFAudioFormat_PCM, FALSE);
    hr = IMFTranscodeSinkInfoProvider_SetProfile(Provider, Profile);
    ok(hr == MF_E_TRANSCODE_NO_CONTAINERTYPE, "a profile without a container: %#lx\n", hr);
    IMFTranscodeProfile_Release(Profile);

    Profile = CreateProfile(&MFTranscodeContainerType_WAVE, &MFAudioFormat_PCM, FALSE);
    hr = IMFTranscodeSinkInfoProvider_SetProfile(Provider, Profile);
    ok(hr == S_OK, "SetProfile returned %#lx\n", hr);
    IMFTranscodeProfile_Release(Profile);
    memset(&Info, 0xcc, sizeof(Info));
    hr = IMFTranscodeSinkInfoProvider_GetSinkInfo(Provider, &Info);
    ok(hr == S_OK, "GetSinkInfo returned %#lx\n", hr);
    if (SUCCEEDED(hr))
    {
        ok(!Info.pVideoMediaType, "a video type %p\n", Info.pVideoMediaType);
        ok(Info.pAudioMediaType != NULL, "no audio type\n");
        if (Info.pAudioMediaType)
        {
            IMFMediaType_GetMajorType(Info.pAudioMediaType, &Major);
            ok(IsEqualGUID(&Major, &MFMediaType_Audio), "the major type is wrong\n");
            IMFMediaType_Release(Info.pAudioMediaType);
        }
    }

    hr = IMFTranscodeSinkInfoProvider_SetOutputFile(Provider, Path);
    ok(hr == S_OK, "SetOutputFile returned %#lx\n", hr);
    hr = IMFActivate_ActivateObject(Activate, &IID_IMFMediaSink, (void **)&Sink);
    ok(hr == S_OK, "ActivateObject returned %#lx\n", hr);
    if (SUCCEEDED(hr))
    {
        hr = IMFMediaSink_GetStreamSinkCount(Sink, &Count);
        ok(hr == S_OK && Count == 1, "the sink has %lu streams, %#lx\n", Count, hr);
        ok(GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES, "no output file\n");
        hr = IMFActivate_ShutdownObject(Activate);
        ok(hr == S_OK, "ShutdownObject returned %#lx\n", hr);
        hr = IMFMediaSink_GetStreamSinkCount(Sink, &Count);
        ok(hr == MF_E_SHUTDOWN, "the sink still works: %#lx\n", hr);
        IMFMediaSink_Release(Sink);
    }
    IMFTranscodeSinkInfoProvider_Release(Provider);
    ok(IMFActivate_Release(Activate) == 0, "the activation object is still referenced\n");
    ok(DeleteFileW(Path), "the output file is still open, error %lu\n", GetLastError());
}

static void
Test_Errors(IMFMediaSource *Source, const WCHAR *Path)
{
    IMFTranscodeProfile *Profile;
    IMFTopology *Topology = NULL;
    IMFAttributes *Attributes;
    HRESULT hr;

    Profile = CreateProfile(NULL, &MFAudioFormat_AAC, FALSE);
    hr = pCreateTopology(Source, Path, Profile, &Topology);
    ok(hr == MF_E_TRANSCODE_NO_CONTAINERTYPE, "no container: %#lx\n", hr);
    IMFTranscodeProfile_Release(Profile);

    Profile = CreateProfile(&MFTranscodeContainerType_MPEG4, &MFAudioFormat_AAC, FALSE);
    hr = pCreateTopology(Source, L"C:\\what?<file>.mp4", Profile, &Topology);
    ok(hr == E_INVALIDARG, "an invalid path: %#lx\n", hr);
    IMFTranscodeProfile_Release(Profile);

    Profile = CreateProfile(&MFTranscodeContainerType_MPEG4, NULL, FALSE);
    MFCreateAttributes(&Attributes, 1);
    IMFAttributes_SetGUID(Attributes, &MF_MT_SUBTYPE, &MFVideoFormat_H264);
    IMFTranscodeProfile_SetVideoAttributes(Profile, Attributes);
    IMFAttributes_Release(Attributes);
    hr = pCreateTopology(Source, Path, Profile, &Topology);
    ok(hr == MF_E_TRANSCODE_PROFILE_NO_MATCHING_STREAMS, "only video for a sound file: %#lx\n", hr);
    IMFTranscodeProfile_Release(Profile);

    /* No encoder makes this subtype. */
    Profile = CreateProfile(&MFTranscodeContainerType_MPEG4, &IID_IMFTranscodeProfile, FALSE);
    hr = pCreateTopology(Source, Path, Profile, &Topology);
    ok(hr == MF_E_TRANSCODE_NO_MATCHING_ENCODER, "an unknown format: %#lx\n", hr);
    IMFTranscodeProfile_Release(Profile);
    ok(!Topology, "a topology after an error\n");
}

static void
CheckSound(const WCHAR *Path)
{
    ULONGLONG Bytes = 0, Level = 0;
    IMFSourceReader *Reader;
    IMFMediaBuffer *Buffer;
    IMFAttributes *Attributes;
    IMFMediaType *Type;
    IMFSample *Sample;
    DWORD Flags, Size, i;
    BYTE *Data;
    HRESULT hr;

    hr = MFCreateSourceReaderFromURL(Path, NULL, &Reader);
    ok(hr == S_OK, "MFCreateSourceReaderFromURL returned %#lx\n", hr);
    if (FAILED(hr))
        return;
    MFCreateMediaType(&Type);
    Attributes = SoundAttributes(&MFAudioFormat_PCM);
    IMFAttributes_CopyAllItems(Attributes, (IMFAttributes *)Type);
    IMFAttributes_Release(Attributes);
    IMFMediaType_SetGUID(Type, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio);
    hr = IMFSourceReader_SetCurrentMediaType(Reader, MF_SOURCE_READER_FIRST_AUDIO_STREAM, NULL, Type);
    ok(hr == S_OK, "SetCurrentMediaType returned %#lx\n", hr);
    IMFMediaType_Release(Type);
    while (SUCCEEDED(hr))
    {
        Sample = NULL;
        hr = IMFSourceReader_ReadSample(Reader, MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, NULL, &Flags, NULL, &Sample);
        ok(hr == S_OK, "ReadSample returned %#lx\n", hr);
        if (Sample)
        {
            IMFSample_ConvertToContiguousBuffer(Sample, &Buffer);
            IMFMediaBuffer_Lock(Buffer, &Data, NULL, &Size);
            for (i = 0; i < Size / 2; i++)
                Level += abs(((SHORT *)Data)[i]);
            Bytes += Size;
            IMFMediaBuffer_Unlock(Buffer);
            IMFMediaBuffer_Release(Buffer);
            IMFSample_Release(Sample);
        }
        if (Flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR))
            break;
    }
    IMFSourceReader_Release(Reader);
    ok(Bytes / 4 >= SOUND_FRAMES - 2048 && Bytes / 4 <= SOUND_FRAMES + 4096, "%lu of %u sound samples were read\n",
       (ULONG)(Bytes / 4), SOUND_FRAMES);
    if (Bytes)
        ok(Level / (Bytes / 2) > 4000 && Level / (Bytes / 2) < 6000, "the sound has the level %lu\n", (ULONG)(Level / (Bytes / 2)));
}

static void
Test_Transcode(const WCHAR *Input, const WCHAR *Output, const GUID *Container, const GUID *Format, BOOL NoEncoder, BOOL ToStream)
{
    IMFTranscodeProfile *Profile = CreateProfile(Container, Format, NoEncoder);
    IMFMediaSource *Source = OpenSource(Input);
    IMFTopology *Topology = NULL;
    IMFByteStream *Stream;
    WORD Nodes = 0;
    HRESULT hr;

    if (Source)
    {
        if (ToStream)
        {
            hr = MFCreateFile(MF_ACCESSMODE_READWRITE, MF_OPENMODE_DELETE_IF_EXIST, MF_FILEFLAGS_NONE, Output, &Stream);
            ok(hr == S_OK, "MFCreateFile returned %#lx\n", hr);
            if (SUCCEEDED(hr))
            {
                hr = pCreateTopologyFromByteStream(Source, Stream, Profile, &Topology);
                IMFByteStream_Release(Stream);
            }
        }
        else
        {
            hr = pCreateTopology(Source, Output, Profile, &Topology);
        }
        ok(hr == S_OK && Topology, "the topology returned %#lx\n", hr);
        if (Topology)
        {
            IMFTopology_GetNodeCount(Topology, &Nodes);
            ok(Nodes == (NoEncoder ? 2 : 3), "the topology has %u nodes\n", Nodes);
            hr = RunTopology(Topology) ? S_OK : E_FAIL;
            IMFTopology_Release(Topology);
            /* LiberNT reads MP4 files with an optional package. Only its winedmo.dll needs that. */
            if (FAILED(hr))
                ;
            else if (IsEqualGUID(Container, &MFTranscodeContainerType_MPEG4) && GetModuleHandleW(L"winedmo.dll") &&
                     !LoadLibraryW(L"avformat-62.dll"))
                skip("the demuxer is not installed\n");
            else
                CheckSound(Output);
        }
        IMFMediaSource_Shutdown(Source);
        IMFMediaSource_Release(Source);
    }
    IMFTranscodeProfile_Release(Profile);
    DeleteFileW(Output);
}

START_TEST(Transcode)
{
    WCHAR Folder[MAX_PATH], Input[MAX_PATH], Output[MAX_PATH], WaveOutput[MAX_PATH];
    HMODULE Module = GetModuleHandleW(L"mf.dll");
    IMFMediaSource *Source;
    BOOL HaveFolder;
    HRESULT hr;

    pCreateProfile = (void *)GetProcAddress(Module, "MFCreateTranscodeProfile");
    pCreateSinkActivate = (void *)GetProcAddress(Module, "MFCreateTranscodeSinkActivate");
    pCreateTopology = (void *)GetProcAddress(Module, "MFCreateTranscodeTopology");
    pCreateTopologyFromByteStream = (void *)GetProcAddress(Module, "MFCreateTranscodeTopologyFromByteStream");
    ok(pCreateProfile && pCreateSinkActivate && pCreateTopology && pCreateTopologyFromByteStream, "a function is missing\n");
    if (!pCreateProfile || !pCreateSinkActivate || !pCreateTopology || !pCreateTopologyFromByteStream)
        return;

    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
    ok(hr == S_OK, "MFStartup returned %#lx\n", hr);
    Waiter.Done = CreateEventW(NULL, FALSE, FALSE, NULL);
    Test_Profile();
    HaveFolder = CreatePrivateFolder(Folder, ARRAYSIZE(Folder));
    if (HaveFolder)
    {
        _snwprintf(Input, ARRAYSIZE(Input), L"%ls\\in.wav", Folder);
        _snwprintf(Output, ARRAYSIZE(Output), L"%ls\\out.mp4", Folder);
        _snwprintf(WaveOutput, ARRAYSIZE(WaveOutput), L"%ls\\out.wav", Folder);
        Test_Sink(WaveOutput);
    }
    if (HaveFolder && WriteWave(Input))
    {
        Source = OpenSource(Input);
        if (Source)
        {
            Test_Errors(Source, Output);
            IMFMediaSource_Shutdown(Source);
            IMFMediaSource_Release(Source);
        }
        Test_Transcode(Input, WaveOutput, &MFTranscodeContainerType_WAVE, &MFAudioFormat_PCM, TRUE, FALSE);
        Test_Transcode(Input, Output, &MFTranscodeContainerType_MPEG4, &MFAudioFormat_AAC, FALSE, FALSE);
        Test_Transcode(Input, Output, &MFTranscodeContainerType_MPEG4, &MFAudioFormat_AAC, FALSE, TRUE);
    }
    CloseHandle(Waiter.Done);
    MFShutdown();
    if (HaveFolder)
    {
        DeleteFileW(Input);
        ok(RemoveDirectoryW(Folder), "the folder of the test stays, error %lu\n", GetLastError());
    }
    CoUninitialize();
}
