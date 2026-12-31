/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test metafile enumeration, pen units, cap strokes, image properties and output channels
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <objbase.h>
#include <gdiplus.h>

typedef GpStatus (WINAPI *PFN_Points)(GpGraphics *, const GpMetafile *, const GpPointF *, INT, EnumerateMetafileProc, VOID *, const GpImageAttributes *);
typedef GpStatus (WINAPI *PFN_PointsI)(GpGraphics *, const GpMetafile *, const GpPoint *, INT, EnumerateMetafileProc, VOID *, const GpImageAttributes *);
typedef GpStatus (WINAPI *PFN_SrcPoint)(GpGraphics *, const GpMetafile *, const GpPointF *, const GpRectF *, Unit, EnumerateMetafileProc, VOID *, const GpImageAttributes *);
typedef GpStatus (WINAPI *PFN_SrcPointI)(GpGraphics *, const GpMetafile *, const GpPoint *, const GpRect *, Unit, EnumerateMetafileProc, VOID *, const GpImageAttributes *);
typedef GpStatus (WINAPI *PFN_SrcPointsI)(GpGraphics *, const GpMetafile *, const GpPoint *, INT, const GpRect *, Unit, EnumerateMetafileProc, VOID *, const GpImageAttributes *);
typedef GpStatus (WINAPI *PFN_StrokeCaps)(GpCustomLineCap *, GpLineCap *, GpLineCap *);
typedef GpStatus (WINAPI *PFN_PenUnit)(GpPen *, GpUnit);
typedef GpStatus (WINAPI *PFN_ToStream)(const GpGraphics *, GpMetafile *, BOOL *, IStream *, EmfType, const WCHAR *, GpMetafile **);

