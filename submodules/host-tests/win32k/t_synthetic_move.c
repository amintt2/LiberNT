/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Which program a mouse move beside the cursor may reach
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <win32k.h>
#include <hostcheck.h>

static WND Top, Child, Captured, SinkA, SinkB;
static PWND Capture;
static HWND SinkHit;
static PPROCESSINFO Delegate;
static struct { HWND Window, Source; BOOLEAN Held; } gMouseSink;

BOOL FASTCALL UserIsEnteredExclusive(VOID) { return TRUE; }
HWND FASTCALL IntGetCaptureWindow(VOID) { return (HWND)Capture; }
PWND FASTCALL ValidateHwndNoErr(HWND hWnd) { return (PWND)hWnd; }
BOOLEAN DelegateStaysIn(PWND Window, PPROCESSINFO ppi) { return !Delegate || Delegate == ppi; }
static HWND PointerFindSink(PWND TopLevel, PWND Window, POINT Pt, PWND *Source, FLOATL *Transform)
{
    *Source = Window;
    return SinkHit;
}
static VOID PointerTransformToScreen(FLOATL *Matrix, PWND Window) { }

#include "pointer_mouse.inc"

int
main(VOID)
{
    static THREADINFO ThreadA, ThreadB;
    static USER_MESSAGE_QUEUE Queue;
    PPROCESSINFO A = (PPROCESSINFO)0x1000, B = (PPROCESSINFO)0x2000;
    POINT Pt = { 1, 1 };

    ThreadA.ppi = A;
    ThreadB.ppi = B;
    ThreadA.MessageQueue = ThreadB.MessageQueue = &Queue;
    Top.head.pti = &ThreadA;
    SinkA.head.pti = &ThreadA;
    Child.head.pti = &ThreadB;
    Captured.head.pti = &ThreadB;
    SinkB.head.pti = &ThreadB;

    /* The window under the cursor, here a child of another program */
    HOST_CHECK(PointerMouseGoesTo(A, &Top, &Top, Pt));
    HOST_CHECK(!PointerMouseGoesTo(B, &Top, &Top, Pt));
    HOST_CHECK(PointerMouseGoesTo(B, &Top, &Child, Pt));
    HOST_CHECK(!PointerMouseGoesTo(A, &Top, &Child, Pt));
    HOST_CHECK(!PointerMouseGoesTo(A, NULL, NULL, Pt));

    /* A holds a sink during a drag and the cursor rests over B's child */
    gMouseSink.Window = (HWND)&SinkA;
    gMouseSink.Held = TRUE;
    HOST_CHECK(!PointerMouseGoesTo(B, &Top, &Child, Pt));
    HOST_CHECK(PointerMouseGoesTo(A, &Top, &Child, Pt));
    HOST_CHECK(gMouseSink.Window == (HWND)&SinkA && gMouseSink.Held);

    /* The sink under the cursor, with nothing held */
    gMouseSink.Held = FALSE;
    SinkHit = (HWND)&SinkB;
    HOST_CHECK(PointerMouseGoesTo(B, &Top, &Top, Pt));
    HOST_CHECK(!PointerMouseGoesTo(A, &Top, &Top, Pt));

    /* The capture goes before a held sink */
    gMouseSink.Held = TRUE;
    Capture = &Captured;
    HOST_CHECK(PointerMouseGoesTo(B, NULL, &Captured, Pt));
    HOST_CHECK(!PointerMouseGoesTo(A, NULL, &Captured, Pt));

    /* The window hands its input to another program */
    Delegate = A;
    HOST_CHECK(!PointerMouseGoesTo(B, NULL, &Captured, Pt));
    return HOST_CHECK_DONE();
}
