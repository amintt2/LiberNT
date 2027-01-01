/*
 * PROJECT:     LiberNT OLE Automation library
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     User marshalling of strings, variants and arrays for NDR64
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>

#define COBJMACROS
#include "windef.h"
#include "winbase.h"
#include "wingdi.h"
#include "winuser.h"
#include "ole2.h"
#include "oleauto.h"

#include "wine/debug.h"

#ifdef _WIN64

#include "../combase/ndr64wire.h"

WINE_DEFAULT_DEBUG_CHANNEL(ole);

ULONG __RPC_USER WdtpInterfacePointer_UserSize64(ULONG *, ULONG, ULONG, IUnknown *, REFIID);
unsigned char * __RPC_USER WdtpInterfacePointer_UserMarshal64(ULONG *, ULONG, unsigned char *, IUnknown *, REFIID);
unsigned char * __RPC_USER WdtpInterfacePointer_UserUnmarshal64(ULONG *, unsigned char *, IUnknown **, REFIID);
ULONG SAFEARRAY_GetCellCount(const SAFEARRAY *);
SF_TYPE SAFEARRAY_GetUnionType(SAFEARRAY *);

/* Flags that describe the element type; the receiver sets them itself */
#define FADF_TYPE_FLAGS (FADF_HAVEIID | FADF_RECORD | FADF_HAVEVARTYPE | FADF_BSTR | FADF_UNKNOWN | FADF_DISPATCH | \
                         FADF_VARIANT | FADF_CREATEVECTOR)
#define FADF_FIXED_FLAGS (FADF_AUTO | FADF_STATIC | FADF_EMBEDDED | FADF_FIXEDSIZE)

#define IMPL_USER64(type, writer, reader) \
    ULONG WINAPI type##_UserSize64(ULONG *flags, ULONG size, type *object) \
    { \
        WIRE64 wire = { size, FALSE }; \
        TRACE("%#lx, %lu, %p.\n", *flags, size, object); \
        writer(&wire, flags, object); \
        return wire.pos; \
    } \
    \
    unsigned char * WINAPI type##_UserMarshal64(ULONG *flags, unsigned char *buffer, type *object) \
    { \
        WIRE64 wire = { (ULONG_PTR)buffer, TRUE }; \
        TRACE("%#lx, %p, %p.\n", *flags, buffer, object); \
        writer(&wire, flags, object); \
        return (unsigned char *)wire.pos; \
    } \
    \
    unsigned char * WINAPI type##_UserUnmarshal64(ULONG *flags, unsigned char *buffer, type *object) \
    { \
        TRACE("%#lx, %p, %p.\n", *flags, buffer, object); \
        return reader(flags, buffer, object); \
    } \
    \
    void WINAPI type##_UserFree64(ULONG *flags, type *object) \
    { \
        type##_UserFree(flags, object); \
    }

static void write_variant(WIRE64 *wire, ULONG *flags, VARIANT *var);
static unsigned char *read_variant(ULONG *flags, unsigned char *buffer, VARIANT *var);

static void write_bstr(WIRE64 *wire, ULONG *flags, BSTR *str)
{
    ULONG bytes = SysStringByteLen(*str), count = (bytes + 1) / 2;

    wire64_uint64(wire, count);
    wire64_ulong(wire, *str ? bytes : ~0u); /* a NULL string differs from an empty one */
    wire64_ulong(wire, count);
    /* The terminator behind an odd number of bytes makes the last character complete */
    wire64_bytes(wire, *str, count * sizeof(WCHAR));
}

static unsigned char *read_bstr(ULONG *flags, unsigned char *buffer, BSTR *str)
{
    ULONG64 count = wire64_get_uint64(&buffer);
    ULONG bytes = wire64_get_ulong(&buffer);
    BSTR copy = NULL;

    if (count > MAXLONG / sizeof(WCHAR) || wire64_get_ulong(&buffer) != count)
        RaiseException(RPC_X_BAD_STUB_DATA, 0, 0, NULL);
    if (bytes != ~0u)
    {
        if (((ULONG64)bytes + 1) / 2 != count)
            RaiseException(RPC_X_BAD_STUB_DATA, 0, 0, NULL);
        copy = SysAllocStringByteLen((char *)buffer, bytes);
        if (!copy)
            RaiseException(E_OUTOFMEMORY, 0, 0, NULL);
    }
    SysFreeString(*str);
    *str = copy;
    return buffer + count * sizeof(WCHAR);
}

