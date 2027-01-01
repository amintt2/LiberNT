/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Sizes in metafile headers and image properties are checked, and properties keep their value when saved
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

/* The target build replaces them with macros, which the C library of the host cannot declare */
#undef fmin
#undef fmax
#undef fminf
#undef fmaxf
#define WIN32_LEAN_AND_MEAN
#define WINE_NO_TRACE_MSGS
#include "dll/win32/gdiplus/image.c"
#include <hostcheck.h>

int ros_dbg_log(enum __wine_debug_class Class, struct __wine_debug_channel *Channel, const char *File,
    const char *Function, const int Line, const char *Format, ...)
{
    return 0;
}

HRESULT WINAPI PropVariantClear(PROPVARIANT *Value)
{
    memset(Value, 0, sizeof(*Value));
    return S_OK;
}

LPVOID WINAPI CoTaskMemAlloc(SIZE_T Size) { return malloc(Size); }
void WINAPI CoTaskMemFree(LPVOID Data) { free(Data); }

/* A stream over a file image */
static struct { const BYTE *Data; ULONG Size, Position; } File;
static UINT Loaded;

static HRESULT WINAPI StreamRead(IStream *Stream, void *Data, ULONG Size, ULONG *Read)
{
    *Read = min(Size, File.Size - File.Position);
    memcpy(Data, File.Data + File.Position, *Read);
    File.Position += *Read;
    return *Read == Size ? S_OK : S_FALSE;
}

static HRESULT WINAPI StreamSeek(IStream *Stream, LARGE_INTEGER Move, DWORD Origin, ULARGE_INTEGER *Position)
{
    File.Position = Move.QuadPart;
    return S_OK;
}

static IStreamVtbl StreamVtbl = { .Read = StreamRead, .Seek = StreamSeek };
static IStream Stream = { &StreamVtbl };

HMETAFILE WINAPI SetMetaFileBitsEx(UINT Size, const BYTE *Data)
{
    HOST_CHECK(Size >= sizeof(METAHEADER) && ((const METAHEADER *)Data)->mtSize * 2 == Size);
    Loaded++;
    return NULL;
}

HENHMETAFILE WINAPI SetEnhMetaFileBits(UINT Size, const BYTE *Data)
{
    HOST_CHECK(Size >= sizeof(ENHMETAHEADER) && ((const ENHMETAHEADER *)Data)->nBytes == Size);
    Loaded++;
    return NULL;
}

static void TestMetafileHeaders(void)
{
    static const DWORD Sizes[] = { 0, 1, 8, 0x7fffffff, 0x80000000, 0x80000001, 0x80000009, 0xffffffff };
    BYTE Data[256] = { 0 };
    METAHEADER *Wmf = (METAHEADER *)Data;
    ENHMETAHEADER *Emf = (ENHMETAHEADER *)Data;
    GpMetafile *Metafile;
    UINT i;

    File.Data = Data;
    File.Size = sizeof(Data);

    Wmf->mtSize = sizeof(Data) / 2;
    File.Position = 0;
    HOST_CHECK(load_wmf(&Stream, &Metafile) == GenericError && Loaded == 1);
    for (i = 0; i < ARRAY_SIZE(Sizes); i++)
    {
        Wmf->mtSize = Sizes[i];
        File.Position = 0;
        HOST_CHECK(load_wmf(&Stream, &Metafile) != Ok && Loaded == 1);
    }

    memset(Data, 0, sizeof(Data));
    Emf->dSignature = ENHMETA_SIGNATURE;
    Emf->nBytes = sizeof(Data);
    File.Position = 0;
    HOST_CHECK(load_emf(&Stream, &Metafile) == GenericError && Loaded == 2);
    for (i = 0; i < ARRAY_SIZE(Sizes); i++)
    {
        if (Sizes[i] == 0x7fffffff)
            continue;
        Emf->nBytes = i < 3 ? Sizes[i] : sizeof(*Emf) - 1;
        File.Position = 0;
        HOST_CHECK(load_emf(&Stream, &Metafile) != Ok && Loaded == 2);
    }
}

/* A metadata reader over an array of values */
static struct { PROPVARIANT Id, Value; } Items[8];
static UINT ItemCount, NextItem;

