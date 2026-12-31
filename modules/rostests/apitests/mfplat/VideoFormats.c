/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the Media Foundation functions for video format blocks
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <initguid.h>
#include <d3d9types.h>
#include <mfapi.h>
#include <mferror.h>
#include <strmif.h>
#include <amvideo.h>
#include <dvdmedia.h>
#include <uuids.h>
#include <math.h>

typedef struct _MASKED_HEADER
{
    BITMAPINFOHEADER Header;
    DWORD Masks[3];
} MASKED_HEADER;

static void
InitHeader(BITMAPINFOHEADER *Header, LONG Width, LONG Height, DWORD Compression, WORD BitCount)
{
    ZeroMemory(Header, sizeof(*Header));
    Header->biSize = sizeof(*Header);
    Header->biWidth = Width;
    Header->biHeight = Height;
    Header->biPlanes = 1;
    Header->biCompression = Compression;
    Header->biBitCount = BitCount;
}

static void
TestImageSize(void)
{
    static const struct
    {
        LONG Width, Height;
        DWORD Compression;
        WORD BitCount;
        UINT32 Size;
    } Cases[] =
    {
        { 3, 5, BI_RGB, 24, 60 },
        { 3, -5, BI_RGB, 24, 60 },
        { 33, 2, BI_RGB, 1, 16 },
        { 9, 2, BI_RGB, 4, 16 },
        { 5, 2, BI_RGB, 8, 16 },
        { 3, 2, BI_RGB, 16, 16 },
        { 640, 480, BI_RGB, 32, 1228800 },
        { 640, 480, MAKEFOURCC('N','V','1','2'), 12, 460800 },
        { 640, 480, MAKEFOURCC('Y','V','1','2'), 12, 460800 },
        { 640, 480, MAKEFOURCC('Y','U','Y','2'), 16, 614400 },
        { 5, 2, MAKEFOURCC('Y','U','Y','2'), 16, 24 },
        { 33, 2, MAKEFOURCC('N','V','1','2'), 12, 102 },
    };
    /* A size of 0 stands for one that does not fit into 32 bits */
    static const struct
    {
        LONG Width, Height;
        DWORD Compression;
        WORD Bits;
        UINT32 Size;
    } Large[] =
    {
        { 32768, 16384, MAKEFOURCC('N','V','1','2'), 12, 805306368 },
        { 32768, 65535, MAKEFOURCC('Y','U','Y','2'), 16, 4294901760u },
        { 32768, 65536, MAKEFOURCC('Y','U','Y','2'), 16, 0 },
        { 65536, 65536, MAKEFOURCC('N','V','1','2'), 12, 0 },
        { 0x7fffffff, 0x7fffffff, MAKEFOURCC('N','V','1','2'), 12, 0 },
        { 0x7fffffff, 0x7fffffff, MAKEFOURCC('A','Y','U','V'), 32, 0 },
    };
    BITMAPINFOHEADER Header;
    MASKED_HEADER Masked;
    UINT32 Size;
    BOOL Known;
    HRESULT hr;
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Cases); i++)
    {
        InitHeader(&Header, Cases[i].Width, Cases[i].Height, Cases[i].Compression, Cases[i].BitCount);
        Size = 0xdeadbeef;
        Known = 0xdeadbeef;
        hr = MFCalculateBitmapImageSize(&Header, sizeof(Header), &Size, &Known);
        ok(hr == S_OK, "%lu: 0x%lx\n", i, hr);
        ok(Size == Cases[i].Size, "%lu: size %u, expected %u\n", i, Size, Cases[i].Size);
        ok(Known == TRUE, "%lu: known %d\n", i, Known);
    }

    InitHeader(&Header, 640, 480, BI_RGB, 24);
    Size = 0;
    hr = MFCalculateBitmapImageSize(&Header, sizeof(Header), &Size, NULL);
    ok(hr == S_OK && Size == 921600, "without a known flag: 0x%lx, %u\n", hr, Size);
    hr = MFCalculateBitmapImageSize(&Header, sizeof(Header) - 1, &Size, &Known);
    ok(hr == E_INVALIDARG, "short buffer: 0x%lx\n", hr);

    for (i = 0; i < ARRAYSIZE(Large); i++)
    {
        InitHeader(&Header, Large[i].Width, Large[i].Height, Large[i].Compression, Large[i].Bits);
        Size = 0xdeadbeef;
        hr = MFCalculateBitmapImageSize(&Header, sizeof(Header), &Size, &Known);
        if (Large[i].Size)
            ok(hr == S_OK && Size == Large[i].Size, "large %lu: 0x%lx, size %u, expected %u\n", i, hr, Size, Large[i].Size);
        else
            ok(FAILED(hr), "large %lu: 0x%lx, size %u\n", i, hr, Size);
    }

    InitHeader(&Header, 640, 480, MAKEFOURCC('z','z','z','9'), 24);
    Known = 0xdeadbeef;
    hr = MFCalculateBitmapImageSize(&Header, sizeof(Header), &Size, &Known);
    ok(FAILED(hr) || Known == FALSE, "unknown format: 0x%lx, known %d\n", hr, Known);

    InitHeader(&Header, 640, 480, BI_JPEG, 0);
    hr = MFCalculateBitmapImageSize(&Header, sizeof(Header), &Size, &Known);
    ok(FAILED(hr), "BI_JPEG: 0x%lx\n", hr);
    InitHeader(&Header, 640, 480, BI_PNG, 0);
    hr = MFCalculateBitmapImageSize(&Header, sizeof(Header), &Size, &Known);
    ok(FAILED(hr), "BI_PNG: 0x%lx\n", hr);

    InitHeader(&Header, 0x7fffffff, 0x7fffffff, BI_RGB, 32);
    hr = MFCalculateBitmapImageSize(&Header, sizeof(Header), &Size, &Known);
    ok(FAILED(hr), "overflow: 0x%lx\n", hr);

    InitHeader(&Masked.Header, 3, 2, BI_BITFIELDS, 16);
    Masked.Masks[0] = 0xf800;
    Masked.Masks[1] = 0x07e0;
    Masked.Masks[2] = 0x001f;
    hr = MFCalculateBitmapImageSize(&Masked.Header, sizeof(Masked), &Size, &Known);
    ok(hr == S_OK && Size == 16 && Known == TRUE, "bit fields: 0x%lx, %u, %d\n", hr, Size, Known);
    hr = MFCalculateBitmapImageSize(&Masked.Header, sizeof(Masked.Header), &Size, &Known);
    ok(hr == E_INVALIDARG, "bit fields without masks: 0x%lx\n", hr);
}

