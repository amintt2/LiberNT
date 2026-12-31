/*
 * PROJECT:     LiberNT Win32k subsystem
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Recognizes pan, zoom, rotate and tap gestures of one or two fingers
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

/* What a window wants. The bits of a pan are those of GC_PAN and the flags after it. */
#define GESTURE_WANT_ZOOM         0x00000001
#define GESTURE_WANT_PAN_SHIFT    1
#define GESTURE_WANT_PAN          (GC_PAN << GESTURE_WANT_PAN_SHIFT)
#define GESTURE_WANT_PAN_VERTICAL (GC_PAN_WITH_SINGLE_FINGER_VERTICALLY << GESTURE_WANT_PAN_SHIFT)
#define GESTURE_WANT_PAN_SIDEWAYS (GC_PAN_WITH_SINGLE_FINGER_HORIZONTALLY << GESTURE_WANT_PAN_SHIFT)
#define GESTURE_WANT_ROTATE       0x00000040
#define GESTURE_WANT_TWOFINGERTAP 0x00000080
#define GESTURE_WANT_PRESSANDTAP  0x00000100

#define GESTURE_TOLERANCE 10
#define GESTURE_HOLD_TIME 500
#define GESTURE_PRESS_TIME 150
#define GESTURE_KIND_NONE 0
#define GESTURE_KIND_OVER 0xFF

typedef struct _GESTURE_CONTACT
{
    ULONG Id;
    LONG X;
    LONG Y;
    ULONG Time;
    BOOLEAN Up;
} GESTURE_CONTACT, *PGESTURE_CONTACT;

typedef struct _GESTURE_EVENT
{
    ULONG Id;
    ULONG Flags;
    LONG X;
    LONG Y;
    ULONGLONG Arguments;
} GESTURE_EVENT, *PGESTURE_EVENT;

typedef struct _GESTURE_EVENTS
{
    ULONG Count;
    GESTURE_EVENT Event[4];
} GESTURE_EVENTS, *PGESTURE_EVENTS;

typedef struct _GESTURE_TRACK
{
    ULONG Count;
    ULONG Kind;
    ULONG Wanted;
    ULONG Frame;
    LONG StartDistance;
    ULONG StartAngle;
    GESTURE_CONTACT Start[2];
    GESTURE_CONTACT Last[2];
} GESTURE_TRACK, *PGESTURE_TRACK;

static inline LONG
GestureAbs(LONG Value)
{
    return Value < 0 ? -Value : Value;
}

static inline LONG
GestureDistance(const GESTURE_CONTACT *First, const GESTURE_CONTACT *Second)
{
    LONGLONG X = (LONGLONG)Second->X - First->X, Y = (LONGLONG)Second->Y - First->Y;
    ULONGLONG Square = (ULONGLONG)(X * X + Y * Y), Root = 0, Bit = 1ULL << 62;

    while (Bit > Square)
        Bit >>= 2;
    while (Bit)
    {
        if (Square >= Root + Bit)
        {
            Square -= Root + Bit;
            Root = (Root >> 1) + Bit;
        }
        else
        {
            Root >>= 1;
        }
        Bit >>= 2;
    }
    return (LONG)Root;
}

/* The direction from one finger to the other, counterclockwise, in 2^32 parts of a turn */
static inline ULONG
GestureAngle(const GESTURE_CONTACT *First, const GESTURE_CONTACT *Second)
{
    static const ULONG Steps[] =
    {
        536870912, 316933406, 167458907, 85004756, 42667331, 21354465, 10679838, 5340245,
        2670163, 1335087, 667544, 333772, 166886, 83443, 41722, 20861
    };
    LONGLONG X = ((LONGLONG)Second->X - First->X) * 65536, Y = ((LONGLONG)First->Y - Second->Y) * 65536, Old;
    ULONG Angle = 0, Index;

    if (X < 0)
    {
        X = -X;
        Y = -Y;
        Angle = 0x80000000;
    }
    for (Index = 0; Index < sizeof(Steps) / sizeof(Steps[0]); Index++)
    {
        Old = X;
        if (Y > 0)
        {
            X += Y >> Index;
            Y -= Old >> Index;
            Angle += Steps[Index];
        }
        else
        {
            X -= Y >> Index;
            Y += Old >> Index;
            Angle -= Steps[Index];
        }
    }
    return Angle;
}

