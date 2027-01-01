/*
 * PROJECT:     LiberNT Media Foundation
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Video format blocks: sizes, colour information, half floats and conversions
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS

#include "mfplat_private.h"
#include "ks.h"
#include "ksmedia.h"
#include "strmif.h"
#include "amvideo.h"
#include "dvdmedia.h"
#include "uuids.h"
#include "dxva2api.h"
#include "wine/debug.h"

WINE_DEFAULT_DEBUG_CHANNEL(mfplat);

DEFINE_MEDIATYPE_GUID(MFVideoFormat_RGB1, D3DFMT_A1);
DEFINE_MEDIATYPE_GUID(MFVideoFormat_RGB4, MAKEFOURCC('4','P','x','x'));

struct mpeg_stream_type
{
    DWORD stream_id;
    DWORD reserved;
    AM_MEDIA_TYPE media_type;
    BYTE format[1];
};

struct mpeg_system_type
{
    DWORD bit_rate;
    DWORD stream_count;
    struct mpeg_stream_type streams[1];
};

#define DV_INFO_SIZE (8 * sizeof(DWORD))

static BOOL subtype_from_fourcc(DWORD fourcc, GUID *subtype)
{
    BOOL yuv;

    *subtype = MFVideoFormat_Base;
    subtype->Data1 = fourcc;
    return mf_format_get_stride(subtype, 16, &yuv) != 0;
}

/* MFCalculateImageSize() works with 32 bits. In every format 32 pixels fill whole blocks and whole DWORDs, and two rows
   hold whole chroma samples, so that the sizes of such parts add up to the size of the picture. */
static HRESULT image_size_from_subtype(const GUID *subtype, UINT32 width, UINT32 height, UINT64 *image_size)
{
    UINT32 block, rest;
    UINT64 rows;
    HRESULT hr;

    if (FAILED(hr = MFCalculateImageSize(subtype, 32, 2, &block))
            || FAILED(hr = MFCalculateImageSize(subtype, width % 32, 2, &rest)))
        return hr;
    rows = (UINT64)(width / 32) * block + rest;
    if (rows / 2 > MAXDWORD)
        return E_INVALIDARG;
    *image_size = rows * height / 2;
    return S_OK;
}

static BOOL bitmap_masks_valid(const BITMAPINFOHEADER *header, UINT32 size)
{
    return size >= sizeof(*header) + 3 * sizeof(DWORD)
            && (header->biSize == sizeof(*header) || header->biSize >= sizeof(*header) + 3 * sizeof(DWORD));
}

static HRESULT bitmap_get_subtype(const BITMAPINFOHEADER *header, UINT32 size, GUID *subtype)
{
    const DWORD *masks = (const DWORD *)(header + 1);

    switch (header->biCompression)
    {
        case BI_RGB:
            switch (header->biBitCount)
            {
                case 1: *subtype = MFVideoFormat_RGB1; return S_OK;
                case 4: *subtype = MFVideoFormat_RGB4; return S_OK;
                case 8: *subtype = MFVideoFormat_RGB8; return S_OK;
                case 16: *subtype = MFVideoFormat_RGB555; return S_OK;
                case 24: *subtype = MFVideoFormat_RGB24; return S_OK;
                case 32: *subtype = MFVideoFormat_RGB32; return S_OK;
            }
            return MF_E_INVALIDMEDIATYPE;

        case BI_BITFIELDS:
            if (!bitmap_masks_valid(header, size))
                return E_INVALIDARG;
            if (header->biBitCount == 16 && masks[0] == 0xf800 && masks[1] == 0x07e0 && masks[2] == 0x001f)
                *subtype = MFVideoFormat_RGB565;
            else if (header->biBitCount == 16 && masks[0] == 0x7c00 && masks[1] == 0x03e0 && masks[2] == 0x001f)
                *subtype = MFVideoFormat_RGB555;
            else if (header->biBitCount == 32 && masks[0] == 0xff0000 && masks[1] == 0xff00 && masks[2] == 0xff)
                *subtype = MFVideoFormat_RGB32;
            else
                return MF_E_INVALIDMEDIATYPE;
            return S_OK;

        case BI_RLE8:
        case BI_RLE4:
        case BI_JPEG:
        case BI_PNG:
            return MF_E_INVALIDMEDIATYPE;
    }

    *subtype = MFVideoFormat_Base;
    subtype->Data1 = header->biCompression;
    return S_OK;
}

