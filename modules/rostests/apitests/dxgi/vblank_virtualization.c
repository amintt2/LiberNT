/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     DXGIDisableVBlankVirtualization can be called
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>

START_TEST(vblank_virtualization)
{
    HRESULT (WINAPI *pDisable)(void);
    HMODULE Module = LoadLibraryW(L"dxgi.dll");
    HRESULT hr;

    ok(Module != NULL, "dxgi.dll failed to load, error %lu\n", GetLastError());
    if (!Module)
        return;
    pDisable = (void *)GetProcAddress(Module, "DXGIDisableVBlankVirtualization");
    ok(pDisable != NULL, "DXGIDisableVBlankVirtualization is missing\n");
    if (pDisable)
    {
        hr = pDisable();
        ok(hr == S_OK, "DXGIDisableVBlankVirtualization returned %#lx\n", hr);
    }
    FreeLibrary(Module);
}
