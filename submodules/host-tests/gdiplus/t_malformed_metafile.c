/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Counts, lengths and nesting in EMF+ records are checked against the size of the record
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define WIN32_LEAN_AND_MEAN
#define WINE_NO_TRACE_MSGS
#include "dll/win32/gdiplus/metafile.c"
#include <hostcheck.h>

static unsigned int Sink, Objects;

static void Touch(const void *Data, SIZE_T Size)
{
    const BYTE *Bytes = Data;

    while (Size--)
        Sink += *Bytes++;
}

int ros_dbg_log(enum __wine_debug_class Class, struct __wine_debug_channel *Channel, const char *File,
    const char *Function, const int Line, const char *Format, ...)
{
    return 0;
}

static GpStatus Make(void **Object)
{
    *Object = calloc(1, sizeof(GpPath) + sizeof(GpRegion) + sizeof(GpBrush));
    Objects++;
    return Ok;
}

static GpStatus Destroy(void *Object)
{
    if (!Object)
        return InvalidParameter;
    free(Object);
    Objects--;
    return Ok;
}

GpStatus WINGDIPAPI GdipCreatePath(GpFillMode Fill, GpPath **Path) { return Make((void **)Path); }
GpStatus WINGDIPAPI GdipDeletePath(GpPath *Path) { return Destroy(Path); }
GpStatus WINGDIPAPI GdipCreatePath2(const GpPointF *Points, const BYTE *Types, INT Count, GpFillMode Fill, GpPath **Path)
{
    Touch(Points, (SIZE_T)Count * sizeof(*Points));
    Touch(Types, Count);
    return Make((void **)Path);
}

GpStatus WINGDIPAPI GdipCreateRegion(GpRegion **Region)
{
    Make((void **)Region);
    (*Region)->node.type = RegionDataInfiniteRect;
    return Ok;
}

void delete_element(region_element *Element)
{
    switch (Element->type)
    {
    case RegionDataRect:
    case RegionDataEmptyRect:
    case RegionDataInfiniteRect:
        break;
    case RegionDataPath:
        GdipDeletePath(Element->elementdata.path);
        break;
    default:
        delete_element(Element->elementdata.combine.left);
        delete_element(Element->elementdata.combine.right);
        free(Element->elementdata.combine.left);
        free(Element->elementdata.combine.right);
    }
}

GpStatus WINGDIPAPI GdipDeleteRegion(GpRegion *Region)
{
    delete_element(&Region->node);
    return Destroy(Region);
}

GpStatus WINGDIPAPI GdipCreateBitmapFromScan0(INT Width, INT Height, INT Stride, PixelFormat Format, BYTE *Bits, GpBitmap **Bitmap)
{
    Touch(Bits, (SIZE_T)Height * Stride);
    return Make((void **)Bitmap);
}

GpStatus WINGDIPAPI GdipSetImagePalette(GpImage *Image, const ColorPalette *Palette)
{
    Touch(Palette->Entries, Palette->Count * sizeof(ARGB));
    return Ok;
}

