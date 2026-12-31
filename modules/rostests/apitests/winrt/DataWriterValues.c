/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check what DataWriter puts into its buffer
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "winrt_apitest.h"
#include <roapi.h>
#include <winstring.h>
#define WIDL_using_Windows_Storage_Streams
#include <windows.foundation.h>
#include <windows.storage.streams.h>
#include <robuffer.h>
#include <ndk/rtlfuncs.h>
#include <apitest_iathook.h>

static void CheckBuffer(int Line, IDataWriter *Writer, const void *Expected, UINT32 Size)
{
    IBufferByteAccess *Access;
    IBuffer *Buffer = NULL;
    UINT32 Length = 0xdead;
    BYTE *Data = NULL;
    HRESULT hr;

    hr = IDataWriter_get_UnstoredBufferLength(Writer, &Length);
    ok_(__FILE__, Line)(hr == S_OK && Length == Size, "hr 0x%08lx, unstored %u, expected %u\n", hr, Length, Size);
    hr = IDataWriter_DetachBuffer(Writer, &Buffer);
    ok_(__FILE__, Line)(hr == S_OK, "hr 0x%08lx\n", hr);
    if (!Buffer)
        return;
    hr = IBuffer_get_Length(Buffer, &Length);
    ok_(__FILE__, Line)(hr == S_OK && Length == Size, "hr 0x%08lx, length %u, expected %u\n", hr, Length, Size);
    hr = IBuffer_QueryInterface(Buffer, &IID_IBufferByteAccess, (void **)&Access);
    ok_(__FILE__, Line)(hr == S_OK, "hr 0x%08lx\n", hr);
    if (hr == S_OK)
    {
        IBufferByteAccess_Buffer(Access, &Data);
        ok_(__FILE__, Line)(Length == Size && !memcmp(Data, Expected, Size), "wrong bytes\n");
        IBufferByteAccess_Release(Access);
    }
    IBuffer_Release(Buffer);
    hr = IDataWriter_get_UnstoredBufferLength(Writer, &Length);
    ok_(__FILE__, Line)(hr == S_OK && Length == 0, "hr 0x%08lx, unstored %u\n", hr, Length);
}

#define ok_buffer(Writer, ...) \
    do { static const BYTE Bytes[] = { __VA_ARGS__ }; CheckBuffer(__LINE__, Writer, Bytes, sizeof(Bytes)); } while (0)

static void WriteNumbers(IDataWriter *Writer)
{
    static const GUID Guid = { 0x01020304, 0x0506, 0x0708, { 9, 10, 11, 12, 13, 14, 15, 16 } };
    DateTime Date = { 0x0102030405060708 };
    TimeSpan Span = { -2 };

    ok_hex(IDataWriter_WriteByte(Writer, 0xab), S_OK);
    ok_hex(IDataWriter_WriteBoolean(Writer, 1), S_OK);
    ok_hex(IDataWriter_WriteBoolean(Writer, 0), S_OK);
    ok_hex(IDataWriter_WriteInt16(Writer, -2), S_OK);
    ok_hex(IDataWriter_WriteUInt16(Writer, 0x0102), S_OK);
    ok_hex(IDataWriter_WriteInt32(Writer, -2), S_OK);
    ok_hex(IDataWriter_WriteUInt32(Writer, 0x01020304), S_OK);
    ok_hex(IDataWriter_WriteInt64(Writer, -2), S_OK);
    ok_hex(IDataWriter_WriteUInt64(Writer, 0x0102030405060708), S_OK);
    ok_hex(IDataWriter_WriteSingle(Writer, 1.0f), S_OK);
    ok_hex(IDataWriter_WriteDouble(Writer, 1.0), S_OK);
    ok_hex(IDataWriter_WriteDateTime(Writer, Date), S_OK);
    ok_hex(IDataWriter_WriteTimeSpan(Writer, Span), S_OK);
    ok_hex(IDataWriter_WriteGuid(Writer, Guid), S_OK);
}

