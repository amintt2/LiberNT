/*
 * PROJECT:     LiberNT Media Foundation
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Media source that offers the streams of several media sources as one presentation
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>

#define COBJMACROS

#include "windef.h"
#include "winbase.h"
#include "mf_private.h"
#include "wine/list.h"

WINE_DEFAULT_DEBUG_CHANNEL(mfplat);

#define MAX_CHILDREN 64

enum source_state
{
    SOURCE_STOPPED,
    SOURCE_STARTED,
    SOURCE_PAUSED,
    SOURCE_SHUT_DOWN
};

struct aggregate_stream
{
    IMFMediaStream IMFMediaStream_iface;
    LONG refcount;
    struct aggregate_source *source;
    IMFMediaStream *stream;
    IMFStreamDescriptor *descriptor;
};

struct child_stream
{
    IMFStreamDescriptor *descriptor;
    IMFStreamDescriptor *child_descriptor;
    IMFMediaStream *stream; /* wrapper given to the client */
};

struct child_source
{
    IMFMediaSource *source;
    IMFPresentationDescriptor *pd;
    struct child_stream *streams;
    DWORD stream_count;
};

/* A request that was passed on and is reported when every child has answered. */
struct request
{
    struct list entry;
    MediaEventType child_event;
    MediaEventType event;
    UINT64 pending;
    HRESULT status;
    BOOL silent;
};

struct aggregate_source
{
    IMFMediaSource IMFMediaSource_iface;
    IMFAsyncCallback events_callback;
    LONG refcount;
    CRITICAL_SECTION cs;
    IMFMediaEventQueue *queue;
    IMFPresentationDescriptor *pd;
    enum source_state state;
    struct list requests;
    UINT64 active;
    UINT64 ended;
    unsigned int child_count;
    struct child_source children[1];
};

static struct aggregate_stream *impl_from_IMFMediaStream(IMFMediaStream *iface)
{
    return CONTAINING_RECORD(iface, struct aggregate_stream, IMFMediaStream_iface);
}

static struct aggregate_source *impl_from_IMFMediaSource(IMFMediaSource *iface)
{
    return CONTAINING_RECORD(iface, struct aggregate_source, IMFMediaSource_iface);
}

static struct aggregate_source *impl_from_events_callback(IMFAsyncCallback *iface)
{
    return CONTAINING_RECORD(iface, struct aggregate_source, events_callback);
}

static HRESULT WINAPI aggregate_stream_QueryInterface(IMFMediaStream *iface, REFIID riid, void **out)
{
    if (!IsEqualIID(riid, &IID_IMFMediaStream)
            && !IsEqualIID(riid, &IID_IMFMediaEventGenerator)
            && !IsEqualIID(riid, &IID_IUnknown))
    {
        *out = NULL;
        return E_NOINTERFACE;
    }
    *out = iface;
    IMFMediaStream_AddRef(iface);
    return S_OK;
}

static ULONG WINAPI aggregate_stream_AddRef(IMFMediaStream *iface)
{
    return InterlockedIncrement(&impl_from_IMFMediaStream(iface)->refcount);
}

static ULONG WINAPI aggregate_stream_Release(IMFMediaStream *iface)
{
    struct aggregate_stream *stream = impl_from_IMFMediaStream(iface);
    ULONG refcount = InterlockedDecrement(&stream->refcount);

    if (!refcount)
    {
        IMFMediaStream_Release(stream->stream);
        IMFStreamDescriptor_Release(stream->descriptor);
        IMFMediaSource_Release(&stream->source->IMFMediaSource_iface);
        free(stream);
    }
    return refcount;
}

static HRESULT WINAPI aggregate_stream_GetEvent(IMFMediaStream *iface, DWORD flags, IMFMediaEvent **event)
{
    return IMFMediaStream_GetEvent(impl_from_IMFMediaStream(iface)->stream, flags, event);
}

static HRESULT WINAPI aggregate_stream_BeginGetEvent(IMFMediaStream *iface, IMFAsyncCallback *callback, IUnknown *state)
{
    return IMFMediaStream_BeginGetEvent(impl_from_IMFMediaStream(iface)->stream, callback, state);
}

static HRESULT WINAPI aggregate_stream_EndGetEvent(IMFMediaStream *iface, IMFAsyncResult *result, IMFMediaEvent **event)
{
    return IMFMediaStream_EndGetEvent(impl_from_IMFMediaStream(iface)->stream, result, event);
}

