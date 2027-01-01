/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the notifications about the audio sessions of another process
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <apitest.h>

#include "sessionharness.h"

#include <strsafe.h>

#define LIMIT 20000

/* A call can still be under way after the registration ended, so the last release frees what it uses */
typedef struct _LISTENER
{
    IAudioSessionEvents Events;
    IAudioSessionNotification Creation;
    LONG References;
    HANDLE Created, Expired;
    IAudioSessionControl *NewControl;
    DWORD ChildId;
    LONG CreatedCount, ExpiredCount;
} LISTENER, *PLISTENER;

static ULONG AddReference(PLISTENER Listener)
{
    return InterlockedIncrement(&Listener->References);
}

static ULONG ReleaseReference(PLISTENER Listener)
{
    ULONG References = InterlockedDecrement(&Listener->References);

    if (References)
        return References;
    if (Listener->NewControl)
        IAudioSessionControl_Release(Listener->NewControl);
    if (Listener->Created)
        CloseHandle(Listener->Created);
    if (Listener->Expired)
        CloseHandle(Listener->Expired);
    HeapFree(GetProcessHeap(), 0, Listener);
    return 0;
}

static PLISTENER FromEvents(IAudioSessionEvents *Iface)
{
    return CONTAINING_RECORD(Iface, LISTENER, Events);
}

static PLISTENER FromCreation(IAudioSessionNotification *Iface)
{
    return CONTAINING_RECORD(Iface, LISTENER, Creation);
}

static HRESULT QueryListener(PLISTENER Listener, REFIID Iid, void **Object)
{
    *Object = NULL;
    if (IsEqualIID(Iid, &IID_IUnknown) || IsEqualIID(Iid, &IID_IAudioSessionEvents))
        *Object = &Listener->Events;
    else if (IsEqualIID(Iid, &IID_IAudioSessionNotification))
        *Object = &Listener->Creation;
    else
        return E_NOINTERFACE;
    AddReference(Listener);
    return S_OK;
}

static HRESULT WINAPI Events_QueryInterface(IAudioSessionEvents *Iface, REFIID Iid, void **Object)
{
    return QueryListener(FromEvents(Iface), Iid, Object);
}

static ULONG WINAPI Events_AddRef(IAudioSessionEvents *Iface)
{
    return AddReference(FromEvents(Iface));
}

static ULONG WINAPI Events_Release(IAudioSessionEvents *Iface)
{
    return ReleaseReference(FromEvents(Iface));
}

static HRESULT WINAPI Events_Text(IAudioSessionEvents *Iface, LPCWSTR Text, LPCGUID Context)
{
    return S_OK;
}

static HRESULT WINAPI Events_Volume(IAudioSessionEvents *Iface, float Level, WINBOOL Mute, LPCGUID Context)
{
    return S_OK;
}

static HRESULT WINAPI Events_Channels(IAudioSessionEvents *Iface, DWORD Count, float *Levels, DWORD Channel,
                                       LPCGUID Context)
{
    return S_OK;
}

static HRESULT WINAPI Events_Grouping(IAudioSessionEvents *Iface, LPCGUID Grouping, LPCGUID Context)
{
    return S_OK;
}

static HRESULT WINAPI Events_State(IAudioSessionEvents *Iface, AudioSessionState State)
{
    PLISTENER Listener = FromEvents(Iface);

    if (State == AudioSessionStateExpired)
    {
        InterlockedIncrement(&Listener->ExpiredCount);
        SetEvent(Listener->Expired);
    }
    return S_OK;
}

static HRESULT WINAPI Events_Disconnected(IAudioSessionEvents *Iface, AudioSessionDisconnectReason Reason)
{
    return S_OK;
}

static const IAudioSessionEventsVtbl EventsVtbl =
{
    Events_QueryInterface,
    Events_AddRef,
    Events_Release,
    Events_Text,
    Events_Text,
    Events_Volume,
    Events_Channels,
    Events_Grouping,
    Events_State,
    Events_Disconnected
};

