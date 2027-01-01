/*
 * PROJECT:     LiberNT Media Foundation
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Transcode profiles, the transcode sink and topologies that encode a source into a file
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>

#define COBJMACROS

#include "windef.h"
#include "winbase.h"
#include "initguid.h"
#include "mf_private.h"
#include "wine/mfinternal.h"
#include "icodecapi.h"
#include "codecapi.h"

WINE_DEFAULT_DEBUG_CHANNEL(mfplat);

enum profile_part
{
    PROFILE_AUDIO,
    PROFILE_VIDEO,
    PROFILE_CONTAINER,
    PROFILE_PARTS
};

struct transcode_profile
{
    IMFTranscodeProfile IMFTranscodeProfile_iface;
    LONG refcount;
    SRWLOCK lock;
    IMFAttributes *parts[PROFILE_PARTS];
};

static struct transcode_profile *impl_from_IMFTranscodeProfile(IMFTranscodeProfile *iface)
{
    return CONTAINING_RECORD(iface, struct transcode_profile, IMFTranscodeProfile_iface);
}

static HRESULT WINAPI profile_QueryInterface(IMFTranscodeProfile *iface, REFIID riid, void **out)
{
    TRACE("%p, %s, %p.\n", iface, debugstr_guid(riid), out);

    if (!IsEqualIID(riid, &IID_IMFTranscodeProfile) && !IsEqualIID(riid, &IID_IUnknown))
    {
        *out = NULL;
        return E_NOINTERFACE;
    }
    *out = iface;
    IMFTranscodeProfile_AddRef(iface);
    return S_OK;
}

static ULONG WINAPI profile_AddRef(IMFTranscodeProfile *iface)
{
    return InterlockedIncrement(&impl_from_IMFTranscodeProfile(iface)->refcount);
}

static ULONG WINAPI profile_Release(IMFTranscodeProfile *iface)
{
    struct transcode_profile *profile = impl_from_IMFTranscodeProfile(iface);
    ULONG refcount = InterlockedDecrement(&profile->refcount);
    unsigned int i;

    if (!refcount)
    {
        for (i = 0; i < PROFILE_PARTS; ++i)
        {
            if (profile->parts[i])
                IMFAttributes_Release(profile->parts[i]);
        }
        free(profile);
    }
    return refcount;
}

static HRESULT profile_set_part(IMFTranscodeProfile *iface, enum profile_part part, IMFAttributes *attributes)
{
    struct transcode_profile *profile = impl_from_IMFTranscodeProfile(iface);
    IMFAttributes *copy = NULL, *old;
    HRESULT hr;

    TRACE("%p, part %u, %p.\n", iface, part, attributes);

    if (attributes)
    {
        if (FAILED(hr = MFCreateAttributes(&copy, 0)))
            return hr;
        if (FAILED(hr = IMFAttributes_CopyAllItems(attributes, copy)))
        {
            IMFAttributes_Release(copy);
            return hr;
        }
    }

    AcquireSRWLockExclusive(&profile->lock);
    old = profile->parts[part];
    profile->parts[part] = copy;
    ReleaseSRWLockExclusive(&profile->lock);
    if (old)
        IMFAttributes_Release(old);
    return S_OK;
}

static HRESULT profile_get_part(IMFTranscodeProfile *iface, enum profile_part part, IMFAttributes **attributes)
{
    struct transcode_profile *profile = impl_from_IMFTranscodeProfile(iface);

    TRACE("%p, part %u, %p.\n", iface, part, attributes);

    if (!attributes)
        return E_POINTER;

    AcquireSRWLockShared(&profile->lock);
    if ((*attributes = profile->parts[part]))
        IMFAttributes_AddRef(*attributes);
    ReleaseSRWLockShared(&profile->lock);
    return S_OK;
}

static HRESULT WINAPI profile_SetAudioAttributes(IMFTranscodeProfile *iface, IMFAttributes *attributes)
{
    return profile_set_part(iface, PROFILE_AUDIO, attributes);
}

static HRESULT WINAPI profile_GetAudioAttributes(IMFTranscodeProfile *iface, IMFAttributes **attributes)
{
    return profile_get_part(iface, PROFILE_AUDIO, attributes);
}

static HRESULT WINAPI profile_SetVideoAttributes(IMFTranscodeProfile *iface, IMFAttributes *attributes)
{
    return profile_set_part(iface, PROFILE_VIDEO, attributes);
}

static HRESULT WINAPI profile_GetVideoAttributes(IMFTranscodeProfile *iface, IMFAttributes **attributes)
{
    return profile_get_part(iface, PROFILE_VIDEO, attributes);
}

static HRESULT WINAPI profile_SetContainerAttributes(IMFTranscodeProfile *iface, IMFAttributes *attributes)
{
    return profile_set_part(iface, PROFILE_CONTAINER, attributes);
}

static HRESULT WINAPI profile_GetContainerAttributes(IMFTranscodeProfile *iface, IMFAttributes **attributes)
{
    return profile_get_part(iface, PROFILE_CONTAINER, attributes);
}

static const IMFTranscodeProfileVtbl profile_vtbl =
{
    profile_QueryInterface,
    profile_AddRef,
    profile_Release,
    profile_SetAudioAttributes,
    profile_GetAudioAttributes,
    profile_SetVideoAttributes,
    profile_GetVideoAttributes,
    profile_SetContainerAttributes,
    profile_GetContainerAttributes,
};

/***********************************************************************
 *      MFCreateTranscodeProfile (mf.@)
 */
