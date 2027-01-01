/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A taskbar hidden against a neighbour, its flyouts and the other taskbars stay on their displays
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "traywndhost.h"

#define OWN ((HMONITOR)0x10)
#define NEIGHBOUR ((HMONITOR)0x20)
#define MAIN_BAR ((HWND)0x30)
#define SECOND_BAR ((HWND)0x40)
#define NOTIFY_AREA ((HWND)0x50)
#define START_BUTTON ((HWND)0x60)
#define THICKNESS 48

static CTrayWindow *g_Main;
static CSecondaryTrayWindow *g_Second;
static RECT g_Anchor;
static RECT g_Own, g_Neighbour, g_MainWindow, g_SecondWindow;
static BOOL g_OwnGone;
static ULONG g_Created, g_Closed;

static RECT MakeRect(LONG Left, LONG Top, LONG Right, LONG Bottom)
{
    RECT Rect = { Left, Top, Right, Bottom };
    return Rect;
}

static LONGLONG Common(const RECT &A, const RECT &B)
{
    LONG Width = min(A.right, B.right) - max(A.left, B.left), Height = min(A.bottom, B.bottom) - max(A.top, B.top);
    return Width > 0 && Height > 0 ? (LONGLONG)Width * Height : 0;
}

static HMONITOR Pick(const RECT &Rect, DWORD Flags)
{
    LONGLONG First = g_OwnGone ? 0 : Common(Rect, g_Own), Second = Common(Rect, g_Neighbour);

    if (First == 0 && Second == 0)
        return Flags == MONITOR_DEFAULTTONULL ? NULL : NEIGHBOUR;
    return First >= Second && !g_OwnGone ? OWN : NEIGHBOUR;
}

extern "C" {
BOOL WINAPI EqualRect(const RECT *A, const RECT *B) { return memcmp(A, B, sizeof(*A)) == 0; }
BOOL WINAPI OffsetRect(RECT *Rect, int X, int Y) { Rect->left += X; Rect->right += X; Rect->top += Y; Rect->bottom += Y; return TRUE; }
int WINAPI GetSystemMetrics(int) { return 2; }
BOOL WINAPI GetWindowRect(HWND Window, RECT *Rect) { *Rect = Window != SECOND_BAR ? g_MainWindow : g_SecondWindow; return TRUE; }
HMONITOR WINAPI MonitorFromWindow(HWND Window, DWORD Flags) { return Pick(Window != SECOND_BAR ? g_MainWindow : g_SecondWindow, Flags); }
HMONITOR WINAPI MonitorFromRect(const RECT *Rect, DWORD Flags) { return Pick(*Rect, Flags); }
LONG WINAPI GetWindowLongW(HWND, int) { return 0; }
HWND WINAPI GetAncestor(HWND Window, UINT) { return Window == SECOND_BAR ? SECOND_BAR : MAIN_BAR; }
HWND WINAPI GetParent(HWND) { return MAIN_BAR; }

LRESULT WINAPI SendMessageW(HWND Window, UINT Message, WPARAM wParam, LPARAM lParam)
{
    CMessageMap *Map = Window == MAIN_BAR ? (CMessageMap *)g_Main : Window == SECOND_BAR ? (CMessageMap *)g_Second : NULL;
    LRESULT Result = 0;

    if (Map != NULL && Message == TWM_GETHIDESHIFT)
        Map->ProcessWindowMessage(Window, Message, wParam, lParam, Result, 0);
    return Result;
}

DWORD WINAPI SHGetValueW(HKEY, LPCWSTR, LPCWSTR, LPDWORD, LPVOID, LPDWORD) { return ERROR_FILE_NOT_FOUND; }
BOOL WINAPI DestroyWindow(HWND Window) { CHECK(Window == SECOND_BAR); ++g_Closed; return TRUE; }

BOOL WINAPI GetMonitorInfoW(HMONITOR Monitor, MONITORINFO *Info)
{
    if (Monitor != NEIGHBOUR && (Monitor != OWN || g_OwnGone))
        return FALSE;
    Info->rcMonitor = Info->rcWork = Monitor == OWN ? g_Own : g_Neighbour;
    return TRUE;
}

BOOL WINAPI EnumDisplayMonitors(HDC hdc, const RECT *, MONITORENUMPROC Proc, LPARAM Param)
{
    if (!g_OwnGone && !Proc(OWN, hdc, &g_Own, Param))
        return FALSE;
    return Proc(NEIGHBOUR, hdc, &g_Neighbour, Param);
}
}

