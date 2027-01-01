/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A window animation moves on every refresh of the display, whatever the clock tick is
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <ntifs.h>
static ULONGLONG PreciseTime;
#undef KeQueryInterruptTime
#define KeQueryInterruptTime() (PreciseTime / 156250 * 156250)
#include "display_change.h"
#include <motion.h>

#define SECOND 10000000LL
#define START  (SECOND * 5)
#define LENGTH MotionWindowOpenLength
#define DISTANCE 3000

static union { DWM_FRAME_HEADER Header; UCHAR Space[DWM_FRAME_BYTES]; } Frame;
static SERVERINFO ServerInfo;
static SYSTEM_CURSORINFO Cursor;
static ULONG_PTR Request, Driven;
static PMONITOR Monitors;
static MONITOR Pair[2];
static PDEVOBJ Further;

PSERVERINFO gpsi = &ServerInfo;
SPIVALUES gspv;
PUSER_MESSAGE_QUEUE gpqForeground;
ATOM AtomDwmTransition = 1, AtomDwmTransitionFromLT = 2, AtomDwmTransitionFromRB = 3, AtomDwmTransitionCurve = 4,
     AtomDwmTransitionProgress = 5;
ATOM AtomDwmAnimationScale, AtomDwmBackdropColor, AtomDwmBackdropColorization, AtomDwmBackdropGlass,
     AtomDwmBackdropNcExtend, AtomDwmBackdropNcExtendBottom, AtomDwmBackdropNcExtendLeft, AtomDwmBackdropNcExtendRight,
     AtomDwmBackdropOpacity, AtomDwmBackdropRegion, AtomDwmBackgroundEffect, AtomDwmBorderColor, AtomDwmCaptionClose,
     AtomDwmCaptionColor, AtomDwmCaptionMaximize, AtomDwmCaptionMinimize, AtomDwmCaptionRow, AtomDwmCaptionState,
     AtomDwmCloseTransition, AtomDwmCloseTransitionCurve, AtomDwmCloseTransitionProgress, AtomDwmCompositionHold,
     AtomDwmContentBackdrop, AtomDwmCornerPreference, AtomDwmCornerRadius, AtomDwmDarkMode, AtomDwmDirectPresent,
     AtomDwmFrameAlpha, AtomDwmGlassClip, AtomDwmMicaEffect, AtomDwmNcRenderingPolicy, AtomDwmNcRtlLayout, AtomDwmNonClientOptions,
     AtomDwmOpaqueFramePaint, AtomDwmOpenTransition, AtomDwmOpenTransitionCurve, AtomDwmResizeOnlyFrame,
     AtomDwmSheetOfGlass, AtomDwmShellHold, AtomDwmSystemBackdropType, AtomDwmTextColor, AtomDwmThemedFrame,
     AtomDwmUxthemeBackdropType, AtomDwmWallpaperDim;

BOOL FASTCALL IntCompositionGetLayered(PWND pWnd, BYTE *pAlpha, COLORREF *pKey, DWORD *pFlags) { return FALSE; }
ULONG IntDCompositionQueryWindowTargets(PWND Wnd) { return 0; }
UINT FASTCALL IntGetWindowSnapEdge(PWND Wnd) { return HTNOWHERE; }
BOOL FASTCALL IntIsWindowCloaked(PWND pWnd) { return FALSE; }
void FASTCALL NC_GetInsideRect(PWND Wnd, RECT *rect) { *rect = Wnd->rcClient; }
PCURICON_OBJECT FASTCALL NC_IconForWindow(PWND Wnd) { return NULL; }
LONG NTAPI UserGetSystemMetrics(ULONG Index) { return 0; }
LONG NTAPI UserGetWindowViewMetric(PWND Wnd, ULONG Index) { return 0; }
BOOL UserHasWindowEdge(DWORD Style, DWORD ExStyle) { return FALSE; }
VOID UserGetWindowBorders(PWND Wnd, DWORD Style, DWORD ExStyle, SIZE *Size, BOOL Client) { Size->cx = Size->cy = 0; }
PMONITOR NTAPI UserGetPrimaryMonitor(VOID) { return Monitors ? &Pair[0] : NULL; }
PMONITOR NTAPI UserGetNextMonitor(PMONITOR Monitor) { return Monitor ? Monitor->pMonitorNext : Monitors; }
PMONITOR NTAPI UserMonitorFromRect(PRECTL Rect, DWORD Flags) { return NULL; }
PWND FASTCALL UserGetDesktopWindow(VOID) { return &Desktop; }
PWND FASTCALL UserGetInputDesktopWindow(VOID) { return &Desktop; }
PSYSTEM_CURSORINFO IntGetSysCursorInfo(VOID) { return &Cursor; }
BOOLEAN IntDCompositionHasPending(VOID) { return FALSE; }
PSIZEL FASTCALL PDEVOBJ_sizl(PPDEVOBJ ppdev, PSIZEL psizl) { psizl->cx = 1920; psizl->cy = 1080; return psizl; }