static void
TestColorInfo(void)
{
    MFVIDEOFORMAT Format, Expected;
    DWORD Color = 0;
    HRESULT hr;

    FillMemory(&Format, sizeof(Format), 0xa5);
    Expected = Format;
    /* Chroma 5, range 2, matrix 1, lighting 3, primaries 2, transfer 5, sample format 3 */
    hr = MFConvertColorInfoFromDXVA(&Format, 3 | (5 << 8) | (2 << 12) | (1 << 15) | (3 << 18) | (2 << 22) | (5 << 27));
    ok(hr == S_OK, "MFConvertColorInfoFromDXVA: 0x%lx\n", hr);
    Expected.videoInfo.SourceChromaSubsampling = 5;
    Expected.videoInfo.NominalRange = MFNominalRange_16_235;
    Expected.videoInfo.TransferMatrix = MFVideoTransferMatrix_BT709;
    Expected.videoInfo.SourceLighting = MFVideoLighting_dim;
    Expected.videoInfo.ColorPrimaries = MFVideoPrimaries_BT709;
    Expected.videoInfo.TransferFunction = MFVideoTransFunc_709;
    ok(!memcmp(&Format, &Expected, sizeof(Format)), "wrong members changed: %d %d %d %d %d %d, interlace %#x\n",
       Format.videoInfo.SourceChromaSubsampling, Format.videoInfo.NominalRange, Format.videoInfo.TransferMatrix,
       Format.videoInfo.SourceLighting, Format.videoInfo.ColorPrimaries, Format.videoInfo.TransferFunction,
       Format.videoInfo.InterlaceMode);

    Format.videoInfo.InterlaceMode = MFVideoInterlace_Progressive;
    hr = MFConvertColorInfoToDXVA(&Color, &Format);
    ok(hr == S_OK && (Color >> 8) == ((5 | (2 << 4) | (1 << 7) | (3 << 10) | (2 << 14) | (5 << 19))),
       "round trip: 0x%lx, %#lx\n", hr, Color);
}

