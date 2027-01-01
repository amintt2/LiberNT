/*
 * PROJECT:     LiberNT Media Foundation
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Media sink that writes AVI files
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "file_sink.h"

#include "d3d9types.h"
#include "mmreg.h"

WINE_DEFAULT_DEBUG_CHANNEL(mfplat);

#define AVI_HEADER_ALIGN 2048
#define AVI_LIST_HEADER 12
#define AVI_MAX_SIZE 0xffff0000u
#define AVI_MAX_EMPTY_FRAMES 100000
#define AVI_FLAG_HAS_INDEX 0x10
#define AVI_FLAG_INTERLEAVED 0x100
#define AVI_INDEX_KEYFRAME 0x10

static const struct avi_format
{
    DWORD format; /* first field of the subtype */
    WORD bits;
    DWORD compression;
}
rgb_formats[] =
{
    { D3DFMT_R8G8B8, 24, BI_RGB },
    { D3DFMT_A8R8G8B8, 32, BI_RGB },
    { D3DFMT_X8R8G8B8, 32, BI_RGB },
    { D3DFMT_R5G6B5, 16, BI_BITFIELDS },
    { D3DFMT_X1R5G5B5, 16, BI_RGB },
},
yuv_formats[] =
{
    { MAKEFOURCC('Y','U','Y','2'), 16, MAKEFOURCC('Y','U','Y','2') },
    { MAKEFOURCC('U','Y','V','Y'), 16, MAKEFOURCC('U','Y','V','Y') },
    { MAKEFOURCC('Y','V','Y','U'), 16, MAKEFOURCC('Y','V','Y','U') },
    { MAKEFOURCC('N','V','1','2'), 12, MAKEFOURCC('N','V','1','2') },
    { MAKEFOURCC('Y','V','1','2'), 12, MAKEFOURCC('Y','V','1','2') },
    { MAKEFOURCC('I','4','2','0'), 12, MAKEFOURCC('I','4','2','0') },
    { MAKEFOURCC('I','Y','U','V'), 12, MAKEFOURCC('I','Y','U','V') },
};

static const struct avi_format *find_format(const struct avi_format *formats, unsigned int count, DWORD format)
{
    unsigned int i;

    for (i = 0; i < count; ++i)
    {
        if (formats[i].format == format)
            return &formats[i];
    }
    return NULL;
}

static BOOL get_video_format(IMFMediaType *type, struct avi_format *format, BOOL *raw)
{
    const struct avi_format *found;
    GUID subtype, base;

    if (FAILED(IMFMediaType_GetGUID(type, &MF_MT_SUBTYPE, &subtype)))
        return FALSE;
    base = MFVideoFormat_Base;
    base.Data1 = subtype.Data1;
    if (!IsEqualGUID(&base, &subtype))
        return FALSE;

    *raw = TRUE;
    if ((found = find_format(rgb_formats, ARRAY_SIZE(rgb_formats), subtype.Data1))
            || (found = find_format(yuv_formats, ARRAY_SIZE(yuv_formats), subtype.Data1)))
    {
        *format = *found;
        return TRUE;
    }
    /* Smaller values are pixel formats that a file cannot describe here. */
    if (subtype.Data1 < 0x20202020)
        return FALSE;
    *raw = FALSE;
    format->format = format->compression = subtype.Data1;
    format->bits = 24;
    return TRUE;
}

static BOOL is_rgb(const struct avi_format *format)
{
    return format->compression == BI_RGB || format->compression == BI_BITFIELDS;
}

static BOOL is_planar(const struct avi_format *format)
{
    return format->bits == 12;
}

