/*
 * PROJECT:     LiberNT Win32k subsystem
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Touch pointers: identifiers, frames, pointer messages and mouse promotion
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <win32k.h>
#include <windowsx.h>
#include <hidusage.h>
#include <libernt/usertouch.h>
#include "dcomposition.h"
#include "pointersource.h"

#define POINTER_MOUSE_ID 1
#define POINTER_FIRST_TOUCH_ID 2
#define POINTER_TOUCH_ID_COUNT MAX_TOUCH_COUNT
#define POINTER_FRAME_HISTORY 128
#define POINTER_TOUCH_EXTRA_INFO 0xFF515780
#define POINTER_PEN_EXTRA_INFO 0xFF515700
#define POINTER_TOUCH_EXTRA_ID_MASK 0x7F
#define POINTER_HOLD_TIME 500
#define POINTER_HOLD_TOLERANCE 10
#define POINTER_DOUBLE_TAP_TOLERANCE 17

#ifndef HID_USAGE_DIGITIZER_WIDTH
#define HID_USAGE_DIGITIZER_WIDTH 0x48
#define HID_USAGE_DIGITIZER_HEIGHT 0x49
#endif

enum
{
    PointerPromotionPending,
    PointerPromotionLeftDrag,
    PointerPromotionRightDrag,
    PointerPromotionDone,
};
#define POINTER_COORDINATE_MAX 0xFFFF
#define POINTER_MOUSE_BUTTONS (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON | MK_XBUTTON1 | MK_XBUTTON2)

typedef enum _POINTER_EVENT
{
    PointerEventNone,
    PointerEventDown,
    PointerEventUpdate,
    PointerEventUp,
    PointerEventLeave
} POINTER_EVENT;

C_ASSERT(sizeof(POINTER_PEN_INFO) <= sizeof(POINTER_TOUCH_INFO));

typedef struct _POINTER_FRAME
{
    UINT32 FrameId;
    ULONG Count;
    ULONG StartingCursor;
    PULONG ContactIds;
    PBOOLEAN Delivered;
    struct _POINTER_MOUSE_INPUT *Mouse;
    POINTER_TOUCH_INFO Info[ANYSIZE_ARRAY];
} POINTER_FRAME, *PPOINTER_FRAME;

/* What a frame of the mouse keeps besides its pointer information */
typedef struct _POINTER_MOUSE_INPUT
{
    UINT Message;
    WPARAM wParam;
    LONG_PTR ExtraInfo;
    INPUT_MESSAGE_SOURCE Source;
    BOOLEAN Promoted;
    FLOATL Transform[16];
} POINTER_MOUSE_INPUT, *PPOINTER_MOUSE_INPUT;

/* The input sink that has the mouse */
typedef struct _POINTER_MOUSE_SINK
{
    HWND Window;
    HWND Source;
    BOOLEAN Held;
    BOOLEAN Entered;
    BOOLEAN Promoted;
    UINT32 LastFrameId;
    WORD LastFlags;
    FLOATL Transform[16];
} POINTER_MOUSE_SINK;

typedef struct _POINTER_ROUTE
{
    HWND hwndTarget;
    USHORT HitTest;
    BOOLEAN Resolved;
    BOOLEAN Seen;
    BOOLEAN Clicked;
    BOOLEAN Pen;
    BOOLEAN Touched;
    UINT PromotedMessage;
    UINT32 PromotedFrameId;
    UCHAR PromotionState;
    POINT DownPoint;
    DWORD DownTime;
    POINT PanLast;
    LONG PanRemainder;
    BOOLEAN PanVertical;
} POINTER_ROUTE, *PPOINTER_ROUTE;

typedef struct _POINTER_INJECTION
{
    struct _POINTER_TOUCH_SOURCE *Source;
    UINT32 MaxCount;
} POINTER_INJECTION, *PPOINTER_INJECTION;

PWND FASTCALL IntTopLevelWindowFromPoint(INT x, INT y);

static PPOINTER_FRAME gPointerFrames[POINTER_FRAME_HISTORY];
static UINT32 gPointerFrameId;
static BOOLEAN gTouchIdUsed[POINTER_TOUCH_ID_COUNT];
static POINTER_ROUTE gTouchRoutes[POINTER_TOUCH_ID_COUNT];
static ULONG gTouchNextId;
static ULONG gTouchContacts;
static UINT32 gTouchPrimaryId;
static HWND gLastTapWindow;
static POINT gLastTapPoint;
static DWORD gLastTapTime;
static POINTER_MOUSE_SINK gMouseSink;

static
PPOINTER_ROUTE
PointerTouchRoute(
    _In_ UINT32 PointerId)
{
    if (PointerId < POINTER_FIRST_TOUCH_ID || PointerId >= POINTER_FIRST_TOUCH_ID + POINTER_TOUCH_ID_COUNT)
        return NULL;
    return &gTouchRoutes[PointerId - POINTER_FIRST_TOUCH_ID];
}

static
BOOLEAN
PointerAllocateTouchId(
    _Out_ PUINT32 PointerId)
{
    ULONG Step, Index;

    for (Step = 0; Step < POINTER_TOUCH_ID_COUNT; Step++)
    {
        Index = (gTouchNextId + Step) % POINTER_TOUCH_ID_COUNT;
        if (gTouchIdUsed[Index])
            continue;
        gTouchIdUsed[Index] = TRUE;
        gTouchNextId = (Index + 1) % POINTER_TOUCH_ID_COUNT;
        *PointerId = POINTER_FIRST_TOUCH_ID + Index;
        return TRUE;
    }
    return FALSE;
}

static
PPOINTER_FRAME
PointerFindFrame(
    _In_ LONG_PTR FrameId)
{
    PPOINTER_FRAME Frame;

    if (FrameId <= 0 || (ULONG_PTR)FrameId != (UINT32)FrameId)
        return NULL;
    Frame = gPointerFrames[(ULONG)FrameId % POINTER_FRAME_HISTORY];
    return (Frame && Frame->FrameId == (UINT32)FrameId) ? Frame : NULL;
}

static
POINTER_TOUCH_INFO *
PointerFindInFrame(
    _In_ PPOINTER_FRAME Frame,
    _In_ UINT32 PointerId)
{
    ULONG Index;

    for (Index = 0; Index < Frame->Count; Index++)
    {
        if (Frame->Info[Index].pointerInfo.pointerId == PointerId)
            return &Frame->Info[Index];
    }
    return NULL;
}

static
VOID
PointerMapToScreen(
    _In_ const TOUCH_CONTACT *Contact,
    _Out_ PPOINT Pt)
{
    PMONITOR Monitor;
    LONG Width = 1, Height = 1, Left = 0, Top = 0;

    if (Contact->Screen)
    {
        Pt->x = (LONG)Contact->X;
        Pt->y = (LONG)Contact->Y;
        return;
    }

    Monitor = UserGetPrimaryMonitor();
    if (Monitor)
    {
        Left = Monitor->rcMonitor.left;
        Top = Monitor->rcMonitor.top;
        Width = max(Monitor->rcMonitor.right - Monitor->rcMonitor.left, 1);
        Height = max(Monitor->rcMonitor.bottom - Monitor->rcMonitor.top, 1);
    }
    Pt->x = Left + (LONG)(((ULONGLONG)min(Contact->X, POINTER_COORDINATE_MAX) * (ULONG)(Width - 1)) / POINTER_COORDINATE_MAX);
    Pt->y = Top + (LONG)(((ULONGLONG)min(Contact->Y, POINTER_COORDINATE_MAX) * (ULONG)(Height - 1)) / POINTER_COORDINATE_MAX);
}

/* Scales by the rectangle of NtUserGetPointerDeviceRects and rounds to the nearest unit */
static
LONG
PointerToHimetric(
    _In_ LONG Pixels,
    _In_ LONG ScreenPixels,
    _In_ ULONG Dpi)
{
    LONGLONG Device = (LONGLONG)ScreenPixels * 2540 / Dpi;
    LONGLONG Scaled;

    if (ScreenPixels <= 0)
        return 0;
    Scaled = Pixels * Device * 2 + (Pixels < 0 ? -ScreenPixels : ScreenPixels);
    return (LONG)(Scaled / (2 * ScreenPixels));
}

static
VOID
PointerFillTouchInfo(
    _In_ PPOINTER_TOUCH_SOURCE Source,
    _In_ PPOINTER_TOUCH_SLOT Slot,
    _In_ UINT32 FrameId,
    _In_ BOOLEAN Canceled,
    _In_ DWORD Time,
    _In_ ULONGLONG PerformanceCount,
    _Out_ POINTER_TOUCH_INFO *Info)
{
    POINTER_INFO *Common = &Info->pointerInfo;
    POINTER_PEN_INFO *PenInfo = (POINTER_PEN_INFO *)Info;
    const TOUCH_CONTACT_DETAIL *Detail = &Slot->Detail;
    ULONG Dpi = (gpsi && gpsi->dmLogPixels) ? gpsi->dmLogPixels : 96;
    POINTER_FLAGS Flags;

    RtlZeroMemory(Info, sizeof(*Info));
    Common->ButtonChangeType = POINTER_CHANGE_NONE;
    switch (Slot->Event)
    {
        case PointerEventDown:
            Flags = POINTER_FLAG_DOWN;
            Common->ButtonChangeType = POINTER_CHANGE_FIRSTBUTTON_DOWN;
            break;
        case PointerEventUp:
            Flags = POINTER_FLAG_UP;
            Common->ButtonChangeType = POINTER_CHANGE_FIRSTBUTTON_UP;
            break;
        default:
            Flags = POINTER_FLAG_UPDATE;
            break;
    }
    if (Slot->Entering)
        Flags |= POINTER_FLAG_NEW;
    if (Slot->InRange)
        Flags |= POINTER_FLAG_INRANGE;
    if (Slot->Touching)
        Flags |= POINTER_FLAG_INCONTACT | POINTER_FLAG_FIRSTBUTTON;
    if (Source->Pen && (Detail->PenFlags & PEN_FLAG_BARREL))
        Flags |= POINTER_FLAG_SECONDBUTTON;
    if (Source->Pen || Slot->PointerId == gTouchPrimaryId)
        Flags |= POINTER_FLAG_PRIMARY;
    if (Slot->Confidence)
        Flags |= POINTER_FLAG_CONFIDENCE;
    if (Canceled)
        Flags |= POINTER_FLAG_CANCELED;

    Common->pointerType = Source->Pen ? PT_PEN : PT_TOUCH;
    Common->pointerId = Slot->PointerId;
    Common->frameId = FrameId;
    Common->pointerFlags = Flags;
    Common->sourceDevice = PointerSourceDevice(Source);
    Common->hwndTarget = Slot->hwndTopLevel;
    Common->ptPixelLocation = Slot->Pt;
    Common->ptPixelLocationRaw = Slot->Pt;
    Common->ptHimetricLocation.x = PointerToHimetric(Slot->Pt.x, UserGetSystemMetrics(SM_CXVIRTUALSCREEN), Dpi);
    Common->ptHimetricLocation.y = PointerToHimetric(Slot->Pt.y, UserGetSystemMetrics(SM_CYVIRTUALSCREEN), Dpi);
    Common->ptHimetricLocationRaw = Common->ptHimetricLocation;
    Common->dwTime = Time;
    Common->historyCount = 1;
    Common->PerformanceCount = PerformanceCount;
    if (IS_KEY_DOWN(gafAsyncKeyState, VK_SHIFT))
        Common->dwKeyStates |= POINTER_MOD_SHIFT;
    if (IS_KEY_DOWN(gafAsyncKeyState, VK_CONTROL))
        Common->dwKeyStates |= POINTER_MOD_CTRL;

    if (Source->Pen)
    {
        PenInfo->penFlags = Detail->PenFlags;
        PenInfo->penMask = Detail->Mask;
        PenInfo->pressure = Detail->Pressure;
        PenInfo->rotation = Detail->Orientation;
        PenInfo->tiltX = Detail->TiltX;
        PenInfo->tiltY = Detail->TiltY;
        return;
    }

    Info->touchFlags = TOUCH_FLAG_NONE;
    Info->touchMask = Detail->Mask;
    Info->orientation = Detail->Orientation;
    Info->pressure = Detail->Pressure;
    if (Detail->Mask & TOUCH_MASK_CONTACTAREA)
    {
        Info->rcContact = Detail->Contact;
    }
    else
    {
        Info->rcContact.left = Slot->Pt.x;
        Info->rcContact.top = Slot->Pt.y;
        Info->rcContact.right = Slot->Pt.x + 1;
        Info->rcContact.bottom = Slot->Pt.y + 1;
    }
    Info->rcContactRaw = Info->rcContact;
}

