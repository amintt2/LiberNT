/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test applying GDI+ effects and converting the format of bitmaps
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <initguid.h>
#include <objbase.h>
#include <gdiplus.h>

typedef GpStatus (WINAPI *PFN_ConvertFormat)(GpBitmap *, PixelFormat, DitherType, PaletteType, ColorPalette *, REAL);

static PFN_ConvertFormat pGdipBitmapConvertFormat;

#define ok_status(Call, Expected) \
    do \
    { \
        GpStatus Status_ = (Call); \
        ok(Status_ == (Expected), "%s: status %d, expected %d\n", #Call, Status_, (Expected)); \
    } while (0)

static GpBitmap *CreatePlain(INT Width, INT Height, PixelFormat Format, ARGB Color)
{
    GpBitmap *Bitmap = NULL;
    INT X, Y;

    ok_status(GdipCreateBitmapFromScan0(Width, Height, 0, Format, NULL, &Bitmap), Ok);
    for (Y = 0; Y < Height; Y++)
        for (X = 0; X < Width; X++)
            GdipBitmapSetPixel(Bitmap, X, Y, Color);
    return Bitmap;
}

static ARGB GetPixel_(GpBitmap *Bitmap, INT X, INT Y)
{
    ARGB Color = 0xdeadbeef;

    GdipBitmapGetPixel(Bitmap, X, Y, &Color);
    return Color;
}

#define ok_pixel(Bitmap, X, Y, Expected) \
    ok(GetPixel_(Bitmap, X, Y) == (Expected), "pixel (%d, %d) is %#lx, expected %#lx\n", \
       X, Y, GetPixel_(Bitmap, X, Y), (ULONG)(Expected))

static CGpEffect *CreateEffect_(const GUID *Guid, const void *Params, UINT Size)
{
    CGpEffect *Effect = NULL;

    ok_status(GdipCreateEffect(*Guid, &Effect), Ok);
    ok_status(GdipSetEffectParameters(Effect, Params, Size), Ok);
    return Effect;
}

static ARGB ApplyToColor(const GUID *Guid, const void *Params, UINT Size, ARGB Color)
{
    CGpEffect *Effect = CreateEffect_(Guid, Params, Size);
    GpBitmap *Bitmap = CreatePlain(4, 4, PixelFormat32bppARGB, Color);

    ok_status(GdipBitmapApplyEffect(Bitmap, Effect, NULL, FALSE, NULL, NULL), Ok);
    Color = GetPixel_(Bitmap, 2, 2);
    GdipDisposeImage((GpImage *)Bitmap);
    GdipDeleteEffect(Effect);
    return Color;
}

static void TestExact(void)
{
    ColorMatrix Swap = { { { 0, 0, 1 }, { 0, 1 }, { 1 }, { 0, 0, 0, 1 }, { 0, 0, 0, 0, 1 } } };
    LevelsParams Levels = { 80, 0, 20 };
    ColorCurveParams Curve = { AdjustWhiteSaturation, CurveChannelAll, 240 };
    HueSaturationLightnessParams Hsl = { 120, 0, 0 };
    ColorLUTParams Lut;
    CGpEffect *Effect;
    GpBitmap *Bitmap;
    RECT Roi = { 1, 1, 3, 3 }, Outside = { 10, 10, 20, 20 };
    void *Aux;
    INT AuxSize, i;
    ARGB Color;

    Color = ApplyToColor(&ColorMatrixEffectGuid, &Swap, sizeof(Swap), 0xff102030);
    ok(Color == 0xff302010, "matrix gives %#lx\n", Color);

    for (i = 0; i < 256; i++)
    {
        Lut.lutB[i] = 255 - i;
        Lut.lutG[i] = i;
        Lut.lutR[i] = i / 2;
        Lut.lutA[i] = 255;
    }
    Color = ApplyToColor(&ColorLUTEffectGuid, &Lut, sizeof(Lut), 0xff402010);
    ok(Color == 0xff2020ef, "table gives %#lx\n", Color);

    Color = ApplyToColor(&LevelsEffectGuid, &Levels, sizeof(Levels), 0xffff2080);
    ok((Color & 0xffffff00) == 0xffff0000, "levels give %#lx\n", Color);
    ok((Color & 0xff) >= 0x7c && (Color & 0xff) <= 0x84, "levels give %#lx\n", Color);

    Color = ApplyToColor(&ColorCurveEffectGuid, &Curve, sizeof(Curve), 0xfff50078);
    ok((Color & 0xffffff00) == 0xffff0000, "white saturation gives %#lx\n", Color);
    ok((Color & 0xff) >= 0x7e && (Color & 0xff) <= 0x81, "white saturation gives %#lx\n", Color);

    Curve.adjustment = AdjustBlackSaturation;
    Curve.channel = CurveChannelRed;
    Curve.adjustValue = 100;
    Color = ApplyToColor(&ColorCurveEffectGuid, &Curve, sizeof(Curve), 0xff503214);
    ok(Color == 0xff003214, "black saturation of red gives %#lx\n", Color);

    Color = ApplyToColor(&HueSaturationLightnessEffectGuid, &Hsl, sizeof(Hsl), 0xffff0000);
    ok(Color == 0xff00ff00, "red turned by 120 degrees is %#lx\n", Color);

    Effect = CreateEffect_(&ColorMatrixEffectGuid, &Swap, sizeof(Swap));
    Bitmap = CreatePlain(4, 4, PixelFormat24bppRGB, 0xffff0000);
    ok_status(GdipBitmapApplyEffect(Bitmap, Effect, &Roi, FALSE, NULL, NULL), Ok);
    ok_pixel(Bitmap, 0, 0, 0xffff0000);
    ok_pixel(Bitmap, 1, 1, 0xff0000ff);
    ok_pixel(Bitmap, 2, 2, 0xff0000ff);
    ok_pixel(Bitmap, 3, 3, 0xffff0000);
    ok_status(GdipBitmapApplyEffect(NULL, Effect, NULL, FALSE, NULL, NULL), InvalidParameter);
    ok_status(GdipBitmapApplyEffect(Bitmap, NULL, NULL, FALSE, NULL, NULL), InvalidParameter);
    GdipBitmapApplyEffect(Bitmap, Effect, &Outside, FALSE, NULL, NULL);
    ok_pixel(Bitmap, 3, 3, 0xffff0000);
    GdipDeleteEffect(Effect);

    Curve.channel = CurveChannelAll;
    Effect = CreateEffect_(&ColorCurveEffectGuid, &Curve, sizeof(Curve));
    Aux = NULL;
    AuxSize = 0;
    ok_status(GdipBitmapApplyEffect(Bitmap, Effect, NULL, TRUE, &Aux, &AuxSize), Ok);
    ok(Aux != NULL, "no tables\n");
    ok(AuxSize == 1024, "size of the tables is %d\n", AuxSize);
    if (Aux && AuxSize == 1024)
    {
        BYTE *Table = Aux;

        ok(Table[100] == 0 && Table[255] == 255, "blue table has %u and %u\n", Table[100], Table[255]);
        ok(Table[3 * 256 + 100] == 100, "alpha table has %u\n", Table[3 * 256 + 100]);
    }
    GdipFree(Aux);
    GdipDeleteEffect(Effect);
    GdipDisposeImage((GpImage *)Bitmap);
}

static void TestDirection(void)
{
    BrightnessContrastParams Brightness = { 50, 0 };
    ColorBalanceParams Balance = { 50, 0, -50 };
    TintParams Tint = { 120, 50 };
    ARGB Color;

    Color = ApplyToColor(&BrightnessContrastEffectGuid, &Brightness, sizeof(Brightness), 0xff404040);
    ok((Color & 0xff) > 0x40, "brightness gives %#lx\n", Color);
    Brightness.brightnessLevel = 0;
    Color = ApplyToColor(&BrightnessContrastEffectGuid, &Brightness, sizeof(Brightness), 0xff4080c0);
    ok(Color == 0xff4080c0, "no brightness gives %#lx\n", Color);
    Brightness.contrastLevel = 50;
    Color = ApplyToColor(&BrightnessContrastEffectGuid, &Brightness, sizeof(Brightness), 0xff4080c0);
    ok((Color & 0xff) > 0xc0 && (Color >> 16 & 0xff) < 0x40, "contrast gives %#lx\n", Color);
    Color = ApplyToColor(&ColorBalanceEffectGuid, &Balance, sizeof(Balance), 0xff808080);
    ok((Color >> 16 & 0xff) > 0x80 && (Color & 0xff) < 0x80, "balance gives %#lx\n", Color);
    Color = ApplyToColor(&TintEffectGuid, &Tint, sizeof(Tint), 0xff808080);
    ok((Color >> 8 & 0xff) > (Color & 0xff), "green tint gives %#lx\n", Color);
    ok((Color >> 8 & 0xff) > (Color >> 16 & 0xff), "green tint gives %#lx\n", Color);
}

static void TestBlur(void)
{
    BlurParams Blur = { 4.0f, TRUE };
    SharpenParams Sharpen = { 2.0f, 100.0f };
    RECT Covered = { -1, -1, -1, -1 };
    CGpEffect *Effect = CreateEffect_(&BlurEffectGuid, &Blur, sizeof(Blur));
    GpBitmap *Bitmap = CreatePlain(40, 40, PixelFormat32bppARGB, 0xff000000), *Result = NULL;
    UINT Width, Height;
    ARGB Color, Light, Dark;
    INT X, Y;

    for (Y = 0; Y < 40; Y++)
        for (X = 20; X < 40; X++)
            GdipBitmapSetPixel(Bitmap, X, Y, 0xffffffff);

    ok_status(GdipBitmapCreateApplyEffect(&Bitmap, 1, Effect, NULL, &Covered, &Result, FALSE, NULL, NULL), Ok);
    if (Result)
    {
        GdipGetImageWidth((GpImage *)Result, &Width);
        GdipGetImageHeight((GpImage *)Result, &Height);
        ok(Width == 48 && Height == 48, "size is %u x %u\n", Width, Height);
        ok(Covered.right - Covered.left == 48 && Covered.bottom - Covered.top == 48, "covered: %s\n",
           wine_dbgstr_rect(&Covered));
        Color = GetPixel_(Result, 1, 24);
        ok(Color >> 24 < 0x80, "the edge is not soft: %#lx\n", Color);
        GdipDisposeImage((GpImage *)Result);
    }
    ok_status(GdipBitmapCreateApplyEffect(NULL, 1, Effect, NULL, &Covered, &Result, FALSE, NULL, NULL), InvalidParameter);
    ok_status(GdipBitmapCreateApplyEffect(&Bitmap, 1, Effect, NULL, &Covered, NULL, FALSE, NULL, NULL), InvalidParameter);

    ok_status(GdipBitmapApplyEffect(Bitmap, Effect, NULL, FALSE, NULL, NULL), Ok);
    GdipGetImageWidth((GpImage *)Bitmap, &Width);
    ok(Width == 40, "width is %u\n", Width);
    ok_pixel(Bitmap, 10, 20, 0xff000000);
    ok_pixel(Bitmap, 30, 20, 0xffffffff);
    Dark = GetPixel_(Bitmap, 19, 20) & 0xff;
    Light = GetPixel_(Bitmap, 20, 20) & 0xff;
    ok(Dark > 0x20 && Dark < Light && Light < 0xe0, "middle is %#lx and %#lx\n", Dark, Light);
    GdipDeleteEffect(Effect);

    Effect = CreateEffect_(&SharpenEffectGuid, &Sharpen, sizeof(Sharpen));
    ok_status(GdipBitmapApplyEffect(Bitmap, Effect, NULL, FALSE, NULL, NULL), Ok);
    ok((GetPixel_(Bitmap, 18, 20) & 0xff) < (GetPixel_(Bitmap, 21, 20) & 0xff), "order changed\n");
    ok((GetPixel_(Bitmap, 21, 20) & 0xff) - (GetPixel_(Bitmap, 18, 20) & 0xff) > Light - Dark, "not sharper\n");
    GdipDeleteEffect(Effect);
    GdipDisposeImage((GpImage *)Bitmap);
}

static void TestRedEye(void)
{
    RECT Areas[2] = { { 0, 0, 2, 4 }, { 3, 3, 9, 9 } };
    RedEyeCorrectionParams Params = { 2, Areas };
    struct
    {
        RedEyeCorrectionParams Params;
        RECT Areas[2];
    } Buffer;
    CGpEffect *Effect = NULL;
    GpBitmap *Bitmap = CreatePlain(4, 4, PixelFormat32bppARGB, 0xffe01010);
    UINT Size = 0;

    ok_status(GdipCreateEffect(RedEyeCorrectionEffectGuid, &Effect), Ok);
    ok_status(GdipSetEffectParameters(Effect, &Params, sizeof(Params) + sizeof(Areas)), Ok);
    ok_status(GdipGetEffectParameterSize(Effect, &Size), Ok);
    ok(Size == sizeof(Buffer), "size is %u\n", Size);
    memset(&Buffer, 0, sizeof(Buffer));
    Size = sizeof(Buffer);
    ok_status(GdipGetEffectParameters(Effect, &Size, &Buffer), Ok);
    ok(Buffer.Params.numberOfAreas == 2, "%u areas\n", Buffer.Params.numberOfAreas);
    ok_status(GdipBitmapApplyEffect(Bitmap, Effect, NULL, FALSE, NULL, NULL), Ok);
    ok((GetPixel_(Bitmap, 1, 1) >> 16 & 0xff) < 0x80, "eye stays red: %#lx\n", GetPixel_(Bitmap, 1, 1));
    ok((GetPixel_(Bitmap, 3, 3) >> 16 & 0xff) < 0x80, "eye stays red: %#lx\n", GetPixel_(Bitmap, 3, 3));
    ok_pixel(Bitmap, 2, 1, 0xffe01010);
    GdipDeleteEffect(Effect);
    GdipDisposeImage((GpImage *)Bitmap);
}

static void TestDraw(void)
{
    ColorMatrix Swap = { { { 0, 0, 1 }, { 0, 1 }, { 1 }, { 0, 0, 0, 1 }, { 0, 0, 0, 0, 1 } } };
    CGpEffect *Effect = CreateEffect_(&ColorMatrixEffectGuid, &Swap, sizeof(Swap));
    GpBitmap *Source = CreatePlain(20, 20, PixelFormat32bppARGB, 0xffff0000);
    GpBitmap *Target = CreatePlain(60, 60, PixelFormat32bppARGB, 0xffffffff);
    GpRectF Part = { 5, 5, 10, 10 };
    GpGraphics *Graphics = NULL;
    GpMatrix *Matrix = NULL;

    ok_status(GdipGetImageGraphicsContext((GpImage *)Target, &Graphics), Ok);
    ok_status(GdipCreateMatrix2(1, 0, 0, 1, 30, 30, &Matrix), Ok);
    ok_status(GdipDrawImageFX(Graphics, (GpImage *)Source, &Part, Matrix, Effect, NULL, UnitPixel), Ok);
    ok_pixel(Target, 40, 40, 0xff0000ff);
    ok_pixel(Target, 32, 32, 0xffffffff);
    ok_pixel(Target, 48, 48, 0xffffffff);
    ok_pixel(Source, 10, 10, 0xffff0000);
    GdipDeleteMatrix(Matrix);
    GdipDeleteGraphics(Graphics);
    GdipDeleteEffect(Effect);
    GdipDisposeImage((GpImage *)Source);
    GdipDisposeImage((GpImage *)Target);
}

static void TestConvert(void)
{
    struct
    {
        ColorPalette Palette;
        ARGB More[255];
    } Buffer;
    ColorPalette *Palette = &Buffer.Palette;
    PixelFormat Format = 0;
    GpBitmap *Bitmap;
    BitmapData Data;
    ARGB Color;
    INT X, Y, White;
    INT Dither;

    if (!pGdipBitmapConvertFormat)
    {
        skip("no GdipBitmapConvertFormat\n");
        return;
    }

    Bitmap = CreatePlain(16, 16, PixelFormat32bppARGB, 0xff808080);
    GdipBitmapSetPixel(Bitmap, 0, 0, 0x40ff0000);
    GdipBitmapSetPixel(Bitmap, 1, 0, 0xfff00808);
    Palette->Flags = 0;
    Palette->Count = 3;
    Palette->Entries[0] = 0xff000000;
    Palette->Entries[1] = 0xffff0000;
    Palette->Entries[2] = 0x00000000;
    ok_status(pGdipBitmapConvertFormat(NULL, PixelFormat8bppIndexed, DitherTypeNone, PaletteTypeCustom, Palette, 50), InvalidParameter);
    ok_status(pGdipBitmapConvertFormat(Bitmap, PixelFormat4bppIndexed, DitherTypeNone, PaletteTypeCustom, Palette, 50), Ok);
    ok_status(GdipGetImagePixelFormat((GpImage *)Bitmap, &Format), Ok);
    ok(Format == PixelFormat4bppIndexed, "format is %#x\n", Format);
    memset(&Data, 0, sizeof(Data));
    ok_status(GdipBitmapLockBits(Bitmap, NULL, ImageLockModeRead, PixelFormat4bppIndexed, &Data), Ok);
    if (Data.Scan0)
        ok(*(BYTE *)Data.Scan0 == 0x21, "first two indexes are %#x\n", *(BYTE *)Data.Scan0);
    GdipBitmapUnlockBits(Bitmap, &Data);
    GdipDisposeImage((GpImage *)Bitmap);

    for (Dither = DitherTypeOrdered4x4; Dither < DitherTypeMax; Dither++)
    {
        Bitmap = CreatePlain(32, 32, PixelFormat24bppRGB, 0xff808080);
        Palette->Count = 256;
        ok_status(GdipInitializePalette(Palette, PaletteTypeFixedBW, 0, FALSE, NULL), Ok);
        ok_status(pGdipBitmapConvertFormat(Bitmap, PixelFormat1bppIndexed, Dither, PaletteTypeFixedBW, Palette, 0), Ok);
        for (Y = 0, White = 0; Y < 32; Y++)
            for (X = 0; X < 32; X++)
            {
                Color = GetPixel_(Bitmap, X, Y);
                if (Color == 0xffffffff) White++;
                else if (Color != 0xff000000) ok(0, "dither %d: color %#lx\n", Dither, Color);
            }
        ok(White > 448 && White < 640, "dither %d: %d of 1024 are white\n", Dither, White);
        GdipDisposeImage((GpImage *)Bitmap);
    }

    Bitmap = CreatePlain(8, 8, PixelFormat32bppARGB, 0xffff8000);
    ok_status(pGdipBitmapConvertFormat(Bitmap, PixelFormat16bppRGB565, DitherTypeOrdered4x4, PaletteTypeCustom, NULL, 0), Ok);
    GdipGetImagePixelFormat((GpImage *)Bitmap, &Format);
    ok(Format == PixelFormat16bppRGB565, "format is %#x\n", Format);
    Color = GetPixel_(Bitmap, 3, 3);
    ok((Color & 0xffff00ff) == 0xffff0000, "color is %#lx\n", Color);
    ok((Color >> 8 & 0xff) >= 0x7c && (Color >> 8 & 0xff) <= 0x86, "color is %#lx\n", Color);
    ok_status(pGdipBitmapConvertFormat(Bitmap, PixelFormat32bppARGB, DitherTypeNone, PaletteTypeCustom, NULL, 0), Ok);
    GdipGetImagePixelFormat((GpImage *)Bitmap, &Format);
    ok(Format == PixelFormat32bppARGB, "format is %#x\n", Format);
    ok_pixel(Bitmap, 3, 3, Color);
    GdipDisposeImage((GpImage *)Bitmap);
}

static void TestHalftone(void)
{
    HPALETTE Palette = GdipCreateHalftonePalette();
    PALETTEENTRY Entries[256];
    UINT Count, i;
    BOOL White = FALSE;

    ok(Palette != NULL, "no palette\n");
    Count = GetPaletteEntries(Palette, 0, 256, Entries);
    ok(Count >= 216 && Count <= 256, "%u colors\n", Count);
    for (i = 0; i < Count && i < 256; i++)
        if (Entries[i].peRed == 255 && Entries[i].peGreen == 255 && Entries[i].peBlue == 255) White = TRUE;
    ok(White, "no white\n");
    DeleteObject(Palette);
}

START_TEST(Effects)
{
    struct GdiplusStartupInput Input = { 1, NULL, FALSE, FALSE };
    ULONG_PTR Token;

    ok_status(GdiplusStartup(&Token, &Input, NULL), Ok);
    pGdipBitmapConvertFormat = (PFN_ConvertFormat)GetProcAddress(GetModuleHandleW(L"gdiplus.dll"), "GdipBitmapConvertFormat");
    TestExact();
    TestDirection();
    TestBlur();
    TestRedEye();
    TestDraw();
    TestConvert();
    TestHalftone();
    GdiplusShutdown(Token);
}
