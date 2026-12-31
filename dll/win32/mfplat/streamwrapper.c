/*
 * PROJECT:     LiberNT Media Foundation
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     COM and Windows Runtime streams over byte streams
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#define WIDL_using_Windows_Foundation
#define WIDL_using_Windows_Storage_Streams
#include "mfplat_private.h"
#include "initguid.h"
#include "roapi.h"
#include "shcore.h"
#include "windows.storage.streams.h"

WINE_DEFAULT_DEBUG_CHANNEL(mfplat);

DEFINE_GUID(MF_WRAPPED_OBJECT, 0x2b182c4c, 0xd6ac, 0x49f4, 0x89, 0x15, 0xf7, 0x18, 0x87, 0xdb, 0x70, 0xcd);

struct com_stream
{
    IStream IStream_iface;
    LONG refcount;
    IMFByteStream *bytestream;
};

static struct com_stream *impl_from_IStream(IStream *iface)
{
    return CONTAINING_RECORD(iface, struct com_stream, IStream_iface);
}

static HRESULT WINAPI com_stream_QueryInterface(IStream *iface, REFIID riid, void **out)
{
    if (IsEqualIID(riid, &IID_IStream) || IsEqualIID(riid, &IID_ISequentialStream) || IsEqualIID(riid, &IID_IUnknown))
    {
        IStream_AddRef(iface);
        *out = iface;
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI com_stream_AddRef(IStream *iface)
{
    return InterlockedIncrement(&impl_from_IStream(iface)->refcount);
}

static ULONG WINAPI com_stream_Release(IStream *iface)
{
    struct com_stream *stream = impl_from_IStream(iface);
    ULONG refcount = InterlockedDecrement(&stream->refcount);

    if (!refcount)
    {
        IMFByteStream_Release(stream->bytestream);
        free(stream);
    }
    return refcount;
}

static HRESULT WINAPI com_stream_Read(IStream *iface, void *data, ULONG size, ULONG *read_size)
{
    ULONG done = 0;
    HRESULT hr;

    if (!data)
        return STG_E_INVALIDPOINTER;
    hr = IMFByteStream_Read(impl_from_IStream(iface)->bytestream, data, size, &done);
    if (read_size)
        *read_size = done;
    if (FAILED(hr))
        return hr;
    return done < size ? S_FALSE : S_OK;
}

static HRESULT WINAPI com_stream_Write(IStream *iface, const void *data, ULONG size, ULONG *written)
{
    ULONG done = 0;
    HRESULT hr;

    if (!data)
        return STG_E_INVALIDPOINTER;
    hr = IMFByteStream_Write(impl_from_IStream(iface)->bytestream, data, size, &done);
    if (written)
        *written = done;
    return hr;
}

static HRESULT WINAPI com_stream_Seek(IStream *iface, LARGE_INTEGER move, DWORD origin, ULARGE_INTEGER *position)
{
    IMFByteStream *bytestream = impl_from_IStream(iface)->bytestream;
    QWORD base = 0, target;
    HRESULT hr = S_OK;

    if (origin == STREAM_SEEK_CUR)
        hr = IMFByteStream_GetCurrentPosition(bytestream, &base);
    else if (origin == STREAM_SEEK_END)
        hr = IMFByteStream_GetLength(bytestream, &base);
    else if (origin != STREAM_SEEK_SET)
        return STG_E_INVALIDFUNCTION;
    if (FAILED(hr))
        return hr;

    target = base + move.QuadPart;
    if (move.QuadPart < 0 ? target > base : target < base)
        return STG_E_INVALIDFUNCTION;
    /* A stream that cannot seek still tells its position. */
    if ((origin != STREAM_SEEK_CUR || move.QuadPart)
            && FAILED(hr = IMFByteStream_SetCurrentPosition(bytestream, target)))
        return hr;
    if (position)
        position->QuadPart = target;
    return S_OK;
}