/* A taskbar that is asked for is counted, and its window is refused */

extern "C" HWND WINAPI CreateWindowExW(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID) { ++g_Created; return NULL; }
extern "C" ATOM WINAPI RegisterClassExW(const WNDCLASSEXW *) { return 1; }
extern "C" HCURSOR WINAPI LoadCursorW(HINSTANCE, LPCWSTR) { return NULL; }
extern "C" VOID WINAPI EnterCriticalSection(CRITICAL_SECTION *) {}
extern "C" VOID WINAPI LeaveCriticalSection(CRITICAL_SECTION *) {}
extern "C" DWORD WINAPI GetCurrentThreadId(void) { return 1; }
extern "C" HANDLE WINAPI GetCurrentProcess(void) { return NULL; }
extern "C" BOOL WINAPI DeleteObject(HGDIOBJ) { return TRUE; }
extern "C" BOOL WINAPI FlushInstructionCache(HANDLE, LPCVOID, SIZE_T) { return TRUE; }

VOID TrayNetwork_Toggle(HWND, const RECT *Anchor) { g_Anchor = *Anchor; }
HRESULT StartMenu2_Popup(HWND, const RECT *Button, UINT, BOOL) { g_Anchor = *Button; return E_FAIL; }

static RECT Beside(UINT Position, const RECT &Own)
{
    switch (Position)
    {
        case ABE_LEFT:
            return MakeRect(-1920, 0, 0, 1080);
        case ABE_TOP:
            return MakeRect(0, -1080, 1920, 0);
        case ABE_RIGHT:
            return MakeRect(Own.right, 0, Own.right + 1920, 1080);
        default:
            return MakeRect(0, Own.bottom, 1920, Own.bottom + 1080);
    }
}

static RECT Bar(UINT Position, const RECT &Display)
{
    RECT Rect = Display;

    switch (Position)
    {
        case ABE_LEFT:
            Rect.right = Rect.left + THICKNESS;
            break;
        case ABE_TOP:
            Rect.bottom = Rect.top + THICKNESS;
            break;
        case ABE_RIGHT:
            Rect.left = Rect.right - THICKNESS;
            break;
        default:
            Rect.top = Rect.bottom - THICKNESS;
            break;
    }
    return Rect;
}

/* What the taskbar does when the display changes, without its controls */
static void ChangeDisplays(CTrayWindow *Tray)
{
    WINDOWPOS Place = {};

    Tray->RegLoadSettings();
    Tray->ChangingWinPos(&Place);
    g_MainWindow = MakeRect(Place.x, Place.y, Place.x + Place.cx, Place.y + Place.cy);
    g_Created = g_Closed = 0;
    Tray->UpdateSecondaryTrays();
}

static void TestPlaces(CTrayWindow *Tray, UINT Position)
{
    RECT Place, Shown = Bar(Position, g_Own);
    BOOL Handled = TRUE;

    CHECK(ShellTrayShownRect(MAIN_BAR, &Place) && EqualRect(&Place, &Shown));
    CHECK(ShellTrayMonitor(MAIN_BAR) == OWN && ShellTrayMonitor(NOTIFY_AREA) == OWN);
    CHECK(!ShellTrayShownRect(NULL, &Place));

    ZeroMemory(&g_Anchor, sizeof(g_Anchor));
    Tray->m_TrayNotify = NOTIFY_AREA;
    Tray->OnShowNetworkFlyout(TWM_SHOWNETWORKFLYOUT, 0, 0, Handled);
    Tray->m_TrayNotify = NULL;
    CHECK(EqualRect(&g_Anchor, &Shown));
    ZeroMemory(&g_Anchor, sizeof(g_Anchor));
    Tray->PopupStartMenu(START_BUTTON, FALSE);
    CHECK(EqualRect(&g_Anchor, &Shown));
}

