/*
 * PROJECT:     LiberNT win32k
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Ellipses, arcs, pies, chords and round rectangles, described in docs/win32k/ellipses.md
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <win32k.h>

#define NDEBUG
#include <debug.h>

#define MAX_ROW_SPANS 4
#define MAX_LINE_VECTOR (1 << 27)

typedef struct _COLUMNS
{
    LONG64 Left;
    LONG64 Right;
} COLUMNS, *PCOLUMNS;

/* A box whose corners are the quarters of an ellipse */
typedef struct _SHAPE
{
    LONG Width;
    LONG Height;
    LONG CornerWidth;
    LONG CornerHeight;
    LONG CornerRows;
    ULONG AxisX;
    ULONG AxisY;
    BOOL IsLarge;
    ULONG LastX;
    ULONG RowY;
    ULONG64 AxisX2;
    ULONG64 AxisY2;
    ULONG64 RowLimit;
    ULONG64 NextLimit;
} SHAPE, *PSHAPE;

/* The points with A * X >= B * Y + C, measured from the center pixel */
typedef struct _HALFPLANE
{
    LONG64 A;
    LONG64 B;
    LONG64 C;
} HALFPLANE, *PHALFPLANE;

typedef enum _LIMIT
{
    LimitNone,
    LimitFirst,
    LimitBoth,
    LimitEither
} LIMIT;

typedef struct _LIMITS
{
    LIMIT Type;
    HALFPLANE Lines[2];
} LIMITS, *PLIMITS;

typedef struct _PAINTER
{
    PDC pdc;
    BRUSHOBJ *pbo;
    ROP4 Rop4;
    LONG64 Left;
    LONG64 Top;
    RECTL Bounds;
    RECTL Pending[MAX_ROW_SPANS];
    ULONG Count;
} PAINTER, *PPAINTER;

/* ELLIPSE GEOMETRY **********************************************************/

static
VOID
Multiply128(
    _In_ ULONG64 A,
    _In_ ULONG64 B,
    _Out_ PULONG64 High,
    _Out_ PULONG64 Low)
{
    ULONG64 LowLow = (ULONG64)(ULONG)A * (ULONG)B;
    ULONG64 LowHigh = (ULONG64)(ULONG)A * (ULONG)(B >> 32);
    ULONG64 HighLow = (ULONG64)(ULONG)(A >> 32) * (ULONG)B;
    ULONG64 Middle = (LowLow >> 32) + (ULONG)LowHigh + (ULONG)HighLow;

    *Low = (Middle << 32) | (ULONG)LowLow;
    *High = (ULONG64)(ULONG)(A >> 32) * (ULONG)(B >> 32) + (LowHigh >> 32) + (HighLow >> 32) + (Middle >> 32);
}

/* X * X * AxisY2 + Y * Y * AxisX2 <= AxisX2 * AxisY2 */
static
BOOL
IsInsideLarge(
    _In_ const SHAPE *Shape,
    _In_ ULONG X,
    _In_ ULONG Y)
{
    ULONG64 LeftHigh, LeftLow, RightHigh, RightLow;

    Multiply128((ULONG64)X * X, Shape->AxisY2, &LeftHigh, &LeftLow);
    Multiply128(Shape->AxisX2, Shape->AxisY2 - (ULONG64)Y * Y, &RightHigh, &RightLow);
    return LeftHigh < RightHigh || (LeftHigh == RightHigh && LeftLow <= RightLow);
}

static
VOID
SetRow(
    _Inout_ PSHAPE Shape,
    _In_ ULONG Y)
{
    ULONG Next = Y ? Y - 1 : 0;

    Shape->RowY = Y;
    if (Shape->IsLarge)
        return;
    Shape->RowLimit = Shape->AxisX2 * (Shape->AxisY2 - (ULONG64)Y * Y);
    Shape->NextLimit = Shape->AxisX2 * (Shape->AxisY2 - (ULONG64)Next * Next);
}

