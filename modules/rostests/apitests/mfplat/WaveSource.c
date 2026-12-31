/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check that the source reader opens WAVE files
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#define CONST_VTABLE
#include <apitest.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <mfreadwrite.h>
#include <tempfile.h>
#include "RecorderStream.h"

#undef FRAMES
#define RATE 8000
#define FRAMES 12000

typedef struct _WAVE_OPTIONS
{
    const char *Name;
    WORD Channels;
    BOOL Extensible;
    BOOL OtherChunks;
    BOOL OpenEnd;
    DWORD ExtraBytes;
    DWORD RiffSize;     /* What the header says, 0 for the right size */
    DWORD FileSize;     /* Where the file is cut off, 0 for nowhere */
    DWORD Frames;       /* What is left to play, 0 for all */
    DWORD ByteRate;     /* What the format says, 0 for the right rate */
} WAVE_OPTIONS;

static BYTE File[0x20000];

static DWORD AddChunk(DWORD Position, const char *Id, DWORD DeclaredSize, const void *Data, DWORD Size)
{
    memcpy(File + Position, Id, 4);
    memcpy(File + Position + 4, &DeclaredSize, 4);
    memcpy(File + Position + 8, Data, Size);
    return Position + 8 + Size + (Size & 1);
}

static DWORD MakeFile(const WAVE_OPTIONS *Options)
{
    static SHORT Samples[FRAMES * 2 + 2];
    WAVEFORMATEXTENSIBLE Format = { { 0 } };
    DWORD Size = FRAMES * Options->Channels * sizeof(SHORT), Position = 12, i;

    memset(File, 0, sizeof(File));
    for (i = 0; i < ARRAYSIZE(Samples); i++)
        Samples[i] = (SHORT)(i * 7);
    Format.Format.wFormatTag = Options->Extensible ? WAVE_FORMAT_EXTENSIBLE : WAVE_FORMAT_PCM;
    Format.Format.nChannels = Options->Channels;
    Format.Format.nSamplesPerSec = RATE;
    Format.Format.nBlockAlign = Options->Channels * sizeof(SHORT);
    Format.Format.nAvgBytesPerSec = Options->ByteRate ? Options->ByteRate : RATE * Format.Format.nBlockAlign;
    Format.Format.wBitsPerSample = 16;
    Format.Format.cbSize = sizeof(Format) - sizeof(Format.Format);
    Format.Samples.wValidBitsPerSample = 16;
    Format.SubFormat = MFAudioFormat_PCM;

    if (Options->OtherChunks)
        Position = AddChunk(Position, "LIST", 5, "INFO", 5);
    Position = AddChunk(Position, "fmt ", Options->Extensible ? sizeof(Format) : 16, &Format, Options->Extensible ? sizeof(Format) : 16);
    if (Options->OtherChunks)
        Position = AddChunk(Position, "fact", 4, "\x01\x02\x03\x04", 4);
    Position = AddChunk(Position, "data", Options->OpenEnd ? 0xffffffff : Size + Options->ExtraBytes, Samples, Size + Options->ExtraBytes);
    if (Options->OtherChunks)
        Position = AddChunk(Position, "LIST", 4, "tail", 4);
    i = Options->RiffSize ? Options->RiffSize : Position - 8;
    memcpy(File, "RIFF", 4);
    memcpy(File + 4, &i, 4);
    memcpy(File + 8, "WAVE", 4);
    return Options->FileSize ? Options->FileSize : Position;
}

