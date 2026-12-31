/*
 * COPYRIGHT:        See COPYING in the top level directory
 * PROJECT:          ReactOS Win32k subsystem
 * PURPOSE:          Window snap preview animation
 * FILE:             win32ss/user/ntuser/wndsnap.c
 * PROGRAMER:
 */

#include <win32k.h>
#include <libernt/winsnap.h>

DBG_DEFAULT_CHANNEL(UserWinpos);

/*
 * The snap preview is an ordinary layered popup. The compositor owns its
 * pixels, its translucency and its grow animation, so nothing here draws on
 * the screen, saves what is underneath, or has to repaint on a timer. It is
 * created on the dragging thread, from a server-side class, so showing it
 * never calls back to user mode.
 */
#define SNAP_PREVIEW_ALPHA        110
#define SNAP_PREVIEW_BORDER_WIDTH 2
#define SNAP_PREVIEW_ORIGIN_HALF  10
#define SNAP_PREVIEW_FILL         RGB(176, 214, 244)
#define SNAP_PREVIEW_BORDER       RGB(94, 150, 214)

#define SNAP_BORDER_BITS   7
#define SNAP_BORDER_MASK   0x7F
#define SNAP_BORDERS_KNOWN 0x80000000u

static struct
{
    HWND hwnd;      /* Preview popup, kept hidden between snap zones */
    UINT Edge;      /* Armed edge, HTNOWHERE when nothing is armed */
    RECT rcTarget;  /* Where the window lands if the button is released */
} gSnapPreview = { NULL, HTNOWHERE, { 0, 0, 0, 0 } };

static PWND
IntSnapPreviewWindow(VOID)
{
    PWND pwnd;

    if (gSnapPreview.hwnd == NULL)
        return NULL;

    pwnd = UserGetWindowObject(gSnapPreview.hwnd);
    if (pwnd == NULL || pwnd->head.pti != PsGetCurrentThreadWin32Thread())
    {
        gSnapPreview.hwnd = NULL;
        return NULL;
    }
    return pwnd;
}

static VOID
IntSnapPreviewPaint(PWND pwnd)
{
    LONG cx = pwnd->rcWindow.right - pwnd->rcWindow.left;
    LONG cy = pwnd->rcWindow.bottom - pwnd->rcWindow.top;
    LONG bw = min(SNAP_PREVIEW_BORDER_WIDTH, cx / 2);
    LONG bh = min(SNAP_PREVIEW_BORDER_WIDTH, cy / 2);
    HBRUSH hbrFill, hbrBorder, hbrOld;
    HDC hdc;

    hdc = UserGetWindowDC(pwnd);
    if (hdc == NULL)
        return;

    hbrFill = IntGdiCreateSolidBrush(SNAP_PREVIEW_FILL);
    hbrBorder = IntGdiCreateSolidBrush(SNAP_PREVIEW_BORDER);
    if (hbrFill && hbrBorder)
    {
        hbrOld = NtGdiSelectBrush(hdc, hbrFill);
        NtGdiPatBlt(hdc, 0, 0, cx, cy, PATCOPY);

        NtGdiSelectBrush(hdc, hbrBorder);
        NtGdiPatBlt(hdc, 0, 0, cx, bh, PATCOPY);
        NtGdiPatBlt(hdc, 0, cy - bh, cx, bh, PATCOPY);
        NtGdiPatBlt(hdc, 0, bh, bw, cy - 2 * bh, PATCOPY);
        NtGdiPatBlt(hdc, cx - bw, bh, bw, cy - 2 * bh, PATCOPY);
        NtGdiSelectBrush(hdc, hbrOld);
    }

    if (hbrFill)
        GreDeleteObject(hbrFill);
    if (hbrBorder)
        GreDeleteObject(hbrBorder);

    UserReleaseDC(pwnd, hdc, FALSE);
}

