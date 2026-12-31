/*
 * PROJECT:     LiberNT Wine DMO compatibility layer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Read WAVE files when the optional FFmpeg codecs are not installed
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "reactos.h"
#include "mmreg.h"

#define TICKS_PER_SECOND 10000000
#define MAX_FORMAT_SIZE 0x10000

typedef struct _WAVE_CHUNK
{
    UINT32 Id;
    UINT32 Size;
} WAVE_CHUNK;

typedef struct _WAVE_DEMUXER
{
    struct stream_context *Context;
    UINT64 DataStart;
    UINT64 DataSize;
    UINT64 DataPosition;
    UINT32 BytesPerSecond;
    UINT32 FormatSize;
    WAVEFORMATEX *Format;
} WAVE_DEMUXER;

static WAVE_DEMUXER *GetWave(struct winedmo_demuxer Demuxer)
{
    return (WAVE_DEMUXER *)(UINT_PTR)Demuxer.handle;
}

static NTSTATUS WaveReadBytes(WAVE_DEMUXER *Wave, void *Buffer, ULONG Size, ULONG *Read)
{
    struct winedmo_stream *Stream = (struct winedmo_stream *)(UINT_PTR)Wave->Context->stream;
    struct stream_context *Context = Wave->Context;
    ULONG Offset, Step;
    NTSTATUS Status;

    for (*Read = 0; *Read < Size; *Read += Step)
    {
        /* The stream may return less than it was asked for. Only nothing at all is its end. */
        Offset = Context->position % Context->capacity;
        while (Offset >= Context->size)
        {
            Step = Context->capacity - Context->size;
            Status = Stream->p_read(Stream, Context->buffer + Context->size, &Step);
            if (Status)
                return Status;
            if (!Step)
                return STATUS_SUCCESS;
            Context->size += Step;
        }
        Step = min(Size - *Read, Context->size - Offset);
        memcpy((BYTE *)Buffer + *Read, Context->buffer + Offset, Step);
        Context->position += Step;
        if (!(Context->position % Context->capacity))
            Context->size = 0;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS WaveReadExact(WAVE_DEMUXER *Wave, void *Buffer, ULONG Size)
{
    NTSTATUS Status;
    ULONG Read;

    Status = WaveReadBytes(Wave, Buffer, Size, &Read);
    if (!Status && Read != Size)
        Status = STATUS_UNSUCCESSFUL;
    return Status;
}

static NTSTATUS WaveMoveTo(WAVE_DEMUXER *Wave, UINT64 Position)
{
    struct winedmo_stream *Stream = (struct winedmo_stream *)(UINT_PTR)Wave->Context->stream;
    struct stream_context *Context = Wave->Context;
    UINT64 Block = Position - Position % Context->capacity, Target = Block;
    BYTE Skipped[256];
    NTSTATUS Status;

    if (Block != Context->position - Context->position % Context->capacity)
    {
        if (Stream->p_seek)
        {
            Status = Stream->p_seek(Stream, &Target);
            if (Status || Target != Block)
                return Status ? Status : STATUS_UNSUCCESSFUL;
            Context->size = 0;
        }
        else if (Position < Context->position)
        {
            return STATUS_NOT_SUPPORTED;
        }
        else
        {
            while (Context->position < Block)
            {
                Status = WaveReadExact(Wave, Skipped, min(Block - Context->position, sizeof(Skipped)));
                if (Status)
                    return Status;
            }
        }
    }
    Context->position = Position;
    return STATUS_SUCCESS;
}

static INT64 WaveTime(const WAVE_DEMUXER *Wave, UINT64 Bytes)
{
    return Bytes / Wave->BytesPerSecond * TICKS_PER_SECOND +
           Bytes % Wave->BytesPerSecond * TICKS_PER_SECOND / Wave->BytesPerSecond;
}

