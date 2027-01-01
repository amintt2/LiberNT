/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A taskbar hidden across the edge of two displays moves at the rate of its own display
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "traywndhost.h"

#define OWN ((HMONITOR)0x10)
#define NEIGHBOUR ((HMONITOR)0x20)
#define BAR ((HWND)0x30)
#define THICKNESS 48

struct DISPLAY
{
    RECT Place;
    ULONG Rate;
    BOOL Gone;
    ULONG Waits;
};

static DISPLAY g_Displays[2];
static RECT g_Window;
static LONGLONG g_Now;
static UINT g_Timer;
static ULONG g_Steps, g_Sleeps, g_Open, g_TimedOut, g_EventAt;
static LPTHREAD_START_ROUTINE g_Work;
static LPVOID g_WorkParameter;
static CTrayWindow *g_Main;
static CSecondaryTrayWindow *g_Second;
static void (*g_Event)(void);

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

static DISPLAY *Find(HMONITOR Monitor)
{
    DISPLAY *Display = Monitor == OWN ? &g_Displays[0] : Monitor == NEIGHBOUR ? &g_Displays[1] : NULL;
    return Display != NULL && !Display->Gone ? Display : NULL;
}

static HMONITOR Pick(const RECT &Rect, DWORD Flags)
{
    LONGLONG First = Find(OWN) ? Common(Rect, g_Displays[0].Place) : 0, Second = Common(Rect, g_Displays[1].Place);

    if (First == 0 && Second == 0)
        return Flags == MONITOR_DEFAULTTONULL ? NULL : NEIGHBOUR;
    return First >= Second ? OWN : NEIGHBOUR;
}

MOTION ShellMotion(MOTION_ACTION Action) { return MotionGet(Action, 100, FALSE); }

static BYTE g_Heap[8][256] __attribute__((aligned(16)));
static BOOL g_Used[8];

extern "C" {
HANDLE WINAPI GetProcessHeap(void) { return (HANDLE)1; }

LPVOID WINAPI HeapAlloc(HANDLE, DWORD, SIZE_T Size)
{
    for (UINT i = 0; i < _countof(g_Used); ++i)
    {
        if (!g_Used[i] && Size <= sizeof(g_Heap[i]))
        {
            g_Used[i] = TRUE;
            memset(g_Heap[i], 0, Size);
            return g_Heap[i];
        }
    }
    return NULL;
}

BOOL WINAPI HeapFree(HANDLE, DWORD, LPVOID Memory)
{
    UINT i = (UINT)(((BYTE *)Memory - g_Heap[0]) / sizeof(g_Heap[0]));
    CHECK(i < _countof(g_Used) && g_Used[i]);
    g_Used[i] = FALSE;
    return TRUE;
}

BOOL WINAPI QueryPerformanceCounter(LARGE_INTEGER *Counter) { Counter->QuadPart = g_Now; return TRUE; }
BOOL WINAPI QueryPerformanceFrequency(LARGE_INTEGER *Frequency) { Frequency->QuadPart = 1000000; return TRUE; }
LPWSTR WINAPI lstrcpynW(LPWSTR To, LPCWSTR From, int Count) { for (int i = 0; i < Count && (To[i] = From[i]) != 0; ++i); return To; }
int WINAPI GetSystemMetrics(int) { return 4; }
BOOL WINAPI GetWindowRect(HWND, RECT *Rect) { *Rect = g_Window; return TRUE; }
BOOL WINAPI EqualRect(const RECT *A, const RECT *B) { return memcmp(A, B, sizeof(*A)) == 0; }
BOOL WINAPI OffsetRect(RECT *Rect, int X, int Y) { Rect->left += X; Rect->right += X; Rect->top += Y; Rect->bottom += Y; return TRUE; }
BOOL WINAPI IntersectRect(RECT *, const RECT *, const RECT *) { return FALSE; }
int WINAPI SetWindowRgn(HWND, HRGN, BOOL) { return 1; }
HMONITOR WINAPI MonitorFromWindow(HWND, DWORD Flags) { return Pick(g_Window, Flags); }
HMONITOR WINAPI MonitorFromRect(const RECT *Rect, DWORD Flags) { return Pick(*Rect, Flags); }

BOOL WINAPI GetMonitorInfoW(HMONITOR Monitor, MONITORINFO *Info)
{
    DISPLAY *Display = Find(Monitor);

    if (Display == NULL)
        return FALSE;
    Info->rcMonitor = Info->rcWork = Display->Place;
    if (Info->cbSize == sizeof(MONITORINFOEXW))
    {
        ((MONITORINFOEXW *)Info)->szDevice[0] = (WCHAR)('0' + (Display - g_Displays));
        ((MONITORINFOEXW *)Info)->szDevice[1] = 0;
    }
    return TRUE;
}

BOOL WINAPI SetWindowPos(HWND, HWND, int X, int Y, int Width, int Height, UINT)
{
    if (g_Second != NULL)
    {
        g_Window = MakeRect(X, Y, X + Width, Y + Height);
    }
    else
    {
        g_Window = g_Main->m_TrayRects[g_Main->m_Position];
        OffsetRect(&g_Window, g_Main->m_AutoHideOffset.cx, g_Main->m_AutoHideOffset.cy);
    }
    if (++g_Steps == g_EventAt)
        g_Event();
    return TRUE;
}

UINT_PTR WINAPI SetTimer(HWND, UINT_PTR Id, UINT Elapse, TIMERPROC) { if (Id == TIMER_ID_AUTOHIDE) g_Timer = Elapse; return Id; }
BOOL WINAPI KillTimer(HWND, UINT_PTR Id) { if (Id == TIMER_ID_AUTOHIDE) g_Timer = 0; return TRUE; }

BOOL WINAPI QueueUserWorkItem(LPTHREAD_START_ROUTINE Function, PVOID Parameter, ULONG)
{
    CHECK(g_Work == NULL);
    g_Work = Function;
    g_WorkParameter = Parameter;
    return TRUE;
}

BOOL WINAPI PostMessageW(HWND, UINT Message, WPARAM wParam, LPARAM lParam)
{
    BOOL Handled = TRUE;

    CHECK(Message == TWM_AUTOHIDETICK);
    if (g_Second != NULL)
        g_Second->OnAutoHideTick(Message, wParam, lParam, Handled);
    else
        g_Main->OnAutoHideTick(Message, wParam, lParam, Handled);
    return TRUE;
}

VOID WINAPI Sleep(DWORD Milliseconds) { g_Now += Milliseconds * 1000; ++g_Sleeps; }

NTSTATUS WINAPI D3DKMTOpenAdapterFromGdiDisplayName(D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME *Open)
{
    UINT Index = Open->DeviceName[0] - '0';

    if (Index > 1 || g_Displays[Index].Gone)
        return (NTSTATUS)0xC0000001;
    ++g_Open;
    Open->hAdapter = 7;
    Open->VidPnSourceId = Index;
    return 0;
}

NTSTATUS WINAPI D3DKMTCloseAdapter(const D3DKMT_CLOSEADAPTER *) { --g_Open; return 0; }

NTSTATUS WINAPI D3DKMTWaitForVerticalBlankEvent(const D3DKMT_WAITFORVERTICALBLANKEVENT *Wait)
{
    DISPLAY *Display = &g_Displays[Wait->VidPnSourceId];

    /* A display that has gone lets the wait run out, which is no error code */
    if (Display->Gone)
    {
        g_Now += 10000;
        ++g_TimedOut;
        return WAIT_TIMEOUT;
    }
    g_Now = (g_Now * Display->Rate / 1000000 + 1) * 1000000 / Display->Rate + 1;
    ++Display->Waits;
    return 0;
}
}