LARGE_INTEGER NTAPI KeQueryPerformanceCounter(PLARGE_INTEGER Frequency)
{
    LARGE_INTEGER Counter;

    if (Frequency != NULL)
        Frequency->QuadPart = SECOND;
    Counter.QuadPart = PreciseTime;
    return Counter;
}

HANDLE FASTCALL UserGetProp(PWND Wnd, ATOM Atom, BOOLEAN SystemProp)
{
    if (Wnd != &Window)
        return NULL;
    if (Atom == AtomDwmTransition)
        return (HANDLE)Request;
    if (Atom == AtomDwmTransitionProgress)
        return (HANDLE)Driven;
    if (Atom == AtomDwmTransitionCurve)
        return (HANDLE)(ULONG_PTR)DWM_TRANSITION_CURVE(MotionCurveX1, MotionCurveY1, MotionCurveX2, MotionCurveY2);
    if (Atom == AtomDwmTransitionFromLT && Request >> 24 == 1)
        return (HANDLE)(ULONG_PTR)DWM_TRANSITION_POINT(Window.rcWindow.left, Window.rcWindow.top + DISTANCE);
    if (Atom == AtomDwmTransitionFromRB && Request >> 24 == 1)
        return (HANDLE)(ULONG_PTR)DWM_TRANSITION_POINT(Window.rcWindow.right, Window.rcWindow.bottom + DISTANCE);
    return NULL;
}

static LONG Pull(ULONG *Alpha)
{
    PDWM_WIN Shown = (PDWM_WIN)(Frame.Space + DWM_WINARRAY_BASE);

    RtlZeroMemory(&Frame.Header, sizeof(Frame.Header));
    Frame.Header.Magic = DWM_FRAME_MAGIC;
    Frame.Header.BufBytes = sizeof(Frame);
    HOST_CHECK(IntCompositionDwmGetFrame(&Frame) == STATUS_SUCCESS);
    if (Frame.Header.Count != 1)
        HostFail("the window is not in the frame");
    *Alpha = Shown->Alpha;
    return Shown->y - Window.rcWindow.top;
}

static VOID Begin(ULONG Rate)
{
    PWND_REDIRECT Redirect = Open(FALSE);

    Fill(Redirect->psurfFront, 0x112233);
    Redirect->FrontValid = TRUE;
    g_DwmProcess = PsGetCurrentProcess();
    g_CompositionDamaged = TRUE;
    Desktop.spwndChild = &Window;
    gspv.animationinfo.iMinAnimate = TRUE;
    gspv.dwUserPrefMask = UPM_CLIENTAREAANIMATION;
    Display.gdiinfo.ulVRefresh = Rate;
    PreciseTime = START;
    Request = DWM_TRANSITION_PACK(1, 0, 255, LENGTH);
}