static PWND
co_IntSnapPreviewCreate(PWND pwndDrag, const RECT *prc)
{
    UNICODE_STRING ClassName;
    LARGE_STRING WindowName;
    CREATESTRUCTW Cs;
    PWND pwnd;

    /* Do not borrow the built-in Message class here. Its shared-heap base can
     * still be referenced by message-only infrastructure, and asking the class
     * manager to migrate that live base to a desktop heap is invalid. The
     * private class uses the same server-side procedure without sharing its
     * lifetime. */
    RtlInitUnicodeString(&ClassName, SNAP_PREVIEW_CLASS_NAME);

    RtlZeroMemory(&WindowName, sizeof(WindowName));
    RtlZeroMemory(&Cs, sizeof(Cs));
    Cs.x = prc->left;
    Cs.y = prc->top;
    Cs.cx = prc->right - prc->left;
    Cs.cy = prc->bottom - prc->top;
    Cs.style = WS_POPUP;
    Cs.dwExStyle = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    if (pwndDrag->ExStyle & WS_EX_TOPMOST)
        Cs.dwExStyle |= WS_EX_TOPMOST;
    Cs.hInstance = hModClient; /* Server side winproc */
    Cs.lpszName = (LPCWSTR)&WindowName;
    Cs.lpszClass = (LPCWSTR)&ClassName;

    pwnd = co_UserCreateWindowEx(&Cs, &ClassName, &WindowName, NULL, WINVER, NULL);
    if (pwnd == NULL)
    {
        ERR("Could not create the snap preview window\n");
        return NULL;
    }

    IntSetLayeredWindowAttributes(pwnd, 0, SNAP_PREVIEW_ALPHA, LWA_ALPHA);
    gSnapPreview.hwnd = UserHMGetHandle(pwnd);
    return pwnd;
}

/* --- Public interface --- */

UINT FASTCALL
IntSnapPreviewEdge(VOID)
{
    return gSnapPreview.Edge;
}

/*
 * Arm Edge and show where the window will land. Nothing happens when the
 * same edge and target are already armed, which is the case for nearly
 * every mouse message while the pointer slides along a screen edge.
 */
VOID FASTCALL
co_IntSnapPreviewShow(PWND pwndDrag, UINT Edge, const RECT *prcTarget, POINT ptCursor)
{
    USER_REFERENCE_ENTRY Ref;
    RECTL rcFrom;
    PWND pwnd;

    if (gSnapPreview.Edge == Edge &&
        RtlEqualMemory(&gSnapPreview.rcTarget, prcTarget, sizeof(*prcTarget)))
    {
        return;
    }

    gSnapPreview.Edge = Edge;
    gSnapPreview.rcTarget = *prcTarget;

    /* Without a compositor the edge stays armed but there is no surface that
     * could show a translucent preview without fighting the window below. */
    if (!IntCompositionIsEnabled())
        return;

    pwnd = IntSnapPreviewWindow();
    if (pwnd == NULL)
        pwnd = co_IntSnapPreviewCreate(pwndDrag, prcTarget);
    if (pwnd == NULL)
        return;

    UserRefObjectCo(pwnd, &Ref);

    /* Directly below the dragged window, so the window passes over it */
    co_WinPosSetWindowPos(pwnd,
                          UserHMGetHandle(pwndDrag),
                          prcTarget->left,
                          prcTarget->top,
                          prcTarget->right - prcTarget->left,
                          prcTarget->bottom - prcTarget->top,
                          SWP_NOACTIVATE | SWP_SHOWWINDOW);
    IntSnapPreviewPaint(pwnd);

    /* The compositor keeps a window out of the scene while its first WM_PAINT
     * is outstanding, and a thread busy dragging may not dispatch one for the
     * better part of a second. The contents are complete, so say so. */
    co_UserRedrawWindow(pwnd, NULL, NULL,
                        RDW_VALIDATE | RDW_NOFRAME | RDW_NOERASE |
                        RDW_NOINTERNALPAINT | RDW_ALLCHILDREN);

    rcFrom.left   = max(ptCursor.x - SNAP_PREVIEW_ORIGIN_HALF, prcTarget->left);
    rcFrom.top    = max(ptCursor.y - SNAP_PREVIEW_ORIGIN_HALF, prcTarget->top);
    rcFrom.right  = min(ptCursor.x + SNAP_PREVIEW_ORIGIN_HALF, prcTarget->right);
    rcFrom.bottom = min(ptCursor.y + SNAP_PREVIEW_ORIGIN_HALF, prcTarget->bottom);
    IntCompositionAnimateMove(pwnd, &rcFrom);

    UserDerefObjectCo(pwnd);
}