static HRESULT WINAPI Creation_QueryInterface(IAudioSessionNotification *Iface, REFIID Iid, void **Object)
{
    return QueryListener(FromCreation(Iface), Iid, Object);
}

static ULONG WINAPI Creation_AddRef(IAudioSessionNotification *Iface)
{
    return AddReference(FromCreation(Iface));
}

static ULONG WINAPI Creation_Release(IAudioSessionNotification *Iface)
{
    return ReleaseReference(FromCreation(Iface));
}

/* Another program can start to play during the test */
static HRESULT WINAPI Creation_Created(IAudioSessionNotification *Iface, IAudioSessionControl *Control)
{
    PLISTENER Listener = FromCreation(Iface);
    IAudioSessionControl2 *Control2;
    DWORD Id = 0;

    if (FAILED(IAudioSessionControl_QueryInterface(Control, &IID_IAudioSessionControl2, (void **)&Control2)))
        return S_OK;
    IAudioSessionControl2_GetProcessId(Control2, &Id);
    IAudioSessionControl2_Release(Control2);
    if (Id != Listener->ChildId)
        return S_OK;
    if (InterlockedIncrement(&Listener->CreatedCount) == 1)
    {
        IAudioSessionControl_AddRef(Control);
        InterlockedExchangePointer((PVOID *)&Listener->NewControl, Control);
        SetEvent(Listener->Created);
    }
    return S_OK;
}

static const IAudioSessionNotificationVtbl CreationVtbl =
{
    Creation_QueryInterface,
    Creation_AddRef,
    Creation_Release,
    Creation_Created
};

static PLISTENER CreateListener(VOID)
{
    PLISTENER Listener = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Listener));

    if (!Listener)
        return NULL;
    Listener->Events.lpVtbl = (IAudioSessionEventsVtbl *)&EventsVtbl;
    Listener->Creation.lpVtbl = (IAudioSessionNotificationVtbl *)&CreationVtbl;
    Listener->References = 1;
    Listener->Created = CreateEventW(NULL, FALSE, FALSE, NULL);
    Listener->Expired = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (Listener->Created && Listener->Expired)
        return Listener;
    ReleaseReference(Listener);
    return NULL;
}

static BOOL StartChild(PCWSTR EndpointId, PROCESS_INFORMATION *Process)
{
    STARTUPINFOW Startup = { sizeof(Startup) };
    WCHAR Path[MAX_PATH], Command[3 * MAX_PATH], *Name;

    if (!GetModuleFileNameW(NULL, Path, ARRAYSIZE(Path)) || !(Name = wcsrchr(Path, L'\\')))
        return FALSE;
    StringCchCopyW(Name + 1, ARRAYSIZE(Path) - (Name + 1 - Path), L"mmdevapi_child.exe");
    StringCchPrintfW(Command, ARRAYSIZE(Command), L"\"%s\" hold %s %lu 1", Path, EndpointId, GetCurrentProcessId());
    return CreateProcessW(Path, Command, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, NULL, &Startup, Process);
}

