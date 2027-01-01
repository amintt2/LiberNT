/*
 * PROJECT:     LiberNT Media Foundation
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Parts shared by the media sinks that write files
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include "mfsrcsnk_private.h"

#include "wine/list.h"

#define MF_TIMESCALE 10000000

struct mp4_buffer
{
    BYTE *data;
    SIZE_T size;
    SIZE_T capacity;
    BOOL failed;
};

struct mp4_sample
{
    UINT64 offset;
    UINT32 size;
    LONGLONG time;
    LONGLONG decode_time; /* the time without a decode timestamp */
    LONGLONG duration;
    BOOL has_time;
    BOOL has_duration;
    BOOL sync;
};

enum mp4_codec
{
    MP4_CODEC_H264,
    MP4_CODEC_AAC,
    SINK_CODEC_PACKETS, /* written as they come */
    SINK_CODEC_AVI_VIDEO,
    SINK_CODEC_AVI_AUDIO,
};

struct media_sink;

struct stream_sink
{
    IMFStreamSink IMFStreamSink_iface;
    IMFMediaTypeHandler IMFMediaTypeHandler_iface;
    LONG refcount;
    DWORD id;

    IMFMediaType *type;
    struct media_sink *media_sink;
    IMFMediaEventQueue *event_queue;
    BOOL removed;
    enum mp4_codec codec;

    struct mp4_sample *samples;
    SIZE_T sample_count;
    SIZE_T sample_capacity;
    UINT64 data_size;
    UINT32 max_sample_size;

    /* Fragmented files keep the samples until a fragment is complete. */
    struct mp4_buffer pending;
    UINT64 decode_time;
    LONGLONG last_decode_time;
    BOOL has_decode_time;

    BYTE *sps;
    UINT32 sps_size;
    BYTE *pps;
    UINT32 pps_size;
    BYTE *asc;
    UINT32 asc_size;

    struct list entry;
};

struct container_ops
{
    HRESULT (*get_codec)(IMFMediaType *media_type, enum mp4_codec *codec);
    HRESULT (*write_header)(struct media_sink *media_sink);
    HRESULT (*process)(struct media_sink *media_sink, struct stream_sink *stream, IMFSample *sample);
    HRESULT (*finalize)(struct media_sink *media_sink);
    unsigned int max_streams;
};

struct media_sink
{
    IMFFinalizableMediaSink IMFFinalizableMediaSink_iface;
    IMFMediaEventGenerator IMFMediaEventGenerator_iface;
    IMFClockStateSink IMFClockStateSink_iface;
    IMFGetService IMFGetService_iface;
    LONG refcount;
    CRITICAL_SECTION cs;

    enum
    {
        STATE_OPENED,
        STATE_STARTED,
        STATE_STOPPED,
        STATE_PAUSED,
        STATE_FINALIZED,
        STATE_SHUTDOWN,
    } state;

    IMFByteStream *bytestream;
    IMFMediaEventQueue *event_queue;
    IMFPresentationClock *clock;

    BOOL header_written;
    QWORD mdat_offset;
    QWORD write_offset;

    struct list stream_sinks;

    const struct container_ops *ops;
    LONGLONG start_time;
    BOOL has_start_time;
    BOOL movie_written;
    UINT32 fragment_count;
    HRESULT write_error; /* a file that is written from start to end cannot repeat a write */
};

void mp4_put_bytes(struct mp4_buffer *buffer, const void *data, SIZE_T size);
HRESULT media_sink_write(struct media_sink *media_sink, QWORD offset, const BYTE *data, ULONG size);
HRESULT stream_sink_add_sample(struct stream_sink *stream, IMFSample *sample, UINT64 offset, UINT32 size, BOOL sync);
HRESULT file_sink_create(const struct container_ops *ops, IMFByteStream *bytestream, IMFMediaType *video_type,
        IMFMediaType *audio_type, IMFMediaSink **out);
