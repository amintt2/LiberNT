/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check that activating a Windows Runtime class keeps nothing open
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <objbase.h>
#include <roapi.h>
#include <winstring.h>
#include <activation.h>
#include <leakcheck.h>

static void GetFactory(void *Context)
{
    IActivationFactory *Factory = NULL;
    HRESULT hr;

    hr = RoGetActivationFactory(Context, &IID_IActivationFactory, (void **)&Factory);
    ok(hr == S_OK, "got 0x%08lx\n", hr);
    if (Factory)
        IActivationFactory_Release(Factory);
}

static void GetMissingFactory(void *Context)
{
    IActivationFactory *Factory = NULL;
    HRESULT hr;

    hr = RoGetActivationFactory(Context, &IID_IActivationFactory, (void **)&Factory);
    ok(hr == REGDB_E_CLASSNOTREG, "got 0x%08lx\n", hr);
}

START_TEST(ActivationLeak)
{
    static const WCHAR Known[] = L"Windows.Foundation.PropertyValue", Missing[] = L"LiberNT.Test.NoSuchClass";
    HSTRING Name;

    ok(RoInitialize(RO_INIT_MULTITHREADED) == S_OK, "RoInitialize failed\n");
    ok(WindowsCreateString(Known, ARRAYSIZE(Known) - 1, &Name) == S_OK, "no string\n");
    ok_no_leak(GetFactory, Name);
    WindowsDeleteString(Name);
    ok(WindowsCreateString(Missing, ARRAYSIZE(Missing) - 1, &Name) == S_OK, "no string\n");
    ok_no_leak(GetMissingFactory, Name);
    WindowsDeleteString(Name);
    RoUninitialize();
}
