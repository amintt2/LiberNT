/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for DWM thumbnails and iconic bitmaps
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <dwmapi.h>

#define RED   RGB(255, 0, 0)
#define BLUE  RGB(0, 0, 255)
#define GREEN RGB(0, 255, 0)
#define WHITE RGB(255, 255, 255)

#define SOURCE_WIDTH  120
#define SOURCE_HEIGHT 80

static COLORREF LeftColor = RED;

static LRESULT CALLBACK
SourceProc(HWND Window, UINT Message, WPARAM wParam, LPARAM lParam)
{
    if (Message == WM_PAINT)
    {
        RECT Left = {0, 0, SOURCE_WIDTH / 2, SOURCE_HEIGHT}, Right = {SOURCE_WIDTH / 2, 0, SOURCE_WIDTH, SOURCE_HEIGHT};
        HBRUSH LeftBrush = CreateSolidBrush(LeftColor), RightBrush = CreateSolidBrush(BLUE);
        PAINTSTRUCT Paint;
        HDC Dc = BeginPaint(Window, &Paint);

        FillRect(Dc, &Left, LeftBrush);
        FillRect(Dc, &Right, RightBrush);
        EndPaint(Window, &Paint);
        DeleteObject(LeftBrush);
        DeleteObject(RightBrush);
        return 0;
    }
    return DefWindowProcW(Window, Message, wParam, lParam);
}

static HWND
CreateTestWindow(const WCHAR *Class, WNDPROC Procedure, int X, int Width, int Height)
{
    WNDCLASSW Info = {0};
    BOOL Off = TRUE;
    HWND Window;

    Info.lpfnWndProc = Procedure;
    Info.hInstance = GetModuleHandleW(NULL);
    Info.hbrBackground = GetStockObject(WHITE_BRUSH);
    Info.lpszClassName = Class;
    RegisterClassW(&Info);
    Window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, Class, L"thumbnail", WS_POPUP,
                             X, 40, Width, Height, NULL, NULL, Info.hInstance, NULL);
    if (Window != NULL)
    {
        DwmSetWindowAttribute(Window, DWMWA_TRANSITIONS_FORCEDISABLED, &Off, sizeof(Off));
        ShowWindow(Window, SW_SHOWNA);
        UpdateWindow(Window);
    }
    return Window;
}

static void
CheckPixel_(int Line, HWND Window, int X, int Y, COLORREF Expected)
{
    POINT Point = {X, Y};
    HDC Screen = GetDC(NULL);
    COLORREF Color;

    ok_(__FILE__, Line)(DwmFlush() == S_OK, "DwmFlush failed\n");
    ClientToScreen(Window, &Point);
    Color = GetPixel(Screen, Point.x, Point.y);
    ReleaseDC(NULL, Screen);
    ok_(__FILE__, Line)(abs(GetRValue(Color) - GetRValue(Expected)) <= 2 &&
                        abs(GetGValue(Color) - GetGValue(Expected)) <= 2 &&
                        abs(GetBValue(Color) - GetBValue(Expected)) <= 2,
                        "(%d,%d) is %06lx, expected %06lx\n", X, Y, Color, Expected);
}
#define CheckPixel(Window, X, Y, Expected) CheckPixel_(__LINE__, Window, X, Y, Expected)

static void
Test_Registration(HWND Source, HWND Destination)
{
    HWND Child = CreateWindowW(L"static", NULL, WS_CHILD, 0, 0, 10, 10, Destination, NULL, NULL, NULL);
    DWM_THUMBNAIL_PROPERTIES Properties = {0};
    HTHUMBNAIL First = NULL, Second = NULL;
    SIZE Size = {0};

    ok(Child != NULL, "No child window\n");
    ok_hex(DwmRegisterThumbnail(NULL, Source, &First), E_INVALIDARG);
    ok_hex(DwmRegisterThumbnail(Destination, NULL, &First), E_INVALIDARG);
    ok_hex(DwmRegisterThumbnail(Destination, Source, NULL), E_INVALIDARG);
    ok_hex(DwmRegisterThumbnail(Child, Source, &First), E_INVALIDARG);
    ok_hex(DwmRegisterThumbnail(Destination, Child, &First), E_INVALIDARG);
    ok_hex(DwmRegisterThumbnail(GetShellWindow(), Source, &First), E_INVALIDARG);
    ok_ptr(First, NULL);
    DestroyWindow(Child);

    ok_hex(DwmRegisterThumbnail(Destination, Source, &First), S_OK);
    ok_hex(DwmRegisterThumbnail(Destination, Source, &Second), S_OK);
    ok(First != NULL && Second != NULL && First != Second, "Got %p and %p\n", First, Second);

    ok_hex(DwmQueryThumbnailSourceSize(First, NULL), E_INVALIDARG);
    ok_hex(DwmQueryThumbnailSourceSize(NULL, &Size), E_INVALIDARG);
    ok_hex(DwmQueryThumbnailSourceSize(First, &Size), S_OK);
    ok_long(Size.cx, SOURCE_WIDTH);
    ok_long(Size.cy, SOURCE_HEIGHT);

    ok_hex(DwmUpdateThumbnailProperties(First, NULL), E_INVALIDARG);
    ok_hex(DwmUpdateThumbnailProperties(NULL, &Properties), E_INVALIDARG);
    ok_hex(DwmUpdateThumbnailProperties(First, &Properties), S_OK);

    ok_hex(DwmUnregisterThumbnail(NULL), E_INVALIDARG);
    ok_hex(DwmUnregisterThumbnail(First), S_OK);
    ok_hex(DwmUnregisterThumbnail(First), E_INVALIDARG);
    ok_hex(DwmUpdateThumbnailProperties(First, &Properties), E_INVALIDARG);
    ok_hex(DwmUnregisterThumbnail(Second), S_OK);
}