static HRESULT WINAPI com_stream_SetSize(IStream *iface, ULARGE_INTEGER size)
{
    return IMFByteStream_SetLength(impl_from_IStream(iface)->bytestream, size.QuadPart);
}

static HRESULT WINAPI com_stream_CopyTo(IStream *iface, IStream *dest, ULARGE_INTEGER size,
        ULARGE_INTEGER *read_size, ULARGE_INTEGER *written)
{
    ULONGLONG left = size.QuadPart, total_read = 0, total_written = 0;
    ULONG chunk, done;
    HRESULT hr = S_OK;
    BYTE *data;

    if (!dest)
        return STG_E_INVALIDPOINTER;
    if (!(data = malloc(0x10000)))
        return E_OUTOFMEMORY;
    while (left)
    {
        chunk = min(left, 0x10000);
        if (FAILED(hr = IStream_Read(iface, data, chunk, &done)) || !done)
            break;
        total_read += done;
        left -= done;
        chunk = done;
        done = 0;
        hr = IStream_Write(dest, data, chunk, &done);
        total_written += done;
        if (SUCCEEDED(hr) && done != chunk)
            hr = STG_E_MEDIUMFULL;
        if (FAILED(hr))
            break;
    }
    free(data);
    if (read_size)
        read_size->QuadPart = total_read;
    if (written)
        written->QuadPart = total_written;
    return FAILED(hr) ? hr : S_OK;
}

static HRESULT WINAPI com_stream_Commit(IStream *iface, DWORD flags)
{
    return IMFByteStream_Flush(impl_from_IStream(iface)->bytestream);
}

static HRESULT WINAPI com_stream_Revert(IStream *iface)
{
    return E_NOTIMPL;
}

static HRESULT WINAPI com_stream_LockRegion(IStream *iface, ULARGE_INTEGER offset, ULARGE_INTEGER size, DWORD type)
{
    return STG_E_INVALIDFUNCTION;
}

static HRESULT WINAPI com_stream_UnlockRegion(IStream *iface, ULARGE_INTEGER offset, ULARGE_INTEGER size, DWORD type)
{
    return STG_E_INVALIDFUNCTION;
}

static HRESULT WINAPI com_stream_Stat(IStream *iface, STATSTG *stat, DWORD flags)
{
    struct com_stream *stream = impl_from_IStream(iface);
    IMFAttributes *attributes;
    DWORD capabilities;
    QWORD length;
    UINT32 size;
    HRESULT hr;

    if (!stat)
        return STG_E_INVALIDPOINTER;
    memset(stat, 0, sizeof(*stat));
    stat->type = STGTY_STREAM;
    if (FAILED(hr = IMFByteStream_GetCapabilities(stream->bytestream, &capabilities)))
        return hr;
    if ((capabilities & MFBYTESTREAM_IS_READABLE) && (capabilities & MFBYTESTREAM_IS_WRITABLE))
        stat->grfMode = STGM_READWRITE;
    else
        stat->grfMode = capabilities & MFBYTESTREAM_IS_WRITABLE ? STGM_WRITE : STGM_READ;
    /* The length of a network stream can be unknown. */
    if (SUCCEEDED(IMFByteStream_GetLength(stream->bytestream, &length)))
        stat->cbSize.QuadPart = length;

    if (SUCCEEDED(IMFByteStream_QueryInterface(stream->bytestream, &IID_IMFAttributes, (void **)&attributes)))
    {
        if (FAILED(IMFAttributes_GetBlob(attributes, &MF_BYTESTREAM_LAST_MODIFIED_TIME, (UINT8 *)&stat->mtime,
                sizeof(stat->mtime), NULL)))
            memset(&stat->mtime, 0, sizeof(stat->mtime));
        if (!(flags & STATFLAG_NONAME))
            hr = IMFAttributes_GetAllocatedString(attributes, &MF_BYTESTREAM_ORIGIN_NAME, &stat->pwcsName, &size);
        IMFAttributes_Release(attributes);
    }
    return hr == E_OUTOFMEMORY ? hr : S_OK;
}

