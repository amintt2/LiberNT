/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     IVirtualDesktopManager as browsers use it
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <apitest.h>

#define COBJMACROS
#include <objbase.h>
#include <shobjidl.h>

static void
TestWindow(IVirtualDesktopManager *Manager, HWND Window)
{
    static const GUID Other = { 0x12345678, 0x1234, 0x1234, { 1, 2, 3, 4, 5, 6, 7, 8 } };
    GUID Desktop = Other, Again = Other;
    BOOL Current = 0xdead;
    HRESULT hr;
    int i;
    MSG Msg;

    /* The shell of Windows needs a moment to see a new window */
    for (i = 0; i < 50; i++)
    {
        while (PeekMessageW(&Msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessageW(&Msg);
        hr = IVirtualDesktopManager_GetWindowDesktopId(Manager, Window, &Desktop);
        if (hr == S_OK && !IsEqualGUID(&Desktop, &GUID_NULL))
            break;
        Sleep(100);
    }
    ok(hr == S_OK, "GetWindowDesktopId returned %#lx\n", hr);
    ok(!IsEqualGUID(&Desktop, &GUID_NULL) && !IsEqualGUID(&Desktop, &Other), "no desktop\n");
    hr = IVirtualDesktopManager_GetWindowDesktopId(Manager, Window, &Again);
    ok(hr == S_OK && IsEqualGUID(&Desktop, &Again), "another desktop: %#lx\n", hr);

    hr = IVirtualDesktopManager_IsWindowOnCurrentVirtualDesktop(Manager, Window, &Current);
    ok(hr == S_OK && Current == TRUE, "IsWindowOnCurrentVirtualDesktop returned %#lx, %d\n", hr, Current);

    hr = IVirtualDesktopManager_MoveWindowToDesktop(Manager, Window, &Desktop);
    ok(hr == S_OK, "MoveWindowToDesktop returned %#lx\n", hr);
    hr = IVirtualDesktopManager_MoveWindowToDesktop(Manager, Window, &Other);
    ok(FAILED(hr), "MoveWindowToDesktop returned %#lx for a desktop that does not exist\n", hr);
    trace("unknown desktop: %#lx\n", hr);
}

START_TEST(VirtualDesktopManager)
{
    IVirtualDesktopManager *Manager = NULL;
    BOOL Current = 0xdead;
    HWND Window;
    GUID Desktop;
    HRESULT hr;

    hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    ok(SUCCEEDED(hr), "CoInitializeEx returned %#lx\n", hr);
    if (FAILED(hr))
        return;
    hr = CoCreateInstance(&CLSID_VirtualDesktopManager, NULL, CLSCTX_ALL, &IID_IVirtualDesktopManager, (void **)&Manager);
    ok(hr == S_OK && Manager, "CoCreateInstance returned %#lx, %p\n", hr, Manager);
    if (!Manager)
    {
        CoUninitialize();
        return;
    }

    Window = CreateWindowExW(0, L"Static", L"VirtualDesktopManager", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 200, 200, NULL, NULL, NULL, NULL);
    ok(Window != NULL, "CreateWindowExW failed: %lu\n", GetLastError());
    if (Window)
    {
        TestWindow(Manager, Window);
        DestroyWindow(Window);
        hr = IVirtualDesktopManager_IsWindowOnCurrentVirtualDesktop(Manager, Window, &Current);
        ok(FAILED(hr), "IsWindowOnCurrentVirtualDesktop returned %#lx, %d for a destroyed window\n", hr, Current);
        trace("destroyed window: %#lx\n", hr);
        hr = IVirtualDesktopManager_GetWindowDesktopId(Manager, Window, &Desktop);
        ok(FAILED(hr), "GetWindowDesktopId returned %#lx for a destroyed window\n", hr);
    }

    /* A window of somebody else */
    Window = FindWindowW(L"Shell_TrayWnd", NULL);
    if (Window && is_reactos())
    {
        hr = IVirtualDesktopManager_GetWindowDesktopId(Manager, Window, &Desktop);
        ok(hr == S_OK, "GetWindowDesktopId returned %#lx for the taskbar\n", hr);
        hr = IVirtualDesktopManager_MoveWindowToDesktop(Manager, Window, &Desktop);
        ok(hr == E_ACCESSDENIED, "MoveWindowToDesktop returned %#lx for the taskbar\n", hr);
    }
    IVirtualDesktopManager_Release(Manager);
    CoUninitialize();
}