static HRESULT WINAPI aggregate_stream_QueueEvent(IMFMediaStream *iface, MediaEventType type, REFGUID extended_type,
        HRESULT status, const PROPVARIANT *value)
{
    return IMFMediaStream_QueueEvent(impl_from_IMFMediaStream(iface)->stream, type, extended_type, status, value);
}

static HRESULT WINAPI aggregate_stream_GetMediaSource(IMFMediaStream *iface, IMFMediaSource **out)
{
    struct aggregate_source *source = impl_from_IMFMediaStream(iface)->source;
    HRESULT hr = S_OK;

    if (!out)
        return E_POINTER;
    EnterCriticalSection(&source->cs);
    if (source->state == SOURCE_SHUT_DOWN)
        hr = MF_E_SHUTDOWN;
    else
        IMFMediaSource_AddRef((*out = &source->IMFMediaSource_iface));
    LeaveCriticalSection(&source->cs);
    return hr;
}

static HRESULT WINAPI aggregate_stream_GetStreamDescriptor(IMFMediaStream *iface, IMFStreamDescriptor **out)
{
    struct aggregate_stream *stream = impl_from_IMFMediaStream(iface);
    HRESULT hr = S_OK;

    if (!out)
        return E_POINTER;
    EnterCriticalSection(&stream->source->cs);
    if (stream->source->state == SOURCE_SHUT_DOWN)
        hr = MF_E_SHUTDOWN;
    else
        IMFStreamDescriptor_AddRef((*out = stream->descriptor));
    LeaveCriticalSection(&stream->source->cs);
    return hr;
}

static HRESULT WINAPI aggregate_stream_RequestSample(IMFMediaStream *iface, IUnknown *token)
{
    return IMFMediaStream_RequestSample(impl_from_IMFMediaStream(iface)->stream, token);
}

static const IMFMediaStreamVtbl aggregate_stream_vtbl =
{
    aggregate_stream_QueryInterface,
    aggregate_stream_AddRef,
    aggregate_stream_Release,
    aggregate_stream_GetEvent,
    aggregate_stream_BeginGetEvent,
    aggregate_stream_EndGetEvent,
    aggregate_stream_QueueEvent,
    aggregate_stream_GetMediaSource,
    aggregate_stream_GetStreamDescriptor,
    aggregate_stream_RequestSample,
};

static HRESULT WINAPI aggregate_source_QueryInterface(IMFMediaSource *iface, REFIID riid, void **out)
{
    TRACE("%p, %s, %p.\n", iface, debugstr_guid(riid), out);

    if (!IsEqualIID(riid, &IID_IMFMediaSource)
            && !IsEqualIID(riid, &IID_IMFMediaEventGenerator)
            && !IsEqualIID(riid, &IID_IUnknown))
    {
        *out = NULL;
        return E_NOINTERFACE;
    }
    *out = iface;
    IMFMediaSource_AddRef(iface);
    return S_OK;
}

static ULONG WINAPI aggregate_source_AddRef(IMFMediaSource *iface)
{
    return InterlockedIncrement(&impl_from_IMFMediaSource(iface)->refcount);
}

static ULONG WINAPI aggregate_source_Release(IMFMediaSource *iface)
{
    struct aggregate_source *source = impl_from_IMFMediaSource(iface);
    ULONG refcount = InterlockedDecrement(&source->refcount);
    struct request *request, *next;
    unsigned int i;
    DWORD j;

    if (refcount)
        return refcount;

    for (i = 0; i < source->child_count; ++i)
    {
        struct child_source *child = &source->children[i];

        for (j = 0; child->streams && j < child->stream_count; ++j)
        {
            if (child->streams[j].descriptor)
                IMFStreamDescriptor_Release(child->streams[j].descriptor);
            if (child->streams[j].child_descriptor)
                IMFStreamDescriptor_Release(child->streams[j].child_descriptor);
        }
        free(child->streams);
        if (child->pd)
            IMFPresentationDescriptor_Release(child->pd);
        if (child->source)
            IMFMediaSource_Release(child->source);
    }
    LIST_FOR_EACH_ENTRY_SAFE(request, next, &source->requests, struct request, entry)
        free(request);
    if (source->pd)
        IMFPresentationDescriptor_Release(source->pd);
    if (source->queue)
        IMFMediaEventQueue_Release(source->queue);
    DeleteCriticalSection(&source->cs);
    free(source);
    return 0;
}

static HRESULT WINAPI aggregate_source_GetEvent(IMFMediaSource *iface, DWORD flags, IMFMediaEvent **event)
{
    return IMFMediaEventQueue_GetEvent(impl_from_IMFMediaSource(iface)->queue, flags, event);
}