#define ok_status(Call, Expected) \
    do \
    { \
        GpStatus Status_ = (Call); \
        ok(Status_ == (Expected), "%s: status %d, expected %d\n", #Call, Status_, (Expected)); \
    } while (0)

#define GET(Type, Name) \
    Type p##Name = (Type)GetProcAddress(GetModuleHandleW(L"gdiplus.dll"), #Name); \
    ok(p##Name != NULL, "no %s\n", #Name)

static GpBitmap *Target;
static GpGraphics *Graphics;

static ARGB TargetPixel(INT X, INT Y)
{
    ARGB Color = 0xdeadbeef;

    GdipBitmapGetPixel(Target, X, Y, &Color);
    return Color;
}

#define ok_pixel(X, Y, Expected) \
    ok(TargetPixel(X, Y) == (Expected), "pixel (%d, %d) is %#lx, expected %#lx\n", X, Y, TargetPixel(X, Y), (ULONG)(Expected))

static BOOL CALLBACK CountRecords(EmfPlusRecordType Type, UINT Flags, UINT Size, const BYTE *Data, VOID *Context)
{
    INT *Counts = Context;

    Counts[0]++;
    if (Type == EmfPlusRecordTypeFillRects) Counts[1]++;
    return TRUE;
}

static GpMetafile *RecordMetafile(void)
{
    static const GpRectF Frame = { 0, 0, 100, 100 };
    GpMetafile *Metafile = NULL;
    GpGraphics *Recorder = NULL;
    GpSolidFill *Brush = NULL;
    HDC Screen = GetDC(NULL);

    ok_status(GdipRecordMetafile(Screen, EmfTypeEmfPlusOnly, &Frame, MetafileFrameUnitPixel, L"test", &Metafile), Ok);
    ReleaseDC(NULL, Screen);
    ok_status(GdipGetImageGraphicsContext((GpImage *)Metafile, &Recorder), Ok);
    ok_status(GdipCreateSolidFill(0xff0000ff, &Brush), Ok);
    ok_status(GdipFillRectangle(Recorder, (GpBrush *)Brush, 0, 0, 50, 50), Ok);
    GdipDeleteBrush((GpBrush *)Brush);
    ok_status(GdipDeleteGraphics(Recorder), Ok);
    return Metafile;
}

#define ok_enumerated(Call) \
    do \
    { \
        Counts[0] = Counts[1] = 0; \
        ok_status(Call, Ok); \
        ok(Counts[0] >= 3, "%d records\n", Counts[0]); \
        ok(Counts[1] == 1, "%d filled rectangles\n", Counts[1]); \
    } while (0)

static void TestEnumerate(void)
{
    static const GpPointF Points[3] = { { 20, 20 }, { 60, 20 }, { 20, 60 } };
    static const GpPoint PointsI[3] = { { 20, 20 }, { 60, 20 }, { 20, 60 } };
    static const GpPoint Point = { 20, 20 };
    static const GpRectF Source = { 0, 0, 40, 40 };
    static const GpRect SourceI = { 0, 0, 40, 40 };
    GpMetafile *Metafile = RecordMetafile();
    INT Counts[2];
    GET(PFN_Points, GdipEnumerateMetafileDestPoints);
    GET(PFN_PointsI, GdipEnumerateMetafileDestPointsI);
    GET(PFN_SrcPoint, GdipEnumerateMetafileSrcRectDestPoint);
    GET(PFN_SrcPointI, GdipEnumerateMetafileSrcRectDestPointI);
    GET(PFN_SrcPointsI, GdipEnumerateMetafileSrcRectDestPointsI);

    if (pGdipEnumerateMetafileDestPoints)
    {
        ok_enumerated(pGdipEnumerateMetafileDestPoints(Graphics, Metafile, Points, 3, CountRecords, Counts, NULL));
        ok_status(pGdipEnumerateMetafileDestPoints(NULL, Metafile, Points, 3, CountRecords, Counts, NULL), InvalidParameter);
        ok_status(pGdipEnumerateMetafileDestPoints(Graphics, NULL, Points, 3, CountRecords, Counts, NULL), InvalidParameter);
        ok_status(pGdipEnumerateMetafileDestPoints(Graphics, Metafile, NULL, 3, CountRecords, Counts, NULL), InvalidParameter);
        ok_status(pGdipEnumerateMetafileDestPoints(Graphics, Metafile, Points, 2, CountRecords, Counts, NULL), InvalidParameter);
    }
    if (pGdipEnumerateMetafileDestPointsI)
        ok_enumerated(pGdipEnumerateMetafileDestPointsI(Graphics, Metafile, PointsI, 3, CountRecords, Counts, NULL));
    if (pGdipEnumerateMetafileSrcRectDestPoint)
        ok_enumerated(pGdipEnumerateMetafileSrcRectDestPoint(Graphics, Metafile, Points, &Source, UnitPixel, CountRecords, Counts, NULL));
    if (pGdipEnumerateMetafileSrcRectDestPointI)
        ok_enumerated(pGdipEnumerateMetafileSrcRectDestPointI(Graphics, Metafile, &Point, &SourceI, UnitPixel, CountRecords, Counts, NULL));
    if (pGdipEnumerateMetafileSrcRectDestPointsI)
    {
        ok_enumerated(pGdipEnumerateMetafileSrcRectDestPointsI(Graphics, Metafile, PointsI, 3, &SourceI, UnitPixel, CountRecords, Counts, NULL));
        ok_status(pGdipEnumerateMetafileSrcRectDestPointsI(Graphics, Metafile, PointsI, 4, &SourceI, UnitPixel, CountRecords, Counts, NULL), InvalidParameter);
    }
    GdipDisposeImage((GpImage *)Metafile);
}

static INT LineHeight(GpPen *Pen)
{
    INT Y, Count = 0;

    GdipGraphicsClear(Graphics, 0xffffffff);
    ok_status(GdipDrawLine(Graphics, Pen, 10, 50, 90, 50), Ok);
    for (Y = 0; Y < 100; Y++)
        if (TargetPixel(50, Y) != 0xffffffff) Count++;
    return Count;
}

static void TestPenUnit(void)
{
    GpPen *Pen = NULL;
    GpUnit Current;
    INT Height;
    GET(PFN_PenUnit, GdipSetPenUnit);

    ok_status(GdipBitmapSetResolution(Target, 144, 144), Ok);
    GdipDeleteGraphics(Graphics);
    ok_status(GdipGetImageGraphicsContext((GpImage *)Target, &Graphics), Ok);
    ok_status(GdipCreatePen1(0xff000000, 6, UnitPoint, &Pen), Ok);
    if (Pen)
    {
        Current = 77;
        ok_status(GdipGetPenUnit(Pen, &Current), Ok);
        ok(Current == UnitPoint, "unit is %d\n", Current);
        Height = LineHeight(Pen);
        ok(Height == 12, "6 points at 144 dpi are %d pixels\n", Height);
        if (pGdipSetPenUnit)
        {
            ok_status(pGdipSetPenUnit(Pen, UnitPixel), Ok);
            GdipGetPenUnit(Pen, &Current);
            ok(Current == UnitPixel, "unit is %d\n", Current);
            Height = LineHeight(Pen);
            ok(Height == 6, "6 pixels are %d\n", Height);
            ok_status(pGdipSetPenUnit(NULL, UnitPixel), InvalidParameter);
        }
        GdipDeletePen(Pen);
    }
}

static void TestStrokeCaps(void)
{
    GpLineCap Start = 77, End = 77;
    GpCustomLineCap *Cap = NULL;
    GpPath *Path = NULL;
    GET(PFN_StrokeCaps, GdipGetCustomLineCapStrokeCaps);

    if (!pGdipGetCustomLineCapStrokeCaps) return;
    ok_status(GdipCreatePath(FillModeAlternate, &Path), Ok);
    ok_status(GdipAddPathRectangle(Path, -5, -5, 10, 10), Ok);
    ok_status(GdipCreateCustomLineCap(NULL, Path, LineCapFlat, 0, &Cap), Ok);
    ok_status(pGdipGetCustomLineCapStrokeCaps(Cap, &Start, &End), Ok);
    ok(Start == LineCapFlat && End == LineCapFlat, "caps are %d and %d\n", Start, End);
    ok_status(GdipSetCustomLineCapStrokeCaps(Cap, LineCapSquare, LineCapRound), Ok);
    ok_status(pGdipGetCustomLineCapStrokeCaps(Cap, &Start, &End), Ok);
    ok(Start == LineCapSquare && End == LineCapRound, "caps are %d and %d\n", Start, End);
    ok_status(pGdipGetCustomLineCapStrokeCaps(NULL, &Start, &End), InvalidParameter);
    ok_status(pGdipGetCustomLineCapStrokeCaps(Cap, NULL, &End), InvalidParameter);
    GdipDeleteCustomLineCap(Cap);
    GdipDeletePath(Path);
}

static void TestProperties(void)
{
    USHORT Orientation = 6;
    char Maker[] = "LiberNT";
    PropertyItem First = { PropertyTagOrientation, sizeof(Orientation), PropertyTagTypeShort, &Orientation };
    PropertyItem Second = { PropertyTagEquipMake, sizeof(Maker), PropertyTagTypeASCII, Maker };
    PROPID Ids[2] = { 0 };
    BYTE Buffer[128];
    PropertyItem *Item = (PropertyItem *)Buffer;
    GpImage *Image = (GpImage *)Target;
    UINT Count = 77, Size = 77;

    ok_status(GdipSetPropertyItem(Image, &First), Ok);
    ok_status(GdipSetPropertyItem(Image, &Second), Ok);
    ok_status(GdipGetPropertyCount(Image, &Count), Ok);
    ok(Count == 2, "%u properties\n", Count);
    ok_status(GdipGetPropertyIdList(Image, 2, Ids), Ok);
    ok(Ids[0] == PropertyTagOrientation && Ids[1] == PropertyTagEquipMake, "ids are %#lx and %#lx\n", Ids[0], Ids[1]);

    Orientation = 1;
    ok_status(GdipSetPropertyItem(Image, &First), Ok);
    ok_status(GdipGetPropertyCount(Image, &Count), Ok);
    ok(Count == 2, "%u properties\n", Count);
    Orientation = 0;
    ok_status(GdipGetPropertyItemSize(Image, PropertyTagOrientation, &Size), Ok);
    ok(Size == sizeof(PropertyItem) + sizeof(USHORT), "size is %u\n", Size);
    if (Size <= sizeof(Buffer))
    {
        memset(Buffer, 0, sizeof(Buffer));
        ok_status(GdipGetPropertyItem(Image, PropertyTagOrientation, Size, Item), Ok);
        ok(Item->value && *(USHORT *)Item->value == 1, "orientation is wrong\n");
    }

    ok_status(GdipRemovePropertyItem(Image, PropertyTagOrientation), Ok);
    ok_status(GdipRemovePropertyItem(Image, PropertyTagOrientation), PropertyNotFound);
    ok_status(GdipGetPropertyItemSize(Image, PropertyTagOrientation, &Size), PropertyNotFound);
    ok_status(GdipGetPropertyItemSize(Image, PropertyTagEquipMake, &Size), Ok);
    if (Size <= sizeof(Buffer))
    {
        ok_status(GdipGetPropertyItem(Image, PropertyTagEquipMake, Size, Item), Ok);
        ok(Item->value && !strcmp(Item->value, "LiberNT"), "maker is wrong\n");
    }
    ok_status(GdipRemovePropertyItem(Image, PropertyTagEquipMake), Ok);
    ok_status(GdipGetPropertyCount(Image, &Count), Ok);
    ok(Count == 0, "%u properties\n", Count);
    ok_status(GdipSetPropertyItem(NULL, &First), InvalidParameter);
    ok_status(GdipSetPropertyItem(Image, NULL), InvalidParameter);
    ok_status(GdipRemovePropertyItem(NULL, PropertyTagOrientation), InvalidParameter);
}

static void TestChannel(void)
{
    static const struct
    {
        ColorChannelFlags Channel;
        BYTE Low, High;
    } Tests[] =
    {
        { ColorChannelFlagsC, 0x00, 0x30 }, { ColorChannelFlagsM, 0xd0, 0xff },
        { ColorChannelFlagsY, 0xd0, 0xff }, { ColorChannelFlagsK, 0xd0, 0xff },
    };
    GpImageAttributes *Attributes = NULL;
    GpBitmap *Source = NULL;
    ARGB Color;
    INT X, Y;
    UINT i;

    ok_status(GdipCreateBitmapFromScan0(10, 10, 0, PixelFormat32bppARGB, NULL, &Source), Ok);
    for (Y = 0; Y < 10; Y++)
        for (X = 0; X < 10; X++)
            GdipBitmapSetPixel(Source, X, Y, 0xff00ffff);
    ok_status(GdipCreateImageAttributes(&Attributes), Ok);
    ok_status(GdipSetImageAttributesOutputChannel(NULL, ColorAdjustTypeBitmap, TRUE, ColorChannelFlagsC), InvalidParameter);
    ok_status(GdipSetImageAttributesOutputChannel(Attributes, ColorAdjustTypeCount, TRUE, ColorChannelFlagsC), InvalidParameter);
    for (i = 0; i < _countof(Tests); i++)
    {
        GdipGraphicsClear(Graphics, 0xffffffff);
        ok_status(GdipSetImageAttributesOutputChannel(Attributes, ColorAdjustTypeBitmap, TRUE, Tests[i].Channel), Ok);
        ok_status(GdipDrawImageRectRectI(Graphics, (GpImage *)Source, 0, 0, 10, 10, 0, 0, 10, 10, UnitPixel, Attributes, NULL, NULL), Ok);
        Color = TargetPixel(5, 5);
        ok((Color & 0xff) == (Color >> 8 & 0xff) && (Color & 0xff) == (Color >> 16 & 0xff), "channel %u: %#lx\n", i, Color);
        ok((Color & 0xff) >= Tests[i].Low && (Color & 0xff) <= Tests[i].High, "channel %u of cyan: %#lx\n", i, Color);
    }
    ok_status(GdipSetImageAttributesOutputChannel(Attributes, ColorAdjustTypeBitmap, FALSE, ColorChannelFlagsC), Ok);
    ok_status(GdipDrawImageRectRectI(Graphics, (GpImage *)Source, 0, 0, 10, 10, 0, 0, 10, 10, UnitPixel, Attributes, NULL, NULL), Ok);
    ok_pixel(5, 5, 0xff00ffff);

    GdipGraphicsClear(Graphics, 0xffffffff);
    ok_status(GdipSetImageAttributesOutputChannel(Attributes, ColorAdjustTypeBitmap, TRUE, ColorChannelFlagsM), Ok);
    ok_status(GdipResetImageAttributes(Attributes, ColorAdjustTypeBitmap), Ok);
    ok_status(GdipDrawImageRectRectI(Graphics, (GpImage *)Source, 0, 0, 10, 10, 0, 0, 10, 10, UnitPixel, Attributes, NULL, NULL), Ok);
    ok_pixel(5, 5, 0xff00ffff);
    GdipDisposeImageAttributes(Attributes);
    GdipDisposeImage((GpImage *)Source);
}

static GpImage *SaveAndReopen(GpImage *Image)
{
    static const CLSID Jpeg = { 0x557cf401, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
    LARGE_INTEGER Zero = { { 0 } };
    GpImage *Reopened = NULL;
    IStream *Stream = NULL;

    ok(CreateStreamOnHGlobal(NULL, TRUE, &Stream) == S_OK, "no stream\n");
    ok_status(GdipSaveImageToStream(Image, Stream, &Jpeg, NULL), Ok);
    IStream_Seek(Stream, Zero, STREAM_SEEK_SET, NULL);
    ok_status(GdipLoadImageFromStream(Stream, &Reopened), Ok);
    IStream_Release(Stream);
    GdipDisposeImage(Image);
    return Reopened;
}

static void CheckProperty(INT Line, GpImage *Image, const PropertyItem *Expected)
{
    BYTE Buffer[128];
    PropertyItem *Item = (PropertyItem *)Buffer;
    UINT Size = 0;
    GpStatus Status;

    Status = GdipGetPropertyItemSize(Image, Expected->id, &Size);
    ok_(__FILE__, Line)(Status == Ok && Size == sizeof(*Item) + Expected->length, "property %#lx: status %d, size %u\n",
        Expected->id, Status, Size);
    if (Status != Ok || Size > sizeof(Buffer))
        return;
    Status = GdipGetPropertyItem(Image, Expected->id, Size, Item);
    ok_(__FILE__, Line)(Status == Ok && Item->type == Expected->type && !memcmp(Item->value, Expected->value, Expected->length),
        "property %#lx: status %d, type %u\n", Expected->id, Status, Item->type);
}

static void TestSavedProperties(void)
{
    static char First[] = "First title", Second[] = "Changed", Date[] = "2026:12:31 23:59:59";
    ULONG Exposure[2] = { 1, 250 }, Latitude[6] = { 48, 1, 51, 1, 30, 1 };
    USHORT Orientation = 3;
    PropertyItem Title = { PropertyTagImageTitle, sizeof(First), PropertyTagTypeASCII, First };
    PropertyItem Others[] =
    {
        { PropertyTagOrientation, sizeof(Orientation), PropertyTagTypeShort, &Orientation },
        { PropertyTagExifDTOrig, sizeof(Date), PropertyTagTypeASCII, Date },
        { PropertyTagExifExposureTime, sizeof(Exposure), PropertyTagTypeRational, Exposure },
        { PropertyTagGpsLatitude, sizeof(Latitude), PropertyTagTypeRational, Latitude },
    };
    GpBitmap *Bitmap = NULL;
    GpImage *Image;
    UINT Size, i;

    ok_status(GdipCreateBitmapFromScan0(16, 16, 0, PixelFormat24bppRGB, NULL, &Bitmap), Ok);
    Image = (GpImage *)Bitmap;
    ok_status(GdipSetPropertyItem(Image, &Title), Ok);
    for (i = 0; i < _countof(Others); i++)
        ok_status(GdipSetPropertyItem(Image, &Others[i]), Ok);

    Image = SaveAndReopen(Image);
    if (!Image)
        return;
    CheckProperty(__LINE__, Image, &Title);
    for (i = 0; i < _countof(Others); i++)
        CheckProperty(__LINE__, Image, &Others[i]);

    Title.value = Second;
    Title.length = sizeof(Second);
    ok_status(GdipSetPropertyItem(Image, &Title), Ok);
    ok_status(GdipRemovePropertyItem(Image, PropertyTagExifDTOrig), Ok);
    Image = SaveAndReopen(Image);
    if (!Image)
        return;
    CheckProperty(__LINE__, Image, &Title);
    ok_status(GdipGetPropertyItemSize(Image, PropertyTagExifDTOrig, &Size), PropertyNotFound);
    CheckProperty(__LINE__, Image, &Others[0]);
    CheckProperty(__LINE__, Image, &Others[2]);
    CheckProperty(__LINE__, Image, &Others[3]);
    GdipDisposeImage(Image);
}

static void TestConvertToStream(void)
{
    static const GpRectF Frame = { 0, 0, 100, 100 };
    GpMetafile *Metafile = NULL, *Converted = NULL;
    IStream *Stream = NULL;
    LARGE_INTEGER Zero = { { 0 } };
    ENHMETAHEADER Header;
    HDC Screen = GetDC(NULL);
    BOOL Success = 77;
    ULONG Read = 0;
    GpStatus Status;
    GET(PFN_ToStream, GdipConvertToEmfPlusToStream);

    ok_status(GdipRecordMetafile(Screen, EmfTypeEmfOnly, &Frame, MetafileFrameUnitPixel, NULL, &Metafile), Ok);
    ReleaseDC(NULL, Screen);
    if (pGdipConvertToEmfPlusToStream && Metafile)
    {
        ok(CreateStreamOnHGlobal(NULL, TRUE, &Stream) == S_OK, "no stream\n");
        ok_status(pGdipConvertToEmfPlusToStream(Graphics, Metafile, &Success, NULL, EmfTypeEmfPlusOnly, NULL, &Converted), InvalidParameter);
        Status = pGdipConvertToEmfPlusToStream(Graphics, Metafile, &Success, Stream, EmfTypeEmfPlusOnly, NULL, &Converted);
        ok(Status == Ok, "status is %d\n", Status);
        if (Status == Ok)
        {
            memset(&Header, 0, sizeof(Header));
            IStream_Seek(Stream, Zero, STREAM_SEEK_SET, NULL);
            IStream_Read(Stream, &Header, sizeof(Header), &Read);
            ok(Read == sizeof(Header) && Header.dSignature == ENHMETA_SIGNATURE, "no metafile in the stream\n");
            GdipDisposeImage((GpImage *)Converted);
        }
        IStream_Release(Stream);
    }
    GdipDisposeImage((GpImage *)Metafile);
}

START_TEST(FlatRest)
{
    struct GdiplusStartupInput Input = { 1, NULL, FALSE, FALSE };
    ULONG_PTR Token;

    ok_status(GdiplusStartup(&Token, &Input, NULL), Ok);
    ok_status(GdipCreateBitmapFromScan0(100, 100, 0, PixelFormat32bppARGB, NULL, &Target), Ok);
    ok_status(GdipGetImageGraphicsContext((GpImage *)Target, &Graphics), Ok);
    TestEnumerate();
    TestStrokeCaps();
    TestProperties();
    TestSavedProperties();
    TestChannel();
    TestConvertToStream();
    TestPenUnit();
    GdipDeleteGraphics(Graphics);
    GdipDisposeImage((GpImage *)Target);
    GdiplusShutdown(Token);
}