VOID FASTCALL
co_IntSnapPreviewHide(VOID)
{
    USER_REFERENCE_ENTRY Ref;
    PWND pwnd;

    gSnapPreview.Edge = HTNOWHERE;
    RECTL_vSetEmptyRect(&gSnapPreview.rcTarget);

    pwnd = IntSnapPreviewWindow();
    if (pwnd == NULL || !(pwnd->style & WS_VISIBLE))
        return;

    UserRefObjectCo(pwnd, &Ref);
    co_WinPosSetWindowPos(pwnd, NULL, 0, 0, 0, 0,
                          SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE |
                          SWP_NOZORDER | SWP_NOACTIVATE);
    UserDerefObjectCo(pwnd);
}

VOID FASTCALL
co_IntSnapPreviewDestroy(VOID)
{
    PWND pwnd;

    gSnapPreview.Edge = HTNOWHERE;
    RECTL_vSetEmptyRect(&gSnapPreview.rcTarget);

    pwnd = IntSnapPreviewWindow();
    gSnapPreview.hwnd = NULL;
    if (pwnd != NULL)
        co_UserDestroyWindow(pwnd);
}

/* --- Window snap logic --- */

UINT
GetSnapActivationPoint(PWND Wnd, POINT pt)
{
    // TODO: SPI_GETMOUSEDOCKTHRESHOLD
    RECT wa;
    if (!GetSnapSetting(bDockMoving))
        return HTNOWHERE;
    if (!UserGetSnapWorkArea(pt, 0, &wa))
        return HTNOWHERE;

    return UserSnapZone(&wa, pt, (gpsi && gpsi->dmLogPixels) ? gpsi->dmLogPixels : 96);
}

BOOL
IsPointHoldingSnapEdge(UINT Edge, POINT pt)
{
    RECT wa;

    if (Edge == HTNOWHERE)
        return FALSE;

    if (!UserGetSnapWorkArea(pt, SNAP_RELEASE_SLACK, &wa))
        return FALSE;

    return UserSnapZoneHeld(&wa, Edge, pt, (gpsi && gpsi->dmLogPixels) ? gpsi->dmLogPixels : 96, SNAP_RELEASE_SLACK);
}

/* Windows 10 (1903?)
BOOL APIENTRY
NtUserIsWindowArranged(HWND hWnd)
{
    PWND pwnd = UserGetWindowObject(hWnd);
    return pwnd && IntIsWindowSnapped(pwnd);
}
*/

UINT FASTCALL
IntGetWindowSnapEdge(PWND Wnd)
{
    UINT Side, Quarter;
    RECT wa;
    PMONITOR Monitor;

    if (Wnd->ExStyle2 & WS_EX2_VERTICALLYMAXIMIZEDLEFT)
        Side = HTLEFT;
    else if (Wnd->ExStyle2 & WS_EX2_VERTICALLYMAXIMIZEDRIGHT)
        Side = HTRIGHT;
    else
        return HTNOWHERE;
    if (Wnd->style & WS_MINIMIZE)
    {
        Quarter = PtrToUlong(UserGetProp(Wnd, AtomSnapQuarter, TRUE));
        return (Quarter != HTNOWHERE && UserSnapIsLeft(Quarter) == (Side == HTLEFT)) ? Quarter : Side;
    }
    Monitor = UserMonitorFromRect(&Wnd->rcWindow, MONITOR_DEFAULTTONEAREST);
    if (Monitor)
        wa = Monitor->rcWork;
    else
        UserSystemParametersInfo(SPI_GETWORKAREA, 0, &wa, 0);
    return UserSnapEdgeFromRect(Side, &Wnd->rcWindow, &wa);
}