static HRESULT WINAPI aggregate_source_BeginGetEvent(IMFMediaSource *iface, IMFAsyncCallback *callback, IUnknown *state)
{
    return IMFMediaEventQueue_BeginGetEvent(impl_from_IMFMediaSource(iface)->queue, callback, state);
}

static HRESULT WINAPI aggregate_source_EndGetEvent(IMFMediaSource *iface, IMFAsyncResult *result, IMFMediaEvent **event)
{
    return IMFMediaEventQueue_EndGetEvent(impl_from_IMFMediaSource(iface)->queue, result, event);
}

static HRESULT WINAPI aggregate_source_QueueEvent(IMFMediaSource *iface, MediaEventType type, REFGUID extended_type,
        HRESULT status, const PROPVARIANT *value)
{
    return IMFMediaEventQueue_QueueEventParamVar(impl_from_IMFMediaSource(iface)->queue, type, extended_type, status, value);
}

static HRESULT WINAPI aggregate_source_GetCharacteristics(IMFMediaSource *iface, DWORD *characteristics)
{
    const DWORD any = MFMEDIASOURCE_IS_LIVE | MFMEDIASOURCE_HAS_SLOW_SEEK | MFMEDIASOURCE_HAS_MULTIPLE_PRESENTATIONS;
    struct aggregate_source *source = impl_from_IMFMediaSource(iface);
    DWORD common = ~0u, either = 0, flags;
    unsigned int i;
    HRESULT hr = S_OK;

    TRACE("%p, %p.\n", iface, characteristics);

    if (!characteristics)
        return E_POINTER;
    EnterCriticalSection(&source->cs);
    if (source->state == SOURCE_SHUT_DOWN)
        hr = MF_E_SHUTDOWN;
    for (i = 0; SUCCEEDED(hr) && i < source->child_count; ++i)
    {
        if (SUCCEEDED(hr = IMFMediaSource_GetCharacteristics(source->children[i].source, &flags)))
        {
            common &= flags;
            either |= flags;
        }
    }
    LeaveCriticalSection(&source->cs);
    if (SUCCEEDED(hr))
        *characteristics = (common & ~any) | (either & any);
    return hr;
}

static HRESULT WINAPI aggregate_source_CreatePresentationDescriptor(IMFMediaSource *iface, IMFPresentationDescriptor **pd)
{
    struct aggregate_source *source = impl_from_IMFMediaSource(iface);
    HRESULT hr;

    TRACE("%p, %p.\n", iface, pd);

    if (!pd)
        return E_POINTER;
    EnterCriticalSection(&source->cs);
    if (source->state == SOURCE_SHUT_DOWN)
        hr = MF_E_SHUTDOWN;
    else
        hr = IMFPresentationDescriptor_Clone(source->pd, pd);
    LeaveCriticalSection(&source->cs);
    return hr;
}

static struct child_stream *find_stream(struct aggregate_source *source, IMFStreamDescriptor *descriptor,
        unsigned int *child_index, DWORD *stream_index)
{
    DWORD id, other;
    unsigned int i;
    DWORD j;

    if (FAILED(IMFStreamDescriptor_GetStreamIdentifier(descriptor, &id)))
        return NULL;
    for (i = 0; i < source->child_count; ++i)
    {
        for (j = 0; j < source->children[i].stream_count; ++j)
        {
            if (SUCCEEDED(IMFStreamDescriptor_GetStreamIdentifier(source->children[i].streams[j].descriptor, &other))
                    && other == id)
            {
                *child_index = i;
                *stream_index = j;
                return &source->children[i].streams[j];
            }
        }
    }
    return NULL;
}

static HRESULT copy_current_type(IMFStreamDescriptor *from, IMFStreamDescriptor *to)
{
    IMFMediaTypeHandler *source_handler, *target_handler;
    IMFMediaType *type;
    HRESULT hr;

    if (FAILED(hr = IMFStreamDescriptor_GetMediaTypeHandler(from, &source_handler)))
        return hr;
    if (SUCCEEDED(IMFMediaTypeHandler_GetCurrentMediaType(source_handler, &type)))
    {
        if (SUCCEEDED(hr = IMFStreamDescriptor_GetMediaTypeHandler(to, &target_handler)))
        {
            hr = IMFMediaTypeHandler_SetCurrentMediaType(target_handler, type);
            IMFMediaTypeHandler_Release(target_handler);
        }
        IMFMediaType_Release(type);
    }
    IMFMediaTypeHandler_Release(source_handler);
    return hr;
}

