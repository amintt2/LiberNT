/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test URLOpenPullStream and the lifetime of its callback
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <winuser.h>
#include <urlmon.h>

static HRESULT (WINAPI *pURLOpenPullStreamA)(LPUNKNOWN, LPCSTR, DWORD, LPBINDSTATUSCALLBACK);

static const char Expected[] = "pull stream contents";
static char Received[64];
static ULONG ReceivedSize;
static LONG References;
static BOOL Stopped;
static HRESULT StopResult;

static HRESULT STDMETHODCALLTYPE Callback_QueryInterface(IBindStatusCallback *This, REFIID Id, void **Object)
{
    if (IsEqualGUID(Id, &IID_IUnknown) || IsEqualGUID(Id, &IID_IBindStatusCallback))
    {
        InterlockedIncrement(&References);
        *Object = This;
        return S_OK;
    }
    *Object = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE Callback_AddRef(IBindStatusCallback *This)
{
    return InterlockedIncrement(&References);
}

static ULONG STDMETHODCALLTYPE Callback_Release(IBindStatusCallback *This)
{
    return InterlockedDecrement(&References);
}

static HRESULT STDMETHODCALLTYPE Callback_OnStartBinding(IBindStatusCallback *This, DWORD Reserved, IBinding *Binding)
{
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Callback_GetPriority(IBindStatusCallback *This, LONG *Priority)
{
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE Callback_OnLowResource(IBindStatusCallback *This, DWORD Reserved)
{
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Callback_OnProgress(IBindStatusCallback *This, ULONG Progress, ULONG Max, ULONG Code, LPCWSTR Text)
{
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Callback_OnStopBinding(IBindStatusCallback *This, HRESULT Result, LPCWSTR Error)
{
    Stopped = TRUE;
    StopResult = Result;
    PostQuitMessage(0);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Callback_GetBindInfo(IBindStatusCallback *This, DWORD *Flags, BINDINFO *Info)
{
    DWORD Size = Info->cbSize;

    ZeroMemory(Info, Size);
    Info->cbSize = Size;
    *Flags = 0;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Callback_OnDataAvailable(IBindStatusCallback *This, DWORD Flags, DWORD Size,
                                                          FORMATETC *Format, STGMEDIUM *Medium)
{
    ULONG Read;
    HRESULT hr;

    ok(Medium->tymed == TYMED_ISTREAM, "tymed %lu\n", Medium->tymed);
    do
    {
        Read = 0;
        hr = IStream_Read(Medium->pstm, Received + ReceivedSize, sizeof(Received) - ReceivedSize, &Read);
        ReceivedSize += Read;
    } while (hr == S_OK && Read && ReceivedSize < sizeof(Received));
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Callback_OnObjectAvailable(IBindStatusCallback *This, REFIID Id, IUnknown *Object)
{
    return S_OK;
}

static IBindStatusCallbackVtbl CallbackVtbl =
{
    Callback_QueryInterface, Callback_AddRef, Callback_Release, Callback_OnStartBinding, Callback_GetPriority,
    Callback_OnLowResource, Callback_OnProgress, Callback_OnStopBinding, Callback_GetBindInfo,
    Callback_OnDataAvailable, Callback_OnObjectAvailable
};

static IBindStatusCallback Callback = { &CallbackVtbl };

static void RunDownload(PCWSTR Url, BOOL Ansi)
{
    UINT_PTR Timer;
    char UrlA[MAX_PATH + 16];
    HRESULT hr;
    MSG Msg;

    ZeroMemory(Received, sizeof(Received));
    ReceivedSize = 0;
    References = 1;
    Stopped = FALSE;

    if (Ansi)
    {
        WideCharToMultiByte(CP_ACP, 0, Url, -1, UrlA, sizeof(UrlA), NULL, NULL);
        hr = pURLOpenPullStreamA(NULL, UrlA, 0, &Callback);
    }
    else
    {
        hr = URLOpenPullStreamW(NULL, Url, 0, &Callback);
    }
    ok(hr == S_OK, "hr %08lx\n", hr);
    if (hr != S_OK)
        return;

    Timer = SetTimer(NULL, 0, 30000, NULL);
    while (GetMessageW(&Msg, NULL, 0, 0) > 0)
    {
        if (Msg.message == WM_TIMER && Msg.wParam == Timer)
            break;
        DispatchMessageW(&Msg);
    }
    KillTimer(NULL, Timer);
    while (PeekMessageW(&Msg, NULL, 0, 0, PM_REMOVE))
        DispatchMessageW(&Msg);

    ok(Stopped && StopResult == S_OK, "stopped %d, result %08lx\n", Stopped, StopResult);
    ok(ReceivedSize == sizeof(Expected) - 1 && !memcmp(Received, Expected, ReceivedSize), "received %lu bytes\n", ReceivedSize);
    ok(References == 1, "%ld references left\n", References);
}

START_TEST(PullStream)
{
    WCHAR Directory[MAX_PATH], File[MAX_PATH], Url[MAX_PATH + 8];
    HANDLE Handle;
    DWORD Written;
    HRESULT hr;

    CoInitialize(NULL);

    hr = URLOpenPullStreamW(NULL, NULL, 0, NULL);
    ok(hr == E_INVALIDARG, "hr %08lx\n", hr);

    GetTempPathW(MAX_PATH, Directory);
    GetTempFileNameW(Directory, L"lnt", 0, File);
    Handle = CreateFileW(File, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    ok(Handle != INVALID_HANDLE_VALUE, "error %lu\n", GetLastError());
    WriteFile(Handle, Expected, sizeof(Expected) - 1, &Written, NULL);
    CloseHandle(Handle);

    wcscpy(Url, L"file://");
    wcscat(Url, File);
    RunDownload(Url, FALSE);

    pURLOpenPullStreamA = (void *)GetProcAddress(GetModuleHandleW(L"urlmon.dll"), "URLOpenPullStreamA");
    ok(pURLOpenPullStreamA != NULL, "URLOpenPullStreamA missing\n");
    if (pURLOpenPullStreamA)
        RunDownload(Url, TRUE);

    DeleteFileW(File);
    CoUninitialize();
}