HRESULT WINAPI MFCreateTranscodeProfile(IMFTranscodeProfile **out)
{
    struct transcode_profile *profile;

    TRACE("%p.\n", out);

    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!(profile = calloc(1, sizeof(*profile))))
        return E_OUTOFMEMORY;
    profile->IMFTranscodeProfile_iface.lpVtbl = &profile_vtbl;
    profile->refcount = 1;
    InitializeSRWLock(&profile->lock);
    *out = &profile->IMFTranscodeProfile_iface;
    return S_OK;
}

static const struct container
{
    const GUID *type;
    const CLSID *sink;
    DWORD video_id;
    DWORD audio_id;
}
containers[] =
{
    { &MFTranscodeContainerType_MPEG4, &CLSID_MFMPEG4SinkClassFactory, 1, 2 },
    { &MFTranscodeContainerType_FMPEG4, &CLSID_MFFMPEG4SinkClassFactory, 1, 2 },
    { &MFTranscodeContainerType_3GP, &CLSID_MF3GPSinkClassFactory, 1, 2 },
    { &MFTranscodeContainerType_AVI, &CLSID_MFAVISinkClassFactory, 1, 2 },
    { &MFTranscodeContainerType_MP3, &CLSID_MFMP3SinkClassFactory, 0, 1 },
    { &MFTranscodeContainerType_WAVE, &CLSID_MFWAVESinkClassFactory, 0, 1 },
    { &MFTranscodeContainerType_ADTS, &CLSID_MFADTSSinkClassFactory, 0, 1 },
    { &MFTranscodeContainerType_AC3, &CLSID_MFAC3SinkClassFactory, 0, 1 },
};

static HRESULT profile_get_container(IMFTranscodeProfile *profile, const struct container **container)
{
    IMFAttributes *attributes;
    unsigned int i;
    HRESULT hr;
    GUID type;

    if (FAILED(hr = IMFTranscodeProfile_GetContainerAttributes(profile, &attributes)))
        return hr;
    if (!attributes)
        return MF_E_TRANSCODE_NO_CONTAINERTYPE;
    hr = IMFAttributes_GetGUID(attributes, &MF_TRANSCODE_CONTAINERTYPE, &type);
    IMFAttributes_Release(attributes);
    if (FAILED(hr))
        return MF_E_TRANSCODE_NO_CONTAINERTYPE;

    for (i = 0; i < ARRAY_SIZE(containers); ++i)
    {
        if (IsEqualGUID(&type, containers[i].type))
        {
            *container = &containers[i];
            return S_OK;
        }
    }
    FIXME("No sink for container %s.\n", debugstr_guid(&type));
    return MF_E_TRANSCODE_INVALID_PROFILE;
}

static HRESULT create_stream_type(IMFAttributes *attributes, const GUID *major, IMFMediaType **type)
{
    HRESULT hr;

    if (FAILED(hr = MFCreateMediaType(type)))
        return hr;
    if (SUCCEEDED(hr = IMFAttributes_CopyAllItems(attributes, (IMFAttributes *)*type)))
        hr = IMFMediaType_SetGUID(*type, &MF_MT_MAJOR_TYPE, major);
    if (FAILED(hr))
    {
        IMFMediaType_Release(*type);
        *type = NULL;
        return hr;
    }
    IMFMediaType_DeleteItem(*type, &MF_TRANSCODE_DONOT_INSERT_ENCODER);
    IMFMediaType_DeleteItem(*type, &MF_TRANSCODE_ENCODINGPROFILE);
    IMFMediaType_DeleteItem(*type, &MF_TRANSCODE_QUALITYVSSPEED);
    return S_OK;
}

struct transcode_sink
{
    IMFTranscodeSinkInfoProvider IMFTranscodeSinkInfoProvider_iface;
    IMFActivate *activate; /* not referenced, it owns this structure */
    CRITICAL_SECTION cs;
    WCHAR *file;
    IMFActivate *stream_activate;
    IMFByteStream *stream;
    const struct container *container;
    IMFMediaType *video_type;
    IMFMediaType *audio_type;
};

