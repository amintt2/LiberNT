/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Media sinks that write AVI, 3GP, fragmented MP4, ADTS, AC-3 and MP3 files
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#define WIN32_NO_STATUS
#include <apitest.h>
#include <ndk/rtlfuncs.h>
#include <apitest_iathook.h>
#include <initguid.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wine/mfinternal.h>

#define FRAME_WIDTH 6
#define FRAME_HEIGHT 4
#define FRAME_STRIDE 20
#define FRAME_TIME 1000000
#define SOUND_BYTES 1600
#define FILE_LIMIT 65536

static BYTE Contents[FILE_LIMIT];
static BYTE Sound[SOUND_BYTES];
static const BYTE Packet[] = { 0x21, 0x10, 0x05, 0x20, 0xa4, 0x1b, 0xff, 0xc0, 0x77 };

typedef HRESULT (WINAPI *CREATE_SINK)(IMFByteStream *, IMFMediaType *, IMFMediaType *, IMFMediaSink **);

static DWORD
Little(DWORD Offset)
{
    return Contents[Offset] | Contents[Offset + 1] << 8 | Contents[Offset + 2] << 16 | (DWORD)Contents[Offset + 3] << 24;
}

static HRESULT WINAPI
KeepOpen(IMFByteStream *Stream)
{
    return S_OK;
}

/* A sink may close the stream when the file is complete (mfplat_apitest StreamOwnership checks when it does).
   That ends every use of the stream, and the temporary file is gone, so here Close does nothing. */
static IMFByteStream *
CreateStream(void)
{
    static IMFByteStreamVtbl Vtbl;
    IMFByteStream *Stream = NULL;
    HRESULT hr = MFCreateTempFile(MF_ACCESSMODE_READWRITE, MF_OPENMODE_DELETE_IF_EXIST, MF_FILEFLAGS_NONE, &Stream);

    ok(hr == S_OK, "MFCreateTempFile returned %#lx\n", hr);
    if (FAILED(hr))
        return NULL;
    Vtbl = *Stream->lpVtbl;
    Vtbl.Close = KeepOpen;
    Stream->lpVtbl = &Vtbl;
    return Stream;
}

static DWORD
ReadStream(IMFByteStream *Stream)
{
    QWORD Length = 0;
    ULONG Read = 0;
    HRESULT hr;

    memset(Contents, 0, sizeof(Contents));
    hr = IMFByteStream_GetLength(Stream, &Length);
    ok(hr == S_OK && Length <= sizeof(Contents), "the file has %I64u bytes, %#lx\n", Length, hr);
    if (!Length)
        return 0;
    IMFByteStream_SetCurrentPosition(Stream, 0);
    hr = IMFByteStream_Read(Stream, Contents, sizeof(Contents), &Read);
    ok(hr == S_OK && Read == Length, "%lu of %I64u bytes were read, %#lx\n", Read, Length, hr);
    return Read;
}

