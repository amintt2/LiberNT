/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A window gets one message per refresh of its monitor while it moves, and none after that
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <ntstatus.h>
#define WIN32_NO_STATUS
#include <windows.h>
#include <stdlib.h>
#include <hostcheck.h>
#include "base/shell/explorer/refreshtick.h"

static LPTHREAD_START_ROUTINE Work;
static LPVOID WorkParameter;
static REFRESH_TICK *Current;
static ULONG Refreshes, Sleeps, Messages, Opened, Freed, StopAfter, Busy;
static BOOL HasVBlank, WindowGone;
static BYTE Memory[sizeof(REFRESH_TICK)] __attribute__((aligned(16)));

extern "C" {
HANDLE WINAPI GetProcessHeap(void) { return (HANDLE)1; }
LPVOID WINAPI HeapAlloc(HANDLE, DWORD, SIZE_T Size) { HOST_CHECK(Size == sizeof(Memory)); memset(Memory, 0, Size); return Memory; }
BOOL WINAPI HeapFree(HANDLE, DWORD, LPVOID) { ++Freed; return TRUE; }
BOOL WINAPI GetMonitorInfoW(HMONITOR Monitor, LPMONITORINFO Info) { if (Monitor != (HMONITOR)2) return FALSE; ((MONITORINFOEXW *)Info)->szDevice[0] = 'S'; ((MONITORINFOEXW *)Info)->szDevice[1] = 0; return TRUE; }
LPWSTR WINAPI lstrcpynW(LPWSTR To, LPCWSTR From, int Count) { for (int i = 0; i < Count && (To[i] = From[i]) != 0; ++i); return To; }

BOOL WINAPI QueueUserWorkItem(LPTHREAD_START_ROUTINE Function, PVOID Parameter, ULONG)
{
    Work = Function;
    WorkParameter = Parameter;
    return TRUE;
}

NTSTATUS WINAPI D3DKMTOpenAdapterFromGdiDisplayName(D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME *Open)
{
    HOST_CHECK(Open->DeviceName[0] == 'S');
    if (!HasVBlank)
        return STATUS_NOT_SUPPORTED;
    ++Opened;
    Open->hAdapter = 7;
    Open->VidPnSourceId = 3;
    return STATUS_SUCCESS;
}

NTSTATUS WINAPI D3DKMTCloseAdapter(const D3DKMT_CLOSEADAPTER *Close) { HOST_CHECK(Close->hAdapter == 7); --Opened; return STATUS_SUCCESS; }

static void Pass(void)
{
    /* The window handles what it got every Busy refreshes */
    if (Current != NULL && Busy != 0 && (Refreshes + Sleeps) % Busy == 0)
        RefreshTickTake(Current, (LPARAM)Current);
    if (Refreshes + Sleeps > 1000)
        abort();
}

NTSTATUS WINAPI D3DKMTWaitForVerticalBlankEvent(const D3DKMT_WAITFORVERTICALBLANKEVENT *Wait)
{
    HOST_CHECK(Wait->hAdapter == 7 && Wait->VidPnSourceId == 3);
    ++Refreshes;
    Pass();
    return STATUS_SUCCESS;
}

VOID WINAPI Sleep(DWORD Milliseconds) { HOST_CHECK(Milliseconds != 0); ++Sleeps; Pass(); }

BOOL WINAPI PostMessageW(HWND Window, UINT Message, WPARAM, LPARAM Tick)
{
    HOST_CHECK(Window == (HWND)5 && Message == WM_APP && Tick == (LPARAM)Memory);
    if (WindowGone)
        return FALSE;
    if (++Messages == StopAfter)
        RefreshTickStop(&Current);
    return TRUE;
}
}

static void Slide(BOOL VBlank, ULONG Every, ULONG Stop)
{
    Refreshes = Sleeps = Messages = Freed = 0;
    HasVBlank = VBlank;
    Busy = Every;
    StopAfter = Stop;
    Current = RefreshTickStart((HWND)5, (HMONITOR)2, WM_APP);
    HOST_CHECK(Current != NULL && Freed == 0);
    Work(WorkParameter);
    HOST_CHECK(Opened == 0);
}

int main(void)
{
    HOST_CHECK(RefreshTickStart((HWND)5, (HMONITOR)3, WM_APP) == NULL);
    Slide(TRUE, 1, 36);
    HOST_CHECK_MSG(Refreshes == 36 && Messages == 36 && Sleeps == 0, "%lu messages in %lu refreshes", (unsigned long)Messages, (unsigned long)Refreshes);
    HOST_CHECK(Freed == 1 && Current == NULL);
    HOST_CHECK(!RefreshTickTake(Current, (LPARAM)Memory));

    /* A window three refreshes behind has no more than one message waiting */
    Slide(TRUE, 3, 12);
    HOST_CHECK(Messages == 12 && Refreshes >= 33);

    Slide(FALSE, 1, 5);
    HOST_CHECK(Refreshes == 0 && Sleeps == 5 && Freed == 1);

    WindowGone = TRUE;
    Slide(TRUE, 1, 0);
    HOST_CHECK(Refreshes == 1 && Freed == 0);
    RefreshTickStop(&Current);
    HOST_CHECK(Freed == 1);
    return HOST_CHECK_DONE();
}
