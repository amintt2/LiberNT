/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     PAINTSTRUCT.fErase of windows whose background was never erased
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

static LRESULT EraseResult;

static LRESULT CALLBACK EraseProc(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam)
{
    if (Message == WM_ERASEBKGND && EraseResult >= 0)
        return EraseResult;
    return DefWindowProcW(Window, Message, WParam, LParam);
}

static void Paint(HWND Window, BOOL Erase, BOOL Expected)
{
    static const RECT Rect = { 2, 2, 20, 20 };
    PAINTSTRUCT Paint;
    HDC Dc;

    ok(InvalidateRect(Window, &Rect, Erase), "InvalidateRect failed\n");
    Dc = BeginPaint(Window, &Paint);
    ok(Dc != NULL, "BeginPaint failed\n");
    ok(Paint.fErase == Expected, "fErase is %d, expected %d\n", Paint.fErase, Expected);
    ok(EqualRect(&Paint.rcPaint, &Rect), "rcPaint is %s\n", wine_dbgstr_rect(&Paint.rcPaint));
    EndPaint(Window, &Paint);
}

START_TEST(PaintEraseFlag)
{
    WNDCLASSW Class = { 0 };
    HWND Window;

    Class.lpfnWndProc = EraseProc;
    Class.hInstance = GetModuleHandleW(NULL);
    Class.lpszClassName = L"PaintEraseFlag";
    ok(RegisterClassW(&Class) != 0, "RegisterClassW failed\n");

    /* No class brush: DefWindowProc leaves the background to the application */
    EraseResult = -1;
    Window = CreateWindowExW(0, Class.lpszClassName, L"", WS_POPUP | WS_VISIBLE,
                             50, 50, 100, 100, NULL, NULL, Class.hInstance, NULL);
    ok(Window != NULL, "CreateWindowExW failed\n");
    if (!Window)
        return;
    UpdateWindow(Window);
    Paint(Window, TRUE, TRUE);
    Paint(Window, FALSE, TRUE);
    Paint(Window, FALSE, TRUE);

    /* Once the application says that it erased, nothing is left to do */
    EraseResult = 1;
    Paint(Window, TRUE, FALSE);
    Paint(Window, FALSE, FALSE);

    DestroyWindow(Window);
    UnregisterClassW(Class.lpszClassName, Class.hInstance);
}
