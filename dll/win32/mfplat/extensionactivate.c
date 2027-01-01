/*
 * PROJECT:     LiberNT Media Foundation
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Activation objects for media extensions of the Windows Runtime
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include "mfplat_private.h"
#include "initguid.h"
#include "roapi.h"
#include "winstring.h"

WINE_DEFAULT_DEBUG_CHANNEL(mfplat);

DEFINE_GUID(IID_media_extension, 0x07915118, 0x45df, 0x442b, 0x8a, 0x3f, 0xf7, 0x82, 0x6a, 0x63, 0x70, 0xab);

/* Windows.Media.IMediaExtension */
struct media_extension
{
    const struct media_extension_vtbl
    {
        HRESULT (WINAPI *QueryInterface)(struct media_extension *iface, REFIID riid, void **out);
        ULONG (WINAPI *AddRef)(struct media_extension *iface);
        ULONG (WINAPI *Release)(struct media_extension *iface);
        HRESULT (WINAPI *GetIids)(struct media_extension *iface, ULONG *count, IID **iids);
        HRESULT (WINAPI *GetRuntimeClassName)(struct media_extension *iface, HSTRING *name);
        HRESULT (WINAPI *GetTrustLevel)(struct media_extension *iface, TrustLevel *level);
        HRESULT (WINAPI *SetProperties)(struct media_extension *iface, IUnknown *configuration);
    } *lpVtbl;
};

struct extension_activate
{
    struct attributes attributes;
    IMFActivate IMFActivate_iface;
    IClassFactory IClassFactory_iface;
    HSTRING class_name;
    IUnknown *configuration;
    IInspectable *object;
};

static struct extension_activate *impl_from_IMFActivate(IMFActivate *iface)
{
    return CONTAINING_RECORD(iface, struct extension_activate, IMFActivate_iface);
}

static struct extension_activate *impl_from_IClassFactory(IClassFactory *iface)
{
    return CONTAINING_RECORD(iface, struct extension_activate, IClassFactory_iface);
}

static HRESULT WINAPI extension_activate_QueryInterface(IMFActivate *iface, REFIID riid, void **out)
{
    if (IsEqualIID(riid, &IID_IMFActivate) || IsEqualIID(riid, &IID_IMFAttributes) || IsEqualIID(riid, &IID_IUnknown))
        *out = iface;
    else if (IsEqualIID(riid, &IID_IClassFactory))
        *out = &impl_from_IMFActivate(iface)->IClassFactory_iface;
    else
    {
        WARN("Unsupported %s.\n", debugstr_guid(riid));
        *out = NULL;
        return E_NOINTERFACE;
    }
    IMFActivate_AddRef(iface);
    return S_OK;
}

static ULONG WINAPI extension_activate_AddRef(IMFActivate *iface)
{
    return InterlockedIncrement(&impl_from_IMFActivate(iface)->attributes.ref);
}

static ULONG WINAPI extension_activate_Release(IMFActivate *iface)
{
    struct extension_activate *activate = impl_from_IMFActivate(iface);
    ULONG refcount = InterlockedDecrement(&activate->attributes.ref);

    if (!refcount)
    {
        clear_attributes_object(&activate->attributes);
        WindowsDeleteString(activate->class_name);
        if (activate->configuration)
            IUnknown_Release(activate->configuration);
        if (activate->object)
            IInspectable_Release(activate->object);
        free(activate);
    }
    return refcount;
}

static HRESULT WINAPI extension_activate_GetItem(IMFActivate *iface, REFGUID key, PROPVARIANT *value)
{
    return attributes_GetItem(&impl_from_IMFActivate(iface)->attributes, key, value);
}

static HRESULT WINAPI extension_activate_GetItemType(IMFActivate *iface, REFGUID key, MF_ATTRIBUTE_TYPE *type)
{
    return attributes_GetItemType(&impl_from_IMFActivate(iface)->attributes, key, type);
}

static HRESULT WINAPI extension_activate_CompareItem(IMFActivate *iface, REFGUID key, REFPROPVARIANT value,
        BOOL *result)
{
    return attributes_CompareItem(&impl_from_IMFActivate(iface)->attributes, key, value, result);
}

