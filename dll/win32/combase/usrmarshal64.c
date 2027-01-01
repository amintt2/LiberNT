/*
 * PROJECT:     LiberNT COM base library
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     User marshalling of clipboard formats, palettes, memory and interfaces for NDR64
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include "ole2.h"

#include "wine/debug.h"

#ifdef _WIN64

#include "ndr64wire.h"
#include "wirecheck.h"

WINE_DEFAULT_DEBUG_CHANNEL(ole);

void __RPC_USER HPALETTE_UserFree(ULONG *, HPALETTE *);

static void write_clipformat(WIRE64 *wire, ULONG *flags, CLIPFORMAT format)
{
    WCHAR name[256];
    ULONG length;

    wire64_align(wire, 8);
    /* Another machine numbers its registered formats differently, so it gets the name */
    if (format < 0xc000 || LOWORD(*flags) != MSHCTX_DIFFERENTMACHINE)
    {
        wire64_ulong(wire, WDT_INPROC_CALL);
        wire64_align(wire, 8);
        wire64_ulong(wire, format);
        wire64_align(wire, 8);
        return;
    }

    length = GetClipboardFormatNameW(format, name, ARRAY_SIZE(name));
    if (!length)
        RaiseException(DV_E_CLIPFORMAT, 0, 0, NULL);
    length++;
    wire64_ulong(wire, WDT_REMOTE_CALL);
    wire64_uint64(wire, format);
    wire64_uint64(wire, length);
    wire64_uint64(wire, 0);
    wire64_uint64(wire, length);
    wire64_bytes(wire, name, length * sizeof(WCHAR));
}

ULONG __RPC_USER CLIPFORMAT_UserSize64(ULONG *flags, ULONG size, CLIPFORMAT *format)
{
    WIRE64 wire = { size, FALSE };

    TRACE("%#lx, %lu, %#x.\n", *flags, size, *format);
    write_clipformat(&wire, flags, *format);
    return wire.pos;
}

unsigned char * __RPC_USER CLIPFORMAT_UserMarshal64(ULONG *flags, unsigned char *buffer, CLIPFORMAT *format)
{
    WIRE64 wire = { (ULONG_PTR)buffer, TRUE };

    TRACE("%#lx, %p, %#x.\n", *flags, buffer, *format);
    write_clipformat(&wire, flags, *format);
    return (unsigned char *)wire.pos;
}

unsigned char * __RPC_USER CLIPFORMAT_UserUnmarshal64(ULONG *flags, unsigned char *buffer, CLIPFORMAT *format)
{
    ULONG context;
    ULONG64 value, length, offset, count;

    TRACE("%#lx, %p, %p.\n", *flags, buffer, format);

    buffer = wire64_align_buffer(buffer);
    context = wire64_get_ulong(&buffer);
    value = wire64_get_uint64(&buffer);
    if (context == WDT_INPROC_CALL)
    {
        *format = (CLIPFORMAT)value;
        return buffer;
    }
    if (context != WDT_REMOTE_CALL)
        RaiseException(RPC_S_INVALID_TAG, 0, 0, NULL);
    if (!value)
        RaiseException(RPC_S_INVALID_BOUND, 0, 0, NULL);

    length = wire64_get_uint64(&buffer);
    offset = wire64_get_uint64(&buffer);
    count = wire64_get_uint64(&buffer);
    /* A format name has at most 255 characters */
    if (!length || length > 256 || offset || count != length || ((WCHAR *)buffer)[length - 1])
        RaiseException(RPC_S_INVALID_BOUND, 0, 0, NULL);
    *format = RegisterClipboardFormatW((WCHAR *)buffer);
    if (!*format)
        RaiseException(DV_E_CLIPFORMAT, 0, 0, NULL);
    return buffer + length * sizeof(WCHAR);
}

void __RPC_USER CLIPFORMAT_UserFree64(ULONG *flags, CLIPFORMAT *format)
{
    /* A registered format cannot be removed */
}

static void write_hglobal(WIRE64 *wire, ULONG *flags, HGLOBAL global)
{
    SIZE_T size;

    if (LOWORD(*flags) == MSHCTX_INPROC)
    {
        wire64_context(wire, WDT_INPROC64_CALL, (ULONG_PTR)global);
        return;
    }
    wire64_context(wire, WDT_REMOTE_CALL, (ULONG_PTR)global);
    if (!global) return;

    size = GlobalSize(global);
    wire64_uint64(wire, size);
    wire64_ulong(wire, HandleToULong(global));
    wire64_ulong(wire, size);
    if (!wire->write)
        wire64_bytes(wire, NULL, size);
    else if (size)
    {
        const void *data = GlobalLock(global);

        if (!data) RaiseException(E_OUTOFMEMORY, 0, 0, NULL);
        wire64_bytes(wire, data, size);
        GlobalUnlock(global);
    }
}

