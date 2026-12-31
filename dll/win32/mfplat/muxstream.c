/*
 * PROJECT:     LiberNT Media Foundation
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Multiplexed streams, combined samples
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS

#include "mfplat_private.h"
#include "initguid.h"
#include "wine/debug.h"

WINE_DEFAULT_DEBUG_CHANNEL(mfplat);

/* The parts of a combined sample, and the sample a part was made from. */
DEFINE_GUID(LNT_SAMPLE_PARTS, 0x3c0d6a52, 0x7f0b, 0x4d0e, 0x9a, 0x35, 0x61, 0x1b, 0x8e, 0x0f, 0x52, 0xd7);
DEFINE_GUID(LNT_SAMPLE_ORIGIN, 0x3c0d6a53, 0x7f0b, 0x4d0e, 0x9a, 0x35, 0x61, 0x1b, 0x8e, 0x0f, 0x52, 0xd7);

#define MAX_MUX_STREAMS 64

struct mux_manager
{
    union
    {
        IUnknown IUnknown_iface;
        IMFMuxStreamAttributesManager IMFMuxStreamAttributesManager_iface;
        IMFMuxStreamMediaTypeManager IMFMuxStreamMediaTypeManager_iface;
        IMFMuxStreamSampleManager IMFMuxStreamSampleManager_iface;
    } u;
    LONG refcount;
    const IID *iid;
    DWORD count;
    IUnknown *streams[MAX_MUX_STREAMS];

    CRITICAL_SECTION cs;
    ULONGLONG *configurations;
    size_t configuration_count;
    size_t configuration_capacity;
};

static struct mux_manager *impl_from_mux_iface(void *iface)
{
    return CONTAINING_RECORD(iface, struct mux_manager, u);
}

static HRESULT mux_manager_query_interface(void *iface, REFIID riid, void **obj)
{
    struct mux_manager *manager = impl_from_mux_iface(iface);

    TRACE("%p, %s, %p.\n", iface, debugstr_guid(riid), obj);

    if (IsEqualIID(riid, manager->iid) || IsEqualIID(riid, &IID_IUnknown))
    {
        *obj = iface;
        InterlockedIncrement(&manager->refcount);
        return S_OK;
    }

    *obj = NULL;
    return E_NOINTERFACE;
}

static ULONG mux_manager_addref(void *iface)
{
    return InterlockedIncrement(&impl_from_mux_iface(iface)->refcount);
}

static ULONG mux_manager_release(void *iface)
{
    struct mux_manager *manager = impl_from_mux_iface(iface);
    ULONG refcount = InterlockedDecrement(&manager->refcount);
    DWORD i;

    if (!refcount)
    {
        for (i = 0; i < manager->count; ++i)
        {
            if (manager->streams[i])
                IUnknown_Release(manager->streams[i]);
        }
        DeleteCriticalSection(&manager->cs);
        free(manager->configurations);
        free(manager);
    }

    return refcount;
}

static HRESULT mux_manager_get_count(void *iface, DWORD *count)
{
    if (!count)
        return E_POINTER;
    *count = impl_from_mux_iface(iface)->count;
    return S_OK;
}

static HRESULT mux_manager_get_stream(void *iface, DWORD index, void **stream)
{
    struct mux_manager *manager = impl_from_mux_iface(iface);

    if (!stream)
        return E_POINTER;
    *stream = NULL;
    if (index >= manager->count)
        return MF_E_INVALIDSTREAMNUMBER;
    if (!manager->streams[index])
        return MF_E_INVALID_STREAM_DATA;
    *stream = manager->streams[index];
    IUnknown_AddRef(manager->streams[index]);
    return S_OK;
}

#define DEFINE_MUX_UNKNOWN(prefix, type) \
static HRESULT WINAPI prefix##_QueryInterface(type *iface, REFIID riid, void **obj) \
{ \
    return mux_manager_query_interface(iface, riid, obj); \
} \
static ULONG WINAPI prefix##_AddRef(type *iface) \
{ \
    return mux_manager_addref(iface); \
} \
static ULONG WINAPI prefix##_Release(type *iface) \
{ \
    return mux_manager_release(iface); \
} \
static HRESULT WINAPI prefix##_GetStreamCount(type *iface, DWORD *count) \
{ \
    return mux_manager_get_count(iface, count); \
}