static
VOID
PointerPost(
    _In_ PPOINTER_TOUCH_SOURCE PointerSource,
    _In_ PPOINTER_TOUCH_SLOT Slot,
    _In_ UINT Message,
    _In_ const POINTER_TOUCH_INFO *Info,
    _In_ DWORD Time)
{
    INPUT_MESSAGE_SOURCE Source = { PointerSource->Pen ? IMDT_PEN : IMDT_TOUCH, IMO_HARDWARE };
    PPOINTER_ROUTE Route = PointerTouchRoute(Slot->PointerId);
    HWND hwnd = (Route && Route->Resolved) ? Route->hwndTarget : Slot->hwndTopLevel;
    PWND pwnd = ValidateHwndNoErr(hwnd);
    MSG Msg;

    if (!pwnd || !pwnd->head.pti)
        return;

    if (Message == WM_POINTERENTER && Route && !Route->Resolved)
    {
        PWND Input = IntInputWindowFromPoint(pwnd, Slot->Pt.x, Slot->Pt.y);

        if (DelegateWantsPointer(Input) && RECTL_bPointInRect(&Input->rcClient, Slot->Pt.x, Slot->Pt.y))
        {
            pwnd = Input;
            hwnd = UserHMGetHandle(Input);
            Route->hwndTarget = hwnd;
            Route->HitTest = HTCLIENT;
            Route->Resolved = TRUE;
        }
    }

    Msg.hwnd = hwnd;
    Msg.message = Message;
    Msg.wParam = MAKEWPARAM(Slot->PointerId, LOWORD(Info->pointerInfo.pointerFlags));
    Msg.lParam = MAKELPARAM(Slot->Pt.x, Slot->Pt.y);
    Msg.time = Time;
    Msg.pt = gpsi->ptCursor;
    if (Route && Route->Resolved && Route->HitTest == HTCLIENT &&
        DelegatePointer(pwnd, &Msg, Info->pointerInfo.frameId, &Source))
    {
        return;
    }
    MsqPostMessageEx(pwnd->head.pti, &Msg, FALSE, QS_POINTER, 0, Info->pointerInfo.frameId, &Source);
}

static
VOID
PointerCommitFrame(
    _Inout_ PPOINTER_TOUCH_SOURCE Source,
    _In_ BOOLEAN Canceled)
{
    PPOINTER_FRAME Frame = NULL, Old;
    PPOINTER_TOUCH_SLOT Slot;
    ULONGLONG PerformanceCount;
    ULONG Count = 0, Index, Entry = 0;
    UINT32 FrameId;
    DWORD Time;

    for (Index = 0; Index < Source->Capacity; Index++)
    {
        if (Source->Slots[Index].Event != PointerEventNone)
            Count++;
    }
    if (!Count)
        return;

    if (++gPointerFrameId == 0)
        gPointerFrameId = 1;
    FrameId = gPointerFrameId;
    Time = EngGetTickCount32();
    PerformanceCount = KeQueryPerformanceCounter(NULL).QuadPart;

    Frame = ExAllocatePoolWithTag(PagedPool, FIELD_OFFSET(POINTER_FRAME, Info[Count]) + Count * (sizeof(ULONG) + sizeof(BOOLEAN)),
                                  USERTAG_HIDDATA);
    if (Frame)
    {
        Frame->FrameId = FrameId;
        Frame->Count = Count;
        Frame->StartingCursor = Source->StartingCursor;
        Frame->Mouse = NULL;
        Frame->ContactIds = (PULONG)&Frame->Info[Count];
        Frame->Delivered = (PBOOLEAN)&Frame->ContactIds[Count];
        RtlZeroMemory(Frame->Delivered, Count * sizeof(BOOLEAN));
        for (Index = 0; Index < Source->Capacity; Index++)
        {
            Slot = &Source->Slots[Index];
            if (Slot->Event != PointerEventNone)
            {
                Frame->ContactIds[Entry] = Slot->ContactId;
                PointerFillTouchInfo(Source, Slot, FrameId, Canceled, Time, PerformanceCount, &Frame->Info[Entry++]);
            }
        }

        Old = gPointerFrames[FrameId % POINTER_FRAME_HISTORY];
        gPointerFrames[FrameId % POINTER_FRAME_HISTORY] = Frame;
        if (Old)
            ExFreePoolWithTag(Old, USERTAG_HIDDATA);

        Entry = 0;
        for (Index = 0; Index < Source->Capacity; Index++)
        {
            Slot = &Source->Slots[Index];
            if (Slot->Event == PointerEventNone)
                continue;
            if (Slot->Entering)
                PointerPost(Source, Slot, WM_POINTERENTER, &Frame->Info[Entry], Time);
            if (Slot->Event == PointerEventDown)
                PointerPost(Source, Slot, WM_POINTERDOWN, &Frame->Info[Entry], Time);
            else if (Slot->Event == PointerEventUpdate)
                PointerPost(Source, Slot, WM_POINTERUPDATE, &Frame->Info[Entry], Time);
            else if (Slot->Event == PointerEventUp)
                PointerPost(Source, Slot, WM_POINTERUP, &Frame->Info[Entry], Time);
            if (!Slot->InRange)
                PointerPost(Source, Slot, WM_POINTERLEAVE, &Frame->Info[Entry], Time);
            Entry++;
        }
    }

    for (Index = 0; Index < Source->Capacity; Index++)
    {
        Slot = &Source->Slots[Index];
        if (Slot->Event == PointerEventUp && !Source->Pen)
        {
            ASSERT(UserIsEnteredExclusive());
            ASSERT(gTouchContacts != 0);
            if (gTouchContacts)
                gTouchContacts--;
        }
        if (Slot->Event != PointerEventNone && !Slot->InRange)
        {
            gTouchIdUsed[Slot->PointerId - POINTER_FIRST_TOUCH_ID] = FALSE;
            Slot->Active = FALSE;
            if (gTouchPrimaryId == Slot->PointerId)
                gTouchPrimaryId = 0;
        }
        Slot->Event = PointerEventNone;
        Slot->Entering = FALSE;
    }
}

PPOINTER_TOUCH_SOURCE
NTAPI
PointerCreateTouchSource(
    _In_ ULONG Capacity)
{
    PPOINTER_TOUCH_SOURCE Source;

    if (!Capacity)
        return NULL;
    Source = ExAllocatePoolZero(NonPagedPool, FIELD_OFFSET(POINTER_TOUCH_SOURCE, Slots[Capacity]), USERTAG_HIDDATA);
    if (Source)
    {
        Source->Capacity = Capacity;
        InitializeListHead(&Source->ListEntry);
        Source->StartingCursor = POINTER_INJECTED_TOUCH_CURSOR;
    }
    return Source;
}

static
VOID
PointerEndSlot(
    _Inout_ PPOINTER_TOUCH_SLOT Slot)
{
    Slot->Event = Slot->Touching ? PointerEventUp : PointerEventLeave;
    Slot->Touching = FALSE;
    Slot->InRange = FALSE;
}

VOID
NTAPI
PointerDestroyTouchSource(
    _In_ PPOINTER_TOUCH_SOURCE Source)
{
    ULONG Index;

    for (Index = 0; Index < Source->Capacity; Index++)
    {
        if (Source->Slots[Index].Active)
            PointerEndSlot(&Source->Slots[Index]);
    }
    PointerCommitFrame(Source, TRUE);
    PointerUpdateRange(Source);
    PointerRemoveSource(Source);
    ExFreePoolWithTag(Source, USERTAG_HIDDATA);
}

/* Input for another desktop than the one of the caller is refused, as for NtUserSendInput */
static
BOOLEAN
PointerCallerHasInput(VOID)
{
    PTHREADINFO pti = PsGetCurrentThreadWin32Thread();

    return pti && pti->rpdesk && ThreadHasInputAccess(pti) && IntIsActiveDesktop(pti->rpdesk) &&
           pti->rpdesk == IntGetActiveDesktop();
}

static
BOOLEAN
PointerMayReach(
    _In_ const POINTER_TOUCH_SOURCE *Source,
    _In_opt_ PWND Window)
{
    return !Window || !Source->Owner || !Window->head.pti ||
           IntUipiIsAllowed(Source->Owner, Window->head.pti->ppi, Window, WM_POINTERDOWN);
}

/* Injected input does not reach a window of a higher integrity level. The caller is not told, as for SendInput. */
static
PWND
PointerFindWindow(
    _In_ const POINTER_TOUCH_SOURCE *Source,
    _In_ POINT Pt,
    _Out_ PWND *Input)
{
    HWND Target = PointerGetTarget(Source);
    PWND Window;

    if (Target)
    {
        Window = ValidateHwndNoErr(Target);
        *Input = Window;
    }
    else
    {
        Window = IntTopLevelWindowFromPoint(Pt.x, Pt.y);
        *Input = Window ? IntInputWindowFromPoint(Window, Pt.x, Pt.y) : NULL;
    }
    if (!PointerMayReach(Source, Window) || !PointerMayReach(Source, *Input))
    {
        *Input = NULL;
        return NULL;
    }
    return Window;
}

