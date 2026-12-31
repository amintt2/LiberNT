/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Desktop animation values: user factor, reduced motion, curve and turning back
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdio.h>
#include "sdk/include/libernt/motion.h"

static int Failures;

#define CHECK(Condition) \
    do { if (!(Condition)) { printf("line %d: %s\n", __LINE__, #Condition); ++Failures; } } while (0)

static void
TestValues(void)
{
    MOTION Open = MotionGet(MotionWindowOpen, 0, 0);

    CHECK(Open.Length == 150);
    CHECK(Open.Scale == 960);
    CHECK(Open.Fades);
    CHECK(MotionGet(MotionWindowOpen, 200, 0).Length == 300);
    CHECK(MotionGet(MotionWindowOpen, 25, 0).Length == 37);
    CHECK(MotionGet(MotionWindowOpen, 24, 0).Length == 150);
    CHECK(MotionGet(MotionWindowOpen, 201, 0).Length == 150);
    CHECK(MotionGet(MotionMenuOpen, 100, 0).Length == 100);
    CHECK(MotionGet(MotionPanelOpen, 100, 0).Length == 150);
    CHECK(MotionGet(MotionTaskbarPreview, 200, 0).Wait == 250);
    CHECK((int)MotionTaskbarPreviewWait == 250);
}

static void
TestReduced(void)
{
    int Action;

    for (Action = 0; Action < MotionActionCount; ++Action)
    {
        MOTION Full = MotionGet((MOTION_ACTION)Action, 100, 0);
        MOTION Reduced = MotionGet((MOTION_ACTION)Action, 100, 1);

        CHECK(Reduced.Length <= Full.Length);
        CHECK(Reduced.Length <= 80);
        CHECK(Reduced.Scale == 1000);
        CHECK(Reduced.Distance == 0);
        CHECK(Reduced.Wait == Full.Wait);
        CHECK(!Reduced.Fades || Reduced.Length != 0);
        CHECK(Full.Length % 5 == 0);
        CHECK(Full.Length <= 150);
    }
}

static void
TestCurve(void)
{
    unsigned int Last = 0, Time;

    CHECK(MotionPosition(0, 150) == 0);
    CHECK(MotionPosition(150, 150) == MotionOne);
    CHECK(MotionPosition(0, 0) == MotionOne);
    for (Time = 0; Time <= 1500; ++Time)
    {
        unsigned int Position = MotionPosition(Time, 1500);

        CHECK(Position >= Last);
        CHECK(Position <= MotionOne);
        Last = Position;
    }
    CHECK(MotionPosition(1, 9) > MotionOne / 4);
    CHECK(MotionPosition(1, 3) > MotionOne * 3 / 4);
    CHECK(MotionBackLength(100, MotionOne) == 100);
    CHECK(MotionBackLength(100, MotionOne / 2) == 50);
    CHECK(MotionBackLength(100, 0) == 0);
}

static void
TestBetween(void)
{
    unsigned int Position;

    CHECK(MotionTimeAt(0) == 0);
    CHECK(MotionTimeAt(MotionOne) == MotionOne);
    for (Position = 0; Position < MotionOne; Position += 257)
    {
        unsigned int Time = MotionTimeAt(Position);

        CHECK(MotionPosition(Time, MotionOne) <= Position);
        CHECK(MotionPosition(Time + 1, MotionOne) > Position);
    }
    CHECK(MotionBetween(-40, 60, 0, 150) == -40);
    CHECK(MotionBetween(-40, 60, 150, 150) == 60);
    CHECK(MotionBetween(-40, 60, 0, 0) == 60);
    CHECK(MotionBetween(255, 0, 50, 150) < 64);
    CHECK(MotionBetween(-2000000000, 2000000000, 0, 150) == -2000000000);
}

int
main(void)
{
    TestValues();
    TestReduced();
    TestCurve();
    TestBetween();
    printf("%d failures\n", Failures);
    return Failures != 0;
}