static struct transcode_sink *impl_from_IMFTranscodeSinkInfoProvider(IMFTranscodeSinkInfoProvider *iface)
{
    return CONTAINING_RECORD(iface, struct transcode_sink, IMFTranscodeSinkInfoProvider_iface);
}

static HRESULT WINAPI sink_info_QueryInterface(IMFTranscodeSinkInfoProvider *iface, REFIID riid, void **out)
{
    return IMFActivate_QueryInterface(impl_from_IMFTranscodeSinkInfoProvider(iface)->activate, riid, out);
}

static ULONG WINAPI sink_info_AddRef(IMFTranscodeSinkInfoProvider *iface)
{
    return IMFActivate_AddRef(impl_from_IMFTranscodeSinkInfoProvider(iface)->activate);
}

static ULONG WINAPI sink_info_Release(IMFTranscodeSinkInfoProvider *iface)
{
    return IMFActivate_Release(impl_from_IMFTranscodeSinkInfoProvider(iface)->activate);
}

static void transcode_sink_clear_output(struct transcode_sink *sink)
{
    free(sink->file);
    sink->file = NULL;
    if (sink->stream_activate)
        IMFActivate_Release(sink->stream_activate);
    sink->stream_activate = NULL;
    if (sink->stream)
        IMFByteStream_Release(sink->stream);
    sink->stream = NULL;
}

static void transcode_sink_set_types(struct transcode_sink *sink, const struct container *container,
        IMFMediaType *video_type, IMFMediaType *audio_type)
{
    if (video_type)
        IMFMediaType_AddRef(video_type);
    if (audio_type)
        IMFMediaType_AddRef(audio_type);
    if (sink->video_type)
        IMFMediaType_Release(sink->video_type);
    if (sink->audio_type)
        IMFMediaType_Release(sink->audio_type);
    sink->container = container;
    sink->video_type = video_type;
    sink->audio_type = audio_type;
}

static HRESULT WINAPI sink_info_SetOutputFile(IMFTranscodeSinkInfoProvider *iface, const WCHAR *file)
{
    struct transcode_sink *sink = impl_from_IMFTranscodeSinkInfoProvider(iface);
    WCHAR *copy;

    TRACE("%p, %s.\n", iface, debugstr_w(file));

    if (!file)
        return E_POINTER;
    if (!(copy = wcsdup(file)))
        return E_OUTOFMEMORY;

    EnterCriticalSection(&sink->cs);
    transcode_sink_clear_output(sink);
    sink->file = copy;
    LeaveCriticalSection(&sink->cs);
    return S_OK;
}

static HRESULT WINAPI sink_info_SetOutputByteStream(IMFTranscodeSinkInfoProvider *iface, IMFActivate *activate)
{
    struct transcode_sink *sink = impl_from_IMFTranscodeSinkInfoProvider(iface);

    TRACE("%p, %p.\n", iface, activate);

    if (!activate)
        return E_POINTER;

    EnterCriticalSection(&sink->cs);
    IMFActivate_AddRef(activate);
    transcode_sink_clear_output(sink);
    sink->stream_activate = activate;
    LeaveCriticalSection(&sink->cs);
    return S_OK;
}

static HRESULT profile_get_types(IMFTranscodeProfile *profile, IMFMediaType **video_type, IMFMediaType **audio_type)
{
    IMFAttributes *attributes;
    HRESULT hr;

    *video_type = *audio_type = NULL;
    if (FAILED(hr = IMFTranscodeProfile_GetVideoAttributes(profile, &attributes)))
        return hr;
    if (attributes)
    {
        hr = create_stream_type(attributes, &MFMediaType_Video, video_type);
        IMFAttributes_Release(attributes);
        if (FAILED(hr))
            return hr;
    }
    if (SUCCEEDED(hr = IMFTranscodeProfile_GetAudioAttributes(profile, &attributes)) && attributes)
    {
        hr = create_stream_type(attributes, &MFMediaType_Audio, audio_type);
        IMFAttributes_Release(attributes);
    }
    if (FAILED(hr) && *video_type)
    {
        IMFMediaType_Release(*video_type);
        *video_type = NULL;
    }
    return hr;
}

static HRESULT WINAPI sink_info_SetProfile(IMFTranscodeSinkInfoProvider *iface, IMFTranscodeProfile *profile)
{
    struct transcode_sink *sink = impl_from_IMFTranscodeSinkInfoProvider(iface);
    IMFMediaType *video_type, *audio_type;
    const struct container *container;
    HRESULT hr;

    TRACE("%p, %p.\n", iface, profile);

    if (!profile)
        return E_POINTER;
    if (FAILED(hr = profile_get_container(profile, &container)))
        return hr;
    if (FAILED(hr = profile_get_types(profile, &video_type, &audio_type)))
        return hr;

    EnterCriticalSection(&sink->cs);
    transcode_sink_set_types(sink, container, video_type, audio_type);
    LeaveCriticalSection(&sink->cs);
    if (video_type)
        IMFMediaType_Release(video_type);
    if (audio_type)
        IMFMediaType_Release(audio_type);
    return S_OK;
}