DEFINE_MUX_UNKNOWN(mux_attributes, IMFMuxStreamAttributesManager)
DEFINE_MUX_UNKNOWN(mux_types, IMFMuxStreamMediaTypeManager)
DEFINE_MUX_UNKNOWN(mux_samples, IMFMuxStreamSampleManager)

static HRESULT WINAPI mux_attributes_GetAttributes(IMFMuxStreamAttributesManager *iface, DWORD index,
        IMFAttributes **attributes)
{
    return mux_manager_get_stream(iface, index, (void **)attributes);
}

static const IMFMuxStreamAttributesManagerVtbl mux_attributes_vtbl =
{
    mux_attributes_QueryInterface,
    mux_attributes_AddRef,
    mux_attributes_Release,
    mux_attributes_GetStreamCount,
    mux_attributes_GetAttributes,
};

static HRESULT WINAPI mux_types_GetMediaType(IMFMuxStreamMediaTypeManager *iface, DWORD index, IMFMediaType **media_type)
{
    return mux_manager_get_stream(iface, index, (void **)media_type);
}

static HRESULT WINAPI mux_types_GetStreamConfigurationCount(IMFMuxStreamMediaTypeManager *iface, DWORD *count)
{
    struct mux_manager *manager = impl_from_mux_iface(iface);

    if (!count)
        return E_POINTER;
    EnterCriticalSection(&manager->cs);
    *count = manager->configuration_count;
    LeaveCriticalSection(&manager->cs);
    return S_OK;
}

static size_t mux_find_configuration(const struct mux_manager *manager, ULONGLONG mask)
{
    size_t i;

    for (i = 0; i < manager->configuration_count && manager->configurations[i] < mask; ++i)
        ;
    return i;
}

static HRESULT WINAPI mux_types_AddStreamConfiguration(IMFMuxStreamMediaTypeManager *iface, ULONGLONG mask)
{
    struct mux_manager *manager = impl_from_mux_iface(iface);
    HRESULT hr = S_OK;
    size_t i;

    TRACE("%p, %I64x.\n", iface, mask);

    if (manager->count < MAX_MUX_STREAMS && (mask >> manager->count))
        return MF_E_INVALIDREQUEST;

    EnterCriticalSection(&manager->cs);
    i = mux_find_configuration(manager, mask);
    if (i < manager->configuration_count && manager->configurations[i] == mask)
        hr = S_FALSE;
    else if (!mf_array_reserve((void **)&manager->configurations, &manager->configuration_capacity,
            manager->configuration_count + 1, sizeof(*manager->configurations)))
        hr = E_OUTOFMEMORY;
    else
    {
        memmove(&manager->configurations[i + 1], &manager->configurations[i],
                (manager->configuration_count - i) * sizeof(*manager->configurations));
        manager->configurations[i] = mask;
        manager->configuration_count++;
    }
    LeaveCriticalSection(&manager->cs);

    return hr;
}

static HRESULT WINAPI mux_types_RemoveStreamConfiguration(IMFMuxStreamMediaTypeManager *iface, ULONGLONG mask)
{
    struct mux_manager *manager = impl_from_mux_iface(iface);
    HRESULT hr = S_FALSE;
    size_t i;

    TRACE("%p, %I64x.\n", iface, mask);

    EnterCriticalSection(&manager->cs);
    i = mux_find_configuration(manager, mask);
    if (i < manager->configuration_count && manager->configurations[i] == mask)
    {
        manager->configuration_count--;
        memmove(&manager->configurations[i], &manager->configurations[i + 1],
                (manager->configuration_count - i) * sizeof(*manager->configurations));
        hr = S_OK;
    }
    LeaveCriticalSection(&manager->cs);

    return hr;
}

static HRESULT WINAPI mux_types_GetStreamConfiguration(IMFMuxStreamMediaTypeManager *iface, DWORD index, ULONGLONG *mask)
{
    struct mux_manager *manager = impl_from_mux_iface(iface);
    HRESULT hr = MF_E_INVALIDINDEX;

    if (!mask)
        return E_POINTER;
    EnterCriticalSection(&manager->cs);
    if (index < manager->configuration_count)
    {
        *mask = manager->configurations[index];
        hr = S_OK;
    }
    LeaveCriticalSection(&manager->cs);

    return hr;
}