static HRESULT WINAPI extension_activate_Compare(IMFActivate *iface, IMFAttributes *theirs,
        MF_ATTRIBUTES_MATCH_TYPE match_type, BOOL *ret)
{
    return attributes_Compare(&impl_from_IMFActivate(iface)->attributes, theirs, match_type, ret);
}

static HRESULT WINAPI extension_activate_GetUINT32(IMFActivate *iface, REFGUID key, UINT32 *value)
{
    return attributes_GetUINT32(&impl_from_IMFActivate(iface)->attributes, key, value);
}

static HRESULT WINAPI extension_activate_GetUINT64(IMFActivate *iface, REFGUID key, UINT64 *value)
{
    return attributes_GetUINT64(&impl_from_IMFActivate(iface)->attributes, key, value);
}

static HRESULT WINAPI extension_activate_GetDouble(IMFActivate *iface, REFGUID key, double *value)
{
    return attributes_GetDouble(&impl_from_IMFActivate(iface)->attributes, key, value);
}

static HRESULT WINAPI extension_activate_GetGUID(IMFActivate *iface, REFGUID key, GUID *value)
{
    return attributes_GetGUID(&impl_from_IMFActivate(iface)->attributes, key, value);
}

static HRESULT WINAPI extension_activate_GetStringLength(IMFActivate *iface, REFGUID key, UINT32 *length)
{
    return attributes_GetStringLength(&impl_from_IMFActivate(iface)->attributes, key, length);
}

static HRESULT WINAPI extension_activate_GetString(IMFActivate *iface, REFGUID key, WCHAR *value, UINT32 size,
        UINT32 *length)
{
    return attributes_GetString(&impl_from_IMFActivate(iface)->attributes, key, value, size, length);
}

static HRESULT WINAPI extension_activate_GetAllocatedString(IMFActivate *iface, REFGUID key, WCHAR **value,
        UINT32 *length)
{
    return attributes_GetAllocatedString(&impl_from_IMFActivate(iface)->attributes, key, value, length);
}

static HRESULT WINAPI extension_activate_GetBlobSize(IMFActivate *iface, REFGUID key, UINT32 *size)
{
    return attributes_GetBlobSize(&impl_from_IMFActivate(iface)->attributes, key, size);
}

static HRESULT WINAPI extension_activate_GetBlob(IMFActivate *iface, REFGUID key, UINT8 *buf, UINT32 bufsize,
        UINT32 *blobsize)
{
    return attributes_GetBlob(&impl_from_IMFActivate(iface)->attributes, key, buf, bufsize, blobsize);
}

static HRESULT WINAPI extension_activate_GetAllocatedBlob(IMFActivate *iface, REFGUID key, UINT8 **buf, UINT32 *size)
{
    return attributes_GetAllocatedBlob(&impl_from_IMFActivate(iface)->attributes, key, buf, size);
}

static HRESULT WINAPI extension_activate_GetUnknown(IMFActivate *iface, REFGUID key, REFIID riid, void **out)
{
    return attributes_GetUnknown(&impl_from_IMFActivate(iface)->attributes, key, riid, out);
}

static HRESULT WINAPI extension_activate_SetItem(IMFActivate *iface, REFGUID key, REFPROPVARIANT value)
{
    return attributes_SetItem(&impl_from_IMFActivate(iface)->attributes, key, value);
}

static HRESULT WINAPI extension_activate_DeleteItem(IMFActivate *iface, REFGUID key)
{
    return attributes_DeleteItem(&impl_from_IMFActivate(iface)->attributes, key);
}

static HRESULT WINAPI extension_activate_DeleteAllItems(IMFActivate *iface)
{
    return attributes_DeleteAllItems(&impl_from_IMFActivate(iface)->attributes);
}

static HRESULT WINAPI extension_activate_SetUINT32(IMFActivate *iface, REFGUID key, UINT32 value)
{
    return attributes_SetUINT32(&impl_from_IMFActivate(iface)->attributes, key, value);
}

static HRESULT WINAPI extension_activate_SetUINT64(IMFActivate *iface, REFGUID key, UINT64 value)
{
    return attributes_SetUINT64(&impl_from_IMFActivate(iface)->attributes, key, value);
}

static HRESULT WINAPI extension_activate_SetDouble(IMFActivate *iface, REFGUID key, double value)
{
    return attributes_SetDouble(&impl_from_IMFActivate(iface)->attributes, key, value);
}