static HRESULT avi_get_codec(IMFMediaType *media_type, enum mp4_codec *codec)
{
    UINT64 frame_size, frame_rate;
    struct avi_format format;
    WAVEFORMATEX *wave;
    UINT32 size;
    GUID major;
    BOOL raw;
    HRESULT hr;

    if (FAILED(IMFMediaType_GetGUID(media_type, &MF_MT_MAJOR_TYPE, &major)))
        return MF_E_INVALIDMEDIATYPE;
    if (IsEqualGUID(&major, &MFMediaType_Video))
    {
        if (!get_video_format(media_type, &format, &raw)
                || FAILED(IMFMediaType_GetUINT64(media_type, &MF_MT_FRAME_SIZE, &frame_size))
                || !(frame_size >> 32) || !(UINT32)frame_size
                || frame_size >> 32 > 0x7fff || (UINT32)frame_size > 0x7fff
                || (is_planar(&format) && frame_size & 1)
                || FAILED(IMFMediaType_GetUINT64(media_type, &MF_MT_FRAME_RATE, &frame_rate))
                || !(frame_rate >> 32) || !(UINT32)frame_rate)
            return MF_E_INVALIDMEDIATYPE;
        *codec = SINK_CODEC_AVI_VIDEO;
        return S_OK;
    }
    if (IsEqualGUID(&major, &MFMediaType_Audio))
    {
        if (FAILED(hr = MFCreateWaveFormatExFromMFMediaType(media_type, &wave, &size, 0)))
            return hr;
        hr = wave->nBlockAlign && wave->nSamplesPerSec ? S_OK : MF_E_INVALIDMEDIATYPE;
        CoTaskMemFree(wave);
        *codec = SINK_CODEC_AVI_AUDIO;
        return hr;
    }
    return MF_E_INVALIDMEDIATYPE;
}

static void put_u16(struct mp4_buffer *buffer, WORD value)
{
    mp4_put_bytes(buffer, &value, sizeof(value));
}

static void put_u32(struct mp4_buffer *buffer, DWORD value)
{
    mp4_put_bytes(buffer, &value, sizeof(value));
}

static SIZE_T begin_chunk(struct mp4_buffer *buffer, const char *id, const char *type)
{
    SIZE_T start = buffer->size;

    mp4_put_bytes(buffer, id, 4);
    put_u32(buffer, 0);
    if (type)
        mp4_put_bytes(buffer, type, 4);
    return start;
}

static void end_chunk(struct mp4_buffer *buffer, SIZE_T start)
{
    DWORD size;

    if (buffer->failed)
        return;
    size = buffer->size - start - 8;
    memcpy(buffer->data + start + 4, &size, sizeof(size));
    if (size & 1)
        mp4_put_bytes(buffer, NULL, 1);
}

/* Width and height have at most 15 bits, so the size in bytes fits, but not the size in bits. */
static UINT32 get_image_size(const struct avi_format *format, BOOL raw, UINT32 width, UINT32 height)
{
    if (!raw)
        return width * height * 3;
    if (is_rgb(format))
        return (width * format->bits / 8 + 3 & ~3) * height;
    return (UINT64)(width + 1 & ~1) * height * format->bits / 8;
}