/* The contents of an interface pointer that is already written */
static void write_interface(WIRE64 *wire, ULONG *flags, IUnknown *unk, REFIID iid)
{
    if (!unk) return;
    if (wire->write)
        wire->pos = (ULONG_PTR)WdtpInterfacePointer_UserMarshal64(flags, LOWORD(*flags), (unsigned char *)wire->pos,
                                                                  unk, iid);
    else
        wire->pos = WdtpInterfacePointer_UserSize64(flags, LOWORD(*flags), wire->pos, unk, iid);
}

static unsigned char *read_interface(ULONG *flags, unsigned char *buffer, ULONG64 present, IUnknown **unk, REFIID iid)
{
    if (present)
        return WdtpInterfacePointer_UserUnmarshal64(flags, buffer, unk, iid);
    if (*unk) IUnknown_Release(*unk);
    *unk = NULL;
    return buffer;
}

static void write_bounds(WIRE64 *wire, const SAFEARRAY *array)
{
    USHORT i;

    /* Memory holds the last dimension first */
    for (i = array->cDims; i; i--)
        wire64_bytes(wire, &array->rgsabound[i - 1], sizeof(SAFEARRAYBOUND));
}

static ULONG scalar_alignment(ULONG size)
{
    return size == 2 || size == 4 || size == 8 ? size : 1;
}

static const GUID *element_iid(SF_TYPE type, const GUID *iid)
{
    return type == SF_HAVEIID ? iid : type == SF_DISPATCH ? &IID_IDispatch : &IID_IUnknown;
}

static void write_array(WIRE64 *wire, ULONG *flags, LPSAFEARRAY *object)
{
    SAFEARRAY *array = *object;
    ULONG count, i;
    VARTYPE vt = 0;
    SF_TYPE type;
    GUID iid;

    wire64_uint64(wire, array != NULL);
    if (!array) return;

    type = SAFEARRAY_GetUnionType(array);
    if (type == SF_RECORD || type == SF_ERROR)
        RaiseException(DISP_E_BADVARTYPE, 0, 0, NULL);
    if ((array->fFeatures & FADF_HAVEIID) || FAILED(SafeArrayGetVartype(array, &vt))) vt = 0;
    if (type == SF_HAVEIID) SafeArrayGetIID(array, &iid);
    count = array->pvData ? SAFEARRAY_GetCellCount(array) : 0;

    wire64_uint64(wire, array->cDims);
    wire64_ulong(wire, MAKELONG(array->cDims, array->fFeatures));
    wire64_ulong(wire, array->cbElements);
    wire64_ulong(wire, (USHORT)array->cLocks | (ULONG)vt << 16);
    wire64_align(wire, 8);
    wire64_ulong(wire, type);
    wire64_align(wire, 8);
    wire64_ulong(wire, count);
    wire64_uint64(wire, (ULONG_PTR)array->pvData);
    if (type == SF_HAVEIID) wire64_bytes(wire, &iid, sizeof(iid));
    write_bounds(wire, array);
    if (!array->pvData) return;

    wire64_uint64(wire, count);
    switch (type)
    {
    case SF_BSTR:
        for (i = 0; i < count; i++) wire64_uint64(wire, i + 1);
        for (i = 0; i < count; i++) write_bstr(wire, flags, (BSTR *)array->pvData + i);
        break;
    case SF_VARIANT:
        for (i = 0; i < count; i++) wire64_uint64(wire, i + 1);
        for (i = 0; i < count; i++) write_variant(wire, flags, (VARIANT *)array->pvData + i);
        break;
    case SF_UNKNOWN:
    case SF_DISPATCH:
    case SF_HAVEIID:
        for (i = 0; i < count; i++) wire64_uint64(wire, (ULONG_PTR)((IUnknown **)array->pvData)[i]);
        for (i = 0; i < count; i++) write_interface(wire, flags, ((IUnknown **)array->pvData)[i], element_iid(type, &iid));
        break;
    default:
        wire64_align(wire, scalar_alignment(array->cbElements));
        wire64_bytes(wire, array->pvData, (SIZE_T)count * array->cbElements);
        break;
    }
}

