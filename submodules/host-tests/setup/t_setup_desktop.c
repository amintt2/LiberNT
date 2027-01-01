/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Setup runs only on a desktop that is shown, and a person always finds a way out
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>

/* The host C library has its own timeval */
#define timeval winlogon_timeval
#include "base/system/winlogon/sas.c"
#include "base/system/winlogon/desktop.c"
#include "base/system/winlogon/setup.c"
#undef timeval

#define CHECK(e) \
    do { Checks++; if (!(e)) { Failures++; printf("line %d: check failed: %s\n", __LINE__, #e); } } while (0)
#define USER    ((HDESK)0x61)
#define SECURE  ((HDESK)0x62)
#define WINDOW  ((HWND)0x64)
#define PROCESS ((HANDLE)0x65)
#define THREAD  ((HANDLE)0x66)
#define FOREVER 1000

static unsigned Checks, Failures;
static WLSESSION Session;
PWLSESSION WLSession = &Session;
HINSTANCE hAppInstance;
static HDESK Input, Own;
static unsigned Broken, NoProcess, NoRestart, Asked, Waits, Starts, Screens, Shutdowns, Threads;
static INT Answers[4];
static DWORD Choice;
static BOOL StartedHidden, ScreenPosted;
static jmp_buf Restart;

int ros_dbg_log(enum __wine_debug_class cls, struct __wine_debug_channel *ch, const char *file, const char *func,
                const int line, const char *format, ...)
{
    return 0;
}
const char *wine_dbgstr_wn(const WCHAR *String, int Count) { return ""; }

BOOL WINAPI LockWindowStation(HWINSTA Station) { return TRUE; }
BOOL WINAPI UnlockWindowStation(HWINSTA Station) { return TRUE; }
UINT_PTR WINAPI SetTimer(HWND Window, UINT_PTR Timer, UINT Delay, TIMERPROC Procedure) { return Timer; }
BOOL WINAPI KillTimer(HWND Window, UINT_PTR Timer) { return TRUE; }
DWORD WINAPI GetLastError(VOID) { return 0; }
LONG_PTR WINAPI GetWindowLongPtrA(HWND Window, INT Index) { return (LONG_PTR)&Session; }
LRESULT WINAPI DefWindowProcA(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam) { return 0; }
BOOL WINAPI CloseHandle(HANDLE Handle) { return TRUE; }
BOOL RemoveStatusMessage(PWLSESSION Current) { return TRUE; }
BOOL DisplayStatusMessage(PWLSESSION Current, HDESK Desktop, UINT Id) { return TRUE; }
VOID CallNotificationDlls(PWLSESSION Current, NOTIFICATION_TYPE Type) { }
VOID StopDesktopCompositorWatch(PWLSESSION Current) { }
HANDLE WINAPI OpenEventW(DWORD Access, BOOL Inherit, LPCWSTR Name) { return NULL; }
BOOL WINAPI DestroyWindow(HWND Window) { return TRUE; }
BOOL WINAPI UnregisterClassW(LPCWSTR Name, HINSTANCE Instance) { return TRUE; }
HANDLE WINAPI GetProcessHeap(VOID) { return NULL; }
PVOID WINAPI HeapAlloc(HANDLE Heap, DWORD Flags, SIZE_T Size) { return calloc(1, Size); }
BOOL WINAPI HeapFree(HANDLE Heap, DWORD Flags, PVOID Memory) { free(Memory); return TRUE; }
NTSTATUS NTAPI RtlAdjustPrivilege(ULONG Privilege, BOOLEAN Enable, BOOLEAN Client, PBOOLEAN Previous) { return 0; }
LONG WINAPI RegCloseKey(HKEY Key) { return ERROR_SUCCESS; }

BOOL WINAPI SwitchDesktop(HDESK Desktop)
{
    if (Desktop == USER && Broken)
    {
        Broken--;
        return FALSE;
    }
    Input = Desktop;
    return TRUE;
}

BOOL WINAPI SetThreadDesktop(HDESK Desktop)
{
    Own = Desktop;
    return TRUE;
}

INT WINAPI LoadStringW(HINSTANCE Instance, UINT Id, LPWSTR Buffer, INT Size)
{
    CHECK(Id == IDS_SETUP_NOT_SHOWN || Id == IDS_SETUP_NOT_SHOWN_TITLE);
    Buffer[0] = 0;
    return 1;
}

INT WINAPI MessageBoxW(HWND Owner, LPCWSTR Text, LPCWSTR Caption, UINT Type)
{
    CHECK(Input == SECURE && Own == SECURE && (Type & MB_TYPEMASK) == MB_RETRYCANCEL);
    if (Asked == ARRAYSIZE(Answers))
        longjmp(Restart, 2);
    return Answers[Asked++];
}

VOID WINAPI Sleep(DWORD Milliseconds)
{
    CHECK(Milliseconds && Milliseconds <= 1000);
    if (++Waits == FOREVER)
        longjmp(Restart, 2);
}

LRESULT WINAPI SendMessageW(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam)
{
    CHECK(Window == WINDOW);
    return SASWindowProc(Window, Message, WParam, LParam);
}

BOOL WINAPI PostMessageW(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam)
{
    CHECK(Window == WINDOW && Message == WLX_WM_SAS && WParam == WLX_SAS_TYPE_CTRL_ALT_DEL);
    ScreenPosted = TRUE;
    return TRUE;
}

HANDLE WINAPI CreateThread(LPSECURITY_ATTRIBUTES Attributes, SIZE_T StackSize, LPTHREAD_START_ROUTINE Start,
                           LPVOID Parameter, DWORD Flags, LPDWORD ThreadId)
{
    if (Start != LogoffShutdownThread)
    {
        Threads++;
        Start(Parameter);
    }
    return THREAD;
}

BOOL WINAPI GetExitCodeThread(HANDLE Thread, LPDWORD Code)
{
    *Code = !NoRestart;
    if (NoRestart)
        NoRestart--;
    return TRUE;
}

NTSTATUS NTAPI NtShutdownSystem(SHUTDOWN_ACTION Action)
{
    CHECK(Action == ShutdownReboot);
    Shutdowns++;
    longjmp(Restart, 1);
}

BOOL WINAPI CreateProcessW(LPCWSTR Application, LPWSTR CommandLine, LPSECURITY_ATTRIBUTES ProcessAttributes,
                           LPSECURITY_ATTRIBUTES ThreadAttributes, BOOL Inherit, DWORD Flags, LPVOID Environment,
                           LPCWSTR Directory, LPSTARTUPINFOW StartupInfo, LPPROCESS_INFORMATION Information)
{
    StartedHidden |= Input != USER;
    if (NoProcess)
    {
        NoProcess--;
        return FALSE;
    }
    Starts++;
    Information->hProcess = Information->hThread = PROCESS;
    return TRUE;
}

DWORD WINAPI WaitForSingleObject(HANDLE Handle, DWORD Milliseconds) { return WAIT_OBJECT_0; }
BOOL WINAPI GetExitCodeProcess(HANDLE Process, LPDWORD Code)
{
    *Code = 0;
    return TRUE;
}

LONG WINAPI RegOpenKeyExW(HKEY Key, LPCWSTR SubKey, DWORD Options, REGSAM Desired, PHKEY Result)
{
    *Result = (HKEY)1;
    return ERROR_SUCCESS;
}

LONG WINAPI RegQueryValueExW(HKEY Key, LPCWSTR Name, LPDWORD Reserved, LPDWORD Type, LPBYTE Data, LPDWORD Size)
{
    if (Name[0] == 'C')
    {
        *Type = REG_SZ;
        memset(Data, 0, 4);
        Data[0] = 's';
        *Size = 4;
        return ERROR_SUCCESS;
    }
    *Type = REG_DWORD;
    *(DWORD *)Data = 1;
    *Size = sizeof(DWORD);
    return ERROR_SUCCESS;
}

static int WINAPI AskLive(PVOID Context, DWORD Type, PVOID Reserved)
{
    CHECK(Input == SECURE);
    Screens++;
    return Choice;
}

static int Begin(BOOL Live, unsigned Failing, INT First, INT Second)
{
    Session.LogonState = STATE_INIT;
    Session.LiveSystem = Live;
    Session.LiveSas = Session.DesktopPending = FALSE;
    Session.SASWindow = WINDOW;
    Broken = Failing;
    memset(Answers, 0, sizeof(Answers));
    Answers[0] = First;
    Answers[1] = Second;
    Input = Own = SECURE;
    NoProcess = NoRestart = Asked = Waits = Starts = Screens = Shutdowns = Threads = 0;
    StartedHidden = ScreenPosted = FALSE;
    SetupWaits = FALSE;
    return 0;
}

#define RUN(Call) do { Ended = setjmp(Restart); if (!Ended) { Call; } } while (0)

static BOOL IsRunning(unsigned Questions, unsigned Delays)
{
    return Input == USER && Starts == 1 && !StartedHidden && Asked == Questions && Waits == Delays && !Shutdowns &&
           !SetupWaits;
}

int main(void)
{
    volatile int Ended;

    setvbuf(stdout, NULL, _IONBF, 0);
    Session.ApplicationDesktop = USER;
    Session.WinlogonDesktop = SECURE;
    Session.Gina.Functions.WlxLoggedOnSAS = AskLive;

    Begin(FALSE, 0, 0, 0);
    RUN(RunSetupThreadProc(NULL));
    CHECK(!Ended && IsRunning(0, 0));

    Begin(FALSE, 1, 0, 0);
    RUN(RunSetupThreadProc(NULL));
    CHECK(!Ended && IsRunning(0, 1));

    Begin(FALSE, 7, IDRETRY, 0);
    RUN(RunSetupThreadProc(NULL));
    CHECK(!Ended && IsRunning(1, 7));

    Begin(FALSE, FOREVER, IDRETRY, IDCANCEL);
    RUN(RunSetupThreadProc(NULL));
    CHECK(Ended == 1 && Asked == 2 && Shutdowns == 1 && !Starts && Input == SECURE);

    /* The restart fails as well: the question comes back */
    Begin(FALSE, FOREVER, IDCANCEL, IDCANCEL);
    NoRestart = 1;
    RUN(RunSetupThreadProc(NULL));
    CHECK(Ended == 1 && Asked == 2 && Shutdowns == 1 && !Starts && !Threads);

    /* No box can be shown: it goes on trying, with a delay */
    Begin(FALSE, 12, 0, 0);
    RUN(RunSetupThreadProc(NULL));
    CHECK(!Ended && IsRunning(2, 12));

    Begin(FALSE, 0, IDRETRY, 0);
    NoProcess = 1;
    RUN(RunSetupThreadProc(NULL));
    CHECK(!Ended && IsRunning(1, 0));

    Begin(FALSE, 0, IDCANCEL, 0);
    NoProcess = 1;
    RUN(RunSetupThreadProc(NULL));
    CHECK(Ended == 1 && Asked == 1 && Shutdowns == 1 && Input == SECURE);

    /* Setup runs already, and a restart that it asked for fails */
    Begin(FALSE, 3, 0, 0);
    Input = USER;
    NoRestart = 1;
    RUN(DoGenericAction(&Session, WLX_SAS_ACTION_SHUTDOWN_REBOOT));
    CHECK(!Ended && Input == USER && Threads == 1 && Waits == 2 && !Asked && !SetupWaits);

    Begin(TRUE, 2, 0, 0);
    Choice = WLX_SAS_ACTION_NONE;
    Input = USER;
    SASWindowProc(WINDOW, WLX_WM_SAS, WLX_SAS_TYPE_CTRL_ALT_DEL, 0);
    CHECK(Screens == 1 && Input == SECURE && ScreenPosted);
    ScreenPosted = FALSE;
    SASWindowProc(WINDOW, WLX_WM_SAS, WLX_SAS_TYPE_CTRL_ALT_DEL, 0);
    CHECK(Screens == 2 && Input == SECURE && ScreenPosted);
    ScreenPosted = FALSE;
    SASWindowProc(WINDOW, WLX_WM_SAS, WLX_SAS_TYPE_CTRL_ALT_DEL, 0);
    CHECK(Screens == 3 && Input == USER && !ScreenPosted && !Threads);

    /* Setup is over: a late try leaves the sign-in screen alone */
    Begin(FALSE, 0, 0, 0);
    Session.LogonState = STATE_LOGGED_OFF;
    CHECK(!SASWindowProc(WINDOW, WL_WM_SETUP_DESKTOP, TRUE, 0) && Input == SECURE);

    printf("%u checks, %u failures\n", Checks, Failures);
    return Failures != 0;
}