static HRESULT WINAPI extension_activate_SetGUID(IMFActivate *iface, REFGUID key, REFGUID value)
{
    return attributes_SetGUID(&impl_from_IMFActivate(iface)->attributes, key, value);
}

static HRESULT WINAPI extension_activate_SetString(IMFActivate *iface, REFGUID key, const WCHAR *value)
{
    return attributes_SetString(&impl_from_IMFActivate(iface)->attributes, key, value);
}

static HRESULT WINAPI extension_activate_SetBlob(IMFActivate *iface, REFGUID key, const UINT8 *buf, UINT32 size)
{
    return attributes_SetBlob(&impl_from_IMFActivate(iface)->attributes, key, buf, size);
}

static HRESULT WINAPI extension_activate_SetUnknown(IMFActivate *iface, REFGUID key, IUnknown *unknown)
{
    return attributes_SetUnknown(&impl_from_IMFActivate(iface)->attributes, key, unknown);
}

static HRESULT WINAPI extension_activate_LockStore(IMFActivate *iface)
{
    return attributes_LockStore(&impl_from_IMFActivate(iface)->attributes);
}

static HRESULT WINAPI extension_activate_UnlockStore(IMFActivate *iface)
{
    return attributes_UnlockStore(&impl_from_IMFActivate(iface)->attributes);
}

static HRESULT WINAPI extension_activate_GetCount(IMFActivate *iface, UINT32 *count)
{
    return attributes_GetCount(&impl_from_IMFActivate(iface)->attributes, count);
}

static HRESULT WINAPI extension_activate_GetItemByIndex(IMFActivate *iface, UINT32 index, GUID *key, PROPVARIANT *value)
{
    return attributes_GetItemByIndex(&impl_from_IMFActivate(iface)->attributes, index, key, value);
}

static HRESULT WINAPI extension_activate_CopyAllItems(IMFActivate *iface, IMFAttributes *dest)
{
    return attributes_CopyAllItems(&impl_from_IMFActivate(iface)->attributes, dest);
}

static HRESULT create_extension(struct extension_activate *activate, IInspectable **out)
{
    struct media_extension *extension;
    IInspectable *object;
    HRESULT hr;

    *out = NULL;
    if (FAILED(hr = RoActivateInstance(activate->class_name, &object)))
        return hr;
    if (activate->configuration
            && SUCCEEDED(hr = IInspectable_QueryInterface(object, &IID_media_extension, (void **)&extension)))
    {
        hr = extension->lpVtbl->SetProperties(extension, activate->configuration);
        extension->lpVtbl->Release(extension);
    }
    if (FAILED(hr))
        IInspectable_Release(object);
    else
        *out = object;
    return hr;
}

static HRESULT WINAPI extension_activate_ActivateObject(IMFActivate *iface, REFIID riid, void **out)
{
    struct extension_activate *activate = impl_from_IMFActivate(iface);
    HRESULT hr = S_OK;

    TRACE("%p, %s, %p.\n", iface, debugstr_guid(riid), out);

    *out = NULL;
    EnterCriticalSection(&activate->attributes.cs);
    if (!activate->object)
        hr = create_extension(activate, &activate->object);
    if (SUCCEEDED(hr))
        hr = IInspectable_QueryInterface(activate->object, riid, out);
    LeaveCriticalSection(&activate->attributes.cs);
    return hr;
}

static HRESULT WINAPI extension_activate_ShutdownObject(IMFActivate *iface)
{
    struct extension_activate *activate = impl_from_IMFActivate(iface);
    IMFShutdown *shutdown;

    EnterCriticalSection(&activate->attributes.cs);
    if (activate->object)
    {
        if (SUCCEEDED(IInspectable_QueryInterface(activate->object, &IID_IMFShutdown, (void **)&shutdown)))
        {
            IMFShutdown_Shutdown(shutdown);
            IMFShutdown_Release(shutdown);
        }
        IInspectable_Release(activate->object);
        activate->object = NULL;
    }
    LeaveCriticalSection(&activate->attributes.cs);
    return S_OK;
}

static HRESULT WINAPI extension_activate_DetachObject(IMFActivate *iface)
{
    struct extension_activate *activate = impl_from_IMFActivate(iface);

    EnterCriticalSection(&activate->attributes.cs);
    if (activate->object)
        IInspectable_Release(activate->object);
    activate->object = NULL;
    LeaveCriticalSection(&activate->attributes.cs);
    return S_OK;
}

