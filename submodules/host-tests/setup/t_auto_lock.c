/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Winlogon locks after the chosen time without input and when the lid closes, and not while a film plays
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdio.h>
#include <string.h>

/* The host C library has its own timeval */
#define timeval winlogon_timeval
#include "base/system/winlogon/autolock.c"
#undef timeval

#define CHECK(e) do { Checks++; if (!(e)) { Failures++; printf("line %d: check failed: %s\n", __LINE__, #e); } } while (0)
#define SECOND 1000
#define MINUTE (60 * SECOND)
#define USER   ((HKEY)0x100)

static unsigned Checks, Failures;
static DWORD Now, LastInput, UserSeconds, PolicySeconds, TimerDelay, HeldFrom, HeldUntil, Released, Wakes;
static BOOL HasUserValue, HasPolicy, KeptOn, TimerRuns;
static int Monitors = 1;
static ULONG Locks, Impersonations;
static WLSESSION Session;

int ros_dbg_log(enum __wine_debug_class cls, struct __wine_debug_channel *ch, const char *file, const char *func,
                const int line, const char *format, ...)
{
    return 0;
}
DWORD WINAPI GetLastError(VOID) { return 0; }
DWORD WINAPI GetTickCount(VOID) { return Now; }
BOOL WINAPI ImpersonateLoggedOnUser(HANDLE Token) { CHECK(Token == Session.UserToken); Impersonations++; return TRUE; }
BOOL WINAPI RevertToSelf(VOID) { Impersonations--; return TRUE; }
LONG WINAPI RegOpenCurrentUser(REGSAM Access, PHKEY Key) { CHECK(Impersonations == 1); *Key = USER; return ERROR_SUCCESS; }
LONG WINAPI RegCloseKey(HKEY Key) { CHECK(Key == USER); return ERROR_SUCCESS; }
int WINAPI GetSystemMetrics(int Index) { CHECK(Index == SM_CMONITORS); return Monitors; }
BOOL WINAPI UnregisterPowerSettingNotification(HPOWERNOTIFY Handle) { return TRUE; }

LONG WINAPI RegGetValueW(HKEY Key, LPCWSTR SubKey, LPCWSTR Name, DWORD Flags, LPDWORD Type, PVOID Data, LPDWORD Size)
{
    BOOL User = Key == USER;

    CHECK(User || Key == HKEY_LOCAL_MACHINE);
    CHECK(!wcscmp(Name, User ? L"AutoLockSeconds" : L"InactivityTimeoutSecs"));
    CHECK(*Size == sizeof(DWORD) && Flags == RRF_RT_REG_DWORD);
    if (!(User ? HasUserValue : HasPolicy))
        return ERROR_FILE_NOT_FOUND;
    *(PDWORD)Data = User ? UserSeconds : PolicySeconds;
    return ERROR_SUCCESS;
}

NTSTATUS NTAPI NtPowerInformation(POWER_INFORMATION_LEVEL Level, PVOID Input, ULONG InputLength, PVOID Output,
                                  ULONG OutputLength)
{
    CHECK(Level == LiberNTDisplayUnusedTime && OutputLength == sizeof(ULONG));
    if (Now >= HeldUntil && HeldUntil != HeldFrom)
        Released = HeldUntil;
    *(ULONG *)Output = KeptOn || (Now >= HeldFrom && Now < HeldUntil) ? 0 : Now - Released;
    return STATUS_SUCCESS;
}

BOOL WINAPI GetLastInputInfo(PLASTINPUTINFO Input)
{
    CHECK(Input->cbSize == sizeof(*Input));
    Input->dwTime = LastInput;
    return TRUE;
}

BOOL WINAPI PostMessageW(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam)
{
    CHECK(Message == WM_LOGONNOTIFY && WParam == LN_LOCK_WORKSTATION);
    Locks++;
    return TRUE;
}

