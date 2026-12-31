/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Test recording, loading and enumerating GDI+ metafiles
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <math.h>
#include <objbase.h>
#include <ole2.h>
#include <gdiplus.h>

#define ok_status(Call, Expected) \
    do \
    { \
        GpStatus Status_ = (Call); \
        ok(Status_ == (Expected), "%s: status %d, expected %d\n", #Call, Status_, (Expected)); \
    } while (0)

#define ok_near(Value, Expected) \
    ok(fabs((Value) - (Expected)) < 0.001, "%s is %f, expected %f\n", #Value, (double)(Value), (double)(Expected))

#define FILE_NAME L"flatmeta.emf"

struct expected_records
{
    INT Header;
    INT End;
    INT Comments;
    INT Fills;
};

static HDC Dc;
static GpBitmap *Target;
static GpGraphics *Graphics;

static BOOL CALLBACK CountRecord(EmfPlusRecordType Type, UINT Flags, UINT Size, const BYTE *Data, VOID *Context)
{
    struct expected_records *Seen = Context;

    if (Type == EmfPlusRecordTypeHeader) Seen->Header++;
    if (Type == EmfPlusRecordTypeEndOfFile) Seen->End++;
    if (Type == EmfPlusRecordTypeFillRects) Seen->Fills++;
    if (Type == EmfPlusRecordTypeComment && Size >= 4 && !memcmp(Data, "note", 4)) Seen->Comments++;
    return TRUE;
}

static void CheckRecords(int Line, const struct expected_records *Seen)
{
    ok_(__FILE__, Line)(Seen->Header == 1 && Seen->End == 1 && Seen->Fills == 1 && Seen->Comments == 1,
                        "header %d, end %d, fills %d, comments %d\n", Seen->Header, Seen->End, Seen->Fills, Seen->Comments);
}

static void FinishRecording(int Line, GpMetafile *Metafile)
{
    GpGraphics *Recorder = NULL;
    GpSolidFill *Brush = NULL;
    MetafileHeader Header = { 0 };

    ok_(__FILE__, Line)(Metafile != NULL, "no metafile\n");
    if (!Metafile) return;
    GdipGetImageGraphicsContext((GpImage *)Metafile, &Recorder);
    GdipCreateSolidFill(0xffff0000, &Brush);
    GdipFillRectangleI(Recorder, (GpBrush *)Brush, 0, 0, 50, 50);
    ok_status(GdipComment(Recorder, 4, (const BYTE *)"note"), Ok);
    GdipDeleteBrush((GpBrush *)Brush);
    GdipDeleteGraphics(Recorder);
    GdipGetMetafileHeaderFromMetafile(Metafile, &Header);
    ok_(__FILE__, Line)(Header.Type == MetafileTypeEmfPlusOnly, "type %d\n", Header.Type);
    ok_(__FILE__, Line)(Header.Width == 100 && Header.Height == 100, "%d x %d\n", Header.Width, Header.Height);
}

static void TestEnumerate(GpMetafile *Metafile)
{
    static const GpPointF Point = { 1, 2 };
    static const GpPoint PointI = { 1, 2 };
    static const GpRectF Rect = { 0, 0, 50, 50 };
    static const GpRect RectI = { 0, 0, 50, 50 };
    struct expected_records Seen;

#define ENUMERATE(Call) \
    memset(&Seen, 0, sizeof(Seen)); \
    ok_status(Call, Ok); \
    CheckRecords(__LINE__, &Seen)

    ENUMERATE(GdipEnumerateMetafileDestPoint(Graphics, Metafile, &Point, CountRecord, &Seen, NULL));
    ENUMERATE(GdipEnumerateMetafileDestPointI(Graphics, Metafile, &PointI, CountRecord, &Seen, NULL));
    ENUMERATE(GdipEnumerateMetafileDestRect(Graphics, Metafile, &Rect, CountRecord, &Seen, NULL));
    ENUMERATE(GdipEnumerateMetafileDestRectI(Graphics, Metafile, &RectI, CountRecord, &Seen, NULL));
    ENUMERATE(GdipEnumerateMetafileSrcRectDestRect(Graphics, Metafile, &Rect, &Rect, UnitPixel, CountRecord, &Seen, NULL));
    ok_status(GdipEnumerateMetafileDestPoint(NULL, Metafile, &Point, CountRecord, &Seen, NULL), InvalidParameter);
    ok_status(GdipEnumerateMetafileDestPointI(NULL, Metafile, &PointI, CountRecord, &Seen, NULL), InvalidParameter);
    ok_status(GdipEnumerateMetafileDestRect(Graphics, NULL, &Rect, CountRecord, &Seen, NULL), InvalidParameter);
    ok_status(GdipEnumerateMetafileDestRectI(Graphics, NULL, &RectI, CountRecord, &Seen, NULL), InvalidParameter);
    ok_status(GdipEnumerateMetafileSrcRectDestRect(Graphics, NULL, &Rect, &Rect, UnitPixel, CountRecord, &Seen, NULL), InvalidParameter);
}

static void TestFile(void)
{
    static const GpRectF Rect = { 0, 0, 100, 100 };
    static const GpRect RectI = { 0, 0, 100, 100 };
    GpMetafile *Metafile = NULL;
    MetafileHeader Header;

    ok_status(GdipRecordMetafileFileName(FILE_NAME, Dc, EmfTypeEmfPlusOnly, &Rect, MetafileFrameUnitPixel, NULL, &Metafile), Ok);
    FinishRecording(__LINE__, Metafile);
    GdipDisposeImage((GpImage *)Metafile);
    DeleteFileW(FILE_NAME);
    Metafile = NULL;
    ok_status(GdipRecordMetafileFileNameI(FILE_NAME, Dc, EmfTypeEmfPlusOnly, &RectI, MetafileFrameUnitPixel, NULL, &Metafile), Ok);
    FinishRecording(__LINE__, Metafile);
    GdipDisposeImage((GpImage *)Metafile);
    Metafile = NULL;

    memset(&Header, 0, sizeof(Header));
    ok_status(GdipGetMetafileHeaderFromFile(FILE_NAME, &Header), Ok);
    ok_int(Header.Type, MetafileTypeEmfPlusOnly);
    ok_int(Header.Width, 100);
    ok_status(GdipCreateMetafileFromFile(FILE_NAME, &Metafile), Ok);
    if (Metafile) TestEnumerate(Metafile);
    GdipDisposeImage((GpImage *)Metafile);
    DeleteFileW(FILE_NAME);
    ok(GdipCreateMetafileFromFile(FILE_NAME, &Metafile) != Ok, "a missing file was loaded\n");
    ok(GdipGetMetafileHeaderFromFile(FILE_NAME, &Header) != Ok, "a missing file has a header\n");
    ok_status(GdipRecordMetafileFileName(FILE_NAME, NULL, EmfTypeEmfPlusOnly, &Rect, MetafileFrameUnitPixel, NULL, &Metafile), InvalidParameter);
    ok_status(GdipRecordMetafileFileNameI(FILE_NAME, NULL, EmfTypeEmfPlusOnly, &RectI, MetafileFrameUnitPixel, NULL, &Metafile), InvalidParameter);
}

static void TestStream(void)
{
    static const GpRectF Rect = { 0, 0, 100, 100 };
    static const GpRect RectI = { 0, 0, 100, 100 };
    static const LARGE_INTEGER Zero;
    GpMetafile *Metafile = NULL;
    MetafileHeader Header;
    IStream *Stream = NULL;
    HENHMETAFILE Emf = NULL;
    UINT Size, Index;
    WORD Sum = 0;
    BYTE *Bits;

    CreateStreamOnHGlobal(NULL, TRUE, &Stream);
    ok_status(GdipRecordMetafileStream(Stream, Dc, EmfTypeEmfPlusOnly, &Rect, MetafileFrameUnitPixel, NULL, &Metafile), Ok);
    FinishRecording(__LINE__, Metafile);
    GdipDisposeImage((GpImage *)Metafile);
    IStream_Release(Stream);
    Metafile = NULL;
    CreateStreamOnHGlobal(NULL, TRUE, &Stream);
    ok_status(GdipRecordMetafileStreamI(Stream, Dc, EmfTypeEmfPlusOnly, &RectI, MetafileFrameUnitPixel, NULL, &Metafile), Ok);
    FinishRecording(__LINE__, Metafile);
    GdipDisposeImage((GpImage *)Metafile);
    Metafile = NULL;

    memset(&Header, 0, sizeof(Header));
    IStream_Seek(Stream, Zero, STREAM_SEEK_SET, NULL);
    ok_status(GdipGetMetafileHeaderFromStream(Stream, &Header), Ok);
    ok_int(Header.Type, MetafileTypeEmfPlusOnly);
    IStream_Seek(Stream, Zero, STREAM_SEEK_SET, NULL);
    ok_status(GdipCreateMetafileFromStream(Stream, &Metafile), Ok);
    if (Metafile) TestEnumerate(Metafile);
    GdipDisposeImage((GpImage *)Metafile);
    IStream_Release(Stream);
    ok_status(GdipCreateMetafileFromStream(NULL, &Metafile), InvalidParameter);
    ok_status(GdipGetMetafileHeaderFromStream(NULL, &Header), InvalidParameter);
    ok_status(GdipRecordMetafileStream(NULL, Dc, EmfTypeEmfPlusOnly, &Rect, MetafileFrameUnitPixel, NULL, &Metafile), InvalidParameter);
    ok_status(GdipRecordMetafileStreamI(NULL, Dc, EmfTypeEmfPlusOnly, &RectI, MetafileFrameUnitPixel, NULL, &Metafile), InvalidParameter);

    ok_status(GdipRecordMetafileI(Dc, EmfTypeEmfPlusOnly, &RectI, MetafileFrameUnitPixel, NULL, &Metafile), Ok);
    FinishRecording(__LINE__, Metafile);
    GdipDisposeImage((GpImage *)Metafile);
    ok_status(GdipRecordMetafileI(NULL, EmfTypeEmfPlusOnly, &RectI, MetafileFrameUnitPixel, NULL, &Metafile), InvalidParameter);
    ok_status(GdipComment(NULL, 4, (const BYTE *)"note"), InvalidParameter);

    Metafile = NULL;
    GdipRecordMetafileI(Dc, EmfTypeEmfOnly, &RectI, MetafileFrameUnitPixel, NULL, &Metafile);
    {
        GpGraphics *Recorder = NULL;
        GdipGetImageGraphicsContext((GpImage *)Metafile, &Recorder);
        GdipDeleteGraphics(Recorder);
    }
    GdipGetHemfFromMetafile(Metafile, &Emf);
    GdipDisposeImage((GpImage *)Metafile);
    ok(Emf != NULL, "no enhanced metafile\n");
    Size = GdipEmfToWmfBits(Emf, 0, NULL, MM_ANISOTROPIC, EmfToWmfBitsFlagsDefault);
    ok(Size >= sizeof(METAHEADER), "%u bytes\n", Size);
    Bits = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Size + sizeof(METAHEADER));
    ok_int(GdipEmfToWmfBits(Emf, Size, Bits, MM_ANISOTROPIC, EmfToWmfBitsFlagsDefault), Size);
    ok_int(((METAHEADER *)Bits)->mtHeaderSize, sizeof(METAHEADER) / sizeof(WORD));
    ok_int(((METAHEADER *)Bits)->mtVersion, 0x300);
    ok_int(((METAHEADER *)Bits)->mtSize, Size / sizeof(WORD));
    HeapFree(GetProcessHeap(), 0, Bits);

    /* The embedded enhanced metafile makes it larger, the placeable header adds 22 bytes with the XOR of its words */
    ok(GdipEmfToWmfBits(Emf, 0, NULL, MM_ANISOTROPIC, EmfToWmfBitsFlagsEmbedEmf) > Size, "nothing embedded\n");
    ok_int(GdipEmfToWmfBits(Emf, 0, NULL, MM_ANISOTROPIC, EmfToWmfBitsFlagsIncludePlaceable), Size + sizeof(WmfPlaceableFileHeader));
    Size += sizeof(WmfPlaceableFileHeader);
    Bits = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Size);
    ok_int(GdipEmfToWmfBits(Emf, Size, Bits, MM_ANISOTROPIC, EmfToWmfBitsFlagsIncludePlaceable), Size);
    ok_hex(((WmfPlaceableFileHeader *)Bits)->Key, 0x9ac6cdd7);
    for (Index = 0; Index < 11; Index++) Sum ^= ((WORD *)Bits)[Index];
    ok_hex(Sum, 0);
    ok_int(((METAHEADER *)(Bits + sizeof(WmfPlaceableFileHeader)))->mtVersion, 0x300);
    HeapFree(GetProcessHeap(), 0, Bits);
    ok_int(GdipEmfToWmfBits(NULL, 0, NULL, MM_ANISOTROPIC, EmfToWmfBitsFlagsDefault), 0);
    DeleteEnhMetaFile(Emf);
}

START_TEST(FlatMetafile)
{
    struct GdiplusStartupInput Input = { 1 };
    ULONG_PTR Token;

    ok_status(GdiplusStartup(&Token, &Input, NULL), Ok);
    Dc = CreateCompatibleDC(NULL);
    GdipCreateBitmapFromScan0(100, 100, 0, PixelFormat32bppARGB, NULL, &Target);
    GdipGetImageGraphicsContext((GpImage *)Target, &Graphics);
    TestFile();
    TestStream();
    GdipDeleteGraphics(Graphics);
    GdipDisposeImage((GpImage *)Target);
    DeleteDC(Dc);
    GdiplusShutdown(Token);
}
