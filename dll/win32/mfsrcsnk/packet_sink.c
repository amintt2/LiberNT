/*
 * PROJECT:     LiberNT Media Foundation
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Media sinks for sound formats whose packets follow each other without a container
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "file_sink.h"

#define ADTS_HEADER_SIZE 7
#define ADTS_MAX_FRAME 0x1fff

static BOOL is_audio_type(IMFMediaType *media_type, GUID *subtype)
{
    GUID major;

    return SUCCEEDED(IMFMediaType_GetGUID(media_type, &MF_MT_MAJOR_TYPE, &major)) && IsEqualGUID(&major, &MFMediaType_Audio)
            && SUCCEEDED(IMFMediaType_GetGUID(media_type, &MF_MT_SUBTYPE, subtype));
}

static HRESULT mp3_get_codec(IMFMediaType *media_type, enum mp4_codec *codec)
{
    GUID subtype;

    if (!is_audio_type(media_type, &subtype) || !IsEqualGUID(&subtype, &MFAudioFormat_MP3))
        return MF_E_INVALIDMEDIATYPE;
    *codec = SINK_CODEC_PACKETS;
    return S_OK;
}

static HRESULT ac3_get_codec(IMFMediaType *media_type, enum mp4_codec *codec)
{
    GUID subtype;

    if (!is_audio_type(media_type, &subtype)
            || (!IsEqualGUID(&subtype, &MFAudioFormat_Dolby_AC3) && !IsEqualGUID(&subtype, &MFAudioFormat_Dolby_DDPlus)))
        return MF_E_INVALIDMEDIATYPE;
    *codec = SINK_CODEC_PACKETS;
    return S_OK;
}

static HRESULT adts_get_codec(IMFMediaType *media_type, enum mp4_codec *codec)
{
    UINT32 payload = 0;
    GUID subtype;

    if (!is_audio_type(media_type, &subtype) || !IsEqualGUID(&subtype, &MFAudioFormat_AAC))
        return MF_E_INVALIDMEDIATYPE;
    IMFMediaType_GetUINT32(media_type, &MF_MT_AAC_PAYLOAD_TYPE, &payload);
    if (payload > 1)
        return MF_E_INVALIDMEDIATYPE;
    *codec = payload ? SINK_CODEC_PACKETS : MP4_CODEC_AAC;
    return S_OK;
}

static HRESULT packet_write_header(struct media_sink *media_sink)
{
    return S_OK;
}

static HRESULT adts_make_header(struct stream_sink *stream, DWORD length, BYTE *header)
{
    BYTE object_type, rate_index, channels;

    if (stream->asc_size < 2)
        return MF_E_INVALIDMEDIATYPE;
    object_type = stream->asc[0] >> 3;
    rate_index = (stream->asc[0] & 7) << 1 | stream->asc[1] >> 7;
    channels = stream->asc[1] >> 3 & 0xf;
    /* ADTS only has room for the four basic profiles, a listed rate and seven channel layouts. */
    if (!object_type || object_type > 4 || rate_index > 12 || channels > 7)
        return MF_E_INVALIDMEDIATYPE;
    length += ADTS_HEADER_SIZE;
    if (length > ADTS_MAX_FRAME)
        return MF_E_INVALID_STREAM_DATA;

    header[0] = 0xff;
    header[1] = 0xf1;
    header[2] = (object_type - 1) << 6 | rate_index << 2 | channels >> 2;
    header[3] = (channels & 3) << 6 | length >> 11;
    header[4] = length >> 3;
    header[5] = (length & 7) << 5 | 0x1f;
    header[6] = 0xfc;
    return S_OK;
}

static HRESULT packet_process(struct media_sink *media_sink, struct stream_sink *stream, IMFSample *sample)
{
    BYTE header[ADTS_HEADER_SIZE], *data;
    IMFMediaBuffer *buffer;
    ULONG written;
    DWORD length;
    HRESULT hr;

    if (FAILED(hr = IMFSample_ConvertToContiguousBuffer(sample, &buffer)))
        return hr;
    if (SUCCEEDED(hr = IMFMediaBuffer_Lock(buffer, &data, NULL, &length)))
    {
        /* These sinks also write to streams that cannot seek. */
        if (length && stream->codec == MP4_CODEC_AAC && SUCCEEDED(hr = adts_make_header(stream, length, header)))
        {
            hr = IMFByteStream_Write(media_sink->bytestream, header, sizeof(header), &written);
            if (SUCCEEDED(hr) && written != sizeof(header))
                hr = E_FAIL;
        }
        if (length && SUCCEEDED(hr))
        {
            hr = IMFByteStream_Write(media_sink->bytestream, data, length, &written);
            if (SUCCEEDED(hr) && written != length)
                hr = E_FAIL;
        }
        IMFMediaBuffer_Unlock(buffer);
    }
    IMFMediaBuffer_Release(buffer);
    return hr;
}

static HRESULT packet_finalize(struct media_sink *media_sink)
{
    return IMFByteStream_Flush(media_sink->bytestream);
}

static const struct container_ops mp3_ops = { mp3_get_codec, packet_write_header, packet_process, packet_finalize, 1 };
static const struct container_ops ac3_ops = { ac3_get_codec, packet_write_header, packet_process, packet_finalize, 1 };
static const struct container_ops adts_ops = { adts_get_codec, packet_write_header, packet_process, packet_finalize, 1 };

HRESULT mp3_sink_create(IMFByteStream *bytestream, IMFMediaType *audio_type, IMFMediaSink **out)
{
    IMFMediaType *default_type;
    HRESULT hr;

    if (audio_type)
        return file_sink_create(&mp3_ops, bytestream, NULL, audio_type, out);

    /* MFCreateMP3MediaSink has no type argument: the caller sets the rest through the type handler. */
    if (FAILED(hr = MFCreateMediaType(&default_type)))
        return hr;
    if (SUCCEEDED(hr = IMFMediaType_SetGUID(default_type, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio))
            && SUCCEEDED(hr = IMFMediaType_SetGUID(default_type, &MF_MT_SUBTYPE, &MFAudioFormat_MP3)))
        hr = file_sink_create(&mp3_ops, bytestream, NULL, default_type, out);
    IMFMediaType_Release(default_type);
    return hr;
}

HRESULT ac3_sink_create(IMFByteStream *bytestream, IMFMediaType *audio_type, IMFMediaSink **out)
{
    return file_sink_create(&ac3_ops, bytestream, NULL, audio_type, out);
}

HRESULT adts_sink_create(IMFByteStream *bytestream, IMFMediaType *audio_type, IMFMediaSink **out)
{
    return file_sink_create(&adts_ops, bytestream, NULL, audio_type, out);
}