static NTSTATUS WaveReadFormat(WAVE_DEMUXER *Wave, UINT32 Size)
{
    WAVEFORMATEX *Format;
    NTSTATUS Status;

    if (Wave->Format || Size < sizeof(PCMWAVEFORMAT) || Size > MAX_FORMAT_SIZE)
        return STATUS_UNSUCCESSFUL;
    Wave->FormatSize = max(Size, sizeof(*Format));
    Wave->Format = Format = calloc(1, Wave->FormatSize);
    if (!Format)
        return STATUS_NO_MEMORY;
    Status = WaveReadExact(Wave, Format, Size);
    if (Status)
        return Status;

    if (!Format->nChannels || !Format->nSamplesPerSec || !Format->nBlockAlign)
        return STATUS_UNSUCCESSFUL;
    Format->cbSize = min(Format->cbSize, Wave->FormatSize - sizeof(*Format));
    if (Format->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
        Format->cbSize < sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX))
    {
        return STATUS_UNSUCCESSFUL;
    }
    if (Format->wFormatTag == WAVE_FORMAT_PCM || Format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT ||
        (Format->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
         (IsEqualGUID(&((WAVEFORMATEXTENSIBLE *)Format)->SubFormat, &MFAudioFormat_PCM) ||
          IsEqualGUID(&((WAVEFORMATEXTENSIBLE *)Format)->SubFormat, &MFAudioFormat_Float))))
    {
        if ((UINT64)Format->nSamplesPerSec * Format->nBlockAlign > MAXDWORD)
            return STATUS_UNSUCCESSFUL;
        Format->nAvgBytesPerSec = Format->nSamplesPerSec * Format->nBlockAlign;
    }
    Wave->BytesPerSecond = Format->nAvgBytesPerSec;
    return Wave->BytesPerSecond ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
}

static NTSTATUS WaveReadHeader(WAVE_DEMUXER *Wave)
{
    UINT64 End, Next;
    WAVE_CHUNK Chunk;
    NTSTATUS Status;
    UINT32 Type;

    Status = WaveReadExact(Wave, &Chunk, sizeof(Chunk));
    if (!Status)
        Status = WaveReadExact(Wave, &Type, sizeof(Type));
    if (Status)
        return Status;
    if (Chunk.Id != FOURCC_RIFF || Type != mmioFOURCC('W', 'A', 'V', 'E'))
        return STATUS_UNSUCCESSFUL;

    /* No chunk reaches past the RIFF chunk or the file. The length is ~0 when it is not known. */
    End = min(sizeof(Chunk) + (UINT64)Chunk.Size, Wave->Context->length);

    for (;;)
    {
        if (Wave->Context->position + sizeof(Chunk) > End)
            return STATUS_UNSUCCESSFUL;
        Status = WaveReadExact(Wave, &Chunk, sizeof(Chunk));
        if (Status)
            return Status;
        if (Chunk.Id == mmioFOURCC('d', 'a', 't', 'a'))
            break;
        if (Chunk.Size > End - Wave->Context->position)
            return STATUS_UNSUCCESSFUL;
        Next = Wave->Context->position + Chunk.Size + (Chunk.Size & 1);
        if (Chunk.Id == mmioFOURCC('f', 'm', 't', ' '))
        {
            Status = WaveReadFormat(Wave, Chunk.Size);
            if (Status)
                return Status;
        }
        Status = WaveMoveTo(Wave, Next);
        if (Status)
            return Status;
    }
    if (!Wave->Format)
        return STATUS_UNSUCCESSFUL;

    Wave->DataStart = Wave->Context->position;
    Wave->DataSize = min(Chunk.Size, End - Wave->DataStart);
    Wave->DataSize -= Wave->DataSize % Wave->Format->nBlockAlign;
    return STATUS_SUCCESS;
}

NTSTATUS wave_demuxer_check(void *Arguments)
{
    struct demuxer_check_params *Params = Arguments;

    return strcmp(Params->mime_type, "audio/wav") ? STATUS_NOT_SUPPORTED : STATUS_SUCCESS;
}

