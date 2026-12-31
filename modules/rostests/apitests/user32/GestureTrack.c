/*
 * PROJECT:     LiberNT API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests the recognition of touch gestures without input
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include "user/ntuser/gesturetrack.h"

#define ALL_GESTURES 0x1FF
#define PI 3.14159265
#define BOTH_AXES (GESTURE_WANT_PAN_VERTICAL | GESTURE_WANT_PAN_SIDEWAYS)

static GESTURE_TRACK Track;
static ULONG Frame;

static GESTURE_CONTACT
At(ULONG Id, LONG X, LONG Y, ULONG Time, BOOLEAN Up)
{
    GESTURE_CONTACT Contact = { Id, X, Y, Time, Up };

    return Contact;
}

static BOOLEAN
Down(ULONG Id, LONG X, LONG Y, ULONG Time, ULONG Wanted, PGESTURE_EVENTS Events)
{
    GESTURE_CONTACT Contact = At(Id, X, Y, Time, FALSE);

    Events->Count = 0;
    Frame++;
    return GestureTrackDown(&Track, &Contact, Id == 1, Wanted, Events);
}

static BOOLEAN
Move(ULONG Id, LONG X, LONG Y, ULONG Time, BOOLEAN Up, ULONG Axes, PGESTURE_EVENTS Events)
{
    GESTURE_CONTACT Contact = At(Id, X, Y, Time, Up);

    Events->Count = 0;
    return GestureTrackMove(&Track, ++Frame, &Contact, 1, Id, Axes, Events);
}

static VOID
MovePair(LONG X1, LONG Y1, LONG X2, LONG Y2, ULONG Time, BOOLEAN Up, PGESTURE_EVENTS First, PGESTURE_EVENTS Second)
{
    GESTURE_CONTACT Contacts[2] = { At(1, X1, Y1, Time, Up), At(2, X2, Y2, Time, Up) };

    First->Count = Second->Count = 0;
    Frame++;
    ok_int(GestureTrackMove(&Track, Frame, Contacts, 2, 1, BOTH_AXES, First), TRUE);
    ok_int(GestureTrackMove(&Track, Frame, Contacts, 2, 2, BOTH_AXES, Second), TRUE);
}

static VOID
Check(ULONG Line, const GESTURE_EVENTS *Events, ULONG Index, ULONG Id, ULONG Flags, LONG X, LONG Y, ULONGLONG Arguments)
{
    const GESTURE_EVENT *Event = &Events->Event[Index];

    ok(Index < Events->Count, "Line %lu: no event %lu of %lu\n", Line, Index, Events->Count);
    if (Index >= Events->Count)
        return;
    ok(Event->Id == Id && Event->Flags == Flags && Event->X == X && Event->Y == Y && Event->Arguments == Arguments,
       "Line %lu: event %lu is %lu 0x%lx (%ld,%ld) 0x%I64x\n", Line, Index, Event->Id, Event->Flags, Event->X, Event->Y,
       Event->Arguments);
}
#define CHECK(...) Check(__LINE__, __VA_ARGS__)

/* The recognizer has whole numbers only, so the last digit of an angle can differ */
static VOID
CheckAngle(ULONG Line, const GESTURE_EVENTS *Events, ULONG Index, ULONG Flags, LONG X, LONG Y, double Angle)
{
    const GESTURE_EVENT *Event = &Events->Event[Index];
    int Expected = GID_ROTATE_ANGLE_TO_ARGUMENT(Angle);

    ok(Index < Events->Count, "Line %lu: no event %lu of %lu\n", Line, Index, Events->Count);
    if (Index >= Events->Count)
        return;
    ok(Event->Id == GID_ROTATE && Event->Flags == Flags && Event->X == X && Event->Y == Y &&
       abs((int)Event->Arguments - Expected) <= 1,
       "Line %lu: event %lu is %lu 0x%lx (%ld,%ld) %I64u, not %d\n", Line, Index, Event->Id, Event->Flags, Event->X, Event->Y,
       Event->Arguments, Expected);
}
#define CHECK_ANGLE(...) CheckAngle(__LINE__, __VA_ARGS__)

static VOID
Test_Numbers(VOID)
{
    GESTURE_CONTACT Center = At(1, 100, 100, 0, FALSE), Other;
    static const struct { LONG X, Y; ULONG Eighths; } Points[] =
    {
        { 200, 100, 0 }, { 200, 0, 1 }, { 100, 0, 2 }, { 0, 0, 3 }, { 0, 100, 4 }, { 0, 200, 5 }, { 100, 200, 6 }, { 200, 200, 7 }
    };
    LONG Error;
    ULONG i;

    for (i = 0; i < RTL_NUMBER_OF(Points); i++)
    {
        Other = At(2, Points[i].X, Points[i].Y, 0, FALSE);
        Error = (LONG)(GestureAngle(&Center, &Other) - Points[i].Eighths * 0x20000000);
        ok(Error > -0x20000 && Error < 0x20000, "Point %lu is off by %ld\n", i, Error);
    }
    Other = At(2, 103, 104, 0, FALSE);
    ok_long(GestureDistance(&Center, &Other), 5);
    Other = At(2, -32768, 32767, 0, FALSE);
    Center = At(1, 32767, -32768, 0, FALSE);
    ok_long(GestureDistance(&Center, &Other), 92680);
    ok_long(GestureDistance(&Center, &Center), 0);

    ok_int(GestureAngleArgument(0), GID_ROTATE_ANGLE_TO_ARGUMENT(0.0));
    ok_int(GestureAngleArgument(0x40000000), GID_ROTATE_ANGLE_TO_ARGUMENT(PI / 2));
    ok_int(GestureAngleArgument(-0x40000000), GID_ROTATE_ANGLE_TO_ARGUMENT(-PI / 2));
}