static VOID OnEveryRefresh(ULONG Reported, ULONG Rate)
{
    LONG Last = DISTANCE, Offset;
    ULONG Index, Alpha, LastAlpha = 0, Steps = 0, Frames = Rate * LENGTH / 1000;

    Begin(Reported);
    for (Index = 0; Index < Frames - 1; Index++)
    {
        Offset = Pull(&Alpha);
        HOST_CHECK(Frame.Header.Rates[DwmRateOutput(&Frame.Header, Window.rcWindow.left, Window.rcWindow.top,
                                                    Window.rcWindow.right, Window.rcWindow.bottom, FALSE)].Rate == Rate);
        HOST_CHECK_MSG(Offset < Last || (Offset == Last && Offset <= 3), "%u Hz: frame %u stays at %d", Rate, Index, Offset);
        HOST_CHECK_MSG(Alpha >= LastAlpha, "%u Hz: frame %u fades back", Rate, Index);
        Steps += Offset != Last;
        Last = Offset;
        LastAlpha = Alpha;
        PreciseTime += SECOND / Rate;
    }
    HOST_CHECK_MSG(Steps >= Frames - 1 - Frames / 8, "%u Hz: %u positions in %u frames", Rate, Steps, Frames);
    PreciseTime = START + LENGTH * SECOND / 1000;
    HOST_CHECK(Pull(&Alpha) == 0);
    HOST_CHECK(Alpha == 255);
}

static VOID TurnsBack(ULONG Rate)
{
    ULONG Alpha, Before, Step;
    LONG Offset;

    Begin(Rate);
    Pull(&Alpha);
    PreciseTime += 30 * SECOND / 1000;
    Offset = Pull(&Before);
    HOST_CHECK(Offset > 0 && Before > 0 && Before < 255);
    Step = MotionPosition(1000 * 255, Rate * LENGTH * Before);
    Request = DWM_TRANSITION_PACK(2, 255, 0, LENGTH);
    Pull(&Alpha);
    HOST_CHECK_MSG(Alpha <= Before, "%u Hz: turning back shows %u after %u", Rate, Alpha, Before);
    HOST_CHECK_MSG(Alpha + 2 >= Before - Before * Step / MotionOne, "%u Hz: turning back jumps from %u to %u", Rate, Before, Alpha);
}

static LONG Shown(REDIRECT_ENTRY *Entry, RECTL *Bounds)
{
    RECTL Damage;

    HOST_CHECK(IntCompositionEvaluateAnimation(Entry, PreciseTime, Bounds, &Damage));
    return Bounds->bottom - Bounds->top;
}

static VOID MovesOnFromWhereItIs(VOID)
{
    static const RECTL Button = {900, 1040, 940, 1080}, Left = {0, 0, 960, 1040}, Right = {960, 0, 1920, 1040};
    REDIRECT_ENTRY *Entry;
    RECTL Before, After;
    LONG Height, Back;

    Begin(60);
    Entry = IntCompositionFind(&Window);
    IntCompositionStartAnimation(Entry, &Left, &Button, DWM_ANIM_MINIMIZE);
    PreciseTime += 20 * SECOND / 1000;
    Height = Shown(Entry, &Before);
    HOST_CHECK(Height > 100 && Height < 1000);
    IntCompositionStartAnimation(Entry, &Left, &Button, DWM_ANIM_RESTORE);
    Back = Shown(Entry, &After);
    HOST_CHECK_MSG(abs(Back - Height) <= 2, "restore jumps from %d to %d", Height, Back);
    PreciseTime += 20 * SECOND / 1000;
    Height = Shown(Entry, &Before);
    HOST_CHECK(Height > Back);
    IntCompositionStartAnimation(Entry, &Left, &Button, DWM_ANIM_MINIMIZE);
    Back = Shown(Entry, &After);
    HOST_CHECK_MSG(abs(Back - Height) <= 2, "minimize jumps from %d to %d", Height, Back);
    IntCompositionCancelAnimation(Entry);

    IntCompositionStartAnimation(Entry, &Left, &Right, DWM_ANIM_MOVE);
    PreciseTime += 20 * SECOND / 1000;
    Shown(Entry, &Before);
    HOST_CHECK(Before.left > 0 && Before.left < 960);
    IntCompositionStartAnimation(Entry, &Right, &Left, DWM_ANIM_MOVE);
    Shown(Entry, &After);
    HOST_CHECK_MSG(After.left == Before.left && After.right == Before.right, "a move jumps from %d to %d", Before.left, After.left);
    PreciseTime += MotionWindowMoveLength * SECOND / 1000;
    HOST_CHECK(!IntCompositionEvaluateAnimation(Entry, PreciseTime, &After, &Before));
}

