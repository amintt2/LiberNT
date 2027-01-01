/*
 * PROJECT:     LiberNT Win32k subsystem
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Touch and gesture messages: their handles, their data and their default handling
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <win32k.h>
#include <libernt/usertouch.h>
#include "gesturetrack.h"

#define GESTURE_WANT_DEFAULT \
    (GESTURE_WANT_ZOOM | GESTURE_WANT_PAN | GESTURE_WANT_PAN_VERTICAL | GESTURE_WANT_PAN_SIDEWAYS | \
     ((GC_PAN_WITH_GUTTER | GC_PAN_WITH_INERTIA) << GESTURE_WANT_PAN_SHIFT) | GESTURE_WANT_TWOFINGERTAP | GESTURE_WANT_PRESSANDTAP)

typedef struct _TOUCH_OBJECT
{
    THROBJHEAD head;
    ULONG Count;
    ROS_TOUCH_POINT Points[ANYSIZE_ARRAY];
} TOUCH_OBJECT, *PTOUCH_OBJECT;

typedef struct _GESTURE_OBJECT
{
    THROBJHEAD head;
    UINT32 PointerId;
    ROS_GESTURE_INFO Info;
} GESTURE_OBJECT, *PGESTURE_OBJECT;

static GESTURE_TRACK gGestureTrack;
static HWND gGestureWindow;
static ULONG gGestureSequence;
static ULONG gGestureInstance;
static LONG gGestureZoomDistance;

C_ASSERT(ROS_GESTURE_ZOOM == GESTURE_WANT_ZOOM);
C_ASSERT(ROS_GESTURE_PAN_SHIFT == GESTURE_WANT_PAN_SHIFT);
C_ASSERT(ROS_GESTURE_ROTATE == GESTURE_WANT_ROTATE);
C_ASSERT(ROS_GESTURE_TWOFINGERTAP == GESTURE_WANT_TWOFINGERTAP);
C_ASSERT(ROS_GESTURE_PRESSANDTAP == GESTURE_WANT_PRESSANDTAP);

BOOLEAN
UserDestroyTouchInput(
    _In_ PVOID Object)
{
    return (BOOLEAN)UserDeleteObject(((PTHROBJHEAD)Object)->h, TYPE_TOUCHINPUTINFO);
}

BOOLEAN
UserDestroyGestureInfo(
    _In_ PVOID Object)
{
    return (BOOLEAN)UserDeleteObject(((PTHROBJHEAD)Object)->h, TYPE_GESTUREINFOOBJ);
}

static
PVOID
GestureGetObject(
    _In_ HANDLE Handle,
    _In_ HANDLE_TYPE Type)
{
    PTHROBJHEAD Object = UserGetObject(gHandleTable, Handle, Type);

    if (Object && Object->pti->ppi != PsGetCurrentProcessWin32Process())
    {
        EngSetLastError(ERROR_INVALID_HANDLE);
        return NULL;
    }
    return Object;
}

static
VOID
GesturePostMessage(
    _In_ PWND Wnd,
    _In_ UINT Message,
    _In_ WPARAM wParam,
    _In_ LPARAM lParam,
    _In_ DWORD Time)
{
    static const INPUT_MESSAGE_SOURCE Source = { IMDT_TOUCH, IMO_HARDWARE };
    MSG Msg;

    Msg.hwnd = UserHMGetHandle(Wnd);
    Msg.message = Message;
    Msg.wParam = wParam;
    Msg.lParam = lParam;
    Msg.time = Time;
    Msg.pt = gpsi->ptCursor;
    MsqPostMessageEx(Wnd->head.pti, &Msg, FALSE, QS_POSTMESSAGE, 0, 0, &Source);
}

VOID
FASTCALL
UserPostTouchMessage(
    _In_ PWND Wnd,
    _In_reads_(Count) const ROS_TOUCH_POINT *Points,
    _In_ ULONG Count,
    _In_ DWORD Time)
{
    PTOUCH_OBJECT Object;

    ASSERT(UserIsEnteredExclusive());
    ASSERT(Count != 0 && Count <= MAX_TOUCH_COUNT);
    Object = UserCreateObject(gHandleTable, NULL, Wnd->head.pti, NULL, TYPE_TOUCHINPUTINFO,
                              FIELD_OFFSET(TOUCH_OBJECT, Points[Count]));
    if (!Object)
        return;
    Object->Count = Count;
    RtlCopyMemory(Object->Points, Points, Count * sizeof(*Points));
    GesturePostMessage(Wnd, WM_TOUCH, MAKEWPARAM(Count, 0), (LPARAM)UserHMGetHandle(Object), Time);
    UserDereferenceObject(Object);
}

static
VOID
GesturePost(
    _In_ PWND Wnd,
    _In_ const GESTURE_EVENTS *Events,
    _In_ DWORD Time)
{
    const GESTURE_EVENT *Event;
    PGESTURE_OBJECT Object;
    ULONG Index;

    for (Index = 0; Index < Events->Count; Index++)
    {
        Event = &Events->Event[Index];
        if (Event->Id == GID_BEGIN)
            gGestureSequence++;
        if (Event->Id == GID_PAN && (Event->Flags & GF_BEGIN))
        {
            const GESTURE_CONTACT *First = &gGestureTrack.Start[0], *Last = &gGestureTrack.Last[0];
            POINT Pt = { Event->X, Event->Y };

            PointerBeginPan(First->Id, Pt, GestureAbs(Last->Y - First->Y) >= GestureAbs(Last->X - First->X));
        }
        Object = UserCreateObject(gHandleTable, NULL, Wnd->head.pti, NULL, TYPE_GESTUREINFOOBJ, sizeof(*Object));
        if (!Object)
            continue;
        Object->PointerId = gGestureTrack.Start[0].Id;
        Object->Info.Flags = Event->Flags;
        Object->Info.Id = Event->Id;
        Object->Info.Target = HandleToUlong(UserHMGetHandle(Wnd));
        Object->Info.X = (SHORT)Event->X;
        Object->Info.Y = (SHORT)Event->Y;
        Object->Info.Instance = ++gGestureInstance;
        Object->Info.Sequence = gGestureSequence;
        Object->Info.Arguments = Event->Arguments;
        GesturePostMessage(Wnd, WM_GESTURE, (WPARAM)Event->Arguments, (LPARAM)UserHMGetHandle(Object), Time);
        UserDereferenceObject(Object);
    }
}

static
ULONG
GestureGetWanted(
    _In_ PWND Wnd)
{
    ULONG Wanted = HandleToUlong(UserGetProp(Wnd, AtomGestureConfig, TRUE));

    return Wanted ? Wanted : GESTURE_WANT_DEFAULT;
}

static
VOID
GestureContact(
    _In_ const POINTER_TOUCH_INFO *Info,
    _Out_ PGESTURE_CONTACT Contact)
{
    Contact->Id = Info->pointerInfo.pointerId;
    Contact->X = Info->pointerInfo.ptPixelLocation.x;
    Contact->Y = Info->pointerInfo.ptPixelLocation.y;
    Contact->Time = Info->pointerInfo.dwTime;
    Contact->Up = (Info->pointerInfo.pointerFlags & POINTER_FLAG_UP) != 0;
}

/* Returns TRUE if the contact belongs to a gesture and must not act as the mouse */
BOOLEAN
FASTCALL
UserTrackGesture(
    _In_ PWND Wnd,
    _In_reads_(Count) const POINTER_TOUCH_INFO *Frame,
    _In_ ULONG Count,
    _In_ const POINTER_TOUCH_INFO *Info)
{
    GESTURE_CONTACT Contacts[2];
    GESTURE_EVENTS Events;
    ULONG Index, Known = 0, Axes = 0, Wanted, Finger;
    BOOLEAN Taken;

    ASSERT(UserIsEnteredExclusive());
    Events.Count = 0;
    if (Info->pointerInfo.pointerFlags & POINTER_FLAG_DOWN)
    {
        BOOLEAN Primary = (Info->pointerInfo.pointerFlags & POINTER_FLAG_PRIMARY) != 0;

        if (Primary)
            gGestureWindow = UserHMGetHandle(Wnd);
        else if (gGestureWindow != UserHMGetHandle(Wnd))
            return FALSE;
        GestureContact(Info, &Contacts[0]);
        Taken = GestureTrackDown(&gGestureTrack, &Contacts[0], Primary, GestureGetWanted(Wnd), &Events);
        GesturePost(Wnd, &Events, Info->pointerInfo.dwTime);
        return Taken;
    }
    if (gGestureWindow != UserHMGetHandle(Wnd))
        return FALSE;

    for (Index = 0; Index < Count && Known < RTL_NUMBER_OF(Contacts); Index++)
    {
        for (Finger = 0; Finger < gGestureTrack.Count; Finger++)
        {
            if (gGestureTrack.Start[Finger].Id == Frame[Index].pointerInfo.pointerId)
                GestureContact(&Frame[Index], &Contacts[Known++]);
        }
    }
    if (gGestureTrack.Count == 1 && gGestureTrack.Kind == GESTURE_KIND_NONE)
    {
        Wanted = gGestureTrack.Wanted;
        if ((Wanted & GESTURE_WANT_PAN_VERTICAL) && ((Wanted & ROS_GESTURE_PAN_SET) || PointerCanPan(Wnd, TRUE)))
            Axes |= GESTURE_WANT_PAN_VERTICAL;
        if ((Wanted & GESTURE_WANT_PAN_SIDEWAYS) && ((Wanted & ROS_GESTURE_PAN_SET) || PointerCanPan(Wnd, FALSE)))
            Axes |= GESTURE_WANT_PAN_SIDEWAYS;
    }
    Taken = GestureTrackMove(&gGestureTrack, Info->pointerInfo.frameId, Contacts, Known, Info->pointerInfo.pointerId, Axes, &Events);
    GesturePost(Wnd, &Events, Info->pointerInfo.dwTime);
    return Taken;
}