/* Makes *object an array with these bounds and room for its elements */
static void prepare_array(LPSAFEARRAY *object, USHORT dims, USHORT features, ULONG size, VARTYPE vt, SF_TYPE type,
                          const SAFEARRAYBOUND *bounds, const GUID *iid)
{
    SAFEARRAY *array = *object;
    HRESULT hr = S_OK;
    ULONG64 count = 1;
    USHORT i;

    if (type == SF_HAVEIID)
        vt = features & FADF_DISPATCH ? VT_DISPATCH : VT_UNKNOWN;
    for (i = 0; i < dims; i++)
    {
        count *= bounds[i].cElements;
        if (count > MAXLONG)
            RaiseException(RPC_S_INVALID_BOUND, 0, 0, NULL);
    }

    /* The memory of a fixed array belongs to the caller: only its elements may change */
    if (array && (array->fFeatures & FADF_FIXED_FLAGS))
    {
        if (array->cDims != dims || array->cbElements != size || SAFEARRAY_GetUnionType(array) != type ||
            SAFEARRAY_GetCellCount(array) != count)
            RaiseException(DISP_E_BADCALLEE, 0, 0, NULL);
        for (i = 0; i < dims; i++) array->rgsabound[dims - 1 - i] = bounds[i];
        return;
    }

    if (array)
    {
        hr = SafeArrayDestroy(array);
        if (FAILED(hr)) RaiseException(hr, 0, 0, NULL);
        *object = NULL;
    }
    if (vt)
    {
        *object = SafeArrayCreateEx(vt, dims, (SAFEARRAYBOUND *)bounds, NULL);
        if (!*object) hr = E_OUTOFMEMORY;
        else if ((*object)->cbElements != size) hr = RPC_X_BAD_STUB_DATA;
        else if (type == SF_HAVEIID) hr = SafeArraySetIID(*object, iid);
    }
    else
    {
        hr = SafeArrayAllocDescriptor(dims, object);
        if (SUCCEEDED(hr))
        {
            for (i = 0; i < dims; i++) (*object)->rgsabound[dims - 1 - i] = bounds[i];
            (*object)->cbElements = size;
            if (type == SF_VARIANT) (*object)->fFeatures |= FADF_VARIANT;
            hr = SafeArrayAllocData(*object);
        }
    }
    if (FAILED(hr) || hr == RPC_X_BAD_STUB_DATA)
    {
        if (*object) SafeArrayDestroy(*object);
        *object = NULL;
        RaiseException(hr, 0, 0, NULL);
    }
    /* Flags about who owns the memory describe the sender, not this copy */
    (*object)->fFeatures |= features & ~(FADF_TYPE_FLAGS | FADF_FIXED_FLAGS);
}

static ULONG element_size(SF_TYPE type)
{
    switch (type)
    {
    case SF_BSTR:
    case SF_UNKNOWN:
    case SF_DISPATCH:
    case SF_HAVEIID:
        return sizeof(void *);
    case SF_VARIANT:
        return sizeof(VARIANT);
    case SF_I1: return sizeof(BYTE);
    case SF_I2: return sizeof(SHORT);
    case SF_I4: return sizeof(LONG);
    case SF_I8: return sizeof(LONG64);
    default:
        RaiseException(DISP_E_BADVARTYPE, 0, 0, NULL);
        return 0;
    }
}

static unsigned char *read_array(ULONG *flags, unsigned char *buffer, LPSAFEARRAY *object)
{
    const SAFEARRAYBOUND *bounds;
    const ULONG64 *present;
    USHORT dims, features;
    ULONG64 conformance, data;
    ULONG value, size, count, i;
    SF_TYPE type;
    VARTYPE vt;
    GUID iid;
    HRESULT hr;

    if (!wire64_get_uint64(&buffer))
    {
        hr = *object ? SafeArrayDestroy(*object) : S_OK;
        if (FAILED(hr)) RaiseException(hr, 0, 0, NULL);
        *object = NULL;
        return buffer;
    }

    conformance = wire64_get_uint64(&buffer);
    value = wire64_get_ulong(&buffer);
    dims = LOWORD(value);
    features = HIWORD(value);
    wire64_get_ulong(&buffer); /* the element size of the sender */
    vt = HIWORD(wire64_get_ulong(&buffer));
    buffer = wire64_align_buffer(buffer);
    type = wire64_get_ulong(&buffer);
    buffer = wire64_align_buffer(buffer);
    count = wire64_get_ulong(&buffer);
    data = wire64_get_uint64(&buffer);
    if (!dims || conformance != dims)
        RaiseException(RPC_S_INVALID_BOUND, 0, 0, NULL);
    if (type == SF_HAVEIID)
    {
        memcpy(&iid, buffer, sizeof(iid));
        buffer += sizeof(iid);
    }
    bounds = (const SAFEARRAYBOUND *)buffer;
    buffer += dims * sizeof(*bounds);

    size = element_size(type);
    prepare_array(object, dims, features, size, vt, type, bounds, &iid);
    if (!data) return buffer;

    if (wire64_get_uint64(&buffer) != count || SAFEARRAY_GetCellCount(*object) != count ||
        SAFEARRAY_GetUnionType(*object) != type)
        RaiseException(RPC_S_INVALID_BOUND, 0, 0, NULL);
    present = (const ULONG64 *)buffer;
    switch (type)
    {
    case SF_BSTR:
        buffer += count * sizeof(*present);
        for (i = 0; i < count; i++)
            if (present[i]) buffer = read_bstr(flags, buffer, (BSTR *)(*object)->pvData + i);
        break;
    case SF_VARIANT:
        buffer += count * sizeof(*present);
        for (i = 0; i < count; i++)
            if (present[i]) buffer = read_variant(flags, buffer, (VARIANT *)(*object)->pvData + i);
        break;
    case SF_UNKNOWN:
    case SF_DISPATCH:
    case SF_HAVEIID:
        buffer += count * sizeof(*present);
        for (i = 0; i < count; i++)
            buffer = read_interface(flags, buffer, present[i], (IUnknown **)(*object)->pvData + i, element_iid(type, &iid));
        break;
    default:
        memcpy((*object)->pvData, buffer, (SIZE_T)count * size);
        buffer += (SIZE_T)count * size;
        break;
    }
    return buffer;
}