static void TestNumbers(IDataWriter *Writer)
{
    ByteOrder Order = 0xdead;

    ok_hex(IDataWriter_get_ByteOrder(Writer, &Order), S_OK);
    ok_int(Order, ByteOrder_BigEndian);
    WriteNumbers(Writer);
    ok_buffer(Writer, 0xab, 1, 0, 0xff, 0xfe, 1, 2, 0xff, 0xff, 0xff, 0xfe, 1, 2, 3, 4,
              0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xfe, 1, 2, 3, 4, 5, 6, 7, 8,
              0x3f, 0x80, 0, 0, 0x3f, 0xf0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8,
              0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xfe, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16);

    ok_hex(IDataWriter_put_ByteOrder(Writer, 2), E_INVALIDARG);
    ok_hex(IDataWriter_put_ByteOrder(Writer, ByteOrder_LittleEndian), S_OK);
    ok_hex(IDataWriter_get_ByteOrder(Writer, &Order), S_OK);
    ok_int(Order, ByteOrder_LittleEndian);
    WriteNumbers(Writer);
    ok_buffer(Writer, 0xab, 1, 0, 0xfe, 0xff, 2, 1, 0xfe, 0xff, 0xff, 0xff, 4, 3, 2, 1,
              0xfe, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 8, 7, 6, 5, 4, 3, 2, 1,
              0, 0, 0x80, 0x3f, 0, 0, 0, 0, 0, 0, 0xf0, 0x3f, 8, 7, 6, 5, 4, 3, 2, 1,
              0xfe, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 4, 3, 2, 1, 6, 5, 8, 7, 9, 10, 11, 12, 13, 14, 15, 16);
}

static void WriteText(int Line, IDataWriter *Writer, PCWSTR Text, UINT32 Expected)
{
    UINT32 Measured = 0xdead, Written = 0xdead;
    HSTRING String;

    WindowsCreateString(Text, wcslen(Text), &String);
    ok_(__FILE__, Line)(IDataWriter_MeasureString(Writer, String, &Measured) == S_OK, "cannot measure\n");
    ok_(__FILE__, Line)(Measured == Expected, "measured %u, expected %u\n", Measured, Expected);
    ok_(__FILE__, Line)(IDataWriter_WriteString(Writer, String, &Written) == S_OK, "cannot write\n");
    ok_(__FILE__, Line)(Written == Expected, "wrote %u, expected %u\n", Written, Expected);
    WindowsDeleteString(String);
}

static void TestStrings(IDataWriter *Writer)
{
    UnicodeEncoding Encoding = 0xdead;

    ok_hex(IDataWriter_get_UnicodeEncoding(Writer, &Encoding), S_OK);
    ok_int(Encoding, UnicodeEncoding_Utf8);
    WriteText(__LINE__, Writer, L"", 0);
    WriteText(__LINE__, Writer, L"\x00e9t", 3);
    WriteText(__LINE__, Writer, L"\xd83d\xde00", 4);
    ok_buffer(Writer, 0xc3, 0xa9, 't', 0xf0, 0x9f, 0x98, 0x80);

    ok_hex(IDataWriter_put_UnicodeEncoding(Writer, 3), E_INVALIDARG);
    ok_hex(IDataWriter_put_UnicodeEncoding(Writer, UnicodeEncoding_Utf16LE), S_OK);
    WriteText(__LINE__, Writer, L"\x00e9t", 4);
    ok_hex(IDataWriter_put_UnicodeEncoding(Writer, UnicodeEncoding_Utf16BE), S_OK);
    WriteText(__LINE__, Writer, L"\x00e9t", 4);
    WriteText(__LINE__, Writer, L"", 0);
    ok_buffer(Writer, 0xe9, 0, 't', 0, 0, 0xe9, 0, 't');
    ok_hex(IDataWriter_put_UnicodeEncoding(Writer, UnicodeEncoding_Utf8), S_OK);
}

static void TestBuffers(IDataWriter *Writer)
{
    static BYTE Source[] = { 1, 2, 3, 4, 5 };
    IBuffer *Buffer = NULL;

    ok_hex(IDataWriter_WriteBytes(Writer, sizeof(Source), Source), S_OK);
    ok_hex(IDataWriter_DetachBuffer(Writer, &Buffer), S_OK);
    if (!Buffer)
        return;
    ok_hex(IDataWriter_WriteBuffer(Writer, Buffer), S_OK);
    ok_hex(IDataWriter_WriteBufferRange(Writer, Buffer, 1, 3), S_OK);
    ok_hex(IDataWriter_WriteBufferRange(Writer, Buffer, 5, 0), S_OK);
    ok(FAILED(IDataWriter_WriteBufferRange(Writer, Buffer, 3, 3)), "wrote past the end\n");
    ok(FAILED(IDataWriter_WriteBufferRange(Writer, Buffer, 2, 0xffffffff)), "wrote past the end\n");
    ok_buffer(Writer, 1, 2, 3, 4, 5, 2, 3, 4);
    IBuffer_Release(Buffer);
}