/* A zoom that nobody handles turns the wheel with the CTRL key held, one notch for every fifth */
static
VOID
GestureZoom(
    _In_ PWND Wnd,
    _In_ const ROS_GESTURE_INFO *Info)
{
    LONG Distance = max((LONG)(ULONG)Info->Arguments, 1);
    LONG Notches = 0;

    if (Info->Flags & GF_BEGIN)
    {
        gGestureZoomDistance = Distance;
        return;
    }
    if (gGestureZoomDistance < GESTURE_TOLERANCE)
        gGestureZoomDistance = GESTURE_TOLERANCE;
    while ((LONGLONG)Distance * 5 >= (LONGLONG)gGestureZoomDistance * 6)
    {
        gGestureZoomDistance += gGestureZoomDistance / 5;
        Notches++;
    }
    while (gGestureZoomDistance > GESTURE_TOLERANCE && (LONGLONG)Distance * 6 <= (LONGLONG)gGestureZoomDistance * 5)
    {
        gGestureZoomDistance -= gGestureZoomDistance / 6;
        Notches--;
    }
    if (Notches)
    {
        GesturePostMessage(Wnd, WM_MOUSEWHEEL, MAKEWPARAM(MK_CONTROL, Notches * WHEEL_DELTA), MAKELPARAM(Info->X, Info->Y),
                           EngGetTickCount32());
    }
}