static const IMFMuxStreamMediaTypeManagerVtbl mux_types_vtbl =
{
    mux_types_QueryInterface,
    mux_types_AddRef,
    mux_types_Release,
    mux_types_GetStreamCount,
    mux_types_GetMediaType,
    mux_types_GetStreamConfigurationCount,
    mux_types_AddStreamConfiguration,
    mux_types_RemoveStreamConfiguration,
    mux_types_GetStreamConfiguration,
};

static HRESULT WINAPI mux_samples_GetSample(IMFMuxStreamSampleManager *iface, DWORD index, IMFSample **sample)
{
    return mux_manager_get_stream(iface, index, (void **)sample);
}

static ULONGLONG WINAPI mux_samples_GetStreamConfiguration(IMFMuxStreamSampleManager *iface)
{
    struct mux_manager *manager = impl_from_mux_iface(iface);
    ULONGLONG mask = 0;
    DWORD i;

    for (i = 0; i < manager->count; ++i)
    {
        if (manager->streams[i])
            mask |= (ULONGLONG)1 << i;
    }
    return mask;
}

static const IMFMuxStreamSampleManagerVtbl mux_samples_vtbl =
{
    mux_samples_QueryInterface,
    mux_samples_AddRef,
    mux_samples_Release,
    mux_samples_GetStreamCount,
    mux_samples_GetSample,
    mux_samples_GetStreamConfiguration,
};

/* A stream without a sample is a NULL element of the collection. */
static HRESULT create_mux_manager(IMFCollection *collection, const void *vtbl, const IID *iid, const IID *stream_iid,
        BOOL allow_null, IUnknown **ret)
{
    struct mux_manager *manager;
    IUnknown *element;
    DWORD count, i;
    HRESULT hr;

    if (FAILED(hr = IMFCollection_GetElementCount(collection, &count)))
        return hr;
    if (!count || count > MAX_MUX_STREAMS)
        return E_INVALIDARG;
    if (!(manager = calloc(1, sizeof(*manager))))
        return E_OUTOFMEMORY;

    manager->u.IUnknown_iface.lpVtbl = vtbl;
    manager->refcount = 1;
    manager->iid = iid;
    manager->count = count;
    InitializeCriticalSection(&manager->cs);

    for (i = 0; i < count && SUCCEEDED(hr); ++i)
    {
        element = NULL;
        hr = IMFCollection_GetElement(collection, i, &element);
        if (element)
        {
            hr = IUnknown_QueryInterface(element, stream_iid, (void **)&manager->streams[i]);
            IUnknown_Release(element);
        }
        else if (allow_null)
            hr = S_OK;
        else if (SUCCEEDED(hr))
            hr = E_INVALIDARG;
    }

    if (FAILED(hr))
        mux_manager_release(manager);
    else
        *ret = &manager->u.IUnknown_iface;

    return hr;
}

/***********************************************************************
 *      MFCreateMuxStreamAttributes (mfplat.@)
 */
HRESULT WINAPI MFCreateMuxStreamAttributes(IMFCollection *streams, IMFAttributes **ret)
{
    IMFAttributes *attributes;
    IUnknown *manager;
    HRESULT hr;

    TRACE("%p, %p.\n", streams, ret);

    if (!streams || !ret)
        return E_INVALIDARG;
    if (FAILED(hr = create_mux_manager(streams, &mux_attributes_vtbl, &IID_IMFMuxStreamAttributesManager,
            &IID_IMFAttributes, FALSE, &manager)))
        return hr;

    if (SUCCEEDED(hr = MFCreateAttributes(&attributes, 1)))
    {
        if (SUCCEEDED(hr = IMFAttributes_SetUnknown(attributes, &MF_DEVICESTREAM_MULTIPLEXED_MANAGER, manager)))
            *ret = attributes;
        else
            IMFAttributes_Release(attributes);
    }
    IUnknown_Release(manager);

    return hr;
}

/***********************************************************************
 *      MFCreateMuxStreamMediaType (mfplat.@)
 */
