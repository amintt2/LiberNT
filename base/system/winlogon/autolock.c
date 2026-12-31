/*
 * PROJECT:     LiberNT Winlogon
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Locks the workstation when nobody uses it and when the lid closes
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "winlogon.h"

#define AUTO_LOCK_DEFAULT_SECONDS 600
#define AUTO_LOCK_MAXIMUM_SECONDS 599940
#define AUTO_LOCK_CHECK_INTERVAL  60000
#define AUTO_LOCK_WATCH_INTERVAL  1000

static const GUID LidSwitchStateChange =
    {0xBA3E0F4D, 0xB817, 0x4094, {0xA2, 0xD1, 0xD5, 0x63, 0x79, 0xE6, 0xA0, 0xF3}};

static
DWORD
ReadLockDelay(
    _In_ HKEY Root,
    _In_ PCWSTR SubKey,
    _In_ PCWSTR Name,
    _In_ DWORD Default)
{
    DWORD Seconds, Size = sizeof(Seconds);

    if (RegGetValueW(Root, SubKey, Name, RRF_RT_REG_DWORD, NULL, &Seconds, &Size) != ERROR_SUCCESS)
        Seconds = Default;
    return min(Seconds, AUTO_LOCK_MAXIMUM_SECONDS) * 1000;
}

static
DWORD
ReadUserLockDelay(
    _In_ PWLSESSION Session)
{
    DWORD Delay = AUTO_LOCK_DEFAULT_SECONDS * 1000;
    HKEY User;

    if (!ImpersonateLoggedOnUser(Session->UserToken))
    {
        ERR("ImpersonateLoggedOnUser() failed with error %lu\n", GetLastError());
        return Delay;
    }
    if (RegOpenCurrentUser(KEY_READ, &User) == ERROR_SUCCESS)
    {
        Delay = ReadLockDelay(User, L"Software\\LiberNT\\Personalization", L"AutoLockSeconds",
                              AUTO_LOCK_DEFAULT_SECONDS);
        RegCloseKey(User);
    }
    RevertToSelf();
    return Delay;
}

static
DWORD
RemainingDelay(
    _In_ DWORD Delay,
    _In_ DWORD Idle)
{
    if (Delay == 0)
        return INFINITE;
    return Idle >= Delay ? 0 : Delay - Idle;
}

static
BOOL
IsDisplayKeptOn(VOID)
{
    EXECUTION_STATE State = 0;

    return NT_SUCCESS(NtPowerInformation(SystemExecutionState, NULL, 0, &State, sizeof(State))) &&
           (State & ES_DISPLAY_REQUIRED);
}

static
BOOL
CanAutoLock(
    _In_ PWLSESSION Session)
{
    return !Session->LiveSystem && Session->UserToken &&
           (Session->LogonState == STATE_LOGGED_ON || Session->LogonState == STATE_LOGGED_ON_SAS);
}

/* A program that keeps the display on holds back the user's delay, never the administrator's limit */
DWORD
GetAutoLockDelay(
    _Inout_ PWLSESSION Session)
{
    LASTINPUTINFO Input = {sizeof(Input)};
    DWORD Now, Idle, Unattended, UserLeft, PolicyLeft;
    BOOL KeptOn;

    if (!CanAutoLock(Session))
        return INFINITE;

    if (!GetLastInputInfo(&Input))
    {
        WARN("GetLastInputInfo() failed with error %lu\n", GetLastError());
        Input.dwTime = Session->AutoLockStart;
    }

    Now = GetTickCount();
    KeptOn = IsDisplayKeptOn();
    if (KeptOn || Session->DisplayHeld)
        Session->DisplayKeptOn = Now;
    Session->DisplayHeld = KeptOn;

    Idle = min(Now - Input.dwTime, Now - Session->AutoLockStart);
    Unattended = min(Idle, Now - Session->DisplayKeptOn);

    UserLeft = RemainingDelay(ReadUserLockDelay(Session), Unattended);
    PolicyLeft = RemainingDelay(ReadLockDelay(HKEY_LOCAL_MACHINE,
                                              L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System",
                                              L"InactivityTimeoutSecs", 0), Idle);
    return min(UserLeft, PolicyLeft);
}

VOID
StartAutoLock(
    _Inout_ PWLSESSION Session)
{
    if (Session->LiveSystem)
        return;

    Session->AutoLockStart = Session->DisplayKeptOn = GetTickCount();
    Session->DisplayHeld = FALSE;
    CheckAutoLock(Session);
}

VOID
CheckAutoLock(
    _Inout_ PWLSESSION Session)
{
    DWORD Delay;

    if (!CanAutoLock(Session))
    {
        KillTimer(Session->SASWindow, WL_TIMER_AUTO_LOCK);
        return;
    }

    Delay = GetAutoLockDelay(Session);
    if (Delay == 0)
        PostMessageW(Session->SASWindow, WM_LOGONNOTIFY, LN_LOCK_WORKSTATION, 0);

    /* No message tells that a program stops keeping the display on, and the user's delay starts there */
    if (Delay == 0 || Delay == INFINITE)
        Delay = AUTO_LOCK_CHECK_INTERVAL;
    else if (Session->DisplayHeld || Delay <= AUTO_LOCK_CHECK_INTERVAL)
        Delay = min(Delay, AUTO_LOCK_WATCH_INTERVAL);
    else
        Delay = AUTO_LOCK_CHECK_INTERVAL;
    if (!SetTimer(Session->SASWindow, WL_TIMER_AUTO_LOCK, Delay, NULL))
        ERR("WL: Unable to start the automatic lock timer (error %lu)\n", GetLastError());
}

VOID
WatchLid(
    _Inout_ PWLSESSION Session)
{
    if (Session->LiveSystem)
        return;

    Session->LidNotification = RegisterPowerSettingNotification(Session->SASWindow, &LidSwitchStateChange,
                                                                DEVICE_NOTIFY_WINDOW_HANDLE);
    if (!Session->LidNotification)
        WARN("WL: Unable to watch the lid (error %lu)\n", GetLastError());
}

VOID
HandleLidChange(
    _Inout_ PWLSESSION Session,
    _In_ const POWERBROADCAST_SETTING *Setting)
{
    DWORD Open;
    BOOL WasOpen = Session->LidOpen;

    if (!IsEqualGUID(&Setting->PowerSetting, &LidSwitchStateChange) || Setting->DataLength != sizeof(Open))
        return;

    CopyMemory(&Open, Setting->Data, sizeof(Open));
    Session->LidOpen = Open != 0;

    /* The first state arrives with the registration, and a second screen means that the user goes on working */
    if (Open || !WasOpen || GetSystemMetrics(SM_CMONITORS) > 1 || !CanAutoLock(Session))
        return;
    if (Session->ScreenSaverRuns)
        EndScreenSaver(Session, TRUE);
    else
        PostMessageW(Session->SASWindow, WM_LOGONNOTIFY, LN_LOCK_WORKSTATION, 0);
}