static
BOOL
IsCovered(
    _In_ const SHAPE *Shape,
    _In_ ULONG X)
{
    ULONG Next = X ? X - 1 : 0;

    if (X == 0)
        return TRUE;
    if (Shape->IsLarge)
    {
        return IsInsideLarge(Shape, Next, Shape->RowY) ||
               IsInsideLarge(Shape, X, Shape->RowY ? Shape->RowY - 1 : 0);
    }
    return (ULONG64)Next * Next * Shape->AxisY2 <= Shape->RowLimit ||
           (ULONG64)X * X * Shape->AxisY2 <= Shape->NextLimit;
}

static
VOID
InitShape(
    _Out_ PSHAPE Shape,
    _In_ LONG Width,
    _In_ LONG Height,
    _In_ LONG CornerWidth,
    _In_ LONG CornerHeight)
{
    CornerWidth = min(CornerWidth, Width);
    CornerHeight = min(CornerHeight, Height);
    if (CornerWidth <= 0 || CornerHeight <= 0)
        CornerWidth = CornerHeight = 1;

    Shape->Width = Width;
    Shape->Height = Height;
    Shape->CornerWidth = CornerWidth;
    Shape->CornerHeight = CornerHeight;
    Shape->CornerRows = CornerHeight / 2;
    Shape->AxisX = (ULONG)CornerWidth & ~1;
    Shape->AxisY = (ULONG)CornerHeight & ~1;
    Shape->AxisX2 = (ULONG64)Shape->AxisX * Shape->AxisX;
    Shape->AxisY2 = (ULONG64)Shape->AxisY * Shape->AxisY;
    Shape->IsLarge = (Shape->AxisX | Shape->AxisY) > 0xFFFF;
    Shape->LastX = 0;
}

/* Number of pixels missing at each end of a row */
static
LONG
GetRowInset(
    _Inout_ PSHAPE Shape,
    _In_ LONG Row)
{
    ULONG X = Shape->LastX, Step = 2;

    if (Row >= Shape->Height - Shape->CornerRows)
        Row = Shape->Height - 1 - Row;
    if (Row >= Shape->CornerRows - !(Shape->CornerHeight & 1))
        return 0;
    SetRow(Shape, Shape->AxisY - 2 * (ULONG)Row);

    /* Neighbouring rows end close to each other: search outwards from the last result */
    if (IsCovered(Shape, X))
    {
        while (Shape->AxisX - X >= Step && IsCovered(Shape, X + Step))
        {
            X += Step;
            if (Step < 0x40000000)
                Step *= 2;
        }
    }
    else
    {
        do
        {
            X -= min(Step, X);
            if (Step < 0x40000000)
                Step *= 2;
        } while (!IsCovered(Shape, X));
    }
    for (Step /= 2; Step >= 2; Step /= 2)
    {
        if (Shape->AxisX - X >= Step && IsCovered(Shape, X + Step))
            X += Step;
    }

    Shape->LastX = X;
    return min((LONG)((Shape->AxisX - X) / 2), (Shape->CornerWidth - 1) / 2);
}

/* LIMITS OF ARCS ************************************************************/

static
LONG64
FloorDivide(
    _In_ LONG64 Dividend,
    _In_ LONG64 Divisor)
{
    LONG64 Quotient = Dividend / Divisor;

    return (Dividend % Divisor < 0) ? Quotient - 1 : Quotient;
}

static
VOID
ReduceVector(
    _Inout_ LONG64 *X,
    _Inout_ LONG64 *Y)
{
    while (*X > MAX_LINE_VECTOR || *X < -MAX_LINE_VECTOR || *Y > MAX_LINE_VECTOR || *Y < -MAX_LINE_VECTOR)
    {
        *X /= 2;
        *Y /= 2;
    }
}

/* Columns of a row, counted from the left edge of the shape, that the line allows */
static
COLUMNS
GetAllowedColumns(
    _In_ const HALFPLANE *Line,
    _In_ const SHAPE *Shape,
    _In_ LONG Row)
{
    COLUMNS Span = { 0, Shape->Width };
    LONG CenterX = Shape->Width / 2;
    LONG64 Value = Line->B * ((LONG64)Row - Shape->Height / 2) + Line->C;

    if (Line->A > 0)
        Span.Left = max(0, CenterX - FloorDivide(-Value, Line->A));
    else if (Line->A < 0)
        Span.Right = min(Shape->Width, CenterX + FloorDivide(-Value, -Line->A) + 1);
    else if (Value > 0)
        Span.Right = 0;
    return Span;
}