/* The first buffer holds 136 bytes, so every kind of write has to make it grow several times */
static void TestGrowth(IDataWriter *Writer)
{
    static const struct { const char *Name; BYTE Size, Bytes[16]; } Kinds[] =
    {
        { "byte", 1, { 0xab } },
        { "boolean", 1, { 1 } },
        { "int16", 2, { 0xff, 0xfe } },
        { "uint16", 2, { 1, 2 } },
        { "int32", 4, { 0xff, 0xff, 0xff, 0xfe } },
        { "uint32", 4, { 1, 2, 3, 4 } },
        { "int64", 8, { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xfe } },
        { "uint64", 8, { 1, 2, 3, 4, 5, 6, 7, 8 } },
        { "single", 4, { 0x3f, 0x80 } },
        { "double", 8, { 0x3f, 0xf0 } },
        { "date", 8, { 1, 2, 3, 4, 5, 6, 7, 8 } },
        { "span", 8, { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xfe } },
        { "guid", 16, { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 } },
        { "bytes", 5, { 1, 2, 3, 4, 5 } },
        { "buffer", 5, { 1, 2, 3, 4, 5 } },
        { "buffer range", 3, { 2, 3, 4 } },
        { "UTF-8", 3, { 0xc3, 0xa9, 't' } },
        { "UTF-16LE", 4, { 0xe9, 0, 't', 0 } },
        { "UTF-16BE", 4, { 0, 0xe9, 0, 't' } },
    };
    static const GUID Guid = { 0x01020304, 0x0506, 0x0708, { 9, 10, 11, 12, 13, 14, 15, 16 } };
    static BYTE Source[] = { 1, 2, 3, 4, 5 }, Large[5000], Expected[2 * 19 * 16 * 1000];
    DateTime Date = { 0x0102030405060708 };
    TimeSpan Span = { -2 };
    IBuffer *Buffer = NULL;
    UINT32 Size, Total = 0, Count;
    HSTRING String;
    ULONG i, j, Mixed;
    HRESULT hr;

    WindowsCreateString(L"\x00e9t", 2, &String);
    ok_hex(IDataWriter_put_ByteOrder(Writer, ByteOrder_BigEndian), S_OK);
    ok_hex(IDataWriter_WriteBytes(Writer, sizeof(Source), Source), S_OK);
    ok_hex(IDataWriter_DetachBuffer(Writer, &Buffer), S_OK);
    if (!Buffer)
        return;

    /* One kind at a time, and then all of them in turn */
    for (Mixed = 0; Mixed < 2; Mixed++)
    {
        for (i = 0; i < ARRAYSIZE(Kinds) * 1000; i++)
        {
            j = Mixed ? i % ARRAYSIZE(Kinds) : i / 1000;
            switch (j)
            {
                case 0: hr = IDataWriter_WriteByte(Writer, 0xab); break;
                case 1: hr = IDataWriter_WriteBoolean(Writer, 1); break;
                case 2: hr = IDataWriter_WriteInt16(Writer, -2); break;
                case 3: hr = IDataWriter_WriteUInt16(Writer, 0x0102); break;
                case 4: hr = IDataWriter_WriteInt32(Writer, -2); break;
                case 5: hr = IDataWriter_WriteUInt32(Writer, 0x01020304); break;
                case 6: hr = IDataWriter_WriteInt64(Writer, -2); break;
                case 7: hr = IDataWriter_WriteUInt64(Writer, 0x0102030405060708); break;
                case 8: hr = IDataWriter_WriteSingle(Writer, 1.0f); break;
                case 9: hr = IDataWriter_WriteDouble(Writer, 1.0); break;
                case 10: hr = IDataWriter_WriteDateTime(Writer, Date); break;
                case 11: hr = IDataWriter_WriteTimeSpan(Writer, Span); break;
                case 12: hr = IDataWriter_WriteGuid(Writer, Guid); break;
                case 13: hr = IDataWriter_WriteBytes(Writer, sizeof(Source), Source); break;
                case 14: hr = IDataWriter_WriteBuffer(Writer, Buffer); break;
                case 15: hr = IDataWriter_WriteBufferRange(Writer, Buffer, 1, 3); break;
                default:
                    IDataWriter_put_UnicodeEncoding(Writer, j - 16);
                    hr = IDataWriter_WriteString(Writer, String, &Count);
                    break;
            }
            if (hr != S_OK)
                ok(0, "%s: hr 0x%08lx\n", Kinds[j].Name, hr);
            Size = Kinds[j].Size;
            memcpy(Expected + Total, Kinds[j].Bytes, Size);
            Total += Size;
            if (!Mixed && i % 1000 == 999)
            {
                trace("%s\n", Kinds[j].Name);
                CheckBuffer(__LINE__, Writer, Expected, Total);
                Total = 0;
            }
        }
    }
    CheckBuffer(__LINE__, Writer, Expected, Total);

    /* One write that is larger than the buffer after its usual growth */
    for (i = 0; i < sizeof(Large); i++)
        Large[i] = (BYTE)(i * 7);
    ok_hex(IDataWriter_WriteBytes(Writer, sizeof(Source), Source), S_OK);
    ok_hex(IDataWriter_WriteBytes(Writer, sizeof(Large), Large), S_OK);
    ok_hex(IDataWriter_WriteByte(Writer, 0xab), S_OK);
    memcpy(Expected, Source, sizeof(Source));
    memcpy(Expected + sizeof(Source), Large, sizeof(Large));
    Expected[sizeof(Source) + sizeof(Large)] = 0xab;
    CheckBuffer(__LINE__, Writer, Expected, sizeof(Source) + sizeof(Large) + 1);

    IDataWriter_put_UnicodeEncoding(Writer, UnicodeEncoding_Utf8);
    WindowsDeleteString(String);
    IBuffer_Release(Buffer);
}