/* A quarter is read from the place of the window, which a minimized window does not have */
VOID FASTCALL
IntRememberSnapQuarter(PWND Wnd)
{
    UINT Edge = IntGetWindowSnapEdge(Wnd);

    ASSERT(!(Wnd->style & WS_MINIMIZE));
    if (UserSnapIsQuarter(Edge))
        UserSetProp(Wnd, AtomSnapQuarter, UlongToHandle(Edge), TRUE);
    else
        UserRemoveProp(Wnd, AtomSnapQuarter, TRUE);
}

/* The parts of the frame that only resize the window: the compositor shows nothing there */
static VOID
IntGetResizeBorders(PWND Wnd, OUT RECT *Borders)
{
    ULONG ResizeOnly = AtomDwmResizeOnlyFrame ? PtrToUlong(UserGetProp(Wnd, AtomDwmResizeOnlyFrame, FALSE)) : 0;
    ULONG Remembered = PtrToUlong(UserGetProp(Wnd, AtomSnapBorders, TRUE));
    LONG EdgeX = 0, EdgeY = 0;
    SIZE Border;

    RECTL_vSetEmptyRect(Borders);
    if (!ResizeOnly || !IntCompositionIsEnabled())
        return;
    if (Remembered != 0)
    {
        RECTL_vSetRect(Borders, Remembered & SNAP_BORDER_MASK, (Remembered >> SNAP_BORDER_BITS) & SNAP_BORDER_MASK,
                       (Remembered >> (2 * SNAP_BORDER_BITS)) & SNAP_BORDER_MASK,
                       (Remembered >> (3 * SNAP_BORDER_BITS)) & SNAP_BORDER_MASK);
        return;
    }
    if (ResizeOnly != DWM_RESIZE_ONLY_ALL)
    {
        EdgeX = UserGetSystemMetrics(SM_CXBORDER);
        EdgeY = UserGetSystemMetrics(SM_CYBORDER);
    }
    UserGetWindowBorders(Wnd, Wnd->style & ~WS_MINIMIZE, Wnd->ExStyle, &Border, FALSE);
    RECTL_vSetRect(Borders, Border.cx, ResizeOnly == DWM_RESIZE_ONLY_ALL ? Border.cy : 0, Border.cx, Border.cy);
    /* A maximized window keeps another part of its frame, so its place is computed again once it is restored */
    if (!(Wnd->style & (WS_MINIMIZE | WS_MAXIMIZE)))
    {
        Borders->left = min(Borders->left, Wnd->rcClient.left - Wnd->rcWindow.left);
        Borders->top = min(Borders->top, Wnd->rcClient.top - Wnd->rcWindow.top);
        Borders->right = min(Borders->right, Wnd->rcWindow.right - Wnd->rcClient.right);
        Borders->bottom = min(Borders->bottom, Wnd->rcWindow.bottom - Wnd->rcClient.bottom);
    }
    Borders->left = max(0, Borders->left - EdgeX);
    Borders->top = max(0, Borders->top);
    Borders->right = max(0, Borders->right - EdgeX);
    Borders->bottom = max(0, Borders->bottom - EdgeY);
}

/* A minimized window lies on the main display, so the display it is snapped on is kept beside it */
VOID FASTCALL
IntRememberSnapPlace(PWND Wnd)
{
    const RECT *Normal = &Wnd->InternalPos.NormalRect;
    RECT Borders;

    ASSERT(!(Wnd->style & WS_MINIMIZE));
    UserRemoveProp(Wnd, AtomSnapBorders, TRUE);
    if (!IntIsWindowSnapped(Wnd))
    {
        IntForgetSnapPlace(Wnd);
        return;
    }
    UserSetProp(Wnd, AtomSnapPlace,
                UlongToHandle(MAKELONG(((Wnd->rcWindow.left + Wnd->rcWindow.right) / 2 - Normal->left) | 1,
                                       (Wnd->rcWindow.top + Wnd->rcWindow.bottom) / 2 - Normal->top)), TRUE);
    IntGetResizeBorders(Wnd, &Borders);
    UserSetProp(Wnd, AtomSnapBorders,
                UlongToHandle(SNAP_BORDERS_KNOWN | min(Borders.left, SNAP_BORDER_MASK) |
                              (min(Borders.top, SNAP_BORDER_MASK) << SNAP_BORDER_BITS) |
                              (min(Borders.right, SNAP_BORDER_MASK) << (2 * SNAP_BORDER_BITS)) |
                              (min(Borders.bottom, SNAP_BORDER_MASK) << (3 * SNAP_BORDER_BITS))), TRUE);
}

