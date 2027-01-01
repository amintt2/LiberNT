/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The screen saver of Winlogon starts once, after the chosen time without input, and never when it is off
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdio.h>
#include <string.h>

/* The host C library has its own timeval */
#define timeval winlogon_timeval
#include "base/system/winlogon/screensaver.c"
#undef timeval

#define CHECK(e) do { Checks++; if (!(e)) { Failures++; printf("line %d: check failed: %s\n", __LINE__, #e); } } while (0)
#define END_THREAD  ((HANDLE)0x10)
#define PARAMETERS  ((HANDLE)0x20)
#define MINUTE      60000
#define STEPS       16

typedef struct _STEP
{
    DWORD Result;
    DWORD Elapsed;
    BOOL Input;
    UINT NewSeconds;
} STEP;

static unsigned Checks, Failures;
static DWORD Now, LastInput, Waits[STEPS];
static BOOL Enabled, SaverRuns, PostFails;
static UINT Seconds;
static const STEP *Script;
static ULONG Step, StepCount, Starts, Events, EndEvents;

int ros_dbg_log(enum __wine_debug_class cls, struct __wine_debug_channel *ch, const char *file, const char *func,
                const int line, const char *format, ...)
{
    return 0;
}
BOOL WINAPI ImpersonateLoggedOnUser(HANDLE Token) { return TRUE; }
BOOL WINAPI RevertToSelf(VOID) { return TRUE; }
DWORD WINAPI GetLastError(VOID) { return 0; }
DWORD WINAPI GetTickCount(VOID) { return Now; }
BOOL WINAPI CloseHandle(HANDLE Handle) { return TRUE; }
BOOL WINAPI ResetEvent(HANDLE Event) { return TRUE; }
VOID CallNotificationDlls(PWLSESSION Session, NOTIFICATION_TYPE Type) { }
LONG WINAPI RegCloseKey(HKEY Key) { return ERROR_SUCCESS; }

HANDLE WINAPI CreateEventW(LPSECURITY_ATTRIBUTES Attributes, BOOL Manual, BOOL Initial, LPCWSTR Name)
{
    return (HANDLE)(ULONG_PTR)(0x100 + ++Events);
}

BOOL WINAPI SetEvent(HANDLE Event)
{
    if (Event == (HANDLE)0x300)
        EndEvents++;
    return TRUE;
}

BOOL WINAPI GetLastInputInfo(PLASTINPUTINFO Input)
{
    Input->dwTime = LastInput;
    return TRUE;
}

BOOL WINAPI PostMessageW(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam)
{
    if (Message == WLX_WM_SAS && WParam == WLX_SAS_TYPE_SCRNSVR_TIMEOUT)
    {
        if (PostFails)
            return FALSE;
        Starts++;
    }
    return TRUE;
}

BOOL WINAPI SystemParametersInfoW(UINT Action, UINT Parameter, PVOID Value, UINT Flags)
{
    if (Action == SPI_GETSCREENSAVETIMEOUT)
        *(PUINT)Value = Seconds;
    else if (Action == SPI_GETSCREENSAVEACTIVE)
        *(PBOOL)Value = Enabled;
    return TRUE;
}

DWORD WINAPI WaitForMultipleObjects(DWORD Count, const HANDLE *Handles, BOOL All, DWORD Timeout)
{
    const STEP *Current = &Script[Step];

    CHECK(Handles[0] == END_THREAD && Handles[1] == PARAMETERS && Count == 3);
    if (Step == StepCount)
        return WAIT_OBJECT_0;
    Waits[Step++] = Timeout;
    Now += Current->Elapsed;
    if (Current->Input)
        LastInput = Now;
    if (Current->NewSeconds)
        Seconds = Current->NewSeconds;
    return Current->Result;
}

static VOID Run(const STEP *Steps, ULONG Count, DWORD Tick, DWORD Input)
{
    static WLSESSION Session;

    Session.hEndOfScreenSaverThread = END_THREAD;
    Session.hScreenSaverParametersChanged = PARAMETERS;
    Session.ScreenSaverRuns = SaverRuns;
    memset(Waits, 0, sizeof(Waits));
    Script = Steps;
    StepCount = Count;
    Step = Starts = 0;
    Now = Tick;
    LastInput = Input;
    ScreenSaverThreadMain(&Session);
    CHECK(Step == Count);
}

/* Stubs that only the start of a saver needs; this user has chosen none */
LONG WINAPI RegOpenCurrentUser(REGSAM Access, PHKEY Key) { *Key = (HKEY)1; return ERROR_SUCCESS; }
LONG WINAPI RegOpenKeyExW(HKEY Key, LPCWSTR SubKey, DWORD Options, REGSAM Access, PHKEY Result)
{
    *Result = (HKEY)2;
    return ERROR_SUCCESS;
}
LONG WINAPI RegQueryValueExW(HKEY Key, LPCWSTR Name, LPDWORD Reserved, LPDWORD Type, LPBYTE Data, LPDWORD Size)
{
    return ERROR_FILE_NOT_FOUND;
}