static void *__cdecl NoMemory(size_t Size)
{
    return NULL;
}

/* The writer hands out its buffer and gets no new one */
static void TestNoBuffer(IDataWriter *Writer)
{
    HMODULE Module = GetModuleHandleW(L"wintypes.dll");
    ULONG_PTR Malloc;
    IBuffer *Buffer = NULL;
    UINT32 Length = 0xdead;
    HRESULT hr;

    if (!RedirectIat(Module, "msvcrt.dll", "malloc", (ULONG_PTR)NoMemory, &Malloc))
        return;
    hr = IDataWriter_DetachBuffer(Writer, &Buffer);
    RestoreIat(Module, "msvcrt.dll", "malloc", Malloc);
    ok_hex(hr, E_OUTOFMEMORY);
    ok(Buffer != NULL, "no buffer\n");
    ok_hex(IDataWriter_get_UnstoredBufferLength(Writer, &Length), S_OK);
    ok(Length == 0, "%u bytes\n", Length);
    if (Buffer)
        IBuffer_Release(Buffer);
    ok_hex(IDataWriter_WriteByte(Writer, 0xab), S_OK);
    ok_buffer(Writer, 0xab);
}

START_TEST(DataWriterValues)
{
    static const WCHAR ClassName[] = L"Windows.Storage.Streams.DataWriter";
    IInspectable *Object = NULL;
    IDataWriter *Writer = NULL;
    HSTRING String;
    HRESULT hr;

    ok_hex(RoInitialize(RO_INIT_MULTITHREADED), S_OK);
    WindowsCreateString(ClassName, ARRAYSIZE(ClassName) - 1, &String);
    hr = RoActivateInstance(String, &Object);
    ok_hex(hr, S_OK);
    WindowsDeleteString(String);
    if (Object)
    {
        ok_hex(IInspectable_QueryInterface(Object, &IID_IDataWriter, (void **)&Writer), S_OK);
        IInspectable_Release(Object);
    }
    if (Writer)
    {
        TestNumbers(Writer);
        TestStrings(Writer);
        TestBuffers(Writer);
        TestGrowth(Writer);
        TestNoBuffer(Writer);
        IDataWriter_Release(Writer);
    }
    RoUninitialize();
}