static
HWND
PointerHoverWindow(
    _In_ const POINTER_TOUCH_SOURCE *Source,
    _In_ POINT Pt)
{
    PWND Input;

    PointerFindWindow(Source, Pt, &Input);
    return Input ? UserHMGetHandle(Input) : NULL;
}

/* The first finger that touches is the primary one until all fingers are lifted. One that only hovers gives way to it. */
static
VOID
PointerCountContact(
    _In_ const POINTER_TOUCH_SOURCE *Source,
    _In_ const POINTER_TOUCH_SLOT *Slot)
{
    if (Source->Pen)
        return;
    ASSERT(UserIsEnteredExclusive());
    if (!gTouchContacts && (Slot->Touching || !gTouchPrimaryId))
        gTouchPrimaryId = Slot->PointerId;
    if (Slot->Touching)
        gTouchContacts++;
}

static
VOID
PointerStartSlot(
    _In_ PPOINTER_TOUCH_SOURCE Source,
    _Inout_ PPOINTER_TOUCH_SLOT Slot,
    _In_ const TOUCH_CONTACT *Contact)
{
    PPOINTER_ROUTE Route = PointerTouchRoute(Slot->PointerId);
    HWND Target = PointerGetTarget(Source);
    PWND pwnd, Input;

    Slot->Active = TRUE;
    Slot->Entering = TRUE;
    Slot->InRange = TRUE;
    Slot->Touching = Contact->InContact;
    Slot->ContactId = Contact->ContactId;
    Slot->Confidence = Contact->Confidence;
    Slot->Detail = Contact->Detail;
    Slot->Event = Contact->InContact ? PointerEventDown : PointerEventUpdate;
    PointerMapToScreen(Contact, &Slot->Pt);
    pwnd = PointerFindWindow(Source, Slot->Pt, &Input);
    Slot->hwndHover = Input ? UserHMGetHandle(Input) : NULL;
    Slot->hwndTopLevel = pwnd ? UserHMGetHandle(pwnd) : NULL;
    PointerCountContact(Source, Slot);

    RtlZeroMemory(Route, sizeof(*Route));
    Route->hwndTarget = Slot->hwndTopLevel;
    Route->HitTest = HTCLIENT;
    Route->Resolved = pwnd && Target;
    Route->Pen = Source->Pen;
    Route->Touched = Slot->Touching;
}

/*
 * Returns TRUE when a hovering pen or finger has left its window, which ends the pointer. The contact then starts a
 * new one in a second call with StartOnly, which leaves the contacts alone that the first call has already handled.
 */
static
BOOLEAN
PointerUpdateSlots(
    _Inout_ PPOINTER_TOUCH_SOURCE Source,
    _In_reads_(Count) const TOUCH_CONTACT *Contacts,
    _In_ ULONG Count,
    _In_ BOOLEAN StartOnly)
{
    PPOINTER_TOUCH_SLOT Slot, Free;
    ULONG Contact, Index;
    BOOLEAN Moved = FALSE;
    POINT Pt;

    for (Contact = 0; Contact < Count; Contact++)
    {
        Slot = NULL;
        Free = NULL;
        for (Index = 0; Index < Source->Capacity; Index++)
        {
            if (Source->Slots[Index].Active && Source->Slots[Index].ContactId == Contacts[Contact].ContactId)
            {
                Slot = &Source->Slots[Index];
                break;
            }
            if (!Source->Slots[Index].Active && !Free)
                Free = &Source->Slots[Index];
        }

        if (!Slot)
        {
            if ((Contacts[Contact].InContact || Contacts[Contact].InRange) && Free && PointerAllocateTouchId(&Free->PointerId))
                PointerStartSlot(Source, Free, &Contacts[Contact]);
            continue;
        }
        if (StartOnly || Slot->Event != PointerEventNone)
            continue;

        PointerMapToScreen(&Contacts[Contact], &Pt);
        if (!Slot->Touching && (Contacts[Contact].InContact || Contacts[Contact].InRange) &&
            PointerHoverWindow(Source, Pt) != Slot->hwndHover)
        {
            PointerEndSlot(Slot);
            Moved = TRUE;
            continue;
        }
        Slot->Pt = Pt;
        Slot->Confidence = Contacts[Contact].Confidence;
        Slot->Detail = Contacts[Contact].Detail;
        if (Contacts[Contact].InContact)
        {
            Slot->Event = Slot->Touching ? PointerEventUpdate : PointerEventDown;
            if (!Slot->Touching)
            {
                Slot->Touching = TRUE;
                PointerCountContact(Source, Slot);
            }
            PointerTouchRoute(Slot->PointerId)->Touched = TRUE;
        }
        else if (Contacts[Contact].InRange)
        {
            Slot->Event = Slot->Touching ? PointerEventUp : PointerEventUpdate;
            Slot->Touching = FALSE;
        }
        else
        {
            PointerEndSlot(Slot);
        }
    }

    for (Index = 0; Index < Source->Capacity && !StartOnly; Index++)
    {
        Slot = &Source->Slots[Index];
        if (Slot->Active && Slot->Event == PointerEventNone)
        {
            for (Contact = 0; Contact < Count && Contacts[Contact].ContactId != Slot->ContactId; Contact++)
                ;
            if (Contact == Count)
                PointerEndSlot(Slot);
        }
    }
    return Moved;
}

VOID
NTAPI
PointerProcessTouchFrame(
    _Inout_ PPOINTER_TOUCH_SOURCE Source,
    _In_reads_(Count) const TOUCH_CONTACT *Contacts,
    _In_ ULONG Count)
{
    if (PointerUpdateSlots(Source, Contacts, Count, FALSE))
    {
        PointerCommitFrame(Source, FALSE);
        PointerUpdateSlots(Source, Contacts, Count, TRUE);
    }
    PointerCommitFrame(Source, FALSE);
    PointerUpdateRange(Source);
}

VOID
FASTCALL
co_PointerRouteMessage(
    _In_ PTHREADINFO pti,
    _Inout_ MSG *Msg,
    _In_ LONG_PTR ExtraInfo)
{
    PPOINTER_ROUTE Route;
    USHORT HitTest = HTCLIENT;
    UINT32 PointerId;
    PWND pwnd;
    POINT Pt;

    if ((Msg->message < WM_POINTERUPDATE || Msg->message > WM_POINTERLEAVE) &&
        Msg->message != WM_POINTERWHEEL && Msg->message != WM_POINTERHWHEEL)
    {
        return;
    }
    PointerId = GET_POINTERID_WPARAM(Msg->wParam);
    if (PointerId == POINTER_MOUSE_ID)
    {
        const POINTER_FRAME *Frame = PointerFindFrame(ExtraInfo);

        if (Frame && Frame->Mouse)
        {
            pti->MessageQueue->ExtraInfo = Frame->Mouse->ExtraInfo;
            pti->MessageQueue->PointerExtraInfo = ExtraInfo;
        }
        return;
    }
    Route = PointerTouchRoute(PointerId);
    if (!Route || !PointerFindFrame(ExtraInfo))
        return;

    if (Msg->message == WM_POINTERENTER && !Route->Resolved)
    {
        Pt.x = GET_X_LPARAM(Msg->lParam);
        Pt.y = GET_Y_LPARAM(Msg->lParam);
        pwnd = co_WinPosWindowFromPoint(NULL, &Pt, &HitTest, FALSE);
        if (!pwnd || pwnd->head.pti->MessageQueue != pti->MessageQueue)
        {
            pwnd = ValidateHwndNoErr(Msg->hwnd);
            HitTest = HTCLIENT;
        }
        Route->hwndTarget = pwnd ? UserHMGetHandle(pwnd) : Msg->hwnd;
        Route->HitTest = HitTest;
        Route->Resolved = TRUE;
    }

    if (Route->Resolved)
    {
        Msg->hwnd = Route->hwndTarget;
        if (Route->HitTest != HTCLIENT)
        {
            switch (Msg->message)
            {
                case WM_POINTERDOWN:
                    Msg->message = WM_NCPOINTERDOWN;
                    Msg->wParam = MAKEWPARAM(PointerId, Route->HitTest);
                    break;
                case WM_POINTERUPDATE:
                    Msg->message = WM_NCPOINTERUPDATE;
                    Msg->wParam = MAKEWPARAM(PointerId, Route->HitTest);
                    break;
                case WM_POINTERUP:
                    Msg->message = WM_NCPOINTERUP;
                    Msg->wParam = MAKEWPARAM(PointerId, Route->HitTest);
                    break;
                default:
                    break;
            }
        }
    }

    pti->MessageQueue->ExtraInfo = ExtraInfo;
    pti->MessageQueue->PointerExtraInfo = ExtraInfo;
}

static
VOID
PointerSendMouse(
    _In_ POINT Pt,
    _In_ DWORD Flags,
    _In_ DWORD Data,
    _In_ UINT32 PointerId)
{
    LONG Width = max(UserGetSystemMetrics(SM_CXSCREEN), 1);
    LONG Height = max(UserGetSystemMetrics(SM_CYSCREEN), 1);
    PPOINTER_ROUTE Route = PointerTouchRoute(PointerId);
    BOOLEAN Pen = Route && Route->Pen;
    MOUSEINPUT Input;

    Pt.x = min(max(Pt.x, 0), Width - 1);
    Pt.y = min(max(Pt.y, 0), Height - 1);
    RtlZeroMemory(&Input, sizeof(Input));
    Input.dx = (LONG)((((LONGLONG)Pt.x << 16) + Width - 1) / Width);
    Input.dy = (LONG)((((LONGLONG)Pt.y << 16) + Height - 1) / Height);
    Input.mouseData = Data;
    Input.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | Flags;
    if (!PointerCallerHasInput())
    {
        /* The window handles its message after a switch to another desktop. Only a button that it holds is let go. */
        Input.dwFlags = Flags & (MOUSEEVENTF_LEFTUP | MOUSEEVENTF_RIGHTUP);
        if (!Input.dwFlags || !Route ||
            (Route->PromotionState != PointerPromotionLeftDrag && Route->PromotionState != PointerPromotionRightDrag))
        {
            return;
        }
    }
    Input.dwExtraInfo = (Pen ? POINTER_PEN_EXTRA_INFO : POINTER_TOUCH_EXTRA_INFO) | (PointerId & POINTER_TOUCH_EXTRA_ID_MASK);
    UserSendTouchMouseInput(&Input, Pen ? IMDT_PEN : IMDT_TOUCH);
}

