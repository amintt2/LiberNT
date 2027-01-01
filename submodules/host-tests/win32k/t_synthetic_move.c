/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Which program a mouse move beside the cursor may reach
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <win32k.h>
#include <hostcheck.h>

#define POINTER_MOUSE_BUTTONS (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON | MK_XBUTTON1 | MK_XBUTTON2)

static WND Top, Child, Captured, SinkA, SinkB;
static PWND Capture;
static HWND SinkHit;
static int Lookups, Left, Posted, Regions;
static THREADINFO ThreadA, ThreadB;
static SYSTEM_CURSORINFO Cursor;
static struct { HWND Window, Source; BOOLEAN Held, Promoted; FLOATL Transform[16]; } gMouseSink;
INPUT_MESSAGE_SOURCE gMouseInputSource;

BOOL FASTCALL UserIsEnteredExclusive(VOID) { return TRUE; }
PVOID NTAPI PsGetCurrentThreadWin32Thread(VOID) { return &ThreadA; }
HWND FASTCALL IntGetCaptureWindow(VOID) { return (HWND)Capture; }
PWND FASTCALL ValidateHwndNoErr(HWND hWnd) { return (PWND)hWnd; }
PSYSTEM_CURSORINFO IntGetSysCursorInfo(VOID) { return &Cursor; }
BOOLEAN IntDCompositionHasInputRegions(VOID) { return Regions; }
/* The target is taken away after the first look */
static HWND PointerFindSink(PWND TopLevel, PWND Window, POINT Pt, PWND *Source, FLOATL *Transform)
{
    *Source = NULL;
    return Lookups++ ? NULL : SinkHit;
}
static VOID PointerTransformToScreen(FLOATL *Matrix, PWND Window) { }
static VOID PointerMouseButton(const MSG *Msg, WORD *Button, BOOLEAN *Down) { *Button = 0; *Down = FALSE; }
static VOID PointerLeaveSink(VOID) { Left++; gMouseSink.Window = NULL; }
static VOID PointerPostMouseFrame(PWND Sink, const MSG *Msg, WORD Buttons, WORD Button, BOOLEAN Down, LONG_PTR Extra) { Posted++; }
static VOID PointerPostSinkMouse(PWND Sink, UINT Message, WPARAM wParam, POINT Pt, LONG Time, LONG_PTR Extra,
                                 const INPUT_MESSAGE_SOURCE *Source) { Posted++; }

#include "pointer_mouse.inc"

static POINTER_SINK_RESULT Move(PPROCESSINFO ppi, PWND Window)
{
    MSG Msg = { 0 };

    Msg.message = WM_MOUSEMOVE;
    Lookups = Left = Posted = 0;
    return co_PointerMouseToSink(&Top, Window, &Msg, 0, ppi);
}

int
main(VOID)
{
    static USER_MESSAGE_QUEUE Queue;
    static PROCESSINFO ProcessA, ProcessB;
    PPROCESSINFO A = &ProcessA, B = &ProcessB;

    ThreadA.ppi = A;
    ThreadB.ppi = B;
    ThreadA.MessageQueue = ThreadB.MessageQueue = &Queue;
    Top.head.pti = &ThreadA;
    SinkA.head.pti = &ThreadA;
    Child.head.pti = &ThreadB;
    Captured.head.pti = &ThreadB;
    SinkB.head.pti = &ThreadB;

    /* No composition input: the window decides */
    HOST_CHECK(Move(B, &Child) == PointerSinkNone);
    HOST_CHECK(Move(A, &Child) == PointerSinkSuppressed);
    HOST_CHECK(Move(A, NULL) == PointerSinkSuppressed);
    HOST_CHECK(Move(NULL, &Child) == PointerSinkNone);

    /* A sink of A above B's child is looked up once and gets what the check saw */
    Regions = 1;
    SinkHit = (HWND)&SinkA;
    HOST_CHECK(Move(A, &Child) == PointerSinkTaken);
    HOST_CHECK(Lookups == 1 && Posted == 1);

    /* A holds the sink during a drag: a move for B leaves it alone */
    gMouseSink.Held = TRUE;
    HOST_CHECK(Move(B, &Child) == PointerSinkSuppressed);
    HOST_CHECK(!Left && !Posted && gMouseSink.Window == (HWND)&SinkA && gMouseSink.Held);
    HOST_CHECK(Move(A, &Child) == PointerSinkTaken);
    HOST_CHECK(Posted == 1);

    /* Nothing held: a mismatch does not leave the sink either */
    gMouseSink.Held = FALSE;
    SinkHit = (HWND)&SinkB;
    HOST_CHECK(Move(A, &Top) == PointerSinkSuppressed);
    HOST_CHECK(!Left && !Posted && gMouseSink.Window == (HWND)&SinkA);

    /* The capture goes before the sink */
    Capture = &Captured;
    HOST_CHECK(Move(A, &Captured) == PointerSinkSuppressed);
    HOST_CHECK(!Left && !Lookups);
    HOST_CHECK(Move(B, &Captured) == PointerSinkNone);
    HOST_CHECK(Left == 1 && !Posted);
    return HOST_CHECK_DONE();
}
