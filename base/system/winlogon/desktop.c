/*
 * PROJECT:     LiberNT Winlogon
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Moves the input between the desktop of the user and the one of Winlogon
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include "winlogon.h"

#define RETRY_DELAY 1000

static
BOOL
LockStation(
    _In_ PWLSESSION Session)
{
    if (LockWindowStation(Session->InteractiveWindowStation))
        return TRUE;
    ERR("WL: Cannot lock the window station (error %lu)\n", GetLastError());
    return FALSE;
}

static
VOID
SetDesktopPending(
    _Inout_ PWLSESSION Session,
    _In_ BOOL Pending)
{
    if (Session->DesktopPending == Pending)
        return;
    Session->DesktopPending = Pending;
    if (!Session->SASWindow)
        return;
    if (!Pending)
        KillTimer(Session->SASWindow, WL_TIMER_DESKTOP);
    else if (!SetTimer(Session->SASWindow, WL_TIMER_DESKTOP, RETRY_DELAY, NULL))
        ERR("WL: Cannot start the timer that shows the lock screen (error %lu)\n", GetLastError());
}

/* Only Winlogon leaves its desktop once the window station is locked. A failure is tried again until it works */
BOOL
ShowWinlogonDesktop(
    _Inout_ PWLSESSION Session)
{
    BOOL Locked = LockStation(Session), Shown = SwitchDesktop(Session->WinlogonDesktop);

    if (!Shown && !Session->DesktopPending)
        ERR("WL: Cannot switch to the Winlogon desktop (error %lu)\n", GetLastError());
    SetDesktopPending(Session, !Locked || !Shown);
    return Locked && Shown;
}

/* The window station opens last, so that a failure leaves it locked */
BOOL
ShowUserDesktop(
    _Inout_ PWLSESSION Session)
{
    if (!SwitchDesktop(Session->ApplicationDesktop))
    {
        ERR("WL: Cannot switch to the desktop of the user (error %lu)\n", GetLastError());
        ShowWinlogonDesktop(Session);
        return FALSE;
    }
    SetDesktopPending(Session, FALSE);
    UnlockWindowStation(Session->InteractiveWindowStation);
    return TRUE;
}

/* Signing out shows messages on the desktop of the user, which no program may take over any more */
VOID
ShowSignOutDesktop(
    _Inout_ PWLSESSION Session)
{
    if (LockStation(Session) && !SwitchDesktop(Session->ApplicationDesktop))
        ERR("WL: Cannot switch to the desktop of the user (error %lu)\n", GetLastError());
}

/* A user who cannot get back to the desktop finds the lock screen, where signing in tries again */
BOOL
ReturnToUser(
    _Inout_ PWLSESSION Session)
{
    BOOL WasLocked = Session->LogonState == STATE_LOCKED || Session->LogonState == STATE_LOCKED_SAS;

    if (ShowUserDesktop(Session))
    {
        Session->LogonState = STATE_LOGGED_ON;
        return TRUE;
    }

    Session->LogonState = STATE_LOCKED;
    if (!WasLocked)
        CallNotificationDlls(Session, LockHandler);
    PostMessageW(Session->SASWindow, WLX_WM_REMOTE_LOCKED, 0, 0);
    return FALSE;
}
