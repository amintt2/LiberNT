/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A remote user who waited for an answer unlocks the session only while it is still locked
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The host C library has its own timeval */
#define timeval winlogon_timeval
#include "base/system/winlogon/remote.c"
#undef timeval

static WLSESSION Session;
static unsigned Checks, Failures, Returns, Unlocks;

int ros_dbg_log(enum __wine_debug_class cls, struct __wine_debug_channel *ch, const char *file, const char *func,
                const int line, const char *format, ...)
{
    return 0;
}

VOID CloseAllDialogWindows(VOID) { }
SC_HANDLE WINAPI OpenSCManagerW(LPCWSTR Machine, LPCWSTR Database, DWORD Access) { return NULL; }

BOOL ReturnToUser(PWLSESSION Current)
{
    Returns++;
    Current->LogonState = STATE_LOGGED_ON;
    return TRUE;
}

VOID CallNotificationDlls(PWLSESSION Current, NOTIFICATION_TYPE Type) { Unlocks += Type == UnlockHandler; }

static VOID Test(LOGON_STATE State, BOOL Opens)
{
    LOGON_STATE After = Opens ? STATE_LOGGED_ON : State;

    Session.LogonState = State;
    Returns = Unlocks = 0;
    UnlockForClient(&Session, TRUE);
    Checks++;
    if (Returns != Opens || Unlocks != Opens || Session.LogonState != After)
    {
        Failures++;
        printf("state %d: %u returns to the desktop, now state %d\n", State, Returns, Session.LogonState);
    }
}

int main(void)
{
    Test(STATE_LOCKED, TRUE);
    Test(STATE_LOCKED_SAS, TRUE);
    Test(STATE_LOGGED_OFF, FALSE);
    Test(STATE_LOGGED_OFF_SAS, FALSE);
    Test(STATE_LOGGED_ON, FALSE);
    printf("%u checks, %u failures\n", Checks, Failures);
    return Failures != 0;
}