static
ULONG
GetLimitSpans(
    _In_ const LIMITS *Limits,
    _In_ const SHAPE *Shape,
    _In_ LONG Row,
    _Out_writes_(2) PCOLUMNS Spans)
{
    COLUMNS First, Second;

    First.Left = 0;
    First.Right = Shape->Width;
    if (Limits->Type != LimitNone)
        First = GetAllowedColumns(&Limits->Lines[0], Shape, Row);
    Spans[0] = First;
    if (Limits->Type == LimitNone || Limits->Type == LimitFirst)
        return 1;

    Second = GetAllowedColumns(&Limits->Lines[1], Shape, Row);
    if (Limits->Type == LimitBoth)
    {
        Spans[0].Left = max(First.Left, Second.Left);
        Spans[0].Right = min(First.Right, Second.Right);
        return 1;
    }

    if (First.Left >= First.Right)
    {
        Spans[0] = Second;
        return 1;
    }
    if (Second.Left >= Second.Right)
        return 1;
    if (First.Left <= Second.Right && Second.Left <= First.Right)
    {
        Spans[0].Left = min(First.Left, Second.Left);
        Spans[0].Right = max(First.Right, Second.Right);
        return 1;
    }
    Spans[0] = (First.Left < Second.Left) ? First : Second;
    Spans[1] = (First.Left < Second.Left) ? Second : First;
    return 2;
}

/* Point of the ellipse in the direction of the vector, in units of 1 / Scale pixel */
static
VOID
MoveToEllipse(
    _In_ const SHAPE *Shape,
    _In_ LONG Scale,
    _Inout_ LONG64 *X,
    _Inout_ LONG64 *Y)
{
    LONG RadiusX = Shape->Width / 2;
    LONG RadiusY = Shape->Height / 2;
    double RatioX = (double)*X / max(RadiusX, 1);
    double RatioY = (double)*Y / max(RadiusY, 1);
    double Length = sqrt(RatioX * RatioX + RatioY * RatioY);

    *X = min((LONG64)floor(*X * Scale / Length + 0.5), (LONG64)Scale * (Shape->Width - 1 - RadiusX));
    *Y = min((LONG64)floor(*Y * Scale / Length + 0.5), (LONG64)Scale * (Shape->Height - 1 - RadiusY));
}

/* The y axis points down. Counterclockwise from a vector (X, Y) are the points with Y * Px >= X * Py. */
static
VOID
InitLimits(
    _Out_ PLIMITS Limits,
    _In_ const SHAPE *Shape,
    _In_ INT Left,
    _In_ INT Top,
    _In_ const POINTL *Start,
    _In_ const POINTL *End,
    _In_ BOOL Chord)
{
    LONG64 StartX = (LONG64)Start->x - Left - Shape->Width / 2;
    LONG64 StartY = (LONG64)Start->y - Top - Shape->Height / 2;
    LONG64 EndX = (LONG64)End->x - Left - Shape->Width / 2;
    LONG64 EndY = (LONG64)End->y - Top - Shape->Height / 2;
    LONG64 Cross;

    RtlZeroMemory(Limits, sizeof(*Limits));

    ReduceVector(&StartX, &StartY);
    ReduceVector(&EndX, &EndY);
    if (!StartX && !StartY)
        StartX = 1;
    if (!EndX && !EndY)
        EndX = 1;

    Cross = StartY * EndX - StartX * EndY;
    if (Cross == 0 && StartX * EndX + StartY * EndY > 0)
    {
        Limits->Type = LimitNone;
        return;
    }

    if (Chord)
    {
        LONG Scale = (Shape->Width | Shape->Height) < 0x100000 ? 1024 : 1;
        LONG64 LineX, LineY;

        MoveToEllipse(Shape, Scale, &StartX, &StartY);
        MoveToEllipse(Shape, Scale, &EndX, &EndY);
        LineX = EndX - StartX;
        LineY = EndY - StartY;
        if (!LineX && !LineY)
        {
            /* Both ends are one point: nearly nothing or nearly everything */
            Limits->Type = (Cross > 0) ? LimitFirst : LimitNone;
            Limits->Lines[0].C = 1;
            return;
        }
        ReduceVector(&LineX, &LineY);
        Limits->Type = LimitFirst;
        Limits->Lines[0].A = -LineY;
        Limits->Lines[0].B = -LineX;
        Limits->Lines[0].C = -FloorDivide(LineY * StartX - LineX * StartY, Scale);
        return;
    }

    Limits->Type = (Cross >= 0) ? LimitBoth : LimitEither;
    Limits->Lines[0].A = StartY;
    Limits->Lines[0].B = StartX;
    Limits->Lines[1].A = -EndY;
    Limits->Lines[1].B = -EndX;
}

