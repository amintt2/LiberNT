/*
 * PROJECT:     LiberNT Media Foundation
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Serialization of attributes and presentation descriptors
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS

#include "mfplat_private.h"
#include "wine/debug.h"

WINE_DEFAULT_DEBUG_CHANNEL(mfplat);

#define ATTRIBUTE_STREAM_MAGIC      MAKEFOURCC('L','N','A','S')
#define PRESENTATION_STREAM_MAGIC   MAKEFOURCC('L','N','P','D')
#define READ_CHUNK                  0x10000

struct attribute_stream_header
{
    UINT32 magic;
    UINT32 blob_size;
    UINT32 unknown_count;
};

struct byte_buffer
{
    BYTE *data;
    size_t size;
    size_t capacity;
    size_t position;
};

static HRESULT stream_write(IStream *stream, const void *data, ULONG size)
{
    ULONG written = 0;
    HRESULT hr;

    if (FAILED(hr = IStream_Write(stream, data, size, &written)))
        return hr;
    return written == size ? S_OK : STG_E_MEDIUMFULL;
}

static HRESULT stream_read(IStream *stream, void *data, ULONG size)
{
    BYTE *bytes = data;
    ULONG read;
    HRESULT hr;

    while (size)
    {
        read = 0;
        if (FAILED(hr = IStream_Read(stream, bytes, size, &read)))
            return hr;
        if (!read)
            return HRESULT_FROM_WIN32(ERROR_HANDLE_EOF);
        bytes += read;
        size -= read;
    }
    return S_OK;
}

/* The size comes from the stream, so memory grows only with the data that is really there. */
static HRESULT stream_read_blob(IStream *stream, DWORD size, BYTE **ret)
{
    DWORD position = 0, chunk;
    BYTE *data = NULL, *grown;
    HRESULT hr;

    *ret = NULL;
    while (position < size)
    {
        chunk = min(size - position, max(position, READ_CHUNK));
        if (!(grown = realloc(data, (size_t)position + chunk)))
        {
            free(data);
            return E_OUTOFMEMORY;
        }
        data = grown;
        if (FAILED(hr = stream_read(stream, data + position, chunk)))
        {
            free(data);
            return hr;
        }
        position += chunk;
    }

    *ret = data;
    return S_OK;
}

static HRESULT attributes_get_blob(IMFAttributes *attributes, BYTE **blob, UINT32 *size)
{
    HRESULT hr;

    if (FAILED(hr = MFGetAttributesAsBlobSize(attributes, size)))
        return hr;
    if (!(*blob = calloc(1, *size)))
        return E_OUTOFMEMORY;
    if (FAILED(hr = MFGetAttributesAsBlob(attributes, *blob, *size)))
    {
        free(*blob);
        *blob = NULL;
    }
    return hr;
}

static HRESULT attributes_get_unknowns(IMFAttributes *attributes, IMFAttributes **ret, UINT32 *unknown_count)
{
    PROPVARIANT value;
    UINT32 count, i;
    HRESULT hr;
    GUID key;

    if (FAILED(hr = MFCreateAttributes(ret, 0)))
        return hr;

    hr = IMFAttributes_GetCount(attributes, &count);
    for (i = 0; i < count && SUCCEEDED(hr); ++i)
    {
        PropVariantInit(&value);
        hr = IMFAttributes_GetItemByIndex(attributes, i, &key, &value);
        if (SUCCEEDED(hr) && value.vt == VT_UNKNOWN && value.punkVal)
            hr = IMFAttributes_SetUnknown(*ret, &key, value.punkVal);
        PropVariantClear(&value);
    }
    if (SUCCEEDED(hr))
        hr = IMFAttributes_GetCount(*ret, unknown_count);
    if (FAILED(hr))
    {
        IMFAttributes_Release(*ret);
        *ret = NULL;
    }
    return hr;
}

static void release_marshaled_unknowns(IStream *stream, ULARGE_INTEGER start, UINT32 count)
{
    LARGE_INTEGER position;
    GUID key;

    position.QuadPart = start.QuadPart;
    if (FAILED(IStream_Seek(stream, position, STREAM_SEEK_SET, NULL)))
        return;
    while (count-- && SUCCEEDED(stream_read(stream, &key, sizeof(key))) && SUCCEEDED(CoReleaseMarshalData(stream)))
        ;
    IStream_Seek(stream, position, STREAM_SEEK_SET, NULL);
}

