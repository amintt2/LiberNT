/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for HitTestThemeBackground
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <uxtheme.h>
#include <vssym32.h>

#define RESIZE_LEFT_TOP (HTTB_RESIZINGBORDER_LEFT | HTTB_RESIZINGBORDER_TOP)

static HTHEME Theme;
static const RECT Bounds = {100, 200, 300, 400};

static void
Check_(int Line, DWORD Options, HRGN Region, int X, int Y, WORD Expected)
{
    POINT Point = {X, Y};
    WORD Code = 0xBEEF;
    HRESULT hr = HitTestThemeBackground(Theme, NULL, WP_DIALOG, 0, Options, &Bounds, Region, Point, &Code);

    ok_(__FILE__, Line)(hr == S_OK, "Got 0x%08lx\n", hr);
    ok_(__FILE__, Line)(Code == Expected, "Options 0x%lx at (%d,%d): got %d, expected %d\n",
                        Options, X, Y, (SHORT)Code, (SHORT)Expected);
}
#define Check(Options, Region, X, Y, Expected) Check_(__LINE__, Options, Region, X, Y, Expected)

static void
Test_Segments(const RECT *Content)
{
    const int Left = Content->left - 1, Top = Content->top - 1, Right = Content->right, Bottom = Content->bottom;
    const int X = 200, Y = 300;

    Check(HTTB_BACKGROUNDSEG, NULL, X, Y, HTCLIENT);
    Check(HTTB_BACKGROUNDSEG, NULL, Content->left, Content->top, HTCLIENT);
    Check(HTTB_BACKGROUNDSEG, NULL, Left, Y, HTLEFT);
    Check(HTTB_BACKGROUNDSEG, NULL, X, Top, HTTOP);
    Check(HTTB_BACKGROUNDSEG, NULL, Right, Y, HTRIGHT);
    Check(HTTB_BACKGROUNDSEG, NULL, X, Bottom, HTBOTTOM);
    Check(HTTB_BACKGROUNDSEG, NULL, Left, Top, HTTOPLEFT);
    Check(HTTB_BACKGROUNDSEG, NULL, Right, Top, HTTOPRIGHT);
    Check(HTTB_BACKGROUNDSEG, NULL, Left, Bottom, HTBOTTOMLEFT);
    Check(HTTB_BACKGROUNDSEG, NULL, Right, Bottom, HTBOTTOMRIGHT);

    Check(HTTB_FIXEDBORDER, NULL, X, Y, HTCLIENT);
    Check(HTTB_FIXEDBORDER, NULL, Left, Y, HTBORDER);
    Check(HTTB_FIXEDBORDER, NULL, Right, Bottom, HTBORDER);

    Check(HTTB_CAPTION, NULL, X, Top, HTCAPTION);
    Check(HTTB_CAPTION, NULL, Left, Top, HTCAPTION);
    Check(HTTB_CAPTION, NULL, Right, Top, HTCAPTION);

    Check(HTTB_RESIZINGBORDER, NULL, X, Y, HTCLIENT);
    Check(HTTB_RESIZINGBORDER, NULL, Left, Y, HTLEFT);
    Check(HTTB_RESIZINGBORDER, NULL, Right, Bottom, HTBOTTOMRIGHT);
    Check(RESIZE_LEFT_TOP, NULL, Left, Top, HTTOPLEFT);
    Check(RESIZE_LEFT_TOP, NULL, Right, Y, HTBORDER);
    Check(HTTB_RESIZINGBORDER_LEFT, NULL, Left, Y, HTLEFT);
    Check(HTTB_RESIZINGBORDER_LEFT | HTTB_CAPTION, NULL, X, Top, HTCAPTION);
}

static void
Test_Outside(void)
{
    static const DWORD Options[] = {HTTB_BACKGROUNDSEG, HTTB_CAPTION, HTTB_FIXEDBORDER, HTTB_RESIZINGBORDER};
    HRGN Region = CreateRectRgn(150, 250, 250, 350);
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Options); i++)
    {
        Check(Options[i], NULL, 99, 300, HTNOWHERE);
        Check(Options[i], NULL, 300, 300, HTNOWHERE);
        Check(Options[i], NULL, 200, 199, HTNOWHERE);
        Check(Options[i], NULL, 200, 400, HTNOWHERE);
        Check(Options[i], Region, 200, 300, HTCLIENT);
        Check(Options[i], Region, 140, 300, HTNOWHERE);
    }
    DeleteObject(Region);
}

static void
Test_SystemMargins(void)
{
    const int Size = GetSystemMetrics(SM_CXSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
    const DWORD Options = HTTB_RESIZINGBORDER | HTTB_SYSTEMSIZINGMARGINS;

    Check(Options, NULL, Bounds.left + Size - 1, 300, HTLEFT);
    Check(Options, NULL, Bounds.right - Size, 300, HTRIGHT);
    Check(Options, NULL, Bounds.left, Bounds.top, HTTOPLEFT);
    Check(Options, NULL, 200, 300, HTCLIENT);
}

START_TEST(HitTestThemeBackground)
{
    POINT Point = {200, 300};
    RECT Content;
    HRESULT hr;
    WORD Code;

    hr = HitTestThemeBackground(NULL, NULL, WP_DIALOG, 0, 0, &Bounds, NULL, Point, &Code);
    ok(hr == E_HANDLE, "Got 0x%08lx\n", hr);

    Theme = OpenThemeData(NULL, L"WINDOW");
    if (Theme == NULL)
    {
        skip("No theme\n");
        return;
    }
    hr = GetThemeBackgroundContentRect(Theme, NULL, WP_DIALOG, 0, &Bounds, &Content);
    ok(hr == S_OK, "Got 0x%08lx\n", hr);
    if (Content.left > Bounds.left && Content.top > Bounds.top && Content.right < Bounds.right &&
        Content.bottom < Bounds.bottom)
        Test_Segments(&Content);
    else
        skip("The dialog background has no border: %s\n", wine_dbgstr_rect(&Content));
    Test_Outside();
    Test_SystemMargins();
    CloseThemeData(Theme);
}
