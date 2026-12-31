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

static HANDLE Created, Expired;
static IAudioSessionControl *NewControl;
static DWORD ChildId;
static LONG CreatedCount, ExpiredCount;

static HRESULT WINAPI Events_QueryInterface(IAudioSessionEvents *Iface, REFIID Iid, void **Object)
{
    *Object = NULL;
    if (!IsEqualIID(Iid, &IID_IUnknown) && !IsEqualIID(Iid, &IID_IAudioSessionEvents))
        return E_NOINTERFACE;
    *Object = Iface;
    return S_OK;
}

static ULONG WINAPI Events_Reference(IAudioSessionEvents *Iface)
{
    return 2;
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
    if (State == AudioSessionStateExpired)
    {
        InterlockedIncrement(&ExpiredCount);
        SetEvent(Expired);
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
    Events_Reference,
    Events_Reference,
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
    *Object = NULL;
    if (!IsEqualIID(Iid, &IID_IUnknown) && !IsEqualIID(Iid, &IID_IAudioSessionNotification))
        return E_NOINTERFACE;
    *Object = Iface;
    return S_OK;
}

static ULONG WINAPI Creation_Reference(IAudioSessionNotification *Iface)
{
    return 2;
}

/* Another program can start to play during the test */
static HRESULT WINAPI Creation_Created(IAudioSessionNotification *Iface, IAudioSessionControl *Control)
{
    IAudioSessionControl2 *Control2;
    DWORD Id = 0;

    if (FAILED(IAudioSessionControl_QueryInterface(Control, &IID_IAudioSessionControl2, (void **)&Control2)))
        return S_OK;
    IAudioSessionControl2_GetProcessId(Control2, &Id);
    IAudioSessionControl2_Release(Control2);
    if (Id != ChildId)
        return S_OK;
    if (InterlockedIncrement(&CreatedCount) == 1)
    {
        IAudioSessionControl_AddRef(Control);
        NewControl = Control;
        SetEvent(Created);
    }
    return S_OK;
}

static const IAudioSessionNotificationVtbl CreationVtbl =
{
    Creation_QueryInterface,
    Creation_Reference,
    Creation_Reference,
    Creation_Created
};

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
    IAudioSessionNotification Creation = { (IAudioSessionNotificationVtbl *)&CreationVtbl };
    IAudioSessionEvents Events = { (IAudioSessionEventsVtbl *)&EventsVtbl };
    PROCESS_INFORMATION Process;
    AudioSessionState State;
    HRESULT hr;

    CreatedCount = ExpiredCount = 0;
    NewControl = NULL;
    ResetEvent(Stop);
    if (!StartChild(EndpointId, &Process))
    {
        ok(0, "The child did not start: %lu\n", GetLastError());
        return;
    }
    ChildId = Process.dwProcessId;
    hr = IAudioSessionManager2_RegisterSessionNotification(Manager, &Creation);
    ok_hr(hr, S_OK);
    ResumeThread(Process.hThread);

    ok_eq_ulong(WaitForSingleObject(Created, LIMIT), WAIT_OBJECT_0);
    if (NewControl)
    {
        hr = IAudioSessionControl_RegisterAudioSessionNotification(NewControl, &Events);
        ok_hr(hr, S_OK);
        ok_eq_long(ExpiredCount, 0L);
        if (Kill)
            TerminateProcess(Process.hProcess, 0);
        else
            SetEvent(Stop);
        ok_eq_ulong(WaitForSingleObject(Expired, LIMIT), WAIT_OBJECT_0);
        ok_hr(IAudioSessionControl_GetState(NewControl, &State), S_OK);
        ok_eq_int(State, AudioSessionStateExpired);
        hr = IAudioSessionControl_UnregisterAudioSessionNotification(NewControl, &Events);
        ok_hr(hr, S_OK);
        IAudioSessionControl_Release(NewControl);
    }
    else
        TerminateProcess(Process.hProcess, 0);
    ok_eq_ulong(WaitForSingleObject(Process.hProcess, LIMIT), WAIT_OBJECT_0);
    hr = IAudioSessionManager2_UnregisterSessionNotification(Manager, &Creation);
    ok_hr(hr, S_OK);
    ok_eq_long(CreatedCount, 1L);
    ok_eq_long(ExpiredCount, NewControl ? 1L : 0L);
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
    Created = CreateEventW(NULL, FALSE, FALSE, NULL);
    Expired = CreateEventW(NULL, FALSE, FALSE, NULL);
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
    CloseHandle(Created);
    CloseHandle(Expired);
    CloseHandle(ReadyEvent);
    CloseHandle(StopEvent);
    CoUninitialize();
}