int main(void)
{
    static const STEP Off[] = {{WAIT_OBJECT_0 + 1, 1000, FALSE}, {WAIT_OBJECT_0 + 1, 1000, FALSE}};
    static const STEP Idle[] = {{WAIT_TIMEOUT, 10 * MINUTE, FALSE}, {WAIT_OBJECT_0 + 2, MINUTE, TRUE}};
    static const STEP Busy[] = {{WAIT_TIMEOUT, 10 * MINUTE, TRUE}, {WAIT_TIMEOUT, 10 * MINUTE, FALSE},
                                {WAIT_OBJECT_0 + 2, 0, TRUE}};
    static const STEP Fails[] = {{WAIT_TIMEOUT, 10 * MINUTE, FALSE}, {WAIT_OBJECT_0 + 2, 5, FALSE},
                                 {WAIT_TIMEOUT, 10 * MINUTE, FALSE}, {WAIT_OBJECT_0 + 2, 5, FALSE}};
    /* The new time of one minute is over before the saver ends */
    static const STEP Change[] = {{WAIT_TIMEOUT, 10 * MINUTE, FALSE}, {WAIT_OBJECT_0 + 1, 2 * MINUTE, FALSE, 60},
                                  {WAIT_OBJECT_0 + 1, 2 * MINUTE, FALSE}, {WAIT_OBJECT_0 + 2, 2 * MINUTE, FALSE},
                                  {WAIT_TIMEOUT, MINUTE, FALSE}, {WAIT_OBJECT_0 + 2, 0, TRUE}};
    static const STEP Other[] = {{WAIT_OBJECT_0 + 2, 15 * MINUTE, FALSE}, {WAIT_TIMEOUT, 10 * MINUTE, FALSE},
                                 {WAIT_OBJECT_0 + 2, 0, TRUE}};
    static const STEP Refused[] = {{WAIT_TIMEOUT, 10 * MINUTE, FALSE}, {WAIT_TIMEOUT, 1000, TRUE}};
    static WLSESSION Session;

    setvbuf(stdout, NULL, _IONBF, 0);
    Seconds = 600;

    Enabled = FALSE;
    Run(Off, ARRAYSIZE(Off), 5000000, 4999000);
    CHECK(Starts == 0);
    CHECK(Waits[0] == INFINITE && Waits[1] == INFINITE);

    Enabled = TRUE;
    Run(Idle, ARRAYSIZE(Idle), 5000000, 5000000);
    CHECK(Starts == 1 && Waits[0] == 10 * MINUTE && Waits[1] == INFINITE);

    Run(Busy, ARRAYSIZE(Busy), 5000000, 5000000);
    CHECK(Starts == 1 && Waits[1] == 10 * MINUTE);

    /* The tick count returns to zero during the wait */
    Run(Idle, ARRAYSIZE(Idle), 0xFFFFFFFF - MINUTE, 0xFFFFFFFF - MINUTE);
    CHECK(Starts == 1 && Waits[0] == 10 * MINUTE);

    /* A saver that ends at once does not start again before another full wait */
    Run(Fails, ARRAYSIZE(Fails), 5000000, 5000000);
    CHECK(Starts == 2 && Waits[2] == 10 * MINUTE);

    /* A change of the settings does not end the wait for the saver */
    Run(Change, ARRAYSIZE(Change), 5000000, 5000000);
    CHECK(Starts == 2 && Waits[1] == INFINITE && Waits[2] == INFINITE && Waits[3] == INFINITE && Waits[4] == MINUTE);
    Seconds = 600;

    /* Nor does a saver that is turned off while it runs */
    Enabled = FALSE;
    Run(Idle + 1, 1, 5000000, 5000000);
    CHECK(Starts == 0 && Waits[0] == INFINITE);
    Enabled = TRUE;

    /* A saver that the worker did not ask for starts the delay again when it ends, and no second one is asked for */
    Run(Other, ARRAYSIZE(Other), 5000000, 5000000);
    CHECK(Starts == 1 && Waits[1] == 10 * MINUTE && Waits[2] == INFINITE);
    SaverRuns = TRUE;
    Run(Idle, ARRAYSIZE(Idle), 5000000, 5000000);
    CHECK(Starts == 0 && Waits[1] == INFINITE);
    SaverRuns = FALSE;

    PostFails = TRUE;
    Run(Refused, ARRAYSIZE(Refused), 5000000, 5000000);
    CHECK(Starts == 0 && Waits[1] == 10 * MINUTE);
    PostFails = FALSE;

    Session.hEndOfScreenSaver = (HANDLE)0x300;
    StartScreenSaver(&Session);
    CHECK(EndEvents == 1);

    printf("%u checks, %u failures\n", Checks, Failures);
    return Failures != 0;
}
