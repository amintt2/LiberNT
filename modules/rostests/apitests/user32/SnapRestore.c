/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test that a snapped window comes back to its place after it was minimized
 * COPYRIGHT:   Copyright 2026 Eitan Hadar
 */

#include "precomp.h"
#include <dwmapi.h>

#define KEEP_FRAME -1

typedef HRESULT (WINAPI *GET_ATTRIBUTE)(HWND, DWORD, PVOID, DWORD);

static GET_ATTRIBUTE s_GetAttribute;
static LONG s_Inset = KEEP_FRAME;
static LONG s_MaxWidth, s_MinWidth;
static UINT s_Moves;
static BOOL s_Dragged, s_LateFrame;
static POINT s_Drop;

static void
SetMouse(INPUT *Input, DWORD Flags, LONG x, LONG y)
{
    LONG Left = GetSystemMetrics(SM_XVIRTUALSCREEN), Top = GetSystemMetrics(SM_YVIRTUALSCREEN);

    ZeroMemory(Input, sizeof(*Input));
    Input->type = INPUT_MOUSE;
    Input->mi.dwFlags = Flags | MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    Input->mi.dx = MulDiv(x - Left, 65535, GetSystemMetrics(SM_CXVIRTUALSCREEN) - 1);
    Input->mi.dy = MulDiv(y - Top, 65535, GetSystemMetrics(SM_CYVIRTUALSCREEN) - 1);
}

/* A drag takes the mouse only once it runs, so the next input is sent when the window has followed the last one */
static LRESULT CALLBACK
SnapProc(HWND Window, UINT Message, WPARAM wParam, LPARAM lParam)
{
    INPUT Input;

    if (Message == WM_MOVING && s_Moves < 2)
    {
        SetMouse(&Input, s_Moves == 0 ? 0 : MOUSEEVENTF_LEFTUP, s_Drop.x, s_Drop.y);
        s_Moves++;
        ok(SendInput(1, &Input, sizeof(Input)) == 1, "SendInput failed with %lu\n", GetLastError());
    }
    else if (Message == WM_EXITSIZEMOVE)
    {
        s_Dragged = TRUE;
    }
    else if (Message == WM_NCCALCSIZE && wParam && s_Inset != KEEP_FRAME)
    {
        InflateRect((RECT *)lParam, -s_Inset, -s_Inset);
        return 0;
    }
    else if (Message == WM_NCHITTEST && s_Inset != KEEP_FRAME)
    {
        return HTCAPTION;
    }
    else if (Message == WM_GETMINMAXINFO)
    {
        MINMAXINFO *Limits = (MINMAXINFO *)lParam;
        LRESULT Result = DefWindowProcW(Window, Message, wParam, lParam);

        if (s_MaxWidth)
            Limits->ptMaxTrackSize.x = s_MaxWidth;
        if (s_MinWidth)
            Limits->ptMinTrackSize.x = s_MinWidth;
        return Result;
    }
    return DefWindowProcW(Window, Message, wParam, lParam);
}