static void Run(void)
{
    BOOL Handled = TRUE;

    for (UINT Guard = 0; g_Timer != 0 || g_Work != NULL; ++Guard)
    {
        if (Guard == 1000)
        {
            CHECK(!"the taskbar does not come to rest");
            return;
        }
        if (g_Work != NULL)
        {
            LPTHREAD_START_ROUTINE Work = g_Work;

            g_Work = NULL;
            Work(g_WorkParameter);
            continue;
        }
        g_Now += g_Timer * 1000;
        if (g_Second != NULL)
            g_Second->OnTimer(WM_TIMER, TIMER_ID_AUTOHIDE, 0, Handled);
        else
            g_Main->OnTimer(WM_TIMER, TIMER_ID_AUTOHIDE, 0, Handled);
    }
    CHECK(g_Open == 0);
    for (UINT i = 0; i < _countof(g_Used); ++i)
        CHECK(!g_Used[i]);
}

static void Begin(UINT State, UINT Wait)
{
    if (g_Second != NULL)
        g_Second->BeginHideSlide(State, Wait);
    else
        g_Main->BeginAutoHideSlide(State, Wait);
}

static UINT State(void)
{
    return g_Second != NULL ? g_Second->m_HideState : g_Main->m_AutoHideState;
}

static void Count(ULONG EventAt, void (*Event)(void))
{
    g_Displays[0].Waits = g_Displays[1].Waits = g_Steps = g_Sleeps = g_TimedOut = 0;
    g_EventAt = EventAt;
    g_Event = Event;
}

static void TurnRound(void) { Begin(AUTOHIDE_HIDING, 0); }
static void Unplug(void) { g_Displays[0].Gone = TRUE; }

static void MoveToNeighbour(void)
{
    if (g_Second != NULL)
        g_Second->m_rcMonitor = g_Displays[1].Place;
    else
        g_Main->m_Monitor = NEIGHBOUR;
}

