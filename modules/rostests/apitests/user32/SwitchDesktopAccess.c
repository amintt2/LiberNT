/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     SwitchDesktop needs the right to switch, and no program leaves the lock screen
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include "precomp.h"
#include <tlhelp32.h>

static BOOL IsLocked(VOID)
{
    HDESK Input = OpenInputDesktop(0, FALSE, DESKTOP_SWITCHDESKTOP);

    if (Input)
        CloseDesktop(Input);
    return !Input;
}

static BOOL WaitForLock(BOOL Locked, DWORD Limit)
{
    HANDLE Never = CreateEventW(NULL, TRUE, FALSE, NULL);
    DWORD Start = GetTickCount();

    while (IsLocked() != Locked && GetTickCount() - Start < Limit)
        WaitForSingleObject(Never, 50);
    CloseHandle(Never);
    return IsLocked() == Locked;
}

static VOID TestAccess(HDESK Current)
{
    HDESK Other = CreateDesktopW(L"SwitchDesktopAccess", NULL, NULL, 0, GENERIC_ALL, NULL);
    HDESK Limited;

    ok(Other != NULL, "CreateDesktopW failed with %lu\n", GetLastError());
    if (!Other)
        return;

    Limited = OpenDesktopW(L"SwitchDesktopAccess", 0, FALSE, DESKTOP_READOBJECTS | DESKTOP_CREATEWINDOW);
    ok(Limited != NULL, "OpenDesktopW failed with %lu\n", GetLastError());
    SetLastError(0xdeadbeef);
    ok(!SwitchDesktop(Limited), "A handle without DESKTOP_SWITCHDESKTOP switched the desktop\n");
    ok_err(ERROR_ACCESS_DENIED);
    ok(!IsLocked(), "The input left the desktop\n");

    ok(SwitchDesktop(Other), "SwitchDesktop failed with %lu\n", GetLastError());
    ok(SwitchDesktop(Current), "SwitchDesktop back failed with %lu\n", GetLastError());
    CloseDesktop(Limited);
    CloseDesktop(Other);
}

static DWORD FindWinlogon(VOID)
{
    HANDLE Snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W Entry = {sizeof(Entry)};
    DWORD Own = 0, Session, Found = 0;
    BOOL More;

    if (Snapshot == INVALID_HANDLE_VALUE)
        return 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &Own);
    for (More = Process32FirstW(Snapshot, &Entry); More && !Found; More = Process32NextW(Snapshot, &Entry))
    {
        if (!_wcsicmp(Entry.szExeFile, L"winlogon.exe") && ProcessIdToSessionId(Entry.th32ProcessID, &Session) &&
            Session == Own)
        {
            Found = Entry.th32ProcessID;
        }
    }
    CloseHandle(Snapshot);
    return Found;
}

static VOID TestLogonProcess(VOID)
{
    BOOL (WINAPI *Register)(DWORD, BOOL) =
        (BOOL (WINAPI *)(DWORD, BOOL))GetProcAddress(GetModuleHandleW(L"user32.dll"), "RegisterLogonProcess");
    DWORD Winlogon = FindWinlogon();

    if (!Register || !Winlogon)
    {
        skip("No RegisterLogonProcess, or no Winlogon in this session\n");
        return;
    }
    SetLastError(0xdeadbeef);
    ok(!Register(Winlogon, FALSE), "A program took the place of the logon process from Winlogon\n");
    ok_err(ERROR_ACCESS_DENIED);
    SetLastError(0xdeadbeef);
    ok(!Register(GetCurrentProcessId(), TRUE), "A program became the logon process\n");
    ok_err(ERROR_ACCESS_DENIED);
    ok(!Register(GetCurrentProcessId(), FALSE), "A program was the logon process\n");
}

/* Somebody has to sign in again to end this part */
static VOID TestLocked(HDESK Current)
{
    unsigned i;

    ok(LockWorkStation(), "LockWorkStation failed with %lu\n", GetLastError());
    if (!WaitForLock(TRUE, 10000))
    {
        skip("The PC does not lock\n");
        return;
    }
    for (i = 0; i < 1000; i++)
    {
        SetLastError(0xdeadbeef);
        if (SwitchDesktop(Current) || GetLastError() != ERROR_ACCESS_DENIED)
            break;
    }
    ok(i == 1000, "Try %u to leave the lock screen ended with error %lu\n", i, GetLastError());
    ok(IsLocked(), "The lock screen is gone\n");

    ok(WaitForLock(FALSE, 120000), "Nobody signed in again\n");
    ok(SwitchDesktop(Current), "SwitchDesktop failed with %lu after the lock\n", GetLastError());
}

START_TEST(SwitchDesktopAccess)
{
    HDESK Current = OpenInputDesktop(0, FALSE, DESKTOP_SWITCHDESKTOP);

    ok(Current != NULL, "OpenInputDesktop failed with %lu\n", GetLastError());
    if (!Current)
        return;
    TestAccess(Current);
    TestLogonProcess();
    if (winetest_interactive)
        TestLocked(Current);
    CloseDesktop(Current);
}