static
BOOLEAN
PointerCanScroll(
    _In_ PWND Wnd,
    _In_ BOOLEAN Vertical)
{
    PSBDATA Data;

    if (!(Wnd->style & (Vertical ? WS_VSCROLL : WS_HSCROLL)) || !Wnd->pSBInfo)
        return FALSE;
    Data = Vertical ? &Wnd->pSBInfo->Vert : &Wnd->pSBInfo->Horz;
    return (LONGLONG)Data->posMax - Data->posMin + 1 > max(Data->page, 1);
}

BOOLEAN
FASTCALL
PointerCanPan(
    _In_ PWND Wnd,
    _In_ BOOLEAN Vertical)
{
    for (; Wnd; Wnd = Wnd->spwndParent)
    {
        if (PointerCanScroll(Wnd, Vertical))
            return TRUE;
        if (!(Wnd->style & WS_CHILD))
            break;
    }
    return FALSE;
}

VOID
FASTCALL
PointerBeginPan(
    _In_ UINT32 PointerId,
    _In_ POINT Pt,
    _In_ BOOLEAN Vertical)
{
    PPOINTER_ROUTE Route = PointerTouchRoute(PointerId);

    if (!Route)
        return;
    Route->PanVertical = Vertical;
    Route->PanLast = Pt;
    Route->PanRemainder = 0;
}

static
VOID
PointerPan(
    _Inout_ PPOINTER_ROUTE Route,
    _In_ POINT Pt,
    _In_ UINT32 PointerId)
{
    LONG Lines = (gspv.iWheelScrollLines > 0 && gspv.iWheelScrollLines <= 100) ? gspv.iWheelScrollLines : 3;
    LONG Step = Lines * ((gpsi && gpsi->cySysFontChar > 0) ? gpsi->cySysFontChar : 16);

    ASSERT(Step > 0);

    /* A finger moving up or left brings what lies below or to the right into view, like the wheel turned toward the user */
    Route->PanRemainder += Route->PanVertical ? Route->PanLast.y - Pt.y : Route->PanLast.x - Pt.x;
    Route->PanLast = Pt;
    while (Route->PanRemainder >= Step || Route->PanRemainder <= -Step)
    {
        LONG Sign = Route->PanRemainder > 0 ? 1 : -1;

        if (Route->PanVertical)
            PointerSendMouse(Pt, MOUSEEVENTF_WHEEL, (DWORD)(-Sign * WHEEL_DELTA), PointerId);
        else
            PointerSendMouse(Pt, MOUSEEVENTF_HWHEEL, (DWORD)(Sign * WHEEL_DELTA), PointerId);
        Route->PanRemainder -= Sign * Step;
    }
}

VOID
FASTCALL
PointerContinuePan(
    _In_ PWND Wnd,
    _In_ UINT32 PointerId,
    _In_ POINT Pt)
{
    PPOINTER_ROUTE Route = PointerTouchRoute(PointerId);

    if (Route && PointerCanPan(Wnd, Route->PanVertical))
        PointerPan(Route, Pt, PointerId);
}

static
POINT
PointerTapPoint(
    _In_ PWND Wnd,
    _In_ POINT Pt,
    _In_ DWORD Time)
{
    ULONG Dpi = (gpsi && gpsi->dmLogPixels) ? gpsi->dmLogPixels : 96;
    LONG Tolerance = (LONG)((POINTER_DOUBLE_TAP_TOLERANCE * Dpi + 48) / 96);
    HWND hwnd = UserHMGetHandle(Wnd);

    ASSERT(Tolerance > 0);
    ASSERT(UserIsEnteredExclusive());

    /* A second tap near the first one in the same window lands where the first one did, so it makes a double click */
    if (gLastTapWindow == hwnd && (Time - gLastTapTime) < (ULONG)gspv.iDblClickTime &&
        abs(Pt.x - gLastTapPoint.x) <= Tolerance && abs(Pt.y - gLastTapPoint.y) <= Tolerance)
    {
        Pt = gLastTapPoint;
    }
    gLastTapWindow = hwnd;
    gLastTapPoint = Pt;
    gLastTapTime = Time;
    return Pt;
}

static
VOID
PointerPostSinkMouse(
    _In_ PWND Window,
    _In_ UINT Message,
    _In_ WPARAM wParam,
    _In_ POINT Pt,
    _In_ DWORD Time,
    _In_ LONG_PTR ExtraInfo,
    _In_ const INPUT_MESSAGE_SOURCE *Source)
{
    PTHREADINFO pti = Window->head.pti;
    BOOLEAN Wheel = Message == WM_MOUSEWHEEL || Message == WM_MOUSEHWHEEL;
    PUSER_MESSAGE Last;
    MSG Msg;

    Msg.hwnd = UserHMGetHandle(Window);
    Msg.message = Message;
    Msg.wParam = wParam;
    Msg.lParam = Wheel ? MAKELPARAM(Pt.x, Pt.y)
                       : MAKELPARAM(Pt.x - Window->rcClient.left, Pt.y - Window->rcClient.top);
    Msg.time = Time;
    Msg.pt = Pt;
    Last = Message == WM_MOUSEMOVE ? MsqLastPostedMessage(pti, Msg.hwnd, WM_MOUSEMOVE) : NULL;
    if (Last)
    {
        Last->Msg = Msg;
        Last->ExtraInfo = ExtraInfo;
        Last->Source = *Source;
        return;
    }
    /* TODO: double clicks for a class with CS_DBLCLKS */
    MsqPostMessageEx(pti, &Msg, FALSE, Message == WM_MOUSEMOVE ? QS_MOUSEMOVE : QS_MOUSEBUTTON, 0, ExtraInfo, Source);
}

/* The default handling of a mouse pointer message is the mouse message it stands for */
static
VOID
PointerPromoteMouse(
    _In_ PWND Window)
{
    PTHREADINFO pti = PsGetCurrentThreadWin32Thread();
    const POINTER_INFO *Info;
    PPOINTER_FRAME Frame;

    ASSERT(UserIsEnteredExclusive());
    Frame = (pti && pti->MessageQueue) ? PointerFindFrame(pti->MessageQueue->PointerExtraInfo) : NULL;
    if (!Frame || !Frame->Mouse || Frame->Mouse->Promoted)
        return;
    Info = &Frame->Info[0].pointerInfo;
    if (Info->hwndTarget != UserHMGetHandle(Window))
        return;
    Frame->Mouse->Promoted = TRUE;
    if ((Info->pointerFlags & POINTER_FLAG_DOWN) && gMouseSink.Window == Info->hwndTarget && gMouseSink.Held)
        gMouseSink.Promoted = TRUE;
    PointerPostSinkMouse(Window, Frame->Mouse->Message, Frame->Mouse->wParam, Info->ptPixelLocation, Info->dwTime,
                         Frame->Mouse->ExtraInfo, &Frame->Mouse->Source);
}

static
VOID
PointerMouseButton(
    _In_ const MSG *Msg,
    _Out_ WORD *Button,
    _Out_ BOOLEAN *Down)
{
    *Down = Msg->message == WM_LBUTTONDOWN || Msg->message == WM_RBUTTONDOWN || Msg->message == WM_MBUTTONDOWN ||
            Msg->message == WM_XBUTTONDOWN;
    switch (Msg->message)
    {
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
            *Button = MK_LBUTTON;
            break;
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
            *Button = MK_RBUTTON;
            break;
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
            *Button = MK_MBUTTON;
            break;
        case WM_XBUTTONDOWN:
        case WM_XBUTTONUP:
            *Button = GET_XBUTTON_WPARAM(Msg->wParam) == XBUTTON1 ? MK_XBUTTON1 : MK_XBUTTON2;
            break;
        default:
            *Button = 0;
            break;
    }
}