/* Carries the stream selection and the media types over to the descriptors of the children. */
static HRESULT apply_selection(struct aggregate_source *source, IMFPresentationDescriptor *pd, UINT64 *selected_children)
{
    IMFStreamDescriptor *descriptor;
    struct child_stream *stream;
    unsigned int child;
    DWORD count, i, index;
    BOOL selected;
    HRESULT hr;

    *selected_children = 0;
    if (FAILED(hr = IMFPresentationDescriptor_GetStreamDescriptorCount(pd, &count)))
        return hr;
    for (i = 0; i < count; ++i)
    {
        if (FAILED(hr = IMFPresentationDescriptor_GetStreamDescriptorByIndex(pd, i, &selected, &descriptor)))
            return hr;
        if (!(stream = find_stream(source, descriptor, &child, &index)))
            hr = MF_E_INVALIDREQUEST;
        else if (!selected)
            hr = IMFPresentationDescriptor_DeselectStream(source->children[child].pd, index);
        else if (SUCCEEDED(hr = IMFPresentationDescriptor_SelectStream(source->children[child].pd, index)))
        {
            hr = copy_current_type(descriptor, stream->child_descriptor);
            *selected_children |= (UINT64)1 << child;
        }
        IMFStreamDescriptor_Release(descriptor);
        if (FAILED(hr))
            return hr;
    }
    return *selected_children ? S_OK : MF_E_MEDIA_SOURCE_NO_STREAMS_SELECTED;
}

static struct request *add_request(struct aggregate_source *source, MediaEventType event, BOOL silent)
{
    struct request *request;

    if (!(request = calloc(1, sizeof(*request))))
        return NULL;
    request->child_event = request->event = event;
    request->silent = silent;
    list_add_tail(&source->requests, &request->entry);
    return request;
}

static void finish_request(struct request *request)
{
    list_remove(&request->entry);
    free(request);
}

static void stop_children(struct aggregate_source *source, UINT64 mask)
{
    struct request *request;
    unsigned int i;

    if (!mask || !(request = add_request(source, MESourceStopped, TRUE)))
        return;
    for (i = 0; i < source->child_count; ++i)
    {
        if (mask >> i & 1 && SUCCEEDED(IMFMediaSource_Stop(source->children[i].source)))
            request->pending |= (UINT64)1 << i;
    }
    if (!request->pending)
        finish_request(request);
}

/* The children are in different states: only the stopped state is the same for all of them. */
static void stop_after_failure(struct aggregate_source *source)
{
    stop_children(source, source->active);
    source->active = source->ended = 0;
    source->state = SOURCE_STOPPED;
}

static HRESULT WINAPI aggregate_source_Start(IMFMediaSource *iface, IMFPresentationDescriptor *pd, const GUID *format,
        const PROPVARIANT *position)
{
    struct aggregate_source *source = impl_from_IMFMediaSource(iface);
    struct request *request;
    UINT64 selected = 0;
    unsigned int i;
    HRESULT hr;

    TRACE("%p, %p, %s, %p.\n", iface, pd, debugstr_guid(format), position);

    if (!pd || !position)
        return E_INVALIDARG;

    EnterCriticalSection(&source->cs);
    if (source->state == SOURCE_SHUT_DOWN)
        hr = MF_E_SHUTDOWN;
    else if (SUCCEEDED(hr = apply_selection(source, pd, &selected)))
    {
        stop_children(source, source->active & ~selected);
        source->active &= selected;
        if (!(request = add_request(source, MESourceStarted, FALSE)))
            hr = E_OUTOFMEMORY;
        else
        {
            if (source->state != SOURCE_STOPPED && position->vt != VT_EMPTY)
                request->event = MESourceSeeked;
            for (i = 0; SUCCEEDED(hr) && i < source->child_count; ++i)
            {
                if (selected >> i & 1 && SUCCEEDED(hr = IMFMediaSource_Start(source->children[i].source,
                        source->children[i].pd, format, position)))
                {
                    request->pending |= (UINT64)1 << i;
                    source->active |= (UINT64)1 << i;
                }
            }
            source->ended = 0;
            if (SUCCEEDED(hr))
                source->state = SOURCE_STARTED;
            else
            {
                request->silent = TRUE;
                if (!request->pending)
                    finish_request(request);
                stop_after_failure(source);
            }
        }
    }
    LeaveCriticalSection(&source->cs);
    return hr;
}