static HRESULT write_unknowns(IStream *stream, IMFObjectReferenceStream *reference_stream, IMFAttributes *unknowns,
        UINT32 count)
{
    LARGE_INTEGER zero = {{0}};
    ULARGE_INTEGER start;
    PROPVARIANT value;
    HRESULT hr = S_OK;
    UINT32 i;
    GUID key;

    if (!reference_stream && FAILED(hr = IStream_Seek(stream, zero, STREAM_SEEK_CUR, &start)))
        return hr;

    for (i = 0; i < count; ++i)
    {
        PropVariantInit(&value);
        if (SUCCEEDED(hr = IMFAttributes_GetItemByIndex(unknowns, i, &key, &value))
                && SUCCEEDED(hr = stream_write(stream, &key, sizeof(key))))
        {
            if (reference_stream)
                hr = IMFObjectReferenceStream_SaveReference(reference_stream, &IID_IUnknown, value.punkVal);
            else
                hr = CoMarshalInterface(stream, &IID_IUnknown, value.punkVal, MSHCTX_LOCAL, NULL, MSHLFLAGS_NORMAL);
        }
        PropVariantClear(&value);
        if (FAILED(hr))
        {
            if (!reference_stream)
                release_marshaled_unknowns(stream, start, i);
            break;
        }
    }

    return hr;
}

/***********************************************************************
 *      MFSerializeAttributesToStream (mfplat.@)
 */
HRESULT WINAPI MFSerializeAttributesToStream(IMFAttributes *attributes, DWORD options, IStream *stream)
{
    struct attribute_stream_header header = { ATTRIBUTE_STREAM_MAGIC };
    IMFObjectReferenceStream *reference_stream = NULL;
    IMFAttributes *snapshot, *unknowns = NULL;
    BYTE *blob = NULL;
    HRESULT hr;

    TRACE("%p, %#lx, %p.\n", attributes, options, stream);

    if (!attributes || !stream)
        return E_INVALIDARG;

    if (FAILED(hr = MFCreateAttributes(&snapshot, 0)))
        return hr;

    if (SUCCEEDED(hr = IMFAttributes_CopyAllItems(attributes, snapshot)))
        hr = attributes_get_blob(snapshot, &blob, &header.blob_size);
    if (SUCCEEDED(hr) && (options & MF_ATTRIBUTE_SERIALIZE_UNKNOWN_BYREF))
        hr = attributes_get_unknowns(snapshot, &unknowns, &header.unknown_count);
    if (SUCCEEDED(hr))
        hr = stream_write(stream, &header, sizeof(header));
    if (SUCCEEDED(hr))
        hr = stream_write(stream, blob, header.blob_size);
    if (SUCCEEDED(hr) && header.unknown_count)
    {
        if (FAILED(IStream_QueryInterface(stream, &IID_IMFObjectReferenceStream, (void **)&reference_stream)))
            reference_stream = NULL;
        hr = write_unknowns(stream, reference_stream, unknowns, header.unknown_count);
        if (reference_stream)
            IMFObjectReferenceStream_Release(reference_stream);
    }

    if (unknowns)
        IMFAttributes_Release(unknowns);
    free(blob);
    IMFAttributes_Release(snapshot);

    return hr;
}

static HRESULT read_unknowns(IStream *stream, IMFAttributes *attributes, DWORD count)
{
    IMFObjectReferenceStream *reference_stream;
    IUnknown *object;
    HRESULT hr = S_OK;
    GUID key;

    if (FAILED(IStream_QueryInterface(stream, &IID_IMFObjectReferenceStream, (void **)&reference_stream)))
        reference_stream = NULL;

    while (count-- && SUCCEEDED(hr = stream_read(stream, &key, sizeof(key))))
    {
        object = NULL;
        if (reference_stream)
            hr = IMFObjectReferenceStream_LoadReference(reference_stream, &IID_IUnknown, (void **)&object);
        else
            hr = CoUnmarshalInterface(stream, &IID_IUnknown, (void **)&object);
        if (SUCCEEDED(hr))
            hr = IMFAttributes_SetUnknown(attributes, &key, object);
        if (object)
            IUnknown_Release(object);
        if (FAILED(hr))
            break;
    }

    if (reference_stream)
        IMFObjectReferenceStream_Release(reference_stream);

    return hr;
}

