/*
 * PROJECT:     LiberNT Media Foundation
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Media buffers over WIC bitmaps
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include "mfplat_private.h"
#include "initguid.h"
#include "evr.h"
#include "wincodec.h"

WINE_DEFAULT_DEBUG_CHANNEL(mfplat);

struct wic_buffer
{
    IMFMediaBuffer IMFMediaBuffer_iface;
    IMF2DBuffer IMF2DBuffer_iface;
    IMFGetService IMFGetService_iface;
    LONG refcount;
    CRITICAL_SECTION cs;

    IWICBitmap *bitmap;
    IWICBitmapLock *lock;
    unsigned int lock_count;
    BYTE *data;
    UINT stride;
    UINT size;
    DWORD current_length;
};

static struct wic_buffer *impl_from_IMFMediaBuffer(IMFMediaBuffer *iface)
{
    return CONTAINING_RECORD(iface, struct wic_buffer, IMFMediaBuffer_iface);
}

static struct wic_buffer *impl_from_IMF2DBuffer(IMF2DBuffer *iface)
{
    return CONTAINING_RECORD(iface, struct wic_buffer, IMF2DBuffer_iface);
}

static struct wic_buffer *impl_from_IMFGetService(IMFGetService *iface)
{
    return CONTAINING_RECORD(iface, struct wic_buffer, IMFGetService_iface);
}

static HRESULT WINAPI wic_buffer_QueryInterface(IMFMediaBuffer *iface, REFIID riid, void **out)
{
    struct wic_buffer *buffer = impl_from_IMFMediaBuffer(iface);

    if (IsEqualIID(riid, &IID_IMFMediaBuffer) || IsEqualIID(riid, &IID_IUnknown))
        *out = iface;
    else if (IsEqualIID(riid, &IID_IMF2DBuffer))
        *out = &buffer->IMF2DBuffer_iface;
    else if (IsEqualIID(riid, &IID_IMFGetService))
        *out = &buffer->IMFGetService_iface;
    else
    {
        *out = NULL;
        return E_NOINTERFACE;
    }
    IMFMediaBuffer_AddRef(iface);
    return S_OK;
}

static ULONG WINAPI wic_buffer_AddRef(IMFMediaBuffer *iface)
{
    return InterlockedIncrement(&impl_from_IMFMediaBuffer(iface)->refcount);
}

static ULONG WINAPI wic_buffer_Release(IMFMediaBuffer *iface)
{
    struct wic_buffer *buffer = impl_from_IMFMediaBuffer(iface);
    ULONG refcount = InterlockedDecrement(&buffer->refcount);

    if (!refcount)
    {
        if (buffer->lock)
            IWICBitmapLock_Release(buffer->lock);
        IWICBitmap_Release(buffer->bitmap);
        DeleteCriticalSection(&buffer->cs);
        free(buffer);
    }
    return refcount;
}

static HRESULT wic_buffer_lock(struct wic_buffer *buffer)
{
    IWICBitmapLock *lock;
    HRESULT hr = S_OK;

    EnterCriticalSection(&buffer->cs);
    if (!buffer->lock_count && SUCCEEDED(hr = IWICBitmap_Lock(buffer->bitmap, NULL, WICBitmapLockRead | WICBitmapLockWrite, &lock)))
    {
        if (SUCCEEDED(hr = IWICBitmapLock_GetStride(lock, &buffer->stride))
                && SUCCEEDED(hr = IWICBitmapLock_GetDataPointer(lock, &buffer->size, &buffer->data)))
            buffer->lock = lock;
        else
            IWICBitmapLock_Release(lock);
    }
    if (SUCCEEDED(hr))
        buffer->lock_count++;
    LeaveCriticalSection(&buffer->cs);
    return hr;
}

static HRESULT wic_buffer_unlock(struct wic_buffer *buffer)
{
    HRESULT hr = S_OK;

    EnterCriticalSection(&buffer->cs);
    if (!buffer->lock_count)
        hr = HRESULT_FROM_WIN32(ERROR_WAS_UNLOCKED);
    else if (!--buffer->lock_count)
    {
        IWICBitmapLock_Release(buffer->lock);
        buffer->lock = NULL;
        buffer->data = NULL;
    }
    LeaveCriticalSection(&buffer->cs);
    return hr;
}

static HRESULT WINAPI wic_buffer_Lock(IMFMediaBuffer *iface, BYTE **data, DWORD *max_length, DWORD *current_length)
{
    struct wic_buffer *buffer = impl_from_IMFMediaBuffer(iface);
    HRESULT hr;

    if (!data)
        return E_INVALIDARG;
    if (SUCCEEDED(hr = wic_buffer_lock(buffer)))
    {
        *data = buffer->data;
        if (max_length)
            *max_length = buffer->size;
        if (current_length)
            *current_length = buffer->current_length;
    }
    return hr;
}

static HRESULT WINAPI wic_buffer_Unlock(IMFMediaBuffer *iface)
{
    return wic_buffer_unlock(impl_from_IMFMediaBuffer(iface));
}

static HRESULT WINAPI wic_buffer_GetCurrentLength(IMFMediaBuffer *iface, DWORD *length)
{
    if (!length)
        return E_INVALIDARG;
    *length = impl_from_IMFMediaBuffer(iface)->current_length;
    return S_OK;
}

static HRESULT WINAPI wic_buffer_SetCurrentLength(IMFMediaBuffer *iface, DWORD length)
{
    struct wic_buffer *buffer = impl_from_IMFMediaBuffer(iface);

    if (length > buffer->size)
        return E_INVALIDARG;
    buffer->current_length = length;
    return S_OK;
}

static HRESULT WINAPI wic_buffer_GetMaxLength(IMFMediaBuffer *iface, DWORD *length)
{
    if (!length)
        return E_INVALIDARG;
    *length = impl_from_IMFMediaBuffer(iface)->size;
    return S_OK;
}

static const IMFMediaBufferVtbl wic_buffer_vtbl =
{
    wic_buffer_QueryInterface,
    wic_buffer_AddRef,
    wic_buffer_Release,
    wic_buffer_Lock,
    wic_buffer_Unlock,
    wic_buffer_GetCurrentLength,
    wic_buffer_SetCurrentLength,
    wic_buffer_GetMaxLength,
};

static HRESULT WINAPI wic_buffer_2d_QueryInterface(IMF2DBuffer *iface, REFIID riid, void **out)
{
    return IMFMediaBuffer_QueryInterface(&impl_from_IMF2DBuffer(iface)->IMFMediaBuffer_iface, riid, out);
}

static ULONG WINAPI wic_buffer_2d_AddRef(IMF2DBuffer *iface)
{
    return IMFMediaBuffer_AddRef(&impl_from_IMF2DBuffer(iface)->IMFMediaBuffer_iface);
}

static ULONG WINAPI wic_buffer_2d_Release(IMF2DBuffer *iface)
{
    return IMFMediaBuffer_Release(&impl_from_IMF2DBuffer(iface)->IMFMediaBuffer_iface);
}

static HRESULT WINAPI wic_buffer_2d_Lock2D(IMF2DBuffer *iface, BYTE **scanline, LONG *pitch)
{
    struct wic_buffer *buffer = impl_from_IMF2DBuffer(iface);
    HRESULT hr;

    if (!scanline || !pitch)
        return E_POINTER;
    if (SUCCEEDED(hr = wic_buffer_lock(buffer)))
    {
        *scanline = buffer->data;
        *pitch = buffer->stride;
    }
    return hr;
}

static HRESULT WINAPI wic_buffer_2d_Unlock2D(IMF2DBuffer *iface)
{
    return wic_buffer_unlock(impl_from_IMF2DBuffer(iface));
}

static HRESULT WINAPI wic_buffer_2d_GetScanline0AndPitch(IMF2DBuffer *iface, BYTE **scanline, LONG *pitch)
{
    struct wic_buffer *buffer = impl_from_IMF2DBuffer(iface);
    HRESULT hr = S_OK;

    if (!scanline || !pitch)
        return E_POINTER;
    EnterCriticalSection(&buffer->cs);
    if (buffer->lock_count)
    {
        *scanline = buffer->data;
        *pitch = buffer->stride;
    }
    else
        hr = HRESULT_FROM_WIN32(ERROR_WAS_UNLOCKED);
    LeaveCriticalSection(&buffer->cs);
    return hr;
}

static HRESULT WINAPI wic_buffer_2d_IsContiguousFormat(IMF2DBuffer *iface, BOOL *contiguous)
{
    if (!contiguous)
        return E_POINTER;
    *contiguous = TRUE;
    return S_OK;
}

static HRESULT WINAPI wic_buffer_2d_GetContiguousLength(IMF2DBuffer *iface, DWORD *length)
{
    if (!length)
        return E_POINTER;
    *length = impl_from_IMF2DBuffer(iface)->size;
    return S_OK;
}

static HRESULT wic_buffer_copy(struct wic_buffer *buffer, BYTE *dest, const BYTE *source, DWORD length)
{
    HRESULT hr;

    if (!dest && !source)
        return E_POINTER;
    if (length < buffer->size)
        return dest ? E_INVALIDARG : MF_E_BUFFERTOOSMALL;
    if (FAILED(hr = wic_buffer_lock(buffer)))
        return hr;
    memcpy(dest ? dest : buffer->data, dest ? buffer->data : source, buffer->size);
    return wic_buffer_unlock(buffer);
}

static HRESULT WINAPI wic_buffer_2d_ContiguousCopyTo(IMF2DBuffer *iface, BYTE *dest, DWORD length)
{
    return dest ? wic_buffer_copy(impl_from_IMF2DBuffer(iface), dest, NULL, length) : E_POINTER;
}

static HRESULT WINAPI wic_buffer_2d_ContiguousCopyFrom(IMF2DBuffer *iface, const BYTE *source, DWORD length)
{
    return source ? wic_buffer_copy(impl_from_IMF2DBuffer(iface), NULL, source, length) : E_POINTER;
}

static const IMF2DBufferVtbl wic_buffer_2d_vtbl =
{
    wic_buffer_2d_QueryInterface,
    wic_buffer_2d_AddRef,
    wic_buffer_2d_Release,
    wic_buffer_2d_Lock2D,
    wic_buffer_2d_Unlock2D,
    wic_buffer_2d_GetScanline0AndPitch,
    wic_buffer_2d_IsContiguousFormat,
    wic_buffer_2d_GetContiguousLength,
    wic_buffer_2d_ContiguousCopyTo,
    wic_buffer_2d_ContiguousCopyFrom,
};

static HRESULT WINAPI wic_buffer_service_QueryInterface(IMFGetService *iface, REFIID riid, void **out)
{
    return IMFMediaBuffer_QueryInterface(&impl_from_IMFGetService(iface)->IMFMediaBuffer_iface, riid, out);
}

static ULONG WINAPI wic_buffer_service_AddRef(IMFGetService *iface)
{
    return IMFMediaBuffer_AddRef(&impl_from_IMFGetService(iface)->IMFMediaBuffer_iface);
}

static ULONG WINAPI wic_buffer_service_Release(IMFGetService *iface)
{
    return IMFMediaBuffer_Release(&impl_from_IMFGetService(iface)->IMFMediaBuffer_iface);
}

static HRESULT WINAPI wic_buffer_service_GetService(IMFGetService *iface, REFGUID service, REFIID riid, void **out)
{
    if (!IsEqualGUID(service, &MR_BUFFER_SERVICE))
    {
        *out = NULL;
        return MF_E_UNSUPPORTED_SERVICE;
    }
    return IWICBitmap_QueryInterface(impl_from_IMFGetService(iface)->bitmap, riid, out);
}

static const IMFGetServiceVtbl wic_buffer_service_vtbl =
{
    wic_buffer_service_QueryInterface,
    wic_buffer_service_AddRef,
    wic_buffer_service_Release,
    wic_buffer_service_GetService,
};

/***********************************************************************
 *      MFCreateWICBitmapBuffer (mfplat.@)
 */