static const IMFActivateVtbl extension_activate_vtbl =
{
    extension_activate_QueryInterface,
    extension_activate_AddRef,
    extension_activate_Release,
    extension_activate_GetItem,
    extension_activate_GetItemType,
    extension_activate_CompareItem,
    extension_activate_Compare,
    extension_activate_GetUINT32,
    extension_activate_GetUINT64,
    extension_activate_GetDouble,
    extension_activate_GetGUID,
    extension_activate_GetStringLength,
    extension_activate_GetString,
    extension_activate_GetAllocatedString,
    extension_activate_GetBlobSize,
    extension_activate_GetBlob,
    extension_activate_GetAllocatedBlob,
    extension_activate_GetUnknown,
    extension_activate_SetItem,
    extension_activate_DeleteItem,
    extension_activate_DeleteAllItems,
    extension_activate_SetUINT32,
    extension_activate_SetUINT64,
    extension_activate_SetDouble,
    extension_activate_SetGUID,
    extension_activate_SetString,
    extension_activate_SetBlob,
    extension_activate_SetUnknown,
    extension_activate_LockStore,
    extension_activate_UnlockStore,
    extension_activate_GetCount,
    extension_activate_GetItemByIndex,
    extension_activate_CopyAllItems,
    extension_activate_ActivateObject,
    extension_activate_ShutdownObject,
    extension_activate_DetachObject,
};

static HRESULT WINAPI extension_factory_QueryInterface(IClassFactory *iface, REFIID riid, void **out)
{
    return IMFActivate_QueryInterface(&impl_from_IClassFactory(iface)->IMFActivate_iface, riid, out);
}

static ULONG WINAPI extension_factory_AddRef(IClassFactory *iface)
{
    return IMFActivate_AddRef(&impl_from_IClassFactory(iface)->IMFActivate_iface);
}

static ULONG WINAPI extension_factory_Release(IClassFactory *iface)
{
    return IMFActivate_Release(&impl_from_IClassFactory(iface)->IMFActivate_iface);
}

static HRESULT WINAPI extension_factory_CreateInstance(IClassFactory *iface, IUnknown *outer, REFIID riid, void **out)
{
    IInspectable *object;
    HRESULT hr;

    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    if (SUCCEEDED(hr = create_extension(impl_from_IClassFactory(iface), &object)))
    {
        hr = IInspectable_QueryInterface(object, riid, out);
        IInspectable_Release(object);
    }
    return hr;
}

static HRESULT WINAPI extension_factory_LockServer(IClassFactory *iface, BOOL lock)
{
    return S_OK;
}

static const IClassFactoryVtbl extension_factory_vtbl =
{
    extension_factory_QueryInterface,
    extension_factory_AddRef,
    extension_factory_Release,
    extension_factory_CreateInstance,
    extension_factory_LockServer,
};

/***********************************************************************
 *      MFCreateMediaExtensionActivate (mfplat.@)
 */
HRESULT WINAPI MFCreateMediaExtensionActivate(const WCHAR *class_name, IUnknown *configuration, REFIID riid, void **out)
{
    struct extension_activate *activate;
    HRESULT hr;

    TRACE("%s, %p, %s, %p.\n", debugstr_w(class_name), configuration, debugstr_guid(riid), out);

    if (!class_name || !out)
        return E_POINTER;
    *out = NULL;
    if (!(activate = calloc(1, sizeof(*activate))))
        return E_OUTOFMEMORY;
    if (FAILED(hr = init_attributes_object(&activate->attributes, 0)))
    {
        free(activate);
        return hr;
    }
    activate->IMFActivate_iface.lpVtbl = &extension_activate_vtbl;
    activate->IClassFactory_iface.lpVtbl = &extension_factory_vtbl;
    if ((activate->configuration = configuration))
        IUnknown_AddRef(configuration);
    if (SUCCEEDED(hr = WindowsCreateString(class_name, wcslen(class_name), &activate->class_name)))
        hr = IMFActivate_QueryInterface(&activate->IMFActivate_iface, riid, out);
    IMFActivate_Release(&activate->IMFActivate_iface);
    return hr;
}