static
VOID
PointerPostMouseFrame(
    _In_ PWND Window,
    _In_ const MSG *Msg,
    _In_ WORD Buttons,
    _In_ WORD Button,
    _In_ BOOLEAN Down,
    _In_ LONG_PTR ExtraInfo)
{
    static const struct
    {
        WORD Button;
        POINTER_FLAGS Flag;
        POINTER_BUTTON_CHANGE_TYPE Down;
    } Map[] =
    {
        { MK_LBUTTON, POINTER_FLAG_FIRSTBUTTON, POINTER_CHANGE_FIRSTBUTTON_DOWN },
        { MK_RBUTTON, POINTER_FLAG_SECONDBUTTON, POINTER_CHANGE_SECONDBUTTON_DOWN },
        { MK_MBUTTON, POINTER_FLAG_THIRDBUTTON, POINTER_CHANGE_THIRDBUTTON_DOWN },
        { MK_XBUTTON1, POINTER_FLAG_FOURTHBUTTON, POINTER_CHANGE_FOURTHBUTTON_DOWN },
        { MK_XBUTTON2, POINTER_FLAG_FIFTHBUTTON, POINTER_CHANGE_FIFTHBUTTON_DOWN },
    };
    ULONG Dpi = (gpsi && gpsi->dmLogPixels) ? gpsi->dmLogPixels : 96, Index;
    BOOLEAN Wheel = Msg->message == WM_MOUSEWHEEL || Msg->message == WM_MOUSEHWHEEL;
    POINTER_FLAGS Flags = POINTER_FLAG_INRANGE | POINTER_FLAG_HASTRANSFORM;
    PPOINTER_MOUSE_INPUT Mouse;
    PPOINTER_FRAME Frame, Old;
    PUSER_MESSAGE Last;
    POINTER_INFO *Info;
    MSG Pointer;

    Frame = ExAllocatePoolWithTag(PagedPool, sizeof(*Frame) + sizeof(ULONG) + sizeof(*Mouse), USERTAG_HIDDATA);
    if (!Frame)
        return;
    RtlZeroMemory(Frame, sizeof(*Frame) + sizeof(ULONG) + sizeof(*Mouse));
    C_ASSERT(sizeof(*Frame) % TYPE_ALIGNMENT(POINTER_MOUSE_INPUT) == 0);
    Mouse = (PPOINTER_MOUSE_INPUT)(Frame + 1);
    Frame->Mouse = Mouse;
    Frame->ContactIds = (PULONG)(Mouse + 1);
    Frame->Count = 1;
    if (++gPointerFrameId == 0)
        gPointerFrameId = 1;
    Frame->FrameId = gPointerFrameId;

    Info = &Frame->Info[0].pointerInfo;
    for (Index = 0; Index < RTL_NUMBER_OF(Map); Index++)
    {
        if (Buttons & Map[Index].Button)
            Flags |= Map[Index].Flag;
        if (Button == Map[Index].Button)
            Info->ButtonChangeType = Map[Index].Down + (Down ? 0 : 1);
    }
    if (!gMouseSink.Promoted)
        Flags |= POINTER_FLAG_PRIMARY;
    if (Buttons & POINTER_MOUSE_BUTTONS)
        Flags |= POINTER_FLAG_INCONTACT;

    Pointer.message = WM_POINTERUPDATE;
    if (Wheel)
    {
        Pointer.message = Msg->message == WM_MOUSEWHEEL ? WM_POINTERWHEEL : WM_POINTERHWHEEL;
        Flags |= Msg->message == WM_MOUSEWHEEL ? POINTER_FLAG_WHEEL : POINTER_FLAG_HWHEEL;
        Info->InputData = GET_WHEEL_DELTA_WPARAM(Msg->wParam);
    }
    else if (Button && Down && !(Buttons & POINTER_MOUSE_BUTTONS & ~Button))
    {
        Pointer.message = WM_POINTERDOWN;
        Flags |= POINTER_FLAG_DOWN;
    }
    else if (Button && !Down && !(Buttons & POINTER_MOUSE_BUTTONS))
    {
        Pointer.message = WM_POINTERUP;
        Flags |= POINTER_FLAG_UP;
    }
    else
    {
        Flags |= POINTER_FLAG_UPDATE;
    }

    Info->pointerType = PT_MOUSE;
    Info->pointerId = POINTER_MOUSE_ID;
    Info->frameId = Frame->FrameId;
    Info->pointerFlags = Flags;
    Info->sourceDevice = INVALID_HANDLE_VALUE;
    Info->hwndTarget = UserHMGetHandle(Window);
    Info->ptPixelLocation = Msg->pt;
    Info->ptPixelLocationRaw = Msg->pt;
    Info->ptHimetricLocation.x = PointerToHimetric(Msg->pt.x, UserGetSystemMetrics(SM_CXVIRTUALSCREEN), Dpi);
    Info->ptHimetricLocation.y = PointerToHimetric(Msg->pt.y, UserGetSystemMetrics(SM_CYVIRTUALSCREEN), Dpi);
    Info->ptHimetricLocationRaw = Info->ptHimetricLocation;
    Info->dwTime = Msg->time;
    Info->historyCount = 1;
    Info->dwKeyStates = Buttons;
    Info->PerformanceCount = KeQueryPerformanceCounter(NULL).QuadPart;

    Mouse->Message = Msg->message;
    Mouse->wParam = MAKEWPARAM(Buttons, HIWORD(Msg->wParam));
    Mouse->ExtraInfo = ExtraInfo;
    Mouse->Source = gMouseInputSource;
    RtlCopyMemory(Mouse->Transform, gMouseSink.Transform, sizeof(Mouse->Transform));

    Old = gPointerFrames[Frame->FrameId % POINTER_FRAME_HISTORY];
    gPointerFrames[Frame->FrameId % POINTER_FRAME_HISTORY] = Frame;
    if (Old)
        ExFreePoolWithTag(Old, USERTAG_HIDDATA);

    Pointer.hwnd = Info->hwndTarget;
    Pointer.wParam = MAKEWPARAM(POINTER_MOUSE_ID, Wheel ? HIWORD(Msg->wParam) : LOWORD(Flags));
    Pointer.lParam = MAKELPARAM(Msg->pt.x, Msg->pt.y);
    Pointer.time = Msg->time;
    Pointer.pt = Msg->pt;
    gMouseSink.LastFrameId = Frame->FrameId;
    gMouseSink.LastFlags = LOWORD(Flags);
    if (Msg->message == WM_MOUSEMOVE)
        gMouseSink.Entered = TRUE;

    if (DelegatePointer(Window, &Pointer, Frame->FrameId, &gMouseInputSource))
        return;

    /* TODO: the history of the moves that are merged here */
    Last = (Pointer.message == WM_POINTERUPDATE && !Button)
               ? MsqLastPostedMessage(Window->head.pti, Pointer.hwnd, WM_POINTERUPDATE) : NULL;
    if (Last)
    {
        const POINTER_FRAME *Merged = PointerFindFrame(Last->ExtraInfo);

        if (Merged && Merged->Info[0].pointerInfo.ButtonChangeType == POINTER_CHANGE_NONE)
        {
            Last->Msg = Pointer;
            Last->ExtraInfo = Frame->FrameId;
            Last->Source = gMouseInputSource;
            return;
        }
    }
    MsqPostMessageEx(Window->head.pti, &Pointer, FALSE, QS_POINTER, 0, Frame->FrameId, &gMouseInputSource);
}

static
VOID
PointerLeaveSink(VOID)
{
    PWND Window = gMouseSink.Entered ? ValidateHwndNoErr(gMouseSink.Window) : NULL;
    MSG Msg;

    if (Window)
    {
        Msg.hwnd = gMouseSink.Window;
        Msg.message = WM_POINTERLEAVE;
        Msg.wParam = MAKEWPARAM(POINTER_MOUSE_ID, gMouseSink.LastFlags);
        Msg.lParam = 0;
        Msg.time = EngGetTickCount32();
        Msg.pt = gpsi->ptCursor;
        if (!DelegatePointer(Window, &Msg, gMouseSink.LastFrameId, &gMouseInputSource))
            MsqPostMessageEx(Window->head.pti, &Msg, FALSE, QS_POINTER, 0, gMouseSink.LastFrameId, NULL);
    }
    RtlZeroMemory(&gMouseSink, sizeof(gMouseSink));
}

/* Looks from the window under the mouse up to its top-level window, as a topmost target covers the child windows */
static
HWND
PointerFindSink(
    _In_ PWND TopLevel,
    _In_ PWND Window,
    _In_ POINT Pt,
    _Out_ PWND *Source,
    _Out_writes_(16) FLOATL *Transform)
{
    FLOATL Matrix[16];
    HWND Sink = NULL, Hit;
    PWND Current;
    LONG X, Y;

    *Source = NULL;
    for (Current = Window; Current; Current = Current->spwndParent)
    {
        if (RECTL_bPointInRect(&Current->rcClient, Pt.x, Pt.y))
        {
            X = Pt.x - Current->rcClient.left;
            Y = Pt.y - Current->rcClient.top;
            if (IntDCompositionInputFromPoint(UserHMGetHandle(Current), TRUE, X, Y, &Hit, Matrix) ||
                (Current == Window && IntDCompositionInputFromPoint(UserHMGetHandle(Current), FALSE, X, Y, &Hit, Matrix)))
            {
                Sink = Hit;
                *Source = Current;
                RtlCopyMemory(Transform, Matrix, sizeof(Matrix));
            }
        }
        if (Current == TopLevel)
            break;
    }
    return Sink;
}

/* Adds the place of the client area on the screen to a matrix that ends at the client area */
static
VOID
PointerTransformToScreen(
    _Inout_updates_(16) FLOATL *Matrix,
    _In_ PWND Window)
{
    const LONG Origin[2] = { Window->rcClient.left, Window->rcClient.top };
    FLOATOBJ Value;
    ULONG Row, Column;

    for (Row = 0; Row < 4; Row++)
    {
        for (Column = 0; Column < 2; Column++)
        {
            FLOATOBJ_SetFloat(&Value, Matrix[Row * 4 + 3]);
            FLOATOBJ_MulLong(&Value, Origin[Column]);
            FLOATOBJ_AddFloat(&Value, Matrix[Row * 4 + Column]);
            Matrix[Row * 4 + Column] = FLOATOBJ_GetFloat(&Value);
        }
    }
}

/* The sink that gets the mouse at Pt, or NULL. Changes nothing; hwnd also names a sink that is going away. */
static
PWND
PointerSinkAtMouse(
    _In_opt_ PWND TopLevel,
    _In_opt_ PWND Window,
    _In_ POINT Pt,
    _Out_ HWND *hwnd,
    _Out_ PWND *Source,
    _Out_writes_(16) FLOATL *Transform)
{
    PWND Sink;

    *hwnd = NULL;
    *Source = NULL;
    if (IntGetCaptureWindow())
        return NULL;

    if (Window && TopLevel && !(TopLevel->style & WS_DISABLED))
        *hwnd = PointerFindSink(TopLevel, Window, Pt, Source, Transform);
    if (gMouseSink.Held && *hwnd != gMouseSink.Window && ValidateHwndNoErr(gMouseSink.Window))
    {
        *hwnd = gMouseSink.Window;
        *Source = ValidateHwndNoErr(gMouseSink.Source);
    }
    else if (*hwnd)
    {
        PointerTransformToScreen(Transform, *Source);
    }
    Sink = *hwnd ? ValidateHwndNoErr(*hwnd) : NULL;
    if (Sink && ((Sink->head.pti->TIF_flags & TIF_INCLEANUP) || (Sink->head.pti->MessageQueue->QF_flags & QF_INDESTROY)))
        Sink = NULL;
    return Sink;
}

/*
 * Hands mouse input to the input sink of the composition visual at the mouse. With ppiOnly, input that neither
 * that sink nor, without one, Window would give to this program is suppressed, and nothing is changed.
 */
POINTER_SINK_RESULT
FASTCALL
co_PointerMouseToSink(
    _In_opt_ PWND TopLevel,
    _In_opt_ PWND Window,
    _In_ const MSG *Msg,
    _In_ LONG_PTR ExtraInfo,
    _In_opt_ PPROCESSINFO ppiOnly)
{
    PTHREADINFO pti = PsGetCurrentThreadWin32Thread(), ptiSink;
    WORD Buttons = LOWORD(IntGetSysCursorInfo()->ButtonsDown), Button;
    PWND Sink = NULL, Source = NULL, Target;
    FLOATL Transform[16];
    USER_REFERENCE_ENTRY Ref;
    BOOLEAN Down;
    HWND hwnd = NULL;

    ASSERT(UserIsEnteredExclusive());
    /* Looked up once: the compositor can take its targets away at any time */
    if (gMouseSink.Window || IntDCompositionHasInputRegions())
        Sink = PointerSinkAtMouse(TopLevel, Window, Msg->pt, &hwnd, &Source, Transform);
    Target = Sink ? Sink : Window;
    if (ppiOnly && (!Target || Target->head.pti->ppi != ppiOnly))
        return PointerSinkSuppressed;

    PointerMouseButton(Msg, &Button, &Down);
    if (gMouseSink.Window && (!Sink || gMouseSink.Window != hwnd))
        PointerLeaveSink();
    if (!Sink)
        return PointerSinkNone;

    ptiSink = Sink->head.pti;
    if (gMouseSink.Window != hwnd || !gMouseSink.Held || (Source && UserHMGetHandle(Source) != gMouseSink.Source))
    {
        gMouseSink.Window = hwnd;
        gMouseSink.Source = Source ? UserHMGetHandle(Source) : NULL;
        RtlCopyMemory(gMouseSink.Transform, Transform, sizeof(Transform));
    }
    if (Button && Down)
        gMouseSink.Held = TRUE;

    if (ptiSink->MouseInPointerEnabled || ptiSink->ppi->MouseInPointerEnabled)
    {
        PointerPostMouseFrame(Sink, Msg, Buttons, Button, Down, ExtraInfo);
    }
    else
    {
        PointerPostSinkMouse(Sink, Msg->message, MAKEWPARAM(Buttons, HIWORD(Msg->wParam)), Msg->pt, Msg->time,
                             ExtraInfo, &gMouseInputSource);
    }
    if (!(Buttons & POINTER_MOUSE_BUTTONS))
    {
        gMouseSink.Held = FALSE;
        gMouseSink.Promoted = FALSE;
    }

    if (Button && Down && Source)
    {
        IntSetLastInputProcess(ptiSink->ppi);
        Source = IntGetNonChildAncestor(Source);
        if (Source && !UserIsDesktopWindow(Source))
        {
            pti->TIF_flags |= TIF_ALLOWFOREGROUNDACTIVATE;
            UserRefObjectCo(Source, &Ref);
            co_IntMouseActivateWindow(Source);
            UserDerefObjectCo(Source);
        }
    }
    return PointerSinkTaken;
}

