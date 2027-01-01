/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Physical monitors and monitor configuration
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <wine/test.h>
#include <windows.h>
#include <d3d9.h>
#include <physicalmonitorenumerationapi.h>
#include <lowlevelmonitorconfigurationapi.h>
#include <highlevelmonitorconfigurationapi.h>

#define FACILITY_GRAPHICS_ERROR(Error) (((Error) & 0xffff0000) == 0xc0260000)

static HRESULT (WINAPI *pOPMGetVideoOutputForTarget)(LUID *, ULONG, int, IUnknown **);
static HRESULT (WINAPI *pOPMGetVideoOutputsFromHMONITOR)(HMONITOR, int, ULONG *, IUnknown ***);

static void TestCommands(HANDLE Monitor, BOOL Valid)
{
    DWORD Minimum = 0, Current = 0, Maximum = 0, Length = 0, Error;
    MC_VCP_CODE_TYPE Type;
    BOOL Ret;

    SetLastError(0xdeadbeef);
    Ret = GetVCPFeatureAndVCPFeatureReply(Monitor, 0x10, &Type, &Current, &Maximum);
    Error = GetLastError();
    if (Valid && Ret)
        ok(Current <= Maximum, "luminance %lu of %lu\n", Current, Maximum);
    else
        ok(!Ret && FACILITY_GRAPHICS_ERROR(Error), "GetVCPFeatureAndVCPFeatureReply: %d, error %#lx\n", Ret, Error);

    SetLastError(0xdeadbeef);
    Ret = GetMonitorBrightness(Monitor, &Minimum, &Current, &Maximum);
    Error = GetLastError();
    if (Valid && Ret)
        ok(Minimum <= Current && Current <= Maximum, "brightness %lu, %lu, %lu\n", Minimum, Current, Maximum);
    else
        ok(!Ret && FACILITY_GRAPHICS_ERROR(Error), "GetMonitorBrightness: %d, error %#lx\n", Ret, Error);

    SetLastError(0xdeadbeef);
    Ret = GetCapabilitiesStringLength(Monitor, &Length);
    Error = GetLastError();
    if (Valid && Ret)
        ok(Length > 1, "length %lu\n", Length);
    else
        ok(!Ret && FACILITY_GRAPHICS_ERROR(Error), "GetCapabilitiesStringLength: %d, error %#lx\n", Ret, Error);
}

static void TestMonitor(HMONITOR Monitor)
{
    PHYSICAL_MONITOR *Array;
    WCHAR Description[PHYSICAL_MONITOR_DESCRIPTION_SIZE];
    DWORD Count = 0, Index;
    BOOL Ret;

    Ret = GetNumberOfPhysicalMonitorsFromHMONITOR(Monitor, &Count);
    ok(Ret, "GetNumberOfPhysicalMonitorsFromHMONITOR failed with %#lx\n", GetLastError());
    ok(Count >= 1, "no physical monitor\n");
    if (!Ret || !Count)
        return;

    Array = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Count * sizeof(*Array));
    ok(!GetPhysicalMonitorsFromHMONITOR(Monitor, 0, Array), "an empty array was accepted\n");
    Ret = GetPhysicalMonitorsFromHMONITOR(Monitor, Count, Array);
    ok(Ret, "GetPhysicalMonitorsFromHMONITOR failed with %#lx\n", GetLastError());
    if (Ret)
    {
        for (Index = 0; Index < Count; Index++)
        {
            memcpy(Description, Array[Index].szPhysicalMonitorDescription, sizeof(Description));
            ok(Description[0], "monitor %lu has no description\n", Index);
            trace("monitor %lu: %s\n", Index, wine_dbgstr_w(Description));
            TestCommands(Array[Index].hPhysicalMonitor, TRUE);
        }
        ok(DestroyPhysicalMonitors(Count, Array), "DestroyPhysicalMonitors failed with %#lx\n", GetLastError());
        SetLastError(0xdeadbeef);
        ok(!DestroyPhysicalMonitor(Array[0].hPhysicalMonitor), "a monitor was destroyed twice\n");
        ok(FACILITY_GRAPHICS_ERROR(GetLastError()), "error %#lx\n", GetLastError());
        TestCommands(Array[0].hPhysicalMonitor, FALSE);
    }
    HeapFree(GetProcessHeap(), 0, Array);
}