static
BOOL
GestureDefault(
    _In_ PWND Wnd,
    _In_ HANDLE Handle)
{
    PGESTURE_OBJECT Object = GestureGetObject(Handle, TYPE_GESTUREINFOOBJ);
    ROS_GESTURE_INFO Info;
    UINT32 PointerId;
    POINT Pt;

    if (!Object)
        return FALSE;
    Info = Object->Info;
    PointerId = Object->PointerId;
    UserDestroyGestureInfo(Object);

    Pt.x = Info.X;
    Pt.y = Info.Y;
    if (Info.Id == GID_PAN && !(Info.Flags & GF_BEGIN))
        PointerContinuePan(Wnd, PointerId, Pt);
    else if (Info.Id == GID_ZOOM)
        GestureZoom(Wnd, &Info);
    return TRUE;
}

static
BOOL
GestureCopyTouch(
    _In_ PTOUCH_OBJECT Object,
    _Inout_ PROS_TOUCH_INPUT Input)
{
    BOOL Ret = TRUE;
    ULONG Count;

    _SEH2_TRY
    {
        ProbeForWrite(Input, FIELD_OFFSET(ROS_TOUCH_INPUT, Points), sizeof(ULONG));
        Count = min(*(volatile ULONG *)&Input->Count, Object->Count);
        ProbeForWrite(Input->Points, Count * sizeof(ROS_TOUCH_POINT), sizeof(ULONG));
        RtlCopyMemory(Input->Points, Object->Points, Count * sizeof(ROS_TOUCH_POINT));
        Input->Count = Count;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        EngSetLastError(ERROR_NOACCESS);
        Ret = FALSE;
    }
    _SEH2_END;
    return Ret;
}