static BOOL bitmap_header_valid(const BITMAPINFOHEADER *header, UINT32 size)
{
    return header && size >= sizeof(*header) && header->biSize >= sizeof(*header) && header->biSize <= size
            && header->biWidth > 0 && header->biHeight && header->biHeight != MINLONG;
}

/***********************************************************************
 *      MFCalculateBitmapImageSize (mfplat.@)
 */
HRESULT WINAPI MFCalculateBitmapImageSize(const BITMAPINFOHEADER *header, UINT32 size, UINT32 *image_size, BOOL *known)
{
    UINT32 width, height;
    UINT64 total;
    GUID subtype;

    TRACE("%p, %u, %p, %p.\n", header, size, image_size, known);

    if (!image_size || !bitmap_header_valid(header, size))
        return E_INVALIDARG;

    width = header->biWidth;
    height = abs(header->biHeight);

    switch (header->biCompression)
    {
        case BI_BITFIELDS:
            if (!bitmap_masks_valid(header, size) || (header->biBitCount != 16 && header->biBitCount != 32))
                return E_INVALIDARG;
            break;

        case BI_RGB:
            if (header->biBitCount != 1 && header->biBitCount != 4 && header->biBitCount != 8 && header->biBitCount != 16
                    && header->biBitCount != 24 && header->biBitCount != 32)
                return E_INVALIDARG;
            break;

        case BI_RLE8:
        case BI_RLE4:
        case BI_JPEG:
        case BI_PNG:
            return E_INVALIDARG;

        default:
            if (subtype_from_fourcc(header->biCompression, &subtype))
            {
                if (FAILED(image_size_from_subtype(&subtype, width, height, &total)) || total > MAXDWORD)
                    return E_INVALIDARG;
                *image_size = total;
                if (known) *known = TRUE;
                return S_OK;
            }
    }

    total = (((UINT64)width * header->biBitCount + 31) / 32) * 4;
    if (total > MAXDWORD || (total *= height) > MAXDWORD)
        return E_INVALIDARG;

    *image_size = total;
    if (known) *known = header->biCompression == BI_RGB || header->biCompression == BI_BITFIELDS;
    return S_OK;
}

/***********************************************************************
 *      MFConvertColorInfoFromDXVA (mfplat.@)
 */
HRESULT WINAPI MFConvertColorInfoFromDXVA(MFVIDEOFORMAT *format, DWORD dxva_info)
{
    DXVA2_ExtendedFormat info;

    TRACE("%p, %#lx.\n", format, dxva_info);

    if (!format)
        return E_POINTER;

    info.value = dxva_info;
    format->videoInfo.SourceChromaSubsampling = info.VideoChromaSubsampling;
    format->videoInfo.NominalRange = info.NominalRange;
    format->videoInfo.TransferMatrix = info.VideoTransferMatrix;
    format->videoInfo.SourceLighting = info.VideoLighting;
    format->videoInfo.ColorPrimaries = info.VideoPrimaries;
    format->videoInfo.TransferFunction = info.VideoTransferFunction;

    return S_OK;
}