HRESULT WINAPI MFCreateMuxStreamMediaType(IMFCollection *streams, IMFMediaType **ret)
{
    IMFMediaType *media_type;
    IUnknown *manager;
    HRESULT hr;

    TRACE("%p, %p.\n", streams, ret);

    if (!streams || !ret)
        return E_INVALIDARG;
    if (FAILED(hr = create_mux_manager(streams, &mux_types_vtbl, &IID_IMFMuxStreamMediaTypeManager,
            &IID_IMFMediaType, FALSE, &manager)))
        return hr;

    if (SUCCEEDED(hr = MFCreateMediaType(&media_type)))
    {
        hr = IMFMediaType_SetGUID(media_type, &MF_MT_MAJOR_TYPE, &MFMediaType_MultiplexedFrames);
        if (SUCCEEDED(hr))
            hr = IMFMediaType_SetUnknown(media_type, &MF_MEDIATYPE_MULTIPLEXED_MANAGER, manager);
        if (SUCCEEDED(hr))
            *ret = media_type;
        else
            IMFMediaType_Release(media_type);
    }
    IUnknown_Release(manager);

    return hr;
}

/***********************************************************************
 *      MFCreateMuxStreamSample (mfplat.@)
 */
HRESULT WINAPI MFCreateMuxStreamSample(IMFCollection *streams, IMFSample **ret)
{
    IUnknown *manager;
    IMFSample *sample;
    HRESULT hr;

    TRACE("%p, %p.\n", streams, ret);

    if (!streams || !ret)
        return E_INVALIDARG;
    if (FAILED(hr = create_mux_manager(streams, &mux_samples_vtbl, &IID_IMFMuxStreamSampleManager,
            &IID_IMFSample, TRUE, &manager)))
        return hr;

    if (SUCCEEDED(hr = MFCreateSample(&sample)))
    {
        if (SUCCEEDED(hr = IMFSample_SetUnknown(sample, &MFSampleExtension_MULTIPLEXED_MANAGER, manager)))
            *ret = sample;
        else
            IMFSample_Release(sample);
    }
    IUnknown_Release(manager);

    return hr;
}

static HRESULT sample_append_buffers(IMFSample *dest, IMFSample *src)
{
    IMFMediaBuffer *buffer;
    DWORD count, i;
    HRESULT hr;

    hr = IMFSample_GetBufferCount(src, &count);
    for (i = 0; SUCCEEDED(hr) && i < count; ++i)
    {
        if (SUCCEEDED(hr = IMFSample_GetBufferByIndex(src, i, &buffer)))
        {
            hr = IMFSample_AddBuffer(dest, buffer);
            IMFMediaBuffer_Release(buffer);
        }
    }
    return hr;
}

static HRESULT sample_create_copy(IMFSample *sample, IMFSample **ret)
{
    IMFSample *copy;
    LONGLONG time;
    DWORD flags;
    HRESULT hr;

    if (FAILED(hr = MFCreateSample(&copy)))
        return hr;

    if (SUCCEEDED(hr = IMFSample_CopyAllItems(sample, (IMFAttributes *)copy)))
        hr = sample_append_buffers(copy, sample);
    if (SUCCEEDED(hr) && SUCCEEDED(IMFSample_GetSampleTime(sample, &time)))
        hr = IMFSample_SetSampleTime(copy, time);
    if (SUCCEEDED(hr) && SUCCEEDED(IMFSample_GetSampleDuration(sample, &time)))
        hr = IMFSample_SetSampleDuration(copy, time);
    if (SUCCEEDED(hr) && SUCCEEDED(IMFSample_GetSampleFlags(sample, &flags)))
        hr = IMFSample_SetSampleFlags(copy, flags);

    if (SUCCEEDED(hr))
        *ret = copy;
    else
        IMFSample_Release(copy);
    return hr;
}

static HRESULT sample_add_part(IMFCollection *parts, IMFSample *sample, BOOL keep_origin)
{
    IMFSample *part;
    HRESULT hr;

    if (FAILED(hr = sample_create_copy(sample, &part)))
        return hr;
    /* A sample of an allocator must not be used again while its buffers are part of the combined sample. */
    if (keep_origin)
        hr = IMFSample_SetUnknown(part, &LNT_SAMPLE_ORIGIN, (IUnknown *)sample);
    if (SUCCEEDED(hr))
        hr = IMFCollection_AddElement(parts, (IUnknown *)part);
    IMFSample_Release(part);
    return hr;
}