static HRESULT WINAPI EnumNext(IWICEnumMetadataItem *Enum, ULONG Count, PROPVARIANT *Schema, PROPVARIANT *Id,
    PROPVARIANT *Value, ULONG *Returned)
{
    if (NextItem == ItemCount)
        return S_FALSE;
    *Id = Items[NextItem].Id;
    if (Value)
        *Value = Items[NextItem].Value;
    NextItem++;
    return S_OK;
}

static HRESULT WINAPI EnumReset(IWICEnumMetadataItem *Enum)
{
    NextItem = 0;
    return S_OK;
}

static ULONG WINAPI EnumRelease(IWICEnumMetadataItem *Enum) { return 1; }
static IWICEnumMetadataItemVtbl EnumVtbl = { .Next = EnumNext, .Reset = EnumReset, .Release = EnumRelease };
static IWICEnumMetadataItem Enumerator = { &EnumVtbl };

static HRESULT WINAPI ReaderGetCount(IWICMetadataReader *Reader, UINT *Count)
{
    *Count = ItemCount;
    return S_OK;
}

static HRESULT WINAPI ReaderGetEnumerator(IWICMetadataReader *Reader, IWICEnumMetadataItem **Enum)
{
    *Enum = &Enumerator;
    return S_OK;
}

static IWICMetadataReaderVtbl ReaderVtbl = { .GetCount = ReaderGetCount, .GetEnumerator = ReaderGetEnumerator };
static IWICMetadataReader Reader = { &ReaderVtbl };

static void AddItem(USHORT Id, const PROPVARIANT *Value)
{
    Items[ItemCount].Id.vt = VT_UI2;
    Items[ItemCount].Id.uiVal = Id;
    Items[ItemCount++].Value = *Value;
}

static void TestProperties(void)
{
    static USHORT Shorts[3] = { 1, 2, 3 };
    GpBitmap Bitmap = { .image.type = ImageTypeBitmap, .metadata_reader = &Reader };
    PROPVARIANT Value = { 0 };
    PropertyItem *Buffer, Item = { 0 };
    UINT Size, Count;

    /* Entries without a value need their place in the array too */
    AddItem(1, &Value);
    AddItem(2, &Value);
    Value.vt = VT_VECTOR | VT_UI2;
    Value.caui.cElems = 3;
    Value.caui.pElems = Shorts;
    AddItem(3, &Value);
    Value.vt = VT_VECTOR | VT_LPSTR;
    AddItem(4, &Value);
    Value.vt = VT_VECTOR | VT_UI8;
    Value.cauh.cElems = 0x20000001;
    AddItem(5, &Value);
    Value.vt = VT_BLOB;
    Value.blob.cbSize = 0xffffffff;
    AddItem(6, &Value);
    Value.vt = VT_UI4;
    AddItem(7, &Value);
    Items[6].Id.vt = VT_LPSTR;

    HOST_CHECK(GdipGetPropertySize(&Bitmap.image, &Size, &Count) == Ok);
    HOST_CHECK(Count == 7 && Size == 7 * sizeof(PropertyItem) + sizeof(Shorts) + sizeof(ULONG));
    Buffer = malloc(Size);
    memset(Buffer, 0xcc, Size);
    HOST_CHECK(GdipGetAllPropertyItems(&Bitmap.image, Size, Count, Buffer) == Ok);
    HOST_CHECK(Buffer[0].id == 1 && !Buffer[0].length && Buffer[3].id == 4 && !Buffer[3].length && !Buffer[6].id && !Buffer[6].length);
    HOST_CHECK(Buffer[2].id == 3 && Buffer[2].length == sizeof(Shorts) && !memcmp(Buffer[2].value, Shorts, sizeof(Shorts)));
    HOST_CHECK(!Buffer[4].length && !Buffer[5].length);
    free(Buffer);

    /* Two values of 1 GB are over the limit */
    ItemCount = 0;
    Value.vt = VT_BLOB;
    Value.blob.cbSize = MAX_PROPERTY_SIZE - 64;
    AddItem(1, &Value);
    AddItem(2, &Value);
    HOST_CHECK(GdipGetPropertySize(&Bitmap.image, &Size, &Count) == OutOfMemory);

    ItemCount = 0;
    Item.id = 9;
    Item.type = PropertyTagTypeByte;
    Item.length = 0xffffffff;
    Item.value = &Item;
    HOST_CHECK(GdipSetPropertyItem(&Bitmap.image, &Item) == OutOfMemory && !Bitmap.prop_count);
    free(Bitmap.prop_item);
}

