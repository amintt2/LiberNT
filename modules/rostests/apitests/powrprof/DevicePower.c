/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the device power list
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>

#include <windows.h>
#include <powrprof.h>

#ifndef PDCAP_D0_SUPPORTED
#define PDCAP_D0_SUPPORTED 0x00000001
#define PDCAP_D3_SUPPORTED 0x00000008
#endif

static ULONG CountDevices(ULONG Flags, ULONG Capabilities)
{
    WCHAR Name[512];
    ULONG Index, Size;

    for (Index = 0; Index < 10000; Index++)
    {
        Size = sizeof(Name);
        Name[0] = UNICODE_NULL;
        if (!DevicePowerEnumDevices(Index, Flags, Capabilities, (PBYTE)Name, &Size))
            break;
        ok(Name[0] != UNICODE_NULL, "Device %lu has no name\n", Index);
    }
    return Index;
}

START_TEST(DevicePower)
{
    WCHAR Name[512], Same[512];
    ULONG All, Present, Either, Both, D0, D3, Size, Needed;

    ok(!DevicePowerOpen(1), "A reserved value was accepted\n");
    ok_int(DevicePowerOpen(0) != FALSE, TRUE);

    All = CountDevices(0, 0);
    Present = CountDevices(DEVICEPOWER_FILTER_DEVICES_PRESENT, 0);
    D0 = CountDevices(DEVICEPOWER_FILTER_DEVICES_PRESENT, PDCAP_D0_SUPPORTED);
    D3 = CountDevices(DEVICEPOWER_FILTER_DEVICES_PRESENT, PDCAP_D3_SUPPORTED);
    Either = CountDevices(DEVICEPOWER_FILTER_DEVICES_PRESENT, PDCAP_D0_SUPPORTED | PDCAP_D3_SUPPORTED);
    Both = CountDevices(DEVICEPOWER_FILTER_DEVICES_PRESENT | DEVICEPOWER_AND_OPERATION, PDCAP_D0_SUPPORTED | PDCAP_D3_SUPPORTED);
    trace("%lu devices, %lu present, D0 %lu, D3 %lu\n", All, Present, D0, D3);
    ok(Present != 0, "No device is present\n");
    ok(All >= Present, "%lu devices, %lu present\n", All, Present);
    ok(D0 != 0, "No device supports D0\n");
    ok(Either + Both == D0 + D3, "Either %lu, both %lu, D0 %lu, D3 %lu\n", Either, Both, D0, D3);

    Needed = 0;
    ok_int(DevicePowerEnumDevices(0, DEVICEPOWER_FILTER_DEVICES_PRESENT, 0, NULL, &Needed) != FALSE, TRUE);
    Size = sizeof(Name);
    ok_int(DevicePowerEnumDevices(0, DEVICEPOWER_FILTER_DEVICES_PRESENT, 0, (PBYTE)Name, &Size) != FALSE, TRUE);
    ok(Needed == (wcslen(Name) + 1) * sizeof(WCHAR), "Needed %lu bytes for %S\n", Needed, Name);
    Size = sizeof(WCHAR);
    ok_int(DevicePowerEnumDevices(0, DEVICEPOWER_FILTER_DEVICES_PRESENT, 0, (PBYTE)Same, &Size), FALSE);

    wcscpy(Same, Name);
    Size = sizeof(Same);
    ok_int(DevicePowerEnumDevices(0, DEVICEPOWER_FILTER_DEVICES_PRESENT | DEVICEPOWER_FILTER_ON_NAME, 0, (PBYTE)Same, &Size) != FALSE, TRUE);
    ok_wstr(Same, Name);
    wcscpy(Same, L"No such device");
    Size = sizeof(Same);
    ok_int(DevicePowerEnumDevices(0, DEVICEPOWER_FILTER_ON_NAME, 0, (PBYTE)Same, &Size), FALSE);

    Size = sizeof(Name);
    ok_int(DevicePowerEnumDevices(0, DEVICEPOWER_FILTER_DEVICES_PRESENT | DEVICEPOWER_HARDWAREID, 0, (PBYTE)Name, &Size) != FALSE, TRUE);
    ok(wcschr(Name, L'\\') != NULL || Name[0] == L'*', "%S is no hardware ID\n", Name);

    ok(DevicePowerSetDeviceState(L"No such device", DEVICEPOWER_CLEAR_WAKEENABLED, NULL) != ERROR_SUCCESS,
       "An unknown device was changed\n");

    ok_int(DevicePowerClose() != FALSE, TRUE);
    ok_int(CountDevices(DEVICEPOWER_FILTER_DEVICES_PRESENT, 0), Present);
}
