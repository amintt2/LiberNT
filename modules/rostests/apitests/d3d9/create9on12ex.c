/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Direct3DCreate9On12Ex gives an extended interface or an error
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <wine/test.h>

typedef struct
{
    BOOL Enable9On12;
    IUnknown *D3D12Device;
    IUnknown *D3D12Queues[2];
    UINT NumQueues;
    UINT NodeMask;
} CREATE_ARGUMENTS;

START_TEST(create9on12ex)
{
    HRESULT (WINAPI *Create)(UINT, CREATE_ARGUMENTS *, UINT, IDirect3D9Ex **);
    CREATE_ARGUMENTS Arguments = { FALSE };
    IDirect3D9Ex *Direct3D;
    IDirect3D9 *Base;
    HRESULT hr;

    Create = (void *)GetProcAddress(GetModuleHandleW(L"d3d9.dll"), "Direct3DCreate9On12Ex");
    ok(Create != NULL, "no Direct3DCreate9On12Ex\n");
    if (!Create)
        return;

    hr = Create(D3D_SDK_VERSION, &Arguments, 1, NULL);
    ok(FAILED(hr), "no place for the result: %#lx\n", hr);

    Direct3D = NULL;
    hr = Create(D3D_SDK_VERSION, &Arguments, 1, &Direct3D);
    ok(hr == S_OK && Direct3D, "Direct3DCreate9On12Ex returned %#lx, %p\n", hr, Direct3D);
    if (FAILED(hr) || !Direct3D)
        return;
    ok(IDirect3D9Ex_GetAdapterCount(Direct3D) > 0, "no adapter\n");
    hr = IDirect3D9Ex_QueryInterface(Direct3D, &IID_IDirect3D9, (void **)&Base);
    ok(hr == S_OK, "QueryInterface returned %#lx\n", hr);
    if (SUCCEEDED(hr))
        IDirect3D9_Release(Base);
    ok(IDirect3D9Ex_Release(Direct3D) == 0, "the object is still referenced\n");
}
