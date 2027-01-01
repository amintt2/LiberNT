/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests the FrameworkInputPane class while no touch keyboard is shown
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>

#define COBJMACROS
#include <windows.h>
#include <shobjidl.h>
#include <twinapi/inputpane.h>

typedef struct HANDLER
{
    IFrameworkInputPaneHandler IFrameworkInputPaneHandler_iface;
    LONG ref;
    LONG calls;
    struct HANDLER *nested;
    IFrameworkInputPane *pane;
    HWND hwnd;
    DWORD nested_cookie;
} HANDLER;

static HANDLER *impl_from_handler(IFrameworkInputPaneHandler *iface)
{
    return CONTAINING_RECORD(iface, HANDLER, IFrameworkInputPaneHandler_iface);
}

static HRESULT WINAPI handler_QueryInterface(IFrameworkInputPaneHandler *iface, REFIID riid, void **ppv)
{
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IFrameworkInputPaneHandler))
    {
        *ppv = iface;
        IFrameworkInputPaneHandler_AddRef(iface);
        return S_OK;
    }
    *ppv = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI handler_AddRef(IFrameworkInputPaneHandler *iface)
{
    HANDLER *handler = impl_from_handler(iface), *nested = handler->nested;
    ULONG ref = InterlockedIncrement(&handler->ref);

    if (nested)
    {
        handler->nested = NULL;
        ok_hex(IFrameworkInputPane_AdviseWithHWND(handler->pane, handler->hwnd, &nested->IFrameworkInputPaneHandler_iface,
                                                  &handler->nested_cookie), S_OK);
    }
    return ref;
}

static ULONG WINAPI handler_Release(IFrameworkInputPaneHandler *iface)
{
    return InterlockedDecrement(&impl_from_handler(iface)->ref);
}

static HRESULT WINAPI handler_Showing(IFrameworkInputPaneHandler *iface, RECT *location, BOOL ensure)
{
    InterlockedIncrement(&impl_from_handler(iface)->calls);
    return S_OK;
}

static HRESULT WINAPI handler_Hiding(IFrameworkInputPaneHandler *iface, BOOL ensure)
{
    InterlockedIncrement(&impl_from_handler(iface)->calls);
    return S_OK;
}

static IFrameworkInputPaneHandlerVtbl handler_vtbl =
{
    handler_QueryInterface,
    handler_AddRef,
    handler_Release,
    handler_Showing,
    handler_Hiding,
};

static void test_registration(REGSAM view)
{
    static const WCHAR key_name[] =
        L"SOFTWARE\\Classes\\CLSID\\{D5120AA3-46BA-44C5-822D-CA8092C1FC72}\\InprocServer32";
    WCHAR value[MAX_PATH];
    DWORD size = sizeof(value);
    LONG error;
    PCWSTR name;
    HKEY key;

    error = RegOpenKeyExW(HKEY_LOCAL_MACHINE, key_name, 0, KEY_READ | view, &key);
    ok(error == ERROR_SUCCESS, "View %#lx: the class is not registered: %ld\n", view, error);
    if (error)
        return;
    error = RegGetValueW(key, NULL, NULL, RRF_RT_REG_SZ, NULL, value, &size);
    ok(error == ERROR_SUCCESS, "View %#lx: no server: %ld\n", view, error);
    if (!error)
    {
        name = wcsrchr(value, L'\\');
        ok(!lstrcmpiW(name ? name + 1 : value, L"twinapi.dll"), "View %#lx: the server is %ls\n", view, value);
    }
    size = sizeof(value);
    error = RegGetValueW(key, NULL, L"ThreadingModel", RRF_RT_REG_SZ, NULL, value, &size);
    ok(error == ERROR_SUCCESS, "View %#lx: no threading model: %ld\n", view, error);
    if (!error)
        ok(!lstrcmpiW(value, L"Apartment"), "View %#lx: threading model %ls\n", view, value);
    RegCloseKey(key);
}

static void test_creation(void)
{
    IFrameworkInputPane *pane;
    IUnknown *unknown, outer;
    IPersist *persist;
    HRESULT hr;

    hr = CoCreateInstance(&CLSID_FrameworkInputPane, NULL, CLSCTX_INPROC_SERVER, &IID_IFrameworkInputPane, (void **)&pane);
    ok_hex(hr, S_OK);
    if (FAILED(hr))
        return;
    hr = IFrameworkInputPane_QueryInterface(pane, &IID_IUnknown, (void **)&unknown);
    ok_hex(hr, S_OK);
    if (SUCCEEDED(hr))
        IUnknown_Release(unknown);
    hr = IFrameworkInputPane_QueryInterface(pane, &IID_IPersist, (void **)&persist);
    ok_hex(hr, E_NOINTERFACE);
    ok(IFrameworkInputPane_Release(pane) == 0, "The object is still referenced\n");

    unknown = (IUnknown *)0xdeadbeef;
    hr = CoCreateInstance(&CLSID_FrameworkInputPane, &outer, CLSCTX_INPROC_SERVER, &IID_IUnknown, (void **)&unknown);
    ok_hex(hr, CLASS_E_NOAGGREGATION);
    ok(unknown == NULL, "Got %p\n", unknown);
}