static void
TestRestore(PCSTR Name, const RECT *Work, LONG x, LONG y, BOOL Quarter)
{
    RECT Window, Snapped, Restored, Visible;
    LONG GrabX, GrabY;
    INPUT Input[3];
    MSG Message;
    HWND Wnd;

    Wnd = CreateWindowExW(WS_EX_TOPMOST, L"SnapRestore", L"Snap", WS_OVERLAPPEDWINDOW | WS_VISIBLE, Work->left + 300,
                          Work->top + 200, 400, 300, NULL, NULL, GetModuleHandleW(NULL), NULL);
    ok(Wnd != NULL, "%s: CreateWindowEx failed with %lu\n", Name, GetLastError());
    if (Wnd == NULL)
        return;
    if (s_Inset != KEEP_FRAME && !s_LateFrame)
        SetWindowPos(Wnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    SetForegroundWindow(Wnd);
    while (PeekMessageW(&Message, NULL, 0, 0, PM_REMOVE))
        DispatchMessageW(&Message);
    GetWindowRect(Wnd, &Window);
    GrabX = (Window.left + Window.right) / 2;
    GrabY = Window.top + GetSystemMetrics(SM_CYSIZEFRAME) + GetSystemMetrics(SM_CYCAPTION) / 2;
    SetMouse(&Input[0], 0, GrabX, GrabY);
    SetMouse(&Input[1], MOUSEEVENTF_LEFTDOWN, GrabX, GrabY);
    SetMouse(&Input[2], 0, GrabX + 20, GrabY);
    s_Drop.x = x;
    s_Drop.y = y;
    s_Moves = 0;
    s_Dragged = FALSE;
    ok(SendInput(ARRAYSIZE(Input), Input, sizeof(INPUT)) == ARRAYSIZE(Input), "%s: SendInput failed with %lu\n", Name,
       GetLastError());
    while (!s_Dragged && GetMessageW(&Message, NULL, 0, 0) > 0)
        DispatchMessageW(&Message);

    GetWindowRect(Wnd, &Snapped);
    ok(s_Moves == 2, "%s: the window followed the mouse %u times\n", Name, s_Moves);
    ok(Snapped.left >= Work->left - 16 && Snapped.right <= Work->right + 16 && Snapped.top >= Work->top - 16 &&
       (Snapped.bottom - Snapped.top > (Work->bottom - Work->top) * 3 / 4) == !Quarter &&
       Snapped.bottom - Snapped.top > 300,
       "%s: the window dropped at (%ld,%ld) snapped to %s\n", Name, x, y, wine_dbgstr_rect(&Snapped));
    if (s_GetAttribute && s_GetAttribute(Wnd, DWMWA_EXTENDED_FRAME_BOUNDS, &Visible, sizeof(Visible)) == S_OK)
    {
        BOOL Right = x > (Work->left + Work->right) / 2;
        LONG VisibleWidth = (Work->right - Work->left) / 2;

        if (s_MaxWidth || s_MinWidth)
            VisibleWidth = (s_MaxWidth ? s_MaxWidth : s_MinWidth) - (Snapped.right - Snapped.left) +
                           (Visible.right - Visible.left);
        ok(Visible.top == Work->top && Visible.right - Visible.left == VisibleWidth &&
           (Right ? Visible.right == Work->right : Visible.left == Work->left),
           "%s: the visible frame %s of the window %s is not %ld pixels wide at the edge of %s\n", Name,
           wine_dbgstr_rect(&Visible), wine_dbgstr_rect(&Snapped), VisibleWidth, wine_dbgstr_rect(Work));
        if (s_MaxWidth || s_MinWidth)
            ok(Snapped.right - Snapped.left == (s_MaxWidth ? s_MaxWidth : s_MinWidth),
               "%s: the window is %ld pixels wide\n", Name, Snapped.right - Snapped.left);
    }
    else
        skip("%s: no compositor\n", Name);
    ShowWindow(Wnd, SW_MINIMIZE);
    ok(IsIconic(Wnd), "%s: the window is not minimized\n", Name);
    ShowWindow(Wnd, SW_RESTORE);
    GetWindowRect(Wnd, &Restored);
    ok(EqualRect(&Restored, &Snapped), "%s: the window came back to %s from %s\n", Name, wine_dbgstr_rect(&Restored),
       wine_dbgstr_rect(&Snapped));
    DestroyWindow(Wnd);
}

START_TEST(SnapRestore)
{
    WNDCLASSW Class = { 0, SnapProc, 0, 0, GetModuleHandleW(NULL), NULL, NULL, NULL, NULL, L"SnapRestore" };
    HMODULE DwmApi = LoadLibraryW(L"dwmapi.dll");
    LONG Middle, Right;
    RECT Work;
    POINT Saved;

    s_GetAttribute = DwmApi ? (GET_ATTRIBUTE)GetProcAddress(DwmApi, "DwmGetWindowAttribute") : NULL;
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    GetCursorPos(&Saved);
    ok(RegisterClassW(&Class) != 0, "RegisterClass failed with %lu\n", GetLastError());
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &Work, 0);
    Middle = (Work.top + Work.bottom) / 2;
    Right = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) - 1;
    TestRestore("half", &Work, GetSystemMetrics(SM_XVIRTUALSCREEN), Middle, FALSE);
    TestRestore("quarter", &Work, GetSystemMetrics(SM_XVIRTUALSCREEN), Work.top + 2, TRUE);
    s_Inset = 0;
    TestRestore("self-drawn", &Work, GetSystemMetrics(SM_XVIRTUALSCREEN), Middle, FALSE);
    s_LateFrame = TRUE;
    TestRestore("self-drawn from the first new size", &Work, GetSystemMetrics(SM_XVIRTUALSCREEN), Middle, FALSE);
    s_LateFrame = FALSE;
    s_Inset = 4;
    TestRestore("self-drawn, 4 px frame", &Work, GetSystemMetrics(SM_XVIRTUALSCREEN), Middle, FALSE);
    s_Inset = KEEP_FRAME;
    s_MaxWidth = (Work.right - Work.left) / 2 - 100;
    TestRestore("limited", &Work, Right, Middle, FALSE);
    s_MaxWidth = 0;
    s_MinWidth = (Work.right - Work.left) / 2 + 100;
    TestRestore("wide", &Work, Right, Middle, FALSE);
    s_MinWidth = 0;
    if (DwmApi)
        FreeLibrary(DwmApi);
    UnregisterClassW(L"SnapRestore", GetModuleHandleW(NULL));
    SetCursorPos(Saved.x, Saved.y);
}