static IMFMediaType *
CreateSoundType(const GUID *Subtype, DWORD Rate)
{
    BOOL Pcm = IsEqualGUID(Subtype, &MFAudioFormat_PCM);
    IMFMediaType *Type;

    MFCreateMediaType(&Type);
    IMFMediaType_SetGUID(Type, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio);
    IMFMediaType_SetGUID(Type, &MF_MT_SUBTYPE, Subtype);
    IMFMediaType_SetUINT32(Type, &MF_MT_AUDIO_SAMPLES_PER_SECOND, Rate);
    IMFMediaType_SetUINT32(Type, &MF_MT_AUDIO_NUM_CHANNELS, Pcm ? 1 : 2);
    IMFMediaType_SetUINT32(Type, &MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    IMFMediaType_SetUINT32(Type, &MF_MT_AUDIO_BLOCK_ALIGNMENT, Pcm ? 2 : 1);
    IMFMediaType_SetUINT32(Type, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, Pcm ? Rate * 2 : 16000);
    return Type;
}

static IMFMediaType *
CreatePictureType(void)
{
    IMFMediaType *Type;

    MFCreateMediaType(&Type);
    IMFMediaType_SetGUID(Type, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
    IMFMediaType_SetGUID(Type, &MF_MT_SUBTYPE, &MFVideoFormat_RGB24);
    IMFMediaType_SetUINT64(Type, &MF_MT_FRAME_SIZE, (UINT64)FRAME_WIDTH << 32 | FRAME_HEIGHT);
    IMFMediaType_SetUINT64(Type, &MF_MT_FRAME_RATE, (UINT64)10 << 32 | 1);
    IMFMediaType_SetUINT32(Type, &MF_MT_DEFAULT_STRIDE, FRAME_STRIDE);
    IMFMediaType_SetUINT32(Type, &MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    return Type;
}

static void
WritePacket(IMFSinkWriter *Writer, DWORD Index, const BYTE *Data, DWORD Size, LONGLONG Time, LONGLONG Duration)
{
    IMFMediaBuffer *Buffer;
    IMFSample *Sample;
    BYTE *Memory;
    HRESULT hr;

    MFCreateSample(&Sample);
    MFCreateMemoryBuffer(Size, &Buffer);
    IMFMediaBuffer_Lock(Buffer, &Memory, NULL, NULL);
    memcpy(Memory, Data, Size);
    IMFMediaBuffer_Unlock(Buffer);
    IMFMediaBuffer_SetCurrentLength(Buffer, Size);
    IMFSample_AddBuffer(Sample, Buffer);
    IMFSample_SetSampleTime(Sample, Time);
    IMFSample_SetSampleDuration(Sample, Duration);
    hr = IMFSinkWriter_WriteSample(Writer, Index, Sample);
    ok(hr == S_OK, "WriteSample for stream %lu returned %#lx\n", Index, hr);
    IMFMediaBuffer_Release(Buffer);
    IMFSample_Release(Sample);
}

static void
WritePicture(IMFSinkWriter *Writer, DWORD Number)
{
    BYTE Picture[FRAME_STRIDE * FRAME_HEIGHT];
    DWORD Row;

    for (Row = 0; Row < FRAME_HEIGHT; Row++)
        memset(Picture + Row * FRAME_STRIDE, 0x10 * (Number + 1) + Row, FRAME_STRIDE);
    WritePacket(Writer, 0, Picture, sizeof(Picture), (LONGLONG)Number * FRAME_TIME, FRAME_TIME);
}

static IMFSinkWriter *
StartWriter(IMFMediaSink *Sink, IMFMediaType *First, IMFMediaType *Second)
{
    IMFSinkWriter *Writer = NULL;
    HRESULT hr;

    hr = MFCreateSinkWriterFromMediaSink(Sink, NULL, &Writer);
    ok(hr == S_OK, "MFCreateSinkWriterFromMediaSink returned %#lx\n", hr);
    if (FAILED(hr))
        return NULL;
    hr = IMFSinkWriter_SetInputMediaType(Writer, 0, First, NULL);
    ok(hr == S_OK, "the first input type gave %#lx\n", hr);
    if (SUCCEEDED(hr) && Second)
    {
        hr = IMFSinkWriter_SetInputMediaType(Writer, 1, Second, NULL);
        ok(hr == S_OK, "the second input type gave %#lx\n", hr);
    }
    if (SUCCEEDED(hr))
    {
        hr = IMFSinkWriter_BeginWriting(Writer);
        ok(hr == S_OK, "BeginWriting returned %#lx\n", hr);
    }
    if (FAILED(hr))
    {
        IMFSinkWriter_Release(Writer);
        return NULL;
    }
    return Writer;
}

/* Finds a chunk between two offsets and returns the offset of its contents. */
static DWORD
FindChunk(DWORD Start, DWORD End, const char *Id, const char *Type)
{
    while (Start + 8 <= End)
    {
        if (!memcmp(Contents + Start, Id, 4) && (!Type || !memcmp(Contents + Start + 8, Type, 4)))
            return Start + 8;
        Start += 8 + ((Little(Start + 4) + 1) & ~1);
    }
    ok(FALSE, "no chunk %s %s\n", Id, Type ? Type : "");
    return 0;
}

static void
CheckAvi(DWORD Size)
{
    static const char Ids[][5] = { "00db", "00db", "01wb", "00db", "00db" };
    static const DWORD Sizes[] = { 80, 80, SOUND_BYTES, 0, 80 };
    DWORD Header, Main, List, Format, Movie, Index, Entry, Data, i;

    ok(!memcmp(Contents, "RIFF", 4) && !memcmp(Contents + 8, "AVI ", 4), "not an AVI file\n");
    ok(Little(4) == Size - 8, "the file size is %lu, not %lu\n", Little(4), Size - 8);
    Header = FindChunk(12, Size, "LIST", "hdrl");
    Movie = FindChunk(12, Size, "LIST", "movi");
    Index = FindChunk(12, Size, "idx1", NULL);
    if (!Header || !Movie || !Index)
        return;

    Main = FindChunk(Header + 4, Header + Little(Header - 4), "avih", NULL);
    if (Main)
    {
        ok(Little(Main) == 100000, "a frame takes %lu us\n", Little(Main));
        ok(Little(Main + 12) & 0x10, "no index flag: %#lx\n", Little(Main + 12));
        ok(Little(Main + 16) == 4, "%lu frames\n", Little(Main + 16));
        ok(Little(Main + 24) == 2, "%lu streams\n", Little(Main + 24));
        ok(Little(Main + 32) == FRAME_WIDTH && Little(Main + 36) == FRAME_HEIGHT, "the size is %lux%lu\n",
           Little(Main + 32), Little(Main + 36));
    }
    List = FindChunk(Header + 4, Header + Little(Header - 4), "LIST", "strl");
    if (List)
    {
        ok(!memcmp(Contents + List + 12, "vids", 4), "the first stream is %.4s\n", (char *)Contents + List + 12);
        ok(Little(List + 12 + 20) == 1 && Little(List + 12 + 24) == 10, "the rate is %lu/%lu\n",
           Little(List + 12 + 24), Little(List + 12 + 20));
        ok(Little(List + 12 + 32) == 4, "the video has %lu frames\n", Little(List + 12 + 32));
        Format = FindChunk(List + 4, List + Little(List - 4), "strf", NULL);
        ok(Format && Little(Format + 8) == FRAME_HEIGHT, "the height is %ld\n", (LONG)Little(Format + 8));
        ok(Format && Little(Format + 12) == (24 << 16 | 1), "planes and bits are %#lx\n", Little(Format + 12));
        List = FindChunk(List + Little(List - 4), Header + Little(Header - 4), "LIST", "strl");
    }
    if (List)
    {
        ok(!memcmp(Contents + List + 12, "auds", 4), "the second stream is %.4s\n", (char *)Contents + List + 12);
        ok(Little(List + 12 + 32) == SOUND_BYTES / 2, "the sound has %lu blocks\n", Little(List + 12 + 32));
        ok(Little(List + 12 + 44) == 2, "a block has %lu bytes\n", Little(List + 12 + 44));
    }

    ok(Little(Index - 4) == 16 * ARRAYSIZE(Ids), "the index has %lu bytes\n", Little(Index - 4));
    if (Little(Index - 4) != 16 * ARRAYSIZE(Ids))
        return;
    for (i = 0; i < ARRAYSIZE(Ids); i++)
    {
        Entry = Index + i * 16;
        Data = Movie + Little(Entry + 8);
        ok(!memcmp(Contents + Entry, Ids[i], 4), "entry %lu is %.4s\n", i, (char *)Contents + Entry);
        ok(Little(Entry + 12) == Sizes[i], "entry %lu has %lu bytes\n", i, Little(Entry + 12));
        ok(!(Little(Entry + 4) & 0x10) == !Sizes[i], "entry %lu has the flags %#lx\n", i, Little(Entry + 4));
        ok(Data + 8 <= Size && !memcmp(Contents + Data, Ids[i], 4) && Little(Data + 4) == Sizes[i],
           "entry %lu points to %#lx, which is no such chunk\n", i, Data);
    }
    Data = Movie + Little(Index + 8) + 8;
    ok(Contents[Data] == 0x13, "the file starts with row %#x instead of the bottom row\n", Contents[Data]);
    ok(Contents[Data + 60] == 0x10, "the file ends with row %#x instead of the top row\n", Contents[Data + 60]);
    ok(!Contents[Data + 18] && !Contents[Data + 19], "the padding is %#x, %#x\n", Contents[Data + 18], Contents[Data + 19]);
    Data = Movie + Little(Index + 2 * 16 + 8) + 8;
    ok(!memcmp(Contents + Data, Sound, SOUND_BYTES), "the sound was changed\n");
}

static void
ReadBackAvi(IMFByteStream *Stream)
{
#ifdef HAVE_DECODERS
    DWORD Flags, Pictures = 0, Bytes = 0, Length, i;
    IMFSourceReader *Reader;
    IMFAttributes *Attributes;
    LONGLONG Time, Last = -1;
    IMFSample *Sample;
    HRESULT hr;

    /* LiberNT reads AVI files with an optional package */
    LoadLibraryW(L"mfsrcsnk.dll");
    if (GetModuleHandleW(L"winedmo.dll") && !LoadLibraryW(L"avformat-62.dll"))
    {
        skip("the demuxer is not installed\n");
        return;
    }
    hr = IMFByteStream_QueryInterface(Stream, &IID_IMFAttributes, (void **)&Attributes);
    ok(hr == S_OK, "the byte stream has no attributes: %#lx\n", hr);
    if (FAILED(hr))
        return;
    IMFAttributes_SetString(Attributes, &MF_BYTESTREAM_CONTENT_TYPE, L"video/avi");
    IMFAttributes_Release(Attributes);
    IMFByteStream_SetCurrentPosition(Stream, 0);
    hr = MFCreateSourceReaderFromByteStream(Stream, NULL, &Reader);
    ok(hr == S_OK, "MFCreateSourceReaderFromByteStream returned %#lx\n", hr);
    if (FAILED(hr))
        return;
    for (i = 0; i < 50; i++)
    {
        hr = IMFSourceReader_ReadSample(Reader, MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, NULL, &Flags, &Time, &Sample);
        ok(hr == S_OK, "reading a picture returned %#lx\n", hr);
        if (FAILED(hr))
            break;
        if (Sample)
        {
            Pictures++;
            Last = Time;
            IMFSample_Release(Sample);
        }
        if (Flags & MF_SOURCE_READERF_ENDOFSTREAM)
            break;
    }
    ok(Pictures >= 3 && Pictures <= 4, "%lu pictures were read\n", Pictures);
    ok(Last == 3 * FRAME_TIME, "the last picture is at %I64d\n", Last);
    for (i = 0; i < 50; i++)
    {
        hr = IMFSourceReader_ReadSample(Reader, MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, NULL, &Flags, &Time, &Sample);
        ok(hr == S_OK, "reading sound returned %#lx\n", hr);
        if (FAILED(hr))
            break;
        if (Sample)
        {
            IMFSample_GetTotalLength(Sample, &Length);
            Bytes += Length;
            IMFSample_Release(Sample);
        }
        if (Flags & MF_SOURCE_READERF_ENDOFSTREAM)
            break;
    }
    ok(Bytes == SOUND_BYTES, "%lu bytes of sound were read\n", Bytes);
    IMFSourceReader_Release(Reader);
#else
    skip("there is no reader for AVI files\n");
#endif
}

static void
Test_Avi(void)
{
    IMFMediaType *Picture = CreatePictureType(), *Wave = CreateSoundType(&MFAudioFormat_PCM, 8000);
    HMODULE Module = LoadLibraryW(L"mfsrcsnk.dll");
    CREATE_SINK Create = (CREATE_SINK)GetProcAddress(Module, "MFCreateAVIMediaSink");
    IMFByteStream *Stream = CreateStream();
    IMFSinkWriter *Writer;
    IMFMediaSink *Sink;
    DWORD Count = 0;
    HRESULT hr;

    ok(Create != NULL, "MFCreateAVIMediaSink is missing\n");
    if (!Create || !Stream)
        goto Done;
    hr = Create(Stream, Wave, NULL, &Sink);
    ok(FAILED(hr), "a sound type as the video type gave %#lx\n", hr);
    if (SUCCEEDED(hr))
        IMFMediaSink_Release(Sink);
    hr = Create(Stream, Picture, Wave, &Sink);
    ok(hr == S_OK, "MFCreateAVIMediaSink returned %#lx\n", hr);
    if (FAILED(hr))
        goto Done;
    hr = IMFMediaSink_GetStreamSinkCount(Sink, &Count);
    ok(hr == S_OK && Count == 2, "the sink has %lu streams, %#lx\n", Count, hr);
    Writer = StartWriter(Sink, Picture, Wave);
    if (Writer)
    {
        WritePicture(Writer, 0);
        WritePicture(Writer, 1);
        WritePacket(Writer, 1, Sound, sizeof(Sound), 0, FRAME_TIME);
        WritePicture(Writer, 3);
        hr = IMFSinkWriter_Finalize(Writer);
        ok(hr == S_OK, "Finalize returned %#lx\n", hr);
        IMFSinkWriter_Release(Writer);
        CheckAvi(ReadStream(Stream));
        ReadBackAvi(Stream);
    }
    IMFMediaSink_Shutdown(Sink);
    IMFMediaSink_Release(Sink);
Done:
    if (Stream)
        IMFByteStream_Release(Stream);
    IMFMediaType_Release(Picture);
    IMFMediaType_Release(Wave);
    if (Module)
        FreeLibrary(Module);
}

#define YUV_WIDTH 4
#define YUV_HEIGHT 4
#define PADDING 0xee

/* The planes of a picture have a stride, but a file has no space between the rows. */
static void
Test_AviYuv(CREATE_SINK Create, const GUID *Subtype, DWORD Stride, DWORD Row, DWORD ChromaStride, DWORD ChromaRow, DWORD ChromaRows)
{
    BYTE Picture[256], Expected[64];
    DWORD Size, Used = 0, Length = 0, Header, List, Format, Movie, Data, i;
    IMFMediaType *Type = CreatePictureType();
    IMFByteStream *Stream = CreateStream();
    IMFSinkWriter *Writer;
    IMFMediaSink *Sink;
    HRESULT hr;

    memset(Picture, PADDING, sizeof(Picture));
    for (i = 0; i < YUV_HEIGHT + ChromaRows; i++)
    {
        DWORD Bytes = i < YUV_HEIGHT ? Row : ChromaRow, Column;

        for (Column = 0; Column < Bytes; Column++)
            Picture[Length + Column] = Expected[Used++] = (i + 1) * 16 + Column;
        Length += i < YUV_HEIGHT ? Stride : ChromaStride;
    }

    IMFMediaType_SetGUID(Type, &MF_MT_SUBTYPE, Subtype);
    IMFMediaType_SetUINT64(Type, &MF_MT_FRAME_SIZE, (UINT64)YUV_WIDTH << 32 | YUV_HEIGHT);
    IMFMediaType_SetUINT32(Type, &MF_MT_DEFAULT_STRIDE, Stride);
    if (!Stream)
        goto Done;
    hr = Create(Stream, Type, NULL, &Sink);
    ok(hr == S_OK, "MFCreateAVIMediaSink returned %#lx\n", hr);
    if (FAILED(hr))
        goto Done;
    Writer = StartWriter(Sink, Type, NULL);
    if (Writer)
    {
        WritePacket(Writer, 0, Picture, Length, 0, FRAME_TIME);
        hr = IMFSinkWriter_Finalize(Writer);
        ok(hr == S_OK, "Finalize returned %#lx\n", hr);
        IMFSinkWriter_Release(Writer);
        Size = ReadStream(Stream);
        Header = FindChunk(12, Size, "LIST", "hdrl");
        List = Header ? FindChunk(Header + 4, Header + Little(Header - 4), "LIST", "strl") : 0;
        Format = List ? FindChunk(List + 4, List + Little(List - 4), "strf", NULL) : 0;
        ok(Format && Little(Format + 20) == Used, "the format says %lu bytes, expected %lu\n", Little(Format + 20), Used);
        Movie = FindChunk(12, Size, "LIST", "movi");
        Data = Movie ? FindChunk(Movie + 4, Movie + Little(Movie - 4), "00db", NULL) : 0;
        if (Data)
        {
            ok(Little(Data - 4) == Used, "the picture has %lu bytes, expected %lu\n", Little(Data - 4), Used);
            for (i = 0; i < Used && Contents[Data + i] == Expected[i]; i++);
            ok(i == Used, "byte %lu is %#x, expected %#x\n", i, Contents[Data + i], i < Used ? Expected[i] : 0);
        }
    }
    IMFMediaSink_Shutdown(Sink);
    IMFMediaSink_Release(Sink);
Done:
    if (Stream)
        IMFByteStream_Release(Stream);
    IMFMediaType_Release(Type);
}

/* The size of a picture in bits does not fit in 32 bits. Only the header is written, there is no picture. */
static void
Test_AviImageSize(CREATE_SINK Create, const GUID *Subtype, DWORD Width, DWORD Height, DWORD Expected)
{
    IMFMediaType *Type = CreatePictureType();
    IMFByteStream *Stream = CreateStream();
    DWORD Size, Header, List, Format;
    IMFSinkWriter *Writer;
    IMFMediaSink *Sink;
    HRESULT hr;

    IMFMediaType_SetGUID(Type, &MF_MT_SUBTYPE, Subtype);
    IMFMediaType_SetUINT64(Type, &MF_MT_FRAME_SIZE, (UINT64)Width << 32 | Height);
    IMFMediaType_DeleteItem(Type, &MF_MT_DEFAULT_STRIDE);
    if (!Stream)
        goto Done;
    hr = Create(Stream, Type, NULL, &Sink);
    ok(hr == S_OK, "%lux%lu: MFCreateAVIMediaSink returned %#lx\n", Width, Height, hr);
    if (FAILED(hr))
        goto Done;
    Writer = StartWriter(Sink, Type, NULL);
    if (Writer)
    {
        hr = IMFSinkWriter_Finalize(Writer);
        ok(hr == S_OK, "%lux%lu: Finalize returned %#lx\n", Width, Height, hr);
        IMFSinkWriter_Release(Writer);
        Size = ReadStream(Stream);
        Header = FindChunk(12, Size, "LIST", "hdrl");
        List = Header ? FindChunk(Header + 4, Header + Little(Header - 4), "LIST", "strl") : 0;
        Format = List ? FindChunk(List + 4, List + Little(List - 4), "strf", NULL) : 0;
        ok(Format && Little(Format + 4) == Width && Little(Format + 8) == Height, "the format says %lux%lu\n",
           Little(Format + 4), Little(Format + 8));
        ok(Format && Little(Format + 20) == Expected, "%lux%lu has %lu bytes, expected %lu\n",
           Width, Height, Little(Format + 20), Expected);
    }
    IMFMediaSink_Shutdown(Sink);
    IMFMediaSink_Release(Sink);
Done:
    if (Stream)
        IMFByteStream_Release(Stream);
    IMFMediaType_Release(Type);
}

static void
Test_AviStrides(void)
{
    HMODULE Module = LoadLibraryW(L"mfsrcsnk.dll");
    CREATE_SINK Create = (CREATE_SINK)GetProcAddress(Module, "MFCreateAVIMediaSink");

    if (Create)
    {
        Test_AviYuv(Create, &MFVideoFormat_YUY2, 16, 8, 0, 0, 0);
        Test_AviYuv(Create, &MFVideoFormat_YUY2, 8, 8, 0, 0, 0);
        Test_AviYuv(Create, &MFVideoFormat_NV12, 16, 4, 16, 4, 2);
        Test_AviYuv(Create, &MFVideoFormat_YV12, 16, 4, 8, 2, 4);
        Test_AviImageSize(Create, &MFVideoFormat_YUY2, 16383, 16384, 536870912);
        Test_AviImageSize(Create, &MFVideoFormat_YUY2, 32767, 32767, 2147418112);
        Test_AviImageSize(Create, &MFVideoFormat_NV12, 32767, 32766, 1610514432);
        Test_AviImageSize(Create, &MFVideoFormat_RGB32, 32767, 32767, 4294705156u);
    }
    if (Module)
        FreeLibrary(Module);
}

static HRESULT
CreateSoundSink(const GUID *Class, IMFByteStream *Stream, IMFMediaType *Type, IMFMediaSink **Sink)
{
    IMFSinkClassFactory *Factory;
    HRESULT hr;

    hr = CoCreateInstance(Class, NULL, CLSCTX_INPROC_SERVER, &IID_IMFSinkClassFactory, (void **)&Factory);
    ok(hr == S_OK, "the class %s gave %#lx\n", wine_dbgstr_guid(Class), hr);
    if (FAILED(hr))
        return hr;
    hr = IMFSinkClassFactory_CreateMediaSink(Factory, Stream, NULL, Type, Sink);
    IMFSinkClassFactory_Release(Factory);
    return hr;
}

/* Writes two packets and leaves the file in Contents. */
static DWORD
WriteSound(const GUID *Class, const GUID *Subtype, DWORD Rate)
{
    IMFMediaType *Type = CreateSoundType(Subtype, Rate), *Wrong = CreateSoundType(&MFAudioFormat_PCM, Rate);
    IMFByteStream *Stream = CreateStream();
    IMFSinkWriter *Writer;
    IMFStreamSink *Second;
    IMFMediaSink *Sink;
    DWORD Size = 0;
    HRESULT hr;

    if (Stream)
    {
        hr = CreateSoundSink(Class, Stream, Wrong, &Sink);
        ok(FAILED(hr), "PCM was accepted: %#lx\n", hr);
        if (SUCCEEDED(hr))
            IMFMediaSink_Release(Sink);
        hr = CreateSoundSink(Class, Stream, Type, &Sink);
        ok(hr == S_OK, "CreateMediaSink returned %#lx\n", hr);
        if (SUCCEEDED(hr))
        {
            if (!IsEqualGUID(Class, &CLSID_MF3GPSinkClassFactory))
            {
                hr = IMFMediaSink_AddStreamSink(Sink, 7, Type, &Second);
                ok(FAILED(hr), "a second stream was accepted: %#lx\n", hr);
                if (SUCCEEDED(hr))
                    IMFStreamSink_Release(Second);
            }
            Writer = StartWriter(Sink, Type, NULL);
            if (Writer)
            {
                WritePacket(Writer, 0, Packet, sizeof(Packet), 0, 213333);
                WritePacket(Writer, 0, Packet, sizeof(Packet) - 2, 213333, 213333);
                hr = IMFSinkWriter_Finalize(Writer);
                ok(hr == S_OK, "Finalize returned %#lx\n", hr);
                IMFSinkWriter_Release(Writer);
                Size = ReadStream(Stream);
            }
            IMFMediaSink_Shutdown(Sink);
            IMFMediaSink_Release(Sink);
        }
        IMFByteStream_Release(Stream);
    }
    IMFMediaType_Release(Type);
    IMFMediaType_Release(Wrong);
    return Size;
}

static void
CheckPackets(DWORD Size)
{
    ok(Size == 2 * sizeof(Packet) - 2, "the file has %lu bytes\n", Size);
    ok(!memcmp(Contents, Packet, sizeof(Packet)) && !memcmp(Contents + sizeof(Packet), Packet, sizeof(Packet) - 2),
       "the packets were changed\n");
}

static void
Test_Adts(void)
{
    /* AAC-LC, 48000 Hz, two channels, 16 and 14 bytes with the header */
    static const BYTE First[] = { 0xff, 0xf1, 0x4c, 0x80, 0x02, 0x1f, 0xfc };
    static const BYTE Second[] = { 0xff, 0xf1, 0x4c, 0x80, 0x01, 0xdf, 0xfc };
    DWORD Size = WriteSound(&CLSID_MFADTSSinkClassFactory, &MFAudioFormat_AAC, 48000);

    ok(Size == 30, "the file has %lu bytes\n", Size);
    ok(!memcmp(Contents, First, sizeof(First)), "the first header is wrong: %02x %02x %02x %02x %02x %02x %02x\n",
       Contents[0], Contents[1], Contents[2], Contents[3], Contents[4], Contents[5], Contents[6]);
    ok(!memcmp(Contents + 7, Packet, sizeof(Packet)), "the first packet was changed\n");
    ok(!memcmp(Contents + 16, Second, sizeof(Second)), "the second header is wrong: %02x %02x %02x %02x %02x %02x %02x\n",
       Contents[16], Contents[17], Contents[18], Contents[19], Contents[20], Contents[21], Contents[22]);
    ok(!memcmp(Contents + 23, Packet, sizeof(Packet) - 2), "the second packet was changed\n");
}

static void
Test_3gp(void)
{
    DWORD Size = WriteSound(&CLSID_MF3GPSinkClassFactory, &MFAudioFormat_AAC, 48000), Offset = 0, Length;
    BOOL Movie = FALSE, Data = FALSE;

    ok(!memcmp(Contents + 4, "ftyp3gp", 7), "the file starts with %.8s\n", (char *)Contents + 4);
    while (Offset + 8 <= Size)
    {
        Length = (DWORD)Contents[Offset] << 24 | Contents[Offset + 1] << 16 | Contents[Offset + 2] << 8 | Contents[Offset + 3];
        Movie |= !memcmp(Contents + Offset + 4, "moov", 4);
        Data |= !memcmp(Contents + Offset + 4, "mdat", 4);
        if (Length == 1)
            Length = (DWORD)Contents[Offset + 12] << 24 | Contents[Offset + 13] << 16 | Contents[Offset + 14] << 8 | Contents[Offset + 15];
        if (Length < 8)
            break;
        Offset += Length;
    }
    ok(Offset == Size, "the boxes end at %lu of %lu\n", Offset, Size);
    ok(Movie && Data, "moov %d, mdat %d\n", Movie, Data);
}

static void
Test_Mp3(void)
{
    IMFMediaType *Type = CreateSoundType(&MFAudioFormat_MP3, 44100);
    IMFByteStream *Stream = CreateStream();
    IMFMediaTypeHandler *Handler;
    IMFSinkWriter *Writer;
    IMFStreamSink *Track;
    IMFMediaSink *Sink;
    HRESULT hr;

    if (Stream)
    {
        hr = MFCreateMP3MediaSink(Stream, &Sink);
        ok(hr == S_OK, "MFCreateMP3MediaSink returned %#lx\n", hr);
        if (SUCCEEDED(hr))
        {
            hr = IMFMediaSink_GetStreamSinkByIndex(Sink, 0, &Track);
            ok(hr == S_OK, "the sink has no stream: %#lx\n", hr);
            if (SUCCEEDED(hr))
            {
                IMFStreamSink_GetMediaTypeHandler(Track, &Handler);
                hr = IMFMediaTypeHandler_SetCurrentMediaType(Handler, Type);
                ok(hr == S_OK, "SetCurrentMediaType returned %#lx\n", hr);
                IMFMediaTypeHandler_Release(Handler);
                IMFStreamSink_Release(Track);
            }
            Writer = SUCCEEDED(hr) ? StartWriter(Sink, Type, NULL) : NULL;
            if (Writer)
            {
                WritePacket(Writer, 0, Packet, sizeof(Packet), 0, 261224);
                WritePacket(Writer, 0, Packet, sizeof(Packet) - 2, 261224, 261224);
                hr = IMFSinkWriter_Finalize(Writer);
                ok(hr == S_OK, "Finalize returned %#lx\n", hr);
                IMFSinkWriter_Release(Writer);
                CheckPackets(ReadStream(Stream));
            }
            IMFMediaSink_Shutdown(Sink);
            IMFMediaSink_Release(Sink);
        }
        IMFByteStream_Release(Stream);
    }
    IMFMediaType_Release(Type);
}

static DWORD
Big(DWORD Offset)
{
    return (DWORD)Contents[Offset] << 24 | Contents[Offset + 1] << 16 | Contents[Offset + 2] << 8 | Contents[Offset + 3];
}

static void
CheckFragments(DWORD Size)
{
    DWORD Offset, Length, Fragments = 0, Samples = 0, Data = 0, Movies = 0, First;

    ok(!memcmp(Contents + 4, "ftyp", 4), "the file starts with %.4s\n", (char *)Contents + 4);
    for (Offset = 0; Offset + 8 <= Size; Offset += Length)
    {
        Length = Big(Offset);
        if (Length < 8)
            break;
        if (!memcmp(Contents + Offset + 4, "moov", 4))
        {
            ok(!Fragments, "the movie comes after a fragment\n");
            Movies++;
        }
        else if (!memcmp(Contents + Offset + 4, "moof", 4))
        {
            /* moof 8, mfhd 16, traf 8, tfhd 16, tfdt 20, trun 20 */
            Fragments++;
            ok(Big(Offset + 20) == Fragments, "fragment %lu has the number %lu\n", Fragments, Big(Offset + 20));
            ok(!memcmp(Contents + Offset + 52, "tfdt", 4) && !memcmp(Contents + Offset + 72, "trun", 4), "unexpected boxes\n");
            ok(Big(Offset + 64) == Samples * 1024, "fragment %lu starts at %lu after %lu packets\n",
               Fragments, Big(Offset + 64), Samples);
            Samples += Big(Offset + 80);
            First = Offset + Big(Offset + 84);
            ok(First + sizeof(Packet) <= Size && !memcmp(Contents + First, Packet, sizeof(Packet)),
               "fragment %lu points to the wrong data\n", Fragments);
        }
        else if (!memcmp(Contents + Offset + 4, "mdat", 4))
            Data += Length - 8;
    }
    ok(Offset == Size, "the boxes end at %lu of %lu\n", Offset, Size);
    ok(Movies == 1, "%lu movies\n", Movies);
    ok(Fragments >= 2, "%lu fragments\n", Fragments);
    ok(Samples == 150, "%lu packets\n", Samples);
    ok(Data == 150 * sizeof(Packet), "%lu bytes of data\n", Data);
}

static void
Test_Fragments(void)
{
    IMFMediaType *Type = CreateSoundType(&MFAudioFormat_AAC, 48000);
    IMFByteStream *Stream = CreateStream();
    IMFSinkWriter *Writer;
    IMFMediaSink *Sink;
    LONGLONG Time;
    HRESULT hr;
    DWORD i;

    if (Stream)
    {
        hr = MFCreateFMPEG4MediaSink(Stream, NULL, Type, &Sink);
        ok(hr == S_OK, "MFCreateFMPEG4MediaSink returned %#lx\n", hr);
        if (SUCCEEDED(hr))
        {
            Writer = StartWriter(Sink, Type, NULL);
            if (Writer)
            {
                /* 3.2 seconds */
                for (i = 0; i < 150; i++)
                {
                    Time = (LONGLONG)i * 1024 * 10000000 / 48000;
                    WritePacket(Writer, 0, Packet, sizeof(Packet), Time, (LONGLONG)(i + 1) * 1024 * 10000000 / 48000 - Time);
                }
                hr = IMFSinkWriter_Finalize(Writer);
                ok(hr == S_OK, "Finalize returned %#lx\n", hr);
                IMFSinkWriter_Release(Writer);
                CheckFragments(ReadStream(Stream));
            }
            IMFMediaSink_Shutdown(Sink);
            IMFMediaSink_Release(Sink);
        }
        IMFByteStream_Release(Stream);
    }
    IMFMediaType_Release(Type);
}

static const BYTE KeyPicture[] = { 0, 0, 0, 1, 0x65, 0x88, 0x84, 0x21 };
static const BYTE OtherPicture[] = { 0, 0, 0, 1, 0x41, 0x9a, 0x24 };

static IMFMediaType *
CreateH264Type(void)
{
    IMFMediaType *Type = CreatePictureType();

    IMFMediaType_SetGUID(Type, &MF_MT_SUBTYPE, &MFVideoFormat_H264);
    IMFMediaType_SetUINT64(Type, &MF_MT_FRAME_SIZE, (UINT64)64 << 32 | 64);
    IMFMediaType_SetUINT64(Type, &MF_MT_FRAME_RATE, (UINT64)25 << 32 | 1);
    IMFMediaType_DeleteItem(Type, &MF_MT_DEFAULT_STRIDE);
    return Type;
}

/* Frame numbers of 40 ms; a negative decode number stands for none. */
static IMFSample *
CreateH264Sample(BOOL Key, LONG Shown, LONG Decoded)
{
    const BYTE *Data = Key ? KeyPicture : OtherPicture;
    DWORD Size = Key ? sizeof(KeyPicture) : sizeof(OtherPicture);
    IMFMediaBuffer *Buffer;
    IMFSample *Sample;
    BYTE *Memory;

    MFCreateSample(&Sample);
    MFCreateMemoryBuffer(Size, &Buffer);
    IMFMediaBuffer_Lock(Buffer, &Memory, NULL, NULL);
    memcpy(Memory, Data, Size);
    IMFMediaBuffer_Unlock(Buffer);
    IMFMediaBuffer_SetCurrentLength(Buffer, Size);
    IMFSample_AddBuffer(Sample, Buffer);
    IMFMediaBuffer_Release(Buffer);
    IMFSample_SetSampleTime(Sample, (LONGLONG)Shown * 400000);
    IMFSample_SetSampleDuration(Sample, 400000);
    if (Decoded >= 0)
        IMFSample_SetUINT64(Sample, &MFSampleExtension_DecodeTimestamp, (UINT64)Decoded * 400000);
    return Sample;
}

/* Pictures that are stored in another order than they are shown */
static void
Test_ReorderedFragment(void)
{
    static const LONG Shown[] = { 0, 3, 1, 2 }, Offsets[] = { 0, 7200, -3600, -3600 };
    IMFMediaType *Type = CreateH264Type();
    IMFByteStream *Stream = CreateStream();
    DWORD Size, Offset, Entry, Length, Data, i;
    IMFSinkWriter *Writer;
    BOOL Found = FALSE;
    IMFMediaSink *Sink;
    IMFSample *Sample;
    HRESULT hr;

    if (!Stream)
        goto Done;
    hr = MFCreateFMPEG4MediaSink(Stream, Type, NULL, &Sink);
    ok(hr == S_OK, "MFCreateFMPEG4MediaSink returned %#lx\n", hr);
    if (FAILED(hr))
        goto Done;
    Writer = StartWriter(Sink, Type, NULL);
    if (Writer)
    {
        for (i = 0; i < ARRAYSIZE(Shown); i++)
        {
            Sample = CreateH264Sample(!i, Shown[i], i);
            hr = IMFSinkWriter_WriteSample(Writer, 0, Sample);
            ok(hr == S_OK, "picture %lu gave %#lx\n", i, hr);
            IMFSample_Release(Sample);
        }
        hr = IMFSinkWriter_Finalize(Writer);
        ok(hr == S_OK, "Finalize returned %#lx\n", hr);
        IMFSinkWriter_Release(Writer);
        Size = ReadStream(Stream);
        for (Offset = 0; Offset + 8 <= Size; Offset += Length)
        {
            Length = Big(Offset);
            if (Length < 8)
                break;
            if (memcmp(Contents + Offset + 4, "moof", 4))
                continue;
            ok(!Found, "a second fragment\n");
            Found = TRUE;
            ok(Length == 88 + 16 * ARRAYSIZE(Shown), "the fragment header has %lu bytes\n", Length);
            ok(!Big(Offset + 60) && !Big(Offset + 64), "the fragment starts at %lu\n", Big(Offset + 64));
            ok(Big(Offset + 76) == 0x01000f01, "version and flags are %#lx\n", Big(Offset + 76));
            ok(Big(Offset + 80) == ARRAYSIZE(Shown), "%lu pictures\n", Big(Offset + 80));
            if (Length != 88 + 16 * ARRAYSIZE(Shown))
                continue;
            Data = Offset + Big(Offset + 84);
            ok(Data == Offset + Length + 8, "the data is at %lu\n", Data);
            ok(Data + 5 <= Size && Contents[Data + 4] == 0x65, "the data does not start with the first picture\n");
            for (i = 0; i < ARRAYSIZE(Shown); i++)
            {
                Entry = Offset + 88 + i * 16;
                ok(Big(Entry) == 3600, "picture %lu takes %lu\n", i, Big(Entry));
                ok(Big(Entry + 4) == (i ? sizeof(OtherPicture) : sizeof(KeyPicture)), "picture %lu has %lu bytes\n",
                   i, Big(Entry + 4));
                ok((LONG)Big(Entry + 12) == Offsets[i], "picture %lu has the offset %ld, expected %ld\n",
                   i, (LONG)Big(Entry + 12), Offsets[i]);
            }
        }
        ok(Found, "no fragment\n");
    }
    IMFMediaSink_Shutdown(Sink);
    IMFMediaSink_Release(Sink);
Done:
    if (Stream)
        IMFByteStream_Release(Stream);
    IMFMediaType_Release(Type);
}

/* Without decode timestamps the sink cannot know the order, and must not write a wrong one. */
static void
Test_ReorderedWithoutDecodeTime(void)
{
    static const struct
    {
        LONG Shown, Decoded;
        HRESULT Result;
    } Pictures[] =
    {
        { 0, -1, S_OK },
        { 3, -1, S_OK },
        { 1, -1, MF_E_INVALID_TIMESTAMP },
        { 4, -1, S_OK },
        { 5, 2, MF_E_INVALID_TIMESTAMP },
    };
    IMFMediaType *Type = CreateH264Type();
    IMFByteStream *Stream = CreateStream();
    IMFClockStateSink *Clock;
    IMFStreamSink *Track;
    IMFMediaSink *Sink;
    IMFSample *Sample;
    HRESULT hr;
    DWORD i;

    if (Stream)
    {
        hr = MFCreateFMPEG4MediaSink(Stream, Type, NULL, &Sink);
        ok(hr == S_OK, "MFCreateFMPEG4MediaSink returned %#lx\n", hr);
        if (SUCCEEDED(hr))
        {
            hr = IMFMediaSink_GetStreamSinkByIndex(Sink, 0, &Track);
            ok(hr == S_OK, "the sink has no stream: %#lx\n", hr);
            if (SUCCEEDED(hr))
            {
                hr = IMFMediaSink_QueryInterface(Sink, &IID_IMFClockStateSink, (void **)&Clock);
                ok(hr == S_OK, "no IMFClockStateSink: %#lx\n", hr);
                if (SUCCEEDED(hr))
                {
                    hr = IMFClockStateSink_OnClockStart(Clock, 0, 0);
                    ok(hr == S_OK, "OnClockStart returned %#lx\n", hr);
                    IMFClockStateSink_Release(Clock);
                    for (i = 0; SUCCEEDED(hr) && i < ARRAYSIZE(Pictures); i++)
                    {
                        HRESULT Result;

                        Sample = CreateH264Sample(!i, Pictures[i].Shown, Pictures[i].Decoded);
                        Result = IMFStreamSink_ProcessSample(Track, Sample);
                        ok(Result == Pictures[i].Result, "picture %lu gave %#lx\n", i, Result);
                        IMFSample_Release(Sample);
                    }
                }
                IMFStreamSink_Release(Track);
            }
            IMFMediaSink_Shutdown(Sink);
            IMFMediaSink_Release(Sink);
        }
        IMFByteStream_Release(Stream);
    }
    IMFMediaType_Release(Type);
}

static IMFSample *
CreateAacSample(LONGLONG Time)
{
    IMFMediaBuffer *Buffer;
    IMFSample *Sample;
    BYTE *Memory;

    MFCreateSample(&Sample);
    MFCreateMemoryBuffer(sizeof(Packet), &Buffer);
    IMFMediaBuffer_Lock(Buffer, &Memory, NULL, NULL);
    memcpy(Memory, Packet, sizeof(Packet));
    IMFMediaBuffer_Unlock(Buffer);
    IMFMediaBuffer_SetCurrentLength(Buffer, sizeof(Packet));
    IMFSample_AddBuffer(Sample, Buffer);
    IMFMediaBuffer_Release(Buffer);
    IMFSample_SetSampleTime(Sample, Time);
    IMFSample_SetSampleDuration(Sample, 1024 * 10000000LL / 48000);
    return Sample;
}

typedef struct _PICTURE
{
    LONG Shown, Decoded;
    LONG Delta, Offset; /* expected, 90 kHz */
} PICTURE;

/* Checks the first fragment of a file with pictures as track 1 and one packet of sound as track 2. */
static void
CheckTwoTracks(DWORD Size, const PICTURE *Pictures, DWORD Count, DWORD PictureStart, DWORD SoundStart)
{
    DWORD Offset, Length, Track, Entry, i;

    for (Offset = 0; Offset + 8 <= Size && Big(Offset) >= 8 && memcmp(Contents + Offset + 4, "moof", 4); Offset += Big(Offset));
    /* moof 8, mfhd 16, and for each track traf 8, tfhd 16, tfdt 20, trun 20 and the entries */
    Length = 24 + 64 + 16 * Count + 64 + 12;
    ok(Offset + Length <= Size && !memcmp(Contents + Offset + 4, "moof", 4), "no fragment\n");
    if (Offset + Length > Size || memcmp(Contents + Offset + 4, "moof", 4))
        return;
    ok(Big(Offset) == Length, "the fragment header has %lu bytes, expected %lu\n", Big(Offset), Length);
    if (Big(Offset) != Length)
        return;

    Track = Offset + 24;
    ok(Big(Track + 20) == 1, "the first track is %lu\n", Big(Track + 20));
    ok(!Big(Track + 36) && Big(Track + 40) == PictureStart, "the pictures start at %lu, expected %lu\n",
       Big(Track + 40), PictureStart);
    ok(Big(Track + 56) == Count, "%lu pictures\n", Big(Track + 56));
    for (i = 0; i < Count; i++)
    {
        Entry = Track + 64 + 16 * i;
        ok((LONG)Big(Entry) == Pictures[i].Delta, "picture %lu takes %lu, expected %ld\n", i, Big(Entry), Pictures[i].Delta);
        ok((LONG)Big(Entry + 12) == Pictures[i].Offset, "picture %lu has the offset %ld, expected %ld\n",
           i, (LONG)Big(Entry + 12), Pictures[i].Offset);
    }
    Track += 64 + 16 * Count;
    ok(Big(Track + 20) == 2, "the second track is %lu\n", Big(Track + 20));
    ok(!Big(Track + 36) && Big(Track + 40) == SoundStart, "the sound starts at %lu, expected %lu\n",
       Big(Track + 40), SoundStart);
    ok(Big(Track + 56) == 1, "%lu packets\n", Big(Track + 56));
}

typedef struct _MOVIE
{
    IMFByteStream *Stream;
    IMFMediaSink *Sink;
    IMFStreamSink *Tracks[2]; /* pictures and sound */
} MOVIE;

static void
CloseMovie(MOVIE *Movie)
{
    DWORD i;

    for (i = 0; i < 2; i++)
    {
        if (Movie->Tracks[i])
            IMFStreamSink_Release(Movie->Tracks[i]);
    }
    if (Movie->Sink)
    {
        IMFMediaSink_Shutdown(Movie->Sink);
        IMFMediaSink_Release(Movie->Sink);
    }
    if (Movie->Stream)
        IMFByteStream_Release(Movie->Stream);
}

static BOOL
OpenMovie(MOVIE *Movie)
{
    IMFMediaType *Picture = CreateH264Type(), *Wave = CreateSoundType(&MFAudioFormat_AAC, 48000);
    IMFClockStateSink *Clock;
    HRESULT hr = E_FAIL;
    DWORD i;

    memset(Movie, 0, sizeof(*Movie));
    Movie->Stream = CreateStream();
    if (Movie->Stream)
    {
        hr = MFCreateFMPEG4MediaSink(Movie->Stream, Picture, Wave, &Movie->Sink);
        ok(hr == S_OK, "MFCreateFMPEG4MediaSink returned %#lx\n", hr);
        if (FAILED(hr))
            Movie->Sink = NULL;
    }
    IMFMediaType_Release(Picture);
    IMFMediaType_Release(Wave);
    if (SUCCEEDED(hr))
    {
        for (i = 0; i < 2 && SUCCEEDED(hr); i++)
            hr = IMFMediaSink_GetStreamSinkByIndex(Movie->Sink, i, &Movie->Tracks[i]);
        ok(hr == S_OK, "a stream is missing: %#lx\n", hr);
    }
    if (SUCCEEDED(hr))
    {
        hr = IMFMediaSink_QueryInterface(Movie->Sink, &IID_IMFClockStateSink, (void **)&Clock);
        ok(hr == S_OK, "no IMFClockStateSink: %#lx\n", hr);
        if (SUCCEEDED(hr))
        {
            hr = IMFClockStateSink_OnClockStart(Clock, 0, 0);
            ok(hr == S_OK, "OnClockStart returned %#lx\n", hr);
            IMFClockStateSink_Release(Clock);
        }
    }
    if (FAILED(hr))
        CloseMovie(Movie);
    return SUCCEEDED(hr);
}

/* Times in frames of 40 ms */
static HRESULT
SendPicture(MOVIE *Movie, BOOL Key, LONG Shown, LONG Decoded)
{
    IMFSample *Sample = CreateH264Sample(Key, Shown, Decoded);
    HRESULT hr = IMFStreamSink_ProcessSample(Movie->Tracks[0], Sample);

    IMFSample_Release(Sample);
    return hr;
}

static HRESULT
SendSound(MOVIE *Movie, LONG Time)
{
    IMFSample *Sample = CreateAacSample((LONGLONG)Time * 400000);
    HRESULT hr = IMFStreamSink_ProcessSample(Movie->Tracks[1], Sample);

    IMFSample_Release(Sample);
    return hr;
}

/* Returns the size of the file, which is complete when BeginFinalize returns. */
static DWORD
FinishMovie(MOVIE *Movie)
{
    IMFFinalizableMediaSink *Finalizable;
    HRESULT hr;

    hr = IMFMediaSink_QueryInterface(Movie->Sink, &IID_IMFFinalizableMediaSink, (void **)&Finalizable);
    ok(hr == S_OK, "no IMFFinalizableMediaSink: %#lx\n", hr);
    if (FAILED(hr))
        return 0;
    hr = IMFFinalizableMediaSink_BeginFinalize(Finalizable, NULL, NULL);
    ok(hr == S_OK, "BeginFinalize returned %#lx\n", hr);
    IMFFinalizableMediaSink_Release(Finalizable);
    return ReadStream(Movie->Stream);
}

/* The file starts with the earliest decode time, not with the sample that comes first. */
static void
Test_TwoTracks(const PICTURE *Pictures, DWORD Count, LONG SoundTime, BOOL SoundFirst, DWORD PictureStart, DWORD SoundStart)
{
    MOVIE Movie;
    HRESULT hr;
    DWORD i;

    if (!OpenMovie(&Movie))
        return;
    for (i = 0; i <= Count; i++)
    {
        DWORD Index = i - SoundFirst;

        if (i == (SoundFirst ? 0 : Count))
            hr = SendSound(&Movie, SoundTime);
        else
            hr = SendPicture(&Movie, !(Index % 25), Pictures[Index].Shown, Pictures[Index].Decoded);
        ok(hr == S_OK, "sample %lu gave %#lx\n", i, hr);
    }
    CheckTwoTracks(FinishMovie(&Movie), Pictures, Count, PictureStart, SoundStart);
    CloseMovie(&Movie);
}

typedef void *(__cdecl *REALLOC)(void *, size_t);
static REALLOC RealRealloc;
static DWORD FailingCall; /* counts down to the call that fails, 0 for none */

static void * __cdecl
FailingRealloc(void *Memory, size_t Size)
{
    if (FailingCall && !--FailingCall)
        return NULL;
    return RealRealloc(Memory, Size);
}

/* The second fragment has the one picture that completed the first. */
static void
CheckSecondFragment(DWORD Size)
{
    DWORD Offset, Count = 0;

    for (Offset = 0; Offset + 8 <= Size && Big(Offset) >= 8; Offset += Big(Offset))
    {
        if (memcmp(Contents + Offset + 4, "moof", 4) || ++Count != 2)
            continue;
        ok(Big(Offset) == 24 + 64 + 16, "the second fragment header has %lu bytes\n", Big(Offset));
        if (Big(Offset) != 24 + 64 + 16 || Offset + Big(Offset) > Size)
            return;
        ok(Big(Offset + 24 + 40) == 25 * 3600, "the second fragment starts at %lu\n", Big(Offset + 24 + 40));
        ok(Big(Offset + 24 + 56) == 1, "%lu pictures in the second fragment\n", Big(Offset + 24 + 56));
    }
    ok(Count == 2, "%lu fragments\n", Count);
}

/* A sample that finds no memory leaves no trace: each allocation of the sink fails once. */
static void
Test_RejectedSample(BOOL Flush)
{
    static const PICTURE Accepted = { 0, 0, 3600, 0 };
    BOOL Hooked, Rejected = TRUE;
    DWORD Call, Left, Size;
    HMODULE Module;
    MOVIE Movie;
    HRESULT hr;

    for (Call = 1; Rejected && Call < 32; Call++)
    {
        if (!OpenMovie(&Movie))
            return;
        if (Flush)
        {
            hr = SendPicture(&Movie, TRUE, 0, 0);
            ok(hr == S_OK, "the first picture gave %#lx\n", hr);
        }
        hr = SendSound(&Movie, 2);
        ok(hr == S_OK, "the sound gave %#lx\n", hr);

        Hooked = GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (PCWSTR)Movie.Sink->lpVtbl, &Module);
        ok(Hooked, "the module of the sink is unknown: %lu\n", GetLastError());
        if (!Hooked)
        {
            CloseMovie(&Movie);
            return;
        }
        if (!RedirectIat(Module, "msvcrt.dll", "realloc", (ULONG_PTR)FailingRealloc, (ULONG_PTR *)&RealRealloc))
        {
            FreeLibrary(Module);
            CloseMovie(&Movie);
            return;
        }
        FailingCall = Call;
        hr = SendPicture(&Movie, TRUE, Flush ? 25 : 0, Flush ? 25 : 0);
        Left = FailingCall;
        FailingCall = 0;
        RestoreIat(Module, "msvcrt.dll", "realloc", (ULONG_PTR)RealRealloc);
        FreeLibrary(Module);

        Rejected = !Left;
        ok(hr == (Rejected ? E_OUTOFMEMORY : S_OK), "allocation %lu: the picture gave %#lx\n", Call, hr);
        if (Rejected)
        {
            /* 40 ms after the sound, which is now the earliest sample */
            hr = SendPicture(&Movie, TRUE, Flush ? 25 : 3, Flush ? 25 : 3);
            ok(hr == S_OK, "allocation %lu: the next picture gave %#lx\n", Call, hr);
        }
        Size = FinishMovie(&Movie);
        if (Flush)
        {
            CheckTwoTracks(Size, &Accepted, 1, 0, 2 * 1920);
            CheckSecondFragment(Size);
        }
        else
            CheckTwoTracks(Size, &Accepted, 1, Rejected ? 3600 : 0, Rejected ? 0 : 2 * 1920);
        CloseMovie(&Movie);
    }
    ok(Call > 2 && !Rejected, "%lu allocations, the last one %s\n", Call - 1, Rejected ? "failed" : "did not fail");
}

static DWORD Writes;

static HRESULT WINAPI
FailingWrite(IMFByteStream *Stream, const BYTE *Data, ULONG Size, ULONG *Written)
{
    Writes++;
    *Written = 0;
    return HRESULT_FROM_WIN32(ERROR_DISK_FULL);
}

/* After a failed write nobody knows the end of the file: nothing may follow. */
static void
Test_FailedWrite(void)
{
    const IMFByteStreamVtbl *Original;
    IMFByteStreamVtbl Failing;
    MOVIE Movie;
    HRESULT hr;

    if (!OpenMovie(&Movie))
        return;
    hr = SendPicture(&Movie, TRUE, 0, 0);
    ok(hr == S_OK, "the first picture gave %#lx\n", hr);
    hr = SendSound(&Movie, 2);
    ok(hr == S_OK, "the sound gave %#lx\n", hr);

    Original = Movie.Stream->lpVtbl;
    Failing = *Original;
    Failing.Write = FailingWrite;
    Writes = 0;
    Movie.Stream->lpVtbl = &Failing;
    hr = SendPicture(&Movie, TRUE, 25, 25);
    ok(hr == HRESULT_FROM_WIN32(ERROR_DISK_FULL), "the picture gave %#lx\n", hr);
    hr = SendPicture(&Movie, TRUE, 50, 50);
    ok(hr == HRESULT_FROM_WIN32(ERROR_DISK_FULL), "the next picture gave %#lx\n", hr);
    FinishMovie(&Movie);
    ok(Writes == 1, "%lu writes\n", Writes);
    Movie.Stream->lpVtbl = (IMFByteStreamVtbl *)Original;
    CloseMovie(&Movie);
}

static void
Test_FragmentStart(void)
{
    /* Times in frames of 40 ms: 3600 units of the pictures, 1920 of the sound */
    static const PICTURE Ordered[] = { { 0, 0, 3600, 0 }, { 1, 1, 3600, 0 }, { 2, 2, 3600, 0 } };
    static const PICTURE Reordered[] = { { 0, 0, 3600, 0 }, { 3, 1, 3600, 7200 }, { 1, 2, 3600, -3600 }, { 2, 3, 3600, -3600 } };
    static const PICTURE ShownFirst[] = { { 0, 2, 3600, -7200 }, { 1, 3, 3600, -7200 } };
    static const PICTURE Negative[] = { { -3, -1, 3600, 0 }, { -2, -1, 3600, 0 }, { -1, -1, 3600, 0 } };
    PICTURE Long[30];
    DWORD i;

    Test_TwoTracks(Ordered, ARRAYSIZE(Ordered), 2, TRUE, 0, 2 * 1920);
    Test_TwoTracks(Reordered, ARRAYSIZE(Reordered), 2, TRUE, 0, 2 * 1920);
    Test_TwoTracks(ShownFirst, ARRAYSIZE(ShownFirst), 5, TRUE, 0, 3 * 1920);
    Test_TwoTracks(Negative, ARRAYSIZE(Negative), 0, TRUE, 0, 3 * 1920);

    /* More than one second of pictures before the sound, which is earlier */
    for (i = 0; i < ARRAYSIZE(Long); i++)
    {
        Long[i].Shown = Long[i].Decoded = i + 2;
        Long[i].Delta = 3600;
        Long[i].Offset = 0;
    }
    Test_TwoTracks(Long, ARRAYSIZE(Long), 0, FALSE, 2 * 3600, 0);
}

START_TEST(FileSinks)
{
    HRESULT hr;
    DWORD i;

    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
    ok(hr == S_OK, "MFStartup returned %#lx\n", hr);
    if (SUCCEEDED(hr))
    {
        for (i = 0; i < sizeof(Sound); i++)
            Sound[i] = i * 7;
        Test_Avi();
        Test_AviStrides();
        Test_Adts();
        CheckPackets(WriteSound(&CLSID_MFAC3SinkClassFactory, &MFAudioFormat_Dolby_AC3, 48000));
        Test_3gp();
        Test_Mp3();
        Test_Fragments();
        Test_ReorderedFragment();
        Test_ReorderedWithoutDecodeTime();
        Test_FragmentStart();
        Test_RejectedSample(FALSE);
        Test_RejectedSample(TRUE);
        Test_FailedWrite();
        MFShutdown();
    }
    CoUninitialize();
}