GpStatus WINGDIPAPI GdipDisposeImage(GpImage *Image) { return Destroy(Image); }
GpStatus WINGDIPAPI GdipCreateSolidFill(ARGB Color, GpSolidFill **Brush) { return Make((void **)Brush); }
GpStatus WINGDIPAPI GdipDeleteBrush(GpBrush *Brush) { return Destroy(Brush); }
GpStatus WINGDIPAPI GdipCreatePen2(GpBrush *Brush, REAL Width, GpUnit Unit, GpPen **Pen) { return Make((void **)Pen); }
GpStatus WINGDIPAPI GdipDeletePen(GpPen *Pen) { return Destroy(Pen); }
GpStatus WINGDIPAPI GdipSetPenCustomStartCap(GpPen *Pen, GpCustomLineCap *Cap) { return Ok; }
GpStatus WINGDIPAPI GdipDeleteCustomLineCap(GpCustomLineCap *Cap) { return Destroy(Cap); }
GpStatus WINGDIPAPI GdipCreateCustomLineCap(GpPath *Fill, GpPath *Stroke, GpLineCap Base, REAL Inset, GpCustomLineCap **Cap)
{
    return Make((void **)Cap);
}
GpStatus WINGDIPAPI GdipSetCustomLineCapStrokeCaps(GpCustomLineCap *Cap, GpLineCap Start, GpLineCap End) { return Ok; }
GpStatus WINGDIPAPI GdipSetCustomLineCapStrokeJoin(GpCustomLineCap *Cap, GpLineJoin Join) { return Ok; }
GpStatus WINGDIPAPI GdipSetCustomLineCapWidthScale(GpCustomLineCap *Cap, REAL Scale) { return Ok; }
GpStatus WINGDIPAPI GdipFillRectangles(GpGraphics *Graphics, GpBrush *Brush, const GpRectF *Rects, INT Count)
{
    Touch(Rects, (SIZE_T)Count * sizeof(*Rects));
    return Ok;
}
GpStatus WINGDIPAPI GdipFillClosedCurve2(GpGraphics *Graphics, GpBrush *Brush, const GpPointF *Points, INT Count, REAL Tension, GpFillMode Fill)
{
    Touch(Points, (SIZE_T)Count * sizeof(*Points));
    return Ok;
}
GpStatus WINGDIPAPI GdipDrawDriverString(GpGraphics *Graphics, const UINT16 *Text, INT Length, const GpFont *Font,
    const GpBrush *Brush, const PointF *Positions, INT Flags, const GpMatrix *Matrix)
{
    Touch(Text, (SIZE_T)Length * sizeof(*Text));
    Touch(Positions, (SIZE_T)Length * sizeof(*Positions));
    return Ok;
}

static GpMetafile Metafile;

/* The record ends where its allocation ends */
static GpStatus Play(EmfPlusRecordType Type, UINT Flags, const DWORD *Data, UINT Size)
{
    BYTE *Record = malloc(sizeof(EmfPlusRecordHeader) + Size);
    GpStatus Status;

    memcpy(Record + sizeof(EmfPlusRecordHeader), Data, Size);
    Status = GdipPlayMetafileRecord(&Metafile, Type, Flags, Size, Record + sizeof(EmfPlusRecordHeader));
    free(Record);
    return Status;
}

static GpStatus PlayObject(BYTE Type, const DWORD *Data, UINT Size)
{
    GpStatus Status = Play(EmfPlusRecordTypeObject, Type << 8, Data, Size);
    BOOL Stored = Metafile.objtable[0].type != ObjectTypeInvalid;

    HOST_CHECK(Stored == (Status == Ok));
    HOST_CHECK(!Stored || Metafile.objtable[0].u.object);
    if (Stored)
        metafile_free_object_table_entry(&Metafile, 0);
    HOST_CHECK(Objects == 0);
    return Status;
}

static void TestPath(void)
{
    DWORD Data[6] = { VERSION_MAGIC2, 1, 0, 0, 0, 0 };

    HOST_CHECK(PlayObject(ObjectTypePath, Data, sizeof(Data)) == Ok);
    Data[2] = 0x4000;
    HOST_CHECK(PlayObject(ObjectTypePath, Data, sizeof(Data)) == Ok);
    Data[1] = 3;
    HOST_CHECK(PlayObject(ObjectTypePath, Data, sizeof(Data)) == InvalidParameter);
    Data[1] = 0x33333334; /* 5 bytes each are 4 modulo 4 GB */
    HOST_CHECK(PlayObject(ObjectTypePath, Data, sizeof(Data)) == InvalidParameter);
    Data[2] = 0;
    Data[1] = 0x1c71c71d; /* and 9 bytes each are 5 */
    HOST_CHECK(PlayObject(ObjectTypePath, Data, sizeof(Data)) == InvalidParameter);
}