/***********************************************************************
 *      MFDeserializeAttributesFromStream (mfplat.@)
 */
HRESULT WINAPI MFDeserializeAttributesFromStream(IMFAttributes *attributes, DWORD options, IStream *stream)
{
    struct attribute_stream_header header;
    IMFAttributes *loaded;
    BYTE *blob;
    HRESULT hr;

    TRACE("%p, %#lx, %p.\n", attributes, options, stream);

    if (!attributes || !stream)
        return E_INVALIDARG;

    if (FAILED(hr = stream_read(stream, &header, sizeof(header))))
        return hr;
    if (header.magic != ATTRIBUTE_STREAM_MAGIC)
        return E_UNEXPECTED;
    /* Even to skip an object, COM loads the class that the stream names. */
    if (header.unknown_count && !(options & MF_ATTRIBUTE_SERIALIZE_UNKNOWN_BYREF))
        return E_INVALIDARG;
    if (FAILED(hr = stream_read_blob(stream, header.blob_size, &blob)))
        return hr;

    if (SUCCEEDED(hr = MFCreateAttributes(&loaded, 0)))
    {
        if (SUCCEEDED(hr = MFInitAttributesFromBlob(loaded, blob, header.blob_size)))
            hr = read_unknowns(stream, loaded, header.unknown_count);
        if (SUCCEEDED(hr) && SUCCEEDED(hr = IMFAttributes_DeleteAllItems(attributes)))
            hr = IMFAttributes_CopyAllItems(loaded, attributes);
        IMFAttributes_Release(loaded);
    }
    free(blob);

    return hr;
}

static HRESULT buffer_write(struct byte_buffer *buffer, const void *data, size_t size)
{
    if (size > MAXDWORD - buffer->size)
        return HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW);
    if (!mf_array_reserve((void **)&buffer->data, &buffer->capacity, buffer->size + size, 1))
        return E_OUTOFMEMORY;
    memcpy(buffer->data + buffer->size, data, size);
    buffer->size += size;
    return S_OK;
}

static HRESULT buffer_write_dword(struct byte_buffer *buffer, DWORD value)
{
    return buffer_write(buffer, &value, sizeof(value));
}

static HRESULT buffer_write_attributes(struct byte_buffer *buffer, IMFAttributes *attributes)
{
    UINT32 size;
    BYTE *blob;
    HRESULT hr;

    if (FAILED(hr = attributes_get_blob(attributes, &blob, &size)))
        return hr;
    if (SUCCEEDED(hr = buffer_write_dword(buffer, size)))
        hr = buffer_write(buffer, blob, size);
    free(blob);
    return hr;
}

static HRESULT buffer_read_dword(struct byte_buffer *buffer, DWORD *value)
{
    if (buffer->size - buffer->position < sizeof(*value))
        return E_INVALIDARG;
    memcpy(value, buffer->data + buffer->position, sizeof(*value));
    buffer->position += sizeof(*value);
    return S_OK;
}

static HRESULT buffer_read_attributes(struct byte_buffer *buffer, IMFAttributes *attributes)
{
    DWORD size;
    HRESULT hr;

    if (FAILED(hr = buffer_read_dword(buffer, &size)))
        return hr;
    if (size > buffer->size - buffer->position)
        return E_INVALIDARG;
    if (SUCCEEDED(hr = MFInitAttributesFromBlob(attributes, buffer->data + buffer->position, size)))
        buffer->position += size;
    return hr;
}

static HRESULT buffer_write_stream_descriptor(struct byte_buffer *buffer, IMFStreamDescriptor *descriptor, BOOL selected)
{
    IMFMediaType *media_type, *current = NULL;
    IMFMediaTypeHandler *handler;
    DWORD id, count, i;
    HRESULT hr;

    if (FAILED(hr = IMFStreamDescriptor_GetStreamIdentifier(descriptor, &id)))
        return hr;
    if (FAILED(hr = IMFStreamDescriptor_GetMediaTypeHandler(descriptor, &handler)))
        return hr;

    if (FAILED(IMFMediaTypeHandler_GetCurrentMediaType(handler, &current)))
        current = NULL;
    if (SUCCEEDED(hr = IMFMediaTypeHandler_GetMediaTypeCount(handler, &count))
            && SUCCEEDED(hr = buffer_write_dword(buffer, id))
            && SUCCEEDED(hr = buffer_write_dword(buffer, !!selected))
            && SUCCEEDED(hr = buffer_write_attributes(buffer, (IMFAttributes *)descriptor)))
        hr = buffer_write_dword(buffer, count);

    for (i = 0; i < count && SUCCEEDED(hr); ++i)
    {
        if (SUCCEEDED(hr = IMFMediaTypeHandler_GetMediaTypeByIndex(handler, i, &media_type)))
        {
            hr = buffer_write_attributes(buffer, (IMFAttributes *)media_type);
            IMFMediaType_Release(media_type);
        }
    }

    if (SUCCEEDED(hr))
        hr = buffer_write_dword(buffer, current != NULL);
    if (SUCCEEDED(hr) && current)
        hr = buffer_write_attributes(buffer, (IMFAttributes *)current);

    if (current)
        IMFMediaType_Release(current);
    IMFMediaTypeHandler_Release(handler);

    return hr;
}

