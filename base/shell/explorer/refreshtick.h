/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Posts a message on every refresh of a monitor while something moves
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <d3dkmthk.h>

struct REFRESH_TICK
{
    HWND Window;
    HMONITOR Monitor;
    UINT Message;
    WCHAR Device[CCHDEVICENAME];
    volatile LONG References;
    volatile LONG Stopped;
    volatile LONG Posted;
};

static inline VOID
RefreshTickRelease(REFRESH_TICK *Tick)
{
    if (InterlockedDecrement(&Tick->References) == 0)
        HeapFree(GetProcessHeap(), 0, Tick);
}

static DWORD WINAPI
RefreshTickThread(LPVOID Parameter)
{
    REFRESH_TICK *Tick = (REFRESH_TICK *)Parameter;
    D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME Open = {};
    D3DKMT_WAITFORVERTICALBLANKEVENT Wait = {};
    D3DKMT_CLOSEADAPTER Close = {};

    lstrcpynW(Open.DeviceName, Tick->Device, _countof(Open.DeviceName));
    if (D3DKMTOpenAdapterFromGdiDisplayName(&Open) >= 0)
    {
        Wait.hAdapter = Close.hAdapter = Open.hAdapter;
        Wait.VidPnSourceId = Open.VidPnSourceId;
    }
    while (!Tick->Stopped)
    {
        /* A wait that ran out is no error code, but the display gave no refresh either */
        if (Wait.hAdapter != 0 && D3DKMTWaitForVerticalBlankEvent(&Wait) != 0)
        {
            D3DKMTCloseAdapter(&Close);
            Wait.hAdapter = Close.hAdapter = 0;
        }
        if (Wait.hAdapter == 0)
            Sleep(USER_TIMER_MINIMUM);
        /* A window that is behind gets one message, not one for each refresh it missed */
        if (!Tick->Stopped && !InterlockedExchange(&Tick->Posted, TRUE) &&
            !PostMessageW(Tick->Window, Tick->Message, 0, (LPARAM)Tick))
            break;
    }
    if (Close.hAdapter != 0)
        D3DKMTCloseAdapter(&Close);
    RefreshTickRelease(Tick);
    return 0;
}

/* NULL when the monitor has gone */
static inline REFRESH_TICK *
RefreshTickStart(HWND Window, HMONITOR Monitor, UINT Message)
{
    MONITORINFOEXW Info;
    REFRESH_TICK *Tick;

    Info.cbSize = sizeof(Info);
    if (!GetMonitorInfoW(Monitor, (LPMONITORINFO)&Info))
        return NULL;
    Tick = (REFRESH_TICK *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Tick));
    if (Tick == NULL)
        return NULL;
    Tick->Window = Window;
    Tick->Monitor = Monitor;
    Tick->Message = Message;
    Tick->References = 2;
    lstrcpynW(Tick->Device, Info.szDevice, _countof(Tick->Device));
    if (!QueueUserWorkItem(RefreshTickThread, Tick, WT_EXECUTELONGFUNCTION))
    {
        HeapFree(GetProcessHeap(), 0, Tick);
        return NULL;
    }
    return Tick;
}

/* The window answers a message and may get the next one; FALSE for a message of a tick that has stopped */
static inline BOOL
RefreshTickTake(REFRESH_TICK *Tick, LPARAM Message)
{
    if (Tick == NULL || Message != (LPARAM)Tick)
        return FALSE;
    InterlockedExchange(&Tick->Posted, FALSE);
    return TRUE;
}

static inline VOID
RefreshTickStop(REFRESH_TICK **Tick)
{
    if (*Tick == NULL)
        return;
    InterlockedExchange(&(*Tick)->Stopped, TRUE);
    RefreshTickRelease(*Tick);
    *Tick = NULL;
}