/* The blue half of the source fills the left part of the destination, a white window lies behind it */
static void
Test_Clipping(HWND Destination, HTHUMBNAIL Thumbnail)
{
    HWND Behind = CreateTestWindow(L"ThumbnailBehind", DefWindowProcW, 240, 200, 120);
    DWORD Corner = DWMWCP_ROUND;
    DWM_THUMBNAIL_PROPERTIES Properties = {0};
    POINT Point = {0, 0};
    HRGN Region, Part;
    COLORREF Color;
    HDC Screen;

    ok(Behind != NULL, "No window: %lu\n", GetLastError());
    SetWindowPos(Destination, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    Properties.dwFlags = DWM_TNP_RECTDESTINATION;
    SetRect((RECT *)&Properties.rcDestination, 0, 0, 90, 120);
    ok_hex(DwmUpdateThumbnailProperties(Thumbnail, &Properties), S_OK);
    CheckPixel(Destination, 45, 60, BLUE);
    CheckPixel(Destination, 80, 20, BLUE);

    Region = CreateRectRgn(0, 0, 60, 120);
    Part = CreateRectRgn(20, 40, 40, 80);
    CombineRgn(Region, Region, Part, RGN_DIFF);
    DeleteObject(Part);
    ok(SetWindowRgn(Destination, Region, TRUE) != 0, "SetWindowRgn failed\n");
    CheckPixel(Destination, 10, 60, BLUE);
    CheckPixel(Destination, 50, 60, BLUE);
    CheckPixel(Destination, 30, 20, BLUE);
    CheckPixel(Destination, 30, 60, WHITE);
    CheckPixel(Destination, 75, 60, WHITE);
    ok(SetWindowRgn(Destination, NULL, TRUE) != 0, "SetWindowRgn failed\n");
    CheckPixel(Destination, 30, 60, BLUE);

    ok_hex(DwmSetWindowAttribute(Destination, DWMWA_WINDOW_CORNER_PREFERENCE, &Corner, sizeof(Corner)), S_OK);
    CheckPixel(Destination, 20, 20, BLUE);
    Screen = GetDC(NULL);
    ClientToScreen(Destination, &Point);
    Color = GetPixel(Screen, Point.x, Point.y);
    ReleaseDC(NULL, Screen);
    /* white in the shadow of the window */
    ok(GetRValue(Color) >= 64, "The corner is %06lx\n", Color);
    Corner = DWMWCP_DEFAULT;
    ok_hex(DwmSetWindowAttribute(Destination, DWMWA_WINDOW_CORNER_PREFERENCE, &Corner, sizeof(Corner)), S_OK);
    DestroyWindow(Behind);
}

static void
Test_Picture(HWND Source, HWND Destination)
{
    DWM_THUMBNAIL_PROPERTIES Properties = {0};
    HTHUMBNAIL Thumbnail;
    HRESULT hr;

    hr = DwmRegisterThumbnail(Destination, Source, &Thumbnail);
    ok_hex(hr, S_OK);
    if (FAILED(hr))
        return;
    CheckPixel(Destination, 30, 30, WHITE);

    Properties.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE;
    Properties.fVisible = TRUE;
    SetRect((RECT *)&Properties.rcDestination, 20, 20, 140, 60);
    ok_hex(DwmUpdateThumbnailProperties(Thumbnail, &Properties), S_OK);
    /* 120x80 in 120x40 is 60x40, the rest of the rectangle stays empty */
    CheckPixel(Destination, 60, 40, RED);
    CheckPixel(Destination, 100, 40, BLUE);
    CheckPixel(Destination, 30, 40, WHITE);
    CheckPixel(Destination, 130, 40, WHITE);
    CheckPixel(Destination, 10, 40, WHITE);
    CheckPixel(Destination, 150, 40, WHITE);
    CheckPixel(Destination, 40, 70, WHITE);
    CheckPixel(Source, 10, 10, RED);

    LeftColor = GREEN;
    RedrawWindow(Source, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW);
    CheckPixel(Destination, 60, 40, GREEN);

    Properties.dwFlags = DWM_TNP_RECTSOURCE;
    SetRect((RECT *)&Properties.rcSource, SOURCE_WIDTH / 2, 0, SOURCE_WIDTH, SOURCE_HEIGHT);
    ok_hex(DwmUpdateThumbnailProperties(Thumbnail, &Properties), S_OK);
    CheckPixel(Destination, 70, 40, BLUE);
    CheckPixel(Destination, 90, 40, BLUE);
    CheckPixel(Destination, 40, 40, WHITE);
    CheckPixel(Destination, 120, 40, WHITE);

    Properties.dwFlags = DWM_TNP_OPACITY;
    Properties.opacity = 127;
    ok_hex(DwmUpdateThumbnailProperties(Thumbnail, &Properties), S_OK);
    CheckPixel(Destination, 80, 40, RGB(128, 128, 255));

    Properties.dwFlags = DWM_TNP_VISIBLE | DWM_TNP_OPACITY;
    Properties.opacity = 255;
    Properties.fVisible = FALSE;
    ok_hex(DwmUpdateThumbnailProperties(Thumbnail, &Properties), S_OK);
    CheckPixel(Destination, 80, 40, WHITE);

    Properties.dwFlags = DWM_TNP_VISIBLE;
    Properties.fVisible = TRUE;
    ok_hex(DwmUpdateThumbnailProperties(Thumbnail, &Properties), S_OK);
    CheckPixel(Destination, 80, 40, BLUE);
    Test_Clipping(Destination, Thumbnail);

    DestroyWindow(Source);
    CheckPixel(Destination, 40, 40, WHITE);
    ok_hex(DwmUnregisterThumbnail(Thumbnail), S_OK);
}

static void
Test_IconicBitmaps(HWND Window)
{
    BITMAPINFO Info = {{sizeof(Info.bmiHeader), 16, -16, 1, 32, BI_RGB}};
    HBITMAP Deep, Mono = CreateBitmap(16, 16, 1, 1, NULL);
    POINT Offset = {0, 0};
    void *Bits;

    Deep = CreateDIBSection(NULL, &Info, DIB_RGB_COLORS, &Bits, NULL, 0);
    ok(Deep != NULL && Mono != NULL, "No bitmaps\n");

    ok_hex(DwmSetIconicThumbnail(Window, Deep, 0), S_OK);
    ok_hex(DwmSetIconicThumbnail(Window, Deep, DWM_SIT_DISPLAYFRAME), S_OK);
    ok_hex(DwmSetIconicThumbnail(NULL, Deep, 0), E_INVALIDARG);
    ok_hex(DwmSetIconicThumbnail(GetShellWindow(), Deep, 0), E_INVALIDARG);
    ok_hex(DwmSetIconicThumbnail(Window, NULL, 0), E_INVALIDARG);
    ok_hex(DwmSetIconicThumbnail(Window, Mono, 0), E_INVALIDARG);

    ok_hex(DwmSetIconicLivePreviewBitmap(Window, Deep, NULL, 0), S_OK);
    ok_hex(DwmSetIconicLivePreviewBitmap(Window, Deep, &Offset, DWM_SIT_DISPLAYFRAME), S_OK);
    ok_hex(DwmSetIconicLivePreviewBitmap(NULL, Deep, NULL, 0), E_INVALIDARG);
    ok_hex(DwmSetIconicLivePreviewBitmap(Window, NULL, NULL, 0), E_INVALIDARG);

    ok_hex(DwmInvalidateIconicBitmaps(Window), S_OK);
    ok_hex(DwmInvalidateIconicBitmaps(NULL), E_INVALIDARG);
    ok_hex(DwmInvalidateIconicBitmaps(GetShellWindow()), E_INVALIDARG);

    DeleteObject(Deep);
    DeleteObject(Mono);
}

START_TEST(Thumbnail)
{
    HWND Source, Destination;
    BOOL Enabled = FALSE;

    SetProcessDPIAware();
    if (FAILED(DwmIsCompositionEnabled(&Enabled)) || !Enabled)
    {
        skip("Composition is off\n");
        return;
    }

    Source = CreateTestWindow(L"ThumbnailSource", SourceProc, 40, SOURCE_WIDTH, SOURCE_HEIGHT);
    Destination = CreateTestWindow(L"ThumbnailDestination", DefWindowProcW, 240, 200, 120);
    ok(Source != NULL && Destination != NULL, "No windows: %lu\n", GetLastError());
    if (Source != NULL && Destination != NULL)
    {
        Test_Registration(Source, Destination);
        Test_IconicBitmaps(Destination);
        Test_Picture(Source, Destination);
    }
    if (IsWindow(Source))
        DestroyWindow(Source);
    if (IsWindow(Destination))
        DestroyWindow(Destination);
}