static HRESULT WINAPI aggregate_source_Stop(IMFMediaSource *iface)
{
    struct aggregate_source *source = impl_from_IMFMediaSource(iface);
    struct request *request;
    unsigned int i;
    HRESULT hr = S_OK;

    TRACE("%p.\n", iface);

    EnterCriticalSection(&source->cs);
    if (source->state == SOURCE_SHUT_DOWN)
        hr = MF_E_SHUTDOWN;
    else if (!source->active)
        hr = IMFMediaEventQueue_QueueEventParamVar(source->queue, MESourceStopped, &GUID_NULL, S_OK, NULL);
    else if (!(request = add_request(source, MESourceStopped, FALSE)))
        hr = E_OUTOFMEMORY;
    else
    {
        for (i = 0; i < source->child_count; ++i)
        {
            HRESULT child_hr;

            if (!(source->active >> i & 1))
                continue;
            if (SUCCEEDED(child_hr = IMFMediaSource_Stop(source->children[i].source)))
                request->pending |= (UINT64)1 << i;
            else
                hr = child_hr;
        }
        if (FAILED(hr))
            request->silent = TRUE;
        if (!request->pending)
            finish_request(request);
        source->active = source->ended = 0;
        source->state = SOURCE_STOPPED;
    }
    LeaveCriticalSection(&source->cs);
    return hr;
}

static HRESULT WINAPI aggregate_source_Pause(IMFMediaSource *iface)
{
    struct aggregate_source *source = impl_from_IMFMediaSource(iface);
    struct request *request;
    unsigned int i;
    HRESULT hr = S_OK;

    TRACE("%p.\n", iface);

    EnterCriticalSection(&source->cs);
    if (source->state == SOURCE_SHUT_DOWN)
        hr = MF_E_SHUTDOWN;
    else if (source->state != SOURCE_STARTED)
        hr = MF_E_INVALID_STATE_TRANSITION;
    else if (!(request = add_request(source, MESourcePaused, FALSE)))
        hr = E_OUTOFMEMORY;
    else
    {
        for (i = 0; SUCCEEDED(hr) && i < source->child_count; ++i)
        {
            if (source->active >> i & 1 && SUCCEEDED(hr = IMFMediaSource_Pause(source->children[i].source)))
                request->pending |= (UINT64)1 << i;
        }
        if (FAILED(hr))
            request->silent = TRUE;
        if (!request->pending)
            finish_request(request);
        if (SUCCEEDED(hr))
            source->state = SOURCE_PAUSED;
        else
            stop_after_failure(source);
    }
    LeaveCriticalSection(&source->cs);
    return hr;
}

static HRESULT WINAPI aggregate_source_Shutdown(IMFMediaSource *iface)
{
    struct aggregate_source *source = impl_from_IMFMediaSource(iface);
    IMFMediaStream *stream;
    unsigned int i;
    DWORD j;

    TRACE("%p.\n", iface);

    EnterCriticalSection(&source->cs);
    if (source->state == SOURCE_SHUT_DOWN)
    {
        LeaveCriticalSection(&source->cs);
        return MF_E_SHUTDOWN;
    }
    source->state = SOURCE_SHUT_DOWN;
    LeaveCriticalSection(&source->cs);

    IMFMediaEventQueue_Shutdown(source->queue);
    for (i = 0; i < source->child_count; ++i)
        IMFMediaSource_Shutdown(source->children[i].source);
    for (i = 0; i < source->child_count; ++i)
    {
        for (j = 0; j < source->children[i].stream_count; ++j)
        {
            EnterCriticalSection(&source->cs);
            stream = source->children[i].streams[j].stream;
            source->children[i].streams[j].stream = NULL;
            LeaveCriticalSection(&source->cs);
            if (stream)
                IMFMediaStream_Release(stream);
        }
    }
    return S_OK;
}

static const IMFMediaSourceVtbl aggregate_source_vtbl =
{
    aggregate_source_QueryInterface,
    aggregate_source_AddRef,
    aggregate_source_Release,
    aggregate_source_GetEvent,
    aggregate_source_BeginGetEvent,
    aggregate_source_EndGetEvent,
    aggregate_source_QueueEvent,
    aggregate_source_GetCharacteristics,
    aggregate_source_CreatePresentationDescriptor,
    aggregate_source_Start,
    aggregate_source_Stop,
    aggregate_source_Pause,
    aggregate_source_Shutdown,
};

static HRESULT WINAPI events_callback_QueryInterface(IMFAsyncCallback *iface, REFIID riid, void **out)
{
    if (!IsEqualIID(riid, &IID_IMFAsyncCallback) && !IsEqualIID(riid, &IID_IUnknown))
    {
        *out = NULL;
        return E_NOINTERFACE;
    }
    *out = iface;
    IMFAsyncCallback_AddRef(iface);
    return S_OK;
}