static void
TestHalfFloats(void)
{
    static const struct
    {
        float Value;
        WORD Half;
    } Cases[] =
    {
        { 0.0f, 0x0000 },
        { 1.0f, 0x3c00 },
        { -2.0f, 0xc000 },
        { 0.5f, 0x3800 },
        { 1.5f, 0x3e00 },
        { 65504.0f, 0x7bff },
        { -65504.0f, 0xfbff },
        { 0.00006103515625f, 0x0400 },
    };
    float Input[ARRAYSIZE(Cases) + 1], Output[ARRAYSIZE(Cases) + 1];
    WORD Halves[ARRAYSIZE(Cases) + 1];
    HRESULT hr;
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Cases); i++)
        Input[i] = Cases[i].Value;
    Input[i] = 7.0f;
    Halves[i] = 0xbeef;
    Output[i] = 9.0f;

    hr = MFConvertToFP16Array(Halves, Input, ARRAYSIZE(Cases));
    ok(hr == S_OK, "MFConvertToFP16Array: 0x%lx\n", hr);
    for (i = 0; i < ARRAYSIZE(Cases); i++)
        ok(Halves[i] == Cases[i].Half, "%f: 0x%04x, expected 0x%04x\n", Cases[i].Value, Halves[i], Cases[i].Half);
    ok(Halves[i] == 0xbeef, "wrote past the array: 0x%04x\n", Halves[i]);

    hr = MFConvertFromFP16Array(Output, Halves, ARRAYSIZE(Cases));
    ok(hr == S_OK, "MFConvertFromFP16Array: 0x%lx\n", hr);
    for (i = 0; i < ARRAYSIZE(Cases); i++)
        ok(Output[i] == Cases[i].Value, "0x%04x: %f, expected %f\n", Halves[i], Output[i], Cases[i].Value);
    ok(Output[i] == 9.0f, "wrote past the array: %f\n", Output[i]);

    Input[0] = 0.1f;
    Input[1] = 1234.5678f;
    MFConvertToFP16Array(Halves, Input, 2);
    MFConvertFromFP16Array(Output, Halves, 2);
    ok(fabs(Output[0] - 0.1f) < 0.0001f, "0.1 became %f\n", Output[0]);
    ok(fabs(Output[1] - 1234.5678f) < 1.0f, "1234.5678 became %f\n", Output[1]);
}

static void
TestStandardFormats(void)
{
    static const struct
    {
        MFStandardVideoFormat Type;
        DWORD Width, Height;
        BOOL Progressive;
    } Cases[] =
    {
        { MFStdVideoFormat_NTSC, 720, 480, FALSE },
        { MFStdVideoFormat_PAL, 720, 576, FALSE },
        { MFStdVideoFormat_DVD_NTSC, 720, 480, FALSE },
        { MFStdVideoFormat_DVD_PAL, 720, 576, FALSE },
        { MFStdVideoFormat_ATSC_HD1080i, 1920, 1080, FALSE },
        { MFStdVideoFormat_ATSC_HD720p, 1280, 720, TRUE },
    };
    IMFMediaType *MediaType;
    MFVIDEOFORMAT Format;
    UINT64 Size;
    HRESULT hr;
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Cases); i++)
    {
        FillMemory(&Format, sizeof(Format), 0xa5);
        hr = MFInitVideoFormat(&Format, Cases[i].Type);
        ok(hr == S_OK, "%d: 0x%lx\n", Cases[i].Type, hr);
        if (FAILED(hr))
            continue;
        ok(Format.dwSize == sizeof(Format), "%d: size %lu\n", Cases[i].Type, Format.dwSize);
        ok(Format.videoInfo.dwWidth == Cases[i].Width && Format.videoInfo.dwHeight == Cases[i].Height, "%d: %lux%lu\n",
           Cases[i].Type, Format.videoInfo.dwWidth, Format.videoInfo.dwHeight);
        ok((Format.videoInfo.InterlaceMode == MFVideoInterlace_Progressive) == Cases[i].Progressive, "%d: interlace %d\n",
           Cases[i].Type, Format.videoInfo.InterlaceMode);
        trace("%d: subtype %s, rate %lu/%lu, aspect %lu/%lu, interlace %d\n", Cases[i].Type,
              wine_dbgstr_guid(&Format.guidFormat), Format.videoInfo.FramesPerSecond.Numerator,
              Format.videoInfo.FramesPerSecond.Denominator, Format.videoInfo.PixelAspectRatio.Numerator,
              Format.videoInfo.PixelAspectRatio.Denominator, Format.videoInfo.InterlaceMode);

        ok(MFCreateMediaType(&MediaType) == S_OK, "MFCreateMediaType failed\n");
        hr = MFInitMediaTypeFromMFVideoFormat(MediaType, &Format, sizeof(Format));
        ok(hr == S_OK, "%d: MFInitMediaTypeFromMFVideoFormat: 0x%lx\n", Cases[i].Type, hr);
        Size = 0;
        IMFMediaType_GetUINT64(MediaType, &MF_MT_FRAME_SIZE, &Size);
        ok(Size == (((UINT64)Cases[i].Width << 32) | Cases[i].Height), "%d: frame size 0x%I64x\n", Cases[i].Type, Size);
        IMFMediaType_Release(MediaType);
    }

    hr = MFInitVideoFormat(&Format, 1000);
    ok(FAILED(hr), "unknown format: 0x%lx\n", hr);
}

