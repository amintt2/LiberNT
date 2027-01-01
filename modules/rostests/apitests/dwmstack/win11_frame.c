/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Geometry and stacking of the Windows 11 window frame and its caption buttons
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <libernt/dwmframe.h>
#include <libernt/dwmsettings.h>
#include "frame_work.h"
#include "colorpreferences.h"

#define CAPTION_BAND 40
#define OWN_COLOR 0x3060A0u
#define SET_MONITOR_DPI 0x1012

typedef DWORD_PTR (WINAPI *CALL_TWO_PARAM)(DWORD_PTR, DWORD_PTR, DWORD);
typedef HRESULT (WINAPI *SET_VISUAL_STYLE)(PCWSTR, PCWSTR, PCWSTR, ULONG);

static BOOL s_OwnCaption;
static ULONG s_ClientPixel;

static LRESULT CALLBACK
FrameProc(HWND Window, UINT Message, WPARAM wParam, LPARAM lParam)
{
    if (s_OwnCaption && Message == WM_NCCALCSIZE && wParam)
        return 0;
    if (s_OwnCaption && Message == WM_ERASEBKGND)
    {
        BITMAPINFO Info = { { sizeof(BITMAPINFOHEADER) } };
        HDC Memory = CreateCompatibleDC((HDC)wParam);
        ULONG *Bits = NULL;
        HBITMAP Bitmap;
        HGDIOBJ Old;
        RECT Client;

        GetClientRect(Window, &Client);
        Info.bmiHeader.biWidth = Client.right;
        Info.bmiHeader.biHeight = -Client.bottom;
        Info.bmiHeader.biPlanes = 1;
        Info.bmiHeader.biBitCount = 32;
        Bitmap = CreateDIBSection(Memory, &Info, DIB_RGB_COLORS, (PVOID *)&Bits, NULL, 0);
        if (Bitmap)
        {
            for (LONG i = 0; i < Client.right * Client.bottom; i++)
                Bits[i] = s_ClientPixel;
            Old = SelectObject(Memory, Bitmap);
            BitBlt((HDC)wParam, 0, 0, Client.right, Client.bottom, Memory, 0, 0, SRCCOPY);
            SelectObject(Memory, Old);
            DeleteObject(Bitmap);
        }
        DeleteDC(Memory);
        return 1;
    }
    return DefWindowProcW(Window, Message, wParam, lParam);
}