static void put_video_stream(struct stream_sink *stream, struct mp4_buffer *buffer)
{
    static const DWORD masks[] = { 0xf800, 0x07e0, 0x001f };
    UINT32 width, height, extra_size = 0;
    UINT64 frame_size = 0, rate = 0;
    struct avi_format format = { 0 };
    BYTE *extra = NULL;
    BOOL raw = TRUE;
    SIZE_T chunk;

    get_video_format(stream->type, &format, &raw);
    IMFMediaType_GetUINT64(stream->type, &MF_MT_FRAME_SIZE, &frame_size);
    IMFMediaType_GetUINT64(stream->type, &MF_MT_FRAME_RATE, &rate);
    width = frame_size >> 32;
    height = (UINT32)frame_size;
    if (!raw)
        IMFMediaType_GetAllocatedBlob(stream->type, &MF_MT_USER_DATA, &extra, &extra_size);

    chunk = begin_chunk(buffer, "strh", "vids");
    if (is_rgb(&format))
        mp4_put_bytes(buffer, "DIB ", 4);
    else
        put_u32(buffer, format.compression);
    put_u32(buffer, 0);
    put_u32(buffer, 0);
    put_u32(buffer, 0);
    put_u32(buffer, (UINT32)rate);
    put_u32(buffer, rate >> 32);
    put_u32(buffer, 0);
    put_u32(buffer, stream->sample_count);
    put_u32(buffer, stream->max_sample_size);
    put_u32(buffer, ~0u);
    put_u32(buffer, 0);
    put_u16(buffer, 0);
    put_u16(buffer, 0);
    put_u16(buffer, width);
    put_u16(buffer, height);
    end_chunk(buffer, chunk);

    chunk = begin_chunk(buffer, "strf", NULL);
    put_u32(buffer, sizeof(BITMAPINFOHEADER) + extra_size);
    put_u32(buffer, width);
    put_u32(buffer, height);
    put_u16(buffer, 1);
    put_u16(buffer, format.bits);
    put_u32(buffer, format.compression);
    put_u32(buffer, get_image_size(&format, raw, width, height));
    mp4_put_bytes(buffer, NULL, 4 * sizeof(DWORD));
    if (format.compression == BI_BITFIELDS)
        mp4_put_bytes(buffer, masks, sizeof(masks));
    if (extra_size)
        mp4_put_bytes(buffer, extra, extra_size);
    end_chunk(buffer, chunk);
    CoTaskMemFree(extra);
}

static BOOL has_constant_rate(const WAVEFORMATEX *wave)
{
    return wave->wFormatTag == WAVE_FORMAT_PCM || wave->wFormatTag == WAVE_FORMAT_IEEE_FLOAT
            || wave->wFormatTag == WAVE_FORMAT_EXTENSIBLE || wave->wFormatTag == WAVE_FORMAT_ALAW
            || wave->wFormatTag == WAVE_FORMAT_MULAW || (wave->wFormatTag == WAVE_FORMAT_MPEGLAYER3 && wave->nBlockAlign == 1);
}

static void put_audio_stream(struct stream_sink *stream, struct mp4_buffer *buffer)
{
    WAVEFORMATEX *wave;
    UINT32 size, packet;
    BOOL constant;
    SIZE_T chunk;

    if (FAILED(MFCreateWaveFormatExFromMFMediaType(stream->type, &wave, &size, 0)))
    {
        buffer->failed = TRUE;
        return;
    }
    constant = has_constant_rate(wave);
    /* The other formats have one packet of a fixed duration in every chunk. */
    if (FAILED(IMFMediaType_GetUINT32(stream->type, &MF_MT_AUDIO_SAMPLES_PER_BLOCK, &packet)) || !packet)
        packet = wave->wFormatTag == WAVE_FORMAT_MPEGLAYER3 ? 1152 : 1024;

    chunk = begin_chunk(buffer, "strh", "auds");
    put_u32(buffer, 0);
    put_u32(buffer, 0);
    put_u32(buffer, 0);
    put_u32(buffer, 0);
    put_u32(buffer, constant ? wave->nBlockAlign : packet);
    put_u32(buffer, constant ? wave->nAvgBytesPerSec : wave->nSamplesPerSec);
    put_u32(buffer, 0);
    put_u32(buffer, constant ? stream->data_size / wave->nBlockAlign : stream->sample_count);
    put_u32(buffer, stream->max_sample_size);
    put_u32(buffer, ~0u);
    put_u32(buffer, constant ? wave->nBlockAlign : 0);
    mp4_put_bytes(buffer, NULL, 4 * sizeof(WORD));
    end_chunk(buffer, chunk);

    chunk = begin_chunk(buffer, "strf", NULL);
    mp4_put_bytes(buffer, wave, size);
    end_chunk(buffer, chunk);
    CoTaskMemFree(wave);
}

