/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Which window changes beside the cursor give a mouse move
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <win32k.h>
#include <hostcheck.h>

static SERVERINFO ServerInfo;
PSERVERINFO gpsi = &ServerInfo;
static WND Desktop, Top, Child, Captured;
static PWND Pointed, UnderPoint, Capture;

HWND FASTCALL IntGetCaptureWindow(VOID) { return (HWND)Capture; }
PWND FASTCALL ValidateHwndNoErr(HWND hWnd) { return (PWND)hWnd; }
PWND FASTCALL UserGetInputDesktopWindow(VOID) { return &Desktop; }
PWND FASTCALL IntTopLevelWindowFromPoint(INT x, INT y) { return Pointed; }
PWND FASTCALL IntInputWindowFromPoint(PWND pWnd, INT x, INT y) { return UnderPoint ? UnderPoint : pWnd; }

#include "winpos_mouse.inc"

int
main(VOID)
{
    static THREADINFO ThreadA, ThreadB;
    PPROCESSINFO A = (PPROCESSINFO)0x1000, B = (PPROCESSINFO)0x2000;

    ThreadA.ppi = A;
    ThreadB.ppi = B;
    Desktop.head.pti = &ThreadB;
    Top.head.pti = &ThreadA;
    Child.head.pti = &ThreadB;
    Captured.head.pti = &ThreadB;

    /* The program under the cursor */
    Pointed = &Top;
    HOST_CHECK(WinPosMouseGoesTo(A));
    HOST_CHECK(!WinPosMouseGoesTo(B));

    /* Another program holds the capture */
    Capture = &Captured;
    HOST_CHECK(!WinPosMouseGoesTo(A));
    HOST_CHECK(WinPosMouseGoesTo(B));

    /* A child of another program is under the cursor */
    Capture = NULL;
    UnderPoint = &Child;
    HOST_CHECK(!WinPosMouseGoesTo(A));
    HOST_CHECK(WinPosMouseGoesTo(B));

    /* No window at all */
    Pointed = NULL;
    HOST_CHECK(!WinPosMouseGoesTo(A));
    return HOST_CHECK_DONE();
}