static HRESULT copy_type(IMFMediaType *type, IMFMediaType **copy)
{
    HRESULT hr;

    *copy = NULL;
    if (!type)
        return S_OK;
    if (FAILED(hr = MFCreateMediaType(copy)))
        return hr;
    if (FAILED(hr = IMFMediaType_CopyAllItems(type, (IMFAttributes *)*copy)))
    {
        IMFMediaType_Release(*copy);
        *copy = NULL;
    }
    return hr;
}

static HRESULT WINAPI sink_info_GetSinkInfo(IMFTranscodeSinkInfoProvider *iface, MF_TRANSCODE_SINK_INFO *info)
{
    struct transcode_sink *sink = impl_from_IMFTranscodeSinkInfoProvider(iface);
    HRESULT hr;

    TRACE("%p, %p.\n", iface, info);

    if (!info)
        return E_POINTER;
    memset(info, 0, sizeof(*info));

    EnterCriticalSection(&sink->cs);
    if (!sink->container)
        hr = MF_E_NOT_INITIALIZED;
    else if (SUCCEEDED(hr = copy_type(sink->video_type, &info->pVideoMediaType)))
    {
        if (SUCCEEDED(hr = copy_type(sink->audio_type, &info->pAudioMediaType)))
        {
            if (info->pVideoMediaType)
                info->dwVideoStreamID = sink->container->video_id;
            if (info->pAudioMediaType)
                info->dwAudioStreamID = sink->container->audio_id;
        }
        else if (info->pVideoMediaType)
        {
            IMFMediaType_Release(info->pVideoMediaType);
            info->pVideoMediaType = NULL;
        }
    }
    LeaveCriticalSection(&sink->cs);
    return hr;
}

static const IMFTranscodeSinkInfoProviderVtbl sink_info_vtbl =
{
    sink_info_QueryInterface,
    sink_info_AddRef,
    sink_info_Release,
    sink_info_SetOutputFile,
    sink_info_SetOutputByteStream,
    sink_info_SetProfile,
    sink_info_GetSinkInfo,
};

static HRESULT transcode_sink_create_object(IMFAttributes *attributes, void *context, IUnknown **object)
{
    struct transcode_sink *sink = context;
    IMFByteStream *stream = NULL;
    HRESULT hr;

    EnterCriticalSection(&sink->cs);
    if (!sink->container || (!sink->file && !sink->stream_activate && !sink->stream))
        hr = MF_E_NOT_INITIALIZED;
    else if ((sink->container->audio_id == 1 && !sink->audio_type) || (!sink->audio_type && !sink->video_type))
        hr = MF_E_TRANSCODE_INVALID_PROFILE;
    else if (sink->stream)
    {
        IMFByteStream_AddRef((stream = sink->stream));
        hr = S_OK;
    }
    else if (sink->stream_activate)
        hr = IMFActivate_ActivateObject(sink->stream_activate, &IID_IMFByteStream, (void **)&stream);
    else
        hr = MFCreateFile(MF_ACCESSMODE_WRITE, MF_OPENMODE_DELETE_IF_EXIST, MF_FILEFLAGS_NONE, sink->file, &stream);

    if (SUCCEEDED(hr))
    {
        hr = create_media_sink(sink->container->sink, stream, sink->container->video_id ? sink->video_type : NULL,
                sink->audio_type, (IMFMediaSink **)object);
        IMFByteStream_Release(stream);
    }
    LeaveCriticalSection(&sink->cs);
    return hr;
}

static void transcode_sink_shutdown_object(void *context, IUnknown *object)
{
    IMFMediaSink *sink;

    if (SUCCEEDED(IUnknown_QueryInterface(object, &IID_IMFMediaSink, (void **)&sink)))
    {
        IMFMediaSink_Shutdown(sink);
        IMFMediaSink_Release(sink);
    }
}

static void transcode_sink_free(void *context)
{
    struct transcode_sink *sink = context;

    transcode_sink_clear_output(sink);
    transcode_sink_set_types(sink, NULL, NULL, NULL);
    DeleteCriticalSection(&sink->cs);
    free(sink);
}

static IUnknown *transcode_sink_get_interface(void *context, REFIID riid)
{
    struct transcode_sink *sink = context;

    return IsEqualIID(riid, &IID_IMFTranscodeSinkInfoProvider) ? (IUnknown *)&sink->IMFTranscodeSinkInfoProvider_iface : NULL;
}