BOOLEAN
FASTCALL
PointerHasFrame(
    _In_ PTHREADINFO pti,
    _In_ UINT32 PointerId)
{
    PPOINTER_FRAME Frame = pti->MessageQueue ? PointerFindFrame(pti->MessageQueue->PointerExtraInfo) : NULL;

    return Frame && PointerFindInFrame(Frame, PointerId);
}

/*
 * A window that delegates its input gets what the other thread passes on. When the beginning of a contact is not
 * among that, the end of it is a click of the mouse and no pointer message. Returns FALSE for such a message.
 */
BOOLEAN
FASTCALL
PointerSeenByWindow(
    _In_ PTHREADINFO pti,
    _In_ const MSG *Msg,
    _In_ LONG_PTR ExtraInfo,
    _In_ BOOLEAN Remove)
{
    UINT32 PointerId = GET_POINTERID_WPARAM(Msg->wParam);
    PPOINTER_ROUTE Route = PointerTouchRoute(PointerId);
    POINT Pt;

    ASSERT(UserIsEnteredExclusive());
    if (!Route || PointerId == POINTER_MOUSE_ID)
        return TRUE;
    if (Msg->message != WM_POINTERUP && Msg->message != WM_POINTERLEAVE)
    {
        if (Remove)
            Route->Seen = TRUE;
        return TRUE;
    }
    if (Route->Seen)
        return TRUE;

    if (!Remove)
        MsqRemovePassedMessage(pti, Msg, ExtraInfo);
    if (!Route->Clicked && Route->Touched)
    {
        Route->Clicked = TRUE;
        Pt.x = GET_X_LPARAM(Msg->lParam);
        Pt.y = GET_Y_LPARAM(Msg->lParam);
        PointerSendMouse(Pt, MOUSEEVENTF_LEFTDOWN, 0, PointerId);
        PointerSendMouse(Pt, MOUSEEVENTF_LEFTUP, 0, PointerId);
    }
    return FALSE;
}

BOOL
FASTCALL
PointerGetInputTransform(
    _In_ UINT32 PointerId,
    _Out_ INPUT_TRANSFORM *Transform)
{
    PTHREADINFO pti = PsGetCurrentThreadWin32Thread();
    PPOINTER_FRAME Frame;

    ASSERT(UserIsEntered());
    Frame = (pti && pti->MessageQueue) ? PointerFindFrame(pti->MessageQueue->PointerExtraInfo) : NULL;
    if (!Frame || !PointerFindInFrame(Frame, PointerId))
    {
        EngSetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!Frame->Mouse)
    {
        EngSetLastError(ERROR_NO_DATA);
        return FALSE;
    }
    C_ASSERT(sizeof(*Transform) == sizeof(Frame->Mouse->Transform));
    RtlCopyMemory(Transform, Frame->Mouse->Transform, sizeof(*Transform));
    return TRUE;
}

/* A contact that has just come down has no window yet, only the place where it touches */
static
BOOLEAN
PointerBelongsToWindow(
    _In_ PWND Wnd,
    _In_ const POINTER_TOUCH_INFO *Info)
{
    PPOINTER_ROUTE Route = PointerTouchRoute(Info->pointerInfo.pointerId);
    PWND TopLevel;

    if (!Route)
        return FALSE;
    if (Route->Resolved)
        return Route->hwndTarget == UserHMGetHandle(Wnd) && Route->HitTest == HTCLIENT;
    TopLevel = ValidateHwndNoErr(Route->hwndTarget);
    return TopLevel && RECTL_bPointInRect(&Wnd->rcClient, Info->pointerInfo.ptPixelLocation.x, Info->pointerInfo.ptPixelLocation.y) &&
           IntInputWindowFromPoint(TopLevel, Info->pointerInfo.ptPixelLocation.x, Info->pointerInfo.ptPixelLocation.y) == Wnd;
}

/* A finger over the surface is neither a click, a gesture nor a contact of WM_TOUCH */
static
BOOLEAN
PointerHovers(
    _In_ const POINTER_TOUCH_INFO *Info)
{
    return !(Info->pointerInfo.pointerFlags & (POINTER_FLAG_INCONTACT | POINTER_FLAG_UP));
}

static
VOID
PointerFillTouchPoint(
    _In_ const POINTER_TOUCH_INFO *Info,
    _Out_ PROS_TOUCH_POINT Point)
{
    POINTER_FLAGS Flags = Info->pointerInfo.pointerFlags;

    RtlZeroMemory(Point, sizeof(*Point));
    Point->X = Info->pointerInfo.ptPixelLocation.x * 100;
    Point->Y = Info->pointerInfo.ptPixelLocation.y * 100;
    Point->Source = HandleToUlong(Info->pointerInfo.sourceDevice);
    Point->Id = Info->pointerInfo.pointerId;
    Point->Time = Info->pointerInfo.dwTime;
    Point->Mask = TOUCHINPUTMASKF_TIMEFROMSYSTEM;
    if (Flags & POINTER_FLAG_DOWN)
        Point->Flags = TOUCHEVENTF_DOWN;
    else if (Flags & POINTER_FLAG_UP)
        Point->Flags = TOUCHEVENTF_UP;
    else
        Point->Flags = TOUCHEVENTF_MOVE;
    if (Flags & POINTER_FLAG_INRANGE)
        Point->Flags |= TOUCHEVENTF_INRANGE;
    if (Flags & POINTER_FLAG_PRIMARY)
        Point->Flags |= TOUCHEVENTF_PRIMARY;
    if (!(Flags & POINTER_FLAG_CONFIDENCE))
        Point->Flags |= TOUCHEVENTF_PALM;
    if (Info->touchMask & TOUCH_MASK_CONTACTAREA)
    {
        Point->Mask |= TOUCHINPUTMASKF_CONTACTAREA;
        Point->Width = (Info->rcContact.right - Info->rcContact.left) * 100;
        Point->Height = (Info->rcContact.bottom - Info->rcContact.top) * 100;
    }
}

/* One message tells about all contacts of the frame in the window */
static
VOID
PointerPostTouch(
    _In_ PWND Wnd,
    _In_ PPOINTER_FRAME Frame,
    _In_ const POINTER_TOUCH_INFO *Info,
    _In_ ULONG RegisteredFlags)
{
    PROS_TOUCH_POINT Points;
    ULONG Index, Count = 0;

    ASSERT(Info >= Frame->Info && Info < Frame->Info + Frame->Count);
    if (Frame->Delivered[Info - Frame->Info])
        return;
    Points = ExAllocatePoolWithTag(PagedPool, Frame->Count * sizeof(*Points), USERTAG_HIDDATA);
    if (!Points)
        return;
    for (Index = 0; Index < Frame->Count; Index++)
    {
        if (Frame->Delivered[Index] || PointerHovers(&Frame->Info[Index]) ||
            (&Frame->Info[Index] != Info && !PointerBelongsToWindow(Wnd, &Frame->Info[Index])))
        {
            continue;
        }
        Frame->Delivered[Index] = TRUE;
        if ((RegisteredFlags & TWF_WANTPALM) || (Frame->Info[Index].pointerInfo.pointerFlags & POINTER_FLAG_CONFIDENCE))
            PointerFillTouchPoint(&Frame->Info[Index], &Points[Count++]);
    }
    if (Count)
        UserPostTouchMessage(Wnd, Points, Count, Info->pointerInfo.dwTime);
    ExFreePoolWithTag(Points, USERTAG_HIDDATA);
}

/* TODO: pressing and holding a pen is no right click yet */
static
VOID
PointerPromotePen(
    _In_ UINT Msg,
    _Inout_ PPOINTER_ROUTE Route,
    _In_ const POINTER_PEN_INFO *Info)
{
    POINT Pt = Info->pointerInfo.ptPixelLocation;
    UINT32 PointerId = Info->pointerInfo.pointerId;
    BOOLEAN Right;

    switch (Msg)
    {
        case WM_POINTERDOWN:
        case WM_NCPOINTERDOWN:
            Right = (Info->penFlags & PEN_FLAG_BARREL) != 0;
            Route->PromotionState = Right ? PointerPromotionRightDrag : PointerPromotionLeftDrag;
            PointerSendMouse(Pt, Right ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN, 0, PointerId);
            break;
        case WM_POINTERUPDATE:
        case WM_NCPOINTERUPDATE:
            PointerSendMouse(Pt, 0, 0, PointerId);
            break;
        case WM_POINTERUP:
        case WM_NCPOINTERUP:
            if (Route->PromotionState == PointerPromotionRightDrag)
                PointerSendMouse(Pt, MOUSEEVENTF_RIGHTUP, 0, PointerId);
            else if (Route->PromotionState == PointerPromotionLeftDrag)
                PointerSendMouse(Pt, MOUSEEVENTF_LEFTUP, 0, PointerId);
            Route->PromotionState = PointerPromotionDone;
            break;
    }
}