static HRESULT WINAPI com_stream_Clone(IStream *iface, IStream **clone)
{
    if (!clone)
        return STG_E_INVALIDPOINTER;
    *clone = NULL;
    return E_NOTIMPL;
}

static const IStreamVtbl com_stream_vtbl =
{
    com_stream_QueryInterface,
    com_stream_AddRef,
    com_stream_Release,
    com_stream_Read,
    com_stream_Write,
    com_stream_Seek,
    com_stream_SetSize,
    com_stream_CopyTo,
    com_stream_Commit,
    com_stream_Revert,
    com_stream_LockRegion,
    com_stream_UnlockRegion,
    com_stream_Stat,
    com_stream_Clone,
};

/***********************************************************************
 *      MFCreateStreamOnMFByteStream (mfplat.@)
 */
HRESULT WINAPI MFCreateStreamOnMFByteStream(IMFByteStream *bytestream, IStream **out)
{
    struct com_stream *stream;

    TRACE("%p, %p.\n", bytestream, out);

    if (!bytestream || !out)
        return E_POINTER;
    *out = NULL;
    if (!(stream = calloc(1, sizeof(*stream))))
        return E_OUTOFMEMORY;
    stream->IStream_iface.lpVtbl = &com_stream_vtbl;
    stream->refcount = 1;
    IMFByteStream_AddRef((stream->bytestream = bytestream));
    *out = &stream->IStream_iface;
    return S_OK;
}

/* The Windows Runtime stream comes from shcore. This object only adds the way back to the byte stream. */
struct random_stream
{
    IRandomAccessStream IRandomAccessStream_iface;
    IInputStream IInputStream_iface;
    IOutputStream IOutputStream_iface;
    IClosable IClosable_iface;
    IMFGetService IMFGetService_iface;
    LONG refcount;

    IMFByteStream *bytestream;
    IRandomAccessStream *random;
    IInputStream *input;
    IOutputStream *output;
    IClosable *closable;
};

static struct random_stream *impl_from_IRandomAccessStream(IRandomAccessStream *iface)
{
    return CONTAINING_RECORD(iface, struct random_stream, IRandomAccessStream_iface);
}

static HRESULT WINAPI random_stream_QueryInterface(IRandomAccessStream *iface, REFIID riid, void **out)
{
    struct random_stream *stream = impl_from_IRandomAccessStream(iface);

    if (IsEqualIID(riid, &IID_IRandomAccessStream) || IsEqualIID(riid, &IID_IInspectable)
            || IsEqualIID(riid, &IID_IAgileObject) || IsEqualIID(riid, &IID_IUnknown))
        *out = iface;
    else if (IsEqualIID(riid, &IID_IInputStream))
        *out = &stream->IInputStream_iface;
    else if (IsEqualIID(riid, &IID_IOutputStream))
        *out = &stream->IOutputStream_iface;
    else if (IsEqualIID(riid, &IID_IClosable))
        *out = &stream->IClosable_iface;
    else if (IsEqualIID(riid, &IID_IMFGetService))
        *out = &stream->IMFGetService_iface;
    else
    {
        *out = NULL;
        return E_NOINTERFACE;
    }
    IRandomAccessStream_AddRef(iface);
    return S_OK;
}

static ULONG WINAPI random_stream_AddRef(IRandomAccessStream *iface)
{
    return InterlockedIncrement(&impl_from_IRandomAccessStream(iface)->refcount);
}

static ULONG WINAPI random_stream_Release(IRandomAccessStream *iface)
{
    struct random_stream *stream = impl_from_IRandomAccessStream(iface);
    ULONG refcount = InterlockedDecrement(&stream->refcount);

    if (!refcount)
    {
        if (stream->input)
            IInputStream_Release(stream->input);
        if (stream->output)
            IOutputStream_Release(stream->output);
        if (stream->closable)
            IClosable_Release(stream->closable);
        if (stream->random)
            IRandomAccessStream_Release(stream->random);
        IMFByteStream_Release(stream->bytestream);
        free(stream);
    }
    return refcount;
}

