/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Print what RtlUnicodeStringToUTF8String does with a buffer that is too small
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

/* The status is only printed. The kernel test RtlExtras, which ran on Windows 11, expects STATUS_BUFFER_TOO_SMALL. */
START_TEST(Utf8ShortBuffer)
{
    static const PCWSTR Sources[] = { L"abcde", L"abc\x20ac", L"\x20ac" };
    NTSTATUS (NTAPI *Function)(PANSI_STRING, PCUNICODE_STRING, BOOLEAN);
    UNICODE_STRING Source;
    ANSI_STRING String;
    UCHAR Bytes[10];
    CHAR Text[40];
    NTSTATUS Status;
    ULONG Index, Size, Byte;

    Function = (PVOID)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlUnicodeStringToUTF8String");
    if (!Function)
    {
        skip("RtlUnicodeStringToUTF8String is not exported\n");
        return;
    }
    for (Index = 0; Index < _countof(Sources); Index++)
    {
        RtlInitUnicodeString(&Source, Sources[Index]);
        for (Size = 0; Size <= 7; Size++)
        {
            memset(Bytes, 'x', sizeof(Bytes));
            String.Buffer = (PCHAR)Bytes;
            String.Length = 0x55;
            String.MaximumLength = (USHORT)Size;
            Status = Function(&String, &Source, FALSE);
            for (Byte = 0; Byte < sizeof(Bytes); Byte++)
                sprintf(Text + Byte * 3, "%02x ", Bytes[Byte]);
            trace("source %lu, room %lu: status %08lx, length %x, maximum %x, bytes %s, %s\n", Index, Size, Status, String.Length, String.MaximumLength,
                  Text, String.Length < sizeof(Bytes) && !Bytes[String.Length] ? "terminated" : "not terminated");
            for (Byte = Size; Byte < sizeof(Bytes); Byte++)
                ok(Bytes[Byte] == 'x', "source %lu, room %lu: byte %lu was written\n", Index, Size, Byte);
        }
    }
}
