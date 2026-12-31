/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the properties of GDI+ gradient, texture and hatch brushes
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

#define RED  0xffff0000
#define BLUE 0xff0000ff

static void CheckMatrix(int Line, GpMatrix *Matrix, REAL a, REAL b, REAL c, REAL d, REAL e, REAL f)
{
    REAL m[6] = { 0 };

    GdipGetMatrixElements(Matrix, m);
    ok_(__FILE__, Line)(fabs(m[0] - a) < 0.001 && fabs(m[1] - b) < 0.001 && fabs(m[2] - c) < 0.001
                        && fabs(m[3] - d) < 0.001 && fabs(m[4] - e) < 0.001 && fabs(m[5] - f) < 0.001,
                        "matrix (%f, %f, %f, %f, %f, %f)\n", m[0], m[1], m[2], m[3], m[4], m[5]);
}

#define ok_matrix(...) CheckMatrix(__LINE__, Matrix, __VA_ARGS__)

static void TestLine(void)
{
    static const GpRect Rect = { 10, 20, 30, 40 };
    static const GpPoint From = { 0, 0 }, To = { 100, 0 };
    GpLineGradient *Line = NULL, *Other = NULL;
    GpMatrix *Matrix = NULL;
    GpWrapMode Mode = 99;
    ARGB Colors[2] = { 0 };
    REAL Factors[600], Positions[600];
    BOOL Gamma = -1;
    GpRect Bounds = { 0 };
    INT Count = 0, i;
    REAL Peak = 0;

    GdipCreateMatrix(&Matrix);
    ok_status(GdipCreateLineBrushFromRectI(&Rect, RED, BLUE, LinearGradientModeHorizontal, WrapModeTile, &Line), Ok);
    ok_status(GdipGetLineRectI(Line, &Bounds), Ok);
    ok(!memcmp(&Bounds, &Rect, sizeof(Rect)), "rectangle (%d, %d, %d, %d)\n", Bounds.X, Bounds.Y, Bounds.Width, Bounds.Height);
    ok_status(GdipGetLineWrapMode(Line, &Mode), Ok);
    ok_int(Mode, WrapModeTile);
    ok_status(GdipSetLineWrapMode(Line, WrapModeTileFlipXY), Ok);
    GdipGetLineWrapMode(Line, &Mode);
    ok_int(Mode, WrapModeTileFlipXY);
    /* A gradient cannot be clamped */
    ok_status(GdipSetLineWrapMode(Line, WrapModeClamp), InvalidParameter);
    ok_status(GdipSetLineColors(Line, 0xff112233, 0x80445566), Ok);
    GdipGetLineColors(Line, Colors);
    ok_hex(Colors[0], 0xff112233);
    ok_hex(Colors[1], 0x80445566);
    ok_status(GdipSetLineGammaCorrection(Line, TRUE), Ok);
    GdipGetLineGammaCorrection(Line, &Gamma);
    ok_int(Gamma, TRUE);

    ok_status(GdipSetLineSigmaBlend(Line, 0.5, 0.75), Ok);
    GdipGetLineBlendCount(Line, &Count);
    ok(Count > 2 && Count <= 600, "%d factors\n", Count);
    if (Count > 2 && Count <= 600)
    {
        GdipGetLineBlend(Line, Factors, Positions, Count);
        for (i = 0; i < Count; i++)
            if (Factors[i] > Peak) Peak = Factors[i];
        ok_near(Factors[0], 0);
        ok_near(Factors[Count - 1], 0);
        ok_near(Positions[0], 0);
        ok_near(Positions[Count - 1], 1);
        ok_near(Peak, 0.75);
    }
    ok_status(GdipSetLineSigmaBlend(Line, 1.5, 1), InvalidParameter);

    GdipResetLineTransform(Line);
    ok_status(GdipRotateLineTransform(Line, 90, MatrixOrderPrepend), Ok);
    GdipGetLineTransform(Line, Matrix);
    ok_matrix(0, 1, -1, 0, 0, 0);
    ok_status(GdipRotateLineTransform(NULL, 90, MatrixOrderPrepend), InvalidParameter);
    GdipDeleteBrush((GpBrush *)Line);

    ok_status(GdipCreateLineBrushI(&From, &To, RED, BLUE, WrapModeTile, &Other), Ok);
    GdipGetLineColors(Other, Colors);
    ok_hex(Colors[0], RED);
    ok_hex(Colors[1], BLUE);
    GdipDeleteBrush((GpBrush *)Other);
    ok_status(GdipCreateLineBrushI(&From, &To, RED, BLUE, WrapModeClamp, &Other), InvalidParameter);
    ok_status(GdipCreateLineBrushI(NULL, &To, RED, BLUE, WrapModeTile, &Other), InvalidParameter);
    ok_status(GdipCreateLineBrushFromRectWithAngleI(&Rect, RED, BLUE, 0, FALSE, WrapModeTile, &Other), Ok);
    GdipGetLineRectI(Other, &Bounds);
    ok(!memcmp(&Bounds, &Rect, sizeof(Rect)), "rectangle (%d, %d, %d, %d)\n", Bounds.X, Bounds.Y, Bounds.Width, Bounds.Height);
    GdipDeleteBrush((GpBrush *)Other);
    {
        static const GpRectF Tall = { 1, 2, 30, 60 };
        static const GpRect TallI = { 1, 2, 30, 60 };
        GpMatrix *Expected = NULL;
        REAL m[6] = { 0 };

        GdipCreateMatrix(&Expected);
        GdipCreateLineBrushFromRectWithAngle(&Tall, RED, BLUE, 90, FALSE, WrapModeTile, &Other);
        GdipGetLineTransform(Other, Expected);
        GdipGetMatrixElements(Expected, m);
        GdipDeleteBrush((GpBrush *)Other);
        ok_status(GdipCreateLineBrushFromRectWithAngleI(&TallI, RED, BLUE, 90, FALSE, WrapModeTile, &Other), Ok);
        GdipGetLineTransform(Other, Matrix);
        ok_matrix(m[0], m[1], m[2], m[3], m[4], m[5]);
        /* The colors change from the top to the bottom: the x axis of the brush points down */
        ok(fabs(m[0]) < 0.001 && m[1] > 0, "x axis (%f, %f)\n", m[0], m[1]);
        GdipDeleteBrush((GpBrush *)Other);
        GdipDeleteMatrix(Expected);
    }
    ok_status(GdipCreateLineBrushFromRectWithAngleI(NULL, RED, BLUE, 0, FALSE, WrapModeTile, &Other), InvalidParameter);
    ok_status(GdipCreateLineBrushFromRectI(NULL, RED, BLUE, LinearGradientModeHorizontal, WrapModeTile, &Other), InvalidParameter);
    ok_status(GdipGetLineRectI(NULL, &Bounds), InvalidParameter);
    ok_status(GdipGetLineWrapMode(NULL, &Mode), InvalidParameter);
    ok_status(GdipSetLineColors(NULL, 0, 0), InvalidParameter);
    ok_status(GdipSetLineGammaCorrection(NULL, TRUE), InvalidParameter);
    GdipDeleteMatrix(Matrix);
}