static ULONG WINAPI events_callback_AddRef(IMFAsyncCallback *iface)
{
    return IMFMediaSource_AddRef(&impl_from_events_callback(iface)->IMFMediaSource_iface);
}

static ULONG WINAPI events_callback_Release(IMFAsyncCallback *iface)
{
    return IMFMediaSource_Release(&impl_from_events_callback(iface)->IMFMediaSource_iface);
}

static HRESULT WINAPI events_callback_GetParameters(IMFAsyncCallback *iface, DWORD *flags, DWORD *queue)
{
    return E_NOTIMPL;
}

static HRESULT get_wrapped_stream(struct aggregate_source *source, struct child_source *child, IMFMediaStream *stream,
        IMFMediaStream **wrapped)
{
    IMFStreamDescriptor *descriptor;
    struct aggregate_stream *object;
    DWORD id, other, i;
    HRESULT hr;

    if (FAILED(hr = IMFMediaStream_GetStreamDescriptor(stream, &descriptor)))
        return hr;
    hr = IMFStreamDescriptor_GetStreamIdentifier(descriptor, &id);
    IMFStreamDescriptor_Release(descriptor);
    if (FAILED(hr))
        return hr;

    for (i = 0; i < child->stream_count; ++i)
    {
        if (SUCCEEDED(IMFStreamDescriptor_GetStreamIdentifier(child->streams[i].child_descriptor, &other)) && other == id)
            break;
    }
    if (i == child->stream_count)
        return MF_E_INVALIDSTREAMNUMBER;

    if (child->streams[i].stream && impl_from_IMFMediaStream(child->streams[i].stream)->stream != stream)
    {
        IMFMediaStream_Release(child->streams[i].stream);
        child->streams[i].stream = NULL;
    }
    if (!child->streams[i].stream)
    {
        if (!(object = calloc(1, sizeof(*object))))
            return E_OUTOFMEMORY;
        object->IMFMediaStream_iface.lpVtbl = &aggregate_stream_vtbl;
        object->refcount = 1;
        object->source = source;
        IMFMediaSource_AddRef(&source->IMFMediaSource_iface);
        IMFMediaStream_AddRef((object->stream = stream));
        IMFStreamDescriptor_AddRef((object->descriptor = child->streams[i].descriptor));
        child->streams[i].stream = &object->IMFMediaStream_iface;
    }
    IMFMediaStream_AddRef((*wrapped = child->streams[i].stream));
    return S_OK;
}

static HRESULT forward_stream(struct aggregate_source *source, struct child_source *child, MediaEventType type,
        IMFMediaEvent *event)
{
    IMFMediaStream *stream, *wrapped;
    PROPVARIANT value;
    HRESULT hr;

    if (FAILED(hr = IMFMediaEvent_GetValue(event, &value)))
        return hr;
    if (value.vt != VT_UNKNOWN || !value.punkVal)
        hr = MF_E_UNEXPECTED;
    else if (SUCCEEDED(hr = IUnknown_QueryInterface(value.punkVal, &IID_IMFMediaStream, (void **)&stream)))
    {
        if (SUCCEEDED(hr = get_wrapped_stream(source, child, stream, &wrapped)))
        {
            hr = IMFMediaEventQueue_QueueEventParamUnk(source->queue, type, &GUID_NULL, S_OK, (IUnknown *)wrapped);
            IMFMediaStream_Release(wrapped);
        }
        IMFMediaStream_Release(stream);
    }
    PropVariantClear(&value);
    return hr;
}

static void answer_request(struct aggregate_source *source, unsigned int child, MediaEventType type, HRESULT status,
        IMFMediaEvent *event)
{
    struct request *request;
    PROPVARIANT value;

    if (type == MESourceSeeked)
        type = MESourceStarted;
    LIST_FOR_EACH_ENTRY(request, &source->requests, struct request, entry)
    {
        if (request->child_event != type || !(request->pending >> child & 1))
            continue;
        request->pending &= ~((UINT64)1 << child);
        if (FAILED(status) && SUCCEEDED(request->status))
            request->status = status;
        if (request->pending)
            return;
        if (!request->silent)
        {
            PropVariantInit(&value);
            if (SUCCEEDED(request->status))
                IMFMediaEvent_GetValue(event, &value);
            else if (type == MESourceStarted || (type == MESourcePaused && source->state == SOURCE_PAUSED))
            {
                request->event = type;
                stop_after_failure(source);
            }
            IMFMediaEventQueue_QueueEventParamVar(source->queue, request->event, &GUID_NULL, request->status, &value);
            PropVariantClear(&value);
        }
        finish_request(request);
        return;
    }
}