NTSTATUS wave_demuxer_create(void *Arguments)
{
    struct demuxer_create_params *Params = Arguments;
    WAVE_DEMUXER *Wave;
    NTSTATUS Status;

    Wave = calloc(1, sizeof(*Wave));
    if (!Wave)
        return STATUS_NO_MEMORY;
    Wave->Context = Params->context;
    Status = WaveReadHeader(Wave);
    if (Status)
    {
        free(Wave->Format);
        free(Wave);
        return Status;
    }

    Params->demuxer.handle = (UINT_PTR)Wave;
    Params->stream_count = 1;
    Params->duration = WaveTime(Wave, Wave->DataSize);
    strcpy(Params->mime_type, "audio/wav");
    return STATUS_SUCCESS;
}

NTSTATUS wave_demuxer_destroy(void *Arguments)
{
    struct demuxer_destroy_params *Params = Arguments;
    WAVE_DEMUXER *Wave = GetWave(Params->demuxer);

    Params->context = Wave->Context;
    free(Wave->Format);
    free(Wave);
    return STATUS_SUCCESS;
}

NTSTATUS wave_demuxer_read(void *Arguments)
{
    struct demuxer_read_params *Params = Arguments;
    WAVE_DEMUXER *Wave = GetWave(Params->demuxer);
    UINT32 BlockAlign = Wave->Format->nBlockAlign;
    struct sample *Sample = &Params->sample;
    UINT64 Size = min(Sample->size, MAXLONG);
    NTSTATUS Status;
    ULONG Read;

    if (Wave->DataPosition >= Wave->DataSize)
        return STATUS_END_OF_FILE;
    if (Size < BlockAlign)
    {
        Sample->size = BlockAlign;
        return STATUS_BUFFER_TOO_SMALL;
    }
    Size = min(Size - Size % BlockAlign, Wave->DataSize - Wave->DataPosition);

    Status = WaveMoveTo(Wave, Wave->DataStart + Wave->DataPosition);
    if (!Status)
        Status = WaveReadBytes(Wave, (void *)(UINT_PTR)Sample->data, Size, &Read);
    if (Status)
        return Status;
    Read -= Read % BlockAlign;
    if (!Read)
    {
        Wave->DataSize = Wave->DataPosition;
        return STATUS_END_OF_FILE;
    }

    Sample->size = Read;
    Sample->dts = INT64_MIN;
    Sample->pts = WaveTime(Wave, Wave->DataPosition);
    Wave->DataPosition += Read;
    Sample->duration = WaveTime(Wave, Wave->DataPosition) - Sample->pts;
    Sample->flags = SAMPLE_FLAG_SYNC_POINT;
    Params->stream = 0;
    return STATUS_SUCCESS;
}

NTSTATUS wave_demuxer_seek(void *Arguments)
{
    struct demuxer_seek_params *Params = Arguments;
    WAVE_DEMUXER *Wave = GetWave(Params->demuxer);
    UINT64 Time = max(Params->timestamp, 0), Position = Wave->DataSize;

    if (Time < WaveTime(Wave, Wave->DataSize))
    {
        Position = Time / TICKS_PER_SECOND * Wave->BytesPerSecond +
                   Time % TICKS_PER_SECOND * Wave->BytesPerSecond / TICKS_PER_SECOND;
        Position -= Position % Wave->Format->nBlockAlign;
    }
    Wave->DataPosition = Position;
    return WaveMoveTo(Wave, Wave->DataStart + Position);
}

NTSTATUS wave_demuxer_stream_lang(void *Arguments)
{
    UNREFERENCED_PARAMETER(Arguments);
    return STATUS_NOT_FOUND;
}

NTSTATUS wave_demuxer_stream_name(void *Arguments)
{
    UNREFERENCED_PARAMETER(Arguments);
    return STATUS_NOT_FOUND;
}

NTSTATUS wave_demuxer_stream_type(void *Arguments)
{
    struct demuxer_stream_type_params *Params = Arguments;
    WAVE_DEMUXER *Wave = GetWave(Params->demuxer);
    UINT32 Capacity = Params->media_type.format_size;

    Params->media_type.major = MFMediaType_Audio;
    Params->media_type.format_size = Wave->FormatSize;
    if (Capacity < Wave->FormatSize)
        return STATUS_BUFFER_TOO_SMALL;
    memcpy(Params->media_type.format, Wave->Format, Wave->FormatSize);
    return STATUS_SUCCESS;
}