static HRESULT WINAPI random_stream_GetIids(IRandomAccessStream *iface, ULONG *count, IID **iids)
{
    static const IID *const list[] = { &IID_IRandomAccessStream, &IID_IInputStream, &IID_IOutputStream, &IID_IClosable };
    unsigned int i;

    *count = 0;
    if (!(*iids = CoTaskMemAlloc(sizeof(**iids) * ARRAY_SIZE(list))))
        return E_OUTOFMEMORY;
    for (i = 0; i < ARRAY_SIZE(list); ++i)
        (*iids)[i] = *list[i];
    *count = ARRAY_SIZE(list);
    return S_OK;
}

static HRESULT WINAPI random_stream_GetRuntimeClassName(IRandomAccessStream *iface, HSTRING *name)
{
    return IRandomAccessStream_GetRuntimeClassName(impl_from_IRandomAccessStream(iface)->random, name);
}

static HRESULT WINAPI random_stream_GetTrustLevel(IRandomAccessStream *iface, TrustLevel *level)
{
    return IRandomAccessStream_GetTrustLevel(impl_from_IRandomAccessStream(iface)->random, level);
}

static HRESULT WINAPI random_stream_get_Size(IRandomAccessStream *iface, UINT64 *value)
{
    return IRandomAccessStream_get_Size(impl_from_IRandomAccessStream(iface)->random, value);
}

static HRESULT WINAPI random_stream_put_Size(IRandomAccessStream *iface, UINT64 value)
{
    return IRandomAccessStream_put_Size(impl_from_IRandomAccessStream(iface)->random, value);
}

static HRESULT WINAPI random_stream_GetInputStreamAt(IRandomAccessStream *iface, UINT64 position, IInputStream **out)
{
    return IRandomAccessStream_GetInputStreamAt(impl_from_IRandomAccessStream(iface)->random, position, out);
}

static HRESULT WINAPI random_stream_GetOutputStreamAt(IRandomAccessStream *iface, UINT64 position, IOutputStream **out)
{
    return IRandomAccessStream_GetOutputStreamAt(impl_from_IRandomAccessStream(iface)->random, position, out);
}

static HRESULT WINAPI random_stream_get_Position(IRandomAccessStream *iface, UINT64 *value)
{
    return IRandomAccessStream_get_Position(impl_from_IRandomAccessStream(iface)->random, value);
}

static HRESULT WINAPI random_stream_Seek(IRandomAccessStream *iface, UINT64 position)
{
    return IRandomAccessStream_Seek(impl_from_IRandomAccessStream(iface)->random, position);
}

static HRESULT WINAPI random_stream_CloneStream(IRandomAccessStream *iface, IRandomAccessStream **out)
{
    return IRandomAccessStream_CloneStream(impl_from_IRandomAccessStream(iface)->random, out);
}

static HRESULT WINAPI random_stream_get_CanRead(IRandomAccessStream *iface, BOOLEAN *value)
{
    return IRandomAccessStream_get_CanRead(impl_from_IRandomAccessStream(iface)->random, value);
}

static HRESULT WINAPI random_stream_get_CanWrite(IRandomAccessStream *iface, BOOLEAN *value)
{
    return IRandomAccessStream_get_CanWrite(impl_from_IRandomAccessStream(iface)->random, value);
}

static const IRandomAccessStreamVtbl random_stream_vtbl =
{
    random_stream_QueryInterface,
    random_stream_AddRef,
    random_stream_Release,
    random_stream_GetIids,
    random_stream_GetRuntimeClassName,
    random_stream_GetTrustLevel,
    random_stream_get_Size,
    random_stream_put_Size,
    random_stream_GetInputStreamAt,
    random_stream_GetOutputStreamAt,
    random_stream_get_Position,
    random_stream_Seek,
    random_stream_CloneStream,
    random_stream_get_CanRead,
    random_stream_get_CanWrite,
};