static void test_advise(HWND hwnd)
{
    HANDLER first = { { &handler_vtbl }, 1 }, second = { { &handler_vtbl }, 1 };
    RECT location = { 1, 2, 3, 4 };
    DWORD cookies[2] = { 0, 0 }, cookie;
    IFrameworkInputPane *pane;
    HRESULT hr;

    hr = CoCreateInstance(&CLSID_FrameworkInputPane, NULL, CLSCTX_INPROC_SERVER, &IID_IFrameworkInputPane, (void **)&pane);
    ok_hex(hr, S_OK);
    if (FAILED(hr))
        return;

    ok_hex(IFrameworkInputPane_Location(pane, &location), S_OK);
    ok(IsRectEmpty(&location), "The hidden pane is at %s\n", wine_dbgstr_rect(&location));

    ok_hex(IFrameworkInputPane_AdviseWithHWND(pane, hwnd, &first.IFrameworkInputPaneHandler_iface, &cookies[0]), S_OK);
    ok_hex(IFrameworkInputPane_AdviseWithHWND(pane, hwnd, &second.IFrameworkInputPaneHandler_iface, &cookies[1]), S_OK);
    ok(cookies[0] && cookies[1] && cookies[0] != cookies[1], "Cookies %lu and %lu\n", cookies[0], cookies[1]);
    ok(first.ref > 1, "The first handler is not referenced\n");
    ok(second.ref > 1, "The second handler is not referenced\n");

    ok_hex(IFrameworkInputPane_Unadvise(pane, cookies[0]), S_OK);
    ok_int(first.ref, 1);
    ok(second.ref > 1, "The second handler is not referenced\n");
    hr = IFrameworkInputPane_Unadvise(pane, cookies[0]);
    ok(FAILED(hr), "A cookie was accepted twice: %#lx\n", hr);
    trace("Unadvise with a used cookie: %#lx\n", hr);

    cookie = 0xdeadbeef;
    hr = IFrameworkInputPane_Advise(pane, (IUnknown *)pane, &first.IFrameworkInputPaneHandler_iface, &cookie);
    ok(FAILED(hr), "An object without ICoreWindow was accepted: %#lx\n", hr);
    trace("Advise without ICoreWindow: %#lx, cookie %#lx\n", hr, cookie);
    ok_int(first.ref, 1);
    hr = IFrameworkInputPane_AdviseWithHWND(pane, hwnd, NULL, &cookie);
    ok(FAILED(hr), "A missing handler was accepted: %#lx\n", hr);

    IFrameworkInputPane_Release(pane);
    ok_int(second.ref, 1);
    ok_int(first.calls + second.calls, 0);
}

static void test_reentrant_advise(HWND hwnd)
{
    HANDLER inner = { { &handler_vtbl }, 1 }, outer = { { &handler_vtbl }, 1 };
    IFrameworkInputPane *pane;
    DWORD cookie = 0;
    HRESULT hr;

    hr = CoCreateInstance(&CLSID_FrameworkInputPane, NULL, CLSCTX_INPROC_SERVER, &IID_IFrameworkInputPane, (void **)&pane);
    ok_hex(hr, S_OK);
    if (FAILED(hr))
        return;
    outer.nested = &inner;
    outer.pane = pane;
    outer.hwnd = hwnd;
    ok_hex(IFrameworkInputPane_AdviseWithHWND(pane, hwnd, &outer.IFrameworkInputPaneHandler_iface, &cookie), S_OK);
    ok(outer.nested == NULL, "The handler was not referenced\n");
    ok(cookie && outer.nested_cookie && cookie != outer.nested_cookie, "Cookies %lu and %lu\n",
       cookie, outer.nested_cookie);
    ok(outer.ref > 1, "The outer handler is not referenced\n");
    ok(inner.ref > 1, "The inner handler is not referenced\n");

    ok_hex(IFrameworkInputPane_Unadvise(pane, cookie), S_OK);
    ok_int(outer.ref, 1);
    ok(inner.ref > 1, "The inner handler is not referenced\n");
    ok_hex(IFrameworkInputPane_Unadvise(pane, outer.nested_cookie), S_OK);
    ok_int(outer.ref, 1);
    ok_int(inner.ref, 1);
    ok(IFrameworkInputPane_Release(pane) == 0, "The object is still referenced\n");
    ok_int(outer.ref, 1);
    ok_int(inner.ref, 1);
}

static void test_cookies(void)
{
    INPUT_PANE_CLIENT clients[] =
    {
        { &clients[1], NULL, 2 },
        { &clients[2], NULL, 0xffffffff },
        { NULL, NULL, 1 },
    };
    DWORD last = 0;

    ok_hex(AllocateCookie(NULL, &last), 1);
    ok_hex(AllocateCookie(NULL, &last), 2);
    last = 0xfffffffe;
    ok_hex(AllocateCookie(NULL, &last), 0xffffffff);
    ok_hex(AllocateCookie(NULL, &last), 1);
    last = 0xfffffffe;
    ok_hex(AllocateCookie(clients, &last), 3);
    ok_hex(last, 3);
    ok_hex(AllocateCookie(clients, &last), 4);
}