/***********************************************************************
 *      MFSerializePresentationDescriptor (mfplat.@)
 */
HRESULT WINAPI MFSerializePresentationDescriptor(IMFPresentationDescriptor *descriptor, DWORD *size, BYTE **data)
{
    IMFStreamDescriptor *stream_descriptor;
    struct byte_buffer buffer = {0};
    DWORD count, i;
    BOOL selected;
    HRESULT hr;

    TRACE("%p, %p, %p.\n", descriptor, size, data);

    if (!descriptor || !size || !data)
        return E_POINTER;

    if (SUCCEEDED(hr = IMFPresentationDescriptor_GetStreamDescriptorCount(descriptor, &count))
            && SUCCEEDED(hr = buffer_write_dword(&buffer, PRESENTATION_STREAM_MAGIC))
            && SUCCEEDED(hr = buffer_write_attributes(&buffer, (IMFAttributes *)descriptor)))
        hr = buffer_write_dword(&buffer, count);

    for (i = 0; i < count && SUCCEEDED(hr); ++i)
    {
        hr = IMFPresentationDescriptor_GetStreamDescriptorByIndex(descriptor, i, &selected, &stream_descriptor);
        if (SUCCEEDED(hr))
        {
            hr = buffer_write_stream_descriptor(&buffer, stream_descriptor, selected);
            IMFStreamDescriptor_Release(stream_descriptor);
        }
    }

    if (SUCCEEDED(hr))
    {
        if ((*data = CoTaskMemAlloc(buffer.size)))
        {
            memcpy(*data, buffer.data, buffer.size);
            *size = buffer.size;
        }
        else
            hr = E_OUTOFMEMORY;
    }
    free(buffer.data);

    return hr;
}

static HRESULT buffer_read_media_type(struct byte_buffer *buffer, IMFMediaType **media_type)
{
    HRESULT hr;

    if (FAILED(hr = MFCreateMediaType(media_type)))
        return hr;
    if (FAILED(hr = buffer_read_attributes(buffer, (IMFAttributes *)*media_type)))
    {
        IMFMediaType_Release(*media_type);
        *media_type = NULL;
    }
    return hr;
}

static HRESULT stream_descriptor_set_current_type(IMFStreamDescriptor *descriptor, IMFMediaType **media_types, DWORD count,
        IMFMediaType *current)
{
    IMFMediaTypeHandler *handler;
    DWORD i, flags;
    HRESULT hr;

    for (i = 0; i < count; ++i)
    {
        if (IMFMediaType_IsEqual(media_types[i], current, &flags) == S_OK)
        {
            current = media_types[i];
            break;
        }
    }

    if (SUCCEEDED(hr = IMFStreamDescriptor_GetMediaTypeHandler(descriptor, &handler)))
    {
        hr = IMFMediaTypeHandler_SetCurrentMediaType(handler, current);
        IMFMediaTypeHandler_Release(handler);
    }
    return hr;
}