/* The same number as GID_ROTATE_ANGLE_TO_ARGUMENT makes, which maps two turns either way to 16 bits */
static inline USHORT
GestureAngleArgument(LONG Turn)
{
    return (USHORT)((65535 * (0x100000000LL + Turn)) >> 33);
}

static inline VOID
GestureAdd(PGESTURE_EVENTS Events, ULONG Id, ULONG Flags, LONG X, LONG Y, ULONGLONG Arguments)
{
    PGESTURE_EVENT Event = &Events->Event[Events->Count++];

    Event->Id = Id;
    Event->Flags = Flags;
    Event->X = X;
    Event->Y = Y;
    Event->Arguments = Arguments;
}

static inline VOID
GestureReport(const GESTURE_TRACK *Track, const GESTURE_CONTACT *Contacts, ULONG Flags, PGESTURE_EVENTS Events)
{
    LONG X = Contacts[0].X, Y = Contacts[0].Y;
    ULONGLONG Arguments = 0;

    if (Track->Count == 2)
    {
        X = (LONG)(((LONGLONG)X + Contacts[1].X) / 2);
        Y = (LONG)(((LONGLONG)Y + Contacts[1].Y) / 2);
        if (Track->Kind == GID_ROTATE)
        {
            /* The begin tells the angle of the fingers, and what follows tells how far they turned since */
            ULONG From = (Flags & GF_BEGIN) ? 0 : Track->StartAngle;

            Arguments = GestureAngleArgument((LONG)(GestureAngle(&Contacts[0], &Contacts[1]) - From));
        }
        else
        {
            Arguments = (ULONG)GestureDistance(&Contacts[0], &Contacts[1]);
        }
    }
    GestureAdd(Events, Track->Kind, Flags, X, Y, Arguments);
}

static inline VOID
GestureBegin(PGESTURE_TRACK Track, ULONG Kind, PGESTURE_EVENTS Events)
{
    Track->Kind = Kind;
    GestureAdd(Events, GID_BEGIN, 0, Track->Start[0].X, Track->Start[0].Y, 0);
    GestureReport(Track, Track->Start, GF_BEGIN, Events);
}

static inline VOID
GestureEnd(PGESTURE_TRACK Track, PGESTURE_EVENTS Events)
{
    GestureReport(Track, Track->Last, GF_END, Events);
    GestureAdd(Events, GID_END, 0, Track->Last[0].X, Track->Last[0].Y, 0);
    Track->Kind = GESTURE_KIND_OVER;
}

static inline VOID
GestureTap(PGESTURE_TRACK Track, ULONG Kind, PGESTURE_EVENTS Events)
{
    LONG X = Track->Start[1].X - Track->Start[0].X, Y = Track->Start[1].Y - Track->Start[0].Y;

    Track->Kind = Kind;
    GestureAdd(Events, GID_BEGIN, 0, Track->Start[0].X, Track->Start[0].Y, 0);
    if (Kind == GID_TWOFINGERTAP)
    {
        GestureReport(Track, Track->Start, GF_BEGIN | GF_END, Events);
    }
    else
    {
        GestureAdd(Events, Kind, GF_BEGIN | GF_END, Track->Start[0].X, Track->Start[0].Y,
                   ((ULONGLONG)(ULONG)GestureDistance(&Track->Start[0], &Track->Start[1]) << 32) |
                   ((ULONG)(USHORT)Y << 16) | (USHORT)X);
    }
    GestureAdd(Events, GID_END, 0, Track->Start[0].X, Track->Start[0].Y, 0);
    Track->Kind = GESTURE_KIND_OVER;
}