static void TestDevice(HMONITOR Monitor)
{
    D3DPRESENT_PARAMETERS Params = { 0 };
    DWORD Count = 0, Expected = 0;
    PHYSICAL_MONITOR Physical[8];
    IDirect3DDevice9 *Device;
    IDirect3D9 *D3D;
    HWND Window;
    HRESULT hr;

    D3D = Direct3DCreate9(D3D_SDK_VERSION);
    if (!D3D)
    {
        skip("no Direct3D 9\n");
        return;
    }
    Window = CreateWindowExW(0, L"static", L"dxva2", WS_OVERLAPPEDWINDOW, 0, 0, 640, 480, NULL, NULL, NULL, NULL);
    Params.Windowed = TRUE;
    Params.hDeviceWindow = Window;
    Params.SwapEffect = D3DSWAPEFFECT_DISCARD;
    hr = IDirect3D9_CreateDevice(D3D, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, Window, D3DCREATE_SOFTWARE_VERTEXPROCESSING,
                                 &Params, &Device);
    if (FAILED(hr))
    {
        skip("no Direct3D 9 device: %#lx\n", hr);
    }
    else
    {
        GetNumberOfPhysicalMonitorsFromHMONITOR(IDirect3D9_GetAdapterMonitor(D3D, D3DADAPTER_DEFAULT), &Expected);
        hr = GetNumberOfPhysicalMonitorsFromIDirect3DDevice9(Device, &Count);
        ok(hr == S_OK && Count == Expected && Count, "count: %#lx, %lu, expected %lu\n", hr, Count, Expected);
        if (hr == S_OK && Count && Count <= ARRAY_SIZE(Physical))
        {
            hr = GetPhysicalMonitorsFromIDirect3DDevice9(Device, Count, Physical);
            ok(hr == S_OK, "GetPhysicalMonitorsFromIDirect3DDevice9: %#lx\n", hr);
            if (hr == S_OK)
                ok(DestroyPhysicalMonitors(Count, Physical), "DestroyPhysicalMonitors failed\n");
        }
        IDirect3DDevice9_Release(Device);
    }
    DestroyWindow(Window);
    IDirect3D9_Release(D3D);
}

static void TestProtection(HMONITOR Monitor)
{
    IUnknown **Outputs = NULL, *Output = NULL;
    LUID Luid = { 0x7ffffff0, 0x7ffffff0 };
    ULONG Count = 0, Index;
    HRESULT hr;

    pOPMGetVideoOutputsFromHMONITOR = (void *)GetProcAddress(GetModuleHandleW(L"dxva2.dll"), "OPMGetVideoOutputsFromHMONITOR");
    pOPMGetVideoOutputForTarget = (void *)GetProcAddress(GetModuleHandleW(L"dxva2.dll"), "OPMGetVideoOutputForTarget");

    hr = pOPMGetVideoOutputsFromHMONITOR(Monitor, 1, &Count, &Outputs);
    trace("OPMGetVideoOutputsFromHMONITOR: %#lx, %lu outputs\n", hr, Count);
    ok(hr == S_OK || FACILITY_GRAPHICS_ERROR(hr), "OPMGetVideoOutputsFromHMONITOR: %#lx\n", hr);
    if (hr == S_OK)
    {
        for (Index = 0; Index < Count; Index++)
            IUnknown_Release(Outputs[Index]);
        CoTaskMemFree(Outputs);
    }

    ok(pOPMGetVideoOutputForTarget != NULL, "OPMGetVideoOutputForTarget is missing\n");
    if (pOPMGetVideoOutputForTarget)
    {
        hr = pOPMGetVideoOutputForTarget(&Luid, 0, 1, &Output);
        ok(FAILED(hr) && hr != E_NOTIMPL, "output of a missing adapter: %#lx\n", hr);
    }
}

START_TEST(physicalmonitor)
{
    static const POINT Origin;
    HMONITOR Monitor = MonitorFromPoint(Origin, MONITOR_DEFAULTTOPRIMARY);
    DWORD Count;

    ok(!GetNumberOfPhysicalMonitorsFromHMONITOR((HMONITOR)(ULONG_PTR)0xdead0, &Count), "an invalid monitor was accepted\n");
    TestMonitor(Monitor);
    TestDevice(Monitor);
    TestProtection(Monitor);
}
