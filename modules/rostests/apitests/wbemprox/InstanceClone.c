/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests copies of WMI instances
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "wmitest.h"

START_TEST(InstanceClone)
{
    static const WCHAR *const Names[] = { L"Caption", L"__CLASS", L"__RELPATH", L"__PATH" };
    IWbemClassObject *Object = NULL, *Copy = NULL;
    WCHAR Expected[ARRAYSIZE(Names)][512];
    IWbemServices *Services;
    ULONG i;
    HRESULT hr;

    ok_hex(WmiInitialize(), S_OK);
    Services = WmiConnect(L"ROOT\\CIMV2", &hr);
    ok_hex(hr, S_OK);
    if (!Services)
        return;
    hr = WmiGetObject(Services, L"Win32_OperatingSystem=@", &Object);
    ok_hex(hr, S_OK);
    if (Object)
    {
        for (i = 0; i < ARRAYSIZE(Names); i++)
            ok(WmiGetString(Object, Names[i], Expected[i], ARRAYSIZE(Expected[i])), "%ls is not text\n", Names[i]);
        hr = IWbemClassObject_Clone(Object, &Copy);
        ok_hex(hr, S_OK);
        ok(Copy != NULL, "No copy\n");
        ok(Copy != Object, "The copy is the object itself\n");
        IWbemClassObject_Release(Object);
    }
    if (Copy)
    {
        for (i = 0; i < ARRAYSIZE(Names); i++)
            WmiCheckString(Copy, Names[i], Expected[i]);
        IWbemClassObject_Release(Copy);
    }
    IWbemServices_Release(Services);
}
