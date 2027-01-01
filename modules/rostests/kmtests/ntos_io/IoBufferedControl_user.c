/*
 * PROJECT:     LiberNT kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The part of a system buffer that the caller did not give is zero
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <kmt_test.h>
#include "IoBufferedControl.h"

#define FILL 0xA5

/* Frees blocks of this size that hold the pattern, so that a buffer which is not cleared shows it */
static
VOID
DirtyPool(
    _In_ HANDLE Device,
    _In_ ULONG Length)
{
    UCHAR Pattern[512];
    DWORD Returned;
    ULONG Index;

    memset(Pattern, FILL, sizeof(Pattern));
    for (Index = 0; Index < 32; Index++)
        ok(DeviceIoControl(Device, IOCTL_IO_BUFFERED_ECHO, Pattern, Length, NULL, 0, &Returned, NULL),
           "pattern of %lu bytes: error %lu\n", Length, GetLastError());
}

static
VOID
CheckLength(
    _In_ HANDLE Device,
    _In_ ULONG Length)
{
    UCHAR Input[512], Output[512];
    ULONG Given, Index, Wrong;
    DWORD Returned;
    BOOL Success;

    memset(Input, FILL, sizeof(Input));

    /* A length without an address, with and without an output buffer */
    DirtyPool(Device, Length);
    Success = DeviceIoControl(Device, IOCTL_IO_BUFFERED_ZERO, NULL, Length, NULL, 0, &Returned, NULL);
    ok(Success, "%lu bytes without input: error %lu\n", Length, GetLastError());
    DirtyPool(Device, Length);
    Success = DeviceIoControl(Device, IOCTL_IO_BUFFERED_ZERO, NULL, Length, Output, Length, &Returned, NULL);
    ok(Success, "%lu bytes without input, with output: error %lu\n", Length, GetLastError());

    /* The input stays as it is, only the rest is cleared */
    for (Given = 0; Given <= Length; Given += Length / 4)
    {
        DirtyPool(Device, Length);
        memset(Output, 0x3C, sizeof(Output));
        Returned = 0;
        Success = DeviceIoControl(Device, IOCTL_IO_BUFFERED_ECHO, Input, Given, Output, Length, &Returned, NULL);
        ok(Success && Returned == Length, "%lu of %lu bytes: error %lu, returned %lu\n", Given, Length, GetLastError(),
           Returned);
        for (Index = 0, Wrong = 0; Index < Length; Index++)
        {
            if (Output[Index] != (Index < Given ? FILL : 0))
                Wrong++;
        }
        ok(Wrong == 0, "%lu of %lu bytes: %lu are wrong\n", Given, Length, Wrong);
    }
}

START_TEST(IoBufferedControl)
{
    static const ULONG Lengths[] = { 16, 64, 200, 512 };
    HANDLE Device;
    DWORD Error;
    ULONG Index;

    Error = KmtLoadAndOpenDriver(L"IoBufferedControl", FALSE);
    ok_eq_int(Error, ERROR_SUCCESS);
    if (Error)
        return;

    Device = CreateFileW(L"\\\\.\\Global\\GLOBALROOT\\Device\\" IO_BUFFERED_DEVICE, GENERIC_READ | GENERIC_WRITE, 0,
                         NULL, OPEN_EXISTING, 0, NULL);
    ok(Device != INVALID_HANDLE_VALUE, "no device: error %lu\n", GetLastError());
    if (Device != INVALID_HANDLE_VALUE)
    {
        for (Index = 0; Index < RTL_NUMBER_OF(Lengths); Index++)
            CheckLength(Device, Lengths[Index]);
        CloseHandle(Device);
    }

    KmtCloseDriver();
    KmtUnloadDriver();
}