static void TestPathGradient(void)
{
    static const GpPoint Points[] = { { 0, 0 }, { 40, 0 }, { 40, 20 }, { 0, 20 } };
    GpPathGradient *Gradient = NULL;
    GpMatrix *Matrix = NULL, *Move = NULL;
    GpWrapMode Mode = 99;
    ARGB Color = 0;
    GpPoint Center = { 0 };
    GpRect Bounds = { 0 };
    REAL X = -1, Y = -1, Factors[600], Positions[600];
    BOOL Gamma = -1;
    INT Count = 0;

    GdipCreateMatrix(&Matrix);
    GdipCreateMatrix2(1, 0, 0, 1, 3, 4, &Move);
    ok_status(GdipCreatePathGradientI(Points, 4, WrapModeTile, &Gradient), Ok);
    ok_status(GdipGetPathGradientPointCount(Gradient, &Count), Ok);
    ok_int(Count, 4);
    ok_status(GdipGetPathGradientRectI(Gradient, &Bounds), Ok);
    ok(Bounds.X == 0 && Bounds.Y == 0 && Bounds.Width == 40 && Bounds.Height == 20, "rectangle (%d, %d, %d, %d)\n", Bounds.X, Bounds.Y, Bounds.Width, Bounds.Height);
    /* The center is the centroid until it is set */
    ok_status(GdipGetPathGradientCenterPointI(Gradient, &Center), Ok);
    ok(Center.X == 20 && Center.Y == 10, "center (%d, %d)\n", Center.X, Center.Y);
    Center.X = 5;
    Center.Y = 6;
    ok_status(GdipSetPathGradientCenterPointI(Gradient, &Center), Ok);
    memset(&Center, 0, sizeof(Center));
    GdipGetPathGradientCenterPointI(Gradient, &Center);
    ok(Center.X == 5 && Center.Y == 6, "center (%d, %d)\n", Center.X, Center.Y);
    ok_status(GdipSetPathGradientCenterColor(Gradient, 0x80112233), Ok);
    ok_status(GdipGetPathGradientCenterColor(Gradient, &Color), Ok);
    ok_hex(Color, 0x80112233);
    ok_status(GdipGetPathGradientFocusScales(Gradient, &X, &Y), Ok);
    ok_near(X, 0);
    ok_near(Y, 0);
    ok_status(GdipSetPathGradientFocusScales(Gradient, 0.25, 0.5), Ok);
    GdipGetPathGradientFocusScales(Gradient, &X, &Y);
    ok_near(X, 0.25);
    ok_near(Y, 0.5);
    ok_status(GdipGetPathGradientWrapMode(Gradient, &Mode), Ok);
    ok_int(Mode, WrapModeTile);
    ok_status(GdipSetPathGradientWrapMode(Gradient, WrapModeClamp), Ok);
    GdipGetPathGradientWrapMode(Gradient, &Mode);
    ok_int(Mode, WrapModeClamp);
    ok_status(GdipSetPathGradientGammaCorrection(Gradient, TRUE), Ok);
    ok_status(GdipGetPathGradientGammaCorrection(Gradient, &Gamma), Ok);
    ok_int(Gamma, TRUE);

    ok_status(GdipSetPathGradientLinearBlend(Gradient, 0.5, 1), Ok);
    GdipGetPathGradientBlendCount(Gradient, &Count);
    ok_int(Count, 3);
    if (Count == 3)
    {
        GdipGetPathGradientBlend(Gradient, Factors, Positions, 3);
        ok_near(Factors[0], 0);
        ok_near(Factors[1], 1);
        ok_near(Factors[2], 0);
        ok_near(Positions[1], 0.5);
    }
    ok_status(GdipSetPathGradientSigmaBlend(Gradient, 1, 0.5), Ok);
    GdipGetPathGradientBlendCount(Gradient, &Count);
    ok(Count > 2 && Count <= 600, "%d factors\n", Count);
    if (Count > 2 && Count <= 600)
    {
        GdipGetPathGradientBlend(Gradient, Factors, Positions, Count);
        ok_near(Factors[0], 0);
        ok_near(Factors[Count - 1], 0.5);
    }
    ok_status(GdipSetPathGradientSigmaBlend(Gradient, -1, 1), InvalidParameter);

    ok_status(GdipGetPathGradientTransform(Gradient, Matrix), Ok);
    ok_matrix(1, 0, 0, 1, 0, 0);
    ok_status(GdipSetPathGradientTransform(Gradient, Move), Ok);
    ok_status(GdipScalePathGradientTransform(Gradient, 2, 5, MatrixOrderAppend), Ok);
    GdipGetPathGradientTransform(Gradient, Matrix);
    ok_matrix(2, 0, 0, 5, 6, 20);
    ok_status(GdipTranslatePathGradientTransform(Gradient, 1, 1, MatrixOrderPrepend), Ok);
    GdipGetPathGradientTransform(Gradient, Matrix);
    ok_matrix(2, 0, 0, 5, 8, 25);
    ok_status(GdipMultiplyPathGradientTransform(Gradient, Move, MatrixOrderAppend), Ok);
    GdipGetPathGradientTransform(Gradient, Matrix);
    ok_matrix(2, 0, 0, 5, 11, 29);
    ok_status(GdipResetPathGradientTransform(Gradient), Ok);
    ok_status(GdipRotatePathGradientTransform(Gradient, 90, MatrixOrderPrepend), Ok);
    GdipGetPathGradientTransform(Gradient, Matrix);
    ok_matrix(0, 1, -1, 0, 0, 0);

    ok(GdipCreatePathGradientI(NULL, 4, WrapModeTile, &Gradient) != Ok, "no points: succeeded\n");
    ok_status(GdipGetPathGradientPointCount(NULL, &Count), InvalidParameter);
    ok_status(GdipGetPathGradientRectI(NULL, &Bounds), InvalidParameter);
    ok_status(GdipGetPathGradientCenterPointI(NULL, &Center), InvalidParameter);
    ok_status(GdipSetPathGradientCenterPointI(NULL, &Center), InvalidParameter);
    ok_status(GdipGetPathGradientCenterColor(NULL, &Color), InvalidParameter);
    ok_status(GdipSetPathGradientCenterColor(NULL, 0), InvalidParameter);
    ok_status(GdipGetPathGradientFocusScales(NULL, &X, &Y), InvalidParameter);
    ok_status(GdipSetPathGradientFocusScales(NULL, 0, 0), InvalidParameter);
    ok_status(GdipGetPathGradientWrapMode(NULL, &Mode), InvalidParameter);
    ok_status(GdipSetPathGradientWrapMode(NULL, WrapModeTile), InvalidParameter);
    ok_status(GdipGetPathGradientTransform(NULL, Matrix), InvalidParameter);
    ok_status(GdipSetPathGradientTransform(NULL, Matrix), InvalidParameter);
    ok_status(GdipResetPathGradientTransform(NULL), InvalidParameter);
    ok_status(GdipRotatePathGradientTransform(NULL, 90, MatrixOrderPrepend), InvalidParameter);
    ok_status(GdipScalePathGradientTransform(NULL, 1, 1, MatrixOrderPrepend), InvalidParameter);
    ok_status(GdipTranslatePathGradientTransform(NULL, 1, 1, MatrixOrderPrepend), InvalidParameter);
    GdipDeleteBrush((GpBrush *)Gradient);
    GdipDeleteMatrix(Matrix);
    GdipDeleteMatrix(Move);
}

