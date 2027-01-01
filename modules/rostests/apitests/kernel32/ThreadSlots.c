/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test for TlsGetValue2 and FlsGetValue2
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windef.h>
#include <winbase.h>

typedef LPVOID (WINAPI *GET_VALUE)(DWORD);

static DWORD WINAPI OtherThread(PVOID Context)
{
    GET_VALUE pTlsGetValue2 = (GET_VALUE)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "TlsGetValue2");
    PVOID *Values = Context;

    SetLastError(0xdeadbeef);
    Values[1] = pTlsGetValue2(PtrToUlong(Values[0]));
    Values[2] = UlongToPtr(GetLastError());
    return 0;
}

static void TestTls(HMODULE Kernel)
{
    GET_VALUE pTlsGetValue2 = (GET_VALUE)GetProcAddress(Kernel, "TlsGetValue2");
    DWORD Slots[100], Index;
    PVOID Values[3], Value;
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
        Value = pTlsGetValue2(Slots[Index]);
        ok(GetLastError() == 0xdeadbeef, "The last error changed to %lu\n", GetLastError());
        ok(Value == (PVOID)(ULONG_PTR)(Index + 0x1000), "Slot %lu has %p\n", Slots[Index], Value);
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

    /* The documentation: like TlsGetValue, but the last error is not set */
    SetLastError(0xdeadbeef);
    ok(TlsGetValue(TLS_OUT_OF_INDEXES) == NULL, "An invalid index has a value\n");
    ok(GetLastError() == ERROR_INVALID_PARAMETER, "Error %lu\n", GetLastError());
    SetLastError(0xdeadbeef);
    ok(pTlsGetValue2(TLS_OUT_OF_INDEXES) == NULL, "An invalid index has a value\n");
    ok(GetLastError() == 0xdeadbeef, "The last error changed to %lu\n", GetLastError());
    for (Index = 0; Index < RTL_NUMBER_OF(Slots); Index++)
        TlsFree(Slots[Index]);
}

static void TestFls(HMODULE Kernel)
{
    GET_VALUE pFlsGetValue2 = (GET_VALUE)GetProcAddress(Kernel, "FlsGetValue2");
    PVOID Value;
    DWORD Slot;

    ok(pFlsGetValue2 != NULL, "FlsGetValue2 is not exported\n");
    if (!pFlsGetValue2)
        return;
    Slot = FlsAlloc(NULL);
    ok(Slot != FLS_OUT_OF_INDEXES, "FlsAlloc failed\n");

    SetLastError(0xdeadbeef);
    ok(pFlsGetValue2(Slot) == NULL, "The slot is not empty\n");
    ok(FlsSetValue(Slot, (PVOID)0x1234), "FlsSetValue failed\n");
    SetLastError(0xdeadbeef);
    Value = pFlsGetValue2(Slot);
    ok(GetLastError() == 0xdeadbeef, "The last error changed to %lu\n", GetLastError());
    ok(Value == (PVOID)0x1234, "The slot has %p\n", Value);
    ok(FlsGetValue(Slot) == (PVOID)0x1234, "FlsGetValue differs\n");
    ok(GetLastError() == ERROR_SUCCESS, "FlsGetValue left the last error %lu\n", GetLastError());
    /* No public source says which last error an invalid index leaves */
    ok(pFlsGetValue2(FLS_OUT_OF_INDEXES) == NULL, "An invalid index has a value\n");
    FlsFree(Slot);
}

START_TEST(ThreadSlots)
{
    HMODULE Kernel = GetModuleHandleW(L"kernel32.dll");

    TestTls(Kernel);
    TestFls(Kernel);
}
