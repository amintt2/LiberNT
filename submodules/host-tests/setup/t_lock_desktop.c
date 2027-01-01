/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     No program of the user can take the input from the Winlogon desktop, also when a switch fails
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The host C library has its own timeval */
#define timeval winlogon_timeval
#include "base/system/winlogon/winlogon.h"
#undef RtlGetProcessHeap
#define RtlGetProcessHeap() NULL
#include "base/system/winlogon/sas.c"
#include "base/system/winlogon/desktop.c"
#undef timeval

#define CHECK(e) \
    do { Checks++; if (!(e)) { Failures++; printf("line %d: check failed: %s\n", __LINE__, #e); } } while (0)
#define USER    ((HDESK)0x61)
#define SECURE  ((HDESK)0x62)
#define STATION ((HWINSTA)0x63)
#define WINDOW  ((HWND)0x64)
#define RETRY_TIMER 4

static unsigned Checks, Failures;
static WLSESSION Session;
static HDESK Input;
static BOOL StationLocked, LockOk, Retrying, NoStation, Opened;
static HDESK Broken;
static DWORD Error, Answer, Notices, Locks, Unlocks, Asked, Suspends;
static LRESULT Reply;
static HDESK AskedOn;

/* Every call that Winlogon makes is a moment at which a program of the user tries to leave the lock screen */
static VOID Attack(VOID)
{
    CHECK(Input != SECURE || StationLocked || Opened);
}

int ros_dbg_log(enum __wine_debug_class cls, struct __wine_debug_channel *ch, const char *file, const char *func,
                const int line, const char *format, ...)
{
    return 0;
}

BOOL WINAPI LockWindowStation(HWINSTA Station)
{
    CHECK(Station == STATION);
    if (NoStation)
        return FALSE;
    return StationLocked = TRUE;
}

BOOL WINAPI UnlockWindowStation(HWINSTA Station)
{
    BOOL Previous = StationLocked;

    CHECK(Station == STATION && Input == USER);
    StationLocked = FALSE;
    return Previous;
}

BOOL WINAPI SwitchDesktop(HDESK Desktop)
{
    CHECK(Desktop == USER || Desktop == SECURE);
    if (Desktop == Broken)
        return FALSE;
    Input = Desktop;
    Attack();
    return TRUE;
}

DWORD WINAPI GetLastError(VOID) { return Error; }
DWORD WINAPI GetTickCount(VOID) { return 0; }

UINT_PTR WINAPI SetTimer(HWND Window, UINT_PTR Timer, UINT Delay, TIMERPROC Procedure)
{
    CHECK(Window == WINDOW && Timer == RETRY_TIMER && Delay && Delay <= 1000);
    Attack();
    Retrying = TRUE;
    return Timer;
}

BOOL WINAPI KillTimer(HWND Window, UINT_PTR Timer)
{
    CHECK(Window == WINDOW && Timer == RETRY_TIMER);
    Attack();
    Retrying = FALSE;
    return TRUE;
}

BOOL WINAPI ReplyMessage(LRESULT Result)
{
    Attack();
    Reply = Result;
    return TRUE;
}

static LRESULT Send(UINT Message, WPARAM WParam)
{
    LRESULT Result = SASWindowProc(WINDOW, Message, WParam, 0);

    Attack();
    return Result;
}

static BOOL Posted;

BOOL WINAPI PostMessageW(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam)
{
    CHECK(Window == WINDOW && (Message == WLX_WM_REMOTE_LOCKED || Message == WLX_WM_SAS));
    Attack();
    Posted |= Message == WLX_WM_REMOTE_LOCKED;
    return TRUE;
}

LONG_PTR WINAPI GetWindowLongPtrA(HWND Window, INT Index) { return (LONG_PTR)&Session; }
LRESULT WINAPI DefWindowProcA(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam) { return 0; }
BOOL WINAPI RegisterHotKey(HWND Window, int Id, UINT Modifiers, UINT Key) { return TRUE; }
LONG WINAPI RegOpenKeyExW(HKEY Key, LPCWSTR Name, DWORD Options, REGSAM Access, PHKEY Result)
{
    return ERROR_FILE_NOT_FOUND;
}
LONG WINAPI RegCloseKey(HKEY Key) { return ERROR_SUCCESS; }
HWND WINAPI GetDesktopWindow(VOID) { return NULL; }
BOOL StartRemoteConsole(PWLSESSION Current) { return TRUE; }
DWORD GetAutoLockDelay(PWLSESSION Current) { return INFINITE; }
VOID StartAutoLock(PWLSESSION Current) { Attack(); }
VOID HandleConsoleSignIn(PWLSESSION Current) { Attack(); }
VOID HandleRemoteLogonDone(PWLSESSION Current) { Attack(); }
VOID CloseAllDialogWindows(VOID) { Attack(); }
VOID ReturnToSetup(PWLSESSION Current) { CHECK(ShowUserDesktop(Current)); }
BOOL RemoveStatusMessage(PWLSESSION Current) { Attack(); return TRUE; }

NTSTATUS NTAPI NtPowerInformation(POWER_INFORMATION_LEVEL Level, PVOID In, ULONG InSize, PVOID Out, ULONG OutSize)
{
    memset(Out, 0, OutSize);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI NtInitiatePowerAction(POWER_ACTION Action, SYSTEM_POWER_STATE State, ULONG Flags, BOOLEAN Asynchronous)
{
    CHECK(Asynchronous);
    Suspends++;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI RtlAdjustPrivilege(ULONG Privilege, BOOLEAN Enable, BOOLEAN Client, PBOOLEAN Previous)
{
    return STATUS_SUCCESS;
}

VOID CallNotificationDlls(PWLSESSION Current, NOTIFICATION_TYPE Type)
{
    Attack();
    Locks += Type == LockHandler;
    Unlocks += Type == UnlockHandler;
}

static BOOL WINAPI IsLockOk(PVOID Context) { Attack(); return LockOk; }
static VOID WINAPI LockedNotice(PVOID Context) { Attack(); Notices++; }
static BOOL WINAPI SaverNotify(PVOID Context, BOOL *Secure) { *Secure = TRUE; return TRUE; }

static BOOL LockedMeanwhile;

static int WINAPI Ask(PVOID Context, DWORD Type)
{
    Attack();
    Asked++;
    AskedOn = Input;
    if (LockedMeanwhile)
    {
        LockedMeanwhile = FALSE;
        Send(WM_LOGONNOTIFY, LN_LOCK_WORKSTATION);
    }
    return Answer;
}

static int WINAPI AskSignedIn(PVOID Context, DWORD Type, PVOID Reserved) { return Ask(Context, Type); }

static BOOL LockRefused;

VOID StartScreenSaver(PWLSESSION Current)
{
    Current->ScreenSaverRuns = TRUE;
    Reply = -1;
    LockRefused = !Send(WM_LOGONNOTIFY, LN_LOCK_WORKSTATION);
    Current->ScreenSaverRuns = FALSE;
}

/* As in screensaver.c, which has a test of its own */
VOID EndScreenSaver(PWLSESSION Current, BOOL Lock)
{
    CHECK(Lock && Current->ScreenSaverRuns);
    ShowWinlogonDesktop(Current);
    Current->LockAfterScreenSaver = TRUE;
}

static BOOL UserDesktopShown, NoSignOut;
static HDESK MessageOn;
static DWORD SignOuts;

BOOL DisplayStatusMessage(PWLSESSION Current, HDESK Desktop, UINT Id)
{
    Attack();
    UserDesktopShown |= Input == USER;
    if (Id == IDS_LOGGINGOFF)
        MessageOn = Desktop;
    return TRUE;
}

HANDLE WINAPI CreateThread(LPSECURITY_ATTRIBUTES Attributes, SIZE_T StackSize, LPTHREAD_START_ROUTINE Procedure,
                           LPVOID Parameter, DWORD Flags, LPDWORD ThreadId)
{
    return (HANDLE)0x65;
}

BOOL WINAPI GetExitCodeThread(HANDLE Thread, LPDWORD Code)
{
    *Code = !NoSignOut;
    return TRUE;
}

DWORD WINAPI WaitForSingleObject(HANDLE Handle, DWORD Milliseconds) { return WAIT_OBJECT_0; }
BOOL WINAPI CloseHandle(HANDLE Handle) { return TRUE; }
HANDLE WINAPI GetProcessHeap(VOID) { return NULL; }
PVOID WINAPI HeapAlloc(HANDLE Heap, DWORD Flags, SIZE_T Size) { return calloc(1, Size); }
BOOL WINAPI HeapFree(HANDLE Heap, DWORD Flags, PVOID Memory) { free(Memory); return TRUE; }
LOGICAL NTAPI RtlFreeHeap(PVOID Heap, ULONG Flags, PVOID Memory) { return TRUE; }
VOID StopDesktopCompositorWatch(PWLSESSION Current) { }
BOOL WINAPI AllocateAndInitializeSid(PSID_IDENTIFIER_AUTHORITY Authority, BYTE Count, DWORD A, DWORD B, DWORD C,
                                     DWORD D, DWORD E, DWORD F, DWORD G, DWORD H, PSID *Sid)
{
    *Sid = &Session;
    return TRUE;
}
DWORD WINAPI SetEntriesInAclA(ULONG Count, PEXPLICIT_ACCESSA Entries, PACL Old, PACL *New) { return ERROR_SUCCESS; }
BOOL WINAPI InitializeSecurityDescriptor(PSECURITY_DESCRIPTOR Descriptor, DWORD Revision) { return TRUE; }
BOOL WINAPI SetSecurityDescriptorDacl(PSECURITY_DESCRIPTOR Descriptor, BOOL Present, PACL Acl, BOOL Default)
{
    return TRUE;
}
HMODULE WINAPI LoadLibraryW(LPCWSTR Name) { return NULL; }
BOOL WINAPI SetWindowStationUser(HWINSTA Station, LUID *Id, PSID Sid, DWORD Size) { return TRUE; }
BOOL WINAPI UpdatePerUserSystemParameters(DWORD Reserved, BOOL Enable) { return TRUE; }
BOOL UpdateNamedObjectAccess(HANDLE Token, BOOL Add) { return TRUE; }
VOID SetSessionLogon(HANDLE Token) { }
VOID EndRemoteOnlySession(VOID) { }
static BOOL WINAPI IsLogoffOk(PVOID Context) { return TRUE; }
static VOID WINAPI SignedOut(PVOID Context) { SignOuts++; }
static VOID WINAPI SignInNotice(PVOID Context) { CHECK(Input == SECURE); }

static VOID Start(LOGON_STATE State, HDESK Desktop)
{
    Session.LogonState = State;
    Session.LiveSystem = Session.LiveSas = FALSE;
    Session.LockAfterScreenSaver = FALSE;
    Broken = NULL;
    NoStation = FALSE;
    Input = Desktop;
    StationLocked = Desktop == SECURE;
    LockOk = TRUE;
    Posted = FALSE;
    Answer = WLX_SAS_ACTION_NONE;
    Notices = Locks = Unlocks = Asked = Suspends = 0;
    Reply = -1;
}

static VOID Press(VOID)
{
    Send(WLX_WM_SAS, WLX_SAS_TYPE_CTRL_ALT_DEL);
}

static BOOL IsOpen(VOID)
{
    return Input == USER && !StationLocked && Session.LogonState == STATE_LOGGED_ON && !Retrying;
}

static BOOL IsShut(VOID)
{
    return Input == SECURE && StationLocked && Session.LogonState == STATE_LOCKED && !Retrying;
}

static VOID TestLock(VOID)
{
    Start(STATE_LOGGED_ON, USER);
    CHECK(Send(WM_LOGONNOTIFY, LN_LOCK_WORKSTATION) && Reply == TRUE && IsShut() && Locks == 1 && Notices == 1);
    CHECK(Send(WM_LOGONNOTIFY, LN_LOCK_WORKSTATION) && IsShut() && Locks == 1);

    Press();
    CHECK(IsShut() && Asked == 1 && !Unlocks);
    Answer = WLX_SAS_ACTION_UNLOCK_WKSTA;
    Press();
    CHECK(IsOpen() && Asked == 2 && Unlocks == 1);

    Start(STATE_LOGGED_ON, USER);
    LockOk = FALSE;
    CHECK(Send(WM_LOGONNOTIFY, LN_LOCK_WORKSTATION) && IsOpen() && !Locks);
}

static VOID TestLockFails(VOID)
{
    Start(STATE_LOGGED_ON, USER);
    Broken = SECURE;
    CHECK(!Send(WM_LOGONNOTIFY, LN_LOCK_WORKSTATION) && !Reply);
    CHECK(Session.LogonState == STATE_LOCKED && StationLocked && Retrying && Locks == 1);
    CHECK(!Send(WM_LOGONNOTIFY, LN_LOCK_WORKSTATION));
    Send(WM_TIMER, RETRY_TIMER);
    CHECK(StationLocked && Retrying);
    Broken = NULL;
    Send(WM_TIMER, RETRY_TIMER);
    CHECK(IsShut());

    /* A timer message that comes late changes nothing */
    Answer = WLX_SAS_ACTION_UNLOCK_WKSTA;
    Press();
    Send(WM_TIMER, RETRY_TIMER);
    CHECK(IsOpen());

    /* The keys try as well, before the question is asked */
    Start(STATE_LOGGED_ON, USER);
    Broken = SECURE;
    Send(WM_LOGONNOTIFY, LN_LOCK_WORKSTATION);
    Broken = NULL;
    Press();
    CHECK(Asked == 1 && AskedOn == SECURE && IsShut());

    Start(STATE_LOGGED_ON, USER);
    NoStation = TRUE;
    Opened = TRUE;
    CHECK(!Send(WM_LOGONNOTIFY, LN_LOCK_WORKSTATION) && !Reply && Input == SECURE && Retrying);
    Opened = NoStation = FALSE;
    Send(WM_TIMER, RETRY_TIMER);
    CHECK(IsShut());
}

static VOID TestReturnFails(VOID)
{
    Start(STATE_LOCKED, SECURE);
    Broken = USER;
    Answer = WLX_SAS_ACTION_UNLOCK_WKSTA;
    Press();
    CHECK(IsShut() && Posted && !Unlocks && !Locks);
    Notices = 0;
    Send(WLX_WM_REMOTE_LOCKED, 0);
    CHECK(Notices == 1);
    Broken = NULL;
    Press();
    CHECK(IsOpen() && Unlocks == 1);

    Start(STATE_LOGGED_ON, USER);
    Broken = USER;
    Press();
    CHECK(Asked == 1 && AskedOn == SECURE && IsShut() && Posted && Locks == 1);
    Broken = NULL;
    Answer = WLX_SAS_ACTION_UNLOCK_WKSTA;
    Press();
    CHECK(IsOpen());
}

static VOID TestKeys(VOID)
{
    static const DWORD Answers[] = {WLX_SAS_ACTION_NONE, WLX_SAS_ACTION_SHUTDOWN_SLEEP,
                                    WLX_SAS_ACTION_SHUTDOWN_HIBERNATE};
    unsigned i;

    for (i = 0; i < ARRAYSIZE(Answers); i++)
    {
        Start(STATE_LOGGED_ON, USER);
        Answer = Answers[i];
        Press();
        CHECK(Asked == 1 && AskedOn == SECURE && IsOpen() && Suspends == (i != 0));
    }

    Start(STATE_LOGGED_ON, USER);
    Answer = WLX_SAS_ACTION_LOCK_WKSTA;
    Press();
    CHECK(IsShut() && Locks == 1);

    Start(STATE_INIT, USER);
    Session.LiveSystem = TRUE;
    Press();
    CHECK(Asked == 1 && AskedOn == SECURE && Input == USER && !StationLocked && Session.LogonState == STATE_INIT);

    Start(STATE_INIT, USER);
    Send(WL_WM_SETUP_DONE, 0);
    CHECK(Input == SECURE && StationLocked);
}

/* The lock screen opens and closes inside the message loop of the Ctrl+Alt+Del screen */
static VOID TestLockWhileAsking(VOID)
{
    static const DWORD Answers[] = {WLX_SAS_ACTION_NONE, WLX_SAS_ACTION_TASKLIST, WLX_SAS_ACTION_LOCK_WKSTA,
                                    WLX_SAS_ACTION_SHUTDOWN_SLEEP, WLX_SAS_ACTION_UNLOCK_WKSTA};
    unsigned i;

    for (i = 0; i < ARRAYSIZE(Answers); i++)
    {
        Start(STATE_LOGGED_ON, USER);
        LockedMeanwhile = TRUE;
        Answer = Answers[i];
        Press();
        CHECK(Asked == 1 && IsShut() && Locks == 1 && Notices == 1 && !Unlocks && !Suspends);

        Answer = WLX_SAS_ACTION_UNLOCK_WKSTA;
        Press();
        CHECK(Asked == 2 && IsOpen() && Unlocks == 1);
    }

    Start(STATE_LOCKED, SECURE);
    LockedMeanwhile = TRUE;
    Press();
    CHECK(Asked == 1 && IsShut() && !Locks && !Unlocks);
}

static VOID TestScreenSaver(VOID)
{
    Start(STATE_LOGGED_ON, USER);
    Send(WM_LOGONNOTIFY, LN_START_SCREENSAVE);
    CHECK(!LockRefused && IsShut() && Locks == 1);

    Start(STATE_LOGGED_ON, USER);
    Broken = SECURE;
    Send(WM_LOGONNOTIFY, LN_START_SCREENSAVE);
    CHECK(LockRefused && StationLocked && Retrying && Session.LogonState == STATE_LOCKED);
    Broken = NULL;
    Send(WM_TIMER, RETRY_TIMER);
    CHECK(IsShut());
}

static VOID TestSignOut(VOID)
{
    static const LOGON_STATE States[] = {STATE_LOCKED, STATE_LOGGED_ON};
    unsigned i;

    for (i = 0; i < ARRAYSIZE(States); i++)
    {
        BOOL Locked = States[i] == STATE_LOCKED;

        Start(States[i], Locked ? SECURE : USER);
        UserDesktopShown = FALSE;
        MessageOn = NULL;
        SignOuts = 0;
        Send(WM_LOGONNOTIFY, LN_LOGOFF);
        CHECK(SignOuts == 1 && Session.LogonState == STATE_LOGGED_OFF && Input == SECURE && StationLocked);
        CHECK(UserDesktopShown == !Locked && MessageOn == (Locked ? SECURE : USER));
    }

    /* From the lock screen, after Ctrl+Alt+Del */
    Start(STATE_LOCKED, SECURE);
    UserDesktopShown = FALSE;
    Answer = WLX_SAS_ACTION_LOGOFF;
    Press();
    CHECK(Session.LogonState == STATE_LOGGED_OFF && Input == SECURE && !UserDesktopShown && MessageOn == SECURE);

    /* A program stops the sign-out, and the PC stays locked */
    Start(STATE_LOCKED, SECURE);
    UserDesktopShown = FALSE;
    NoSignOut = TRUE;
    Send(WM_LOGONNOTIFY, LN_LOGOFF);
    NoSignOut = FALSE;
    CHECK(IsShut() && !UserDesktopShown);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    Session.SASWindow = WINDOW;
    Session.InteractiveWindowStation = STATION;
    Session.ApplicationDesktop = USER;
    Session.WinlogonDesktop = SECURE;
    Session.Gina.Functions.WlxIsLockOk = IsLockOk;
    Session.Gina.Functions.WlxIsLogoffOk = IsLogoffOk;
    Session.Gina.Functions.WlxLogoff = SignedOut;
    Session.Gina.Functions.WlxDisplaySASNotice = SignInNotice;
    Session.Gina.Functions.WlxDisplayLockedNotice = LockedNotice;
    Session.Gina.Functions.WlxWkstaLockedSAS = Ask;
    Session.Gina.Functions.WlxLoggedOnSAS = AskSignedIn;
    Session.Gina.Functions.WlxScreenSaverNotify = SaverNotify;

    TestLock();
    TestLockFails();
    TestReturnFails();
    TestKeys();
    TestLockWhileAsking();
    TestScreenSaver();
    TestSignOut();

    printf("%u checks, %u failures\n", Checks, Failures);
    return Failures != 0;
}
