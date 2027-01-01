/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A lock asked for while a screen saver runs is answered at once, with the desktop already covered
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The host C library has its own timeval */
#define timeval winlogon_timeval
#include "base/system/winlogon/screensaver.c"
#undef timeval

#define CHECK(e) do { Checks++; if (!(e)) { Failures++; printf("line %d: check failed: %s\n", __LINE__, #e); } } while (0)
#define PROCESS  ((HANDLE)0x51)
#define ACTIVITY ((HANDLE)0x52)
#define ENDED    ((HANDLE)0x53)
#define SAVER    L"C:\\Windows\\system32\\Mystify.scr"
#define MAX_WAITS 1000

typedef enum { NOTHING, OTHER_MESSAGE, LOCK_MESSAGE, REMOTE_MESSAGE, KEY_PRESSED, SAVER_ENDS } STEP;

static unsigned Checks, Failures;
static WLSESSION Session;
static const STEP *Next;
static STEP Pending;
static BOOL Impersonating, Activity, Killed, LockOk, Stopped, RunningFlag;
static ULONG Switches, Ends, Waits;

int ros_dbg_log(enum __wine_debug_class cls, struct __wine_debug_channel *ch, const char *file, const char *func,
                const int line, const char *format, ...)
{
    return 0;
}
BOOL WINAPI ImpersonateLoggedOnUser(HANDLE Token) { return Impersonating = TRUE; }
BOOL WINAPI RevertToSelf(VOID) { Impersonating = FALSE; return TRUE; }
DWORD WINAPI GetLastError(VOID) { return 0; }
DWORD WINAPI GetTickCount(VOID) { return 0; }
BOOL WINAPI CloseHandle(HANDLE Handle) { return TRUE; }
BOOL WINAPI PostMessageW(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam) { return TRUE; }
BOOL WINAPI SystemParametersInfoW(UINT Action, UINT Parameter, PVOID Value, UINT Flags)
{
    CHECK(Action == SPI_SETSCREENSAVERRUNNING && !Session.ScreenSaverRuns && !Ends && RunningFlag != (BOOL)Parameter);
    RunningFlag = Parameter;
    return TRUE;
}
LONG WINAPI RegOpenCurrentUser(REGSAM Access, PHKEY Key) { *Key = (HKEY)0x100; return ERROR_SUCCESS; }
LONG WINAPI RegOpenKeyExW(HKEY Key, LPCWSTR Name, DWORD Options, REGSAM Access, PHKEY Result)
{
    *Result = (HKEY)0x200;
    return ERROR_SUCCESS;
}
LONG WINAPI RegCloseKey(HKEY Key) { return ERROR_SUCCESS; }
DWORD WINAPI GetFileAttributesW(LPCWSTR Path) { return FILE_ATTRIBUTE_ARCHIVE; }

LONG WINAPI RegQueryValueExW(HKEY Key, LPCWSTR Name, LPDWORD Reserved, LPDWORD Type, LPBYTE Data, LPDWORD Size)
{
    memcpy(Data, SAVER, sizeof(SAVER));
    *Size = sizeof(SAVER);
    *Type = REG_SZ;
    return ERROR_SUCCESS;
}

UINT WINAPI GetSystemDirectoryW(LPWSTR Buffer, UINT Size)
{
    wcscpy(Buffer, L"C:\\Windows\\system32");
    return (UINT)wcslen(Buffer);
}

int WINAPIV wsprintfW(LPWSTR Buffer, LPCWSTR Format, ...)
{
    wcscpy(Buffer, SAVER L" /s");
    return (int)wcslen(Buffer);
}

BOOL WINAPI CreateProcessAsUserW(HANDLE Token, LPCWSTR Application, LPWSTR Command, LPSECURITY_ATTRIBUTES Process,
                                 LPSECURITY_ATTRIBUTES Thread, BOOL Inherit, DWORD Flags, LPVOID Environment,
                                 LPCWSTR Directory, LPSTARTUPINFOW Startup, LPPROCESS_INFORMATION Information)
{
    CHECK(Impersonating && !Session.ScreenSaverRuns);
    Information->hProcess = PROCESS;
    return TRUE;
}

BOOL WINAPI TerminateProcess(HANDLE Process, UINT Code)
{
    CHECK(Process == PROCESS && !Killed);
    return Killed = TRUE;
}

BOOL WINAPI SetEvent(HANDLE Event)
{
    if (Event == ACTIVITY)
        Activity = TRUE;
    else if (Event == ENDED)
    {
        CHECK(!RunningFlag);
        Ends++;
    }
    return TRUE;
}

BOOL WINAPI ResetEvent(HANDLE Event)
{
    CHECK(Event == ACTIVITY);
    Activity = FALSE;
    return TRUE;
}