HRESULT WINAPI MFCreateWICBitmapBuffer(REFIID riid, IUnknown *surface, IMFMediaBuffer **out)
{
    struct wic_buffer *buffer;
    HRESULT hr;

    TRACE("%s, %p, %p.\n", debugstr_guid(riid), surface, out);

    if (!surface || !out)
        return E_POINTER;
    *out = NULL;
    if (!IsEqualIID(riid, &IID_IWICBitmap))
        return E_INVALIDARG;
    if (!(buffer = calloc(1, sizeof(*buffer))))
        return E_OUTOFMEMORY;
    if (FAILED(hr = IUnknown_QueryInterface(surface, &IID_IWICBitmap, (void **)&buffer->bitmap)))
    {
        free(buffer);
        return hr;
    }
    buffer->IMFMediaBuffer_iface.lpVtbl = &wic_buffer_vtbl;
    buffer->IMF2DBuffer_iface.lpVtbl = &wic_buffer_2d_vtbl;
    buffer->IMFGetService_iface.lpVtbl = &wic_buffer_service_vtbl;
    buffer->refcount = 1;
    InitializeCriticalSection(&buffer->cs);

    /* The first lock tells the size, which never changes. */
    if (SUCCEEDED(hr = wic_buffer_lock(buffer)))
        hr = wic_buffer_unlock(buffer);
    if (FAILED(hr))
    {
        IMFMediaBuffer_Release(&buffer->IMFMediaBuffer_iface);
        return hr;
    }
    *out = &buffer->IMFMediaBuffer_iface;
    return S_OK;
}
