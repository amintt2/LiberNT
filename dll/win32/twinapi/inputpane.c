/*
 * PROJECT:     LiberNT Immersive Shell API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Input pane notifications for application frameworks
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdlib.h>

#define COBJMACROS
#include <windows.h>
#include <shobjidl.h>
#include <initguid.h>
#include "inputpane.h"
#include "virtualdesktop.h"

DEFINE_GUID(IID_ICoreWindow, 0x79b9d5f2, 0x879e, 0x4b89, 0xb7, 0x98, 0x79, 0xe4, 0x75, 0x98, 0x03, 0x0c);

typedef struct _INPUT_PANE
{
    IFrameworkInputPane IFrameworkInputPane_iface;
    LONG RefCount;
    DWORD LastCookie;
    INPUT_PANE_CLIENT *Clients;
} INPUT_PANE;

LONG g_ModuleRefs;

static INPUT_PANE *
InputPaneFromInterface(IFrameworkInputPane *iface)
{
    return CONTAINING_RECORD(iface, INPUT_PANE, IFrameworkInputPane_iface);
}

static VOID
FreeClient(INPUT_PANE_CLIENT *Client)
{
    IFrameworkInputPaneHandler_Release(Client->Handler);
    free(Client);
}

static HRESULT WINAPI
InputPane_QueryInterface(IFrameworkInputPane *iface, REFIID riid, void **ppv)
{
    if (!ppv)
        return E_POINTER;
    if (!IsEqualIID(riid, &IID_IUnknown) && !IsEqualIID(riid, &IID_IFrameworkInputPane))
    {
        *ppv = NULL;
        return E_NOINTERFACE;
    }
    *ppv = iface;
    IFrameworkInputPane_AddRef(iface);
    return S_OK;
}

static ULONG WINAPI
InputPane_AddRef(IFrameworkInputPane *iface)
{
    return InterlockedIncrement(&InputPaneFromInterface(iface)->RefCount);
}

static ULONG WINAPI
InputPane_Release(IFrameworkInputPane *iface)
{
    INPUT_PANE *Pane = InputPaneFromInterface(iface);
    ULONG RefCount = InterlockedDecrement(&Pane->RefCount);

    if (!RefCount)
    {
        while (Pane->Clients)
        {
            INPUT_PANE_CLIENT *Client = Pane->Clients;

            Pane->Clients = Client->Next;
            FreeClient(Client);
        }
        free(Pane);
        InterlockedDecrement(&g_ModuleRefs);
    }
    return RefCount;
}

static HRESULT
AddClient(INPUT_PANE *Pane, IFrameworkInputPaneHandler *Handler, DWORD *Cookie)
{
    INPUT_PANE_CLIENT *Client = malloc(sizeof(*Client));

    if (!Client)
        return E_OUTOFMEMORY;
    IFrameworkInputPaneHandler_AddRef(Handler);
    Client->Handler = Handler;
    Client->Cookie = AllocateCookie(Pane->Clients, &Pane->LastCookie);
    Client->Next = Pane->Clients;
    Pane->Clients = Client;
    *Cookie = Client->Cookie;
    /* TODO: call Showing and Hiding once LiberNT has a touch keyboard */
    return S_OK;
}

static HRESULT WINAPI
InputPane_Advise(IFrameworkInputPane *iface, IUnknown *pWindow, IFrameworkInputPaneHandler *pHandler, DWORD *pdwCookie)
{
    IUnknown *CoreWindow;
    HRESULT hr;

    if (!pdwCookie)
        return E_INVALIDARG;
    *pdwCookie = 0;
    if (!pWindow || !pHandler)
        return E_INVALIDARG;
    hr = IUnknown_QueryInterface(pWindow, &IID_ICoreWindow, (void **)&CoreWindow);
    if (FAILED(hr))
        return hr;
    IUnknown_Release(CoreWindow);
    return AddClient(InputPaneFromInterface(iface), pHandler, pdwCookie);
}

static HRESULT WINAPI
InputPane_AdviseWithHWND(IFrameworkInputPane *iface, HWND hwnd, IFrameworkInputPaneHandler *pHandler, DWORD *pdwCookie)
{
    if (!pdwCookie)
        return E_INVALIDARG;
    *pdwCookie = 0;
    if (!pHandler)
        return E_INVALIDARG;
    if (!IsWindow(hwnd))
        return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
    return AddClient(InputPaneFromInterface(iface), pHandler, pdwCookie);
}

static HRESULT WINAPI
InputPane_Unadvise(IFrameworkInputPane *iface, DWORD dwCookie)
{
    INPUT_PANE_CLIENT **Link, *Client;

    for (Link = &InputPaneFromInterface(iface)->Clients; (Client = *Link); Link = &Client->Next)
    {
        if (Client->Cookie == dwCookie)
        {
            *Link = Client->Next;
            FreeClient(Client);
            return S_OK;
        }
    }
    return E_INVALIDARG;
}

static HRESULT WINAPI
InputPane_Location(IFrameworkInputPane *iface, RECT *prcInputPaneScreenLocation)
{
    if (!prcInputPaneScreenLocation)
        return E_INVALIDARG;
    SetRectEmpty(prcInputPaneScreenLocation);
    return S_OK;
}

static IFrameworkInputPaneVtbl InputPaneVtbl =
{
    InputPane_QueryInterface,
    InputPane_AddRef,
    InputPane_Release,
    InputPane_Advise,
    InputPane_AdviseWithHWND,
    InputPane_Unadvise,
    InputPane_Location,
};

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
    INPUT_PANE *Pane;
    HRESULT hr;

    if (!ppv)
        return E_POINTER;
    *ppv = NULL;
    if (pUnkOuter)
        return CLASS_E_NOAGGREGATION;
    Pane = calloc(1, sizeof(*Pane));
    if (!Pane)
        return E_OUTOFMEMORY;
    InterlockedIncrement(&g_ModuleRefs);
    Pane->IFrameworkInputPane_iface.lpVtbl = &InputPaneVtbl;
    Pane->RefCount = 1;
    hr = IFrameworkInputPane_QueryInterface(&Pane->IFrameworkInputPane_iface, riid, ppv);
    IFrameworkInputPane_Release(&Pane->IFrameworkInputPane_iface);
    return hr;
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

HRESULT WINAPI
DllGetClassObject(REFCLSID rclsid, REFIID riid, void **ppv)
{
    if (!ppv)
        return E_POINTER;
    *ppv = NULL;
    if (IsEqualCLSID(rclsid, &CLSID_VirtualDesktopManager))
        return VirtualDesktopFactory_QueryInterface(riid, ppv);
    if (!IsEqualCLSID(rclsid, &CLSID_FrameworkInputPane))
        return CLASS_E_CLASSNOTAVAILABLE;
    return IClassFactory_QueryInterface(&g_Factory, riid, ppv);
}

HRESULT WINAPI
DllCanUnloadNow(VOID)
{
    return ReadAcquire(&g_ModuleRefs) ? S_FALSE : S_OK;
}