static void CheckTexture(int Line, GpTexture *Texture, UINT Width, UINT Height, ARGB Expected)
{
    GpImage *Image = NULL;
    UINT w = 0, h = 0;
    ARGB Color = 0;

    ok_status(GdipGetTextureImage(Texture, &Image), Ok);
    if (!Image) return;
    GdipGetImageWidth(Image, &w);
    GdipGetImageHeight(Image, &h);
    ok_(__FILE__, Line)(w == Width && h == Height, "%u x %u\n", w, h);
    GdipBitmapGetPixel((GpBitmap *)Image, 0, 0, &Color);
    ok_(__FILE__, Line)(Color == Expected, "color %#lx, expected %#lx\n", Color, (ULONG)Expected);
    GdipDisposeImage(Image);
}

static void TestTexture(void)
{
    GpBitmap *Bitmap = NULL;
    GpTexture *Texture = NULL;
    GpMatrix *Matrix = NULL, *Move = NULL;
    INT x, y;

    GdipCreateMatrix(&Matrix);
    GdipCreateMatrix2(1, 0, 0, 1, 3, 4, &Move);
    GdipCreateBitmapFromScan0(8, 8, 0, PixelFormat32bppARGB, NULL, &Bitmap);
    for (y = 0; y < 8; y++)
        for (x = 0; x < 8; x++)
            GdipBitmapSetPixel(Bitmap, x, y, x < 4 ? RED : BLUE);

    ok_status(GdipCreateTexture2((GpImage *)Bitmap, WrapModeTile, 4, 0, 3, 2, &Texture), Ok);
    CheckTexture(__LINE__, Texture, 3, 2, BLUE);
    GdipDeleteBrush((GpBrush *)Texture);
    ok_status(GdipCreateTexture2I((GpImage *)Bitmap, WrapModeTile, 0, 1, 2, 5, &Texture), Ok);
    CheckTexture(__LINE__, Texture, 2, 5, RED);
    GdipDeleteBrush((GpBrush *)Texture);
    ok_status(GdipCreateTextureIA((GpImage *)Bitmap, NULL, 4, 0, 3, 2, &Texture), Ok);
    CheckTexture(__LINE__, Texture, 3, 2, BLUE);
    GdipDeleteBrush((GpBrush *)Texture);
    ok_status(GdipCreateTextureIAI((GpImage *)Bitmap, NULL, 0, 0, 4, 4, &Texture), Ok);
    CheckTexture(__LINE__, Texture, 4, 4, RED);

    ok_status(GdipTranslateTextureTransform(Texture, 3, 4, MatrixOrderPrepend), Ok);
    ok_status(GdipScaleTextureTransform(Texture, 2, 5, MatrixOrderAppend), Ok);
    GdipGetTextureTransform(Texture, Matrix);
    ok_matrix(2, 0, 0, 5, 6, 20);
    ok_status(GdipMultiplyTextureTransform(Texture, Move, MatrixOrderAppend), Ok);
    GdipGetTextureTransform(Texture, Matrix);
    ok_matrix(2, 0, 0, 5, 9, 24);
    GdipDeleteBrush((GpBrush *)Texture);

    ok_status(GdipCreateTexture2(NULL, WrapModeTile, 4, 0, 3, 2, &Texture), InvalidParameter);
    ok_status(GdipCreateTexture2I(NULL, WrapModeTile, 4, 0, 3, 2, &Texture), InvalidParameter);
    ok_status(GdipCreateTextureIA(NULL, NULL, 4, 0, 3, 2, &Texture), InvalidParameter);
    ok_status(GdipCreateTextureIAI(NULL, NULL, 4, 0, 3, 2, &Texture), InvalidParameter);
    ok_status(GdipGetTextureImage(NULL, (GpImage **)&Bitmap), InvalidParameter);
    ok_status(GdipTranslateTextureTransform(NULL, 1, 1, MatrixOrderPrepend), InvalidParameter);
    ok_status(GdipScaleTextureTransform(NULL, 1, 1, MatrixOrderPrepend), InvalidParameter);
    ok_status(GdipMultiplyTextureTransform(NULL, Move, MatrixOrderPrepend), InvalidParameter);
    GdipDisposeImage((GpImage *)Bitmap);
    GdipDeleteMatrix(Matrix);
    GdipDeleteMatrix(Move);
}

