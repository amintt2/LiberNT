/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the properties of GDI+ pens, line caps, matrices, regions and string formats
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

#define ok_near(Value, Expected) \
    ok(fabs((Value) - (Expected)) < 0.001, "%s is %f, expected %f\n", #Value, (double)(Value), (double)(Expected))

static void TestPen(void)
{
    static const REAL Dashes[] = { 2, 1, 3 };
    GpPen *Pen = NULL, *Copy = NULL;
    GpUnit Unit = 99;
    GpLineCap Cap = 99;
    GpDashCap DashCap = 99;
    GpLineJoin Join = 99;
    GpPenAlignment Mode = 99;
    REAL Value = -1;
    ARGB Color = 0;
    INT Count = -1;

    ok_status(GdipCreatePen1(0xff112233, 2.5, UnitPixel, &Pen), Ok);

    /* The defaults are those the Pen class documents */
    ok_status(GdipGetPenWidth(Pen, &Value), Ok);
    ok_near(Value, 2.5);
    ok_status(GdipGetPenUnit(Pen, &Unit), Ok);
    ok_int(Unit, UnitPixel);
    ok_status(GdipGetPenStartCap(Pen, &Cap), Ok);
    ok_int(Cap, LineCapFlat);
    Cap = 99;
    ok_status(GdipGetPenEndCap(Pen, &Cap), Ok);
    ok_int(Cap, LineCapFlat);
    ok_status(GdipGetPenDashCap197819(Pen, &DashCap), Ok);
    ok_int(DashCap, DashCapFlat);
    ok_status(GdipGetPenLineJoin(Pen, &Join), Ok);
    ok_int(Join, LineJoinMiter);
    ok_status(GdipGetPenMiterLimit(Pen, &Value), Ok);
    ok_near(Value, 10);
    ok_status(GdipGetPenMode(Pen, &Mode), Ok);
    ok_int(Mode, PenAlignmentCenter);
    ok_status(GdipGetPenDashOffset(Pen, &Value), Ok);
    ok_near(Value, 0);
    ok_status(GdipGetPenDashCount(Pen, &Count), Ok);
    ok_int(Count, 0);

    ok_status(GdipSetPenColor(Pen, 0x80445566), Ok);
    GdipGetPenColor(Pen, &Color);
    ok_hex(Color, 0x80445566);
    ok_status(GdipSetPenLineCap197819(Pen, LineCapRound, LineCapArrowAnchor, DashCapTriangle), Ok);
    GdipGetPenStartCap(Pen, &Cap);
    ok_int(Cap, LineCapRound);
    GdipGetPenEndCap(Pen, &Cap);
    ok_int(Cap, LineCapArrowAnchor);
    GdipGetPenDashCap197819(Pen, &DashCap);
    ok_int(DashCap, DashCapTriangle);
    ok_status(GdipSetPenDashCap197819(Pen, DashCapRound), Ok);
    GdipGetPenDashCap197819(Pen, &DashCap);
    ok_int(DashCap, DashCapRound);
    GdipSetPenLineJoin(Pen, LineJoinBevel);
    GdipGetPenLineJoin(Pen, &Join);
    ok_int(Join, LineJoinBevel);
    ok_status(GdipSetPenMiterLimit(Pen, 4), Ok);
    GdipGetPenMiterLimit(Pen, &Value);
    ok_near(Value, 4);
    ok_status(GdipSetPenDashOffset(Pen, 1.5), Ok);
    GdipGetPenDashOffset(Pen, &Value);
    ok_near(Value, 1.5);
    GdipSetPenDashArray(Pen, Dashes, 3);
    GdipGetPenDashCount(Pen, &Count);
    ok_int(Count, 3);
    ok_status(GdipSetPenMode(Pen, PenAlignmentInset), Ok);
    GdipGetPenMode(Pen, &Mode);
    ok_int(Mode, PenAlignmentInset);

    ok_status(GdipClonePen(Pen, &Copy), Ok);
    GdipSetPenWidth(Pen, 9);
    GdipSetPenColor(Pen, 0xff000000);
    GdipGetPenWidth(Copy, &Value);
    ok_near(Value, 2.5);
    GdipGetPenColor(Copy, &Color);
    ok_hex(Color, 0x80445566);
    GdipGetPenDashCount(Copy, &Count);
    ok_int(Count, 3);
    GdipDeletePen(Copy);

    ok_status(GdipClonePen(NULL, &Copy), InvalidParameter);
    ok_status(GdipGetPenWidth(NULL, &Value), InvalidParameter);
    ok_status(GdipGetPenUnit(Pen, NULL), InvalidParameter);
    ok_status(GdipGetPenStartCap(Pen, NULL), InvalidParameter);
    ok_status(GdipGetPenEndCap(NULL, &Cap), InvalidParameter);
    ok_status(GdipGetPenDashCap197819(Pen, NULL), InvalidParameter);
    ok_status(GdipGetPenLineJoin(Pen, NULL), InvalidParameter);
    ok_status(GdipGetPenMiterLimit(Pen, NULL), InvalidParameter);
    ok_status(GdipGetPenMode(NULL, &Mode), InvalidParameter);
    ok_status(GdipGetPenDashOffset(Pen, NULL), InvalidParameter);
    ok_status(GdipGetPenDashCount(Pen, NULL), InvalidParameter);
    ok_status(GdipSetPenColor(NULL, 0), InvalidParameter);
    ok_status(GdipSetPenLineCap197819(NULL, 0, 0, 0), InvalidParameter);
    ok_status(GdipSetPenDashCap197819(NULL, DashCapRound), InvalidParameter);
    ok_status(GdipSetPenMiterLimit(NULL, 4), InvalidParameter);
    ok_status(GdipSetPenDashOffset(NULL, 1), InvalidParameter);
    ok_status(GdipSetPenMode(NULL, PenAlignmentInset), InvalidParameter);
    GdipDeletePen(Pen);
}

static void TestCaps(void)
{
    GpAdjustableArrowCap *Arrow = NULL;
    GpCustomLineCap *Copy = NULL;
    BOOL Filled = -1;
    REAL Value = 0;

    ok_status(GdipCreateAdjustableArrowCap(4, 6, TRUE, &Arrow), Ok);
    ok_status(GdipSetAdjustableArrowCapWidth(Arrow, 8), Ok);
    GdipGetAdjustableArrowCapWidth(Arrow, &Value);
    ok_near(Value, 8);
    GdipGetAdjustableArrowCapHeight(Arrow, &Value);
    ok_near(Value, 4);
    ok_status(GdipSetAdjustableArrowCapFillState(Arrow, FALSE), Ok);
    GdipGetAdjustableArrowCapFillState(Arrow, &Filled);
    ok_int(Filled, FALSE);
    ok_status(GdipCloneCustomLineCap((GpCustomLineCap *)Arrow, &Copy), Ok);
    GdipSetAdjustableArrowCapWidth(Arrow, 3);
    GdipGetAdjustableArrowCapWidth((GpAdjustableArrowCap *)Copy, &Value);
    ok_near(Value, 8);
    ok_status(GdipSetAdjustableArrowCapWidth(NULL, 8), InvalidParameter);
    ok_status(GdipSetAdjustableArrowCapFillState(NULL, FALSE), InvalidParameter);
    ok_status(GdipCloneCustomLineCap(NULL, &Copy), InvalidParameter);
    GdipDeleteCustomLineCap(Copy);
    GdipDeleteCustomLineCap((GpCustomLineCap *)Arrow);
}

static void CheckMatrix(int Line, GpMatrix *Matrix, REAL a, REAL b, REAL c, REAL d, REAL e, REAL f)
{
    REAL m[6] = { 0 };

    GdipGetMatrixElements(Matrix, m);
    ok_(__FILE__, Line)(fabs(m[0] - a) < 0.001 && fabs(m[1] - b) < 0.001 && fabs(m[2] - c) < 0.001
                        && fabs(m[3] - d) < 0.001 && fabs(m[4] - e) < 0.001 && fabs(m[5] - f) < 0.001,
                        "matrix (%f, %f, %f, %f, %f, %f)\n", m[0], m[1], m[2], m[3], m[4], m[5]);
}

static void TestMatrix(void)
{
    static const GpRect Rect = { 0, 0, 10, 10 };
    static const GpPoint Corners[] = { { 5, 7 }, { 25, 7 }, { 5, 37 } };
    GpMatrix *Matrix = NULL, *Other = NULL, *Copy = NULL;
    GpPointF Point = { 1, 2 };
    GpPoint Points[] = { { 1, 2 }, { 10, 0 } };

    /* The rectangle becomes the parallelogram: scale (2, 3), move (5, 7) */
    ok_status(GdipCreateMatrix3I(&Rect, Corners, &Matrix), Ok);
    CheckMatrix(__LINE__, Matrix, 2, 0, 0, 3, 5, 7);
    ok_status(GdipCreateMatrix3I(NULL, Corners, &Copy), InvalidParameter);

    ok_status(GdipCloneMatrix(Matrix, &Copy), Ok);
    ok_status(GdipCloneMatrix(NULL, &Other), InvalidParameter);
    GdipCreateMatrix2(1, 0, 0, 1, 10, 20, &Other);
    ok_status(GdipMultiplyMatrix(Matrix, Other, MatrixOrderAppend), Ok);
    CheckMatrix(__LINE__, Matrix, 2, 0, 0, 3, 15, 27);
    CheckMatrix(__LINE__, Copy, 2, 0, 0, 3, 5, 7);
    ok_status(GdipMultiplyMatrix(Copy, Other, MatrixOrderPrepend), Ok);
    CheckMatrix(__LINE__, Copy, 2, 0, 0, 3, 25, 67);
    ok_status(GdipMultiplyMatrix(NULL, Other, MatrixOrderAppend), InvalidParameter);

    ok_status(GdipTransformMatrixPointsI(Matrix, Points, 2), Ok);
    ok(Points[0].X == 17 && Points[0].Y == 33, "point (%d, %d)\n", Points[0].X, Points[0].Y);
    ok(Points[1].X == 35 && Points[1].Y == 27, "point (%d, %d)\n", Points[1].X, Points[1].Y);
    ok_status(GdipTransformMatrixPointsI(Matrix, NULL, 2), InvalidParameter);

    /* A vector is not moved */
    ok_status(GdipVectorTransformMatrixPoints(Matrix, &Point, 1), Ok);
    ok_near(Point.X, 2);
    ok_near(Point.Y, 6);
    Points[0].X = 1;
    Points[0].Y = 2;
    ok_status(GdipVectorTransformMatrixPointsI(Matrix, Points, 1), Ok);
    ok(Points[0].X == 2 && Points[0].Y == 6, "vector (%d, %d)\n", Points[0].X, Points[0].Y);
    ok_status(GdipVectorTransformMatrixPoints(NULL, &Point, 1), InvalidParameter);
    ok_status(GdipVectorTransformMatrixPointsI(Matrix, NULL, 1), InvalidParameter);
    GdipDeleteMatrix(Matrix);
    GdipDeleteMatrix(Other);
    GdipDeleteMatrix(Copy);
}

static void TestRegion(void)
{
    static const GpRect Rect = { 10, 20, 30, 40 };
    GpRegion *Region = NULL, *Copy = NULL;
    GpBitmap *Bitmap = NULL;
    GpGraphics *Graphics = NULL;
    GpRect Bounds = { 0 };

    GdipCreateBitmapFromScan0(100, 100, 0, PixelFormat32bppARGB, NULL, &Bitmap);
    GdipGetImageGraphicsContext((GpImage *)Bitmap, &Graphics);
    GdipCreateRegionRectI(&Rect, &Region);
    ok_status(GdipCloneRegion(Region, &Copy), Ok);
    ok_status(GdipCloneRegion(Region, NULL), InvalidParameter);
    ok_status(GdipTranslateRegionI(Region, 5, -5), Ok);
    ok_status(GdipTranslateRegionI(NULL, 5, -5), InvalidParameter);
    ok_status(GdipGetRegionBoundsI(Region, Graphics, &Bounds), Ok);
    ok(Bounds.X == 15 && Bounds.Y == 15 && Bounds.Width == 30 && Bounds.Height == 40, "bounds (%d, %d, %d, %d)\n", Bounds.X, Bounds.Y, Bounds.Width, Bounds.Height);
    GdipGetRegionBoundsI(Copy, Graphics, &Bounds);
    ok(Bounds.X == 10 && Bounds.Y == 20, "bounds of the copy (%d, %d)\n", Bounds.X, Bounds.Y);
    ok_status(GdipGetRegionBoundsI(Region, NULL, &Bounds), InvalidParameter);
    ok_status(GdipGetRegionBoundsI(Region, Graphics, NULL), InvalidParameter);
    GdipDeleteRegion(Region);
    GdipDeleteRegion(Copy);
    GdipDeleteGraphics(Graphics);
    GdipDisposeImage((GpImage *)Bitmap);
}

static void TestStringFormat(void)
{
    GpStringFormat *Format = NULL, *Copy = NULL;
    StringTrimming Trimming = 99;
    INT Prefix = 99;

    GdipCreateStringFormat(0, LANG_NEUTRAL, &Format);
    ok_status(GdipSetStringFormatTrimming(Format, StringTrimmingEllipsisPath), Ok);
    GdipGetStringFormatTrimming(Format, &Trimming);
    ok_int(Trimming, StringTrimmingEllipsisPath);
    ok_status(GdipSetStringFormatHotkeyPrefix(Format, HotkeyPrefixHide), Ok);
    GdipGetStringFormatHotkeyPrefix(Format, &Prefix);
    ok_int(Prefix, HotkeyPrefixHide);
    ok_status(GdipCloneStringFormat(Format, &Copy), Ok);
    GdipSetStringFormatTrimming(Format, StringTrimmingNone);
    GdipGetStringFormatTrimming(Copy, &Trimming);
    ok_int(Trimming, StringTrimmingEllipsisPath);
    ok_status(GdipSetStringFormatHotkeyPrefix(Format, 3), InvalidParameter);
    ok_status(GdipSetStringFormatTrimming(NULL, StringTrimmingNone), InvalidParameter);
    ok_status(GdipCloneStringFormat(NULL, &Copy), InvalidParameter);
    GdipDeleteStringFormat(Format);
    GdipDeleteStringFormat(Copy);
}

START_TEST(FlatPen)
{
    struct GdiplusStartupInput Input = { 1 };
    ULONG_PTR Token;

    ok_status(GdiplusStartup(&Token, &Input, NULL), Ok);
    TestPen();
    TestCaps();
    TestMatrix();
    TestRegion();
    TestStringFormat();
    GdiplusShutdown(Token);
}