VOID CallNotificationDlls(PWLSESSION Current, NOTIFICATION_TYPE Type)
{
    CHECK(Impersonating && !Session.ScreenSaverRuns);
    if (Type == StopScreenSaverHandler)
        Stopped = TRUE;
}

static BOOL WINAPI IsLockOk(PVOID Context)
{
    CHECK(!Impersonating);
    return LockOk;
}

BOOL WINAPI SwitchDesktop(HDESK Desktop)
{
    CHECK(!Impersonating && !Killed && Desktop == Session.WinlogonDesktop);
    Switches++;
    return TRUE;
}

DWORD WINAPI MsgWaitForMultipleObjectsEx(DWORD Count, const HANDLE *Handles, DWORD Timeout, DWORD WakeMask, DWORD Flags)
{
    CHECK(Count == 2 && Handles[0] == PROCESS && Handles[1] == ACTIVITY && Timeout == INFINITE);
    CHECK(WakeMask == QS_SENDMESSAGE && (Flags & MWMO_INPUTAVAILABLE) && !(Flags & MWMO_WAITALL));
    CHECK(!Impersonating && Session.ScreenSaverRuns && RunningFlag && !Pending);
    if (++Waits > MAX_WAITS)
        exit(1);
    if (Activity)
        return WAIT_OBJECT_0 + 1;
    Pending = *Next++;
    if (Pending == SAVER_ENDS || Pending == KEY_PRESSED)
        return Pending == SAVER_ENDS ? WAIT_OBJECT_0 : WAIT_OBJECT_0 + 1;
    return WAIT_OBJECT_0 + 2;
}

/* What the window procedure does with a message that another thread sent */
BOOL WINAPI PeekMessageW(LPMSG Message, HWND Window, UINT First, UINT Last, UINT Flags)
{
    CHECK(!Window && !(Flags & PM_REMOVE));
    CHECK((Flags & PM_QS_SENDMESSAGE) && !(Flags & (PM_QS_INPUT | PM_QS_POSTMESSAGE)));
    if (Pending == LOCK_MESSAGE || Pending == REMOTE_MESSAGE)
        EndScreenSaver(&Session, Pending == LOCK_MESSAGE);
    Pending = NOTHING;
    return FALSE;
}

static VOID Run(const STEP *Steps)
{
    Next = Steps;
    Pending = NOTHING;
    Activity = Killed = Stopped = FALSE;
    Switches = Ends = Waits = 0;
    StartScreenSaver(&Session);
    CHECK(Stopped && Ends == 1 && !RunningFlag && !Impersonating && !Session.ScreenSaverRuns);
}

int main(void)
{
    static const STEP Alone[] = {SAVER_ENDS}, Key[] = {OTHER_MESSAGE, KEY_PRESSED}, Lock[] = {LOCK_MESSAGE};
    static const STEP Quiet[] = {OTHER_MESSAGE, NOTHING, OTHER_MESSAGE, SAVER_ENDS};
    static const STEP Late[] = {OTHER_MESSAGE, OTHER_MESSAGE, LOCK_MESSAGE}, Remote[] = {REMOTE_MESSAGE};

    setvbuf(stdout, NULL, _IONBF, 0);
    Session.hUserActivity = ACTIVITY;
    Session.hEndOfScreenSaver = ENDED;
    Session.WinlogonDesktop = (HDESK)0x61;
    Session.Gina.Functions.WlxIsLockOk = IsLockOk;
    LockOk = TRUE;

    Run(Alone);
    CHECK(!Killed && !Switches && !Session.LockAfterScreenSaver);
    Run(Lock);
    CHECK(Killed && Switches == 1 && Session.LockAfterScreenSaver);
    Run(Key);
    CHECK(Killed && !Switches && !Session.LockAfterScreenSaver);
    Run(Quiet);
    CHECK(!Killed && Waits == 4 && !Session.LockAfterScreenSaver);
    Run(Late);
    CHECK(Killed && Waits == 4 && Switches == 1 && Session.LockAfterScreenSaver);
    Run(Remote);
    CHECK(Killed && !Switches && !Session.LockAfterScreenSaver);

    LockOk = FALSE;
    Run(Lock);
    CHECK(Killed && !Switches && !Session.LockAfterScreenSaver);

    /* Without a screen saver the usual way of locking is taken */
    LockOk = TRUE;
    Activity = FALSE;
    EndScreenSaver(&Session, TRUE);
    CHECK(!Activity && !Switches && !Session.LockAfterScreenSaver);

    printf("%u checks, %u failures\n", Checks, Failures);
    return Failures != 0;
}