VOID
FASTCALL
PointerDefWindowProc(
    _In_ PWND Wnd,
    _In_ UINT Msg,
    _In_ WPARAM wParam)
{
    PTHREADINFO pti = PsGetCurrentThreadWin32Thread();
    POINTER_TOUCH_INFO *Info;
    PPOINTER_FRAME Frame;
    PPOINTER_ROUTE Route;
    UINT32 PointerId = GET_POINTERID_WPARAM(wParam);
    BOOLEAN Held, Moved;
    ULONG Touch;
    POINT Pt;

    if (PointerId == POINTER_MOUSE_ID)
    {
        PointerPromoteMouse(Wnd);
        return;
    }
    Route = PointerTouchRoute(PointerId);
    if (!Route || !pti || !pti->MessageQueue)
        return;
    Frame = PointerFindFrame(pti->MessageQueue->ExtraInfo);
    if (!Frame)
        return;
    Info = PointerFindInFrame(Frame, PointerId);
    if (!Info)
        return;
    if (Route->PromotedFrameId == Frame->FrameId && Route->PromotedMessage == Msg)
        return;
    Route->PromotedFrameId = Frame->FrameId;
    Route->PromotedMessage = Msg;

    if (Route->Pen)
    {
        PointerPromotePen(Msg, Route, (const POINTER_PEN_INFO *)Info);
        return;
    }
    if (PointerHovers(Info))
        return;
    if (Msg == WM_POINTERDOWN || Msg == WM_POINTERUPDATE || Msg == WM_POINTERUP)
    {
        Touch = HandleToUlong(UserGetProp(Wnd, AtomTouchWindow, TRUE));
        if (Touch & ROS_TOUCH_REGISTERED)
        {
            PointerPostTouch(Wnd, Frame, Info, Touch);
        }
        else if (UserTrackGesture(Wnd, Frame->Info, Frame->Count, Info))
        {
            Route->PromotionState = PointerPromotionDone;
            return;
        }
    }
    if (!(Info->pointerInfo.pointerFlags & POINTER_FLAG_PRIMARY))
        return;

    Pt = Info->pointerInfo.ptPixelLocation;
    if (Msg == WM_POINTERDOWN || Msg == WM_NCPOINTERDOWN)
    {
        Route->PromotionState = PointerPromotionPending;
        Route->DownPoint = Pt;
        Route->DownTime = Info->pointerInfo.dwTime;
        return;
    }

    Held = (Info->pointerInfo.dwTime - Route->DownTime) >= POINTER_HOLD_TIME;
    Moved = abs(Pt.x - Route->DownPoint.x) > POINTER_HOLD_TOLERANCE ||
            abs(Pt.y - Route->DownPoint.y) > POINTER_HOLD_TOLERANCE;

    if (Msg == WM_POINTERUPDATE || Msg == WM_NCPOINTERUPDATE)
    {
        if (Route->PromotionState == PointerPromotionPending && Moved)
        {
            Route->PromotionState = Held ? PointerPromotionRightDrag : PointerPromotionLeftDrag;
            PointerSendMouse(Route->DownPoint, Held ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN, 0, PointerId);
        }
        if (Route->PromotionState == PointerPromotionLeftDrag || Route->PromotionState == PointerPromotionRightDrag)
            PointerSendMouse(Pt, 0, 0, PointerId);
        return;
    }

    if (Msg != WM_POINTERUP && Msg != WM_NCPOINTERUP)
        return;
    switch (Route->PromotionState)
    {
        case PointerPromotionPending:
            if (Held)
            {
                gLastTapWindow = NULL;
                PointerSendMouse(Route->DownPoint, MOUSEEVENTF_RIGHTDOWN, 0, PointerId);
                PointerSendMouse(Route->DownPoint, MOUSEEVENTF_RIGHTUP, 0, PointerId);
            }
            else
            {
                Pt = PointerTapPoint(Wnd, Route->DownPoint, Route->DownTime);
                PointerSendMouse(Pt, MOUSEEVENTF_LEFTDOWN, 0, PointerId);
                PointerSendMouse(Pt, MOUSEEVENTF_LEFTUP, 0, PointerId);
            }
            break;
        case PointerPromotionLeftDrag:
            PointerSendMouse(Pt, MOUSEEVENTF_LEFTUP, 0, PointerId);
            break;
        case PointerPromotionRightDrag:
            PointerSendMouse(Pt, MOUSEEVENTF_RIGHTUP, 0, PointerId);
            break;
    }
    Route->PromotionState = PointerPromotionDone;
}