static
BOOL
GestureCopyInfo(
    _In_ PGESTURE_OBJECT Object,
    _Out_ PROS_GESTURE_INFO Info)
{
    BOOL Ret = TRUE;

    _SEH2_TRY
    {
        ProbeForWrite(Info, sizeof(*Info), sizeof(ULONG));
        RtlCopyMemory(Info, &Object->Info, sizeof(*Info));
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        EngSetLastError(ERROR_NOACCESS);
        Ret = FALSE;
    }
    _SEH2_END;
    return Ret;
}

static
DWORD_PTR
GestureConfig(
    _In_ HWND hWnd,
    _In_ ULONG Value,
    _In_ BOOLEAN Set)
{
    PWND Wnd = UserGetWindowObject(hWnd);
    ULONG Wanted;

    if (!Wnd)
        return 0;
    if (Wnd->head.pti->ppi != PsGetCurrentProcessWin32Process())
    {
        EngSetLastError(ERROR_ACCESS_DENIED);
        return 0;
    }
    if (Set)
    {
        if (UserSetProp(Wnd, AtomGestureConfig, UlongToHandle((Value & ROS_GESTURE_VALID) | ROS_GESTURE_SET), TRUE))
            return TRUE;
        EngSetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    Wanted = GestureGetWanted(Wnd) | ROS_GESTURE_SET;
    while (Value && (Wnd->style & WS_CHILD) && Wnd->spwndParent && !UserIsDesktopWindow(Wnd->spwndParent))
    {
        Wnd = Wnd->spwndParent;
        Wanted |= GestureGetWanted(Wnd);
    }
    return Wanted;
}

DWORD_PTR
FASTCALL
UserTouchRoutine(
    _In_ DWORD_PTR Param1,
    _In_ DWORD_PTR Param2,
    _In_ DWORD Routine)
{
    PVOID Object;
    PWND Wnd;

    ASSERT(UserIsEnteredExclusive());
    switch (Routine)
    {
        case ROS_TOUCH_GETINPUT:
            Object = GestureGetObject((HANDLE)Param1, TYPE_TOUCHINPUTINFO);
            return Object ? GestureCopyTouch(Object, (PROS_TOUCH_INPUT)Param2) : FALSE;

        case ROS_TOUCH_CLOSEINPUT:
            Object = GestureGetObject((HANDLE)Param1, TYPE_TOUCHINPUTINFO);
            if (!Object)
                return FALSE;
            UserDestroyTouchInput(Object);
            return TRUE;

        case ROS_GESTURE_GETINFO:
            Object = GestureGetObject((HANDLE)Param1, TYPE_GESTUREINFOOBJ);
            return Object ? GestureCopyInfo(Object, (PROS_GESTURE_INFO)Param2) : FALSE;

        case ROS_GESTURE_CLOSEINFO:
            Object = GestureGetObject((HANDLE)Param1, TYPE_GESTUREINFOOBJ);
            if (!Object)
                return FALSE;
            UserDestroyGestureInfo(Object);
            return TRUE;

        case ROS_GESTURE_DEFAULT:
            Wnd = UserGetWindowObject((HWND)Param1);
            return Wnd ? GestureDefault(Wnd, (HANDLE)Param2) : FALSE;

        case ROS_GESTURE_SETCONFIG:
        case ROS_GESTURE_GETCONFIG:
            return GestureConfig((HWND)Param1, (ULONG)Param2, Routine == ROS_GESTURE_SETCONFIG);
    }
    return FALSE;
}