/* The size of a value without pointers, or 0 */
static ULONG scalar_size(VARTYPE vt)
{
    switch (vt & VT_TYPEMASK)
    {
    case VT_I1:
    case VT_UI1:
        return 1;
    case VT_I2:
    case VT_UI2:
    case VT_BOOL:
        return 2;
    case VT_I4:
    case VT_UI4:
    case VT_INT:
    case VT_UINT:
    case VT_R4:
    case VT_ERROR:
    case VT_HRESULT:
        return 4;
    case VT_I8:
    case VT_UI8:
    case VT_R8:
    case VT_DATE:
    case VT_CY:
        return 8;
    case VT_DECIMAL:
        return sizeof(DECIMAL);
    default:
        return 0;
    }
}

static BOOL supported_type(VARTYPE vt)
{
    if (vt & ~(VT_TYPEMASK | VT_ARRAY | VT_BYREF)) return FALSE;
    if (vt & VT_ARRAY) return TRUE;
    switch (vt & VT_TYPEMASK)
    {
    case VT_EMPTY:
    case VT_NULL:
        return !(vt & VT_BYREF);
    case VT_VARIANT:
        return !!(vt & VT_BYREF);
    case VT_BSTR:
    case VT_UNKNOWN:
    case VT_DISPATCH:
        return TRUE;
    default:
        return scalar_size(vt) != 0;
    }
}

static void write_variant(WIRE64 *wire, ULONG *flags, VARIANT *var)
{
    const VARTYPE vt = V_VT(var), base = vt & VT_TYPEMASK;
    const BOOL byref = !!(vt & VT_BYREF);
    ULONG size = scalar_size(vt), header;
    ULONG_PTR start;

    if (!supported_type(vt) || (byref && !V_BYREF(var)))
        RaiseException(DISP_E_BADVARTYPE, 0, 0, NULL);

    wire64_align(wire, 8);
    start = wire->pos;
    wire64_ulong(wire, 0); /* the size, set at the end */
    wire64_ulong(wire, 0);
    wire64_ulong(wire, MAKELONG(vt, var->wReserved1));
    wire64_ulong(wire, MAKELONG(var->wReserved2, var->wReserved3));
    wire64_ulong(wire, vt & VT_ARRAY ? vt & ~VT_TYPEMASK : vt);
    wire64_align(wire, 8);

    if (byref)
        wire64_uint64(wire, (ULONG_PTR)V_BYREF(var));
    if (vt & VT_ARRAY)
    {
        LPSAFEARRAY *array = byref ? V_ARRAYREF(var) : &V_ARRAY(var);

        wire64_uint64(wire, (ULONG_PTR)array);
        write_array(wire, flags, array);
    }
    else if (size)
    {
        wire64_align(wire, min(size, 8));
        wire64_bytes(wire, byref ? V_BYREF(var) : base == VT_DECIMAL ? (void *)&V_DECIMAL(var) : &V_I8(var), size);
    }
    else if (base == VT_BSTR)
    {
        BSTR *str = byref ? V_BSTRREF(var) : &V_BSTR(var);

        wire64_uint64(wire, (ULONG_PTR)str);
        write_bstr(wire, flags, str);
    }
    else if (base == VT_UNKNOWN || base == VT_DISPATCH)
    {
        IUnknown *unk = byref ? *V_UNKNOWNREF(var) : V_UNKNOWN(var);

        wire64_uint64(wire, (ULONG_PTR)unk);
        write_interface(wire, flags, unk, base == VT_DISPATCH ? &IID_IDispatch : &IID_IUnknown);
    }
    else if (base == VT_VARIANT)
    {
        wire64_uint64(wire, (ULONG_PTR)V_VARIANTREF(var));
        write_variant(wire, flags, V_VARIANTREF(var));
    }
    wire64_align(wire, 8);

    header = (wire->pos - start) / 8;
    if (wire->write) *(ULONG *)start = header;
}