static VOID StaysInPlaceWhenReduced(VOID)
{
    static const RECTL Button = {900, 1040, 940, 1080}, Left = {0, 0, 960, 1040};
    REDIRECT_ENTRY *Entry;
    ULONG Alpha, Index, LastAlpha = 0;

    Begin(60);
    gspv.dwUserPrefMask = 0;
    for (Index = 0; Index < 5; Index++)
    {
        HOST_CHECK(Pull(&Alpha) == 0);
        HOST_CHECK(Alpha >= LastAlpha);
        HOST_CHECK(Index != 0 || Alpha < 255);
        LastAlpha = Alpha;
        PreciseTime += SECOND / 60;
    }
    PreciseTime = START + 80 * SECOND / 1000;
    Pull(&Alpha);
    HOST_CHECK_MSG(Alpha == 255, "the short fade is at %u after 80 ms", Alpha);

    Request = DWM_TRANSITION_PACK(2, 255, 0, LENGTH);
    Pull(&Alpha);
    HOST_CHECK_MSG(Alpha == 0, "a closing window still shows %u", Alpha);

    Entry = IntCompositionFind(&Window);
    IntCompositionStartAnimation(Entry, &Left, &Button, DWM_ANIM_MINIMIZE);
    HOST_CHECK(Entry->AnimFlags == 0);
    gspv.dwUserPrefMask = UPM_CLIENTAREAANIMATION;
    IntCompositionStartAnimation(Entry, &Left, &Button, DWM_ANIM_MINIMIZE);
    HOST_CHECK(Entry->AnimFlags == DWM_ANIM_MINIMIZE);
    gspv.dwUserPrefMask = 0;
    HOST_CHECK(!IntCompositionEvaluateAnimation(Entry, PreciseTime, &Window.rcClient, &Window.rcClient));
}

static VOID StopsWhenSwitchedOff(VOID)
{
    ULONG Alpha;
    LONG Offset;

    Begin(60);
    Pull(&Alpha);
    PreciseTime += 20 * SECOND / 1000;
    Offset = Pull(&Alpha);
    HOST_CHECK(Offset > 0 && Alpha > 0 && Alpha < 255);
    PreciseTime += SECOND / 1000;
    gspv.dwUserPrefMask = 0;
    HOST_CHECK_MSG(Pull(&Alpha) == 0, "a slide goes on after the switch");
    HOST_CHECK(Alpha == 255);
    HOST_CHECK(Frame.Header.ReducedMotion == 1 && Frame.Header.Dirty == 1);
    HOST_CHECK(Frame.Header.DmgT <= Window.rcWindow.top && Frame.Header.DmgB >= Window.rcWindow.bottom + Offset);

    Begin(60);
    PreciseTime += SECOND;
    Pull(&Alpha);
    PreciseTime += SECOND;
    HOST_CHECK(Pull(&Alpha) == 0 && Alpha == 255);
    Request = DWM_TRANSITION_PACK(2, 255, 0, LENGTH);
    Pull(&Alpha);
    PreciseTime += 20 * SECOND / 1000;
    Pull(&Alpha);
    HOST_CHECK(Alpha > 0 && Alpha < 255);
    gspv.dwUserPrefMask = 0;
    Pull(&Alpha);
    HOST_CHECK_MSG(Alpha == 0, "a closing panel still shows %u after the switch", Alpha);
}