/* PAINTING ******************************************************************/

static
BOOL
InitPainter(
    _Out_ PPAINTER Painter,
    _In_ PDC pdc,
    _In_ INT Left,
    _In_ INT Top,
    _In_ BOOL Pen)
{
    ASSERT_DC_PREPARED(pdc);

    if (!pdc->dclevel.pSurface)
    {
        EngSetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }

    Painter->pdc = pdc;
    Painter->pbo = Pen ? &pdc->eboLine.BrushObject : &pdc->eboFill.BrushObject;
    Painter->Rop4 = ROP4_FROM_INDEX(pdc->pdcattr->jROP2 == R2_XORPEN ? R3_OPINDEX_PATINVERT : R3_OPINDEX_PATCOPY);
    Painter->Left = Left;
    Painter->Top = Top;
    Painter->Bounds = pdc->co.rclBounds;
    Painter->Count = 0;
    return TRUE;
}

static
BOOL
FlushRows(
    _Inout_ PPAINTER Painter)
{
    BOOL Ret = TRUE;
    ULONG i;

    for (i = 0; i < Painter->Count && Ret; i++)
    {
        POINTL BrushOrigin = Painter->pdc->ptlFillOrigin;

        Ret = IntEngBitBlt(&Painter->pdc->dclevel.pSurface->SurfObj,
                           NULL,
                           NULL,
                           (CLIPOBJ *)&Painter->pdc->co,
                           NULL,
                           &Painter->Pending[i],
                           NULL,
                           NULL,
                           Painter->pbo,
                           &BrushOrigin,
                           Painter->Rop4);
    }
    Painter->Count = 0;
    return Ret;
}

static
BOOL
PaintRows(
    _Inout_ PPAINTER Painter,
    _In_ LONG Row,
    _In_ LONG RowCount,
    _In_reads_(SpanCount) const COLUMNS *Spans,
    _In_ ULONG SpanCount)
{
    RECTL Rects[MAX_ROW_SPANS];
    ULONG Count = 0, i;
    BOOL Same;

    for (i = 0; i < SpanCount; i++)
    {
        LONG64 Left = max(Painter->Left + Spans[i].Left, Painter->Bounds.left);
        LONG64 Right = min(Painter->Left + Spans[i].Right, Painter->Bounds.right);

        if (Left >= Right)
            continue;
        Rects[Count].left = (LONG)Left;
        Rects[Count].right = (LONG)Right;
        Rects[Count].top = (LONG)(Painter->Top + Row);
        Rects[Count].bottom = Rects[Count].top + RowCount;
        Count++;
    }

    Same = (Count == Painter->Count);
    for (i = 0; i < Count && Same; i++)
    {
        Same = Rects[i].left == Painter->Pending[i].left &&
               Rects[i].right == Painter->Pending[i].right &&
               Rects[i].top == Painter->Pending[i].bottom;
    }
    if (Same)
    {
        for (i = 0; i < Count; i++)
            Painter->Pending[i].bottom = Rects[i].bottom;
        return TRUE;
    }

    if (!FlushRows(Painter))
        return FALSE;
    for (i = 0; i < Count; i++)
        Painter->Pending[i] = Rects[i];
    Painter->Count = Count;
    return TRUE;
}

