/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A stream over a text and what else the XML reader needs on the host
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <setjmp.h>

typedef struct _TEXT_STREAM
{
    IStream Stream;
    const char *Text;
    size_t Length, Position;
} TEXT_STREAM;

/* A reader that has seen the end of the stream has no reason to ask this often */
#define MAX_READS_AT_END 64

static unsigned ReadsAtEnd;
static jmp_buf Endless;

int ros_dbg_log(enum __wine_debug_class Class, struct __wine_debug_channel *Channel, const char *File, const char *Function, const int Line, const char *Format, ...) { return 0; }
const char *wine_dbg_sprintf(const char *Format, ...) { return ""; }
const char *wine_dbgstr_wn(const WCHAR *Text, int Length) { return ""; }

static HRESULT WINAPI Stream_QueryInterface(IStream *iface, REFIID riid, void **Out)
{
    *Out = NULL;
    if (!IsEqualGUID(riid, &IID_IStream) && !IsEqualGUID(riid, &IID_ISequentialStream) && !IsEqualGUID(riid, &IID_IUnknown))
        return E_NOINTERFACE;
    *Out = iface;
    return S_OK;
}

static ULONG WINAPI Stream_AddRef(IStream *iface) { return 2; }
static ULONG WINAPI Stream_Release(IStream *iface) { return 1; }

static HRESULT WINAPI Stream_Read(IStream *iface, void *Buffer, ULONG Size, ULONG *Read)
{
    TEXT_STREAM *Stream = (TEXT_STREAM *)iface;
    size_t Length = min(Size, Stream->Length - Stream->Position);

    memcpy(Buffer, Stream->Text + Stream->Position, Length);
    Stream->Position += Length;
    if (!Length && ++ReadsAtEnd > MAX_READS_AT_END)
        longjmp(Endless, 1);
    if (Read)
        *Read = Length;
    return Length == Size ? S_OK : S_FALSE;
}

static IStreamVtbl StreamVtbl = { Stream_QueryInterface, Stream_AddRef, Stream_Release, Stream_Read };

int WINAPI lstrlenW(LPCWSTR Text) { return Text ? wcslen(Text) : 0; }

int WINAPI MultiByteToWideChar(UINT CodePage, DWORD Flags, LPCCH Source, int Length, LPWSTR Buffer, int Size)
{
    int i, Count = 0;

    if (Length < 0)
        Length = strlen(Source) + 1;
    for (i = 0; i < Length; Count++)
    {
        BYTE Lead = Source[i];
        unsigned Char = Lead, More = Lead < 0x80 ? 0 : Lead < 0xE0 ? 1 : 2;

        if (More)
            Char &= More == 1 ? 0x1F : 0x0F;
        for (i++; More; More--, i++)
            Char = (Char << 6) | (Source[i] & 0x3F);
        if (Size && Count < Size)
            Buffer[Count] = Char;
    }
    return Count;
}