static void TestRegion(void)
{
    static DWORD Data[0x10000];
    UINT i;

    Data[0] = VERSION_MAGIC2;
    Data[2] = CombineModeUnion;
    Data[3] = RegionDataEmptyRect;
    Data[4] = RegionDataInfiniteRect;
    HOST_CHECK(PlayObject(ObjectTypeRegion, Data, 5 * sizeof(DWORD)) == Ok);
    HOST_CHECK(PlayObject(ObjectTypeRegion, Data, 4 * sizeof(DWORD)) == InvalidParameter);
    HOST_CHECK(PlayObject(ObjectTypeRegion, Data, 3 * sizeof(DWORD)) == InvalidParameter);
    Data[4] = RegionDataPath;
    Data[5] = 0x80000000;
    HOST_CHECK(PlayObject(ObjectTypeRegion, Data, 12 * sizeof(DWORD)) == InvalidParameter);
    Data[5] = 24;
    Data[6] = VERSION_MAGIC2;
    Data[7] = 1;
    HOST_CHECK(PlayObject(ObjectTypeRegion, Data, 12 * sizeof(DWORD)) == Ok);
    Data[7] = 100;
    HOST_CHECK(PlayObject(ObjectTypeRegion, Data, 12 * sizeof(DWORD)) == InvalidParameter);

    for (i = 2; i < ARRAY_SIZE(Data); i++)
        Data[i] = CombineModeUnion;
    HOST_CHECK(PlayObject(ObjectTypeRegion, Data, sizeof(Data)) == InvalidParameter);
    for (i = 1000; i < 2001; i++)
        Data[i + 2] = RegionDataEmptyRect;
    HOST_CHECK(PlayObject(ObjectTypeRegion, Data, 2003 * sizeof(DWORD)) == Ok);
}

static void TestImage(void)
{
    /* version, type, width, height, stride, format, type, palette flags, count, entries, pixels */
    DWORD Data[12] = { VERSION_MAGIC2, ImageDataTypeBitmap, 8, 1, 4, PixelFormat1bppIndexed, BitmapDataTypePixel, 0, 2 };

    HOST_CHECK(PlayObject(ObjectTypeImage, Data, sizeof(Data)) == Ok);
    Data[8] = 0x40000000;
    HOST_CHECK(PlayObject(ObjectTypeImage, Data, sizeof(Data)) == InvalidParameter);
    Data[8] = 2;
    Data[2] = 33;
    HOST_CHECK(PlayObject(ObjectTypeImage, Data, sizeof(Data)) == InvalidParameter);
    Data[2] = 8;
    Data[3] = 2;
    HOST_CHECK(PlayObject(ObjectTypeImage, Data, sizeof(Data)) == InvalidParameter);
    Data[3] = 0x40000000;
    HOST_CHECK(PlayObject(ObjectTypeImage, Data, sizeof(Data)) == InvalidParameter);
    Data[3] = 1;
    Data[4] = (DWORD)-4;
    HOST_CHECK(PlayObject(ObjectTypeImage, Data, sizeof(Data)) == InvalidParameter);
}

static void TestPen(void)
{
    /* version, type, flags, unit, width, solid brush */
    DWORD Plain[8] = { VERSION_MAGIC2, 0, 0, 0, 0, VERSION_MAGIC2, BrushTypeSolidColor, 0xff000000 };
    DWORD Dashed[9] = { VERSION_MAGIC2, 0, PenDataDashedLine, 0, 0, 0, VERSION_MAGIC2, BrushTypeSolidColor, 0xff000000 };
    /* cap size, version, type, flags, 11 values, path length, path of one point, brush */
    DWORD Cap[30] = { VERSION_MAGIC2, 0, PenDataCustomStartCap, 0, 0, 84, VERSION_MAGIC2, CustomLineCapTypeDefault, CustomLineCapDataFillPath };
    UINT i;

    HOST_CHECK(PlayObject(ObjectTypePen, Plain, sizeof(Plain)) == Ok);
    for (i = 0; i < sizeof(Plain); i++)
        HOST_CHECK(PlayObject(ObjectTypePen, Plain, i) == InvalidParameter);
    Plain[2] = PenDataTransform | PenDataNonCenter;
    HOST_CHECK(PlayObject(ObjectTypePen, Plain, sizeof(Plain)) == InvalidParameter);

    HOST_CHECK(PlayObject(ObjectTypePen, Dashed, sizeof(Dashed)) == Ok);
    Dashed[5] = 0x40000000;
    HOST_CHECK(PlayObject(ObjectTypePen, Dashed, sizeof(Dashed)) == InvalidParameter);
    Dashed[2] = PenDataCompoundLine;
    HOST_CHECK(PlayObject(ObjectTypePen, Dashed, sizeof(Dashed)) == InvalidParameter);

    Cap[20] = 24;
    Cap[21] = VERSION_MAGIC2;
    Cap[22] = 1;
    Cap[27] = VERSION_MAGIC2;
    Cap[28] = BrushTypeSolidColor;
    HOST_CHECK(PlayObject(ObjectTypePen, Cap, sizeof(Cap)) == Ok);
    Cap[22] = 2;
    HOST_CHECK(PlayObject(ObjectTypePen, Cap, sizeof(Cap)) == InvalidParameter);
    Cap[22] = 1;
    Cap[20] = 0x7fffffff;
    HOST_CHECK(PlayObject(ObjectTypePen, Cap, sizeof(Cap)) == InvalidParameter);
    Cap[20] = 24;
    Cap[5] = 0xfffffffc;
    HOST_CHECK(PlayObject(ObjectTypePen, Cap, sizeof(Cap)) == InvalidParameter);
}

