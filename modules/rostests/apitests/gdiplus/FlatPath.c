/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the integer variants and the state functions of GDI+ paths
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <math.h>
#include <objbase.h>
#include <gdiplus.h>

#define ok_status(Call, Expected) \
    do \
    { \
        GpStatus Status_ = (Call); \
        ok(Status_ == (Expected), "%s: status %d, expected %d\n", #Call, Status_, (Expected)); \
    } while (0)

#define START PathPointTypeStart
#define LINE  PathPointTypeLine
#define CURVE PathPointTypeBezier
#define CLOSE PathPointTypeCloseSubpath

static GpPath *Path;

static void CheckCount(int Line, INT Expected)
{
    INT Count = -1;

    GdipGetPointCount(Path, &Count);
    ok_(__FILE__, Line)(Count == Expected, "%d points, expected %d\n", Count, Expected);
}

static void CheckPoint(int Line, INT Index, REAL X, REAL Y, BYTE Type)
{
    GpPointF Points[40];
    BYTE Types[40];
    INT Count = 0;

    GdipGetPointCount(Path, &Count);
    ok_(__FILE__, Line)(Index < Count && Count <= 40, "no point %d of %d\n", Index, Count);
    if (Index >= Count || Count > 40)
        return;
    GdipGetPathPoints(Path, Points, Count);
    GdipGetPathTypes(Path, Types, Count);
    ok_(__FILE__, Line)(fabs(Points[Index].X - X) < 0.01 && fabs(Points[Index].Y - Y) < 0.01,
                        "point %d is (%f, %f), expected (%f, %f)\n", Index, Points[Index].X, Points[Index].Y, X, Y);
    ok_(__FILE__, Line)(Types[Index] == Type, "type %d is %#x, expected %#x\n", Index, Types[Index], Type);
}

#define ok_count(Expected) CheckCount(__LINE__, Expected)
#define ok_point(Index, X, Y, Type) CheckPoint(__LINE__, Index, X, Y, Type)

static void TestFigures(void)
{
    static const GpPoint Points[] = { { 0, 0 }, { 30, 0 }, { 30, 40 }, { 0, 40 }, { -10, 20 }, { -20, 10 }, { -30, 0 } };
    static const GpRect Rects[] = { { 1, 2, 10, 20 }, { 5, 5, 3, 3 } };

    GdipResetPath(Path);
    ok_status(GdipAddPathLine2I(Path, Points, 3), Ok);
    ok_count(3);
    ok_point(0, 0, 0, START);
    ok_point(1, 30, 0, LINE);
    ok_point(2, 30, 40, LINE);
    ok_status(GdipAddPathLine2I(NULL, Points, 3), InvalidParameter);
    ok_status(GdipAddPathLine2I(Path, NULL, 3), InvalidParameter);
    ok_status(GdipAddPathLine2I(Path, Points, 0), InvalidParameter);
    ok_count(3);

    GdipResetPath(Path);
    ok_status(GdipAddPathPolygonI(Path, Points, 4), Ok);
    ok_count(4);
    ok_point(0, 0, 0, START);
    ok_point(3, 0, 40, LINE | CLOSE);
    ok_status(GdipAddPathPolygonI(Path, Points, 2), InvalidParameter);
    ok_status(GdipAddPathPolygonI(NULL, Points, 4), InvalidParameter);

    GdipResetPath(Path);
    ok_status(GdipAddPathRectanglesI(Path, Rects, 2), Ok);
    ok_count(8);
    ok_point(0, 1, 2, START);
    ok_point(1, 11, 2, LINE);
    ok_point(2, 11, 22, LINE);
    ok_point(3, 1, 22, LINE | CLOSE);
    ok_point(4, 5, 5, START);
    ok_point(7, 5, 8, LINE | CLOSE);
    ok_status(GdipAddPathRectanglesI(Path, NULL, 2), InvalidParameter);
    ok_status(GdipAddPathRectanglesI(Path, Rects, 0), InvalidParameter);

    GdipResetPath(Path);
    ok_status(GdipAddPathBezierI(Path, 1, 2, 3, 4, 5, 6, 7, 8), Ok);
    ok_count(4);
    ok_point(0, 1, 2, START);
    ok_point(1, 3, 4, CURVE);
    ok_point(2, 5, 6, CURVE);
    ok_point(3, 7, 8, CURVE);
    ok_status(GdipAddPathBezierI(NULL, 1, 2, 3, 4, 5, 6, 7, 8), InvalidParameter);

    GdipResetPath(Path);
    ok_status(GdipAddPathBeziersI(Path, Points, 7), Ok);
    ok_count(7);
    ok_point(0, 0, 0, START);
    ok_point(3, 0, 40, CURVE);
    ok_point(6, -30, 0, CURVE);
    ok_status(GdipAddPathBeziersI(Path, Points, 6), InvalidParameter);
    ok_status(GdipAddPathBeziersI(Path, NULL, 7), InvalidParameter);
}

static void TestArcs(void)
{
    /* The distance of the control points of a quarter circle */
    const REAL Kappa = 50 * 0.5522847;

    GdipResetPath(Path);
    ok_status(GdipAddPathArcI(Path, 0, 0, 100, 100, 0, 90), Ok);
    ok_count(4);
    ok_point(0, 100, 50, START);
    ok_point(1, 100, 50 + Kappa, CURVE);
    ok_point(2, 50 + Kappa, 100, CURVE);
    ok_point(3, 50, 100, CURVE);
    ok_status(GdipAddPathArcI(NULL, 0, 0, 100, 100, 0, 90), InvalidParameter);
    ok_status(GdipAddPathArcI(Path, 0, 0, 0, 100, 0, 90), InvalidParameter);

    GdipResetPath(Path);
    ok_status(GdipAddPathPieI(Path, 0, 0, 100, 100, 0, 90), Ok);
    ok_count(5);
    ok_point(0, 50, 50, START);
    ok_point(1, 100, 50, LINE);
    ok_point(4, 50, 100, CURVE | CLOSE);
    ok_status(GdipAddPathPieI(NULL, 0, 0, 100, 100, 0, 90), InvalidParameter);

    GdipResetPath(Path);
    ok_status(GdipAddPathEllipseI(Path, 0, 0, 100, 60), Ok);
    ok_count(13);
    ok_point(0, 100, 30, START);
    ok_point(3, 50, 60, CURVE);
    ok_point(6, 0, 30, CURVE);
    ok_point(9, 50, 0, CURVE);
    ok_point(12, 100, 30, CURVE | CLOSE);
    ok_status(GdipAddPathEllipseI(NULL, 0, 0, 100, 60), InvalidParameter);
}

static void TestCurves(void)
{
    static const GpPoint Points[] = { { 0, 0 }, { 30, 30 }, { 60, 0 }, { 90, 30 } };

    GdipResetPath(Path);
    ok_status(GdipAddPathCurveI(Path, Points, 4), Ok);
    ok_count(10);
    ok_point(0, 0, 0, START);
    ok_point(3, 30, 30, CURVE);
    ok_point(6, 60, 0, CURVE);
    ok_point(9, 90, 30, CURVE);
    ok_status(GdipAddPathCurveI(Path, Points, 1), InvalidParameter);
    ok_status(GdipAddPathCurveI(Path, NULL, 4), InvalidParameter);

    /* A tension of 0 gives straight lines: the control points are the points */
    GdipResetPath(Path);
    ok_status(GdipAddPathCurve2I(Path, Points, 4, 0), Ok);
    ok_count(10);
    ok_point(1, 0, 0, CURVE);
    ok_point(2, 30, 30, CURVE);
    ok_point(4, 30, 30, CURVE);
    ok_point(5, 60, 0, CURVE);
    ok_status(GdipAddPathCurve2I(NULL, Points, 4, 0), InvalidParameter);

    GdipResetPath(Path);
    ok_status(GdipAddPathCurve3I(Path, Points, 4, 1, 2, 0.5), Ok);
    ok_count(7);
    ok_point(0, 30, 30, START);
    ok_point(3, 60, 0, CURVE);
    ok_point(6, 90, 30, CURVE);
    ok_status(GdipAddPathCurve3I(Path, Points, 4, 1, 3, 0.5), InvalidParameter);

    GdipResetPath(Path);
    ok_status(GdipAddPathClosedCurveI(Path, Points, 4), Ok);
    ok_count(13);
    ok_point(3, 30, 30, CURVE);
    ok_point(12, 0, 0, CURVE | CLOSE);
    ok_status(GdipAddPathClosedCurveI(Path, NULL, 4), InvalidParameter);

    GdipResetPath(Path);
    ok_status(GdipAddPathClosedCurve2I(Path, Points, 4, 0), Ok);
    ok_count(13);
    ok_point(1, 0, 0, CURVE);
    ok_point(2, 30, 30, CURVE);
    ok_point(12, 0, 0, CURVE | CLOSE);
    ok_status(GdipAddPathClosedCurve2I(NULL, Points, 4, 0), InvalidParameter);
}

static void TestState(void)
{
    static const GpPoint Points[] = { { 0, 0 }, { 10, 0 }, { 10, 10 } };
    static const BYTE Types[] = { START, LINE, LINE | CLOSE };
    GpPoint Read[3] = { { 7, 7 } };    GpPoint More[8];
    UINT Extra;

    GpFillMode Mode = 99;
    GpPath *Copy = NULL, *Created = NULL, *Saved = Path;
    GpPen *Pen = NULL;
    GpRect Rect;
    BOOL Result;
    INT Count;

    GdipResetPath(Path);
    ok_status(GdipGetPathFillMode(Path, &Mode), Ok);
    ok_int(Mode, FillModeAlternate);
    ok_status(GdipSetPathFillMode(Path, FillModeWinding), Ok);
    GdipGetPathFillMode(Path, &Mode);
    ok_int(Mode, FillModeWinding);
    ok_status(GdipGetPathFillMode(Path, NULL), InvalidParameter);
    ok_status(GdipSetPathFillMode(NULL, FillModeWinding), InvalidParameter);

    GdipAddPathRectangleI(Path, 10, 20, 30, 40);
    ok_status(GdipClonePath(Path, &Copy), Ok);
    ok_status(GdipClonePath(Path, NULL), InvalidParameter);
    ok_status(GdipClonePath(NULL, &Created), InvalidParameter);
    GdipResetPath(Path);
    Path = Copy;
    ok_count(4);
    ok_point(2, 40, 60, LINE);
    GdipGetPathFillMode(Copy, &Mode);
    ok_int(Mode, FillModeWinding);

    ok_status(GdipGetPathWorldBoundsI(Copy, &Rect, NULL, NULL), Ok);
    ok(Rect.X == 10 && Rect.Y == 20 && Rect.Width == 30 && Rect.Height == 40, "bounds (%d, %d, %d, %d)\n", Rect.X, Rect.Y, Rect.Width, Rect.Height);
    ok_status(GdipGetPathWorldBoundsI(Copy, NULL, NULL, NULL), InvalidParameter);

    ok_status(GdipIsVisiblePathPointI(Copy, 20, 30, NULL, &Result), Ok);
    ok_int(Result, TRUE);
    ok_status(GdipIsVisiblePathPointI(Copy, 5, 30, NULL, &Result), Ok);
    ok_int(Result, FALSE);
    ok_status(GdipIsVisiblePathPointI(Copy, 5, 30, NULL, NULL), InvalidParameter);

    GdipCreatePen1(0xff000000, 6, UnitPixel, &Pen);
    ok_status(GdipIsOutlineVisiblePathPointI(Copy, 11, 40, Pen, NULL, &Result), Ok);
    ok_int(Result, TRUE);
    ok_status(GdipIsOutlineVisiblePathPointI(Copy, 25, 40, Pen, NULL, &Result), Ok);
    ok_int(Result, FALSE);
    ok_status(GdipIsOutlineVisiblePathPointI(Copy, 25, 40, NULL, NULL, &Result), InvalidParameter);
    GdipDeletePen(Pen);
    GdipDeletePath(Copy);
    Path = Saved;

    ok_status(GdipCreatePath2I(Points, Types, 3, FillModeWinding, &Created), Ok);
    Path = Created;
    ok_count(3);
    ok_point(2, 10, 10, LINE | CLOSE);
    ok_status(GdipGetPathPointsI(Created, Read, 3), Ok);
    ok(!memcmp(Read, Points, sizeof(Points)), "wrong points\n");
    ok_status(GdipGetPathPointsI(Created, Read, 2), InsufficientBuffer);
    /* A larger array: the rest stays */
    memset(More, 0x55, sizeof(More));
    ok_status(GdipGetPathPointsI(Created, More, 8), Ok);
    ok(!memcmp(More, Points, sizeof(Points)), "wrong points\n");
    for (Extra = 3; Extra < 8; Extra++)
        ok(More[Extra].X == 0x55555555 && More[Extra].Y == 0x55555555, "point %u was written: (%d, %d)\n", Extra, More[Extra].X, More[Extra].Y);
    ok_status(GdipGetPathPointsI(Created, NULL, 3), InvalidParameter);
    ok_status(GdipCreatePath2I(NULL, Types, 3, FillModeWinding, &Copy), InvalidParameter);
    GdipDeletePath(Created);
    Path = Saved;

    GdipResetPath(Path);
    GdipAddPathLineI(Path, 0, 0, 10, 0);
    GdipStartPathFigure(Path);
    GdipAddPathLineI(Path, 0, 5, 10, 5);
    ok_status(GdipClosePathFigures(Path), Ok);
    ok_count(4);
    ok_point(1, 10, 0, LINE | CLOSE);
    ok_point(3, 10, 5, LINE | CLOSE);
    ok_status(GdipClosePathFigures(NULL), InvalidParameter);

    GdipResetPath(Path);
    GdipAddPathLineI(Path, 0, 0, 10, 0);
    GdipSetPathMarker(Path);
    ok_point(1, 10, 0, LINE | PathPointTypePathMarker);
    ok_status(GdipClearPathMarkers(Path), Ok);
    ok_point(1, 10, 0, LINE);
    ok_status(GdipClearPathMarkers(NULL), InvalidParameter);
    GdipGetPointCount(Path, &Count);
    ok_int(Count, 2);
}

static void TestIterator(void)
{
    GpPathIterator *Iterator = NULL;
    GpPointF Points[8];
    BYTE Types[8];
    INT Count = -1, Start, End;
    BOOL Closed;

    GdipResetPath(Path);
    GdipAddPathLineI(Path, 1, 2, 3, 4);
    GdipStartPathFigure(Path);
    GdipAddPathLineI(Path, 5, 6, 7, 8);
    ok_status(GdipCreatePathIter(&Iterator, Path), Ok);

    ok_status(GdipPathIterEnumerate(Iterator, &Count, Points, Types, 8), Ok);
    ok_int(Count, 4);
    ok(Points[0].X == 1 && Points[3].Y == 8, "wrong points\n");
    ok_int(Types[2], START);
    ok_status(GdipPathIterEnumerate(Iterator, NULL, Points, Types, 8), InvalidParameter);

    ok_status(GdipPathIterCopyData(Iterator, &Count, Points, Types, 1, 2), Ok);
    ok_int(Count, 2);
    ok(Points[0].X == 3 && Points[1].X == 5, "wrong points\n");
    ok_int(Types[0], LINE);
    ok_int(Types[1], START);
    ok_status(GdipPathIterCopyData(Iterator, &Count, NULL, Types, 1, 2), InvalidParameter);

    GdipPathIterNextSubpath(Iterator, &Count, &Start, &End, &Closed);
    ok_int(Start, 0);
    GdipPathIterNextSubpath(Iterator, &Count, &Start, &End, &Closed);
    ok_int(Start, 2);
    ok_status(GdipPathIterRewind(Iterator), Ok);
    GdipPathIterNextSubpath(Iterator, &Count, &Start, &End, &Closed);
    ok_int(Start, 0);
    ok_int(End, 1);
    ok_status(GdipPathIterRewind(NULL), InvalidParameter);
    GdipDeletePathIter(Iterator);
}

START_TEST(FlatPath)
{
    struct GdiplusStartupInput Input = { 1 };
    ULONG_PTR Token;

    ok_status(GdiplusStartup(&Token, &Input, NULL), Ok);
    ok_status(GdipCreatePath(FillModeAlternate, &Path), Ok);
    TestFigures();
    TestArcs();
    TestCurves();
    TestState();
    TestIterator();
    GdipDeletePath(Path);
    GdiplusShutdown(Token);
}