static HRESULT OpenWave(PCWSTR Name, DWORD Size, IMFSourceReader **Reader)
{
    HANDLE Handle = CreateFileW(Name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD Written = 0;

    ok(WriteFile(Handle, File, Size, &Written, NULL) && Written == Size, "error %lu\n", GetLastError());
    CloseHandle(Handle);
    *Reader = NULL;
    return MFCreateSourceReaderFromURL(Name, NULL, Reader);
}

static DWORD ReadAll(int Line, IMFSourceReader *Reader, DWORD Offset, DWORD BlockAlign)
{
    DWORD Flags = 0, Length, Total = 0;
    LONGLONG Time, Duration, Expected;
    IMFMediaBuffer *Buffer;
    IMFSample *Sample;
    BOOL Same = TRUE;
    BYTE *Data;
    HRESULT hr;

    for (;;)
    {
        Sample = NULL;
        hr = IMFSourceReader_ReadSample(Reader, MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, NULL, &Flags, &Time, &Sample);
        ok_(__FILE__, Line)(hr == S_OK, "hr 0x%08lx\n", hr);
        if (hr != S_OK || !Sample)
            break;
        Expected = (LONGLONG)Total / BlockAlign * 10000000 / RATE + (LONGLONG)(Offset / BlockAlign) * 10000000 / RATE;
        ok_(__FILE__, Line)(Time >= Expected - 1 && Time <= Expected + 1, "time %I64d, expected %I64d\n", Time, Expected);
        IMFSample_ConvertToContiguousBuffer(Sample, &Buffer);
        IMFMediaBuffer_Lock(Buffer, &Data, NULL, &Length);
        hr = IMFSample_GetSampleDuration(Sample, &Duration);
        Expected = (LONGLONG)Length / BlockAlign * 10000000 / RATE;
        ok_(__FILE__, Line)(hr == S_OK && Duration >= Expected - 1 && Duration <= Expected + 1,
                            "hr 0x%08lx, duration %I64d, expected %I64d\n", hr, Duration, Expected);
        for (hr = 0; hr < (LONG)Length; hr += sizeof(SHORT))
            Same &= *(SHORT *)(Data + hr) == (SHORT)((Offset + Total + hr) / sizeof(SHORT) * 7);
        Total += Length;
        IMFMediaBuffer_Unlock(Buffer);
        IMFMediaBuffer_Release(Buffer);
        IMFSample_Release(Sample);
    }
    ok_(__FILE__, Line)(Flags & MF_SOURCE_READERF_ENDOFSTREAM, "flags 0x%lx\n", Flags);
    ok_(__FILE__, Line)(Same, "wrong sound data\n");
    return Total;
}

static void TestFile(PCWSTR Name, const WAVE_OPTIONS *Options)
{
    DWORD BlockAlign = Options->Channels * sizeof(SHORT), Total, Frames = Options->Frames ? Options->Frames : FRAMES;
    UINT32 Channels = 0, Rate = 0, Bits = 0;
    IMFMediaType *Type = NULL;
    IMFSourceReader *Reader;
    PROPVARIANT Value;
    GUID Subtype;
    HRESULT hr;

    hr = OpenWave(Name, MakeFile(Options), &Reader);
    ok(hr == S_OK, "%s: hr 0x%08lx\n", Options->Name, hr);
    if (!Reader)
        return;
    hr = IMFSourceReader_GetNativeMediaType(Reader, MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, &Type);
    ok(hr == S_OK, "%s: hr 0x%08lx\n", Options->Name, hr);
    if (Type)
    {
        IMFMediaType_GetGUID(Type, &MF_MT_SUBTYPE, &Subtype);
        IMFMediaType_GetUINT32(Type, &MF_MT_AUDIO_NUM_CHANNELS, &Channels);
        IMFMediaType_GetUINT32(Type, &MF_MT_AUDIO_SAMPLES_PER_SECOND, &Rate);
        IMFMediaType_GetUINT32(Type, &MF_MT_AUDIO_BITS_PER_SAMPLE, &Bits);
        ok(IsEqualGUID(&Subtype, &MFAudioFormat_PCM), "%s: not PCM\n", Options->Name);
        ok(Channels == Options->Channels && Rate == RATE && Bits == 16, "%s: %u channels, %u Hz, %u bits\n", Options->Name, Channels, Rate, Bits);
        IMFMediaType_Release(Type);
    }

    PropVariantInit(&Value);
    hr = IMFSourceReader_GetPresentationAttribute(Reader, MF_SOURCE_READER_MEDIASOURCE, &MF_PD_DURATION, &Value);
    ok(hr == S_OK && Value.uhVal.QuadPart == (ULONGLONG)Frames * 10000000 / RATE, "%s: hr 0x%08lx, duration %I64u\n", Options->Name, hr, Value.uhVal.QuadPart);

    Total = ReadAll(__LINE__, Reader, 0, BlockAlign);
    ok(Total == Frames * BlockAlign, "%s: read %lu bytes\n", Options->Name, Total);

    Value.vt = VT_I8;
    Value.hVal.QuadPart = 5000000;
    hr = IMFSourceReader_SetCurrentPosition(Reader, &GUID_NULL, &Value);
    ok(hr == S_OK, "%s: hr 0x%08lx\n", Options->Name, hr);
    Total = ReadAll(__LINE__, Reader, RATE / 2 * BlockAlign, BlockAlign);
    ok(Total == (Frames - RATE / 2) * BlockAlign, "%s: read %lu bytes\n", Options->Name, Total);
    IMFSourceReader_Release(Reader);
}

/* IMFByteStream::Read may return less than it was asked for */
static void TestShortReads(ULONG Limit)
{
    static const WAVE_OPTIONS Options = { "short reads", 2 };
    static RECORDER Recorder;
    IMFSourceReader *Reader = NULL;
    PROPVARIANT Value;
    DWORD Total;
    HRESULT hr;

    InitRecorder(&Recorder, MFBYTESTREAM_IS_READABLE | MFBYTESTREAM_IS_SEEKABLE);
    Recorder.Length = MakeFile(&Options);
    Recorder.ReadLimit = Limit;
    memcpy(Recorder.Data, File, Recorder.Length);
    hr = MFCreateSourceReaderFromByteStream(&Recorder.IMFByteStream_iface, NULL, &Reader);
    ok(hr == S_OK, "%lu bytes: hr 0x%08lx\n", Limit, hr);
    if (Reader)
    {
        Total = ReadAll(__LINE__, Reader, 0, 4);
        ok(Total == FRAMES * 4, "%lu bytes: read %lu bytes\n", Limit, Total);
        PropVariantInit(&Value);
        Value.vt = VT_I8;
        Value.hVal.QuadPart = 5000000;
        hr = IMFSourceReader_SetCurrentPosition(Reader, &GUID_NULL, &Value);
        ok(hr == S_OK, "%lu bytes: hr 0x%08lx\n", Limit, hr);
        Total = ReadAll(__LINE__, Reader, RATE / 2 * 4, 4);
        ok(Total == (FRAMES - RATE / 2) * 4, "%lu bytes: read %lu bytes\n", Limit, Total);
        IMFSourceReader_Release(Reader);
    }
}

static void TestBadFile(PCWSTR Name)
{
    static const WAVE_OPTIONS Mono = { "bad", 1 }, Extensible = { "bad", 2, TRUE }, Other = { "bad", 1, FALSE, TRUE };
    static const struct { const char *Name; DWORD Offset, Size, Value, Length; const WAVE_OPTIONS *Options; } Cases[] =
    {
        { "cut in the format", 0, 0, 0, 30 },
        { "no data chunk", 0, 0, 0, 36 },
        { "no channels", 22, 2, 0, 0 },
        { "no block size", 32, 2, 0, 0 },
        { "no rate", 24, 4, 0, 0 },
        { "huge format", 16, 4, 0xfffffff0, 0 },
        { "RIFF chunk without a type", 4, 4, 3, 0 },
        { "RIFF chunk without chunks", 4, 4, 4, 0 },
        { "RIFF chunk ends in the format", 4, 4, 20, 0 },
        { "RIFF chunk ends before the data", 4, 4, 28, 0 },
        { "RIFF chunk ends in the data header", 4, 4, 32, 0 },
        { "extensible without a block size", 32, 2, 0, 0, &Extensible },
        { "extensible without its fields", 36, 2, 0, 0, &Extensible },
        { "extensible cut in the format", 0, 0, 0, 50, &Extensible },
        { "first chunk past the end", 16, 4, 0x40000, 0, &Other },
        { "first chunk of the largest size", 16, 4, 0xffffffff, 0, &Other },
    };
    IMFSourceReader *Reader;
    DWORD Size;
    HRESULT hr;
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Cases); i++)
    {
        Size = MakeFile(Cases[i].Options ? Cases[i].Options : &Mono);
        memcpy(File + Cases[i].Offset, &Cases[i].Value, Cases[i].Size);
        hr = OpenWave(Name, Cases[i].Length ? Cases[i].Length : Size, &Reader);
        ok(FAILED(hr), "%s: hr 0x%08lx\n", Cases[i].Name, hr);
        if (Reader)
            IMFSourceReader_Release(Reader);
    }
}