static void
TestUncompressed(void)
{
    MFVIDEOFORMAT Format;
    DWORD Value;

    ZeroMemory(&Format, sizeof(Format));
    Format.dwSize = sizeof(Format);
    Format.guidFormat = MFVideoFormat_NV12;
    Format.surfaceInfo.Format = Format.guidFormat.Data1;
    Value = MFGetUncompressedVideoFormat(&Format);
    ok(Value == MAKEFOURCC('N','V','1','2'), "NV12: %#lx\n", Value);
    Format.guidFormat = MFVideoFormat_RGB32;
    Format.surfaceInfo.Format = Format.guidFormat.Data1;
    Value = MFGetUncompressedVideoFormat(&Format);
    ok(Value == D3DFMT_X8R8G8B8, "RGB32: %#lx\n", Value);
    Format.guidFormat = MFVideoFormat_H264;
    Format.surfaceInfo.Format = Format.guidFormat.Data1;
    Value = MFGetUncompressedVideoFormat(&Format);
    ok(Value == D3DFMT_UNKNOWN, "H264: %#lx\n", Value);
    Format.guidFormat = MFMediaType_Video;
    Format.surfaceInfo.Format = Format.guidFormat.Data1;
    Value = MFGetUncompressedVideoFormat(&Format);
    ok(Value == D3DFMT_UNKNOWN, "a GUID that is no subtype: %#lx\n", Value);
}

