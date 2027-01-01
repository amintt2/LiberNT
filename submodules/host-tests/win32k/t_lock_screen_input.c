/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     PrintScreen and the Windows key do nothing for the user while the PC is locked
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include "subsystems/win/win32k/user/ntuser/keyboard.c"
#define DbgDefaultChannel HotKeyDebugChannel
#include "subsystems/win/win32k/user/ntuser/hotkey.c"
#include <hostrt.h>

#define SHELL ((HWND)0x77)

static WINSTATION_OBJECT Station;
static DESKTOP UserDesktop, SecureDesktop;
static THREADINFO Thread;
static PROCESSINFO Process;
static WND Shell;
static ULONG Snaps, Menus;
PDESKTOP gpdeskInputDesktop;

PVOID NTAPI PsGetCurrentThreadWin32Thread(VOID) { return &Thread; }
PVOID NTAPI PsGetCurrentProcessWin32Process(VOID) { return &Process; }
BOOL FASTCALL UserIsEnteredExclusive(VOID) { return TRUE; }
PWINSTATION_OBJECT FASTCALL UserGetDisplayInputWindowStation(VOID) { return &Station; }
PWND FASTCALL ValidateHwndNoErr(HWND Window) { return Window == SHELL ? &Shell : NULL; }
PWND FASTCALL UserGetWindowObject(HWND Window) { return Window == SHELL ? &Shell : NULL; }
VOID co_IntShellHookNotify(WPARAM Message, WPARAM wParam, LPARAM lParam) { }

BOOL FASTCALL UserPostMessage(HWND Window, UINT Message, WPARAM wParam, LPARAM lParam)
{
    HOST_CHECK(Window == SHELL && Message == WM_SYSCOMMAND && wParam == SC_TASKLIST);
    Menus++;
    return TRUE;
}

/* No DC, so that the picture ends here */
HDC FASTCALL UserGetDCEx(PWND Window, HANDLE Region, ULONG Flags)
{
    Snaps++;
    return NULL;
}

static VOID Press(PDESKTOP Desktop, BOOL Locked, ULONG Expected)
{
    gpdeskInputDesktop = Desktop;
    Station.Flags = Locked ? WSS_LOCKED : 0;
    Snaps = Menus = 0;
    SnapWindow(NULL);
    SnapWindow(SHELL);
    HOST_CHECK_MSG(Snaps == 2 * Expected, "locked %d: %u pictures", Locked, (unsigned)Snaps);
    HOST_CHECK(!co_UserProcessHotKeys(VK_LWIN, TRUE, FALSE, MOD_WIN));
    HOST_CHECK(!co_UserProcessHotKeys(VK_LWIN, FALSE, FALSE, 0));
    HOST_CHECK_MSG(Menus == Expected, "locked %d: the start menu opens %u times", Locked, (unsigned)Menus);
}

int main(void)
{
    UserDesktop.rpwinstaParent = SecureDesktop.rpwinstaParent = &Station;
    Station.ShellWindow = SHELL;
    Shell.head.h = (HANDLE)SHELL;
    Shell.head.rpdesk = &UserDesktop;
    Shell.head.pti = &Thread;
    Thread.rpdesk = &UserDesktop;
    Thread.ppi = &Process;
    HOST_CHECK(UserRegisterHotKey(PWND_BOTTOM, IDHK_WINKEY, MOD_WIN, 0));

    Press(&UserDesktop, FALSE, 1);
    Press(&SecureDesktop, TRUE, 0);
    Press(&UserDesktop, FALSE, 1);
    return HOST_CHECK_DONE();
}