/* Everything before the first frame. The size only depends on the media types. */
static HRESULT build_header(struct media_sink *media_sink, UINT64 file_size, struct mp4_buffer *buffer)
{
    DWORD streams = 0, frames = 0, frame_time = 0, biggest = 0, size;
    SIZE_T header, list, chunk;
    struct stream_sink *stream;
    UINT64 frame_rate, dimensions = 0, rate = 0;
    UINT32 value;

    LIST_FOR_EACH_ENTRY(stream, &media_sink->stream_sinks, struct stream_sink, entry)
    {
        streams++;
        biggest = max(biggest, stream->max_sample_size);
        if (stream->codec == SINK_CODEC_AVI_AUDIO)
        {
            if (SUCCEEDED(IMFMediaType_GetUINT32(stream->type, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, &value)))
                rate += value;
            continue;
        }
        frames = stream->sample_count;
        IMFMediaType_GetUINT64(stream->type, &MF_MT_FRAME_SIZE, &dimensions);
        if (SUCCEEDED(IMFMediaType_GetUINT64(stream->type, &MF_MT_FRAME_RATE, &frame_rate))
                && frame_rate >> 32 && (UINT32)frame_rate)
        {
            frame_time = min((UINT64)1000000 * (UINT32)frame_rate / (frame_rate >> 32), MAXDWORD);
            rate += min((UINT64)stream->max_sample_size * (frame_rate >> 32) / (UINT32)frame_rate, 0x7fffffff);
        }
    }

    mp4_put_bytes(buffer, "RIFF", 4);
    put_u32(buffer, file_size - 8);
    mp4_put_bytes(buffer, "AVI ", 4);
    header = begin_chunk(buffer, "LIST", "hdrl");
    chunk = begin_chunk(buffer, "avih", NULL);
    put_u32(buffer, frame_time);
    put_u32(buffer, min(rate, MAXDWORD));
    put_u32(buffer, 0);
    put_u32(buffer, AVI_FLAG_HAS_INDEX | AVI_FLAG_INTERLEAVED);
    put_u32(buffer, frames);
    put_u32(buffer, 0);
    put_u32(buffer, streams);
    put_u32(buffer, biggest);
    put_u32(buffer, dimensions >> 32);
    put_u32(buffer, (UINT32)dimensions);
    mp4_put_bytes(buffer, NULL, 4 * sizeof(DWORD));
    end_chunk(buffer, chunk);
    LIST_FOR_EACH_ENTRY(stream, &media_sink->stream_sinks, struct stream_sink, entry)
    {
        list = begin_chunk(buffer, "LIST", "strl");
        if (stream->codec == SINK_CODEC_AVI_AUDIO)
            put_audio_stream(stream, buffer);
        else
            put_video_stream(stream, buffer);
        end_chunk(buffer, list);
    }
    end_chunk(buffer, header);

    size = (buffer->size + 8 + AVI_LIST_HEADER + AVI_HEADER_ALIGN - 1) / AVI_HEADER_ALIGN * AVI_HEADER_ALIGN;
    chunk = begin_chunk(buffer, "JUNK", NULL);
    mp4_put_bytes(buffer, NULL, size - AVI_LIST_HEADER - buffer->size);
    end_chunk(buffer, chunk);
    return buffer->failed ? E_OUTOFMEMORY : S_OK;
}

static HRESULT avi_write_header(struct media_sink *media_sink)
{
    struct mp4_buffer buffer = { 0 };
    HRESULT hr;

    if (list_empty(&media_sink->stream_sinks))
        return MF_E_INVALIDREQUEST;
    if (SUCCEEDED(hr = build_header(media_sink, 8, &buffer)))
    {
        media_sink->mdat_offset = buffer.size;
        begin_chunk(&buffer, "LIST", "movi");
        hr = buffer.failed ? E_OUTOFMEMORY : media_sink_write(media_sink, 0, buffer.data, buffer.size);
        media_sink->write_offset = buffer.size;
    }
    free(buffer.data);
    return hr;
}