static void
TestValidate(void)
{
    union
    {
        VIDEOINFOHEADER Info;
        VIDEOINFOHEADER2 Info2;
        MPEG1VIDEOINFO Mpeg1;
        MPEG2VIDEOINFO Mpeg2;
        MFVIDEOFORMAT Format;
        WAVEFORMATEX Wave;
        UINT8 Bytes[1024];
    } Block;
    const UINT32 InfoSize = sizeof(VIDEOINFOHEADER), Mpeg1Size = FIELD_OFFSET(MPEG1VIDEOINFO, bSequenceHeader) + 20;
    const UINT32 Mpeg2Size = FIELD_OFFSET(MPEG2VIDEOINFO, dwSequenceHeader) + 20;
    HRESULT hr;

    ZeroMemory(&Block, sizeof(Block));
    InitHeader(&Block.Info.bmiHeader, 16, 16, BI_RGB, 24);
    hr = MFValidateMediaTypeSize(FORMAT_VideoInfo, Block.Bytes, InfoSize);
    ok(hr == S_OK, "VideoInfo: 0x%lx\n", hr);
    hr = MFValidateMediaTypeSize(FORMAT_VideoInfo, Block.Bytes, InfoSize - 1);
    ok(hr == MF_E_INVALIDMEDIATYPE, "short VideoInfo: 0x%lx\n", hr);
    Block.Info.bmiHeader.biSize = 0x1000;
    hr = MFValidateMediaTypeSize(FORMAT_VideoInfo, Block.Bytes, InfoSize);
    ok(hr == MF_E_INVALIDMEDIATYPE, "VideoInfo with a long header: 0x%lx\n", hr);

    ZeroMemory(&Block, sizeof(Block));
    InitHeader(&Block.Info2.bmiHeader, 16, 16, BI_RGB, 24);
    hr = MFValidateMediaTypeSize(FORMAT_VideoInfo2, Block.Bytes, sizeof(Block.Info2));
    ok(hr == S_OK, "VideoInfo2: 0x%lx\n", hr);
    hr = MFValidateMediaTypeSize(FORMAT_VideoInfo2, Block.Bytes, sizeof(Block.Info2) - 1);
    ok(hr == MF_E_INVALIDMEDIATYPE, "short VideoInfo2: 0x%lx\n", hr);

    ZeroMemory(&Block, sizeof(Block));
    InitHeader(&Block.Mpeg1.hdr.bmiHeader, 16, 16, 0, 0);
    Block.Mpeg1.cbSequenceHeader = 20;
    hr = MFValidateMediaTypeSize(FORMAT_MPEGVideo, Block.Bytes, Mpeg1Size);
    ok(hr == S_OK, "MPEG1: 0x%lx\n", hr);
    hr = MFValidateMediaTypeSize(FORMAT_MPEGVideo, Block.Bytes, Mpeg1Size - 1);
    ok(hr == MF_E_INVALIDMEDIATYPE, "short MPEG1: 0x%lx\n", hr);

    ZeroMemory(&Block, sizeof(Block));
    InitHeader(&Block.Mpeg2.hdr.bmiHeader, 16, 16, 0, 0);
    Block.Mpeg2.cbSequenceHeader = 20;
    hr = MFValidateMediaTypeSize(FORMAT_MPEG2Video, Block.Bytes, Mpeg2Size);
    ok(hr == S_OK, "MPEG2: 0x%lx\n", hr);
    hr = MFValidateMediaTypeSize(FORMAT_MPEG2Video, Block.Bytes, Mpeg2Size - 1);
    ok(hr == MF_E_INVALIDMEDIATYPE, "short MPEG2: 0x%lx\n", hr);

    ZeroMemory(&Block, sizeof(Block));
    MFInitVideoFormat_RGB(&Block.Format, 16, 16, D3DFMT_X8R8G8B8);
    hr = MFValidateMediaTypeSize(FORMAT_MFVideoFormat, Block.Bytes, sizeof(Block.Format));
    ok(hr == S_OK, "MFVideoFormat: 0x%lx\n", hr);
    hr = MFValidateMediaTypeSize(FORMAT_MFVideoFormat, Block.Bytes, sizeof(Block.Format) - 1);
    ok(hr == MF_E_INVALIDMEDIATYPE, "short MFVideoFormat: 0x%lx\n", hr);

    ZeroMemory(&Block, sizeof(Block));
    Block.Wave.wFormatTag = WAVE_FORMAT_ADPCM;
    Block.Wave.cbSize = 32;
    hr = MFValidateMediaTypeSize(FORMAT_WaveFormatEx, Block.Bytes, sizeof(WAVEFORMATEX) + 32);
    ok(hr == S_OK, "WaveFormatEx: 0x%lx\n", hr);
    hr = MFValidateMediaTypeSize(FORMAT_WaveFormatEx, Block.Bytes, sizeof(WAVEFORMATEX) + 31);
    ok(hr == MF_E_INVALIDMEDIATYPE, "short WaveFormatEx: 0x%lx\n", hr);

    hr = MFValidateMediaTypeSize(MFMediaType_Video, Block.Bytes, sizeof(Block));
    ok(hr == MF_E_UNSUPPORTED_FORMAT, "unsupported: 0x%lx\n", hr);
}

