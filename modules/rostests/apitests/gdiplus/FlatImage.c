/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test drawing, loading and copying images with the GDI+ flat functions
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <math.h>
#include <objbase.h>
#include <gdiplus.h>
#include <tempfile.h>

#define ok_status(Call, Expected) \
    do \
    { \
        GpStatus Status_ = (Call); \
        ok(Status_ == (Expected), "%s: status %d, expected %d\n", #Call, Status_, (Expected)); \
    } while (0)

#define ok_near(Value, Expected) \
    ok(fabs((Value) - (Expected)) < 0.001, "%s is %f, expected %f\n", #Value, (double)(Value), (double)(Expected))

#define RED   0xffff0000
#define BLUE  0xff0000ff
#define WHITE 0xffffffff

static GpBitmap *Source, *Target;
static GpGraphics *Graphics;

static void CheckPixel(int Line, INT X, INT Y, ARGB Expected)
{
    ARGB Color = 0;

    GdipBitmapGetPixel(Target, X, Y, &Color);
    ok_(__FILE__, Line)(Color == Expected, "pixel (%d, %d) is %#lx, expected %#lx\n", X, Y, Color, (ULONG)Expected);
}

#define ok_pixel(X, Y, Expected) CheckPixel(__LINE__, X, Y, Expected)

/* The call draws the source in (20, 20) - (40, 40): red on the left, blue on the right */
#define ok_drawn(Call) \
    do \
    { \
        GdipGraphicsClear(Graphics, WHITE); \
        ok_status(Call, Ok); \
        ok_pixel(24, 30, RED); \
        ok_pixel(36, 30, BLUE); \
        ok_pixel(17, 30, WHITE); \
        ok_pixel(43, 30, WHITE); \
        ok_pixel(30, 43, WHITE); \
    } while (0)

static void TestDraw(void)
{
    static const GpPointF Points[] = { { 20, 20 }, { 40, 20 }, { 20, 40 } };
    static const GpPoint PointsI[] = { { 20, 20 }, { 40, 20 }, { 20, 40 } };
    GpImage *Image = (GpImage *)Source;
    GpCachedBitmap *Cached = NULL;

    ok_drawn(GdipDrawImage(Graphics, Image, 20, 20));
    ok_drawn(GdipDrawImageRectI(Graphics, Image, 20, 20, 20, 20));
    ok_drawn(GdipDrawImagePointRect(Graphics, Image, 20, 20, 0, 0, 20, 20, UnitPixel));
    ok_drawn(GdipDrawImagePoints(Graphics, Image, Points, 3));
    ok_drawn(GdipDrawImagePointsI(Graphics, Image, PointsI, 3));
    ok_drawn(GdipDrawImagePointsRectI(Graphics, Image, PointsI, 3, 0, 0, 20, 20, UnitPixel, NULL, NULL, NULL));
    ok_drawn(GdipDrawImageRectRect(Graphics, Image, 20, 20, 20, 20, 0, 0, 20, 20, UnitPixel, NULL, NULL, NULL));

    ok_status(GdipDrawImage(Graphics, NULL, 20, 20), InvalidParameter);
    ok_status(GdipDrawImageRectI(NULL, Image, 20, 20, 20, 20), InvalidParameter);
    ok_status(GdipDrawImagePointRect(Graphics, NULL, 20, 20, 0, 0, 20, 20, UnitPixel), InvalidParameter);
    ok_status(GdipDrawImagePoints(Graphics, Image, NULL, 3), InvalidParameter);
    ok_status(GdipDrawImagePointsI(Graphics, Image, NULL, 3), InvalidParameter);
    ok_status(GdipDrawImagePointsRectI(Graphics, Image, NULL, 3, 0, 0, 20, 20, UnitPixel, NULL, NULL, NULL), InvalidParameter);
    ok_status(GdipDrawImageRectRect(Graphics, NULL, 20, 20, 20, 20, 0, 0, 20, 20, UnitPixel, NULL, NULL, NULL), InvalidParameter);

    ok_status(GdipCreateCachedBitmap(Source, Graphics, &Cached), Ok);
    ok_drawn(GdipDrawCachedBitmap(Graphics, Cached, 20, 20));
    ok_status(GdipCreateCachedBitmap(NULL, Graphics, &Cached), InvalidParameter);
    ok_status(GdipDrawCachedBitmap(Graphics, NULL, 20, 20), InvalidParameter);
    ok_status(GdipDeleteCachedBitmap(NULL), InvalidParameter);
    ok_status(GdipDeleteCachedBitmap(Cached), Ok);
}

static void TestClip(void)
{
    static const GpRect Double = { 0, 0, 20, 20 }, Single = { 0, 0, 10, 10 };
    GpBitmap *Bitmap = NULL;
    GpGraphics *Other = NULL;
    GpSolidFill *Brush = NULL;
    GraphicsContainer State;
    BOOL Empty = -1;

    GdipCreateSolidFill(RED, &Brush);
    GdipCreateBitmapFromScan0(100, 100, 0, PixelFormat32bppARGB, NULL, &Bitmap);
    GdipGetImageGraphicsContext((GpImage *)Bitmap, &Other);

    ok_status(GdipIsVisibleClipEmpty(Graphics, &Empty), Ok);
    ok_int(Empty, FALSE);
    GdipSetClipRectI(Graphics, 200, 200, 10, 10, CombineModeReplace);
    GdipIsVisibleClipEmpty(Graphics, &Empty);
    ok_int(Empty, TRUE);
    ok_status(GdipIsVisibleClipEmpty(Graphics, NULL), InvalidParameter);

    GdipSetClipRectI(Other, 10, 10, 10, 10, CombineModeReplace);
    ok_status(GdipSetClipGraphics(Graphics, Other, CombineModeReplace), Ok);
    GdipSetClipRectI(Graphics, 60, 60, 1, 1, CombineModeUnion);
    GdipResetClip(Other);
    GdipSetClipRectI(Other, 10, 10, 10, 10, CombineModeReplace);
    ok_status(GdipSetClipGraphics(Graphics, Other, CombineModeIntersect), Ok);
    GdipFillRectangleI(Graphics, (GpBrush *)Brush, 0, 0, 100, 100);
    ok_pixel(15, 15, RED);
    ok_status(GdipSetClipGraphics(Graphics, NULL, CombineModeReplace), InvalidParameter);
    GdipResetClip(Graphics);
    GdipGraphicsClear(Graphics, WHITE);
    GdipSetClipGraphics(Graphics, Other, CombineModeReplace);
    GdipFillRectangleI(Graphics, (GpBrush *)Brush, 0, 0, 100, 100);
    ok_pixel(15, 15, RED);
    ok_pixel(25, 15, WHITE);
    ok_pixel(60, 60, WHITE);
    GdipResetClip(Graphics);

    GdipGraphicsClear(Graphics, WHITE);
    ok_status(GdipBeginContainerI(Graphics, &Double, &Single, UnitPixel, &State), Ok);
    GdipFillRectangleI(Graphics, (GpBrush *)Brush, 0, 0, 10, 10);
    GdipEndContainer(Graphics, State);
    ok_pixel(15, 15, RED);
    ok_pixel(23, 15, WHITE);
    ok_status(GdipBeginContainerI(Graphics, NULL, &Single, UnitPixel, &State), InvalidParameter);
    GdipDeleteBrush((GpBrush *)Brush);
    GdipDeleteGraphics(Other);
    GdipDisposeImage((GpImage *)Bitmap);
}

static void TestAttributes(void)
{
    GpImageAttributes *Attributes = NULL, *Copy = NULL;
    GpBitmap *Bitmap = NULL;
    INT x, y;

    GdipCreateBitmapFromScan0(20, 20, 0, PixelFormat32bppARGB, NULL, &Bitmap);
    for (y = 0; y < 20; y++)
        for (x = 0; x < 20; x++)
            GdipBitmapSetPixel(Bitmap, x, y, 0xffc04020);
    GdipCreateImageAttributes(&Attributes);
    ok_status(GdipSetImageAttributesThreshold(Attributes, ColorAdjustTypeDefault, TRUE, 0.5), Ok);
    ok_status(GdipCloneImageAttributes(Attributes, &Copy), Ok);
    GdipDrawImageRectRectI(Graphics, (GpImage *)Bitmap, 20, 20, 20, 20, 0, 0, 20, 20, UnitPixel, Copy, NULL, NULL);
    ok_pixel(30, 30, RED);
    ok_status(GdipSetImageAttributesThreshold(Attributes, ColorAdjustTypeDefault, FALSE, 0), Ok);
    GdipDrawImageRectRectI(Graphics, (GpImage *)Bitmap, 20, 20, 20, 20, 0, 0, 20, 20, UnitPixel, Attributes, NULL, NULL);
    ok_pixel(30, 30, 0xffc04020);

    /* Outside of the image a clamped image has the given color, a tiled one is repeated */
    GdipSetInterpolationMode(Graphics, InterpolationModeNearestNeighbor);
    ok_status(GdipSetImageAttributesWrapMode(Attributes, WrapModeClamp, BLUE, FALSE), Ok);
    GdipDrawImageRectRectI(Graphics, (GpImage *)Bitmap, 20, 20, 40, 20, 0, 0, 40, 20, UnitPixel, Attributes, NULL, NULL);
    ok_pixel(30, 30, 0xffc04020);
    ok_pixel(50, 30, BLUE);
    ok_status(GdipSetImageAttributesWrapMode(Attributes, WrapModeTile, 0, FALSE), Ok);
    GdipDrawImageRectRectI(Graphics, (GpImage *)Bitmap, 20, 20, 40, 20, 0, 0, 40, 20, UnitPixel, Attributes, NULL, NULL);
    ok_pixel(50, 30, 0xffc04020);

    /* The matrix of a category goes before the default one, also when it is the identity */
    {
        static const ColorMatrix Swap = { { { 0, 0, 1, 0, 0 }, { 0, 1, 0, 0, 0 }, { 1, 0, 0, 0, 0 }, { 0, 0, 0, 1, 0 }, { 0, 0, 0, 0, 1 } } };

        GdipSetImageAttributesColorMatrix(Attributes, ColorAdjustTypeDefault, TRUE, &Swap, NULL, ColorMatrixFlagsDefault);
        GdipDrawImageRectRectI(Graphics, (GpImage *)Bitmap, 20, 20, 20, 20, 0, 0, 20, 20, UnitPixel, Attributes, NULL, NULL);
        ok_pixel(30, 30, 0xff2040c0);
        ok_status(GdipSetImageAttributesToIdentity(Attributes, ColorAdjustTypeBitmap), Ok);
        GdipDrawImageRectRectI(Graphics, (GpImage *)Bitmap, 20, 20, 20, 20, 0, 0, 20, 20, UnitPixel, Attributes, NULL, NULL);
        ok_pixel(30, 30, 0xffc04020);
        ok_status(GdipSetImageAttributesToIdentity(NULL, ColorAdjustTypeBitmap), InvalidParameter);

        /* "As soon as you specify any color- or grayscale-adjustment setting for a certain category, the default
           adjustment settings no longer apply to that category" */
        GdipSetImageAttributesColorMatrix(Attributes, ColorAdjustTypeDefault, FALSE, NULL, NULL, ColorMatrixFlagsDefault);
        ok_status(GdipSetImageAttributesThreshold(Attributes, ColorAdjustTypeDefault, TRUE, 0.5), Ok);
        GdipDrawImageRectRectI(Graphics, (GpImage *)Bitmap, 20, 20, 20, 20, 0, 0, 20, 20, UnitPixel, Attributes, NULL, NULL);
        ok_pixel(30, 30, 0xffc04020);
        /* The threshold of the category itself still counts */
        ok_status(GdipSetImageAttributesThreshold(Attributes, ColorAdjustTypeBitmap, TRUE, 0.2), Ok);
        GdipDrawImageRectRectI(Graphics, (GpImage *)Bitmap, 20, 20, 20, 20, 0, 0, 20, 20, UnitPixel, Attributes, NULL, NULL);
        ok_pixel(30, 30, 0xffffff00);
        /* and it keeps the matrix, the gamma and the color key of the default away */
        GdipSetImageAttributesColorMatrix(Attributes, ColorAdjustTypeDefault, TRUE, &Swap, NULL, ColorMatrixFlagsDefault);
        GdipSetImageAttributesGamma(Attributes, ColorAdjustTypeDefault, TRUE, 3);
        GdipSetImageAttributesColorKeys(Attributes, ColorAdjustTypeDefault, TRUE, 0xffc04020, 0xffc04020);
        GdipDrawImageRectRectI(Graphics, (GpImage *)Bitmap, 20, 20, 20, 20, 0, 0, 20, 20, UnitPixel, Attributes, NULL, NULL);
        ok_pixel(30, 30, 0xffffff00);
        GdipSetImageAttributesColorMatrix(Attributes, ColorAdjustTypeDefault, FALSE, NULL, NULL, ColorMatrixFlagsDefault);
        GdipSetImageAttributesGamma(Attributes, ColorAdjustTypeDefault, FALSE, 0);
        GdipSetImageAttributesColorKeys(Attributes, ColorAdjustTypeDefault, FALSE, 0, 0);
        ok_status(GdipResetImageAttributes(Attributes, ColorAdjustTypeBitmap), Ok);
        GdipDrawImageRectRectI(Graphics, (GpImage *)Bitmap, 20, 20, 20, 20, 0, 0, 20, 20, UnitPixel, Attributes, NULL, NULL);
        ok_pixel(30, 30, RED);
    }
    ok_status(GdipSetImageAttributesThreshold(NULL, ColorAdjustTypeDefault, TRUE, 0.5), InvalidParameter);
    ok_status(GdipSetImageAttributesThreshold(Attributes, ColorAdjustTypeCount, TRUE, 0.5), InvalidParameter);
    ok_status(GdipSetImageAttributesWrapMode(NULL, WrapModeTile, 0, FALSE), InvalidParameter);
    ok_status(GdipCloneImageAttributes(NULL, &Copy), InvalidParameter);
    GdipDisposeImageAttributes(Attributes);
    GdipDisposeImageAttributes(Copy);
    GdipDisposeImage((GpImage *)Bitmap);
}

static void CheckLoaded(int Line, GpBitmap *Bitmap)
{
    ARGB Left = 0, Right = 0;
    UINT Width = 0;

    ok_(__FILE__, Line)(Bitmap != NULL, "nothing was loaded\n");
    if (!Bitmap) return;
    GdipGetImageWidth((GpImage *)Bitmap, &Width);
    GdipBitmapGetPixel(Bitmap, 2, 2, &Left);
    GdipBitmapGetPixel(Bitmap, 18, 2, &Right);
    ok_(__FILE__, Line)(Width == 20 && Left == RED && Right == BLUE, "width %u, colors %#lx %#lx\n", Width, Left, Right);
}

static void TestLoad(void)
{
    WCHAR File[MAX_PATH];
    static const CLSID PngEncoder = { 0x557cf406, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
    GpBitmap *Bitmap = NULL;
    IStream *Stream = NULL;
    ImageCodecInfo *Decoders;
    UINT Count = 0, Size = 0, i;
    BOOL Found = FALSE;
    ARGB Color = 0;
    HICON Icon = NULL;
    ICONINFO Info;
    BITMAP Shape;

    if (!CreateTestFile(L"gdp", File)) return;
    ok_status(GdipCreateStreamOnFile(File, GENERIC_WRITE, &Stream), Ok);
    ok_status(GdipSaveImageToStream((GpImage *)Source, Stream, &PngEncoder, NULL), Ok);
    if (Stream) IStream_Release(Stream);
    ok_status(GdipCreateBitmapFromFileICM(File, &Bitmap), Ok);
    CheckLoaded(__LINE__, Bitmap);
    GdipDisposeImage((GpImage *)Bitmap);
    Bitmap = NULL;
    Stream = NULL;
    ok_status(GdipCreateStreamOnFile(File, GENERIC_READ, &Stream), Ok);
    ok_status(GdipCreateBitmapFromStreamICM(Stream, &Bitmap), Ok);
    CheckLoaded(__LINE__, Bitmap);
    ok_status(GdipImageForceValidation((GpImage *)Bitmap), Ok);
    GdipDisposeImage((GpImage *)Bitmap);
    if (Stream) IStream_Release(Stream);
    Bitmap = NULL;
    Stream = NULL;
    GdipCreateStreamOnFile(File, GENERIC_READ, &Stream);
    ok_status(GdipLoadImageFromStreamICM(Stream, (GpImage **)&Bitmap), Ok);
    CheckLoaded(__LINE__, Bitmap);
    GdipDisposeImage((GpImage *)Bitmap);
    if (Stream) IStream_Release(Stream);
    DeleteFileW(File);
    ok_status(GdipCreateBitmapFromFileICM(NULL, &Bitmap), InvalidParameter);
    ok_status(GdipCreateBitmapFromStreamICM(NULL, &Bitmap), InvalidParameter);
    ok_status(GdipLoadImageFromStreamICM(NULL, (GpImage **)&Bitmap), InvalidParameter);
    ok_status(GdipImageForceValidation(NULL), InvalidParameter);
    ok(GdipCreateStreamOnFile(File, GENERIC_READ, &Stream) != Ok, "a missing file was opened\n");

    ok_status(GdipCloneBitmapArea(10, 0, 5, 6, PixelFormat32bppARGB, Source, &Bitmap), Ok);
    GdipGetImageWidth((GpImage *)Bitmap, &Size);
    ok_int(Size, 5);
    GdipGetImageHeight((GpImage *)Bitmap, &Size);
    ok_int(Size, 6);
    GdipBitmapGetPixel(Bitmap, 0, 0, &Color);
    ok_hex(Color, BLUE);
    GdipDisposeImage((GpImage *)Bitmap);
    ok(GdipCloneBitmapArea(10, 0, 50, 6, PixelFormat32bppARGB, Source, &Bitmap) != Ok, "an area outside of the image was copied\n");
    ok_status(GdipCloneBitmapArea(10, 0, 5, 6, PixelFormat32bppARGB, NULL, &Bitmap), InvalidParameter);

    ok_status(GdipCreateHICONFromBitmap(Source, &Icon), Ok);
    ok(GetIconInfo(Icon, &Info), "no icon\n");
    ok_int(Info.fIcon, TRUE);
    GetObjectW(Info.hbmColor, sizeof(Shape), &Shape);
    ok(Shape.bmWidth == 20 && Shape.bmHeight == 20, "%ld x %ld\n", Shape.bmWidth, Shape.bmHeight);
    DeleteObject(Info.hbmColor);
    DeleteObject(Info.hbmMask);
    DestroyIcon(Icon);
    ok_status(GdipCreateHICONFromBitmap(NULL, &Icon), InvalidParameter);

    Size = 0;
    ok_status(GdipGetImageDecodersSize(&Count, &Size), Ok);
    ok(Count >= 5 && Size >= Count * sizeof(*Decoders), "%u decoders, %u bytes\n", Count, Size);
    Decoders = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Size);
    ok_status(GdipGetImageDecoders(Count, Size, Decoders), Ok);
    for (i = 0; i < Count; i++)
        if (Decoders[i].MimeType && !lstrcmpW(Decoders[i].MimeType, L"image/png")) Found = TRUE;
    ok(Found, "no decoder for PNG\n");
    ok(GdipGetImageDecoders(Count, Size, NULL) != Ok, "no buffer was accepted\n");
    HeapFree(GetProcessHeap(), 0, Decoders);
    ok_status(GdipGetImageDecodersSize(NULL, &Size), InvalidParameter);
}

static void TestText(void)
{
    static const RectF Layout = { 10, 10, 500, 100 };
    static const Rect LayoutI = { 10, 10, 500, 100 };
    GpFontFamily *Family = NULL;
    GpFont *Font = NULL;
    GpPath *Path = NULL;
    GpRectF First, Second;
    WCHAR Name[LF_FACESIZE] = L"";
    HDC Dc = CreateCompatibleDC(NULL);
    HFONT Gdi = CreateFontW(-24, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, 0, 0, L"Tahoma");
    HGDIOBJ Old = SelectObject(Dc, Gdi);
    BOOL Available = FALSE;
    REAL Size = 0;

    ok_status(GdipCreateFontFromDC(Dc, &Font), Ok);
    GdipGetFontSize(Font, &Size);
    ok_near(Size, 24);
    GdipGetFamily(Font, &Family);
    GdipGetFamilyName(Family, Name, LANG_NEUTRAL);
    ok_wstr(Name, L"Tahoma");

    ok_status(GdipIsStyleAvailable(Family, FontStyleRegular, &Available), Ok);
    ok_int(Available, TRUE);
    ok_status(GdipIsStyleAvailable(NULL, FontStyleRegular, &Available), InvalidParameter);

    GdipCreatePath(FillModeAlternate, &Path);
    ok_status(GdipAddPathString(Path, L"HH", 2, Family, FontStyleRegular, 50, &Layout, NULL), Ok);
    GdipGetPathWorldBounds(Path, &First, NULL, NULL);
    ok(First.X >= 10 && First.Y >= 10 && First.Width > 25 && First.Width < 100 && First.Height > 20 && First.Height < 50,
       "bounds (%f, %f, %f, %f)\n", First.X, First.Y, First.Width, First.Height);
    GdipResetPath(Path);
    ok_status(GdipAddPathStringI(Path, L"HH", 2, Family, FontStyleRegular, 50, &LayoutI, NULL), Ok);
    GdipGetPathWorldBounds(Path, &Second, NULL, NULL);
    ok(!memcmp(&First, &Second, sizeof(First)), "the bounds differ\n");
    ok_status(GdipAddPathString(Path, NULL, 2, Family, FontStyleRegular, 50, &Layout, NULL), InvalidParameter);
    ok_status(GdipAddPathStringI(NULL, L"HH", 2, Family, FontStyleRegular, 50, &LayoutI, NULL), InvalidParameter);
    GdipDeletePath(Path);
    GdipDeleteFont(Font);
    GdipDeleteFontFamily(Family);
    SelectObject(Dc, Old);
    DeleteObject(Gdi);
    DeleteDC(Dc);
}

static void CreateBitmaps(void)
{
    INT x, y;

    GdipCreateBitmapFromScan0(20, 20, 0, PixelFormat32bppARGB, NULL, &Source);
    for (y = 0; y < 20; y++)
        for (x = 0; x < 20; x++)
            GdipBitmapSetPixel(Source, x, y, x < 10 ? RED : BLUE);
    GdipCreateBitmapFromScan0(100, 100, 0, PixelFormat32bppARGB, NULL, &Target);
    GdipGetImageGraphicsContext((GpImage *)Target, &Graphics);
}

START_TEST(FlatImage)
{
    struct GdiplusStartupInput Input = { 1 };
    ULONG_PTR Token;

    ok_status(GdiplusStartup(&Token, &Input, NULL), Ok);
    CreateBitmaps();
    TestDraw();
    TestClip();
    TestAttributes();
    TestLoad();
    TestText();
    GdipDeleteGraphics(Graphics);
    GdipDisposeImage((GpImage *)Source);
    GdipDisposeImage((GpImage *)Target);
    GdiplusShutdown(Token);
}