static WORD float_to_half(float value)
{
    UINT32 bits, mantissa, shift, rest, half;
    WORD sign, result;
    int exponent;

    memcpy(&bits, &value, sizeof(bits));
    sign = (bits >> 16) & 0x8000;
    exponent = (int)((bits >> 23) & 0xff) - 127 + 15;
    mantissa = bits & 0x7fffff;

    if (exponent == 0xff - 127 + 15)
        return sign | 0x7c00 | (mantissa ? 0x200 | (mantissa >> 13) : 0);
    if (exponent >= 31)
        return sign | 0x7c00;
    if (exponent < -10)
        return sign;

    if (exponent > 0)
    {
        shift = 13;
        result = (exponent << 10) | (mantissa >> 13);
    }
    else
    {
        mantissa |= 0x800000;
        shift = 14 - exponent;
        result = mantissa >> shift;
    }

    /* A carry out of the mantissa correctly moves to the next exponent. */
    rest = mantissa & ((1u << shift) - 1);
    half = 1u << (shift - 1);
    if (rest > half || (rest == half && (result & 1)))
        result++;

    return sign | result;
}

static float half_to_float(WORD value)
{
    UINT32 sign = (UINT32)(value & 0x8000) << 16, mantissa = value & 0x3ff, bits;
    int exponent = (value >> 10) & 0x1f;
    float result;

    if (exponent == 31)
        bits = sign | 0x7f800000 | (mantissa << 13);
    else if (exponent)
        bits = sign | ((exponent - 15 + 127) << 23) | (mantissa << 13);
    else if (mantissa)
    {
        for (exponent = 1; !(mantissa & 0x400); exponent--)
            mantissa <<= 1;
        bits = sign | ((exponent - 15 + 127) << 23) | ((mantissa & 0x3ff) << 13);
    }
    else
        bits = sign;

    memcpy(&result, &bits, sizeof(result));
    return result;
}

/***********************************************************************
 *      MFConvertToFP16Array (mfplat.@)
 */
HRESULT WINAPI MFConvertToFP16Array(WORD *dst, const float *src, DWORD count)
{
    DWORD i;

    TRACE("%p, %p, %lu.\n", dst, src, count);

    if (!dst || !src)
        return E_POINTER;

    for (i = 0; i < count; ++i)
        dst[i] = float_to_half(src[i]);

    return S_OK;
}

/***********************************************************************
 *      MFConvertFromFP16Array (mfplat.@)
 */
HRESULT WINAPI MFConvertFromFP16Array(float *dst, const WORD *src, DWORD count)
{
    DWORD i;

    TRACE("%p, %p, %lu.\n", dst, src, count);

    if (!dst || !src)
        return E_POINTER;

    for (i = 0; i < count; ++i)
        dst[i] = half_to_float(src[i]);

    return S_OK;
}

/***********************************************************************
 *      MFGetUncompressedVideoFormat (mfplat.@)
 */
DWORD WINAPI MFGetUncompressedVideoFormat(const MFVIDEOFORMAT *format)
{
    GUID subtype;

    TRACE("%p.\n", format);

    if (!format || !subtype_from_fourcc(format->guidFormat.Data1, &subtype)
            || !IsEqualGUID(&subtype, &format->guidFormat))
        return D3DFMT_UNKNOWN;

    return subtype.Data1;
}

/***********************************************************************
 *      MFInitVideoFormat (mfplat.@)
 */