static void get_chunk_id(struct media_sink *media_sink, struct stream_sink *stream, char *id)
{
    struct avi_format format;
    struct stream_sink *other;
    unsigned int index = 0;
    BOOL raw = FALSE;

    LIST_FOR_EACH_ENTRY(other, &media_sink->stream_sinks, struct stream_sink, entry)
    {
        if (other == stream)
            break;
        index++;
    }
    id[0] = '0' + index / 10;
    id[1] = '0' + index % 10;
    if (stream->codec == SINK_CODEC_AVI_AUDIO)
        memcpy(id + 2, "wb", 2);
    else
        memcpy(id + 2, get_video_format(stream->type, &format, &raw) && raw ? "db" : "dc", 2);
}

static UINT64 get_index_size(struct media_sink *media_sink)
{
    struct stream_sink *stream;
    UINT64 size = 8;

    LIST_FOR_EACH_ENTRY(stream, &media_sink->stream_sinks, struct stream_sink, entry)
        size += (UINT64)stream->sample_count * 16;
    return size;
}

static HRESULT write_chunk(struct media_sink *media_sink, struct stream_sink *stream, IMFSample *sample,
        const BYTE *data, DWORD size, BOOL sync)
{
    struct mp4_buffer buffer = { 0 };
    SIZE_T chunk;
    char id[4];
    HRESULT hr;

    if (media_sink->write_offset + size + 9 + get_index_size(media_sink) + 16 > AVI_MAX_SIZE)
        return HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
    get_chunk_id(media_sink, stream, id);
    chunk = begin_chunk(&buffer, id, NULL);
    if (size)
        mp4_put_bytes(&buffer, data, size);
    end_chunk(&buffer, chunk);
    if (buffer.failed)
        hr = E_OUTOFMEMORY;
    else if (SUCCEEDED(hr = media_sink_write(media_sink, media_sink->write_offset, buffer.data, buffer.size))
            && SUCCEEDED(hr = stream_sink_add_sample(stream, sample, media_sink->write_offset, size, sync)))
        media_sink->write_offset += buffer.size;
    free(buffer.data);
    return hr;
}

/* A file has no times: frames that are missing are written as empty chunks to keep picture and sound together. */
static HRESULT fill_gap(struct media_sink *media_sink, struct stream_sink *stream, IMFSample *sample)
{
    UINT64 rate, target;
    LONGLONG time;
    HRESULT hr = S_OK;

    if (FAILED(IMFSample_GetSampleTime(sample, &time)))
        return S_OK;
    if (!media_sink->has_start_time)
    {
        media_sink->start_time = time;
        media_sink->has_start_time = TRUE;
    }
    if (time <= media_sink->start_time || stream->codec != SINK_CODEC_AVI_VIDEO
            || FAILED(IMFMediaType_GetUINT64(stream->type, &MF_MT_FRAME_RATE, &rate)))
        return S_OK;

    target = (double)(time - media_sink->start_time) * (rate >> 32) / ((double)MF_TIMESCALE * (UINT32)rate) + 0.5;
    if (target > stream->sample_count + AVI_MAX_EMPTY_FRAMES)
    {
        WARN("Ignoring a gap up to frame %s.\n", wine_dbgstr_longlong(target));
        return S_OK;
    }
    while (SUCCEEDED(hr) && stream->sample_count < target)
        hr = write_chunk(media_sink, stream, sample, NULL, 0, FALSE);
    return hr;
}

/* The rows of a picture in a file start at the bottom and have a multiple of four bytes. */
static HRESULT copy_picture(struct stream_sink *stream, const struct avi_format *format, const BYTE *data, DWORD length,
        BYTE **out, DWORD *out_size)
{
    UINT32 width, height, row, stride, y, value;
    UINT64 frame_size;
    LONG signed_stride;

    if (FAILED(IMFMediaType_GetUINT64(stream->type, &MF_MT_FRAME_SIZE, &frame_size)))
        return MF_E_INVALIDMEDIATYPE;
    width = frame_size >> 32;
    height = (UINT32)frame_size;
    row = width * format->bits / 8;
    if (SUCCEEDED(IMFMediaType_GetUINT32(stream->type, &MF_MT_DEFAULT_STRIDE, &value)) && value)
        signed_stride = (LONG)value;
    else
        signed_stride = -(LONG)(row + 3 & ~3);
    stride = abs(signed_stride);
    if (stride < row || (UINT64)stride * (height - 1) + row > length)
        return MF_E_BUFFERTOOSMALL;

    *out_size = (row + 3 & ~3) * height;
    if (!(*out = calloc(1, *out_size)))
        return E_OUTOFMEMORY;
    for (y = 0; y < height; ++y)
        memcpy(*out + (row + 3 & ~3) * y, data + (SIZE_T)stride * (signed_stride > 0 ? height - 1 - y : y), row);
    return S_OK;
}

