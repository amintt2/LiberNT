/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Who may switch the desktop, and what a sleep hears about the lock that it asked for
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include "subsystems/win/win32k/user/ntuser/desktop.c"
#define DbgDefaultChannel PowerDebugChannel
#include "subsystems/win/win32k/user/ntuser/power.c"
#include <hostrt.h>

#define HANDLE_OF_DESKTOP ((HDESK)0x44)

static PROCESSINFO Process;
static DESKTOP Shown, Other;
static WINSTATION_OBJECT Station, DisplayStation;
static ACCESS_MASK Granted;
static PDESKTOP Opened;
static BOOL LogonProcess, Answers;
static ULONG LastError, Requests;
static ULONG_PTR Answer;
POBJECT_TYPE ExDesktopObjectType;
HWND hwndSAS;

PVOID NTAPI PsGetCurrentProcessWin32Process(VOID) { return &Process; }
ULONG NTAPI PsGetCurrentProcessSessionId(VOID) { return 0; }
BOOL FASTCALL IntIsJobUiLimited(ULONG Limit) { return FALSE; }
VOID FASTCALL UserEnterExclusive(VOID) { }
VOID FASTCALL UserLeave(VOID) { }
BOOLEAN FASTCALL UserIsLogonProcess(HANDLE ProcessId) { return LogonProcess; }
PWINSTATION_OBJECT FASTCALL UserGetDisplayInputWindowStation(VOID) { return &DisplayStation; }
VOID APIENTRY EngSetLastError(ULONG Error) { LastError = Error; }
VOID FASTCALL SetLastNtError(NTSTATUS Status)
{
    LastError = Status == STATUS_ACCESS_DENIED ? ERROR_ACCESS_DENIED : ERROR_INVALID_HANDLE;
}

NTSTATUS NTAPI ObReferenceObjectByHandle(HANDLE Handle, ACCESS_MASK Access, POBJECT_TYPE Type, KPROCESSOR_MODE Mode,
                                         PVOID *Object, POBJECT_HANDLE_INFORMATION Information)
{
    HOST_CHECK(Handle == HANDLE_OF_DESKTOP && Mode == UserMode);
    *Object = NULL;
    if (Access & ~Granted)
        return STATUS_ACCESS_DENIED;
    ObReferenceObject(Opened);
    *Object = Opened;
    return STATUS_SUCCESS;
}

LRESULT FASTCALL co_IntSendMessageTimeout(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam, UINT Flags,
                                          UINT Timeout, ULONG_PTR *Result)
{
    HOST_CHECK(Window == hwndSAS && Message == WM_LOGONNOTIFY && WParam == LN_LOCK_WORKSTATION && Timeout);
    Requests++;
    if (Answers)
        *Result = Answer;
    return Answers;
}

static VOID Switch(PDESKTOP Desktop, ACCESS_MASK Access, BOOL Locked, BOOL Logon, BOOL Success, ULONG Error)
{
    LONG References = HostObjectReferences;
    BOOL Result;

    Opened = Desktop;
    Granted = Access;
    Station.Flags = Locked ? WSS_LOCKED : 0;
    LogonProcess = Logon;
    LastError = ERROR_SUCCESS;
    Result = NtUserSwitchDesktop(HANDLE_OF_DESKTOP);
    HOST_CHECK_MSG(Result == Success && LastError == Error,
                   "access 0x%x, locked %d, logon process %d: %d with error %u",
                   (unsigned)Access, Locked, Logon, Result, (unsigned)LastError);
    HOST_CHECK(HostObjectReferences == References && gpdeskInputDesktop == &Shown);
}

static VOID Notify(ULONG Flags, BOOL Answered, ULONG_PTR Result, ULONG Asked, NTSTATUS Expected)
{
    WIN32_POWERSTATE_PARAMETERS Parameters = {0};
    NTSTATUS Status;

    Parameters.PowerStateTask = PowerState_NotifyWL;
    Parameters.Flags = Flags;
    Answers = Answered;
    Answer = Result;
    Requests = 0;
    Status = IntHandlePowerStateWorker(&Parameters);
    HOST_CHECK_MSG(Status == Expected && Requests == Asked, "answered %d with %u: 0x%08x after %u requests", Answered,
                   (unsigned)Result, (unsigned)Status, (unsigned)Requests);
}

int main(void)
{
    const ACCESS_MASK All = DESKTOP_READOBJECTS | DESKTOP_CREATEWINDOW | DESKTOP_ENUMERATE | DESKTOP_WRITEOBJECTS;

    Shown.rpwinstaParent = Other.rpwinstaParent = &Station;
    gpdeskInputDesktop = &Shown;

    Switch(&Shown, DESKTOP_SWITCHDESKTOP, FALSE, FALSE, TRUE, ERROR_SUCCESS);
    Switch(&Shown, All, FALSE, FALSE, FALSE, ERROR_ACCESS_DENIED);
    Switch(&Other, All, FALSE, FALSE, FALSE, ERROR_ACCESS_DENIED);
    Switch(&Other, 0, FALSE, TRUE, FALSE, ERROR_ACCESS_DENIED);
    Switch(&Other, All | DESKTOP_SWITCHDESKTOP, TRUE, FALSE, FALSE, ERROR_ACCESS_DENIED);
    /* The logon process gets past the lock, and only the other window station stops it here */
    Switch(&Other, All | DESKTOP_SWITCHDESKTOP, TRUE, TRUE, FALSE, ERROR_SUCCESS);

    hwndSAS = NULL;
    Notify(POWER_ACTION_LOCK_CONSOLE, FALSE, 0, 0, STATUS_SUCCESS);
    hwndSAS = (HWND)0x55;
    Notify(0, FALSE, 0, 0, STATUS_SUCCESS);
    Notify(POWER_ACTION_LOCK_CONSOLE, TRUE, TRUE, 1, STATUS_SUCCESS);
    Notify(POWER_ACTION_LOCK_CONSOLE, TRUE, FALSE, 1, STATUS_UNSUCCESSFUL);
    Notify(POWER_ACTION_LOCK_CONSOLE, FALSE, 0, 1, STATUS_UNSUCCESSFUL);
    return HOST_CHECK_DONE();
}
