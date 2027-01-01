/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     No program of the user takes the place of the logon process
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include "subsystems/win/win32k/user/ntuser/simplecall.c"
#include <hostrt.h>

#define WINLOGON ((HANDLE)0x100)
#define PROGRAM  ((HANDLE)0x200)

static USER_SESSION Session;
static HANDLE Caller;
static BOOLEAN Trusted;
static ULONG LastError;

HANDLE NTAPI PsGetCurrentProcessId(VOID) { return Caller; }
HANDLE NTAPI PsGetProcessId(PEPROCESS Process) { return (HANDLE)Process; }
PUSER_SESSION FASTCALL UserGetProcessSession(PEPROCESS Process) { return &Session; }
VOID APIENTRY EngSetLastError(ULONG Error) { LastError = Error; }

BOOLEAN NTAPI SeSinglePrivilegeCheck(LUID Privilege, KPROCESSOR_MODE Mode)
{
    HOST_CHECK(Privilege.LowPart == SE_TCB_PRIVILEGE && !Privilege.HighPart && Mode == UserMode);
    return Trusted;
}

NTSTATUS NTAPI PsLookupProcessByProcessId(HANDLE ProcessId, PEPROCESS *Process)
{
    *Process = (PEPROCESS)ProcessId;
    ObReferenceObject(*Process);
    return STATUS_SUCCESS;
}

static VOID Call(HANDLE By, BOOLEAN Privilege, HANDLE ProcessId, BOOL Register, BOOL Success, ULONG Error, HANDLE After)
{
    LONG References = HostObjectReferences;
    BOOL Result;

    Caller = By;
    Trusted = Privilege;
    LastError = ERROR_SUCCESS;
    Result = co_IntRegisterLogonProcess(ProcessId, Register);
    HOST_CHECK_MSG(Result == Success && LastError == Error && Session.LogonPid == After,
                   "%p, privilege %d: %p, %d gave %d with error %u, the logon process is %p", By, Privilege, ProcessId,
                   Register, Result, (unsigned)LastError, Session.LogonPid);
    HOST_CHECK(HostObjectReferences == References);
    Session.LogonPid = After;
}

int main(void)
{
    Call(PROGRAM, FALSE, PROGRAM, TRUE, FALSE, ERROR_ACCESS_DENIED, NULL);
    Call(WINLOGON, TRUE, WINLOGON, TRUE, TRUE, ERROR_SUCCESS, WINLOGON);
    Call(PROGRAM, FALSE, WINLOGON, FALSE, FALSE, ERROR_ACCESS_DENIED, WINLOGON);
    Call(PROGRAM, FALSE, PROGRAM, TRUE, FALSE, ERROR_ACCESS_DENIED, WINLOGON);
    Call(PROGRAM, FALSE, PROGRAM, FALSE, FALSE, ERROR_ACCESS_DENIED, WINLOGON);
    Call(PROGRAM, TRUE, WINLOGON, FALSE, FALSE, ERROR_ACCESS_DENIED, WINLOGON);
    Call(PROGRAM, TRUE, PROGRAM, TRUE, FALSE, ERROR_SUCCESS, WINLOGON);
    Call(WINLOGON, TRUE, WINLOGON, FALSE, TRUE, ERROR_SUCCESS, NULL);
    return HOST_CHECK_DONE();
}
