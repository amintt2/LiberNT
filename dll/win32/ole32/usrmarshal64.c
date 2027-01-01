/*
 * PROJECT:     LiberNT OLE library
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     User marshalling of metafiles, name blocks and storage media for NDR64
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>

#define COBJMACROS
#include "windef.h"
#include "winbase.h"
#include "wingdi.h"
#include "winuser.h"
#include "ole2.h"

#include "wine/debug.h"

#ifdef _WIN64

#include "../combase/ndr64wire.h"

WINE_DEFAULT_DEBUG_CHANNEL(ole);

ULONG __RPC_USER WdtpInterfacePointer_UserSize64(ULONG *, ULONG, ULONG, IUnknown *, REFIID);
unsigned char * __RPC_USER WdtpInterfacePointer_UserMarshal64(ULONG *, ULONG, unsigned char *, IUnknown *, REFIID);
unsigned char * __RPC_USER WdtpInterfacePointer_UserUnmarshal64(ULONG *, unsigned char *, IUnknown **, REFIID);

void __RPC_USER HMETAFILE_UserFree(ULONG *, HMETAFILE *);
void __RPC_USER HENHMETAFILE_UserFree(ULONG *, HENHMETAFILE *);
void __RPC_USER HMETAFILEPICT_UserFree(ULONG *, HMETAFILEPICT *);

#define DECLARE_USER64(type) \
    ULONG __RPC_USER type##_UserSize64(ULONG *, ULONG, type *); \
    unsigned char * __RPC_USER type##_UserMarshal64(ULONG *, unsigned char *, type *); \
    unsigned char * __RPC_USER type##_UserUnmarshal64(ULONG *, unsigned char *, type *);

DECLARE_USER64(HGLOBAL)
DECLARE_USER64(HBITMAP)
DECLARE_USER64(HPALETTE)

/* The routine that sizes or marshals an embedded handle continues at the cursor */
#define EMBED64(wire, flags, type, handle) \
    ((wire)->pos = (wire)->write ? (ULONG_PTR)type##_UserMarshal64(flags, (unsigned char *)(wire)->pos, handle) \
                                 : type##_UserSize64(flags, (wire)->pos, handle))

#define IMPL_USER64(type, writer) \
    ULONG __RPC_USER type##_UserSize64(ULONG *flags, ULONG size, type *object) \
    { \
        WIRE64 wire = { size, FALSE }; \
        TRACE("%#lx, %lu, %p.\n", *flags, size, object); \
        writer(&wire, flags, object); \
        return wire.pos; \
    } \
    \
    unsigned char * __RPC_USER type##_UserMarshal64(ULONG *flags, unsigned char *buffer, type *object) \
    { \
        WIRE64 wire = { (ULONG_PTR)buffer, TRUE }; \
        TRACE("%#lx, %p, %p.\n", *flags, buffer, object); \
        writer(&wire, flags, object); \
        return (unsigned char *)wire.pos; \
    } \
    \
    void __RPC_USER type##_UserFree64(ULONG *flags, type *object) \
    { \
        type##_UserFree(flags, object); \
    }

/* Starts a handle; returns TRUE when its contents follow */
static BOOL write_handle(WIRE64 *wire, ULONG *flags, HANDLE handle)
{
    BOOL inproc = LOWORD(*flags) == MSHCTX_INPROC;

    wire64_context(wire, inproc ? WDT_INPROC64_CALL : WDT_REMOTE_CALL, (ULONG_PTR)handle);
    return !inproc && handle;
}

static void write_metafile(WIRE64 *wire, ULONG *flags, HMETAFILE *metafile)
{
    UINT size;

    if (!write_handle(wire, flags, *metafile)) return;
    size = GetMetaFileBitsEx(*metafile, 0, NULL);
    wire64_uint64(wire, size);
    wire64_ulong(wire, size);
    if (wire->write && GetMetaFileBitsEx(*metafile, size, (void *)wire->pos) != size)
        RaiseException(E_INVALIDARG, 0, 0, NULL);
    wire->pos += size;
}

static void write_enhmetafile(WIRE64 *wire, ULONG *flags, HENHMETAFILE *metafile)
{
    UINT size;

    if (!write_handle(wire, flags, *metafile)) return;
    size = GetEnhMetaFileBits(*metafile, 0, NULL);
    wire64_uint64(wire, size);
    wire64_ulong(wire, size);
    if (wire->write && GetEnhMetaFileBits(*metafile, size, (void *)wire->pos) != size)
        RaiseException(E_INVALIDARG, 0, 0, NULL);
    wire->pos += size;
}

/* Returns the size of the blob that starts at *buffer */
static ULONG read_blob_size(unsigned char **buffer)
{
    ULONG64 size = wire64_get_uint64(buffer);

    if (size > MAXLONG || wire64_get_ulong(buffer) != size)
        RaiseException(RPC_X_BAD_STUB_DATA, 0, 0, NULL);
    return size;
}

unsigned char * __RPC_USER HMETAFILE_UserUnmarshal64(ULONG *flags, unsigned char *buffer, HMETAFILE *metafile)
{
    ULONG size;

    TRACE("%#lx, %p, %p.\n", *flags, buffer, metafile);
    if (!wire64_get_context(&buffer, (HANDLE *)metafile)) return buffer;
    size = read_blob_size(&buffer);
    *metafile = SetMetaFileBitsEx(size, buffer);
    return buffer + size;
}

unsigned char * __RPC_USER HENHMETAFILE_UserUnmarshal64(ULONG *flags, unsigned char *buffer, HENHMETAFILE *metafile)
{
    ULONG size;

    TRACE("%#lx, %p, %p.\n", *flags, buffer, metafile);
    if (!wire64_get_context(&buffer, (HANDLE *)metafile)) return buffer;
    size = read_blob_size(&buffer);
    *metafile = SetEnhMetaFileBits(size, buffer);
    return buffer + size;
}

IMPL_USER64(HMETAFILE, write_metafile)
IMPL_USER64(HENHMETAFILE, write_enhmetafile)

static void write_metafilepict(WIRE64 *wire, ULONG *flags, HMETAFILEPICT *handle)
{
    METAFILEPICT *lock, pict;

    if (!write_handle(wire, flags, *handle)) return;
    lock = GlobalLock(*handle);
    if (!lock)
        RaiseException(E_INVALIDARG, 0, 0, NULL);
    pict = *lock;
    GlobalUnlock(*handle);

    wire64_ulong(wire, pict.mm);
    wire64_ulong(wire, pict.xExt);
    wire64_ulong(wire, pict.yExt);
    wire64_uint64(wire, (ULONG_PTR)pict.hMF);
    if (pict.hMF) EMBED64(wire, flags, HMETAFILE, &pict.hMF);
}

unsigned char * __RPC_USER HMETAFILEPICT_UserUnmarshal64(ULONG *flags, unsigned char *buffer, HMETAFILEPICT *handle)
{
    METAFILEPICT pict, *lock;

    TRACE("%#lx, %p, %p.\n", *flags, buffer, handle);
    if (!wire64_get_context(&buffer, handle)) return buffer;
    pict.mm = wire64_get_ulong(&buffer);
    pict.xExt = wire64_get_ulong(&buffer);
    pict.yExt = wire64_get_ulong(&buffer);
    pict.hMF = NULL;
    if (wire64_get_uint64(&buffer))
        buffer = HMETAFILE_UserUnmarshal64(flags, buffer, &pict.hMF);

    *handle = GlobalAlloc(GMEM_MOVEABLE, sizeof(pict));
    lock = *handle ? GlobalLock(*handle) : NULL;
    if (!lock)
    {
        HMETAFILE_UserFree(flags, &pict.hMF);
        RaiseException(E_OUTOFMEMORY, 0, 0, NULL);
    }
    *lock = pict;
    GlobalUnlock(*handle);
    return buffer;
}

IMPL_USER64(HMETAFILEPICT, write_metafilepict)

static void write_snb(WIRE64 *wire, ULONG *flags, SNB *snb)
{
    ULONG strings = 0, chars = 0;
    WCHAR **name;

    for (name = *snb; name && *name; name++, strings++)
        chars += lstrlenW(*name) + 1;
    wire64_uint64(wire, chars);
    wire64_ulong(wire, strings);
    wire64_ulong(wire, chars);
    for (name = *snb; name && *name; name++)
        wire64_bytes(wire, *name, (lstrlenW(*name) + 1) * sizeof(WCHAR));
}

unsigned char * __RPC_USER SNB_UserUnmarshal64(ULONG *flags, unsigned char *buffer, SNB *snb)
{
    MIDL_STUB_MESSAGE *stub = ((USER_MARSHAL_CB *)flags)->pStubMsg;
    ULONG64 count = wire64_get_uint64(&buffer);
    ULONG strings = wire64_get_ulong(&buffer), chars = wire64_get_ulong(&buffer), i, found = 0;
    const WCHAR *source = (const WCHAR *)buffer;
    WCHAR *data;

    TRACE("%#lx, %p, %p.\n", *flags, buffer, snb);

    if (chars != count || chars > MAXLONG / sizeof(WCHAR))
        RaiseException(RPC_X_BAD_STUB_DATA, 0, 0, NULL);
    for (i = 0; i < chars; i++)
        if (!source[i]) found++;
    if (found != strings || (chars && source[chars - 1]))
        RaiseException(RPC_X_BAD_STUB_DATA, 0, 0, NULL);

    if (*snb) stub->pfnFree(*snb);
    *snb = NULL;
    if (!chars) return buffer;

    *snb = stub->pfnAllocate((strings + 1) * sizeof(WCHAR *) + chars * sizeof(WCHAR));
    if (!*snb)
        RaiseException(E_OUTOFMEMORY, 0, 0, NULL);
    data = (WCHAR *)(*snb + strings + 1);
    memcpy(data, source, chars * sizeof(WCHAR));
    for (i = 0; i < strings; i++, data += lstrlenW(data) + 1)
        (*snb)[i] = data;
    (*snb)[strings] = NULL;
    return buffer + chars * sizeof(WCHAR);
}

IMPL_USER64(SNB, write_snb)

static void write_interface(WIRE64 *wire, ULONG *flags, IUnknown *unk, REFIID iid)
{
    if (wire->write)
        wire->pos = (ULONG_PTR)WdtpInterfacePointer_UserMarshal64(flags, LOWORD(*flags), (unsigned char *)wire->pos,
                                                                  unk, iid);
    else
        wire->pos = WdtpInterfacePointer_UserSize64(flags, LOWORD(*flags), wire->pos, unk, iid);
}

static void write_stgmedium(WIRE64 *wire, ULONG *flags, STGMEDIUM *medium)
{
    ULONG length, type;

    wire64_align(wire, 8);
    wire64_ulong(wire, medium->tymed);
    wire64_align(wire, 8);
    if (medium->tymed != TYMED_NULL)
        wire64_uint64(wire, (ULONG_PTR)medium->hGlobal);
    wire64_uint64(wire, (ULONG_PTR)medium->pUnkForRelease);

    if (medium->tymed != TYMED_NULL && medium->hGlobal) switch (medium->tymed)
    {
    case TYMED_HGLOBAL:
        EMBED64(wire, flags, HGLOBAL, &medium->hGlobal);
        break;
    case TYMED_FILE:
        length = lstrlenW(medium->lpszFileName) + 1;
        wire64_uint64(wire, length);
        wire64_uint64(wire, 0);
        wire64_uint64(wire, length);
        wire64_bytes(wire, medium->lpszFileName, length * sizeof(WCHAR));
        break;
    case TYMED_ISTREAM:
        write_interface(wire, flags, (IUnknown *)medium->pstm, &IID_IStream);
        break;
    case TYMED_ISTORAGE:
        write_interface(wire, flags, (IUnknown *)medium->pstg, &IID_IStorage);
        break;
    case TYMED_GDI:
        type = GetObjectType(medium->hBitmap);
        wire64_ulong(wire, type);
        wire64_uint64(wire, (ULONG_PTR)medium->hBitmap);
        if (type == OBJ_BITMAP)
            EMBED64(wire, flags, HBITMAP, &medium->hBitmap);
        else if (type == OBJ_PAL)
            EMBED64(wire, flags, HPALETTE, (HPALETTE *)&medium->hBitmap);
        else
            RaiseException(DV_E_TYMED, 0, 0, NULL);
        break;
    case TYMED_MFPICT:
        EMBED64(wire, flags, HMETAFILEPICT, &medium->hMetaFilePict);
        break;
    case TYMED_ENHMF:
        EMBED64(wire, flags, HENHMETAFILE, &medium->hEnhMetaFile);
        break;
    default:
        RaiseException(DV_E_TYMED, 0, 0, NULL);
    }

    if (medium->pUnkForRelease)
        write_interface(wire, flags, medium->pUnkForRelease, &IID_IUnknown);
}

static unsigned char *read_gdi_object(ULONG *flags, unsigned char *buffer, STGMEDIUM *medium)
{
    ULONG type = wire64_get_ulong(&buffer);

    if (!wire64_get_uint64(&buffer))
        medium->hBitmap = NULL;
    else if (type == OBJ_BITMAP)
        buffer = HBITMAP_UserUnmarshal64(flags, buffer, &medium->hBitmap);
    else if (type == OBJ_PAL)
        buffer = HPALETTE_UserUnmarshal64(flags, buffer, (HPALETTE *)&medium->hBitmap);
    else
        RaiseException(DV_E_TYMED, 0, 0, NULL);
    return buffer;
}

static unsigned char *read_file_name(unsigned char *buffer, STGMEDIUM *medium)
{
    ULONG64 length = wire64_get_uint64(&buffer), offset = wire64_get_uint64(&buffer);

    if (!length || length > MAXLONG / sizeof(WCHAR) || offset || wire64_get_uint64(&buffer) != length ||
        ((WCHAR *)buffer)[length - 1])
        RaiseException(RPC_S_INVALID_BOUND, 0, 0, NULL);
    medium->lpszFileName = CoTaskMemAlloc(length * sizeof(WCHAR));
    if (!medium->lpszFileName)
        RaiseException(E_OUTOFMEMORY, 0, 0, NULL);
    memcpy(medium->lpszFileName, buffer, length * sizeof(WCHAR));
    return buffer + length * sizeof(WCHAR);
}

unsigned char * __RPC_USER STGMEDIUM_UserUnmarshal64(ULONG *flags, unsigned char *buffer, STGMEDIUM *medium)
{
    ULONG64 content = 0, release;

    TRACE("%#lx, %p, %p.\n", *flags, buffer, medium);

    buffer = wire64_align_buffer(buffer);
    medium->tymed = wire64_get_ulong(&buffer);
    if (medium->tymed != TYMED_NULL)
        content = wire64_get_uint64(&buffer);
    release = wire64_get_uint64(&buffer);

    switch (medium->tymed)
    {
    case TYMED_NULL:
        break;
    case TYMED_HGLOBAL:
        medium->hGlobal = NULL;
        if (content) buffer = HGLOBAL_UserUnmarshal64(flags, buffer, &medium->hGlobal);
        break;
    case TYMED_FILE:
        medium->lpszFileName = NULL;
        if (content) buffer = read_file_name(buffer, medium);
        break;
    case TYMED_ISTREAM:
    case TYMED_ISTORAGE:
        /* The caller passes the interface it holds; it is replaced */
        if (content)
        {
            buffer = WdtpInterfacePointer_UserUnmarshal64(flags, buffer, (IUnknown **)&medium->pstm,
                                                          medium->tymed == TYMED_ISTREAM ? &IID_IStream : &IID_IStorage);
        }
        else if (medium->pstm)
        {
            IStream_Release(medium->pstm);
            medium->pstm = NULL;
        }
        break;
    case TYMED_GDI:
        medium->hBitmap = NULL;
        if (content) buffer = read_gdi_object(flags, buffer, medium);
        break;
    case TYMED_MFPICT:
        medium->hMetaFilePict = NULL;
        if (content) buffer = HMETAFILEPICT_UserUnmarshal64(flags, buffer, &medium->hMetaFilePict);
        break;
    case TYMED_ENHMF:
        medium->hEnhMetaFile = NULL;
        if (content) buffer = HENHMETAFILE_UserUnmarshal64(flags, buffer, &medium->hEnhMetaFile);
        break;
    default:
        RaiseException(DV_E_TYMED, 0, 0, NULL);
    }

    /* Like the NDR20 routine: a NULL pointer leaves the old one in place */
    if (release)
        buffer = WdtpInterfacePointer_UserUnmarshal64(flags, buffer, &medium->pUnkForRelease, &IID_IUnknown);
    return buffer;
}

IMPL_USER64(STGMEDIUM, write_stgmedium)

#endif /* _WIN64 */