/* Returns TRUE if the finger belongs to a gesture of two fingers and must not act as the mouse */
static inline BOOLEAN
GestureTrackDown(PGESTURE_TRACK Track, const GESTURE_CONTACT *Contact, BOOLEAN Primary, ULONG Wanted, PGESTURE_EVENTS Events)
{
    if (Primary)
    {
        Track->Count = 1;
        Track->Kind = GESTURE_KIND_NONE;
        Track->Wanted = Wanted;
        Track->Frame = 0;
        Track->Start[0] = Track->Last[0] = *Contact;
        return FALSE;
    }
    if (Track->Count != 1 || Track->Kind == GESTURE_KIND_OVER || Track->Last[0].Up)
        return FALSE;
    if (!(Track->Wanted & (GESTURE_WANT_ZOOM | GESTURE_WANT_PAN | GESTURE_WANT_ROTATE | GESTURE_WANT_TWOFINGERTAP |
                           GESTURE_WANT_PRESSANDTAP)))
        return FALSE;

    if (Track->Kind == GID_PAN)
        GestureEnd(Track, Events);
    Track->Count = 2;
    Track->Kind = GESTURE_KIND_NONE;
    Track->Last[1] = *Contact;
    /* The first finger pressed before the second one, and that time tells the taps apart */
    Track->Start[0].X = Track->Last[0].X;
    Track->Start[0].Y = Track->Last[0].Y;
    Track->Start[1] = *Contact;
    Track->StartDistance = GestureDistance(&Track->Start[0], &Track->Start[1]);
    Track->StartAngle = GestureAngle(&Track->Start[0], &Track->Start[1]);
    return TRUE;
}

static inline ULONG
GestureChooseTwoFingers(const GESTURE_TRACK *Track)
{
    LONG Distance = GestureDistance(&Track->Last[0], &Track->Last[1]), Zoom, Rotate, PanX, PanY, Pan, Turn;

    Zoom = (Track->Wanted & GESTURE_WANT_ZOOM) ? GestureAbs(Distance - Track->StartDistance) : 0;
    Turn = GestureAbs((LONG)(GestureAngle(&Track->Last[0], &Track->Last[1]) - Track->StartAngle) >> 16);
    /* The way of a finger around the other one: 201/64 is pi, and 65536 parts are a turn */
    Rotate = (Track->Wanted & GESTURE_WANT_ROTATE) ? (LONG)(((LONGLONG)Turn * Distance * 201) >> 21) : 0;
    PanX = GestureAbs((Track->Last[0].X + Track->Last[1].X - Track->Start[0].X - Track->Start[1].X) / 2);
    PanY = GestureAbs((Track->Last[0].Y + Track->Last[1].Y - Track->Start[0].Y - Track->Start[1].Y) / 2);
    Pan = (Track->Wanted & GESTURE_WANT_PAN) ? (PanX > PanY ? PanX : PanY) : 0;

    if (Zoom <= GESTURE_TOLERANCE && Rotate <= GESTURE_TOLERANCE && Pan <= GESTURE_TOLERANCE)
        return GESTURE_KIND_NONE;
    if (Zoom >= Rotate && Zoom >= Pan)
        return GID_ZOOM;
    return Rotate >= Pan ? GID_ROTATE : GID_PAN;
}

static inline BOOLEAN
GestureMoved(const GESTURE_TRACK *Track, ULONG Index)
{
    return GestureAbs(Track->Last[Index].X - Track->Start[Index].X) > GESTURE_TOLERANCE ||
           GestureAbs(Track->Last[Index].Y - Track->Start[Index].Y) > GESTURE_TOLERANCE;
}