static void TestSavedValues(void)
{
    static const struct { USHORT Type; UINT Width; } Types[] =
    {
        { PropertyTagTypeByte, 1 }, { PropertyTagTypeShort, 2 }, { PropertyTagTypeLong, 4 }, { PropertyTagTypeRational, 8 },
        { PropertyTagTypeSByte, 1 }, { PropertyTagTypeUndefined, 1 }, { PropertyTagTypeSShort, 2 }, { PropertyTagTypeSLONG, 4 },
        { PropertyTagTypeSRational, 8 }, { PropertyTagTypeFloat, 4 }, { PropertyTagTypeDouble, 8 },
    };
    ULONGLONG Data[2] = { 0x1122334455667788, 0x99aabbccddeeff00 };
    PropertyItem Item = { 0x010e, 5, PropertyTagTypeASCII, "title" }, *Read;
    PROPVARIANT Value;
    UINT i, Count;

    HOST_CHECK(item_to_propvariant(&Item, &Value) == S_OK && Value.vt == VT_LPSTR && !strcmp(Value.pszVal, "title"));
    free(Value.pszVal);

    Item.value = Data;
    for (i = 0; i < ARRAY_SIZE(Types); i++)
        for (Count = 1; Count <= 2; Count++)
        {
            Item.type = Types[i].Type;
            Item.length = Types[i].Width * Count;
            HOST_CHECK(item_to_propvariant(&Item, &Value) == S_OK);
            Read = create_prop(Item.id, &Value);
            HOST_CHECK(Read && Read->type == Item.type && Read->length == Item.length && !memcmp(Read->value, Data, Item.length));
            free(Read);
            if (Types[i].Width == 1)
                continue;
            Item.length--;
            HOST_CHECK(item_to_propvariant(&Item, &Value) == E_INVALIDARG);
        }
    for (i = 0; i < 100; i++)
    {
        Item.type = i;
        Item.length = 8;
        if (i == 0 || i > 12)
            HOST_CHECK(item_to_propvariant(&Item, &Value) == E_INVALIDARG);
    }

    HOST_CHECK(get_property_directory(PropertyTagImageDescription) == PROPERTY_IFD);
    HOST_CHECK(get_property_directory(PropertyTagImageTitle) == PROPERTY_IFD);
    HOST_CHECK(get_property_directory(PropertyTagOrientation) == PROPERTY_IFD);
    HOST_CHECK(get_property_directory(PropertyTagExifDTOrig) == PROPERTY_EXIF);
    HOST_CHECK(get_property_directory(PropertyTagExifExposureTime) == PROPERTY_EXIF);
    HOST_CHECK(get_property_directory(PropertyTagExifFocalLength) == PROPERTY_EXIF);
    HOST_CHECK(get_property_directory(PropertyTagGpsLatitude) == PROPERTY_GPS);
    HOST_CHECK(get_property_directory(PropertyTagGpsVer) == PROPERTY_GPS);
    HOST_CHECK(get_property_directory(PropertyTagExifIFD) == PROPERTY_NOT_WRITTEN);
    HOST_CHECK(get_property_directory(PropertyTagExifInterop) == PROPERTY_NOT_WRITTEN);
    HOST_CHECK(get_property_directory(PropertyTagStripOffsets) == PROPERTY_NOT_WRITTEN);
    HOST_CHECK(get_property_directory(PropertyTagLuminanceTable) == PROPERTY_NOT_WRITTEN);
    HOST_CHECK(get_property_directory(0x1010e) == PROPERTY_NOT_WRITTEN);
}

int main(void)
{
    TestMetafileHeaders();
    TestProperties();
    TestSavedValues();
    return HOST_CHECK_DONE();
}