static void process_child_event(struct aggregate_source *source, unsigned int child, IMFMediaEvent *event)
{
    MediaEventType type;
    HRESULT status, hr;

    if (FAILED(IMFMediaEvent_GetType(event, &type)) || FAILED(IMFMediaEvent_GetStatus(event, &status)))
        return;
    TRACE("%p, child %u, event %lu, status %#lx.\n", source, child, type, status);

    switch (type)
    {
        case MENewStream:
        case MEUpdatedStream:
            if (FAILED(hr = forward_stream(source, &source->children[child], type, event)))
                IMFMediaEventQueue_QueueEventParamVar(source->queue, MEError, &GUID_NULL, hr, NULL);
            break;
        case MESourceStarted:
        case MESourceSeeked:
        case MESourceStopped:
        case MESourcePaused:
            answer_request(source, child, type, status, event);
            break;
        case MEEndOfPresentation:
            if (!(source->active >> child & 1) || source->ended >> child & 1)
                break;
            source->ended |= (UINT64)1 << child;
            if (source->ended == source->active)
                IMFMediaEventQueue_QueueEventParamVar(source->queue, type, &GUID_NULL, S_OK, NULL);
            break;
        default:
            IMFMediaEventQueue_QueueEvent(source->queue, event);
            break;
    }
}

static HRESULT WINAPI events_callback_Invoke(IMFAsyncCallback *iface, IMFAsyncResult *result)
{
    struct aggregate_source *source = impl_from_events_callback(iface);
    IUnknown *state = IMFAsyncResult_GetStateNoAddRef(result);
    IMFMediaEvent *event;
    unsigned int i;
    HRESULT hr;

    for (i = 0; i < source->child_count; ++i)
    {
        if ((IUnknown *)source->children[i].source == state)
            break;
    }
    if (i == source->child_count)
        return E_UNEXPECTED;

    if (FAILED(hr = IMFMediaSource_EndGetEvent(source->children[i].source, result, &event)))
        return hr;
    EnterCriticalSection(&source->cs);
    if (source->state != SOURCE_SHUT_DOWN)
        process_child_event(source, i, event);
    LeaveCriticalSection(&source->cs);
    IMFMediaEvent_Release(event);

    return IMFMediaSource_BeginGetEvent(source->children[i].source, iface, state);
}

static const IMFAsyncCallbackVtbl events_callback_vtbl =
{
    events_callback_QueryInterface,
    events_callback_AddRef,
    events_callback_Release,
    events_callback_GetParameters,
    events_callback_Invoke,
};

static HRESULT create_stream_descriptor(IMFStreamDescriptor *child, DWORD id, IMFStreamDescriptor **out)
{
    IMFMediaTypeHandler *handler;
    IMFMediaType **types = NULL;
    DWORD count = 0, i;
    HRESULT hr;

    if (FAILED(hr = IMFStreamDescriptor_GetMediaTypeHandler(child, &handler)))
        return hr;
    if (SUCCEEDED(hr = IMFMediaTypeHandler_GetMediaTypeCount(handler, &count)) && !count)
        hr = MF_E_INVALIDMEDIATYPE;
    if (SUCCEEDED(hr) && !(types = calloc(count, sizeof(*types))))
        hr = E_OUTOFMEMORY;
    for (i = 0; SUCCEEDED(hr) && i < count; ++i)
        hr = IMFMediaTypeHandler_GetMediaTypeByIndex(handler, i, &types[i]);
    if (SUCCEEDED(hr) && SUCCEEDED(hr = MFCreateStreamDescriptor(id, count, types, out)))
    {
        if (FAILED(hr = IMFStreamDescriptor_CopyAllItems(child, (IMFAttributes *)*out))
                || FAILED(hr = copy_current_type(child, *out)))
        {
            IMFStreamDescriptor_Release(*out);
            *out = NULL;
        }
    }
    for (i = 0; types && i < count; ++i)
    {
        if (types[i])
            IMFMediaType_Release(types[i]);
    }
    free(types);
    IMFMediaTypeHandler_Release(handler);
    return hr;
}

