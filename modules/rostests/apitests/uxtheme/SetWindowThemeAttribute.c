/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for SetWindowThemeAttribute
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <uxtheme.h>
#include <vssym32.h>
#include <dwmapi.h>

static void
SetOptions_(int Line, HWND Window, DWORD Flags, DWORD Mask)
{
    WTA_OPTIONS Options = {Flags, Mask};
    HRESULT hr = SetWindowThemeAttribute(Window, WTA_NONCLIENT, &Options, sizeof(Options));

    ok_(__FILE__, Line)(hr == S_OK, "Got 0x%08lx\n", hr);
}
#define SetOptions(Window, Flags, Mask) SetOptions_(__LINE__, Window, Flags, Mask)

/* The icon is red and ends before Text, the title ends after it with and without the icon */
static void
CheckCaption_(int Line, HWND Window, BOOL Icon, BOOL Title, POINT *Inside)
{
    BITMAPINFO Info = {{sizeof(Info.bmiHeader), 0, 0, 1, 32, BI_RGB}};
    HDC Screen = GetDC(NULL), Dc = CreateCompatibleDC(Screen);
    POINT Client = {0, 0};
    LONG x, y, Width, Height, Text, Left = MAXLONG, Top = MAXLONG, Bottom = -1;
    UINT Red = 0, Ink = 0;
    HGDIOBJ Old;
    HBITMAP Bitmap;
    DWORD *Bits;
    RECT Frame;

    DwmFlush();
    DwmFlush();
    GetWindowRect(Window, &Frame);
    ClientToScreen(Window, &Client);
    Frame.left = Client.x;
    Frame.top += GetSystemMetrics(SM_CYSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
    Width = MulDiv(200, GetDpiForSystem(), 96);
    Text = MulDiv(60, GetDpiForSystem(), 96);
    Height = Client.y - Frame.top - 1;
    Info.bmiHeader.biWidth = Width;
    Info.bmiHeader.biHeight = -Height;
    Bitmap = CreateDIBSection(NULL, &Info, DIB_RGB_COLORS, (void **)&Bits, NULL, 0);
    ok_(__FILE__, Line)(Bitmap != NULL, "No bitmap of %ldx%ld\n", Width, Height);
    if (Bitmap != NULL)
    {
        Old = SelectObject(Dc, Bitmap);
        BitBlt(Dc, 0, 0, Width, Height, Screen, Frame.left, Frame.top, SRCCOPY);
        GdiFlush();
        for (y = 0; y < Height; y++)
        {
            for (x = 0; x < Width; x++)
            {
                DWORD Color = Bits[y * Width + x], Base = Bits[y * Width + Width - 1];

                if (GetBValue(Color) > 200 && GetGValue(Color) < 60 && GetRValue(Color) < 60)
                {
                    Left = min(Left, x);
                    Top = min(Top, y);
                    Bottom = max(Bottom, y);
                    Red++;
                }
                /* the title ends before the last column, which shows the caption alone */
                else if (x > Text && abs(GetGValue(Color) - GetGValue(Base)) > 60)
                    Ink++;
            }
        }
        SelectObject(Dc, Old);
        DeleteObject(Bitmap);
    }
    DeleteDC(Dc);
    ReleaseDC(NULL, Screen);
    ok_(__FILE__, Line)((Red > 20) == Icon && (Icon || Red == 0), "The icon has %u pixels\n", Red);
    ok_(__FILE__, Line)((Ink > 20) == Title && (Title || Ink == 0), "The title has %u pixels\n", Ink);
    if (Inside != NULL)
    {
        /* The menu opens in the first SM_CXSMICON pixels, which can end before the icon does */
        Inside->x = Frame.left + Left + 1;
        Inside->y = Frame.top + (Top + Bottom) / 2;
    }
}
#define CheckCaption(Window, Icon, Title, Inside) CheckCaption_(__LINE__, Window, Icon, Title, Inside)

static HICON
CreateRedIcon(void)
{
    DWORD Bits[32 * 32];
    BYTE Mask[32 * 4] = {0};
    ICONINFO Info = {TRUE};
    HICON Icon;
    UINT i;

    for (i = 0; i < ARRAYSIZE(Bits); i++)
        Bits[i] = 0xFFFF0000;
    Info.hbmColor = CreateBitmap(32, 32, 1, 32, Bits);
    Info.hbmMask = CreateBitmap(32, 32, 1, 1, Mask);
    Icon = CreateIconIndirect(&Info);
    DeleteObject(Info.hbmColor);
    DeleteObject(Info.hbmMask);
    return Icon;
}

static void
Test_Caption(void)
{
    WNDCLASSW Class = {0};
    HWND Window;
    HICON Icon = CreateRedIcon();
    BOOL Off = TRUE;
    POINT Inside;
    LRESULT Hit;

    Class.lpfnWndProc = DefWindowProcW;
    Class.hInstance = GetModuleHandleW(NULL);
    Class.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    Class.lpszClassName = L"SetWindowThemeAttribute";
    ok(RegisterClassW(&Class) != 0, "RegisterClassW failed: %lu\n", GetLastError());
    Window = CreateWindowExW(WS_EX_TOPMOST, Class.lpszClassName, L"MMMMMMMM", WS_OVERLAPPEDWINDOW, 60, 60, 600, 200, NULL,
                             NULL, Class.hInstance, NULL);
    ok(Window != NULL && Icon != NULL, "No window or icon: %lu\n", GetLastError());
    if (Window == NULL || Icon == NULL)
        return;
    DwmSetWindowAttribute(Window, DWMWA_TRANSITIONS_FORCEDISABLED, &Off, sizeof(Off));
    SendMessageW(Window, WM_SETICON, ICON_SMALL, (LPARAM)Icon);
    SendMessageW(Window, WM_SETICON, ICON_BIG, (LPARAM)Icon);
    ShowWindow(Window, SW_SHOWNORMAL);
    UpdateWindow(Window);

    CheckCaption(Window, TRUE, TRUE, &Inside);
    SetOptions(Window, WTNCA_NODRAWCAPTION, WTNCA_NODRAWCAPTION);
    CheckCaption(Window, TRUE, FALSE, NULL);
    SetOptions(Window, WTNCA_NODRAWICON, WTNCA_NODRAWICON);
    CheckCaption(Window, FALSE, FALSE, NULL);
    SetOptions(Window, 0, WTNCA_NODRAWCAPTION);
    CheckCaption(Window, FALSE, TRUE, NULL);
    SetOptions(Window, WTNCA_NODRAWCAPTION, 0);
    CheckCaption(Window, FALSE, TRUE, NULL);
    SetOptions(Window, 0, WTNCA_NODRAWICON);
    CheckCaption(Window, TRUE, TRUE, NULL);

    Hit = SendMessageW(Window, WM_NCHITTEST, 0, MAKELPARAM(Inside.x, Inside.y));
    ok(Hit == HTSYSMENU, "The icon hits %ld\n", (LONG)Hit);
    SetOptions(Window, WTNCA_NOSYSMENU, WTNCA_NOSYSMENU);
    Hit = SendMessageW(Window, WM_NCHITTEST, 0, MAKELPARAM(Inside.x, Inside.y));
    ok(Hit == HTCAPTION, "The icon without a menu hits %ld\n", (LONG)Hit);
    CheckCaption(Window, TRUE, TRUE, NULL);
    SetOptions(Window, 0, WTNCA_VALIDBITS);
    Hit = SendMessageW(Window, WM_NCHITTEST, 0, MAKELPARAM(Inside.x, Inside.y));
    ok(Hit == HTSYSMENU, "The icon hits %ld\n", (LONG)Hit);

    DestroyWindow(Window);
    DestroyIcon(Icon);
}

START_TEST(SetWindowThemeAttribute)
{
    WTA_OPTIONS Options = {WTNCA_NODRAWCAPTION | WTNCA_NODRAWICON, WTNCA_NODRAWCAPTION | WTNCA_NODRAWICON};
    HWND Window = CreateWindowW(L"static", L"attribute", WS_OVERLAPPEDWINDOW, 0, 0, 200, 100, NULL, NULL, NULL, NULL);
    HRESULT hr;

    ok(Window != NULL, "No window: %lu\n", GetLastError());

    hr = SetWindowThemeAttribute(Window, WTA_NONCLIENT, &Options, sizeof(Options));
    ok(hr == S_OK, "Got 0x%08lx\n", hr);
    hr = SetWindowThemeAttribute(Window, WTA_NONCLIENT, &Options, sizeof(Options));
    ok(hr == S_OK, "Got 0x%08lx\n", hr);
    Options.dwFlags = 0;
    hr = SetWindowThemeAttribute(Window, WTA_NONCLIENT, &Options, sizeof(Options));
    ok(hr == S_OK, "Got 0x%08lx\n", hr);
    Options.dwMask = 0;
    hr = SetWindowThemeAttribute(Window, WTA_NONCLIENT, &Options, sizeof(Options));
    ok(hr == S_OK, "Got 0x%08lx\n", hr);

    hr = SetWindowThemeAttribute(NULL, WTA_NONCLIENT, &Options, sizeof(Options));
    ok(FAILED(hr), "Got 0x%08lx\n", hr);
    hr = SetWindowThemeAttribute(Window, WTA_NONCLIENT, NULL, sizeof(Options));
    ok(FAILED(hr), "Got 0x%08lx\n", hr);
    hr = SetWindowThemeAttribute(Window, WTA_NONCLIENT, &Options, sizeof(Options) - 1);
    ok(FAILED(hr), "Got 0x%08lx\n", hr);
    hr = SetWindowThemeAttribute(Window, 0, &Options, sizeof(Options));
    ok(FAILED(hr), "Got 0x%08lx\n", hr);

    DestroyWindow(Window);

    SetProcessDPIAware();
    if (!IsThemeActive())
    {
        skip("Visual styles are not active\n");
        return;
    }
    Test_Caption();
}