HRESULT WINAPI MFInitVideoFormat(MFVIDEOFORMAT *format, MFStandardVideoFormat type)
{
    static const struct
    {
        WORD width, height;
        DWORD rate_num, rate_den;
        WORD aspect_x, aspect_y;
        BYTE interlace, primaries, transfer, matrix;
    }
    formats[] =
    {
#define NTSC(interlace) 720, 480, 30000, 1001, 10, 11, interlace, \
        MFVideoPrimaries_SMPTE170M, MFVideoTransFunc_709, MFVideoTransferMatrix_BT601
#define PAL(interlace) 720, 576, 25, 1, 12, 11, interlace, \
        MFVideoPrimaries_EBU3213, MFVideoTransFunc_709, MFVideoTransferMatrix_BT601
        [MFStdVideoFormat_NTSC]         = { NTSC(MFVideoInterlace_FieldInterleavedLowerFirst) },
        [MFStdVideoFormat_PAL]          = { PAL(MFVideoInterlace_FieldInterleavedUpperFirst) },
        [MFStdVideoFormat_DVD_NTSC]     = { NTSC(MFVideoInterlace_MixedInterlaceOrProgressive) },
        [MFStdVideoFormat_DVD_PAL]      = { PAL(MFVideoInterlace_MixedInterlaceOrProgressive) },
        [MFStdVideoFormat_DV_PAL]       = { PAL(MFVideoInterlace_FieldInterleavedLowerFirst) },
        [MFStdVideoFormat_DV_NTSC]      = { NTSC(MFVideoInterlace_FieldInterleavedLowerFirst) },
        [MFStdVideoFormat_ATSC_SD480i]  = { NTSC(MFVideoInterlace_FieldInterleavedLowerFirst) },
        [MFStdVideoFormat_ATSC_HD1080i] = { 1920, 1080, 30000, 1001, 1, 1, MFVideoInterlace_FieldInterleavedUpperFirst,
                MFVideoPrimaries_BT709, MFVideoTransFunc_709, MFVideoTransferMatrix_BT709 },
        [MFStdVideoFormat_ATSC_HD720p]  = { 1280, 720, 60000, 1001, 1, 1, MFVideoInterlace_Progressive,
                MFVideoPrimaries_BT709, MFVideoTransFunc_709, MFVideoTransferMatrix_BT709 },
#undef NTSC
#undef PAL
    };

    TRACE("%p, %d.\n", format, type);

    if (!format || type <= MFStdVideoFormat_reserved || (unsigned int)type >= ARRAY_SIZE(formats))
        return E_INVALIDARG;

    /* TODO: the subtype that Windows chooses is not documented, guidFormat stays GUID_NULL. */
    memset(format, 0, sizeof(*format));
    format->dwSize = sizeof(*format);
    format->videoInfo.dwWidth = formats[type].width;
    format->videoInfo.dwHeight = formats[type].height;
    format->videoInfo.PixelAspectRatio.Numerator = formats[type].aspect_x;
    format->videoInfo.PixelAspectRatio.Denominator = formats[type].aspect_y;
    format->videoInfo.InterlaceMode = formats[type].interlace;
    format->videoInfo.TransferFunction = formats[type].transfer;
    format->videoInfo.ColorPrimaries = formats[type].primaries;
    format->videoInfo.TransferMatrix = formats[type].matrix;
    format->videoInfo.NominalRange = MFNominalRange_16_235;
    format->videoInfo.FramesPerSecond.Numerator = formats[type].rate_num;
    format->videoInfo.FramesPerSecond.Denominator = formats[type].rate_den;
    format->videoInfo.GeometricAperture.Area.cx = formats[type].width;
    format->videoInfo.GeometricAperture.Area.cy = formats[type].height;
    format->videoInfo.MinimumDisplayAperture = format->videoInfo.GeometricAperture;

    return S_OK;
}

static BOOL bitmap_block_fits(const BITMAPINFOHEADER *header, UINT32 size)
{
    UINT64 required = header->biSize;

    if (header->biSize < sizeof(*header))
        return FALSE;
    if (header->biCompression == BI_BITFIELDS && header->biSize == sizeof(*header))
        required += 3 * sizeof(DWORD);
    required += (UINT64)header->biClrUsed * sizeof(RGBQUAD);
    return required <= size;
}

static BOOL mpeg_streams_fit(const UINT8 *block, UINT32 size)
{
    const struct mpeg_system_type *system = (const struct mpeg_system_type *)block;
    UINT32 offset = offsetof(struct mpeg_system_type, streams), i;
    const UINT32 header_size = offsetof(struct mpeg_stream_type, format);
    UINT64 next;

    if (size < offset)
        return FALSE;

    for (i = 0; i < system->stream_count; ++i)
    {
        const struct mpeg_stream_type *stream = (const struct mpeg_stream_type *)(block + offset);

        if (size - offset < header_size || stream->media_type.cbFormat > size - offset - header_size)
            return FALSE;
        next = (offset + (UINT64)header_size + stream->media_type.cbFormat + 7) & ~(UINT64)7;
        offset = min(next, size);
    }

    return TRUE;
}