static void copy_rows(BYTE *dst, const BYTE *src, UINT32 stride, UINT32 row, UINT32 rows)
{
    UINT32 y;

    for (y = 0; y < rows; ++y)
        memcpy(dst + (SIZE_T)row * y, src + (SIZE_T)stride * y, row);
}

/* A file describes YUV pictures without space between the rows. The rows start at the top. */
static HRESULT copy_yuv_picture(struct stream_sink *stream, const struct avi_format *format, const BYTE *data, DWORD length,
        BYTE **out, DWORD *out_size)
{
    UINT32 height, row, stride, value, chroma_row = 0, chroma_stride = 0, chroma_rows = 0;
    UINT64 frame_size, needed;

    if (FAILED(IMFMediaType_GetUINT64(stream->type, &MF_MT_FRAME_SIZE, &frame_size)))
        return MF_E_INVALIDMEDIATYPE;
    height = (UINT32)frame_size;
    row = (UINT32)(frame_size >> 32) + 1 & ~1;
    if (!is_planar(format))
        row *= 2;
    stride = row;
    if (SUCCEEDED(IMFMediaType_GetUINT32(stream->type, &MF_MT_DEFAULT_STRIDE, &value)) && value)
        stride = value;
    if ((LONG)stride < (LONG)row)
        return MF_E_INVALIDMEDIATYPE;

    if (format->compression == MAKEFOURCC('N','V','1','2'))
    {
        chroma_row = row;
        chroma_stride = stride;
        chroma_rows = height / 2;
    }
    else if (is_planar(format))
    {
        /* Two planes, one after the other */
        if (stride & 1)
            return MF_E_INVALIDMEDIATYPE;
        chroma_row = row / 2;
        chroma_stride = stride / 2;
        chroma_rows = height;
    }

    *out_size = row * height + chroma_row * chroma_rows;
    if (chroma_rows)
        needed = (UINT64)stride * height + (UINT64)chroma_stride * (chroma_rows - 1) + chroma_row;
    else
        needed = (UINT64)stride * (height - 1) + row;
    if (needed > length)
    {
        /* The buffer of a surface is locked without the space between its rows. */
        if (length != *out_size)
            return MF_E_BUFFERTOOSMALL;
        stride = row;
        chroma_stride = chroma_row;
    }

    if (!(*out = malloc(*out_size)))
        return E_OUTOFMEMORY;
    copy_rows(*out, data, stride, row, height);
    copy_rows(*out + (SIZE_T)row * height, data + (SIZE_T)stride * height, chroma_stride, chroma_row, chroma_rows);
    return S_OK;
}

static HRESULT avi_process(struct media_sink *media_sink, struct stream_sink *stream, IMFSample *sample)
{
    struct avi_format format;
    IMFMediaBuffer *buffer;
    BYTE *data, *copy = NULL;
    DWORD length, size;
    BOOL raw = FALSE;
    HRESULT hr;

    if (FAILED(hr = fill_gap(media_sink, stream, sample)))
        return hr;
    if (FAILED(hr = IMFSample_ConvertToContiguousBuffer(sample, &buffer)))
        return hr;
    if (SUCCEEDED(hr = IMFMediaBuffer_Lock(buffer, &data, NULL, &length)))
    {
        size = length;
        if (stream->codec == SINK_CODEC_AVI_VIDEO && get_video_format(stream->type, &format, &raw) && raw)
        {
            if (is_rgb(&format))
                hr = copy_picture(stream, &format, data, length, &copy, &size);
            else
                hr = copy_yuv_picture(stream, &format, data, length, &copy, &size);
        }
        if (SUCCEEDED(hr))
            hr = write_chunk(media_sink, stream, sample, copy ? copy : data, size, raw
                    || stream->codec == SINK_CODEC_AVI_AUDIO || format.format == MAKEFOURCC('M','J','P','G'));
        free(copy);
        IMFMediaBuffer_Unlock(buffer);
    }
    IMFMediaBuffer_Release(buffer);
    return hr;
}