/* DWM_PROP_TRANSITION_PROGRESS holds an animation at one place for longer than it would take */
static VOID MovesOnFromWhereItIsHeld(VOID)
{
    static const RECTL Button = {900, 1040, 940, 1080}, Left = {0, 0, 960, 1040}, Right = {960, 0, 1920, 1040};
    REDIRECT_ENTRY *Entry;
    RECTL Before, After;
    ULONG AlphaBefore, Alpha;
    LONG Offset, Height;

    Begin(60);
    Entry = IntCompositionFind(&Window);
    Driven = 1 + 200;
    IntCompositionStartAnimation(Entry, &Left, &Right, DWM_ANIM_MOVE);
    PreciseTime += SECOND;
    Shown(Entry, &Before);
    HOST_CHECK(Before.left > 0 && Before.left < 960);
    IntCompositionStartAnimation(Entry, &Right, &Left, DWM_ANIM_MOVE);
    Driven = 0;
    Shown(Entry, &After);
    HOST_CHECK_MSG(After.left == Before.left, "a held move jumps from %d to %d", Before.left, After.left);
    IntCompositionCancelAnimation(Entry);

    Driven = 1 + 200;
    IntCompositionStartAnimation(Entry, &Left, &Button, DWM_ANIM_MINIMIZE);
    PreciseTime += SECOND;
    Height = Shown(Entry, &Before);
    IntCompositionStartAnimation(Entry, &Left, &Button, DWM_ANIM_RESTORE);
    Driven = 0;
    HOST_CHECK_MSG(abs(Shown(Entry, &After) - Height) <= 2, "a held minimize jumps from %d", Height);
    IntCompositionCancelAnimation(Entry);

    Begin(60);
    Driven = 1 + 200;
    Pull(&Alpha);
    PreciseTime += SECOND;
    Offset = Pull(&AlphaBefore);
    HOST_CHECK(Offset > 0 && AlphaBefore > 0 && AlphaBefore < 255);
    Request = DWM_TRANSITION_PACK(2, 255, 0, LENGTH);
    Driven = 1;
    HOST_CHECK_MSG(abs(Pull(&Alpha) - Offset) <= 1, "a held slide jumps from %d", Offset);
    HOST_CHECK_MSG(Alpha == AlphaBefore, "a held fade jumps from %u to %u", AlphaBefore, Alpha);
    Driven = 0;
}

static VOID OnItsOwnMonitor(ULONG Primary, ULONG Second, BOOL OnSecond)
{
    ULONG Rate = OnSecond ? Second : Primary, Alpha;
    LONG Alone, Width = 1920;

    Begin(Rate);
    Alone = Pull(&Alpha);

    Begin(Primary);
    Further.gdiinfo.ulVRefresh = Second;
    RtlZeroMemory(Pair, sizeof(Pair));
    Pair[0].hDev = (HDEV)&Display;
    Pair[1].hDev = (HDEV)&Further;
    /* The list has the further monitor first */
    Pair[1].pMonitorNext = &Pair[0];
    RECTL_vSetRect((PRECTL)&Pair[0].rcMonitor, OnSecond ? -Width : 0, 0, OnSecond ? 0 : Width, 1080);
    RECTL_vSetRect((PRECTL)&Pair[1].rcMonitor, OnSecond ? 0 : Width, 0, OnSecond ? Width : 2 * Width, 1080);
    Monitors = &Pair[1];
    HOST_CHECK_MSG(Pull(&Alpha) == Alone, "%u and %u Hz: the first step is not one of %u Hz", Primary, Second, Rate);
    HOST_CHECK(Frame.Header.RateCount == 2);
    HOST_CHECK(Frame.Header.Rates[0].Rate == Primary && Frame.Header.Rates[1].Rate == Second);
    HOST_CHECK(DwmRateOutput(&Frame.Header, 10, 10, 20, 20, TRUE) == OnSecond);
    HOST_CHECK(Frame.Header.Rates[DwmRateOutput(&Frame.Header, -Width, 0, 2 * Width, 1080, TRUE)].Rate == max(Primary, Second));
    HOST_CHECK(DwmRateOutput(&Frame.Header, 0, 5000, 10, 5010, TRUE) == 0);
    Monitors = NULL;
}

int main(void)
{
    static const ULONG Rates[] = {60, 75, 120, 144, 165, 180, 240};
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Rates); Index++)
    {
        OnEveryRefresh(Rates[Index], Rates[Index]);
        TurnsBack(Rates[Index]);
    }
    MovesOnFromWhereItIs();
    StaysInPlaceWhenReduced();
    StopsWhenSwitchedOff();
    MovesOnFromWhereItIsHeld();
    OnItsOwnMonitor(60, 144, TRUE);
    OnItsOwnMonitor(60, 144, FALSE);
    OnItsOwnMonitor(144, 60, TRUE);
    OnItsOwnMonitor(144, 60, FALSE);
    OnEveryRefresh(0, 60);
    OnEveryRefresh(1, 60);
    OnEveryRefresh(1000, 500);
    return HOST_CHECK_DONE();
}