#define DEFINE_IUNKNOWN(prefix, type) \
static struct random_stream *impl_from_##type(type *iface) \
{ \
    return CONTAINING_RECORD(iface, struct random_stream, type##_iface); \
} \
static HRESULT WINAPI prefix##_QueryInterface(type *iface, REFIID riid, void **out) \
{ \
    return IRandomAccessStream_QueryInterface(&impl_from_##type(iface)->IRandomAccessStream_iface, riid, out); \
} \
static ULONG WINAPI prefix##_AddRef(type *iface) \
{ \
    return IRandomAccessStream_AddRef(&impl_from_##type(iface)->IRandomAccessStream_iface); \
} \
static ULONG WINAPI prefix##_Release(type *iface) \
{ \
    return IRandomAccessStream_Release(&impl_from_##type(iface)->IRandomAccessStream_iface); \
}

#define DEFINE_IINSPECTABLE(prefix, type) \
static HRESULT WINAPI prefix##_GetIids(type *iface, ULONG *count, IID **iids) \
{ \
    return IRandomAccessStream_GetIids(&impl_from_##type(iface)->IRandomAccessStream_iface, count, iids); \
} \
static HRESULT WINAPI prefix##_GetRuntimeClassName(type *iface, HSTRING *name) \
{ \
    return IRandomAccessStream_GetRuntimeClassName(&impl_from_##type(iface)->IRandomAccessStream_iface, name); \
} \
static HRESULT WINAPI prefix##_GetTrustLevel(type *iface, TrustLevel *level) \
{ \
    return IRandomAccessStream_GetTrustLevel(&impl_from_##type(iface)->IRandomAccessStream_iface, level); \
}

DEFINE_IUNKNOWN(input_stream, IInputStream)
DEFINE_IINSPECTABLE(input_stream, IInputStream)
DEFINE_IUNKNOWN(output_stream, IOutputStream)
DEFINE_IINSPECTABLE(output_stream, IOutputStream)
DEFINE_IUNKNOWN(closable, IClosable)
DEFINE_IINSPECTABLE(closable, IClosable)
DEFINE_IUNKNOWN(get_service, IMFGetService)

static HRESULT WINAPI input_stream_ReadAsync(IInputStream *iface, IBuffer *buffer, UINT32 count,
        InputStreamOptions options, IAsyncOperationWithProgress_IBuffer_UINT32 **operation)
{
    return IInputStream_ReadAsync(impl_from_IInputStream(iface)->input, buffer, count, options, operation);
}

static const IInputStreamVtbl input_stream_vtbl =
{
    input_stream_QueryInterface,
    input_stream_AddRef,
    input_stream_Release,
    input_stream_GetIids,
    input_stream_GetRuntimeClassName,
    input_stream_GetTrustLevel,
    input_stream_ReadAsync,
};

static HRESULT WINAPI output_stream_WriteAsync(IOutputStream *iface, IBuffer *buffer,
        IAsyncOperationWithProgress_UINT32_UINT32 **operation)
{
    return IOutputStream_WriteAsync(impl_from_IOutputStream(iface)->output, buffer, operation);
}

static HRESULT WINAPI output_stream_FlushAsync(IOutputStream *iface, IAsyncOperation_boolean **operation)
{
    return IOutputStream_FlushAsync(impl_from_IOutputStream(iface)->output, operation);
}

static const IOutputStreamVtbl output_stream_vtbl =
{
    output_stream_QueryInterface,
    output_stream_AddRef,
    output_stream_Release,
    output_stream_GetIids,
    output_stream_GetRuntimeClassName,
    output_stream_GetTrustLevel,
    output_stream_WriteAsync,
    output_stream_FlushAsync,
};

static HRESULT WINAPI closable_Close(IClosable *iface)
{
    return IClosable_Close(impl_from_IClosable(iface)->closable);
}

static const IClosableVtbl closable_vtbl =
{
    closable_QueryInterface,
    closable_AddRef,
    closable_Release,
    closable_GetIids,
    closable_GetRuntimeClassName,
    closable_GetTrustLevel,
    closable_Close,
};

static HRESULT WINAPI get_service_GetService(IMFGetService *iface, REFGUID service, REFIID riid, void **out)
{
    if (!IsEqualGUID(service, &MF_WRAPPED_OBJECT))
    {
        *out = NULL;
        return MF_E_UNSUPPORTED_SERVICE;
    }
    return IMFByteStream_QueryInterface(impl_from_IMFGetService(iface)->bytestream, riid, out);
}

static const IMFGetServiceVtbl get_service_vtbl =
{
    get_service_QueryInterface,
    get_service_AddRef,
    get_service_Release,
    get_service_GetService,
};

/***********************************************************************
 *      MFCreateStreamOnMFByteStreamEx (mfplat.@)
 */
HRESULT WINAPI MFCreateStreamOnMFByteStreamEx(IMFByteStream *bytestream, REFIID riid, void **out)
{
    struct random_stream *stream;
    IStream *com_stream;
    HRESULT hr;

    TRACE("%p, %s, %p.\n", bytestream, debugstr_guid(riid), out);

    if (!bytestream || !out)
        return E_POINTER;
    *out = NULL;
    if (!(stream = calloc(1, sizeof(*stream))))
        return E_OUTOFMEMORY;
    stream->IRandomAccessStream_iface.lpVtbl = &random_stream_vtbl;
    stream->IInputStream_iface.lpVtbl = &input_stream_vtbl;
    stream->IOutputStream_iface.lpVtbl = &output_stream_vtbl;
    stream->IClosable_iface.lpVtbl = &closable_vtbl;
    stream->IMFGetService_iface.lpVtbl = &get_service_vtbl;
    stream->refcount = 1;
    IMFByteStream_AddRef((stream->bytestream = bytestream));

    if (SUCCEEDED(hr = MFCreateStreamOnMFByteStream(bytestream, &com_stream)))
    {
        hr = CreateRandomAccessStreamOverStream(com_stream, BSOS_DEFAULT, &IID_IRandomAccessStream, (void **)&stream->random);
        IStream_Release(com_stream);
    }
    if (SUCCEEDED(hr))
        hr = IRandomAccessStream_QueryInterface(stream->random, &IID_IInputStream, (void **)&stream->input);
    if (SUCCEEDED(hr))
        hr = IRandomAccessStream_QueryInterface(stream->random, &IID_IOutputStream, (void **)&stream->output);
    if (SUCCEEDED(hr))
        hr = IRandomAccessStream_QueryInterface(stream->random, &IID_IClosable, (void **)&stream->closable);
    if (SUCCEEDED(hr))
        hr = IRandomAccessStream_QueryInterface(&stream->IRandomAccessStream_iface, riid, out);
    IRandomAccessStream_Release(&stream->IRandomAccessStream_iface);
    return hr;
}

/***********************************************************************
 *      MFCreateMFByteStreamOnStreamEx (mfplat.@)
 */
HRESULT WINAPI MFCreateMFByteStreamOnStreamEx(IUnknown *stream, IMFByteStream **bytestream)
{
    IStream *com_stream;
    HRESULT hr;

    TRACE("%p, %p.\n", stream, bytestream);

    if (!stream || !bytestream)
        return E_POINTER;
    *bytestream = NULL;
    if (FAILED(hr = CreateStreamOverRandomAccessStream(stream, &IID_IStream, (void **)&com_stream)))
        return hr;
    hr = MFCreateMFByteStreamOnStream(com_stream, bytestream);
    IStream_Release(com_stream);
    return hr;
}
