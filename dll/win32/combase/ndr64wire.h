/*
 * PROJECT:     LiberNT COM libraries
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Cursors for the NDR64 form of user-marshalled data
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

/* NDR64: pointers and array counts take 8 bytes and are aligned to 8; a union is aligned like its largest arm.
 * One routine describes a layout. It counts when "write" is FALSE, so sizes and data cannot differ. */
typedef struct
{
    ULONG_PTR pos;
    BOOL write;
} WIRE64;

static inline void wire64_align(WIRE64 *wire, ULONG alignment)
{
    while (wire->pos & (alignment - 1))
    {
        if (wire->write) *(BYTE *)wire->pos = 0;
        wire->pos++;
    }
}

static inline void wire64_bytes(WIRE64 *wire, const void *data, SIZE_T size)
{
    if (wire->write)
        memcpy((void *)wire->pos, data, size);
    else if (size > MAXLONG || wire->pos + size > MAXLONG)
        RaiseException(RPC_X_BAD_STUB_DATA, 0, 0, NULL);
    wire->pos += size;
}

static inline void wire64_ulong(WIRE64 *wire, ULONG value)
{
    wire64_align(wire, sizeof(value));
    wire64_bytes(wire, &value, sizeof(value));
}

/* An array count or a pointer */
static inline void wire64_uint64(WIRE64 *wire, ULONG64 value)
{
    wire64_align(wire, sizeof(value));
    wire64_bytes(wire, &value, sizeof(value));
}

static inline unsigned char *wire64_align_buffer(unsigned char *buffer)
{
    return (unsigned char *)(((ULONG_PTR)buffer + 7) & ~(ULONG_PTR)7);
}

static inline ULONG wire64_get_ulong(unsigned char **buffer)
{
    ULONG value;

    *buffer = (unsigned char *)(((ULONG_PTR)*buffer + 3) & ~(ULONG_PTR)3);
    value = *(ULONG *)*buffer;
    *buffer += sizeof(value);
    return value;
}

static inline ULONG64 wire64_get_uint64(unsigned char **buffer)
{
    ULONG64 value;

    *buffer = wire64_align_buffer(*buffer);
    value = *(ULONG64 *)*buffer;
    *buffer += sizeof(value);
    return value;
}

/* The union of a context and a handle or a pointer, which most wire types start with */
static inline void wire64_context(WIRE64 *wire, ULONG context, ULONG64 value)
{
    wire64_align(wire, 8);
    wire64_ulong(wire, context);
    wire64_uint64(wire, value);
}

/* Returns TRUE when a remote object follows; *value gets a handle of this process, or NULL */
static inline BOOL wire64_get_context(unsigned char **buffer, HANDLE *value)
{
    ULONG context;
    ULONG64 handle;

    *buffer = wire64_align_buffer(*buffer);
    context = wire64_get_ulong(buffer);
    handle = wire64_get_uint64(buffer);
    if (context != WDT_INPROC64_CALL && context != WDT_REMOTE_CALL)
        RaiseException(RPC_S_INVALID_TAG, 0, 0, NULL);
    *value = context == WDT_INPROC64_CALL ? (HANDLE)(ULONG_PTR)handle : NULL;
    return context == WDT_REMOTE_CALL && handle;
}