static HRESULT sample_add_parts(IMFCollection *parts, IMFSample *sample, BOOL keep_origin)
{
    IMFCollection *previous;
    IUnknown *element;
    DWORD count, i;
    HRESULT hr;

    if (FAILED(IMFSample_GetUnknown(sample, &LNT_SAMPLE_PARTS, &IID_IMFCollection, (void **)&previous)))
        return sample_add_part(parts, sample, keep_origin);

    hr = IMFCollection_GetElementCount(previous, &count);
    for (i = 0; SUCCEEDED(hr) && i < count; ++i)
    {
        if (SUCCEEDED(hr = IMFCollection_GetElement(previous, i, &element)))
        {
            hr = IMFCollection_AddElement(parts, element);
            IUnknown_Release(element);
        }
    }
    IMFCollection_Release(previous);
    return hr;
}

/***********************************************************************
 *      MFCombineSamples (mfplat.@)
 */
HRESULT WINAPI MFCombineSamples(IMFSample *sample, IMFSample *added, DWORD max_duration, BOOL *merged)
{
    LONGLONG duration, added_duration, limit = (LONGLONG)max_duration * 10000;
    DWORD buffer_count, new_count;
    IMFCollection *parts;
    IUnknown *previous = NULL;
    HRESULT hr;

    TRACE("%p, %p, %lu, %p.\n", sample, added, max_duration, merged);

    if (!sample || !added || !merged || sample == added)
        return E_INVALIDARG;

    *merged = FALSE;
    if (FAILED(IMFSample_GetSampleDuration(sample, &duration))
            || FAILED(IMFSample_GetSampleDuration(added, &added_duration)))
        return S_OK;
    if (duration < 0 || added_duration < 0 || duration > limit || added_duration > limit - duration)
        return S_OK;

    if (FAILED(hr = IMFSample_GetBufferCount(sample, &buffer_count)))
        return hr;
    if (FAILED(hr = MFCreateCollection(&parts)))
        return hr;
    IMFSample_GetUnknown(sample, &LNT_SAMPLE_PARTS, &IID_IUnknown, (void **)&previous);

    if (SUCCEEDED(hr = sample_add_parts(parts, sample, FALSE)) && SUCCEEDED(hr = sample_add_parts(parts, added, TRUE))
            && SUCCEEDED(hr = sample_append_buffers(sample, added))
            && SUCCEEDED(hr = IMFSample_SetUnknown(sample, &LNT_SAMPLE_PARTS, (IUnknown *)parts))
            && SUCCEEDED(hr = IMFSample_SetSampleDuration(sample, duration + added_duration)))
        *merged = TRUE;
    else
    {
        if (SUCCEEDED(IMFSample_GetBufferCount(sample, &new_count)))
        {
            while (new_count > buffer_count)
                IMFSample_RemoveBufferByIndex(sample, --new_count);
        }
        if (previous)
            IMFSample_SetUnknown(sample, &LNT_SAMPLE_PARTS, previous);
        else
            IMFSample_DeleteItem(sample, &LNT_SAMPLE_PARTS);
    }
    if (previous)
        IUnknown_Release(previous);
    IMFCollection_Release(parts);

    return hr;
}

/***********************************************************************
 *      MFSplitSample (mfplat.@)
 */
HRESULT WINAPI MFSplitSample(IMFSample *sample, IMFSample **samples, DWORD max_count, DWORD *ret_count)
{
    IMFCollection *parts;
    IUnknown *element;
    DWORD count, i;
    HRESULT hr;

    TRACE("%p, %p, %lu, %p.\n", sample, samples, max_count, ret_count);

    if (!sample || !samples || !ret_count)
        return E_INVALIDARG;
    *ret_count = 0;

    if (FAILED(hr = MFCreateCollection(&parts)))
        return hr;

    if (SUCCEEDED(hr = sample_add_parts(parts, sample, FALSE)) && SUCCEEDED(hr = IMFCollection_GetElementCount(parts, &count))
            && count > max_count)
        hr = MF_E_BUFFERTOOSMALL;

    for (i = 0; SUCCEEDED(hr) && i < count; ++i)
    {
        if (SUCCEEDED(hr = IMFCollection_GetElement(parts, i, &element)))
        {
            hr = sample_create_copy((IMFSample *)element, &samples[i]);
            IUnknown_Release(element);
        }
        if (FAILED(hr))
        {
            while (i--)
            {
                IMFSample_Release(samples[i]);
                samples[i] = NULL;
            }
            break;
        }
    }
    if (SUCCEEDED(hr))
        *ret_count = count;
    IMFCollection_Release(parts);

    return hr;
}