VOID FASTCALL
IntForgetSnapPlace(PWND Wnd)
{
    UserRemoveProp(Wnd, AtomSnapPlace, TRUE);
    UserRemoveProp(Wnd, AtomSnapBorders, TRUE);
}

static PMONITOR
IntGetSnapMonitor(PWND Wnd)
{
    ULONG Place = PtrToUlong(UserGetProp(Wnd, AtomSnapPlace, TRUE));
    RECTL Rect = Wnd->rcWindow;

    if (Place != 0)
    {
        Rect.left = Wnd->InternalPos.NormalRect.left + (SHORT)LOWORD(Place);
        Rect.top = Wnd->InternalPos.NormalRect.top + (SHORT)HIWORD(Place);
        Rect.right = Rect.left + 1;
        Rect.bottom = Rect.top + 1;
    }
    return UserMonitorFromRect(&Rect, MONITOR_DEFAULTTONEAREST);
}

VOID FASTCALL
co_IntCalculateSnapPosition(PWND Wnd, UINT Edge, OUT RECT *Pos, OUT RECT *Visible OPTIONAL)
{
    POINT maxs, mint, maxt;
    RECT Work, Borders;
    LONG width, height, BordersX, BordersY;
    PMONITOR pMonitor = IntGetSnapMonitor(Wnd);

    if (pMonitor != NULL)
        Work = pMonitor->rcWork;
    else
        UserSystemParametersInfo(SPI_GETWORKAREA, 0, &Work, 0);

    co_WinPosGetMinMaxInfo(Wnd, &maxs, NULL, &mint, &maxt);
    IntGetResizeBorders(Wnd, &Borders);
    BordersX = Borders.left + Borders.right;
    BordersY = Borders.top + Borders.bottom;
    width = Work.right - Work.left;
    width = min(min(max(width / 2 + BordersX, mint.x), maxt.x), width + BordersX) - BordersX;
    height = Work.bottom - Work.top;
    if (UserSnapIsQuarter(Edge))
        height = min(min(max(height / 2 + BordersY, mint.y), maxt.y), height + BordersY) - BordersY;
    else
        height = min(max(height + BordersY, mint.y), maxt.y) - BordersY;

    switch (Edge)
    {
    case HTTOP: /* Maximized (Calculate RECT snap preview for SC_MOVE) */
        height = min(Work.bottom - Work.top, maxs.y);
        break;
    case HTLEFT:
    case HTRIGHT:
    case HTTOPLEFT:
    case HTTOPRIGHT:
    case HTBOTTOMLEFT:
    case HTBOTTOMRIGHT:
        break;
    default:
        ERR("Unexpected snap edge %#x\n", Edge);
        *Pos = Work;
        Pos->bottom = Pos->top + height;
        if (Visible)
            *Visible = *Pos;
        return;
    }
    UserSnapRect(&Work, Edge, width, height, Pos);
    if (Visible)
        *Visible = *Pos;
    if (Edge == HTTOP)
        return;
    Pos->left -= Borders.left;
    Pos->top -= Borders.top;
    Pos->right += Borders.right;
    Pos->bottom += Borders.bottom;
}