static void test_unload(void)
{
    HRESULT (WINAPI *get_class)(REFCLSID, REFIID, void **);
    HRESULT (WINAPI *can_unload)(void);
    IFrameworkInputPane *pane;
    IClassFactory *factory;
    HMODULE module;
    HRESULT hr;

    module = LoadLibraryW(L"twinapi.dll");
    ok(module != NULL, "Cannot load twinapi.dll: %lu\n", GetLastError());
    if (!module)
        return;
    get_class = (void *)GetProcAddress(module, "DllGetClassObject");
    can_unload = (void *)GetProcAddress(module, "DllCanUnloadNow");
    ok(get_class && can_unload, "An export is missing\n");
    if (!get_class || !can_unload)
    {
        FreeLibrary(module);
        return;
    }
    ok_hex(can_unload(), S_OK);
    hr = get_class(&CLSID_FrameworkInputPane, &IID_IClassFactory, (void **)&factory);
    ok_hex(hr, S_OK);
    if (SUCCEEDED(hr))
    {
        ok_hex(can_unload(), S_FALSE);
        hr = IClassFactory_CreateInstance(factory, NULL, &IID_IFrameworkInputPane, (void **)&pane);
        ok_hex(hr, S_OK);
        ok_hex(IClassFactory_LockServer(factory, TRUE), S_OK);
        IClassFactory_Release(factory);
        ok_hex(can_unload(), S_FALSE);
        if (SUCCEEDED(hr))
        {
            IFrameworkInputPane_Release(pane);
            ok_hex(can_unload(), S_FALSE);
        }
        hr = get_class(&CLSID_FrameworkInputPane, &IID_IClassFactory, (void **)&factory);
        ok_hex(hr, S_OK);
        if (SUCCEEDED(hr))
        {
            ok_hex(IClassFactory_LockServer(factory, FALSE), S_OK);
            hr = IClassFactory_CreateInstance(factory, NULL, &IID_IFrameworkInputPane, (void **)&pane);
            ok_hex(hr, S_OK);
            IClassFactory_Release(factory);
            if (SUCCEEDED(hr))
            {
                ok_hex(can_unload(), S_FALSE);
                IFrameworkInputPane_Release(pane);
            }
            ok_hex(can_unload(), S_OK);
        }
    }
    FreeLibrary(module);
}

static DWORD WINAPI multithreaded_proc(void *param)
{
    RECT location = { 1, 2, 3, 4 };
    IFrameworkInputPane *pane;
    HRESULT hr;

    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    hr = CoCreateInstance(&CLSID_FrameworkInputPane, NULL, CLSCTX_INPROC_SERVER, &IID_IFrameworkInputPane, (void **)&pane);
    ok_hex(hr, S_OK);
    if (SUCCEEDED(hr))
    {
        HANDLER handler = { { &handler_vtbl }, 1 };
        DWORD cookie = 0;

        ok_hex(IFrameworkInputPane_Location(pane, &location), S_OK);
        ok(IsRectEmpty(&location), "The hidden pane is at %s\n", wine_dbgstr_rect(&location));
        ok_hex(IFrameworkInputPane_AdviseWithHWND(pane, param, &handler.IFrameworkInputPaneHandler_iface, &cookie), S_OK);
        ok(cookie != 0, "No cookie\n");
        ok_hex(IFrameworkInputPane_Unadvise(pane, cookie), S_OK);
        IFrameworkInputPane_Release(pane);
    }
    CoUninitialize();
    return 0;
}

START_TEST(FrameworkInputPane)
{
    HANDLE thread;
    HWND hwnd;

    test_registration(KEY_WOW64_64KEY);
    test_registration(KEY_WOW64_32KEY);
    test_cookies();
    test_unload();

    hwnd = CreateWindowW(L"Static", L"FrameworkInputPane", WS_OVERLAPPEDWINDOW, 0, 0, 200, 100, NULL, NULL, NULL, NULL);
    ok(hwnd != NULL, "CreateWindowW failed: %lu\n", GetLastError());
    ok_hex(CoInitialize(NULL), S_OK);
    test_creation();
    test_advise(hwnd);
    test_reentrant_advise(hwnd);
    CoUninitialize();

    thread = CreateThread(NULL, 0, multithreaded_proc, hwnd, 0, NULL);
    ok(thread != NULL, "CreateThread failed: %lu\n", GetLastError());
    if (thread)
    {
        MSG msg;

        while (MsgWaitForMultipleObjects(1, &thread, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0 + 1)
        {
            while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
                DispatchMessageW(&msg);
        }
        CloseHandle(thread);
    }
    DestroyWindow(hwnd);
}