static VOID
Test_OneFinger(VOID)
{
    GESTURE_EVENTS Events;

    ok_int(Down(1, 100, 100, 1000, ALL_GESTURES, &Events), FALSE);
    ok_int(Move(1, 104, 90, 1010, FALSE, BOTH_AXES, &Events), FALSE);
    ok_long(Events.Count, 0);
    ok_int(Move(1, 104, 80, 1020, FALSE, BOTH_AXES, &Events), TRUE);
    ok_long(Events.Count, 3);
    CHECK(&Events, 0, GID_BEGIN, 0, 100, 100, 0);
    CHECK(&Events, 1, GID_PAN, GF_BEGIN, 100, 100, 0);
    CHECK(&Events, 2, GID_PAN, 0, 104, 80, 0);
    ok_int(Move(1, 104, 60, 2000, FALSE, BOTH_AXES, &Events), TRUE);
    ok_long(Events.Count, 1);
    CHECK(&Events, 0, GID_PAN, 0, 104, 60, 0);
    ok_int(Move(1, 104, 55, 2010, TRUE, BOTH_AXES, &Events), TRUE);
    ok_long(Events.Count, 2);
    CHECK(&Events, 0, GID_PAN, GF_END, 104, 55, 0);
    CHECK(&Events, 1, GID_END, 0, 104, 55, 0);

    /* A direction that is not allowed and a finger that rested first stay with the mouse */
    Down(1, 100, 100, 1000, ALL_GESTURES, &Events);
    ok_int(Move(1, 150, 100, 1020, FALSE, GESTURE_WANT_PAN_VERTICAL, &Events), FALSE);
    ok_int(Move(1, 150, 200, 1040, FALSE, GESTURE_WANT_PAN_VERTICAL, &Events), FALSE);
    ok_int(Move(1, 150, 200, 1050, TRUE, GESTURE_WANT_PAN_VERTICAL, &Events), FALSE);
    ok_long(Events.Count, 0);
    Down(1, 100, 100, 1000, ALL_GESTURES, &Events);
    ok_int(Move(1, 100, 150, 1500, FALSE, BOTH_AXES, &Events), FALSE);
    ok_int(Move(1, 100, 150, 1510, TRUE, BOTH_AXES, &Events), FALSE);

    /* A tap */
    Down(1, 100, 100, 1000, ALL_GESTURES, &Events);
    ok_int(Move(1, 101, 100, 1050, TRUE, BOTH_AXES, &Events), FALSE);
    ok_long(Events.Count, 0);
}