static const struct activate_funcs transcode_sink_funcs =
{
    .create_object = transcode_sink_create_object,
    .shutdown_object = transcode_sink_shutdown_object,
    .free_private = transcode_sink_free,
    .get_interface = transcode_sink_get_interface,
};

static HRESULT transcode_sink_create(struct transcode_sink **out)
{
    struct transcode_sink *sink;
    HRESULT hr;

    if (!(sink = calloc(1, sizeof(*sink))))
        return E_OUTOFMEMORY;
    sink->IMFTranscodeSinkInfoProvider_iface.lpVtbl = &sink_info_vtbl;
    InitializeCriticalSection(&sink->cs);
    if (FAILED(hr = create_activation_object(sink, &transcode_sink_funcs, &sink->activate)))
    {
        transcode_sink_free(sink);
        return hr;
    }
    *out = sink;
    return S_OK;
}

/***********************************************************************
 *      MFCreateTranscodeSinkActivate (mf.@)
 */
HRESULT WINAPI MFCreateTranscodeSinkActivate(IMFActivate **activate)
{
    struct transcode_sink *sink;
    HRESULT hr;

    TRACE("%p.\n", activate);

    if (!activate)
        return E_POINTER;
    *activate = NULL;
    if (SUCCEEDED(hr = transcode_sink_create(&sink)))
        *activate = sink->activate;
    return hr;
}

struct transcode_stream
{
    IMFStreamDescriptor *descriptor;
    IMFMediaType *source_type;
    IMFMediaType *type;
    IMFTransform *encoder;
};

static void transcode_stream_clear(struct transcode_stream *stream)
{
    if (stream->descriptor)
        IMFStreamDescriptor_Release(stream->descriptor);
    if (stream->source_type)
        IMFMediaType_Release(stream->source_type);
    if (stream->type)
        IMFMediaType_Release(stream->type);
    if (stream->encoder)
        IMFTransform_Release(stream->encoder);
    memset(stream, 0, sizeof(*stream));
}

static HRESULT find_source_stream(IMFPresentationDescriptor *pd, const GUID *major, BOOL *any,
        struct transcode_stream *stream)
{
    IMFMediaTypeHandler *handler;
    IMFStreamDescriptor *sd;
    DWORD count, i;
    BOOL selected;
    HRESULT hr;
    GUID guid;

    if (FAILED(hr = IMFPresentationDescriptor_GetStreamDescriptorCount(pd, &count)))
        return hr;

    for (i = 0; i < count && !stream->descriptor; ++i)
    {
        if (FAILED(hr = IMFPresentationDescriptor_GetStreamDescriptorByIndex(pd, i, &selected, &sd)))
            return hr;
        if (selected && SUCCEEDED(IMFStreamDescriptor_GetMediaTypeHandler(sd, &handler)))
        {
            *any = TRUE;
            if (SUCCEEDED(IMFMediaTypeHandler_GetMajorType(handler, &guid)) && IsEqualGUID(&guid, major))
            {
                if (FAILED(IMFMediaTypeHandler_GetCurrentMediaType(handler, &stream->source_type)))
                    hr = IMFMediaTypeHandler_GetMediaTypeByIndex(handler, 0, &stream->source_type);
                if (SUCCEEDED(hr))
                    IMFStreamDescriptor_AddRef((stream->descriptor = sd));
            }
            IMFMediaTypeHandler_Release(handler);
        }
        IMFStreamDescriptor_Release(sd);
        if (FAILED(hr))
            return hr;
    }
    return S_OK;
}

static void copy_missing_item(IMFMediaType *from, IMFMediaType *to, const GUID *key)
{
    PROPVARIANT value;

    if (SUCCEEDED(IMFMediaType_GetItem(to, key, NULL)) || FAILED(IMFMediaType_GetItem(from, key, &value)))
        return;
    IMFMediaType_SetItem(to, key, &value);
    PropVariantClear(&value);
}