static inline BOOLEAN
GestureTrackPair(PGESTURE_TRACK Track, ULONG Index, BOOLEAN Up, PGESTURE_EVENTS Events)
{
    ULONG Other = 1 - Index, Time = Track->Last[Index].Time;
    BOOLEAN OtherUp = Track->Last[Other].Up;

    if (!Up)
    {
        if (OtherUp || Track->Kind == GESTURE_KIND_OVER)
            return TRUE;
        if (Track->Kind == GESTURE_KIND_NONE)
        {
            ULONG Kind = GestureChooseTwoFingers(Track);

            if (Kind == GESTURE_KIND_NONE)
                return TRUE;
            GestureBegin(Track, Kind, Events);
        }
        GestureReport(Track, Track->Last, 0, Events);
        return TRUE;
    }

    if (Track->Kind == GESTURE_KIND_NONE && !GestureMoved(Track, 0) && !GestureMoved(Track, 1))
    {
        if (OtherUp)
        {
            if ((Track->Wanted & GESTURE_WANT_TWOFINGERTAP) && Time - Track->Start[0].Time < GESTURE_HOLD_TIME)
                GestureTap(Track, GID_TWOFINGERTAP, Events);
            Track->Kind = GESTURE_KIND_OVER;
        }
        else if (Index == 1 && Track->Start[1].Time - Track->Start[0].Time >= GESTURE_PRESS_TIME)
        {
            if ((Track->Wanted & GESTURE_WANT_PRESSANDTAP) && Time - Track->Start[1].Time < GESTURE_HOLD_TIME)
                GestureTap(Track, GID_PRESSANDTAP, Events);
            Track->Kind = GESTURE_KIND_OVER;
        }
    }
    else if (Track->Kind != GESTURE_KIND_NONE && Track->Kind != GESTURE_KIND_OVER)
    {
        GestureEnd(Track, Events);
    }
    else
    {
        Track->Kind = GESTURE_KIND_OVER;
    }
    if (OtherUp)
        Track->Count = 0;
    return TRUE;
}

/*
 * Follows a finger that moves or leaves. Contacts is the whole frame. Axes says in which directions one finger may pan.
 * Returns FALSE if the finger acts as the mouse.
 */
static inline BOOLEAN
GestureTrackMove(PGESTURE_TRACK Track, ULONG Frame, const GESTURE_CONTACT *Contacts, ULONG Count, ULONG Id, ULONG Axes,
                 PGESTURE_EVENTS Events)
{
    ULONG Index, Entry, Finger = Track->Count;
    BOOLEAN Up = FALSE, FirstOfFrame = Track->Frame != Frame;
    LONG X, Y;

    for (Index = 0; Index < Track->Count; Index++)
    {
        if (Track->Start[Index].Id != Id || Track->Last[Index].Up)
            continue;
        Finger = Index;
        break;
    }
    if (Finger == Track->Count)
        return FALSE;

    for (Entry = 0; Entry < Count; Entry++)
    {
        for (Index = 0; Index < Track->Count; Index++)
        {
            if (Contacts[Entry].Id != Track->Start[Index].Id || Track->Last[Index].Up)
                continue;
            Track->Last[Index].X = Contacts[Entry].X;
            Track->Last[Index].Y = Contacts[Entry].Y;
            Track->Last[Index].Time = Contacts[Entry].Time;
        }
        if (Contacts[Entry].Id == Id)
            Up = Contacts[Entry].Up;
    }
    Track->Frame = Frame;

    if (Track->Count == 2)
    {
        if (!Up && !FirstOfFrame)
            return TRUE;
        Track->Last[Finger].Up = Up;
        return GestureTrackPair(Track, Finger, Up, Events);
    }

    if (Up)
    {
        Track->Last[0].Up = TRUE;
        if (Track->Kind != GID_PAN)
        {
            Track->Count = 0;
            return FALSE;
        }
        GestureEnd(Track, Events);
        Track->Count = 0;
        return TRUE;
    }
    if (Track->Kind == GESTURE_KIND_NONE && GestureMoved(Track, 0))
    {
        X = GestureAbs(Track->Last[0].X - Track->Start[0].X);
        Y = GestureAbs(Track->Last[0].Y - Track->Start[0].Y);
        if (Track->Last[0].Time - Track->Start[0].Time < GESTURE_HOLD_TIME &&
            (Axes & (Y >= X ? GESTURE_WANT_PAN_VERTICAL : GESTURE_WANT_PAN_SIDEWAYS)))
        {
            GestureBegin(Track, GID_PAN, Events);
        }
        else
        {
            Track->Kind = GESTURE_KIND_OVER;
        }
    }
    if (Track->Kind != GID_PAN)
        return FALSE;
    GestureReport(Track, Track->Last, 0, Events);
    return TRUE;
}