ULONG __RPC_USER HGLOBAL_UserSize64(ULONG *flags, ULONG size, HGLOBAL *global)
{
    WIRE64 wire = { size, FALSE };

    TRACE("%#lx, %lu, %p.\n", *flags, size, *global);
    write_hglobal(&wire, flags, *global);
    return wire.pos;
}

unsigned char * __RPC_USER HGLOBAL_UserMarshal64(ULONG *flags, unsigned char *buffer, HGLOBAL *global)
{
    WIRE64 wire = { (ULONG_PTR)buffer, TRUE };

    TRACE("%#lx, %p, %p.\n", *flags, buffer, *global);
    write_hglobal(&wire, flags, *global);
    return (unsigned char *)wire.pos;
}

unsigned char * __RPC_USER HGLOBAL_UserUnmarshal64(ULONG *flags, unsigned char *buffer, HGLOBAL *global)
{
    ULONG64 size;
    void *data;

    TRACE("%#lx, %p, %p.\n", *flags, buffer, global);

    if (!wire64_get_context(&buffer, global))
        return buffer;

    size = wire64_get_uint64(&buffer);
    wire64_get_ulong(&buffer);
    if (size > MAXLONG || wire64_get_ulong(&buffer) != size)
        RaiseException(RPC_X_BAD_STUB_DATA, 0, 0, NULL);
    *global = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!*global)
        RaiseException(E_OUTOFMEMORY, 0, 0, NULL);
    if (size)
    {
        data = GlobalLock(*global);
        memcpy(data, buffer, size);
        GlobalUnlock(*global);
    }
    return buffer + size;
}

void __RPC_USER HGLOBAL_UserFree64(ULONG *flags, HGLOBAL *global)
{
    HGLOBAL_UserFree(flags, global);
}

static void write_hpalette(WIRE64 *wire, ULONG *flags, HPALETTE palette)
{
    PALETTEENTRY *entries;
    WORD header[2] = { 0x300 };
    UINT count;

    if (LOWORD(*flags) == MSHCTX_INPROC)
    {
        wire64_context(wire, WDT_INPROC64_CALL, (ULONG_PTR)palette);
        return;
    }
    wire64_context(wire, WDT_REMOTE_CALL, (ULONG_PTR)palette);
    if (!palette) return;

    count = GetPaletteEntries(palette, 0, 0, NULL);
    header[1] = count;
    wire64_uint64(wire, count);
    wire64_bytes(wire, header, sizeof(header));
    entries = wire->write ? (PALETTEENTRY *)wire->pos : NULL;
    if (entries && GetPaletteEntries(palette, 0, count, entries) != count)
        RaiseException(E_INVALIDARG, 0, 0, NULL);
    wire->pos += count * sizeof(*entries);
}

ULONG __RPC_USER HPALETTE_UserSize64(ULONG *flags, ULONG size, HPALETTE *palette)
{
    WIRE64 wire = { size, FALSE };

    TRACE("%#lx, %lu, %p.\n", *flags, size, *palette);
    write_hpalette(&wire, flags, *palette);
    return wire.pos;
}

unsigned char * __RPC_USER HPALETTE_UserMarshal64(ULONG *flags, unsigned char *buffer, HPALETTE *palette)
{
    WIRE64 wire = { (ULONG_PTR)buffer, TRUE };

    TRACE("%#lx, %p, %p.\n", *flags, buffer, *palette);
    write_hpalette(&wire, flags, *palette);
    return (unsigned char *)wire.pos;
}

unsigned char * __RPC_USER HPALETTE_UserUnmarshal64(ULONG *flags, unsigned char *buffer, HPALETTE *palette)
{
    const LOGPALETTE *remote;
    ULONG64 count;

    TRACE("%#lx, %p, %p.\n", *flags, buffer, palette);

    buffer = wire64_align_buffer(buffer);
    check_wire(flags, buffer, 2 * sizeof(ULONG64));
    if (*(ULONG *)buffer == WDT_INPROC64_CALL)
        check_inproc(flags);
    if (!wire64_get_context(&buffer, (HANDLE *)palette))
        return buffer;

    check_wire(flags, buffer, sizeof(ULONG64) + FIELD_OFFSET(LOGPALETTE, palPalEntry));
    count = wire64_get_uint64(&buffer);
    remote = (const LOGPALETTE *)buffer;
    if (count != remote->palNumEntries)
        RaiseException(RPC_X_BAD_STUB_DATA, 0, 0, NULL);
    check_wire(flags, buffer, FIELD_OFFSET(LOGPALETTE, palPalEntry) + count * sizeof(PALETTEENTRY));
    *palette = CreatePalette(remote);
    if (!*palette)
        RaiseException(E_OUTOFMEMORY, 0, 0, NULL);
    return buffer + FIELD_OFFSET(LOGPALETTE, palPalEntry) + count * sizeof(PALETTEENTRY);
}