/***********************************************************************
 *      MFValidateMediaTypeSize (mfplat.@)
 */
HRESULT WINAPI MFValidateMediaTypeSize(GUID type, UINT8 *block, UINT32 size)
{
    BOOL valid;

    TRACE("%s, %p, %u.\n", debugstr_guid(&type), block, size);

    if (IsEqualGUID(&type, &FORMAT_VideoInfo))
    {
        const UINT32 offset = offsetof(VIDEOINFOHEADER, bmiHeader);
        valid = block && size >= sizeof(VIDEOINFOHEADER)
                && bitmap_block_fits(&((VIDEOINFOHEADER *)block)->bmiHeader, size - offset);
    }
    else if (IsEqualGUID(&type, &FORMAT_VideoInfo2))
    {
        const UINT32 offset = offsetof(VIDEOINFOHEADER2, bmiHeader);
        valid = block && size >= sizeof(VIDEOINFOHEADER2)
                && bitmap_block_fits(&((VIDEOINFOHEADER2 *)block)->bmiHeader, size - offset);
    }
    else if (IsEqualGUID(&type, &FORMAT_MPEGVideo))
    {
        const UINT32 offset = offsetof(MPEG1VIDEOINFO, bSequenceHeader);
        valid = block && size >= offset && ((MPEG1VIDEOINFO *)block)->cbSequenceHeader <= size - offset;
    }
    else if (IsEqualGUID(&type, &FORMAT_MPEG2Video))
    {
        const UINT32 offset = offsetof(MPEG2VIDEOINFO, dwSequenceHeader);
        valid = block && size >= offset && ((MPEG2VIDEOINFO *)block)->cbSequenceHeader <= size - offset;
    }
    else if (IsEqualGUID(&type, &FORMAT_MFVideoFormat))
    {
        const MFVIDEOFORMAT *format = (const MFVIDEOFORMAT *)block;
        valid = block && size >= sizeof(*format) && format->dwSize >= sizeof(*format) && format->dwSize <= size
                && format->surfaceInfo.PaletteEntries
                <= (format->dwSize - offsetof(MFVIDEOFORMAT, surfaceInfo.Palette)) / sizeof(MFPaletteEntry);
    }
    else if (IsEqualGUID(&type, &FORMAT_WaveFormatEx))
    {
        valid = block && size >= sizeof(WAVEFORMATEX)
                && ((WAVEFORMATEX *)block)->cbSize <= size - sizeof(WAVEFORMATEX);
    }
    else if (IsEqualGUID(&type, &FORMAT_DvInfo))
        valid = block && size >= DV_INFO_SIZE;
    else if (IsEqualGUID(&type, &FORMAT_MPEGStreams))
        valid = block && mpeg_streams_fit(block, size);
    else
        return MF_E_UNSUPPORTED_FORMAT;

    return valid ? S_OK : MF_E_INVALIDMEDIATYPE;
}

/***********************************************************************
 *      MFCreateVideoMediaTypeFromBitMapInfoHeader (mfplat.@)
 */
HRESULT WINAPI MFCreateVideoMediaTypeFromBitMapInfoHeader(const BITMAPINFOHEADER *header, DWORD aspect_x, DWORD aspect_y,
        MFVideoInterlaceMode interlace_mode, QWORD video_flags, QWORD rate_num, QWORD rate_den, DWORD max_bitrate,
        IMFVideoMediaType **ret)
{
    TRACE("%p, %p.\n", header, ret);

    /* Documented as not implemented on Windows. */
    return E_FAIL;
}