static void TestChild(IAudioSessionManager2 *Manager, PCWSTR EndpointId, HANDLE Stop, BOOL Kill)
{
    PLISTENER Listener = CreateListener();
    IAudioSessionControl *Control = NULL;
    PROCESS_INFORMATION Process;
    AudioSessionState State;
    HRESULT hr, Registered;

    ok(Listener != NULL, "No memory for the listener\n");
    if (!Listener)
        return;
    ResetEvent(Stop);
    if (!StartChild(EndpointId, &Process))
    {
        ok(0, "The child did not start: %lu\n", GetLastError());
        ReleaseReference(Listener);
        return;
    }
    Listener->ChildId = Process.dwProcessId;
    Registered = IAudioSessionManager2_RegisterSessionNotification(Manager, &Listener->Creation);
    ok_hr(Registered, S_OK);
    ResumeThread(Process.hThread);

    if (SUCCEEDED(Registered))
    {
        ok_eq_ulong(WaitForSingleObject(Listener->Created, LIMIT), WAIT_OBJECT_0);
        Control = InterlockedCompareExchangePointer((PVOID *)&Listener->NewControl, NULL, NULL);
    }
    if (Control)
    {
        hr = IAudioSessionControl_RegisterAudioSessionNotification(Control, &Listener->Events);
        ok_hr(hr, S_OK);
        ok_eq_long(Listener->ExpiredCount, 0L);
        if (Kill)
            TerminateProcess(Process.hProcess, 0);
        else
            SetEvent(Stop);
        if (SUCCEEDED(hr))
        {
            ok_eq_ulong(WaitForSingleObject(Listener->Expired, LIMIT), WAIT_OBJECT_0);
            ok_hr(IAudioSessionControl_GetState(Control, &State), S_OK);
            ok_eq_int(State, AudioSessionStateExpired);
            hr = IAudioSessionControl_UnregisterAudioSessionNotification(Control, &Listener->Events);
            ok_hr(hr, S_OK);
        }
    }
    else
        TerminateProcess(Process.hProcess, 0);
    ok_eq_ulong(WaitForSingleObject(Process.hProcess, LIMIT), WAIT_OBJECT_0);
    if (SUCCEEDED(Registered))
    {
        hr = IAudioSessionManager2_UnregisterSessionNotification(Manager, &Listener->Creation);
        ok_hr(hr, S_OK);
    }
    ok_eq_long(Listener->CreatedCount, 1L);
    ok_eq_long(Listener->ExpiredCount, Control ? 1L : 0L);
    ReleaseReference(Listener);
    CloseHandle(Process.hThread);
    CloseHandle(Process.hProcess);
}

START_TEST(sessionlive)
{
    IMMDeviceEnumerator *Enumerator = NULL;
    IAudioSessionManager2 *Manager = NULL;
    IAudioSessionEnumerator *List;
    IMMDevice *Device = NULL;
    WCHAR Ready[MAX_PATH], Stop[MAX_PATH], *EndpointId = NULL;
    HANDLE ReadyEvent, StopEvent;

    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    TestEventNames(GetCurrentProcessId(), Ready, Stop, MAX_PATH);
    ReadyEvent = CreateEventW(NULL, TRUE, FALSE, Ready);
    StopEvent = CreateEventW(NULL, TRUE, FALSE, Stop);
    if (FAILED(CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_INPROC_SERVER, &IID_IMMDeviceEnumerator,
                                (void **)&Enumerator)) ||
        FAILED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(Enumerator, eRender, eMultimedia, &Device)))
    {
        skip("No sound output\n");
    }
    else
    {
        ok_hr(IMMDevice_GetId(Device, &EndpointId), S_OK);
        ok_hr(IMMDevice_Activate(Device, &IID_IAudioSessionManager2, CLSCTX_INPROC_SERVER, NULL, (void **)&Manager),
              S_OK);
        if (EndpointId && Manager)
        {
            /* Windows sends nothing before a program has asked for the list */
            if (SUCCEEDED(IAudioSessionManager2_GetSessionEnumerator(Manager, &List)))
                IAudioSessionEnumerator_Release(List);
            TestChild(Manager, EndpointId, StopEvent, FALSE);
            TestChild(Manager, EndpointId, StopEvent, TRUE);
        }
    }
    CoTaskMemFree(EndpointId);
    if (Manager)
        IAudioSessionManager2_Release(Manager);
    if (Device)
        IMMDevice_Release(Device);
    if (Enumerator)
        IMMDeviceEnumerator_Release(Enumerator);
    CloseHandle(ReadyEvent);
    CloseHandle(StopEvent);
    CoUninitialize();
}
