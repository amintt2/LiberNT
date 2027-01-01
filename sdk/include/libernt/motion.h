/*
 * PROJECT:     LiberNT desktop
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Waits, lengths, curve and distances of every desktop animation, see docs/motion.md
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

/* Name, wait ms, length ms, length ms with reduced motion, start scale in 1/1000, distance in pixels at 96 DPI, fades */
#define MOTION_ACTIONS(X) \
    X(Press,             0,   0,  0, 1000,  0, 0) \
    X(Release,           0,  80,  0, 1000,  0, 0) \
    X(WindowOpen,        0, 150, 80,  960,  0, 1) \
    X(WindowClose,       0, 100,  0,  960,  0, 1) \
    X(WindowMinimize,    0, 150, 80, 1000,  0, 1) \
    X(WindowRestore,     0, 150, 80, 1000,  0, 1) \
    X(WindowMove,        0, 150,  0, 1000,  0, 0) \
    X(MenuOpen,          0, 100,  0,  960,  0, 1) \
    X(MenuClose,         0,   0,  0, 1000,  0, 0) \
    X(SubmenuOpen,       0, 100,  0,  960,  0, 1) \
    X(SubmenuGrace,    120,   0,  0, 1000,  0, 0) \
    X(PanelOpen,         0, 150, 80, 1000, 24, 1) \
    X(PanelClose,        0, 100,  0, 1000, 24, 1) \
    X(PageChange,        0, 100,  0, 1000, 12, 1) \
    X(WheelScroll,       0, 120,  0, 1000,  0, 0) \
    X(Tooltip,         500,  80,  0, 1000,  0, 1) \
    X(TaskbarPreview,  250, 100,  0, 1000,  0, 1) \
    X(NoticeShow,        0, 150, 80, 1000, 24, 1) \
    X(NoticeHide,        0, 100,  0, 1000, 24, 1) \
    X(TaskbarShow,      50, 150,  0, 1000,  0, 0) \
    X(TaskbarHide,     500, 150,  0, 1000,  0, 0) \
    X(BusyPointer,     200,   0,  0, 1000,  0, 0)

#define MOTION_ID(Name, Wait, Length, Reduced, Scale, Distance, Fades) Motion##Name,
typedef enum _MOTION_ACTION
{
    MOTION_ACTIONS(MOTION_ID)
    MotionActionCount
} MOTION_ACTION;
#undef MOTION_ID

#define MOTION_CONSTANT(Name, W, L, R, S, D, F) \
    Motion##Name##Wait = W, Motion##Name##Length = L, Motion##Name##Scale = S, Motion##Name##Distance = D,
enum
{
    MOTION_ACTIONS(MOTION_CONSTANT)
    MotionCurveX1 = 51,
    MotionCurveY1 = 179,
    MotionCurveX2 = 51,
    MotionCurveY2 = 255,
    MotionPercentMin = 25,
    MotionPercentMax = 200,
    MotionOne = 0x10000
};
#undef MOTION_CONSTANT

typedef struct _MOTION
{
    unsigned int Wait;
    unsigned int Length;
    unsigned int ReducedLength;
    unsigned int Scale;
    int Distance;
    int Fades;
} MOTION;

static __inline MOTION
MotionGet(MOTION_ACTION Action, unsigned int Percent, int Reduced)
{
#define MOTION_ROW(Name, Wait, Length, ReducedLength, Scale, Distance, Fades) { Wait, Length, ReducedLength, Scale, Distance, Fades },
    static const MOTION Rows[] = { MOTION_ACTIONS(MOTION_ROW) };
#undef MOTION_ROW
    MOTION Motion = Rows[Action];

    if (Reduced)
    {
        Motion.Length = Motion.ReducedLength;
        Motion.Scale = 1000;
        Motion.Distance = 0;
        Motion.Fades = Motion.Fades && Motion.Length != 0;
    }
    if (Percent >= MotionPercentMin && Percent <= MotionPercentMax)
        Motion.Length = Motion.Length * Percent / 100;
    return Motion;
}

static __inline unsigned int
MotionBezier(unsigned int First, unsigned int Second, unsigned int T)
{
    unsigned long long Rest = MotionOne - T;
    unsigned long long Point = 3 * Rest * Rest * T * First + 3 * Rest * T * T * Second;

    Point += (unsigned long long)T * T * T * 255;
    return (unsigned int)((Point >> 32) / 255);
}

/* Position in 0..MotionOne after Elapsed of Length, on the one curve; both in the same unit */
static __inline unsigned int
MotionPosition(unsigned long long Elapsed, unsigned long long Length)
{
    unsigned int Low = 0, High = MotionOne, Time;

    if (Elapsed >= Length)
        return MotionOne;
    Time = (unsigned int)(Elapsed * MotionOne / Length);
    while (High - Low > 1)
    {
        unsigned int Middle = (Low + High) / 2;

        if (MotionBezier(MotionCurveX1, MotionCurveX2, Middle) < Time)
            Low = Middle;
        else
            High = Middle;
    }
    return MotionBezier(MotionCurveY1, MotionCurveY2, Low);
}

/* The time, in 0..MotionOne of the length, at which the curve comes to Position */
static __inline unsigned int
MotionTimeAt(unsigned int Position)
{
    unsigned int Low = 0, High = MotionOne;

    while (High - Low > 1)
    {
        unsigned int Middle = (Low + High) / 2;

        if (MotionPosition(Middle, MotionOne) <= Position)
            Low = Middle;
        else
            High = Middle;
    }
    return Position >= MotionOne ? (unsigned int)MotionOne : Low;
}

/* A length in pixels that goes from From to To */
static __inline int
MotionBetween(int From, int To, unsigned long long Elapsed, unsigned long long Length)
{
    return To + (int)((long long)(From - To) * (MotionOne - (int)MotionPosition(Elapsed, Length)) / MotionOne);
}

/* An animation turned back at Position goes back from there, in the part of Length that it has come */
static __inline unsigned int
MotionBackLength(unsigned int Length, unsigned int Position)
{
    return (unsigned int)((unsigned long long)Length * Position / MotionOne);
}