static BOOL Near(ULONG Waits, ULONG Milliseconds, ULONG Rate)
{
    LONG Difference = (LONG)Waits - (LONG)(Milliseconds * Rate / 1000);
    return Difference >= -2 && Difference <= 2;
}

static void Edge(UINT Position, ULONG Rate, ULONG NeighbourRate)
{
    static const RECT Around[] = { { -1920, 0, 0, 1080 }, { 0, -1080, 1920, 0 }, { 1920, 0, 3840, 1080 }, { 0, 1080, 1920, 2160 } };
    static const RECT Bars[] = { { 0, 0, THICKNESS, 1080 }, { 0, 0, 1920, THICKNESS },
                                 { 1920 - THICKNESS, 0, 1920, 1080 }, { 0, 1080 - THICKNESS, 1920, 1080 } };
    ULONG Show = ShellMotion(MotionTaskbarShow).Length;

    g_Displays[0].Place = MakeRect(0, 0, 1920, 1080);
    g_Displays[0].Rate = Rate;
    g_Displays[0].Gone = FALSE;
    g_Displays[1].Place = Around[Position];
    g_Displays[1].Rate = NeighbourRate;
    g_Window = Bars[Position];
    if (g_Second != NULL)
    {
        g_Second->m_hWnd = BAR;
        g_Second->m_bAutoHide = TRUE;
        g_Second->m_Edge = Position;
        g_Second->m_rcMonitor = g_Displays[0].Place;
        g_Second->m_rcPlace = Bars[Position];
        g_Second->m_HideOffset = 0;
    }
    else
    {
        g_Main->m_hWnd = BAR;
        g_Main->m_Monitor = OWN;
        g_Main->m_Position = Position;
        g_Main->m_TraySize.cx = g_Main->m_TraySize.cy = THICKNESS;
        g_Main->m_TrayRects[Position] = Bars[Position];
        ZeroMemory(&g_Main->m_AutoHideOffset, sizeof(g_Main->m_AutoHideOffset));
    }

    Count(0, NULL);
    Begin(AUTOHIDE_HIDING, 0);
    Run();
    CHECK(State() == AUTOHIDE_HIDDEN);
    CHECK(MonitorFromWindow(BAR, MONITOR_DEFAULTTONEAREST) == NEIGHBOUR);

    Count(0, NULL);
    Begin(AUTOHIDE_SHOWING, AUTOHIDE_DELAY_SHOW);
    Run();
    CHECK(State() == AUTOHIDE_SHOWN && EqualRect(&g_Window, &Bars[Position]));
    CHECK(g_Displays[1].Waits == 0 && Near(g_Displays[0].Waits, Show, Rate));

    /* It turns round while most of it is still on the neighbour */
    Count(0, NULL);
    Begin(AUTOHIDE_HIDING, 0);
    Run();
    Count(2, TurnRound);
    Begin(AUTOHIDE_SHOWING, 0);
    Run();
    CHECK(State() == AUTOHIDE_HIDDEN);
    CHECK(g_Displays[1].Waits == 0 && g_Displays[0].Waits != 0);

    /* It is given to the other display while it moves */
    Count(3, MoveToNeighbour);
    Begin(AUTOHIDE_SHOWING, 0);
    Run();
    CHECK(State() == AUTOHIDE_SHOWN);
    CHECK(g_Displays[0].Waits <= 3 && g_Displays[1].Waits != 0);
    if (g_Second != NULL)
        g_Second->m_rcMonitor = g_Displays[0].Place;
    else
        g_Main->m_Monitor = OWN;

    /* Its display goes while it moves, and then it starts without one */
    Count(3, Unplug);
    Begin(AUTOHIDE_HIDING, 0);
    Run();
    CHECK(State() == AUTOHIDE_HIDDEN);
    CHECK(g_Displays[1].Waits == 0 && g_TimedOut <= 1 && g_Steps > 3);
    Count(0, NULL);
    Begin(AUTOHIDE_SHOWING, 0);
    Run();
    CHECK(State() == AUTOHIDE_SHOWN);
    CHECK(g_Displays[0].Waits == 0 && g_Displays[1].Waits == 0 && g_Steps > 3);
}

int main()
{
    CComObject<CTrayWindow> Main;
    CComObject<CSecondaryTrayWindow> Second;

    g_Main = &Main;
    g_TaskbarSettings.sr.AutoHide = TRUE;
    for (UINT Position = ABE_LEFT; Position <= ABE_BOTTOM; ++Position)
    {
        g_Second = NULL;
        Edge(Position, 144, 60);
        Edge(Position, 60, 144);
        g_Second = &Second;
        Edge(Position, 144, 60);
        Edge(Position, 60, 144);
    }
    Main.m_hWnd = Second.m_hWnd = NULL;
    printf("%u checks, %u failures\n", Checks, Failures);
    fflush(stdout);
    _exit(Failures != 0);
}