UINT_PTR WINAPI SetTimer(HWND Window, UINT_PTR Id, UINT Elapse, TIMERPROC Procedure)
{
    CHECK(Id == WL_TIMER_AUTO_LOCK && Elapse > 0);
    TimerRuns = TRUE;
    TimerDelay = Elapse;
    return Id;
}

BOOL WINAPI KillTimer(HWND Window, UINT_PTR Id)
{
    CHECK(Id == WL_TIMER_AUTO_LOCK);
    TimerRuns = FALSE;
    return TRUE;
}

HPOWERNOTIFY WINAPI RegisterPowerSettingNotification(HANDLE Recipient, LPCGUID Setting, DWORD Flags)
{
    CHECK(Flags == DEVICE_NOTIFY_WINDOW_HANDLE);
    return (HPOWERNOTIFY)0x500;
}

static VOID SignIn(DWORD Tick)
{
    memset(&Session, 0, sizeof(Session));
    Session.UserToken = (HANDLE)0x42;
    Session.LogonState = STATE_LOGGED_ON;
    HasUserValue = HasPolicy = KeptOn = TimerRuns = FALSE;
    HeldFrom = HeldUntil = Wakes = 0;
    Released = Tick - 60 * MINUTE;
    Monitors = 1;
    Now = LastInput = Tick;
    Locks = 0;
    StartAutoLock(&Session);
}

/* Let the timer run for that long, or until the lock is asked for */
static DWORD Pass(DWORD Time)
{
    DWORD Start = Now;

    while (TimerRuns && !Locks && Now - Start + TimerDelay <= Time)
    {
        Now += TimerDelay;
        Wakes++;
        CheckAutoLock(&Session);
    }
    return Now - Start;
}

static VOID MoveLid(DWORD Open)
{
    union
    {
        POWERBROADCAST_SETTING Setting;
        BYTE Bytes[sizeof(POWERBROADCAST_SETTING) + sizeof(DWORD)];
    } Buffer;

    Buffer.Setting.PowerSetting = LidSwitchStateChange;
    Buffer.Setting.DataLength = sizeof(Open);
    memcpy(Buffer.Setting.Data, &Open, sizeof(Open));
    HandleLidChange(&Session, &Buffer.Setting);
}

static VOID TestDelay(VOID)
{
    SignIn(5000000);
    CHECK(Pass(60 * MINUTE) == 10 * MINUTE && Locks == 1);
    CHECK(TimerRuns);
    Session.LogonState = STATE_LOCKED;
    CheckAutoLock(&Session);
    CHECK(!TimerRuns && Locks == 1);

    /* The unlock gives a full delay again, also when no key was pressed for it */
    Session.LogonState = STATE_LOGGED_ON;
    Locks = 0;
    StartAutoLock(&Session);
    CHECK(Pass(60 * MINUTE) == 10 * MINUTE && Locks == 1);

    SignIn(0xFFFFFFFF - 3 * MINUTE);
    CHECK(Pass(60 * MINUTE) == 10 * MINUTE && Locks == 1);

    SignIn(5000000);
    Pass(9 * MINUTE);
    LastInput = Now - 30 * SECOND;
    CHECK(Pass(60 * MINUTE) == 9 * MINUTE + 30 * SECOND && Locks == 1);

    SignIn(5000000);
    HasUserValue = TRUE;
    UserSeconds = 90;
    CheckAutoLock(&Session);
    CHECK(Pass(60 * MINUTE) == 90 * SECOND && Locks == 1);

    SignIn(5000000);
    HasUserValue = TRUE;
    UserSeconds = 0;
    Pass(24 * 60 * MINUTE);
    CHECK(!Locks && TimerRuns);
    CHECK(GetAutoLockDelay(&Session) == INFINITE);
}

static VOID TestFilm(VOID)
{
    SignIn(5000000);
    KeptOn = TRUE;
    Pass(120 * MINUTE);
    CHECK(!Locks);
    KeptOn = FALSE;
    Released = Now;
    CHECK(Pass(60 * MINUTE) == 10 * MINUTE && Locks == 1);
    CHECK(Wakes <= 131);
}