static void
TestBitmapMediaType(void)
{
    IMFVideoMediaType *MediaType = (IMFVideoMediaType *)0xdeadbeef;
    BITMAPINFOHEADER Header;
    MASKED_HEADER Masked;
    UINT64 Value64;
    UINT32 Value;
    HRESULT hr;
    GUID Guid;

    InitHeader(&Header, 640, 480, MAKEFOURCC('Y','U','Y','2'), 16);
    hr = MFCreateVideoMediaTypeFromBitMapInfoHeader(&Header, 1, 1, MFVideoInterlace_Progressive, 0, 30, 1, 0, &MediaType);
    ok(hr == E_FAIL, "MFCreateVideoMediaTypeFromBitMapInfoHeader: 0x%lx\n", hr);

    MediaType = NULL;
    hr = MFCreateVideoMediaTypeFromBitMapInfoHeaderEx(&Header, sizeof(Header), 4, 3, MFVideoInterlace_FieldInterleavedUpperFirst,
                                                     MFVideoFlag_DigitallyProtected, 30000, 1001, 5000000, &MediaType);
    ok(hr == S_OK, "MFCreateVideoMediaTypeFromBitMapInfoHeaderEx: 0x%lx\n", hr);
    if (FAILED(hr))
        return;

    ZeroMemory(&Guid, sizeof(Guid));
    IMFVideoMediaType_GetGUID(MediaType, &MF_MT_MAJOR_TYPE, &Guid);
    ok(IsEqualGUID(&Guid, &MFMediaType_Video), "major type %s\n", wine_dbgstr_guid(&Guid));
    IMFVideoMediaType_GetGUID(MediaType, &MF_MT_SUBTYPE, &Guid);
    ok(IsEqualGUID(&Guid, &MFVideoFormat_YUY2), "subtype %s\n", wine_dbgstr_guid(&Guid));
    Value64 = 0;
    IMFVideoMediaType_GetUINT64(MediaType, &MF_MT_FRAME_SIZE, &Value64);
    ok(Value64 == (((UINT64)640 << 32) | 480), "frame size 0x%I64x\n", Value64);
    Value64 = 0;
    IMFVideoMediaType_GetUINT64(MediaType, &MF_MT_PIXEL_ASPECT_RATIO, &Value64);
    ok(Value64 == (((UINT64)4 << 32) | 3), "aspect ratio 0x%I64x\n", Value64);
    Value64 = 0;
    IMFVideoMediaType_GetUINT64(MediaType, &MF_MT_FRAME_RATE, &Value64);
    ok(Value64 == (((UINT64)30000 << 32) | 1001), "frame rate 0x%I64x\n", Value64);
    Value = 0;
    IMFVideoMediaType_GetUINT32(MediaType, &MF_MT_INTERLACE_MODE, &Value);
    ok(Value == MFVideoInterlace_FieldInterleavedUpperFirst, "interlace mode %u\n", Value);
    Value = 0;
    IMFVideoMediaType_GetUINT32(MediaType, &MF_MT_AVG_BITRATE, &Value);
    ok(Value == 5000000, "bit rate %u\n", Value);
    Value = 0;
    IMFVideoMediaType_GetUINT32(MediaType, &MF_MT_DRM_FLAGS, &Value);
    ok(Value == MFVideoDRMFlag_DigitallyProtected, "DRM flags %u\n", Value);
    IMFVideoMediaType_Release(MediaType);

    InitHeader(&Masked.Header, 64, 32, BI_BITFIELDS, 16);
    Masked.Masks[0] = 0xf800;
    Masked.Masks[1] = 0x07e0;
    Masked.Masks[2] = 0x001f;
    MediaType = NULL;
    hr = MFCreateVideoMediaTypeFromBitMapInfoHeaderEx(&Masked.Header, sizeof(Masked), 1, 1, MFVideoInterlace_Progressive,
                                                     0, 25, 1, 0, &MediaType);
    ok(hr == S_OK, "RGB565: 0x%lx\n", hr);
    if (SUCCEEDED(hr))
    {
        IMFVideoMediaType_GetGUID(MediaType, &MF_MT_SUBTYPE, &Guid);
        ok(IsEqualGUID(&Guid, &MFVideoFormat_RGB565), "RGB565 subtype %s\n", wine_dbgstr_guid(&Guid));
        IMFVideoMediaType_Release(MediaType);
    }

    hr = MFCreateVideoMediaTypeFromBitMapInfoHeaderEx(&Header, sizeof(Header) - 1, 1, 1, MFVideoInterlace_Progressive,
                                                     0, 25, 1, 0, &MediaType);
    ok(FAILED(hr), "short header: 0x%lx\n", hr);
}

static void
TestMerit(void)
{
    IMFAttributes *NotACodec;
    DWORD Merit = 0xdeadbeef;
    HRESULT hr;

    ok(MFCreateAttributes(&NotACodec, 0) == S_OK, "MFCreateAttributes failed\n");
    hr = MFGetMFTMerit((IUnknown *)NotACodec, sizeof(GUID), (const BYTE *)&MFVideoFormat_NV12, &Merit);
    ok(FAILED(hr), "an object without a certificate has the merit %#lx, 0x%lx\n", Merit, hr);
    IMFAttributes_Release(NotACodec);
}

START_TEST(VideoFormats)
{
    HRESULT hr;

    hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
    ok(hr == S_OK, "MFStartup: 0x%lx\n", hr);

    TestImageSize();
    TestColorInfo();
    TestHalfFloats();
    TestStandardFormats();
    TestUncompressed();
    TestValidate();
    TestBitmapMediaType();
    TestMerit();

    MFShutdown();
}
