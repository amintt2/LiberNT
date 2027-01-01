/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The place of a taskbar and its controls when it is shown, also while it hides
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

/* How far a taskbar has slid past its edge, in a POINT. Nothing else answers it */
#define TWM_GETHIDESHIFT (WM_USER + 341)

/* hwnd is a taskbar or a control inside one. Any other window has not slid */
static inline BOOL
ShellTrayShownRect(HWND hwnd, RECT *prc)
{
    POINT Shift = { 0, 0 };

    if (hwnd == NULL || !GetWindowRect(hwnd, prc))
        return FALSE;
    SendMessageW(GetAncestor(hwnd, GA_ROOT), TWM_GETHIDESHIFT, 0, (LPARAM)&Shift);
    prc->left -= Shift.x;
    prc->right -= Shift.x;
    prc->top -= Shift.y;
    prc->bottom -= Shift.y;
    return TRUE;
}

/* A hidden taskbar lies mostly on the next display, so MonitorFromWindow names the wrong one */
static inline HMONITOR
ShellTrayMonitor(HWND hwnd)
{
    RECT rc = { 0, 0, 0, 0 };

    return MonitorFromRect(&rc, ShellTrayShownRect(hwnd, &rc) ? MONITOR_DEFAULTTONEAREST : MONITOR_DEFAULTTOPRIMARY);
}
