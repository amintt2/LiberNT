/*
 * PROJECT:     LiberNT Win32 Base API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Serial ports by number
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <k32.h>

#define NDEBUG
#include <debug.h>

/* The number behind "COM", 0 when the name is not that of a numbered port */
static ULONG
ParsePortName(
    _In_reads_(Length) PCWSTR Name,
    _In_ ULONG Length)
{
    ULONG Number = 0, Index;

    while (Length && Name[Length - 1] == UNICODE_NULL)
        Length--;
    if (Length < 4 || Length > 12 || _wcsnicmp(Name, L"COM", 3) != 0)
        return 0;
    for (Index = 3; Index < Length; Index++)
    {
        if (Name[Index] < L'0' || Name[Index] > L'9')
            return 0;
        Number = Number * 10 + (Name[Index] - L'0');
    }
    return Number;
}

ULONG
WINAPI
GetCommPorts(
    _Out_writes_(uPortNumbersCount) PULONG lpPortNumbers,
    _In_ ULONG uPortNumbersCount,
    _Out_ PULONG puPortNumbersFound)
{
    UNICODE_STRING KeyName = RTL_CONSTANT_STRING(L"\\Registry\\Machine\\Hardware\\DeviceMap\\SERIALCOMM");
    UCHAR Buffer[sizeof(KEY_VALUE_FULL_INFORMATION) + 512];
    PKEY_VALUE_FULL_INFORMATION Value = (PKEY_VALUE_FULL_INFORMATION)Buffer;
    OBJECT_ATTRIBUTES Attributes;
    ULONG Index, Length, Number, Found = 0;
    NTSTATUS Status;
    HANDLE Key;

    if (!puPortNumbersFound || (!lpPortNumbers && uPortNumbersCount))
        return ERROR_INVALID_PARAMETER;
    *puPortNumbersFound = 0;

    /* The key exists only once a serial driver has found a port */
    InitializeObjectAttributes(&Attributes, &KeyName, OBJ_CASE_INSENSITIVE, NULL, NULL);
    Status = NtOpenKey(&Key, KEY_QUERY_VALUE, &Attributes);
    if (!NT_SUCCESS(Status))
        return RtlNtStatusToDosError(Status);

    for (Index = 0;; Index++)
    {
        Status = NtEnumerateValueKey(Key, Index, KeyValueFullInformation, Value, sizeof(Buffer), &Length);
        if (Status == STATUS_BUFFER_OVERFLOW || Status == STATUS_BUFFER_TOO_SMALL)
            continue;
        if (!NT_SUCCESS(Status))
            break;
        if (Value->Type != REG_SZ)
            continue;
        Number = ParsePortName((PCWSTR)(Buffer + Value->DataOffset), Value->DataLength / sizeof(WCHAR));
        if (!Number)
            continue;
        if (Found < uPortNumbersCount)
            lpPortNumbers[Found] = Number;
        Found++;
    }
    NtClose(Key);

    if (Status != STATUS_NO_MORE_ENTRIES)
        return RtlNtStatusToDosError(Status);

    *puPortNumbersFound = Found;
    if (!Found)
        return ERROR_FILE_NOT_FOUND;
    return Found > uPortNumbersCount ? ERROR_MORE_DATA : ERROR_SUCCESS;
}

HANDLE
WINAPI
OpenCommPort(
    _In_ ULONG uPortNumber,
    _In_ DWORD dwDesiredAccess,
    _In_ DWORD dwFlagsAndAttributes)
{
    WCHAR Name[ARRAYSIZE(L"\\\\.\\COM4294967295")];

    if (dwFlagsAndAttributes & ~FILE_FLAG_OVERLAPPED)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VALUE;
    }

    RtlStringCchPrintfW(Name, ARRAYSIZE(Name), L"\\\\.\\COM%lu", uPortNumber);
    return CreateFileW(Name, dwDesiredAccess, 0, NULL, OPEN_EXISTING, dwFlagsAndAttributes, NULL);
}