/* The second taskbar hides past the same edge from its side */
static void TestSecondPlaces(CSecondaryTrayWindow *Tray, UINT Position)
{
    UINT Edge = Position ^ 2;
    RECT Place, Shown = Bar(Edge, g_Neighbour);
    DWORD Was = Tray->m_Edge;

    Tray->m_Edge = Edge;
    Tray->m_HideOffset = THICKNESS - 2;
    g_SecondWindow = Shown;
    OffsetRect(&g_SecondWindow, Tray->GetHideShift().x, Tray->GetHideShift().y);
    CHECK(MonitorFromWindow(SECOND_BAR, MONITOR_DEFAULTTONEAREST) == OWN);
    CHECK(ShellTrayShownRect(SECOND_BAR, &Place) && EqualRect(&Place, &Shown));
    CHECK(ShellTrayMonitor(SECOND_BAR) == NEIGHBOUR);
    Tray->m_Edge = Was;
    Tray->m_HideOffset = 0;
    g_SecondWindow = Bar(Position, g_Neighbour);
}

static void Edge(UINT Position, BOOL Hidden)
{
    CComObject<CTrayWindow> Main;
    CComObject<CSecondaryTrayWindow> Second;
    LONG Hide = Hidden ? THICKNESS - 2 : 0;

    Second.AddRef();
    Second.AddRef();
    Second.AddRef();
    g_OwnGone = FALSE;
    g_Own = MakeRect(0, 0, 1920, 1080);
    g_Neighbour = Beside(Position, g_Own);
    g_SecondWindow = Bar(Position, g_Neighbour);
    g_TaskbarSettings.sr.AutoHide = TRUE;
    g_TaskbarSettings.sr.AlwaysOnTop = FALSE;
    g_TaskbarSettings.sr.Position = Position;
    g_TaskbarSettings.sr.Rect = Bar(Position, g_Own);
    g_TaskbarSettings.sr.Size.cx = g_TaskbarSettings.sr.Size.cy = THICKNESS;
    g_Main = &Main;
    g_Second = &Second;
    Main.m_hWnd = MAIN_BAR;
    Main.m_Theme = (HTHEME)1;
    Main.m_AutoHideState = Hidden ? AUTOHIDE_HIDDEN : AUTOHIDE_SHOWN;
    Main.m_AutoHideOffset.cx = Position == ABE_LEFT ? -Hide : Position == ABE_RIGHT ? Hide : 0;
    Main.m_AutoHideOffset.cy = Position == ABE_TOP ? -Hide : Position == ABE_BOTTOM ? Hide : 0;
    Second.m_hWnd = SECOND_BAR;
    Second.m_Edge = Position;
    Second.m_bAutoHide = TRUE;
    Second.m_Placing = TRUE;
    Second.m_rcMonitor = g_Neighbour;
    Main.m_SecondaryTrays[0] = &Second;
    Main.m_SecondaryTrayCount = 1;

    /* The display of the main taskbar gets another size */
    g_Own = MakeRect(0, 0, 2560, 1440);
    g_Neighbour = Beside(Position, g_Own);
    g_SecondWindow = Bar(Position, g_Neighbour);
    ChangeDisplays(&Main);
    CHECK((MonitorFromWindow(MAIN_BAR, MONITOR_DEFAULTTONEAREST) == NEIGHBOUR) == Hidden);
    CHECK(Main.m_Monitor == OWN);
    CHECK(g_Created == 0 && g_Closed == 0);
    CHECK(Main.m_SecondaryTrayCount == 1 && Main.m_SecondaryTrays[0] == &Second);
    CHECK(EqualRect(&Second.m_rcMonitor, &g_Neighbour));
    TestPlaces(&Main, Position);
    TestSecondPlaces(&Second, Position);

    /* The display of the main taskbar goes, and the one that stays needs no second taskbar */
    Main.m_SecondaryTrays[0] = &Second;
    Main.m_SecondaryTrayCount = 1;
    g_OwnGone = TRUE;
    ChangeDisplays(&Main);
    CHECK(Main.m_Monitor == NEIGHBOUR);
    CHECK(g_Created == 0 && g_Closed == 1 && Main.m_SecondaryTrayCount == 0);

    /* It comes back: the neighbour gets the second taskbar */
    g_OwnGone = FALSE;
    ChangeDisplays(&Main);
    CHECK(Main.m_Monitor == OWN);
    CHECK(g_Created == 1 && g_Closed == 0);
    Main.m_hWnd = Second.m_hWnd = NULL;
    Main.m_Theme = NULL;
}

int main()
{
    for (UINT Position = ABE_LEFT; Position <= ABE_BOTTOM; ++Position)
    {
        Edge(Position, TRUE);
        Edge(Position, FALSE);
    }
    printf("%u checks, %u failures\n", Checks, Failures);
    fflush(stdout);
    _exit(Failures != 0);
}