BOOL
FASTCALL
PointerGetTouchInfoList(
    _In_ UINT32 PointerId,
    _In_ ULONG PointerType,
    _In_ SIZE_T EntrySize,
    _Inout_ PULONG EntriesCount,
    _Inout_ PULONG PointerCount,
    _Out_ PVOID PointerInfo)
{
    PTHREADINFO pti = PsGetCurrentThreadWin32Thread();
    POINTER_TOUCH_INFO Entry;
    PPOINTER_FRAME Frame;
    PPOINTER_ROUTE Route;
    ULONG Capacity, Entries, Count, Index, Copied = 0;
    SIZE_T CopySize;

    CopySize = PointerType == PT_TOUCH ? sizeof(POINTER_TOUCH_INFO) :
               PointerType == PT_PEN ? sizeof(POINTER_PEN_INFO) : sizeof(POINTER_INFO);
    CopySize = min(CopySize, EntrySize);

    Frame = (pti && pti->MessageQueue) ? PointerFindFrame(pti->MessageQueue->PointerExtraInfo) : NULL;
    if (!Frame || !PointerFindInFrame(Frame, PointerId))
    {
        EngSetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!Frame->Mouse && PointerType != PT_POINTER && PointerType != PointerFindInFrame(Frame, PointerId)->pointerInfo.pointerType)
    {
        EngSetLastError(ERROR_DATATYPE_MISMATCH);
        return FALSE;
    }

    _SEH2_TRY
    {
        Capacity = *(volatile ULONG *)PointerCount;
        Entries = *(volatile ULONG *)EntriesCount;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        EngSetLastError(ERROR_NOACCESS);
        _SEH2_YIELD(return FALSE);
    }
    _SEH2_END;

    if (!Entries || !Capacity)
    {
        EngSetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    Count = (Capacity > 1) ? Frame->Count : 1;
    if (Capacity < Count)
    {
        _SEH2_TRY
        {
            *PointerCount = Count;
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
        }
        _SEH2_END;
        EngSetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }

    _SEH2_TRY
    {
        ProbeForWrite(PointerInfo, EntrySize * Count, 1);
        for (Index = 0; Index < Frame->Count && Copied < Count; Index++)
        {
            if (Count == 1 && Frame->Info[Index].pointerInfo.pointerId != PointerId)
                continue;
            Entry = Frame->Info[Index];
            Route = PointerTouchRoute(Entry.pointerInfo.pointerId);
            if (Route && Route->Resolved)
                Entry.pointerInfo.hwndTarget = Route->hwndTarget;
            RtlZeroMemory((PUCHAR)PointerInfo + Copied * EntrySize, EntrySize);
            RtlCopyMemory((PUCHAR)PointerInfo + Copied * EntrySize, &Entry, CopySize);
            Copied++;
        }
        *EntriesCount = 1;
        *PointerCount = Copied;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        EngSetLastError(ERROR_NOACCESS);
        _SEH2_YIELD(return FALSE);
    }
    _SEH2_END;

    return TRUE;
}

static
LONG
PointerRawValue(
    _In_ const POINTER_TOUCH_INFO *Info,
    _In_ ULONG ContactId,
    _In_ ULONG UsagePage,
    _In_ ULONG Usage)
{
    const POINTER_PEN_INFO *Pen = Info->pointerInfo.pointerType == PT_PEN ? (const POINTER_PEN_INFO *)Info : NULL;

    if (Pen && UsagePage == HID_USAGE_PAGE_DIGITIZER)
    {
        switch (Usage)
        {
            case HID_USAGE_DIGITIZER_TIP_PRESSURE:
                return Pen->pressure;
            case HID_USAGE_DIGITIZER_IN_RANGE:
                return (Pen->pointerInfo.pointerFlags & POINTER_FLAG_INRANGE) != 0;
            case HID_USAGE_DIGITIZER_TIP_SWITCH:
                return (Pen->pointerInfo.pointerFlags & POINTER_FLAG_INCONTACT) && !(Pen->penFlags & PEN_FLAG_ERASER);
            case HID_USAGE_DIGITIZER_BARREL_SWITCH:
                return (Pen->penFlags & PEN_FLAG_BARREL) != 0;
            case HID_USAGE_DIGITIZER_INVERT:
                return (Pen->penFlags & PEN_FLAG_INVERTED) != 0;
            case HID_USAGE_DIGITIZER_ERASER:
                return (Pen->penFlags & PEN_FLAG_ERASER) != 0;
            case HID_USAGE_DIGITIZER_X_TILT:
                return Pen->tiltX;
            case HID_USAGE_DIGITIZER_Y_TILT:
                return Pen->tiltY;
            case HID_USAGE_DIGITIZER_TWIST:
                return Pen->rotation;
        }
        return 0;
    }
    if (UsagePage == HID_USAGE_PAGE_GENERIC)
    {
        switch (Usage)
        {
            case HID_USAGE_GENERIC_X:
                return Info->pointerInfo.ptPixelLocationRaw.x;
            case HID_USAGE_GENERIC_Y:
                return Info->pointerInfo.ptPixelLocationRaw.y;
        }
    }
    else if (UsagePage == HID_USAGE_PAGE_DIGITIZER)
    {
        switch (Usage)
        {
            case HID_USAGE_DIGITIZER_TIP_PRESSURE:
                return (Info->touchMask & TOUCH_MASK_PRESSURE) ? Info->pressure : 0;
            case HID_USAGE_DIGITIZER_IN_RANGE:
                return (Info->pointerInfo.pointerFlags & POINTER_FLAG_INRANGE) != 0;
            case HID_USAGE_DIGITIZER_AZIMUTH:
                return (Info->touchMask & TOUCH_MASK_ORIENTATION) ? Info->orientation : 0;
            case HID_USAGE_DIGITIZER_TIP_SWITCH:
                return (Info->pointerInfo.pointerFlags & POINTER_FLAG_INCONTACT) != 0;
            case HID_USAGE_DIGITIZER_WIDTH:
                return (Info->touchMask & TOUCH_MASK_CONTACTAREA) ? Info->rcContactRaw.right - Info->rcContactRaw.left : 0;
            case HID_USAGE_DIGITIZER_HEIGHT:
                return (Info->touchMask & TOUCH_MASK_CONTACTAREA) ? Info->rcContactRaw.bottom - Info->rcContactRaw.top : 0;
            case HID_USAGE_DIGITIZER_CONTACT_IDENTIFIER:
                return ContactId;
        }
    }
    return 0;
}

BOOL
FASTCALL
PointerGetRawData(
    _In_ UINT32 PointerId,
    _In_ UINT32 PropertiesCount,
    _In_reads_(PropertiesCount) const POINTER_DEVICE_PROPERTY *Properties,
    _Out_writes_(PropertiesCount) PLONG Values)
{
    PTHREADINFO pti = PsGetCurrentThreadWin32Thread();
    POINTER_TOUCH_INFO *Info = NULL;
    PPOINTER_FRAME Frame;
    BOOL Success = TRUE;
    ULONG ContactId;
    UINT32 Index;

    ASSERT(UserIsEntered());
    Frame = (pti && pti->MessageQueue) ? PointerFindFrame(pti->MessageQueue->PointerExtraInfo) : NULL;
    if (Frame)
        Info = PointerFindInFrame(Frame, PointerId);
    if (!Info)
    {
        EngSetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    ASSERT(Info >= Frame->Info && Info < Frame->Info + Frame->Count);
    ContactId = Frame->ContactIds[Info - Frame->Info];

    _SEH2_TRY
    {
        for (Index = 0; Index < PropertiesCount; Index++)
            Values[Index] = PointerRawValue(Info, ContactId, Properties[Index].usagePageId, Properties[Index].usageId);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        EngSetLastError(ERROR_NOACCESS);
        Success = FALSE;
    }
    _SEH2_END;

    return Success;
}

BOOL
FASTCALL
PointerGetCursor(
    _In_ UINT32 PointerId,
    _Out_ PULONG Cursor)
{
    PTHREADINFO pti = PsGetCurrentThreadWin32Thread();
    const POINTER_TOUCH_INFO *Info;
    PPOINTER_FRAME Frame;

    Frame = (pti && pti->MessageQueue) ? PointerFindFrame(pti->MessageQueue->PointerExtraInfo) : NULL;
    Info = Frame && !Frame->Mouse ? PointerFindInFrame(Frame, PointerId) : NULL;
    if (!Info)
    {
        EngSetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    *Cursor = Frame->StartingCursor;
    if (Info->pointerInfo.pointerType == PT_PEN &&
        (((const POINTER_PEN_INFO *)Info)->penFlags & (PEN_FLAG_INVERTED | PEN_FLAG_ERASER)))
    {
        ++*Cursor;
    }
    return TRUE;
}

static
VOID
PointerFreeInjection(
    _In_ PPROCESSINFO ppi)
{
    PPOINTER_INJECTION Injection = ppi->TouchInjection;

    if (!Injection)
        return;
    ASSERT(UserIsEnteredExclusive());
    ppi->TouchInjection = NULL;
    ASSERT(Injection->Source != NULL);
    PointerDestroyTouchSource(Injection->Source);
    ExFreePoolWithTag(Injection, USERTAG_HIDDATA);
}

VOID
FASTCALL
PointerCleanupProcess(
    _In_ PPROCESSINFO ppi)
{
    PointerFreeInjection(ppi);
    PointerDestroySynthetic(ppi);
}

BOOL
FASTCALL
PointerInitializeTouchInjection(
    _In_ PPROCESSINFO ppi,
    _In_ UINT32 MaxCount,
    _In_ DWORD Mode)
{
    PPOINTER_INJECTION Injection;

    ASSERT(UserIsEnteredExclusive());
    if (MaxCount == 0 || MaxCount > MAX_TOUCH_COUNT ||
        (Mode != TOUCH_FEEDBACK_DEFAULT && Mode != TOUCH_FEEDBACK_INDIRECT && Mode != TOUCH_FEEDBACK_NONE))
    {
        EngSetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    Injection = ExAllocatePoolZero(PagedPool, sizeof(*Injection), USERTAG_HIDDATA);
    if (!Injection)
    {
        EngSetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    Injection->Source = PointerCreateTouchSource(MaxCount);
    if (!Injection->Source)
    {
        ExFreePoolWithTag(Injection, USERTAG_HIDDATA);
        EngSetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    Injection->Source->Owner = ppi;
    Injection->MaxCount = MaxCount;

    PointerFreeInjection(ppi);
    ppi->TouchInjection = Injection;
    return TRUE;
}

static
BOOLEAN
PointerValidInjectedFlags(
    _In_ POINTER_FLAGS Flags)
{
    Flags &= ~(POINTER_FLAG_PRIMARY | POINTER_FLAG_CONFIDENCE);
    switch (Flags & ~POINTER_FLAG_CANCELED)
    {
        case POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT:
        case POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT:
        case POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE:
        case POINTER_FLAG_UPDATE:
        case POINTER_FLAG_UP | POINTER_FLAG_INRANGE:
        case POINTER_FLAG_UP:
            return !(Flags & POINTER_FLAG_CANCELED) || (Flags & (POINTER_FLAG_UP | POINTER_FLAG_UPDATE));
        default:
            return FALSE;
    }
}

BOOL
FASTCALL
PointerInjectContacts(
    _Inout_ PPOINTER_TOUCH_SOURCE Source,
    _In_ ULONG Count,
    _In_reads_(Count) const ROS_POINTER_CONTACT *Contacts,
    _In_ POINT Origin)
{
    ULONG Type = Source->Pen ? PT_PEN : PT_TOUCH;
    PTOUCH_CONTACT Frame;
    ULONG Index, Other;

    ASSERT(UserIsEnteredExclusive());
    if (!PointerCallerHasInput())
    {
        EngSetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    if (Count == 0 || Count > Source->Capacity)
    {
        EngSetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    for (Index = 0; Index < Count; Index++)
    {
        for (Other = 0; Other < Index && Contacts[Other].Id != Contacts[Index].Id; Other++)
            ;
        if (Other != Index || Contacts[Index].Type != Type || !PointerValidInjectedFlags(Contacts[Index].Flags))
        {
            EngSetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
    }

    Frame = ExAllocatePoolZero(PagedPool, Count * sizeof(*Frame), USERTAG_HIDDATA);
    if (!Frame)
    {
        EngSetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    for (Index = 0; Index < Count; Index++)
    {
        const ROS_POINTER_CONTACT *Contact = &Contacts[Index];
        TOUCH_CONTACT_DETAIL *Detail = &Frame[Index].Detail;
        POINTER_FLAGS Flags = Contact->Flags;

        Frame[Index].ContactId = Contact->Id;
        Frame[Index].X = (ULONG)Contact->X + (ULONG)Origin.x;
        Frame[Index].Y = (ULONG)Contact->Y + (ULONG)Origin.y;
        Frame[Index].InContact = (Flags & POINTER_FLAG_INCONTACT) && !(Flags & (POINTER_FLAG_UP | POINTER_FLAG_CANCELED));
        Frame[Index].InRange = (Flags & POINTER_FLAG_INRANGE) && !(Flags & POINTER_FLAG_CANCELED);
        Frame[Index].Confidence = TRUE;
        Frame[Index].Screen = TRUE;

        if (Source->Pen)
        {
            Detail->Mask = Contact->Mask & (PEN_MASK_PRESSURE | PEN_MASK_ROTATION | PEN_MASK_TILT_X | PEN_MASK_TILT_Y);
            Detail->PenFlags = Contact->PenFlags & (PEN_FLAG_BARREL | PEN_FLAG_INVERTED | PEN_FLAG_ERASER);
            if (Detail->Mask & PEN_MASK_PRESSURE)
                Detail->Pressure = min(Contact->Pressure, 1024);
            if (Detail->Mask & PEN_MASK_ROTATION)
                Detail->Orientation = min(Contact->Orientation, 359);
            if (Detail->Mask & PEN_MASK_TILT_X)
                Detail->TiltX = min(max(Contact->TiltX, -90), 90);
            if (Detail->Mask & PEN_MASK_TILT_Y)
                Detail->TiltY = min(max(Contact->TiltY, -90), 90);
            continue;
        }
        Detail->Mask = Contact->Mask & (TOUCH_MASK_CONTACTAREA | TOUCH_MASK_ORIENTATION | TOUCH_MASK_PRESSURE);
        if (Detail->Mask & TOUCH_MASK_CONTACTAREA)
        {
            Detail->Contact.left = (LONG)((ULONG)Contact->Left + (ULONG)Origin.x);
            Detail->Contact.top = (LONG)((ULONG)Contact->Top + (ULONG)Origin.y);
            Detail->Contact.right = (LONG)((ULONG)Contact->Right + (ULONG)Origin.x);
            Detail->Contact.bottom = (LONG)((ULONG)Contact->Bottom + (ULONG)Origin.y);
        }
        if (Detail->Mask & TOUCH_MASK_ORIENTATION)
            Detail->Orientation = min(Contact->Orientation, 359);
        if (Detail->Mask & TOUCH_MASK_PRESSURE)
            Detail->Pressure = min(Contact->Pressure, 1024);
    }
    PointerProcessTouchFrame(Source, Frame, Count);
    ExFreePoolWithTag(Frame, USERTAG_HIDDATA);
    return TRUE;
}

BOOL
FASTCALL
PointerInjectTouchInput(
    _In_ PPROCESSINFO ppi,
    _In_ UINT32 Count,
    _In_reads_(Count) const POINTER_TOUCH_INFO *Contacts)
{
    static const POINT Origin = { 0, 0 };
    PPOINTER_INJECTION Injection = ppi->TouchInjection;
    PROS_POINTER_CONTACT Converted;
    UINT32 Index;
    BOOL Ret;

    ASSERT(UserIsEnteredExclusive());
    if (!Injection)
    {
        EngSetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    ASSERT(Injection->Source != NULL && Injection->MaxCount != 0);
    if (Count == 0 || Count > Injection->MaxCount)
    {
        EngSetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    Converted = ExAllocatePoolZero(PagedPool, Count * sizeof(*Converted), USERTAG_HIDDATA);
    if (!Converted)
    {
        EngSetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    for (Index = 0; Index < Count; Index++)
    {
        Converted[Index].Type = Contacts[Index].pointerInfo.pointerType;
        Converted[Index].Id = Contacts[Index].pointerInfo.pointerId;
        Converted[Index].Flags = Contacts[Index].pointerInfo.pointerFlags;
        Converted[Index].X = Contacts[Index].pointerInfo.ptPixelLocation.x;
        Converted[Index].Y = Contacts[Index].pointerInfo.ptPixelLocation.y;
        Converted[Index].Mask = Contacts[Index].touchMask;
        Converted[Index].Left = Contacts[Index].rcContact.left;
        Converted[Index].Top = Contacts[Index].rcContact.top;
        Converted[Index].Right = Contacts[Index].rcContact.right;
        Converted[Index].Bottom = Contacts[Index].rcContact.bottom;
        Converted[Index].Orientation = Contacts[Index].orientation;
        Converted[Index].Pressure = Contacts[Index].pressure;
    }
    Ret = PointerInjectContacts(Injection->Source, Count, Converted, Origin);
    ExFreePoolWithTag(Converted, USERTAG_HIDDATA);
    return Ret;
}