static unsigned char *read_variant(ULONG *flags, unsigned char *buffer, VARIANT *var)
{
    WORD reserved[3];
    ULONG size, value, memory;
    ULONG64 present;
    VARTYPE vt, base;
    void *data;
    BOOL byref;

    buffer = wire64_align_buffer(buffer);
    wire64_get_ulong(&buffer);
    wire64_get_ulong(&buffer);
    value = wire64_get_ulong(&buffer);
    vt = LOWORD(value);
    reserved[0] = HIWORD(value);
    value = wire64_get_ulong(&buffer);
    reserved[1] = LOWORD(value);
    reserved[2] = HIWORD(value);
    value = wire64_get_ulong(&buffer);
    buffer = wire64_align_buffer(buffer);

    if (!supported_type(vt) || value != (vt & VT_ARRAY ? vt & ~VT_TYPEMASK : vt))
        RaiseException(RPC_X_BAD_STUB_DATA, 0, 0, NULL);
    base = vt & VT_TYPEMASK;
    byref = !!(vt & VT_BYREF);
    size = scalar_size(vt);

    if (byref)
    {
        memory = vt & VT_ARRAY ? sizeof(void *) : size ? size : base == VT_VARIANT ? sizeof(VARIANT) : sizeof(void *);
        if (!wire64_get_uint64(&buffer))
            RaiseException(RPC_X_BAD_STUB_DATA, 0, 0, NULL);
        /* A reference of the same type stays where it is: the caller holds the address */
        if (V_VT(var) != vt || !V_BYREF(var))
        {
            VariantClear(var);
            V_BYREF(var) = CoTaskMemAlloc(memory);
            if (!V_BYREF(var))
                RaiseException(E_OUTOFMEMORY, 0, 0, NULL);
            memset(V_BYREF(var), 0, memory);
        }
        data = V_BYREF(var);
    }
    else
    {
        VariantClear(var);
        V_I8(var) = 0;
        data = base == VT_DECIMAL && !(vt & VT_ARRAY) ? (void *)&V_DECIMAL(var) : &V_I8(var);
    }

    if (size && !(vt & VT_ARRAY))
    {
        const ULONG alignment = min(size, 8);

        buffer = (unsigned char *)(((ULONG_PTR)buffer + alignment - 1) & ~(ULONG_PTR)(alignment - 1));
        memcpy(data, buffer, size);
        buffer += size;
    }
    /* Before the contents, so that a later exception leaves something VariantClear can free */
    V_VT(var) = vt;
    var->wReserved1 = reserved[0];
    var->wReserved2 = reserved[1];
    var->wReserved3 = reserved[2];

    if ((size && !(vt & VT_ARRAY)) || vt == VT_EMPTY || vt == VT_NULL)
        return wire64_align_buffer(buffer);

    present = wire64_get_uint64(&buffer);
    if (vt & VT_ARRAY)
    {
        if (present) buffer = read_array(flags, buffer, data);
    }
    else if (base == VT_BSTR)
    {
        if (present) buffer = read_bstr(flags, buffer, data);
    }
    else if (base == VT_VARIANT)
    {
        if (present) buffer = read_variant(flags, buffer, data);
    }
    else
        buffer = read_interface(flags, buffer, present, data, base == VT_DISPATCH ? &IID_IDispatch : &IID_IUnknown);
    return wire64_align_buffer(buffer);
}

IMPL_USER64(BSTR, write_bstr, read_bstr)
IMPL_USER64(VARIANT, write_variant, read_variant)
IMPL_USER64(LPSAFEARRAY, write_array, read_array)

#endif /* _WIN64 */
