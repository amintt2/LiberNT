/*
 * PROJECT:     LiberNT Immersive Shell API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The virtual desktop of a window, as browsers ask for it
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#define COBJMACROS
#include <windows.h>
#include <shobjidl.h>
#include "virtualdesktop.h"

/*
 * The shell has one desktop and shows it always, so it is the answer for every window. Programs keep the number
 * with a saved window and give it back after a restart, so it is the same at every start.
 */
static const GUID OnlyDesktop = { 0x5c0e3a4b, 0x7d21, 0x4f6e, { 0x9a, 0x53, 0x1e, 0x84, 0xc6, 0xb2, 0x0d, 0x97 } };

static HRESULT
CheckWindow(HWND Window)
{
    return IsWindow(Window) && GetAncestor(Window, GA_ROOT) == Window ? S_OK : TYPE_E_ELEMENTNOTFOUND;
}

/* The object has no state, so there is only one */

static HRESULT WINAPI
Manager_QueryInterface(IVirtualDesktopManager *iface, REFIID riid, void **ppv)
{
    if (!ppv)
        return E_POINTER;
    if (!IsEqualIID(riid, &IID_IUnknown) && !IsEqualIID(riid, &IID_IVirtualDesktopManager))
    {
        *ppv = NULL;
        return E_NOINTERFACE;
    }
    *ppv = iface;
    IVirtualDesktopManager_AddRef(iface);
    return S_OK;
}

static ULONG WINAPI
Manager_AddRef(IVirtualDesktopManager *iface)
{
    InterlockedIncrement(&g_ModuleRefs);
    return 2;
}

static ULONG WINAPI
Manager_Release(IVirtualDesktopManager *iface)
{
    InterlockedDecrement(&g_ModuleRefs);
    return 1;
}

static HRESULT WINAPI
Manager_IsWindowOnCurrentVirtualDesktop(IVirtualDesktopManager *iface, HWND Window, BOOL *Current)
{
    HRESULT hr = CheckWindow(Window);

    if (!Current)
        return E_POINTER;
    *Current = SUCCEEDED(hr);
    return hr;
}

static HRESULT WINAPI
Manager_GetWindowDesktopId(IVirtualDesktopManager *iface, HWND Window, GUID *Desktop)
{
    HRESULT hr = CheckWindow(Window);

    if (!Desktop)
        return E_POINTER;
    *Desktop = SUCCEEDED(hr) ? OnlyDesktop : GUID_NULL;
    return hr;
}

static HRESULT WINAPI
Manager_MoveWindowToDesktop(IVirtualDesktopManager *iface, HWND Window, REFGUID Desktop)
{
    HRESULT hr = CheckWindow(Window);
    DWORD Process = 0;

    if (!Desktop)
        return E_POINTER;
    if (FAILED(hr))
        return hr;
    /* A program moves only its own windows */
    GetWindowThreadProcessId(Window, &Process);
    if (Process != GetCurrentProcessId())
        return E_ACCESSDENIED;
    return IsEqualGUID(Desktop, &OnlyDesktop) ? S_OK : TYPE_E_ELEMENTNOTFOUND;
}

static IVirtualDesktopManagerVtbl ManagerVtbl =
{
    Manager_QueryInterface,
    Manager_AddRef,
    Manager_Release,
    Manager_IsWindowOnCurrentVirtualDesktop,
    Manager_GetWindowDesktopId,
    Manager_MoveWindowToDesktop,
};

static IVirtualDesktopManager g_Manager = { &ManagerVtbl };

static HRESULT WINAPI
Factory_QueryInterface(IClassFactory *iface, REFIID riid, void **ppv)
{
    if (!ppv)
        return E_POINTER;
    if (!IsEqualIID(riid, &IID_IUnknown) && !IsEqualIID(riid, &IID_IClassFactory))
    {
        *ppv = NULL;
        return E_NOINTERFACE;
    }
    *ppv = iface;
    IClassFactory_AddRef(iface);
    return S_OK;
}

static ULONG WINAPI
Factory_AddRef(IClassFactory *iface)
{
    InterlockedIncrement(&g_ModuleRefs);
    return 2;
}

static ULONG WINAPI
Factory_Release(IClassFactory *iface)
{
    InterlockedDecrement(&g_ModuleRefs);
    return 1;
}

static HRESULT WINAPI
Factory_CreateInstance(IClassFactory *iface, IUnknown *pUnkOuter, REFIID riid, void **ppv)
{
    if (!ppv)
        return E_POINTER;
    *ppv = NULL;
    if (pUnkOuter)
        return CLASS_E_NOAGGREGATION;
    return IVirtualDesktopManager_QueryInterface(&g_Manager, riid, ppv);
}

static HRESULT WINAPI
Factory_LockServer(IClassFactory *iface, BOOL fLock)
{
    if (fLock)
        InterlockedIncrement(&g_ModuleRefs);
    else
        InterlockedDecrement(&g_ModuleRefs);
    return S_OK;
}

static IClassFactoryVtbl FactoryVtbl =
{
    Factory_QueryInterface,
    Factory_AddRef,
    Factory_Release,
    Factory_CreateInstance,
    Factory_LockServer,
};

static IClassFactory g_Factory = { &FactoryVtbl };

HRESULT
VirtualDesktopFactory_QueryInterface(REFIID riid, void **ppv)
{
    return IClassFactory_QueryInterface(&g_Factory, riid, ppv);
}