static HRESULT buffer_read_stream_descriptor(struct byte_buffer *buffer, IMFStreamDescriptor **ret, BOOL *selected)
{
    IMFMediaType **media_types = NULL, *current = NULL;
    IMFStreamDescriptor *descriptor = NULL;
    DWORD id, count = 0, is_selected, has_current, i;
    IMFAttributes *attributes;
    HRESULT hr;

    if (FAILED(hr = MFCreateAttributes(&attributes, 0)))
        return hr;

    if (SUCCEEDED(hr = buffer_read_dword(buffer, &id))
            && SUCCEEDED(hr = buffer_read_dword(buffer, &is_selected))
            && SUCCEEDED(hr = buffer_read_attributes(buffer, attributes))
            && SUCCEEDED(hr = buffer_read_dword(buffer, &count))
            && (!count || count > (buffer->size - buffer->position) / sizeof(DWORD)))
    {
        count = 0;
        hr = E_INVALIDARG;
    }

    if (SUCCEEDED(hr) && !(media_types = calloc(count, sizeof(*media_types))))
        hr = E_OUTOFMEMORY;
    for (i = 0; i < count && SUCCEEDED(hr); ++i)
        hr = buffer_read_media_type(buffer, &media_types[i]);
    if (SUCCEEDED(hr) && SUCCEEDED(hr = buffer_read_dword(buffer, &has_current)) && has_current)
        hr = buffer_read_media_type(buffer, &current);

    if (SUCCEEDED(hr) && SUCCEEDED(hr = MFCreateStreamDescriptor(id, count, media_types, &descriptor)))
        hr = IMFAttributes_CopyAllItems(attributes, (IMFAttributes *)descriptor);
    if (SUCCEEDED(hr) && current)
        hr = stream_descriptor_set_current_type(descriptor, media_types, count, current);

    if (SUCCEEDED(hr))
    {
        *selected = !!is_selected;
        *ret = descriptor;
    }
    else if (descriptor)
        IMFStreamDescriptor_Release(descriptor);
    if (current)
        IMFMediaType_Release(current);
    for (i = 0; media_types && i < count; ++i)
    {
        if (media_types[i])
            IMFMediaType_Release(media_types[i]);
    }
    free(media_types);
    IMFAttributes_Release(attributes);

    return hr;
}

/***********************************************************************
 *      MFDeserializePresentationDescriptor (mfplat.@)
 */
HRESULT WINAPI MFDeserializePresentationDescriptor(DWORD size, BYTE *data, IMFPresentationDescriptor **ret)
{
    struct byte_buffer buffer = { data, size, size };
    IMFPresentationDescriptor *descriptor = NULL;
    IMFStreamDescriptor **streams = NULL;
    DWORD magic, count = 0, i;
    IMFAttributes *attributes;
    BOOL *selected = NULL;
    HRESULT hr;

    TRACE("%lu, %p, %p.\n", size, data, ret);

    if (!data || !ret)
        return E_POINTER;

    if (FAILED(hr = MFCreateAttributes(&attributes, 0)))
        return hr;

    if (SUCCEEDED(hr = buffer_read_dword(&buffer, &magic)) && magic != PRESENTATION_STREAM_MAGIC)
        hr = E_INVALIDARG;
    if (SUCCEEDED(hr) && SUCCEEDED(hr = buffer_read_attributes(&buffer, attributes))
            && SUCCEEDED(hr = buffer_read_dword(&buffer, &count))
            && (!count || count > (buffer.size - buffer.position) / sizeof(DWORD)))
    {
        count = 0;
        hr = E_INVALIDARG;
    }

    if (SUCCEEDED(hr))
    {
        streams = calloc(count, sizeof(*streams));
        selected = calloc(count, sizeof(*selected));
        if (!streams || !selected)
            hr = E_OUTOFMEMORY;
    }
    for (i = 0; i < count && SUCCEEDED(hr); ++i)
        hr = buffer_read_stream_descriptor(&buffer, &streams[i], &selected[i]);

    if (SUCCEEDED(hr) && SUCCEEDED(hr = MFCreatePresentationDescriptor(count, streams, &descriptor)))
        hr = IMFAttributes_CopyAllItems(attributes, (IMFAttributes *)descriptor);
    for (i = 0; i < count && SUCCEEDED(hr); ++i)
    {
        if (selected[i])
            hr = IMFPresentationDescriptor_SelectStream(descriptor, i);
        else
            hr = IMFPresentationDescriptor_DeselectStream(descriptor, i);
    }

    if (SUCCEEDED(hr))
        *ret = descriptor;
    else if (descriptor)
        IMFPresentationDescriptor_Release(descriptor);
    for (i = 0; streams && i < count; ++i)
    {
        if (streams[i])
            IMFStreamDescriptor_Release(streams[i]);
    }
    free(selected);
    free(streams);
    IMFAttributes_Release(attributes);

    return hr;
}