static HRESULT set_media_type_video_flags(IMFMediaType *media_type, QWORD flags)
{
    HRESULT hr = S_OK;
    UINT32 value;

    if ((value = flags & MFVideoFlag_PAD_TO_Mask))
        hr = IMFMediaType_SetUINT32(media_type, &MF_MT_PAD_CONTROL_FLAGS, value);
    if (SUCCEEDED(hr) && (value = flags & MFVideoFlag_SrcContentHintMask))
        hr = IMFMediaType_SetUINT32(media_type, &MF_MT_SOURCE_CONTENT_HINT, value >> 2);
    if (SUCCEEDED(hr) && (value = flags & (MFVideoFlag_AnalogProtected | MFVideoFlag_DigitallyProtected)))
        hr = IMFMediaType_SetUINT32(media_type, &MF_MT_DRM_FLAGS, value >> 5);
    if (SUCCEEDED(hr) && (flags & MFVideoFlag_PanScanEnabled))
        hr = IMFMediaType_SetUINT32(media_type, &MF_MT_PAN_SCAN_ENABLED, 1);

    return hr;
}

/***********************************************************************
 *      MFCreateVideoMediaTypeFromBitMapInfoHeaderEx (mfplat.@)
 */
HRESULT WINAPI MFCreateVideoMediaTypeFromBitMapInfoHeaderEx(const BITMAPINFOHEADER *header, UINT32 size, DWORD aspect_x,
        DWORD aspect_y, MFVideoInterlaceMode interlace_mode, QWORD video_flags, DWORD rate_num, DWORD rate_den,
        DWORD max_bitrate, IMFVideoMediaType **ret)
{
    const UINT32 offset = offsetof(VIDEOINFOHEADER, bmiHeader);
    IMFMediaType *media_type;
    VIDEOINFOHEADER *info;
    GUID subtype;
    HRESULT hr;

    TRACE("%p, %u, %lu, %lu, %d, %I64x, %lu, %lu, %lu, %p.\n", header, size, aspect_x, aspect_y, interlace_mode,
            video_flags, rate_num, rate_den, max_bitrate, ret);

    if (!ret || !bitmap_header_valid(header, size) || size > MAXDWORD - offset)
        return E_INVALIDARG;
    if (FAILED(hr = bitmap_get_subtype(header, size, &subtype)))
        return hr;
    if (header->biCompression == BI_BITFIELDS)
        size = sizeof(*header);

    if (!(info = calloc(1, offset + size)))
        return E_OUTOFMEMORY;
    memcpy(&info->bmiHeader, header, size);
    if (header->biCompression == BI_BITFIELDS)
        info->bmiHeader.biSize = sizeof(*header);
    info->dwBitRate = max_bitrate;

    if (SUCCEEDED(hr = MFCreateMediaType(&media_type)))
    {
        hr = MFInitMediaTypeFromVideoInfoHeader(media_type, info, offset + size, &subtype);
        if (SUCCEEDED(hr) && aspect_x && aspect_y)
            hr = IMFMediaType_SetUINT64(media_type, &MF_MT_PIXEL_ASPECT_RATIO, ((UINT64)aspect_x << 32) | aspect_y);
        if (SUCCEEDED(hr) && rate_num && rate_den)
            hr = IMFMediaType_SetUINT64(media_type, &MF_MT_FRAME_RATE, ((UINT64)rate_num << 32) | rate_den);
        if (SUCCEEDED(hr) && interlace_mode != MFVideoInterlace_Unknown)
            hr = IMFMediaType_SetUINT32(media_type, &MF_MT_INTERLACE_MODE, interlace_mode);
        if (SUCCEEDED(hr))
            hr = set_media_type_video_flags(media_type, video_flags);
        if (SUCCEEDED(hr))
            hr = IMFMediaType_QueryInterface(media_type, &IID_IMFVideoMediaType, (void **)ret);
        IMFMediaType_Release(media_type);
    }

    free(info);
    return hr;
}

/***********************************************************************
 *      MFGetMFTMerit (mfplat.@)
 */
HRESULT WINAPI MFGetMFTMerit(IUnknown *transform, UINT32 verifier_size, const BYTE *verifier, DWORD *merit)
{
    TRACE("%p, %u, %p, %p.\n", transform, verifier_size, verifier, merit);

    if (!transform || !verifier || !verifier_size || !merit)
        return E_INVALIDARG;

    /* TODO: read the merit of a codec whose device has an Output Protection Manager certificate. */
    return MF_E_INVALID_CODEC_MERIT;
}