/* The release comes between two checks */
static VOID TestRelease(VOID)
{
    DWORD Offset;

    for (Offset = 0; Offset <= 2 * MINUTE; Offset += 700)
    {
        SignIn(5000000);
        HasUserValue = TRUE;
        UserSeconds = 60;
        HeldFrom = Now;
        HeldUntil = Now + 3 * MINUTE + Offset;
        CheckAutoLock(&Session);
        Pass(60 * MINUTE);
        CHECK(Locks == 1 && Now == HeldUntil + MINUTE && Wakes <= 7);
    }

    /* The whole film comes between two checks */
    for (Offset = 0; Offset < 10 * MINUTE - 5 * SECOND; Offset += 700)
    {
        SignIn(5000000);
        HeldFrom = Now + Offset;
        HeldUntil = HeldFrom + (Offset % 1400 ? 1 : 5 * SECOND);
        Pass(60 * MINUTE);
        CHECK(Locks == 1 && Now == HeldUntil + 10 * MINUTE && Wakes <= 21);
    }

    SignIn(5000000);
    HeldFrom = Now + 485 * SECOND;
    HeldUntil = Now + 535 * SECOND;
    CHECK(Pass(60 * MINUTE) == 1135 * SECOND && Locks == 1);

    SignIn(5000000);
    HasPolicy = TRUE;
    PolicySeconds = 120;
    HeldFrom = Now;
    HeldUntil = Now + 119 * SECOND;
    CheckAutoLock(&Session);
    CHECK(Pass(60 * MINUTE) == 2 * MINUTE && Locks == 1);
}

static VOID TestPolicy(VOID)
{
    SignIn(5000000);
    HasPolicy = TRUE;
    PolicySeconds = 300;
    CHECK(Pass(60 * MINUTE) == 5 * MINUTE && Locks == 1);

    SignIn(5000000);
    HasPolicy = HasUserValue = KeptOn = TRUE;
    PolicySeconds = 900;
    UserSeconds = 0;
    CHECK(Pass(60 * MINUTE) == 15 * MINUTE && Locks == 1);

    SignIn(5000000);
    HasPolicy = TRUE;
    PolicySeconds = 0;
    CHECK(Pass(60 * MINUTE) == 10 * MINUTE && Locks == 1);

    SignIn(5000000);
    HasPolicy = TRUE;
    PolicySeconds = 0xFFFFFFFF;
    CHECK(Pass(60 * MINUTE) == 10 * MINUTE && Locks == 1);
}

static VOID TestLid(VOID)
{
    SignIn(5000000);
    WatchLid(&Session);
    CHECK(Session.LidNotification != NULL);
    MoveLid(0);
    CHECK(!Locks);
    MoveLid(1);
    CHECK(!Locks);
    MoveLid(0);
    CHECK(Locks == 1);
    MoveLid(0);
    CHECK(Locks == 1);

    MoveLid(1);
    Monitors = 2;
    MoveLid(0);
    CHECK(Locks == 1);

    Monitors = 1;
    MoveLid(1);
    Session.LogonState = STATE_LOGGED_OFF;
    MoveLid(0);
    CHECK(Locks == 1);
}

static VOID TestLiveSystem(VOID)
{
    SignIn(5000000);
    KillTimer(NULL, WL_TIMER_AUTO_LOCK);
    Session.LiveSystem = TRUE;
    StartAutoLock(&Session);
    WatchLid(&Session);
    CHECK(!TimerRuns && !Session.LidNotification);
    MoveLid(1);
    MoveLid(0);
    CHECK(!Locks && GetAutoLockDelay(&Session) == INFINITE);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    TestDelay();
    TestFilm();
    TestRelease();
    TestPolicy();
    TestLid();
    TestLiveSystem();
    CHECK(Impersonations == 0);

    printf("%u checks, %u failures\n", Checks, Failures);
    return Failures != 0;
}