static HRESULT create_presentation(struct aggregate_source *source)
{
    IMFStreamDescriptor **descriptors;
    UINT64 duration, longest = 0;
    DWORD total = 0, index = 0, j;
    unsigned int i;
    BOOL selected;
    HRESULT hr;

    for (i = 0; i < source->child_count; ++i)
    {
        struct child_source *child = &source->children[i];

        if (FAILED(hr = IMFMediaSource_CreatePresentationDescriptor(child->source, &child->pd))
                || FAILED(hr = IMFPresentationDescriptor_GetStreamDescriptorCount(child->pd, &child->stream_count)))
            return hr;
        if (!(child->streams = calloc(child->stream_count + 1, sizeof(*child->streams))))
            return E_OUTOFMEMORY;
        total += child->stream_count;
        if (SUCCEEDED(IMFPresentationDescriptor_GetUINT64(child->pd, &MF_PD_DURATION, &duration)))
            longest = max(longest, duration);
    }
    if (!(descriptors = calloc(total + 1, sizeof(*descriptors))))
        return E_OUTOFMEMORY;

    hr = S_OK;
    for (i = 0; SUCCEEDED(hr) && i < source->child_count; ++i)
    {
        struct child_source *child = &source->children[i];

        for (j = 0; SUCCEEDED(hr) && j < child->stream_count; ++j)
        {
            if (SUCCEEDED(hr = IMFPresentationDescriptor_GetStreamDescriptorByIndex(child->pd, j, &selected,
                    &child->streams[j].child_descriptor))
                    && SUCCEEDED(hr = create_stream_descriptor(child->streams[j].child_descriptor, index + 1,
                    &child->streams[j].descriptor)))
                descriptors[index++] = child->streams[j].descriptor;
        }
    }
    if (SUCCEEDED(hr))
        hr = MFCreatePresentationDescriptor(total, descriptors, &source->pd);
    free(descriptors);

    index = 0;
    for (i = 0; SUCCEEDED(hr) && i < source->child_count; ++i)
    {
        for (j = 0; SUCCEEDED(hr) && j < source->children[i].stream_count; ++j, ++index)
        {
            IMFStreamDescriptor *descriptor;

            if (SUCCEEDED(hr = IMFPresentationDescriptor_GetStreamDescriptorByIndex(source->children[i].pd, j, &selected,
                    &descriptor)))
            {
                IMFStreamDescriptor_Release(descriptor);
                hr = selected ? IMFPresentationDescriptor_SelectStream(source->pd, index)
                        : IMFPresentationDescriptor_DeselectStream(source->pd, index);
            }
        }
    }
    if (SUCCEEDED(hr) && longest)
        hr = IMFPresentationDescriptor_SetUINT64(source->pd, &MF_PD_DURATION, longest);
    return hr;
}

/***********************************************************************
 *      MFCreateAggregateSource (mf.@)
 */
HRESULT WINAPI MFCreateAggregateSource(IMFCollection *collection, IMFMediaSource **out)
{
    struct aggregate_source *source;
    IUnknown *element;
    DWORD count = 0, i;
    HRESULT hr;

    TRACE("%p, %p.\n", collection, out);

    if (!collection || !out)
        return E_POINTER;
    *out = NULL;
    if (FAILED(hr = IMFCollection_GetElementCount(collection, &count)))
        return hr;
    if (!count || count > MAX_CHILDREN)
        return E_INVALIDARG;

    if (!(source = calloc(1, offsetof(struct aggregate_source, children[count]))))
        return E_OUTOFMEMORY;
    source->IMFMediaSource_iface.lpVtbl = &aggregate_source_vtbl;
    source->events_callback.lpVtbl = &events_callback_vtbl;
    source->refcount = 1;
    source->child_count = count;
    list_init(&source->requests);
    InitializeCriticalSection(&source->cs);

    hr = MFCreateEventQueue(&source->queue);
    for (i = 0; SUCCEEDED(hr) && i < count; ++i)
    {
        if (SUCCEEDED(hr = IMFCollection_GetElement(collection, i, &element)))
        {
            hr = IUnknown_QueryInterface(element, &IID_IMFMediaSource, (void **)&source->children[i].source);
            IUnknown_Release(element);
        }
    }
    if (SUCCEEDED(hr))
        hr = create_presentation(source);
    for (i = 0; SUCCEEDED(hr) && i < count; ++i)
        hr = IMFMediaSource_BeginGetEvent(source->children[i].source, &source->events_callback,
                (IUnknown *)source->children[i].source);
    if (FAILED(hr))
    {
        IMFMediaSource_Release(&source->IMFMediaSource_iface);
        return hr;
    }
    *out = &source->IMFMediaSource_iface;
    return S_OK;
}