static HWND
ShowFrame(DWORD ExStyle, DWORD Style, BOOL OwnCaption, ULONG ClientPixel)
{
    static const MARGINS Band = { 0, 0, CAPTION_BAND, 0 };
    BOOL NoTransition = TRUE;
    HWND Window;

    s_OwnCaption = OwnCaption;
    s_ClientPixel = ClientPixel;
    Window = CreateWindowExW(WS_EX_TOPMOST | ExStyle, L"Win11Frame", L"Windows 11 frame", Style, 200, 160, 480, 320, NULL,
                             NULL, GetModuleHandleW(NULL), NULL);
    ok(Window != NULL, "CreateWindowEx failed with %lu\n", GetLastError());
    if (!Window)
        return NULL;
    DwmSetWindowAttribute(Window, DWMWA_TRANSITIONS_FORCEDISABLED, &NoTransition, sizeof(NoTransition));
    if (OwnCaption)
        ok(DwmExtendFrameIntoClientArea(Window, &Band) == S_OK, "The frame was not extended\n");
    SetWindowPos(Window, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    ShowWindow(Window, SW_SHOWNORMAL);
    SetForegroundWindow(Window);
    RedrawWindow(Window, NULL, NULL, RDW_FRAME | RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW);
    ok(DwmFlush() == S_OK, "DwmFlush failed\n");
    ok(DwmFlush() == S_OK, "DwmFlush failed\n");
    return Window;
}

static VOID
TestGeometry(VOID)
{
    TITLEBARINFOEX Bar = { sizeof(Bar) };
    RECT Window, Client, Visible, Bounds, Inner;
    POINT Origin = { 0, 0 };
    LONG Width, Border, Resize;
    HWND Frame = ShowFrame(0, WS_OVERLAPPEDWINDOW, FALSE, 0);
    UINT Dpi;

    if (!Frame)
        return;
    Dpi = GetDpiForWindow(Frame);
    Width = MulDiv(46, Dpi, 96);
    Border = GetSystemMetrics(SM_CXBORDER);
    Resize = GetSystemMetrics(SM_CXSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
    GetWindowRect(Frame, &Window);
    GetClientRect(Frame, &Client);
    ClientToScreen(Frame, &Origin);
    OffsetRect(&Client, Origin.x, Origin.y);
    ok(DwmGetWindowAttribute(Frame, DWMWA_EXTENDED_FRAME_BOUNDS, &Visible, sizeof(Visible)) == S_OK, "No frame bounds\n");
    ok(Visible.top == Window.top && Visible.left == Window.left + Resize - Border &&
           Visible.right == Window.right - Resize + Border && Visible.bottom == Window.bottom - Resize + Border,
       "The visible frame is %s in the window %s with a resize border of %ld\n", wine_dbgstr_rect(&Visible),
       wine_dbgstr_rect(&Window), Resize);

    SendMessageW(Frame, WM_GETTITLEBARINFOEX, 0, (LPARAM)&Bar);
    ok(Bar.rgrect[5].right - Bar.rgrect[5].left == Width && Bar.rgrect[3].right - Bar.rgrect[3].left == Width &&
           Bar.rgrect[2].right - Bar.rgrect[2].left == Width,
       "The caption buttons are %ld, %ld and %ld wide instead of %ld\n", Bar.rgrect[2].right - Bar.rgrect[2].left,
       Bar.rgrect[3].right - Bar.rgrect[3].left, Bar.rgrect[5].right - Bar.rgrect[5].left, Width);
    ok(Bar.rgrect[5].right == Client.right && Bar.rgrect[3].right == Bar.rgrect[5].left &&
           Bar.rgrect[2].right == Bar.rgrect[3].left,
       "The buttons end at %ld, %ld and %ld, the client area at %ld\n", Bar.rgrect[2].right, Bar.rgrect[3].right,
       Bar.rgrect[5].right, Client.right);
    ok(Bar.rgrect[5].top - Window.top <= Border && Bar.rgrect[5].bottom == Client.top,
       "The close button spans %ld to %ld, the caption %ld to %ld\n", Bar.rgrect[5].top, Bar.rgrect[5].bottom,
       Window.top, Client.top);
    ok(DwmGetWindowAttribute(Frame, DWMWA_CAPTION_BUTTON_BOUNDS, &Bounds, sizeof(Bounds)) == S_OK, "No button bounds\n");
    ok(Bounds.left == Bar.rgrect[2].left - Window.left && Bounds.right == Bar.rgrect[5].right - Window.left,
       "DWMWA_CAPTION_BUTTON_BOUNDS is %s, the buttons span %ld to %ld\n", wine_dbgstr_rect(&Bounds),
       Bar.rgrect[2].left - Window.left, Bar.rgrect[5].right - Window.left);

    Inner = Bar.rgrect[5];
    ok(SendMessageW(Frame, WM_NCHITTEST, 0, MAKELPARAM(Inner.right - 1, Inner.bottom - 1)) == HTCLOSE,
       "The last pixel of the close button is not HTCLOSE\n");
    ok(SendMessageW(Frame, WM_NCHITTEST, 0, MAKELPARAM(Inner.left, Inner.bottom - 1)) == HTCLOSE &&
           SendMessageW(Frame, WM_NCHITTEST, 0, MAKELPARAM(Inner.left - 1, Inner.bottom - 1)) == HTMAXBUTTON,
       "The close and maximize buttons do not meet at %ld\n", Inner.left);
    ok(SendMessageW(Frame, WM_NCHITTEST, 0, MAKELPARAM(Window.left + 1, Client.top + 40)) == HTLEFT &&
           SendMessageW(Frame, WM_NCHITTEST, 0, MAKELPARAM(Window.right - 2, Client.top + 40)) == HTRIGHT &&
           SendMessageW(Frame, WM_NCHITTEST, 0, MAKELPARAM(Client.left + 100, Window.bottom - 2)) == HTBOTTOM,
       "The invisible borders do not resize the window\n");
    DestroyWindow(Frame);
}

static UINT
CountOther(HWND Frame, COLORREF Color)
{
    RECT Window, Bounds;
    UINT Count = 0;
    HDC Screen;

    GetWindowRect(Frame, &Window);
    SetRectEmpty(&Bounds);
    ok(DwmGetWindowAttribute(Frame, DWMWA_CAPTION_BUTTON_BOUNDS, &Bounds, sizeof(Bounds)) == S_OK && !IsRectEmpty(&Bounds),
       "No button bounds\n");
    Screen = GetDC(NULL);
    for (LONG y = Bounds.top + 10; y < Bounds.bottom - 4; y++)
    {
        for (LONG x = Bounds.left + 1; x < Bounds.right - 12; x++)
        {
            COLORREF Pixel = GetPixel(Screen, Window.left + x, Window.top + y);

            if (abs(GetRValue(Pixel) - GetRValue(Color)) > 2 || abs(GetGValue(Pixel) - GetGValue(Color)) > 2 ||
                abs(GetBValue(Pixel) - GetBValue(Color)) > 2)
                Count++;
        }
    }
    ReleaseDC(NULL, Screen);
    return Count;
}

static VOID
TestOwnButtons(VOID)
{
    COLORREF Own = RGB((OWN_COLOR >> 16) & 0xFF, (OWN_COLOR >> 8) & 0xFF, OWN_COLOR & 0xFF);
    POINT Saved;
    HWND Frame;
    UINT Count;

    GetCursorPos(&Saved);
    SetCursorPos(10, 10);
    Frame = ShowFrame(0, WS_OVERLAPPEDWINDOW, TRUE, 0xFF000000u | OWN_COLOR);
    if (Frame)
    {
        Count = CountOther(Frame, Own);
        ok(Count == 0, "DWM drew %u pixels of its caption buttons over the program's own opaque caption\n", Count);
        DestroyWindow(Frame);
    }
    Frame = ShowFrame(0, WS_OVERLAPPEDWINDOW, TRUE, 0);
    if (Frame)
    {
        RECT Window, Bounds;
        COLORREF Back;
        HDC Screen = GetDC(NULL);

        GetWindowRect(Frame, &Window);
        DwmGetWindowAttribute(Frame, DWMWA_CAPTION_BUTTON_BOUNDS, &Bounds, sizeof(Bounds));
        Back = GetPixel(Screen, Window.left + Bounds.left + 3, Window.top + (Bounds.top + Bounds.bottom) / 2);
        ReleaseDC(NULL, Screen);
        Count = CountOther(Frame, Back);
        ok(Count > 20, "Only %u pixels of DWM's caption buttons show through the transparent caption\n", Count);
        DestroyWindow(Frame);
    }
    SetCursorPos(Saved.x, Saved.y);
}

static VOID
TestTransparentBorder(VOID)
{
    HWND Below, Frame;
    RECT Window;
    COLORREF Pixel;
    HDC Screen;

    Below = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"STATIC", NULL, WS_POPUP | WS_VISIBLE | SS_WHITERECT, 100, 100,
                            700, 500, NULL, NULL, GetModuleHandleW(NULL), NULL);
    ok(Below != NULL, "CreateWindowEx failed with %lu\n", GetLastError());
    UpdateWindow(Below);
    Frame = ShowFrame(0, WS_OVERLAPPEDWINDOW, FALSE, 0);
    if (Frame)
    {
        GetWindowRect(Frame, &Window);
        Screen = GetDC(NULL);
        Pixel = GetPixel(Screen, Window.left + 1, Window.top + 60);
        ReleaseDC(NULL, Screen);
        ok(GetRValue(Pixel) > 128 && GetGValue(Pixel) > 128 && GetBValue(Pixel) > 128,
           "The resize border shows 0x%06lx instead of the shaded white window below\n", Pixel);
        DestroyWindow(Frame);
    }
    DestroyWindow(Below);
}

static UINT
CountLightCaptionPixels(HWND Frame, BOOL InButtons)
{
    RECT Window, Buttons = { 0 };
    HDC Screen;
    UINT Count = 0;

    DwmFlush();
    DwmFlush();
    GetWindowRect(Frame, &Window);
    DwmGetWindowAttribute(Frame, DWMWA_CAPTION_BUTTON_BOUNDS, &Buttons, sizeof(Buttons));
    Screen = GetDC(NULL);
    for (LONG y = Buttons.top + 4; y < Buttons.bottom - 4; y++)
    {
        for (LONG x = InButtons ? Buttons.left : 40; x < (InButtons ? Buttons.right - 12 : Buttons.left); x++)
        {
            COLORREF Pixel = GetPixel(Screen, Window.left + x, Window.top + y);

            if (min(GetRValue(Pixel), min(GetGValue(Pixel), GetBValue(Pixel))) > 160)
                Count++;
        }
    }
    ReleaseDC(NULL, Screen);
    return Count;
}

static VOID
TestBlackCaption(VOID)
{
    COLOR_PREFERENCES Saved;
    HWND Frame;
    UINT Count;

    if (!SaveColorPreferences(&Saved))
        return;
    Frame = ShowFrame(0, WS_OVERLAPPEDWINDOW, FALSE, 0);
    if (!Frame)
        return;
    ok(DwmSettingsWriteColorScheme(DWM_COLOR_SCHEME_LIGHT) == ERROR_SUCCESS, "The light scheme was not written\n");
    DwmSettingsNotifyThemeChange();
    DwmSettingsBroadcastColorScheme();
    ok(DwmSettingsSetContentBackdrop(Frame, RGB(0, 0, 0), 255), "The black backdrop was not set\n");
    SetWindowTextW(Frame, L"");
    Count = CountLightCaptionPixels(Frame, FALSE);
    ok(Count == 0, "The caption without a title has %u light pixels\n", Count);
    SetWindowTextW(Frame, L"HHHHHHHH");
    Count = CountLightCaptionPixels(Frame, FALSE);
    ok(Count > 20, "The new title has only %u light pixels on a black caption\n", Count);
    Count = CountLightCaptionPixels(Frame, TRUE);
    ok(Count > 20, "The caption buttons have only %u light pixels on a black caption\n", Count);
    RestoreColorPreferences(&Saved);
    DestroyWindow(Frame);
}

static VOID
TestOpaquePaintButtons(VOID)
{
    HWND Frame = ShowFrame(0, WS_OVERLAPPEDWINDOW, TRUE, 0xFF000000u | OWN_COLOR);
    COLORREF Own = RGB((OWN_COLOR >> 16) & 0xFF, (OWN_COLOR >> 8) & 0xFF, OWN_COLOR & 0xFF);
    UINT Count;

    if (!Frame)
        return;
    ok(SetPropW(Frame, DWM_PROP_OPAQUE_FRAME_PAINT, (HANDLE)1), "SetProp failed with %lu\n", GetLastError());
    DwmFlush();
    DwmFlush();
    Count = CountOther(Frame, Own);
    ok(Count > 20, "Only %u pixels of DWM's caption buttons show over an opaque GDI frame\n", Count);
    DestroyWindow(Frame);
}

static VOID
CheckFrameScheme(HWND Frame, DWORD Scheme)
{
    COLORREF Expected = Scheme == DWM_COLOR_SCHEME_LIGHT ? RGB(243, 243, 243) : RGB(32, 32, 32);
    ULONG_PTR Color;

    ok(DwmSettingsWriteColorScheme(Scheme) == ERROR_SUCCESS, "The color scheme was not written\n");
    SendMessageW(Frame, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet");
    Color = (ULONG_PTR)GetPropW(Frame, DWM_PROP_BACKDROP_COLOR);
    ok(Color == (ULONG_PTR)Expected + 1, "The open frame has the color 0x%Ix instead of 0x%06lx in scheme %lu\n",
       (size_t)(Color ? Color - 1 : 0), Expected, Scheme);
}

static VOID
TestColorSchemeChange(VOID)
{
    COLOR_PREFERENCES Saved;
    HWND Frame;

    if (!SaveColorPreferences(&Saved))
        return;
    Frame = ShowFrame(0, WS_OVERLAPPEDWINDOW, FALSE, 0);
    if (!Frame)
        return;
    CheckFrameScheme(Frame, DWM_COLOR_SCHEME_LIGHT);
    CheckFrameScheme(Frame, DWM_COLOR_SCHEME_DARK);
    RestoreColorPreferences(&Saved);
    DestroyWindow(Frame);
}

static VOID
Pump(VOID)
{
    MSG Message;

    while (PeekMessageW(&Message, NULL, 0, 0, PM_REMOVE))
    {
        TranslateMessage(&Message);
        DispatchMessageW(&Message);
    }
}

static VOID
TestShortExtension(VOID)
{
    HWND Frame = ShowFrame(0, WS_OVERLAPPEDWINDOW, TRUE, 0);
    TITLEBARINFOEX Bar = { sizeof(Bar) };
    LONG Height, Top;
    RECT Window;

    if (!Frame)
        return;
    GetWindowRect(Frame, &Window);
    SendMessageW(Frame, WM_GETTITLEBARINFOEX, 0, (LPARAM)&Bar);
    Height = Bar.rgrect[5].bottom - Window.top;
    ok(Height > 24, "The close button ends at %ld\n", Height);
    for (Top = Height - 9; Top <= Height; Top += 3)
    {
        MARGINS Margins = { 0, 0, Top, 0 };
        LONG Row, Last = -1;

        ok(DwmExtendFrameIntoClientArea(Frame, &Margins) == S_OK, "The frame was not extended by %ld\n", Top);
        Pump();
        for (Row = 1; Row < Height + 4; Row++)
        {
            LPARAM Point = MAKELPARAM((Bar.rgrect[5].left + Bar.rgrect[5].right) / 2, Window.top + Row);
            LRESULT Result = HTNOWHERE;

            if (DwmDefWindowProc(Frame, WM_NCHITTEST, 0, Point, &Result) && Result == HTCLOSE)
                Last = Row;
        }
        ok(Last < Top, "With a frame of %ld rows, row %ld of the client area is still the close button\n", Top, Last);
        ok(Top < Height || Last == Height - 1, "With a frame of %ld rows the close button ends at row %ld\n", Top, Last);
    }
    DestroyWindow(Frame);
}

static UINT
CountGlyphPixels(const RECT *Button)
{
    HDC Screen = GetDC(NULL);
    COLORREF Back = GetPixel(Screen, Button->left + 3, (Button->top + Button->bottom) / 2);
    UINT Count = 0;

    for (LONG y = Button->top + 4; y < Button->bottom - 4; y++)
    {
        for (LONG x = Button->left + 4; x < Button->right - 4; x++)
        {
            COLORREF Pixel = GetPixel(Screen, x, y);

            if (abs(GetRValue(Pixel) - GetRValue(Back)) + abs(GetGValue(Pixel) - GetGValue(Back)) +
                    abs(GetBValue(Pixel) - GetBValue(Back)) > 90)
                Count++;
        }
    }
    ReleaseDC(NULL, Screen);
    return Count;
}

static VOID
TestHelpButton(VOID)
{
    static const DWORD Styles[] = { WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, WS_OVERLAPPEDWINDOW };
    COLORREF Normal, Hot;
    POINT Saved;

    GetCursorPos(&Saved);
    SetCursorPos(10, 10);
    for (UINT i = 0; i < ARRAYSIZE(Styles); i++)
    {
        const BOOL Expected = i == 0;
        HWND Frame = ShowFrame(WS_EX_CONTEXTHELP, Styles[i], FALSE, 0);
        TITLEBARINFOEX Bar = { sizeof(Bar) };
        const RECT *Help = &Bar.rgrect[4];
        RECT Window, Bounds;
        UINT Hits = 0, Glyph;
        HDC Screen;

        if (!Frame)
            break;
        GetWindowRect(Frame, &Window);
        SendMessageW(Frame, WM_GETTITLEBARINFOEX, 0, (LPARAM)&Bar);
        for (LONG x = Window.left; x < Window.right; x++)
            Hits += SendMessageW(Frame, WM_NCHITTEST, 0, MAKELPARAM(x, Window.top + 15)) == HTHELP;
        ok((Bar.rgstate[4] & STATE_SYSTEM_INVISIBLE) == (Expected ? 0u : STATE_SYSTEM_INVISIBLE) && IsRectEmpty(Help) != Expected,
           "Style 0x%lx: the help button is reported at %s in state 0x%lx\n", Styles[i], wine_dbgstr_rect(Help),
           Bar.rgstate[4]);
        ok(Hits == (UINT)(Help->right - Help->left), "Style 0x%lx: %u columns are the help button, it is %ld wide\n",
           Styles[i], Hits, Help->right - Help->left);
        if (Expected && !IsRectEmpty(Help))
        {
            ok(Help->right == Bar.rgrect[5].left, "The help button ends at %ld, the close button starts at %ld\n",
               Help->right, Bar.rgrect[5].left);
            ok(DwmGetWindowAttribute(Frame, DWMWA_CAPTION_BUTTON_BOUNDS, &Bounds, sizeof(Bounds)) == S_OK &&
                   Bounds.left == Help->left - Window.left,
               "DWMWA_CAPTION_BUTTON_BOUNDS starts at %ld without the help button at %ld\n", Bounds.left,
               Help->left - Window.left);
            Glyph = CountGlyphPixels(Help);
            ok(Glyph > 8, "The help button shows %u pixels of its question mark\n", Glyph);
            Screen = GetDC(NULL);
            Normal = GetPixel(Screen, Help->left + 3, (Help->top + Help->bottom) / 2);
            SendMessageW(Frame, WM_NCMOUSEMOVE, HTHELP,
                         MAKELPARAM((Help->left + Help->right) / 2, (Help->top + Help->bottom) / 2));
            DwmFlush();
            DwmFlush();
            Hot = GetPixel(Screen, Help->left + 3, (Help->top + Help->bottom) / 2);
            ReleaseDC(NULL, Screen);
            ok(Hot != Normal, "The help button stays 0x%06lx under the mouse\n", Normal);
        }
        DestroyWindow(Frame);
    }
    SetCursorPos(Saved.x, Saved.y);
}

/* A light system with dark programs and no DWM value comes back as it was */
static VOID
TestPreferencesKept(VOID)
{
    COLOR_PREFERENCES Saved, Mixed, After;

    if (!SaveColorPreferences(&Saved))
        return;
    ok(DwmSettingsSetDword(REACTOS_PERSONALIZE_KEY, L"AppsUseLightTheme", 0) == ERROR_SUCCESS &&
           DwmSettingsSetDword(REACTOS_PERSONALIZE_KEY, L"SystemUsesLightTheme", 1) == ERROR_SUCCESS,
       "The mixed preferences were not written\n");
    RegDeleteKeyValueW(HKEY_CURRENT_USER, REACTOS_DWM_SETTINGS_KEY, REACTOS_DWM_COLOR_SCHEME);
    if (SaveColorPreferences(&Mixed))
    {
        ok(DwmSettingsWriteColorScheme(DWM_COLOR_SCHEME_DARK) == ERROR_SUCCESS, "The dark scheme was not written\n");
        RestoreColorPreferences(&Mixed);
        ok(SaveColorPreferences(&After) && !memcmp(&Mixed, &After, sizeof(After)),
           "The three preferences did not come back independently\n");
        ok(!After.Value[2].Present, "A missing value was made permanent\n");
    }
    RestoreColorPreferences(&Saved);
}

static LONG
CloseWidth(HWND Frame)
{
    TITLEBARINFOEX Bar = { sizeof(Bar) };
    RECT Bounds = { 0 }, Window;

    SendMessageW(Frame, WM_GETTITLEBARINFOEX, 0, (LPARAM)&Bar);
    GetWindowRect(Frame, &Window);
    ok(DwmGetWindowAttribute(Frame, DWMWA_CAPTION_BUTTON_BOUNDS, &Bounds, sizeof(Bounds)) == S_OK &&
           Bounds.left == Bar.rgrect[2].left - Window.left && Bounds.right == Bar.rgrect[5].right - Window.left,
       "The published buttons %s are not where the title bar reports them, %ld to %ld\n", wine_dbgstr_rect(&Bounds),
       Bar.rgrect[2].left - Window.left, Bar.rgrect[5].right - Window.left);
    return Bar.rgrect[5].right - Bar.rgrect[5].left;
}

static VOID
TestMonitorDpi(VOID)
{
    CALL_TWO_PARAM CallTwoParam = (CALL_TWO_PARAM)GetProcAddress(GetModuleHandleW(L"win32u.dll"), "NtUserCallTwoParam");
    HWND Frame = ShowFrame(0, WS_OVERLAPPEDWINDOW, FALSE, 0);
    HMONITOR Monitor = MonitorFromWindow(Frame, MONITOR_DEFAULTTONEAREST);
    UINT Saved = GetDpiForWindow(Frame), Steps[3] = { Saved, Saved == 144 ? 96 : 144, Saved };

    ok(CallTwoParam != NULL, "NtUserCallTwoParam is missing\n");
    if (!Frame || !CallTwoParam)
        return;
    for (UINT i = 0; i < ARRAYSIZE(Steps); i++)
    {
        LONG Width;

        if (i != 0)
            ok(CallTwoParam((DWORD_PTR)Monitor, Steps[i], SET_MONITOR_DPI), "The monitor did not take %u DPI\n", Steps[i]);
        Pump();
        ok(GetDpiForWindow(Frame) == Steps[i], "The window has %u DPI instead of %u\n", GetDpiForWindow(Frame), Steps[i]);
        Width = CloseWidth(Frame);
        ok(Width == MulDiv(46, Steps[i], 96), "Step %u: the close button is %ld pixels wide at %u DPI\n", i, Width, Steps[i]);
    }
    DestroyWindow(Frame);
}

static VOID
TestCaptionDamage(VOID)
{
    static DPT_SNAPSHOT Snapshot;
    HMODULE Profiler = LoadLibraryW(L"dwmprof.dll");
    PROFILE_START Start = Profiler ? (PROFILE_START)GetProcAddress(Profiler, "DwmProfileStartCapture") : NULL;
    PROFILE_STOP Stop = Profiler ? (PROFILE_STOP)GetProcAddress(Profiler, "DwmProfileStopCapture") : NULL;

    if (!Start || !Stop || !SoftwareCompositor())
    {
        skip("The compositor's counters are not available\n");
        if (Profiler)
            FreeLibrary(Profiler);
        return;
    }
    for (UINT Own = 0; Own < 2; Own++)
    {
        HWND Frame = ShowFrame(0, WS_OVERLAPPEDWINDOW, Own, 0xFF000000u | OWN_COLOR);
        ULONGLONG Drawn = MAXULONGLONG, Most;
        RECT Window, Client;
        POINT Origin = { 0, 0 };

        if (!Frame)
            break;
        SetWindowPos(Frame, NULL, 40, 40, 800, 500, SWP_NOZORDER);
        UpdateWindow(Frame);
        Pump();
        DwmFlush();
        GetWindowRect(Frame, &Window);
        GetClientRect(Frame, &Client);
        ClientToScreen(Frame, &Origin);
        Most = (ULONGLONG)(Window.right - Window.left) * (Origin.y - Window.top) * 5 / 4;
        for (UINT Step = 0; Step < 8; Step++)
        {
            ULONG Session = 0;

            ok(Start(&Session) == S_OK, "The capture did not start\n");
            SetWindowTextW(Frame, (Step & 1) ? L"One title" : L"Another title");
            DwmFlush();
            ok(Stop(Session, &Snapshot, sizeof(Snapshot)) == S_OK, "The capture did not stop\n");
            Drawn = min(Drawn, Snapshot.Domain[0].Counter[DPT_BEGIN].Bytes / sizeof(ULONG));
        }
        ok(Drawn <= Most && (Own || Drawn != 0),
           "A new title in %s caption draws %I64u pixels again, the caption has %I64u\n", Own ? "the program's own" : "DWM's",
           Drawn, Most * 4 / 5);
        DestroyWindow(Frame);
    }
    FreeLibrary(Profiler);
}

static VOID
CheckThemeFrame(HWND Frame, BOOL Themed, PCSTR Name)
{
    RECT Window, Visible;
    LONG Inset;

    DwmFlush();
    ok(GetWindowRect(Frame, &Window) &&
           DwmGetWindowAttribute(Frame, DWMWA_EXTENDED_FRAME_BOUNDS, &Visible, sizeof(Visible)) == S_OK,
       "%s: no frame bounds\n", Name);
    Inset = Themed ? GetSystemMetrics(SM_CXSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER) - GetSystemMetrics(SM_CXBORDER) : 0;
    ok(Visible.left - Window.left == Inset && Window.right - Visible.right == Inset,
       "%s: the visible frame is %s in the window %s, the invisible border should be %ld\n", Name,
       wine_dbgstr_rect(&Visible), wine_dbgstr_rect(&Window), Inset);
    ok(!GetPropW(Frame, DWM_PROP_RESIZE_ONLY_FRAME) == !Themed, "%s: the border policy is %p\n", Name,
       GetPropW(Frame, DWM_PROP_RESIZE_ONLY_FRAME));
}

START_TEST(win11_theme_switch)
{
    WNDCLASSW Class = { 0, DefWindowProcW, 0, 0, GetModuleHandleW(NULL), NULL, NULL, (HBRUSH)(COLOR_WINDOW + 1), NULL,
                        L"Win11Switch" };
    SET_VISUAL_STYLE SetVisualStyle = (SET_VISUAL_STYLE)GetProcAddress(GetModuleHandleW(L"uxtheme.dll"), MAKEINTRESOURCEA(65));
    WCHAR Path[MAX_PATH], Color[64], Size[64];
    HWND Menu, NoMenu;

    if (!IsThemeActive() || !SetVisualStyle ||
        FAILED(GetCurrentThemeName(Path, ARRAYSIZE(Path), Color, ARRAYSIZE(Color), Size, ARRAYSIZE(Size))))
    {
        skip("The visual style is not active\n");
        return;
    }
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    ok(RegisterClassW(&Class) != 0, "RegisterClass failed with %lu\n", GetLastError());
    Menu = CreateWindowExW(0, Class.lpszClassName, L"Menu", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 400, 300, NULL,
                           NULL, Class.hInstance, NULL);
    NoMenu = CreateWindowExW(0, Class.lpszClassName, L"No menu", WS_CAPTION | WS_THICKFRAME | WS_VISIBLE, 300, 200, 400, 300,
                             NULL, NULL, Class.hInstance, NULL);
    ok(Menu && NoMenu, "CreateWindowEx failed with %lu\n", GetLastError());
    Pump();
    CheckThemeFrame(Menu, TRUE, "window menu, theme on");
    CheckThemeFrame(NoMenu, TRUE, "no window menu, theme on");
    ok(SetVisualStyle(NULL, NULL, NULL, 0) == S_OK, "The visual style was not turned off\n");
    Pump();
    ok(!IsThemeActive(), "The visual style is still active\n");
    CheckThemeFrame(Menu, FALSE, "window menu, theme off");
    CheckThemeFrame(NoMenu, FALSE, "no window menu, theme off");
    ok(SetVisualStyle(Path, Color, Size, 0) == S_OK, "The visual style was not turned on again\n");
    Pump();
    CheckThemeFrame(Menu, TRUE, "window menu, theme on again");
    CheckThemeFrame(NoMenu, TRUE, "no window menu, theme on again");
    DestroyWindow(NoMenu);
    DestroyWindow(Menu);
    UnregisterClassW(Class.lpszClassName, Class.hInstance);
}

START_TEST(win11_frame)
{
    WNDCLASSW Class = { 0, FrameProc, 0, 0, GetModuleHandleW(NULL), NULL, NULL, (HBRUSH)(COLOR_WINDOW + 1), NULL,
                        L"Win11Frame" };
    BOOL Composed = FALSE;

    if (FAILED(DwmIsCompositionEnabled(&Composed)) || !Composed || !IsThemeActive())
    {
        skip("The compositor or the visual style is not active\n");
        return;
    }
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Class.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    ok(RegisterClassW(&Class) != 0, "RegisterClass failed with %lu\n", GetLastError());
    ok(DWM_CORNER_RADIUS_96 == 8, "Top-level windows have a corner radius of %u\n", DWM_CORNER_RADIUS_96);
    TestGeometry();
    TestOwnButtons();
    TestTransparentBorder();
    TestBlackCaption();
    TestOpaquePaintButtons();
    TestColorSchemeChange();
    TestShortExtension();
    TestHelpButton();
    TestPreferencesKept();
    TestMonitorDpi();
    TestCaptionDamage();
    UnregisterClassW(L"Win11Frame", GetModuleHandleW(NULL));
}
