/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test for TlsGetValue2, FlsGetValue2 and the local time conversions
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windef.h>
#include <winbase.h>

typedef LPVOID (WINAPI *GET_VALUE)(DWORD);
typedef BOOL (WINAPI *TO_SYSTEM)(const TIME_ZONE_INFORMATION *, const FILETIME *, SYSTEMTIME *);
typedef BOOL (WINAPI *TO_FILE)(const TIME_ZONE_INFORMATION *, const SYSTEMTIME *, FILETIME *);

static DWORD WINAPI OtherThread(PVOID Context)
{
    PVOID *Values = Context;

    SetLastError(0xdeadbeef);
    Values[1] = ((GET_VALUE)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "TlsGetValue2"))(PtrToUlong(Values[0]));
    Values[2] = UlongToPtr(GetLastError());
    return 0;
}

static void TestTls(HMODULE Kernel)
{
    GET_VALUE pTlsGetValue2 = (GET_VALUE)GetProcAddress(Kernel, "TlsGetValue2");
    DWORD Slots[100], Index;
    PVOID Values[3];
    HANDLE Thread;

    ok(pTlsGetValue2 != NULL, "TlsGetValue2 is not exported\n");
    if (!pTlsGetValue2)
        return;

    /* 100 slots reach past the 64 slots inside the TEB */
    for (Index = 0; Index < RTL_NUMBER_OF(Slots); Index++)
    {
        Slots[Index] = TlsAlloc();
        ok(Slots[Index] != TLS_OUT_OF_INDEXES, "TlsAlloc %lu failed\n", Index);
        SetLastError(0xdeadbeef);
        ok(pTlsGetValue2(Slots[Index]) == NULL, "Slot %lu is not empty\n", Slots[Index]);
        ok(GetLastError() == 0xdeadbeef, "The last error changed to %lu\n", GetLastError());
        ok(TlsSetValue(Slots[Index], (PVOID)(ULONG_PTR)(Index + 0x1000)), "TlsSetValue failed\n");
    }
    for (Index = 0; Index < RTL_NUMBER_OF(Slots); Index++)
    {
        SetLastError(0xdeadbeef);
        ok(pTlsGetValue2(Slots[Index]) == (PVOID)(ULONG_PTR)(Index + 0x1000), "Slot %lu has %p\n", Slots[Index], pTlsGetValue2(Slots[Index]));
        ok(GetLastError() == 0xdeadbeef, "The last error changed to %lu\n", GetLastError());
        ok(TlsGetValue(Slots[Index]) == (PVOID)(ULONG_PTR)(Index + 0x1000), "TlsGetValue differs\n");
        ok(GetLastError() == ERROR_SUCCESS, "TlsGetValue left the last error %lu\n", GetLastError());
    }

    Values[0] = UlongToPtr(Slots[0]);
    Values[1] = Values;
    Thread = CreateThread(NULL, 0, OtherThread, Values, 0, NULL);
    ok(Thread != NULL, "CreateThread failed\n");
    WaitForSingleObject(Thread, INFINITE);
    CloseHandle(Thread);
    ok(Values[1] == NULL, "The slot of another thread has %p\n", Values[1]);
    ok(PtrToUlong(Values[2]) == 0xdeadbeef, "The last error changed to %lu\n", PtrToUlong(Values[2]));

    ok(pTlsGetValue2(TLS_OUT_OF_INDEXES) == NULL, "An invalid index has a value\n");
    for (Index = 0; Index < RTL_NUMBER_OF(Slots); Index++)
        TlsFree(Slots[Index]);
}

static void TestFls(HMODULE Kernel)
{
    GET_VALUE pFlsGetValue2 = (GET_VALUE)GetProcAddress(Kernel, "FlsGetValue2");
    DWORD Slot = FlsAlloc(NULL);

    ok(pFlsGetValue2 != NULL, "FlsGetValue2 is not exported\n");
    ok(Slot != FLS_OUT_OF_INDEXES, "FlsAlloc failed\n");
    if (!pFlsGetValue2)
        return;

    SetLastError(0xdeadbeef);
    ok(pFlsGetValue2(Slot) == NULL, "The slot is not empty\n");
    ok(FlsSetValue(Slot, (PVOID)0x1234), "FlsSetValue failed\n");
    SetLastError(0xdeadbeef);
    ok(pFlsGetValue2(Slot) == (PVOID)0x1234, "The slot has %p\n", pFlsGetValue2(Slot));
    ok(GetLastError() == 0xdeadbeef, "The last error changed to %lu\n", GetLastError());
    ok(FlsGetValue(Slot) == (PVOID)0x1234, "FlsGetValue differs\n");
    ok(GetLastError() == ERROR_SUCCESS, "FlsGetValue left the last error %lu\n", GetLastError());
    ok(pFlsGetValue2(FLS_OUT_OF_INDEXES) == NULL, "An invalid index has a value\n");
    FlsFree(Slot);
}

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

static void TestLocalTime(HMODULE Kernel)
{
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

START_TEST(TlsAndLocalTime)
{
    HMODULE Kernel = GetModuleHandleW(L"kernel32.dll");

    TestTls(Kernel);
    TestFls(Kernel);
    TestLocalTime(Kernel);
}