static void TestHatchAndClone(void)
{
    GpHatch *Hatch = NULL, *Copy = NULL;
    GpBrushType Type = 99;
    ARGB Color = 0;

    GdipCreateHatchBrush(HatchStyleCross, 0xff102030, 0x40506070, &Hatch);
    ok_status(GdipGetHatchForegroundColor(Hatch, &Color), Ok);
    ok_hex(Color, 0xff102030);
    ok_status(GdipGetHatchBackgroundColor(Hatch, &Color), Ok);
    ok_hex(Color, 0x40506070);
    ok_status(GdipCloneBrush((GpBrush *)Hatch, (GpBrush **)&Copy), Ok);
    GdipDeleteBrush((GpBrush *)Hatch);
    GdipGetBrushType((GpBrush *)Copy, &Type);
    ok_int(Type, BrushTypeHatchFill);
    GdipGetHatchForegroundColor(Copy, &Color);
    ok_hex(Color, 0xff102030);
    ok_status(GdipGetHatchForegroundColor(Copy, NULL), InvalidParameter);
    ok_status(GdipGetHatchBackgroundColor(NULL, &Color), InvalidParameter);
    ok_status(GdipCloneBrush(NULL, (GpBrush **)&Hatch), InvalidParameter);
    GdipDeleteBrush((GpBrush *)Copy);
}

START_TEST(FlatBrush)
{
    struct GdiplusStartupInput Input = { 1 };
    ULONG_PTR Token;

    ok_status(GdiplusStartup(&Token, &Input, NULL), Ok);
    TestLine();
    TestPathGradient();
    TestTexture();
    TestHatchAndClone();
    GdiplusShutdown(Token);
}