static void adjust_stream_type(struct transcode_stream *stream, UINT32 flags)
{
    static const GUID *const source_items[] =
    {
        &MF_MT_FRAME_SIZE,
        &MF_MT_PIXEL_ASPECT_RATIO,
        &MF_MT_AUDIO_NUM_CHANNELS,
        &MF_MT_AUDIO_SAMPLES_PER_SECOND,
        &MF_MT_AUDIO_BITS_PER_SAMPLE,
    };
    GUID major, source_subtype, subtype;
    unsigned int i;
    UINT64 rate;

    if (SUCCEEDED(IMFMediaType_GetMajorType(stream->type, &major)) && IsEqualGUID(&major, &MFMediaType_Video))
    {
        if (SUCCEEDED(IMFMediaType_GetUINT64(stream->source_type, &MF_MT_FRAME_RATE, &rate)) && rate >> 32 && (UINT32)rate)
            IMFMediaType_SetUINT64(stream->type, &MF_MT_FRAME_RATE, rate);
        if (flags & MF_TRANSCODE_ADJUST_PROFILE_USE_SOURCE_ATTRIBUTES)
            copy_missing_item(stream->source_type, stream->type, &MF_MT_INTERLACE_MODE);
        if (FAILED(IMFMediaType_GetItem(stream->type, &MF_MT_INTERLACE_MODE, NULL)))
            IMFMediaType_SetUINT32(stream->type, &MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    }
    if (flags & MF_TRANSCODE_ADJUST_PROFILE_USE_SOURCE_ATTRIBUTES)
    {
        for (i = 0; i < ARRAY_SIZE(source_items); ++i)
            copy_missing_item(stream->source_type, stream->type, source_items[i]);
        /* A bit rate only fits the format it was made for. */
        if (SUCCEEDED(IMFMediaType_GetGUID(stream->source_type, &MF_MT_SUBTYPE, &source_subtype))
                && SUCCEEDED(IMFMediaType_GetGUID(stream->type, &MF_MT_SUBTYPE, &subtype))
                && IsEqualGUID(&source_subtype, &subtype))
        {
            copy_missing_item(stream->source_type, stream->type, &MF_MT_AVG_BITRATE);
            copy_missing_item(stream->source_type, stream->type, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND);
        }
    }
}

static void set_encoder_quality(IMFTransform *encoder, IMFAttributes *attributes)
{
    ICodecAPI *codec;
    VARIANT value;
    UINT32 quality;

    if (FAILED(IMFAttributes_GetUINT32(attributes, &MF_TRANSCODE_QUALITYVSSPEED, &quality)))
        return;
    if (FAILED(IMFTransform_QueryInterface(encoder, &IID_ICodecAPI, (void **)&codec)))
        return;
    V_VT(&value) = VT_UI4;
    V_UI4(&value) = quality;
    if (FAILED(ICodecAPI_SetValue(codec, &CODECAPI_AVEncCommonQualityVsSpeed, &value)))
        WARN("The encoder does not take quality %u.\n", quality);
    ICodecAPI_Release(codec);
}

static HRESULT create_encoder(struct transcode_stream *stream, IMFAttributes *attributes, BOOL hardware)
{
    UINT32 flags = MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_LOCALMFT | MFT_ENUM_FLAG_SORTANDFILTER, count = 0, i;
    MFT_REGISTER_TYPE_INFO info;
    IMFMediaType *full_type;
    IMFActivate **activates;
    IMFTransform *encoder;
    HRESULT hr;

    if (FAILED(hr = IMFMediaType_GetMajorType(stream->type, &info.guidMajorType)))
        return hr;
    if (FAILED(IMFMediaType_GetGUID(stream->type, &MF_MT_SUBTYPE, &info.guidSubtype)))
        return MF_E_TRANSCODE_NO_MATCHING_ENCODER;
    if (hardware)
        flags |= MFT_ENUM_FLAG_HARDWARE;
    if (FAILED(hr = MFTEnumEx(IsEqualGUID(&info.guidMajorType, &MFMediaType_Video) ? MFT_CATEGORY_VIDEO_ENCODER
            : MFT_CATEGORY_AUDIO_ENCODER, flags, NULL, &info, &activates, &count)))
        return hr;

    for (i = 0; i < count; ++i)
    {
        if (stream->encoder || FAILED(IMFActivate_ActivateObject(activates[i], &IID_IMFTransform, (void **)&encoder)))
        {
            IMFActivate_Release(activates[i]);
            continue;
        }
        set_encoder_quality(encoder, attributes);
        if (SUCCEEDED(IMFTransform_SetOutputType(encoder, 0, stream->type, 0)))
        {
            /* The encoder adds what the file needs to describe the stream. */
            if (SUCCEEDED(IMFTransform_GetOutputCurrentType(encoder, 0, &full_type)))
            {
                IMFMediaType_Release(stream->type);
                stream->type = full_type;
            }
            stream->encoder = encoder;
        }
        else
        {
            IMFActivate_ShutdownObject(activates[i]);
            IMFTransform_Release(encoder);
        }
        IMFActivate_Release(activates[i]);
    }
    CoTaskMemFree(activates);
    return stream->encoder ? S_OK : MF_E_TRANSCODE_NO_MATCHING_ENCODER;
}

static HRESULT prepare_stream(struct transcode_stream *stream, IMFAttributes *attributes, IMFAttributes *container)
{
    UINT32 value, mode = MF_TRANSCODE_TOPOLOGYMODE_SOFTWARE_ONLY;
    GUID source_subtype, subtype;
    const GUID *major;
    GUID guid;
    HRESULT hr;

    if (FAILED(hr = IMFMediaType_GetMajorType(stream->source_type, &guid)))
        return hr;
    major = IsEqualGUID(&guid, &MFMediaType_Video) ? &MFMediaType_Video : &MFMediaType_Audio;
    if (FAILED(hr = create_stream_type(attributes, major, &stream->type)))
        return hr;
    if (SUCCEEDED(IMFAttributes_GetUINT32(container, &MF_TRANSCODE_ADJUST_PROFILE, &value)))
        adjust_stream_type(stream, value);

    if (SUCCEEDED(IMFAttributes_GetUINT32(attributes, &MF_TRANSCODE_DONOT_INSERT_ENCODER, &value)) && value)
    {
        if (SUCCEEDED(IMFMediaType_GetGUID(stream->source_type, &MF_MT_SUBTYPE, &source_subtype))
                && (FAILED(IMFMediaType_GetGUID(stream->type, &MF_MT_SUBTYPE, &subtype))
                || IsEqualGUID(&subtype, &source_subtype)))
        {
            IMFMediaType_Release(stream->type);
            IMFMediaType_AddRef((stream->type = stream->source_type));
        }
        return S_OK;
    }

    IMFAttributes_GetUINT32(container, &MF_TRANSCODE_TOPOLOGYMODE, &mode);
    return create_encoder(stream, attributes, mode == MF_TRANSCODE_TOPOLOGYMODE_HARDWARE_ALLOWED);
}

static HRESULT add_stream_nodes(IMFTopology *topology, IMFMediaSource *source, IMFPresentationDescriptor *pd,
        struct transcode_stream *stream, IMFActivate *sink, DWORD stream_id)
{
    IMFTopologyNode *source_node = NULL, *encoder_node = NULL, *sink_node = NULL;
    HRESULT hr;

    if (SUCCEEDED(hr = MFCreateTopologyNode(MF_TOPOLOGY_SOURCESTREAM_NODE, &source_node)))
        hr = IMFTopologyNode_SetUnknown(source_node, &MF_TOPONODE_SOURCE, (IUnknown *)source);
    if (SUCCEEDED(hr))
        hr = IMFTopologyNode_SetUnknown(source_node, &MF_TOPONODE_PRESENTATION_DESCRIPTOR, (IUnknown *)pd);
    if (SUCCEEDED(hr))
        hr = IMFTopologyNode_SetUnknown(source_node, &MF_TOPONODE_STREAM_DESCRIPTOR, (IUnknown *)stream->descriptor);
    if (SUCCEEDED(hr))
        hr = IMFTopology_AddNode(topology, source_node);

    if (SUCCEEDED(hr))
        hr = MFCreateTopologyNode(MF_TOPOLOGY_OUTPUT_NODE, &sink_node);
    if (SUCCEEDED(hr))
        hr = IMFTopologyNode_SetObject(sink_node, (IUnknown *)sink);
    if (SUCCEEDED(hr))
        hr = IMFTopologyNode_SetUINT32(sink_node, &MF_TOPONODE_STREAMID, stream_id);
    if (SUCCEEDED(hr))
        hr = IMFTopology_AddNode(topology, sink_node);

    if (SUCCEEDED(hr) && stream->encoder)
    {
        if (SUCCEEDED(hr = MFCreateTopologyNode(MF_TOPOLOGY_TRANSFORM_NODE, &encoder_node)))
            hr = IMFTopologyNode_SetObject(encoder_node, (IUnknown *)stream->encoder);
        if (SUCCEEDED(hr))
            hr = IMFTopology_AddNode(topology, encoder_node);
        if (SUCCEEDED(hr))
            hr = IMFTopologyNode_ConnectOutput(source_node, 0, encoder_node, 0);
        if (SUCCEEDED(hr))
            hr = IMFTopologyNode_ConnectOutput(encoder_node, 0, sink_node, 0);
    }
    else if (SUCCEEDED(hr))
        hr = IMFTopologyNode_ConnectOutput(source_node, 0, sink_node, 0);

    if (source_node)
        IMFTopologyNode_Release(source_node);
    if (encoder_node)
        IMFTopologyNode_Release(encoder_node);
    if (sink_node)
        IMFTopologyNode_Release(sink_node);
    return hr;
}

static HRESULT prepare_streams(IMFPresentationDescriptor *pd, IMFTranscodeProfile *profile, const struct container *container,
        struct transcode_stream *video, struct transcode_stream *audio)
{
    IMFAttributes *video_attributes = NULL, *audio_attributes = NULL, *container_attributes = NULL;
    BOOL any = FALSE;
    HRESULT hr;

    if (FAILED(hr = find_source_stream(pd, &MFMediaType_Video, &any, video))
            || FAILED(hr = find_source_stream(pd, &MFMediaType_Audio, &any, audio)))
        return hr;
    if (!any)
        return MF_E_MEDIA_SOURCE_NO_STREAMS_SELECTED;

    if (SUCCEEDED(hr = IMFTranscodeProfile_GetVideoAttributes(profile, &video_attributes))
            && SUCCEEDED(hr = IMFTranscodeProfile_GetAudioAttributes(profile, &audio_attributes)))
        hr = IMFTranscodeProfile_GetContainerAttributes(profile, &container_attributes);

    if (!video_attributes || !container->video_id)
        transcode_stream_clear(video);
    if (!audio_attributes)
        transcode_stream_clear(audio);
    if (SUCCEEDED(hr) && !video->descriptor && !audio->descriptor)
        hr = MF_E_TRANSCODE_PROFILE_NO_MATCHING_STREAMS;
    if (SUCCEEDED(hr) && video->descriptor)
        hr = prepare_stream(video, video_attributes, container_attributes);
    if (SUCCEEDED(hr) && audio->descriptor)
        hr = prepare_stream(audio, audio_attributes, container_attributes);

    if (video_attributes)
        IMFAttributes_Release(video_attributes);
    if (audio_attributes)
        IMFAttributes_Release(audio_attributes);
    if (container_attributes)
        IMFAttributes_Release(container_attributes);
    return hr;
}

static HRESULT create_transcode_topology(IMFMediaSource *source, const WCHAR *file, IMFByteStream *stream,
        IMFTranscodeProfile *profile, IMFTopology **out)
{
    struct transcode_stream video = { 0 }, audio = { 0 };
    IMFPresentationDescriptor *pd = NULL;
    const struct container *container;
    struct transcode_sink *sink = NULL;
    IMFTopology *topology = NULL;
    HRESULT hr;

    if (FAILED(hr = profile_get_container(profile, &container)))
        return hr;
    if (FAILED(hr = IMFMediaSource_CreatePresentationDescriptor(source, &pd)))
        return hr;

    if (SUCCEEDED(hr = prepare_streams(pd, profile, container, &video, &audio))
            && SUCCEEDED(hr = transcode_sink_create(&sink)))
    {
        transcode_sink_set_types(sink, container, video.type, audio.type);
        if (stream)
            IMFByteStream_AddRef((sink->stream = stream));
        else if (!(sink->file = wcsdup(file)))
            hr = E_OUTOFMEMORY;
    }
    if (SUCCEEDED(hr))
        hr = MFCreateTopology(&topology);
    if (SUCCEEDED(hr) && video.descriptor)
        hr = add_stream_nodes(topology, source, pd, &video, sink->activate, container->video_id);
    if (SUCCEEDED(hr) && audio.descriptor)
        hr = add_stream_nodes(topology, source, pd, &audio, sink->activate, container->audio_id);

    transcode_stream_clear(&video);
    transcode_stream_clear(&audio);
    IMFPresentationDescriptor_Release(pd);
    if (sink)
        IMFActivate_Release(sink->activate);
    if (FAILED(hr) && topology)
    {
        IMFTopology_Release(topology);
        topology = NULL;
    }
    *out = topology;
    return hr;
}

static BOOL is_valid_path(const WCHAR *path)
{
    if (!wcsncmp(path, L"\\\\?\\", 4))
        path += 4;
    if (!*path)
        return FALSE;
    for (; *path; ++path)
    {
        if (*path < ' ' || wcschr(L"<>\"|?*", *path))
            return FALSE;
    }
    return TRUE;
}

/***********************************************************************
 *      MFCreateTranscodeTopology (mf.@)
 */
HRESULT WINAPI MFCreateTranscodeTopology(IMFMediaSource *source, const WCHAR *file, IMFTranscodeProfile *profile,
        IMFTopology **topology)
{
    TRACE("%p, %s, %p, %p.\n", source, debugstr_w(file), profile, topology);

    if (!source || !file || !profile || !topology)
        return E_POINTER;
    *topology = NULL;
    if (!is_valid_path(file))
        return E_INVALIDARG;
    return create_transcode_topology(source, file, NULL, profile, topology);
}

/***********************************************************************
 *      MFCreateTranscodeTopologyFromByteStream (mf.@)
 */
HRESULT WINAPI MFCreateTranscodeTopologyFromByteStream(IMFMediaSource *source, IMFByteStream *stream,
        IMFTranscodeProfile *profile, IMFTopology **topology)
{
    TRACE("%p, %p, %p, %p.\n", source, stream, profile, topology);

    if (!source || !stream || !profile || !topology)
        return E_POINTER;
    *topology = NULL;
    return create_transcode_topology(source, NULL, stream, profile, topology);
}