static HRESULT build_index(struct media_sink *media_sink, struct mp4_buffer *buffer)
{
    struct stream_sink *stream, *next;
    SIZE_T *positions, chunk;
    unsigned int index, next_index;
    char id[4];

    if (!(positions = calloc(list_count(&media_sink->stream_sinks), sizeof(*positions))))
        return E_OUTOFMEMORY;
    chunk = begin_chunk(buffer, "idx1", NULL);
    for (;;)
    {
        const struct mp4_sample *sample;

        next = NULL;
        index = next_index = 0;
        LIST_FOR_EACH_ENTRY(stream, &media_sink->stream_sinks, struct stream_sink, entry)
        {
            if (positions[index] < stream->sample_count && (!next
                    || stream->samples[positions[index]].offset < next->samples[positions[next_index]].offset))
            {
                next = stream;
                next_index = index;
            }
            index++;
        }
        if (!next)
            break;
        sample = &next->samples[positions[next_index]++];
        get_chunk_id(media_sink, next, id);
        mp4_put_bytes(buffer, id, sizeof(id));
        put_u32(buffer, sample->sync ? AVI_INDEX_KEYFRAME : 0);
        put_u32(buffer, sample->offset - media_sink->mdat_offset - 8);
        put_u32(buffer, sample->size);
    }
    end_chunk(buffer, chunk);
    free(positions);
    return buffer->failed ? E_OUTOFMEMORY : S_OK;
}

static HRESULT avi_finalize(struct media_sink *media_sink)
{
    struct mp4_buffer index = { 0 }, header = { 0 };
    DWORD movie_size = media_sink->write_offset - media_sink->mdat_offset - 8;
    HRESULT hr;

    if (SUCCEEDED(hr = build_index(media_sink, &index)))
        hr = media_sink_write(media_sink, media_sink->write_offset, index.data, index.size);
    if (SUCCEEDED(hr))
    {
        media_sink->write_offset += index.size;
        hr = build_header(media_sink, media_sink->write_offset, &header);
    }
    /* The media types were changed after the start. */
    if (SUCCEEDED(hr) && header.size != media_sink->mdat_offset)
        hr = MF_E_INVALIDMEDIATYPE;
    if (SUCCEEDED(hr) && SUCCEEDED(hr = media_sink_write(media_sink, 0, header.data, header.size))
            && SUCCEEDED(hr = media_sink_write(media_sink, media_sink->mdat_offset + 4, (BYTE *)&movie_size, sizeof(movie_size))))
        hr = IMFByteStream_Flush(media_sink->bytestream);
    free(index.data);
    free(header.data);
    return hr;
}

static const struct container_ops avi_ops =
{
    avi_get_codec,
    avi_write_header,
    avi_process,
    avi_finalize,
    100,
};

static BOOL has_major_type(IMFMediaType *type, const GUID *major)
{
    GUID guid;

    return !type || (SUCCEEDED(IMFMediaType_GetMajorType(type, &guid)) && IsEqualGUID(&guid, major));
}

HRESULT avi_sink_create(IMFByteStream *bytestream, IMFMediaType *video_type, IMFMediaType *audio_type, IMFMediaSink **out)
{
    if (!has_major_type(video_type, &MFMediaType_Video) || !has_major_type(audio_type, &MFMediaType_Audio))
        return MF_E_INVALIDMEDIATYPE;
    return file_sink_create(&avi_ops, bytestream, video_type, audio_type, out);
}