void __RPC_USER HPALETTE_UserFree64(ULONG *flags, HPALETTE *palette)
{
    HPALETTE_UserFree(flags, palette);
}

ULONG __RPC_USER WdtpInterfacePointer_UserSize64(ULONG *flags, ULONG real_flags, ULONG size, IUnknown *unk, REFIID iid)
{
    WIRE64 wire = { size, FALSE };
    ULONG data_size = 0;
    HRESULT hr;

    TRACE("%#lx, %#lx, %lu, %p, %s.\n", *flags, real_flags, size, unk, debugstr_guid(iid));

    hr = CoGetMarshalSizeMax(&data_size, iid, unk, LOWORD(real_flags), NULL, MSHLFLAGS_NORMAL);
    if (FAILED(hr))
        RaiseException(hr, 0, 0, NULL);
    wire64_uint64(&wire, data_size);
    wire64_ulong(&wire, data_size);
    wire64_bytes(&wire, NULL, data_size);
    return wire.pos;
}

unsigned char * __RPC_USER WdtpInterfacePointer_UserMarshal64(ULONG *flags, ULONG real_flags, unsigned char *buffer,
                                                              IUnknown *unk, REFIID iid)
{
    WIRE64 wire = { (ULONG_PTR)buffer, TRUE };
    IStream *stream;
    HGLOBAL global = NULL;
    LARGE_INTEGER start = {{0}};
    ULONG size, size_max = 0;
    STATSTG stat;
    HRESULT hr;

    TRACE("%#lx, %#lx, %p, %p, %s.\n", *flags, real_flags, buffer, unk, debugstr_guid(iid));

    hr = CoGetMarshalSizeMax(&size_max, iid, unk, LOWORD(real_flags), NULL, MSHLFLAGS_NORMAL);
    if (FAILED(hr))
        RaiseException(hr, 0, 0, NULL);
    hr = CreateStreamOnHGlobal(NULL, TRUE, &stream);
    if (FAILED(hr))
        RaiseException(hr, 0, 0, NULL);
    hr = CoMarshalInterface(stream, iid, unk, LOWORD(real_flags), NULL, MSHLFLAGS_NORMAL);
    if (FAILED(hr))
    {
        IStream_Release(stream);
        RaiseException(hr, 0, 0, NULL);
    }

    /* The global block may be larger than the data. The buffer has room for size_max bytes. */
    hr = IStream_Stat(stream, &stat, STATFLAG_NONAME);
    if (SUCCEEDED(hr) && (stat.cbSize.QuadPart > MAXLONG || stat.cbSize.QuadPart > size_max))
        hr = HRESULT_FROM_WIN32(RPC_X_BAD_STUB_DATA);
    if (SUCCEEDED(hr))
        hr = GetHGlobalFromStream(stream, &global);
    if (FAILED(hr))
    {
        if (SUCCEEDED(IStream_Seek(stream, start, STREAM_SEEK_SET, NULL)))
            CoReleaseMarshalData(stream);
        IStream_Release(stream);
        RaiseException(hr, 0, 0, NULL);
    }

    size = stat.cbSize.LowPart;
    wire64_uint64(&wire, size);
    wire64_ulong(&wire, size);
    wire64_bytes(&wire, GlobalLock(global), size);
    GlobalUnlock(global);
    IStream_Release(stream);
    return (unsigned char *)wire.pos;
}

unsigned char * __RPC_USER WdtpInterfacePointer_UserUnmarshal64(ULONG *flags, unsigned char *buffer, IUnknown **unk,
                                                                REFIID iid)
{
    IUnknown *old = *unk;
    IStream *stream;
    HGLOBAL global;
    ULONG64 size;
    HRESULT hr;

    TRACE("%#lx, %p, %p, %s.\n", *flags, buffer, unk, debugstr_guid(iid));

    size = wire64_get_uint64(&buffer);
    if (size > MAXLONG || wire64_get_ulong(&buffer) != size)
        RaiseException(RPC_X_BAD_STUB_DATA, 0, 0, NULL);
    global = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!global)
        RaiseException(RPC_X_NO_MEMORY, 0, 0, NULL);
    if (size)
    {
        memcpy(GlobalLock(global), buffer, size);
        GlobalUnlock(global);
    }
    if (FAILED(CreateStreamOnHGlobal(global, TRUE, &stream)))
    {
        GlobalFree(global);
        RaiseException(RPC_X_NO_MEMORY, 0, 0, NULL);
    }
    hr = CoUnmarshalInterface(stream, iid, (void **)unk);
    IStream_Release(stream);
    if (FAILED(hr))
        RaiseException(hr, 0, 0, NULL);
    if (old) IUnknown_Release(old);
    return buffer + size;
}

void __RPC_USER WdtpInterfacePointer_UserFree64(IUnknown *unk)
{
    if (unk) IUnknown_Release(unk);
}

#endif /* _WIN64 */