/* PenWidth 0 paints the area, any other value the outline */
static
BOOL
PaintShape(
    _Inout_ PPAINTER Painter,
    _In_ const SHAPE *Box,
    _In_ LONG PenWidth,
    _In_opt_ const LIMITS *Limits)
{
    SHAPE Outer = *Box, Hole;
    LONG64 FirstRow = max(Painter->Bounds.top - Painter->Top, 0);
    LONG64 EndRow = min(Painter->Bounds.bottom - Painter->Top, Box->Height);
    BOOL HasHole = PenWidth > 0 && PenWidth <= (Box->Width - 1) / 2 && PenWidth <= (Box->Height - 1) / 2;
    LONG Row, RowCount, Above, Inset, Below;

    if (FirstRow >= EndRow)
        return TRUE;

    if (HasHole)
    {
        LONG Less = 2 * PenWidth;

        InitShape(&Hole,
                  Box->Width - Less,
                  Box->Height - Less,
                  Box->CornerWidth - Less,
                  Box->CornerHeight - Less);
    }

    Inset = (FirstRow > 0) ? GetRowInset(&Outer, (LONG)FirstRow - 1) : 0;
    Below = GetRowInset(&Outer, (LONG)FirstRow);
    for (Row = (LONG)FirstRow; Row < EndRow; Row += RowCount)
    {
        COLUMNS Parts[2], Spans[MAX_ROW_SPANS], Allowed[2];
        ULONG PartCount = 1, SpanCount = 0, AllowedCount = 1, i, j;

        Above = Inset;
        Inset = Below;
        RowCount = 1;
        Parts[0].Left = Inset;
        Parts[0].Right = (LONG64)Box->Width - Inset;
        if (Row < Box->Height - 1)
            Below = GetRowInset(&Outer, Row + 1);
        if (HasHole && Row >= PenWidth && Row < Box->Height - PenWidth)
        {
            LONG HoleInset = PenWidth + GetRowInset(&Hole, Row - PenWidth);

            HoleInset = max(HoleInset, max((Row < Box->Height / 2) ? Above : Below, Inset + 1));
            if (HoleInset < Box->Width - HoleInset)
            {
                Parts[1].Left = (LONG64)Box->Width - HoleInset;
                Parts[1].Right = Parts[0].Right;
                Parts[0].Right = HoleInset;
                PartCount = 2;
            }
        }

        if (Limits)
        {
            AllowedCount = GetLimitSpans(Limits, Box, Row, Allowed);
        }
        else
        {
            LONG64 Start = (LONG64)max(Box->CornerRows, PenWidth) + 1;
            LONG64 End = min(Box->Height - Start, EndRow);

            Allowed[0].Left = 0;
            Allowed[0].Right = Box->Width;
            if (Row >= Start && Row < End)
            {
                RowCount = (LONG)(End - Row);
                if (End < Box->Height - 1)
                    Below = GetRowInset(&Outer, (LONG)End);
            }
        }

        for (i = 0; i < PartCount; i++)
        {
            for (j = 0; j < AllowedCount; j++)
            {
                Spans[SpanCount].Left = max(Parts[i].Left, Allowed[j].Left);
                Spans[SpanCount].Right = min(Parts[i].Right, Allowed[j].Right);
                if (Spans[SpanCount].Left < Spans[SpanCount].Right)
                    SpanCount++;
            }
        }
        if (!PaintRows(Painter, Row, RowCount, Spans, SpanCount))
            return FALSE;
    }
    return FlushRows(Painter);
}

static
BOOL
DrawShape(
    _In_ PDC pdc,
    _In_ INT Left,
    _In_ INT Top,
    _In_ const SHAPE *Shape,
    _In_ PBRUSH pbrush,
    _In_ BOOL Pen,
    _In_opt_ const LIMITS *Limits)
{
    PAINTER Painter;

    if (!InitPainter(&Painter, pdc, Left, Top, Pen))
        return FALSE;
    if (pbrush->flAttrs & BR_IS_NULL)
        return TRUE;
    return PaintShape(&Painter, Shape, Pen ? max(pbrush->lWidth, 1) : 0, Limits);
}

/* INTERFACE *****************************************************************/