START_TEST(WaveSource)
{
    static const WAVE_OPTIONS Files[] =
    {
        { "mono", 1 },
        { "stereo", 2 },
        { "extensible", 2, TRUE },
        { "other chunks", 1, FALSE, TRUE },
        { "open end", 1, FALSE, FALSE, TRUE },
        { "half a frame", 2, FALSE, FALSE, TRUE, 2 },
        { "odd size", 1, FALSE, FALSE, FALSE, 1 },
        { "RIFF chunk ends in the data", 1, FALSE, FALSE, FALSE, 0, 36 + 16000, 0, 8000 },
        { "RIFF chunk ends in a sample", 1, FALSE, FALSE, FALSE, 0, 36 + 16001, 0, 8000 },
        { "RIFF chunk ends in an open end", 1, FALSE, FALSE, TRUE, 0, 36 + 16000, 0, 8000 },
        { "RIFF chunk past the file", 1, FALSE, FALSE, FALSE, 0, 0x7fffffff },
        { "RIFF chunk of the largest size", 1, FALSE, FALSE, TRUE, 0, 0xffffffff },
        { "cut file", 1, FALSE, FALSE, FALSE, 0, 0, 44 + 16000, 8000 },
        { "cut in a sample", 2, FALSE, FALSE, FALSE, 0, 0, 44 + 32003, 8000 },
        { "extensible with a wrong byte rate", 2, TRUE, FALSE, FALSE, 0, 0, 0, 0, 1 },
    };
    WCHAR Folder[MAX_PATH], Name[MAX_PATH];
    ULONG i;

    ok_hex(CoInitializeEx(NULL, COINIT_MULTITHREADED), S_OK);
    ok_hex(MFStartup(MF_VERSION, MFSTARTUP_FULL), S_OK);
    if (CreateTestFolder(L"WaveSource", 16, Folder))
    {
        _snwprintf(Name, ARRAYSIZE(Name), L"%s\\sound.wav", Folder);
        for (i = 0; i < ARRAYSIZE(Files); i++)
            TestFile(Name, &Files[i]);
        TestBadFile(Name);
        ok(DeleteFileW(Name), "error %lu\n", GetLastError());
        ok(RemoveDirectoryW(Folder), "error %lu\n", GetLastError());
    }
    TestShortReads(4096);
    TestShortReads(1000);
    MFShutdown();
    CoUninitialize();
}