VOID FASTCALL
co_IntSnapWindow(PWND Wnd, UINT Edge)
{
    RECT newPos;
    RECT oldPos = Wnd->rcWindow;
    RECT Borders, NewBorders;
    BOOLEAN wasSnapped = IntIsWindowSnapped(Wnd);
    UINT normal = !(Wnd->style & (WS_MAXIMIZE | WS_MINIMIZE));
    USER_REFERENCE_ENTRY ref;
    BOOLEAN hasRef = FALSE;

    if (Edge == HTTOP)
    {
        co_IntSendMessage(UserHMGetHandle(Wnd), WM_SYSCOMMAND, SC_MAXIMIZE, 0);
        return;
    }
    else if (Edge != HTNOWHERE)
    {
        UserRefObjectCo(Wnd, &ref);
        hasRef = TRUE;
        co_IntCalculateSnapPosition(Wnd, Edge, &newPos, NULL);
        IntGetResizeBorders(Wnd, &Borders);
        IntSetSnapInfo(Wnd, Edge, (wasSnapped || !normal) ? NULL : &Wnd->rcWindow);
    }
    else if (wasSnapped)
    {
        if (!normal)
        {
            IntSetSnapEdge(Wnd, HTNOWHERE);
            return;
        }
        newPos = Wnd->InternalPos.NormalRect; /* Copy RECT now before it is lost */
        IntSetSnapInfo(Wnd, HTNOWHERE, NULL);
    }
    else
    {
        return; /* Already unsnapped, do nothing */
    }

    TRACE("WindowSnap: %d->%d\n", IntGetWindowSnapEdge(Wnd), Edge);
    co_WinPosSetWindowPos(Wnd, HWND_TOP,
                          newPos.left,
                          newPos.top,
                          newPos.right - newPos.left,
                          newPos.bottom - newPos.top,
                          0);
    if (hasRef && VerifyWnd(Wnd) && IntGetWindowSnapEdge(Wnd) == Edge && !(Wnd->style & (WS_MINIMIZE | WS_MAXIMIZE)))
    {
        IntGetResizeBorders(Wnd, &NewBorders);
        /* A program can answer the first new size with a frame of its own, or restore from a maximized frame */
        if (!RtlEqualMemory(&Borders, &NewBorders, sizeof(Borders)))
        {
            co_IntCalculateSnapPosition(Wnd, Edge, &newPos, NULL);
            co_WinPosSetWindowPos(Wnd, HWND_TOP, newPos.left, newPos.top, newPos.right - newPos.left,
                                  newPos.bottom - newPos.top, 0);
        }
    }
    IntCompositionAnimateMove(Wnd, (const RECTL *)&oldPos);
    if (hasRef)
        UserDerefObjectCo(Wnd);
}

VOID FASTCALL
IntSetSnapEdge(PWND Wnd, UINT Edge)
{
    UINT styleMask = WS_EX2_VERTICALLYMAXIMIZEDLEFT | WS_EX2_VERTICALLYMAXIMIZEDRIGHT;
    UINT style = 0;
    switch (Edge)
    {
    case HTNOWHERE:
        style = 0;
        break;
    case HTTOP: /* Maximize throws away the snap */
        style = 0;
        break;
    case HTLEFT:
    case HTTOPLEFT:
    case HTBOTTOMLEFT:
        style = WS_EX2_VERTICALLYMAXIMIZEDLEFT;
        break;
    case HTRIGHT:
    case HTTOPRIGHT:
    case HTBOTTOMRIGHT:
        style = WS_EX2_VERTICALLYMAXIMIZEDRIGHT;
        break;
    default:
        ERR("Unexpected snap edge %#x\n", Edge);
    }
    Wnd->ExStyle2 = (Wnd->ExStyle2 & ~styleMask) | style;
}

VOID FASTCALL
IntSetSnapInfo(PWND Wnd, UINT Edge, IN const RECT *Pos OPTIONAL)
{
    RECT r;
    IntSetSnapEdge(Wnd, Edge);
    if (Edge == HTNOWHERE)
    {
        RECTL_vSetEmptyRect(&r);
        Pos = (Wnd->style & WS_MINIMIZE) ? NULL : &r;
    }
    if (Pos)
    {
        Wnd->InternalPos.NormalRect = *Pos;
    }
}