static
BOOL
DrawArc(
    _In_ PDC pdc,
    _In_ INT Left,
    _In_ INT Top,
    _In_ INT Width,
    _In_ INT Height,
    _In_ const POINTL *Start,
    _In_ const POINTL *End,
    _In_ BOOL Chord,
    _In_ PBRUSH pbrush,
    _In_ BOOL Pen)
{
    BOOL Clockwise = (pdc->dclevel.flPath & DCPATH_CLOCKWISE) != 0;
    LIMITS Limits;
    SHAPE Shape;

    if (Width <= 0 || Height <= 0)
        return TRUE;

    InitShape(&Shape, Width, Height, Width, Height);
    InitLimits(&Limits, &Shape, Left, Top, Clockwise ? End : Start, Clockwise ? Start : End, Chord);
    return DrawShape(pdc, Left, Top, &Shape, pbrush, Pen, &Limits);
}

BOOL
FASTCALL
IntFillArc(
    PDC dc,
    INT XLeft,
    INT YLeft,
    INT Width,
    INT Height,
    const POINTL *Start,
    const POINTL *End,
    ARCTYPE arctype)
{
    PBRUSH pbrush;
    BOOL Ret;

    pbrush = BRUSH_ShareLockBrush(dc->pdcattr->hbrush);
    if (!pbrush)
    {
        DPRINT1("No brush for the arc\n");
        EngSetLastError(ERROR_INTERNAL_ERROR);
        return FALSE;
    }
    Ret = DrawArc(dc, XLeft, YLeft, Width, Height, Start, End, arctype == GdiTypeChord, pbrush, FALSE);
    BRUSH_ShareUnlockBrush(pbrush);
    return Ret;
}

BOOL
FASTCALL
IntDrawArc(
    PDC dc,
    INT XLeft,
    INT YLeft,
    INT Width,
    INT Height,
    const POINTL *Start,
    const POINTL *End,
    PBRUSH pbrush)
{
    return DrawArc(dc, XLeft, YLeft, Width, Height, Start, End, FALSE, pbrush, TRUE);
}

static
BOOL
DrawBox(
    _In_ PDC pdc,
    _In_ INT Left,
    _In_ INT Top,
    _In_ LONG64 Width,
    _In_ LONG64 Height,
    _In_ INT CornerWidth,
    _In_ INT CornerHeight,
    _In_ PBRUSH pbrush,
    _In_ BOOL Pen)
{
    SHAPE Shape;

    if (Width <= 0 || Height <= 0)
        return TRUE;

    InitShape(&Shape, (LONG)min(Width, MAXLONG), (LONG)min(Height, MAXLONG), CornerWidth, CornerHeight);
    return DrawShape(pdc, Left, Top, &Shape, pbrush, Pen, NULL);
}

BOOL
FASTCALL
IntDrawEllipse(
    PDC dc,
    INT XLeft,
    INT YLeft,
    INT Width,
    INT Height,
    PBRUSH pbrush)
{
    return DrawBox(dc, XLeft, YLeft, Width, Height, Width, Height, pbrush, TRUE);
}

BOOL
FASTCALL
IntFillEllipse(
    PDC dc,
    INT XLeft,
    INT YLeft,
    INT Width,
    INT Height,
    PBRUSH pbrush)
{
    return DrawBox(dc, XLeft, YLeft, Width, Height, Width, Height, pbrush, FALSE);
}

BOOL
FASTCALL
IntFillRoundRect(
    PDC dc,
    INT Left,
    INT Top,
    INT Right,
    INT Bottom,
    INT Wellipse,
    INT Hellipse,
    PBRUSH pbrush)
{
    return DrawBox(dc, Left, Top, (LONG64)Right - Left, (LONG64)Bottom - Top, Wellipse, Hellipse, pbrush, FALSE);
}

BOOL
FASTCALL
IntDrawRoundRect(
    PDC dc,
    INT Left,
    INT Top,
    INT Right,
    INT Bottom,
    INT Wellipse,
    INT Hellipse,
    PBRUSH pbrush)
{
    return DrawBox(dc, Left, Top, (LONG64)Right - Left, (LONG64)Bottom - Top, Wellipse, Hellipse, pbrush, TRUE);
}