static void TestRecords(void)
{
    DWORD Data[8] = { 0xff000000, 1 };
    UINT i;

    HOST_CHECK(Play(EmfPlusRecordTypeFillRects, 0xc000, Data, 16) == Ok);
    Data[1] = 0x20000001;
    HOST_CHECK(Play(EmfPlusRecordTypeFillRects, 0xc000, Data, 16) == InvalidParameter);

    /* brush, tension, count, points */
    Data[1] = 0;
    Data[2] = 1;
    HOST_CHECK(Play(EmfPlusRecordTypeFillClosedCurve, 0x8000, Data, 20) == Ok);
    Data[2] = 0x20000001;
    HOST_CHECK(Play(EmfPlusRecordTypeFillClosedCurve, 0x8000, Data, 20) == InvalidParameter);

    /* color, options, matrix, count, characters and positions */
    Metafile.objtable[1].type = ObjectTypeFont;
    Data[2] = 0;
    Data[3] = 1;
    HOST_CHECK(Play(EmfPlusRecordTypeDrawDriverString, 0x8001, Data, 28) == Ok);
    Data[3] = 0x33333334;
    HOST_CHECK(Play(EmfPlusRecordTypeDrawDriverString, 0x8001, Data, 24) == InvalidParameter);
    Metafile.objtable[1].type = ObjectTypeInvalid;

    HOST_CHECK(Play(EmfPlusRecordTypeBeginContainer, 0, Data, 32) == InvalidParameter);
    for (i = 0; i < 4; i++)
    {
        HOST_CHECK(Play(EmfPlusRecordTypeSave, 0, Data, i) == InvalidParameter);
        HOST_CHECK(Play(EmfPlusRecordTypeRestore, 0, Data, i) == InvalidParameter);
        HOST_CHECK(Play(EmfPlusRecordTypeBeginContainerNoParams, 0, Data, i) == InvalidParameter);
        HOST_CHECK(Play(EmfPlusRecordTypeEndContainer, 0, Data, i) == InvalidParameter);
    }
    HOST_CHECK(Objects == 0);
}

static UINT Calls;

static BOOL CALLBACK CountRecord(EmfPlusRecordType Type, UINT Flags, UINT Size, const BYTE *Data, VOID *Context)
{
    if (Size)
        Touch(Data, Size);
    return ++Calls < 100;
}

static UINT Enumerate(DWORD Size, DWORD DataSize, DWORD CommentSize)
{
    struct enum_metafile_data Context = { CountRecord, NULL, &Metafile };
    DWORD *Record = calloc(1, 32);

    Record[0] = EMR_GDICOMMENT;
    Record[1] = 32;
    Record[2] = CommentSize;
    memcpy(&Record[3], "EMF+", 4);
    Record[4] = EmfPlusRecordTypeEndOfFile;
    Record[5] = Size;
    Record[6] = DataSize;
    Calls = 0;
    enum_metafile_proc(NULL, NULL, (const ENHMETARECORD *)Record, 0, (LPARAM)&Context);
    free(Record);
    return Calls;
}

int main(void)
{
    Metafile.playback_graphics = (GpGraphics *)&Metafile;
    list_init(&Metafile.containers);

    TestPath();
    TestRegion();
    TestImage();
    TestPen();
    TestRecords();

    HOST_CHECK(Enumerate(12, 0, 20) == 1);
    HOST_CHECK(Enumerate(16, 4, 20) == 1);
    HOST_CHECK(Enumerate(0, 0, 20) == 0);
    HOST_CHECK(Enumerate(12, 4, 20) == 0);
    HOST_CHECK(Enumerate(20, 8, 20) == 0);
    HOST_CHECK(Enumerate(0xfffffff0, 0, 20) == 0);
    Enumerate(12, 0, 0x1000);
    return HOST_CHECK_DONE();
}
