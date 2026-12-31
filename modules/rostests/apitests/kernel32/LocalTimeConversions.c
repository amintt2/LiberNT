/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test for LocalFileTimeToLocalSystemTime and LocalSystemTimeToLocalFileTime
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windef.h>
#include <winbase.h>

typedef BOOL (WINAPI *TO_SYSTEM)(const TIME_ZONE_INFORMATION *, const FILETIME *, SYSTEMTIME *);
typedef BOOL (WINAPI *TO_FILE)(const TIME_ZONE_INFORMATION *, const SYSTEMTIME *, FILETIME *);

/* File times count 100 ns units from 1601-01-01; 11644473600 s lie between that day and 1970-01-01 */
static const struct
{
    ULONGLONG File;
    SYSTEMTIME System;
} Times[] =
{
    { 0, { 1601, 1, 1, 1, 0, 0, 0, 0 } },
    { 116444736000000000ULL, { 1970, 1, 4, 1, 0, 0, 0, 0 } },
    { 116444736000000000ULL + 951782400ULL * 10000000, { 2000, 2, 2, 29, 0, 0, 0, 0 } },
    { 116444736000000000ULL + 1483228799ULL * 10000000 + 9990000, { 2016, 12, 6, 31, 23, 59, 59, 999 } },
    { 116444736000000000ULL + 2147483648ULL * 10000000, { 2038, 1, 2, 19, 3, 14, 8, 0 } },
};

START_TEST(LocalTimeConversions)
{
    HMODULE Kernel = GetModuleHandleW(L"kernel32.dll");
    TO_SYSTEM pLocalFileTimeToLocalSystemTime = (TO_SYSTEM)GetProcAddress(Kernel, "LocalFileTimeToLocalSystemTime");
    TO_FILE pLocalSystemTimeToLocalFileTime = (TO_FILE)GetProcAddress(Kernel, "LocalSystemTimeToLocalFileTime");
    TIME_ZONE_INFORMATION Zone = { -60 };
    SYSTEMTIME System, Bad = { 2023, 2, 0, 29 };
    ULARGE_INTEGER Value;
    FILETIME File;
    ULONG Index, UseZone;

    ok(pLocalFileTimeToLocalSystemTime != NULL, "LocalFileTimeToLocalSystemTime is not exported\n");
    ok(pLocalSystemTimeToLocalFileTime != NULL, "LocalSystemTimeToLocalFileTime is not exported\n");
    if (!pLocalFileTimeToLocalSystemTime || !pLocalSystemTimeToLocalFileTime)
        return;

    for (Index = 0; Index < RTL_NUMBER_OF(Times) * 2; Index++)
    {
        UseZone = Index % 2;
        Value.QuadPart = Times[Index / 2].File;
        File.dwLowDateTime = Value.LowPart;
        File.dwHighDateTime = Value.HighPart;
        FillMemory(&System, sizeof(System), 0xcc);
        ok(pLocalFileTimeToLocalSystemTime(UseZone ? &Zone : NULL, &File, &System), "%lu: error %lu\n", Index, GetLastError());
        ok(!memcmp(&System, &Times[Index / 2].System, sizeof(System)), "%lu: %u-%u-%u %u:%u:%u.%u day %u\n", Index, System.wYear,
           System.wMonth, System.wDay, System.wHour, System.wMinute, System.wSecond, System.wMilliseconds, System.wDayOfWeek);

        FillMemory(&File, sizeof(File), 0xcc);
        ok(pLocalSystemTimeToLocalFileTime(UseZone ? &Zone : NULL, &Times[Index / 2].System, &File), "%lu: error %lu\n", Index, GetLastError());
        Value.LowPart = File.dwLowDateTime;
        Value.HighPart = File.dwHighDateTime;
        ok(Value.QuadPart == Times[Index / 2].File, "%lu: 0x%I64x\n", Index, Value.QuadPart);
    }

    SetLastError(0xdeadbeef);
    ok(!pLocalSystemTimeToLocalFileTime(NULL, &Bad, &File), "February 29 of 2023 was accepted\n");
    ok(GetLastError() == ERROR_INVALID_PARAMETER, "Error %lu\n", GetLastError());
}
