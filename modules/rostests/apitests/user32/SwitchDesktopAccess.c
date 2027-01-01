/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     SwitchDesktop needs the right to switch, and no program leaves the lock screen
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include "precomp.h"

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
    if (winetest_interactive)
        TestLocked(Current);
    CloseDesktop(Current);
}