static VOID
Test_TwoFingers(VOID)
{
    GESTURE_EVENTS Events, Second;

    Down(1, 100, 100, 1000, ALL_GESTURES, &Events);
    ok_int(Down(2, 200, 100, 1000, 0, &Events), TRUE);
    MovePair(102, 100, 202, 100, 1010, FALSE, &Events, &Second);
    ok_long(Events.Count, 0);
    MovePair(80, 100, 220, 100, 1020, FALSE, &Events, &Second);
    ok_long(Events.Count, 3);
    ok_long(Second.Count, 0);
    CHECK(&Events, 0, GID_BEGIN, 0, 100, 100, 0);
    CHECK(&Events, 1, GID_ZOOM, GF_BEGIN, 150, 100, 100);
    CHECK(&Events, 2, GID_ZOOM, 0, 150, 100, 140);
    MovePair(70, 100, 230, 100, 1030, TRUE, &Events, &Second);
    ok_long(Events.Count, 2);
    ok_long(Second.Count, 0);
    CHECK(&Events, 0, GID_ZOOM, GF_END, 150, 100, 160);
    CHECK(&Events, 1, GID_END, 0, 70, 100, 0);

    Down(1, 100, 100, 1000, ALL_GESTURES, &Events);
    Down(2, 200, 100, 1000, 0, &Events);
    MovePair(100, 130, 200, 130, 1020, FALSE, &Events, &Second);
    ok_long(Events.Count, 3);
    CHECK(&Events, 1, GID_PAN, GF_BEGIN, 150, 100, 100);
    CHECK(&Events, 2, GID_PAN, 0, 150, 130, 100);
    MovePair(100, 130, 200, 130, 1030, TRUE, &Events, &Second);

    /* A quarter of a turn to the left */
    Down(1, 100, 100, 1000, ALL_GESTURES, &Events);
    Down(2, 200, 100, 1000, 0, &Events);
    MovePair(150, 150, 150, 50, 1020, FALSE, &Events, &Second);
    ok_long(Events.Count, 3);
    CHECK_ANGLE(&Events, 1, GF_BEGIN, 150, 100, 0.0);
    CHECK_ANGLE(&Events, 2, 0, 150, 100, PI / 2);
    MovePair(150, 150, 150, 50, 1030, TRUE, &Events, &Second);
    ok_long(Events.Count, 2);
    CHECK_ANGLE(&Events, 0, GF_END, 150, 100, PI / 2);

    /* Fingers that are not level: the begin has their angle, the rest has the turn since then */
    Down(1, 100, 200, 1000, ALL_GESTURES, &Events);
    Down(2, 200, 100, 1000, 0, &Events);
    MovePair(200, 200, 100, 100, 1020, FALSE, &Events, &Second);
    ok_long(Events.Count, 3);
    CHECK_ANGLE(&Events, 1, GF_BEGIN, 150, 150, PI / 4);
    CHECK_ANGLE(&Events, 2, 0, 150, 150, PI / 2);
    MovePair(100, 200, 200, 100, 1030, TRUE, &Events, &Second);
    CHECK_ANGLE(&Events, 0, GF_END, 150, 150, 0.0);
    Down(1, 100, 100, 1000, ALL_GESTURES, &Events);
    Down(2, 200, 200, 1000, 0, &Events);
    MovePair(100, 200, 200, 100, 1020, FALSE, &Events, &Second);
    ok_long(Events.Count, 3);
    CHECK_ANGLE(&Events, 1, GF_BEGIN, 150, 150, -PI / 4);
    CHECK_ANGLE(&Events, 2, 0, 150, 150, PI / 2);
    MovePair(100, 200, 200, 100, 1030, TRUE, &Events, &Second);

    /* The same without rotation is no gesture */
    Down(1, 100, 100, 1000, ALL_GESTURES & ~GESTURE_WANT_ROTATE, &Events);
    Down(2, 200, 100, 1000, 0, &Events);
    MovePair(150, 150, 150, 50, 1020, FALSE, &Events, &Second);
    ok_long(Events.Count, 0);
    MovePair(150, 150, 150, 50, 1030, TRUE, &Events, &Second);
    ok_long(Events.Count + Second.Count, 0);

    /* The second finger ends the pan of the first one */
    Down(1, 100, 100, 1000, ALL_GESTURES, &Events);
    Move(1, 100, 150, 1020, FALSE, BOTH_AXES, &Events);
    ok_int(Down(2, 200, 150, 1040, 0, &Events), TRUE);
    ok_long(Events.Count, 2);
    CHECK(&Events, 0, GID_PAN, GF_END, 100, 150, 0);
    CHECK(&Events, 1, GID_END, 0, 100, 150, 0);
    ok_int(Move(2, 200, 150, 1050, TRUE, BOTH_AXES, &Events), TRUE);
    ok_int(Move(1, 100, 250, 1060, FALSE, BOTH_AXES, &Events), TRUE);
    ok_int(Move(1, 100, 250, 1070, TRUE, BOTH_AXES, &Events), TRUE);
    ok_long(Events.Count, 0);
}

static VOID
Test_Taps(VOID)
{
    GESTURE_EVENTS Events, Second;

    Down(1, 100, 100, 1000, ALL_GESTURES, &Events);
    Down(2, 200, 100, 1020, 0, &Events);
    MovePair(100, 100, 200, 100, 1080, TRUE, &Events, &Second);
    ok_long(Events.Count, 0);
    ok_long(Second.Count, 3);
    CHECK(&Second, 0, GID_BEGIN, 0, 100, 100, 0);
    CHECK(&Second, 1, GID_TWOFINGERTAP, GF_BEGIN | GF_END, 150, 100, 100);
    CHECK(&Second, 2, GID_END, 0, 100, 100, 0);

    Down(1, 100, 100, 1000, ALL_GESTURES, &Events);
    Down(2, 160, 180, 1300, 0, &Events);
    ok_int(Move(2, 160, 180, 1350, TRUE, BOTH_AXES, &Events), TRUE);
    ok_long(Events.Count, 3);
    CHECK(&Events, 1, GID_PRESSANDTAP, GF_BEGIN | GF_END, 100, 100, (100ULL << 32) | (80 << 16) | 60);
    ok_int(Move(1, 100, 100, 1400, TRUE, BOTH_AXES, &Events), TRUE);
    ok_long(Events.Count, 0);

    /* Nothing is wanted, so the first finger stays with the mouse */
    Down(1, 100, 100, 1000, 0, &Events);
    ok_int(Down(2, 200, 100, 1020, 0, &Events), FALSE);
    ok_int(Move(1, 100, 100, 1050, TRUE, 0, &Events), FALSE);
}

START_TEST(GestureTrack)
{
    Test_Numbers();
    Test_OneFinger();
    Test_TwoFingers();
    Test_Taps();
}
