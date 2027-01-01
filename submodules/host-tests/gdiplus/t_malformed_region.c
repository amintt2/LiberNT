/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Point counts and nesting in region data are checked against its size
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

/* The target build replaces them with macros, which the C library of the host cannot declare */
#undef fmin
#undef fmax
#undef fminf
#undef fmaxf
#define WIN32_LEAN_AND_MEAN
#define WINE_NO_TRACE_MSGS
#include "dll/win32/gdiplus/region.c"
#include <hostcheck.h>

static unsigned int Paths;

int ros_dbg_log(enum __wine_debug_class Class, struct __wine_debug_channel *Channel, const char *File,
    const char *Function, const int Line, const char *Format, ...)
{
    return 0;
}

GpStatus WINGDIPAPI GdipCreatePath(GpFillMode Fill, GpPath **Path)
{
    *Path = calloc(1, sizeof(**Path));
    Paths++;
    return Ok;
}

GpStatus WINGDIPAPI GdipDeletePath(GpPath *Path)
{
    if (!Path)
        return InvalidParameter;
    free(Path->pathdata.Points);
    free(Path->pathdata.Types);
    free(Path);
    Paths--;
    return Ok;
}

/* An allocation of this size succeeds without its memory where the system overcommits */
BOOL lengthen_path(GpPath *Path, INT Length)
{
    HOST_CHECK(Length >= 0 && Length < 0x10000);
    Path->pathdata.Points = calloc(Length, sizeof(GpPointF));
    Path->pathdata.Types = calloc(Length, 1);
    return Path->pathdata.Points && Path->pathdata.Types;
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

/* The data ends where its allocation ends */
static GpStatus Create(const DWORD *Data, UINT Count)
{
    DWORD *Copy = malloc(Count * sizeof(DWORD));
    GpRegion *Region = NULL;
    GpStatus Status;

    memcpy(Copy, Data, Count * sizeof(DWORD));
    Status = GdipCreateRegionRgnData((const BYTE *)Copy, Count * sizeof(DWORD), &Region);
    HOST_CHECK((Region != NULL) == (Status == Ok));
    if (Region)
        GdipDeleteRegion(Region);
    free(Copy);
    HOST_CHECK(Paths == 0);
    return Status;
}

int main(void)
{
    static DWORD Data[0x10000];
    UINT Header = sizeof(struct region_data_header) / sizeof(DWORD), i;
    DWORD *Node = &Data[Header];

    ((struct region_data_header *)Data)->header.magic = VERSION_MAGIC2;

    Node[0] = CombineModeUnion;
    Node[1] = RegionDataEmptyRect;
    Node[2] = RegionDataInfiniteRect;
    HOST_CHECK(Create(Data, Header + 3) == Ok);
    HOST_CHECK(Create(Data, Header + 2) == InvalidParameter);
    HOST_CHECK(Create(Data, Header + 1) == InvalidParameter);
    HOST_CHECK(Create(Data, Header) == InvalidParameter);

    /* size, magic, count, flags, point, type */
    Node[2] = RegionDataPath;
    Node[4] = VERSION_MAGIC2;
    Node[5] = 1;
    HOST_CHECK(Create(Data, Header + 10) == Ok);
    HOST_CHECK(Create(Data, Header + 9) == InvalidParameter);
    Node[5] = 0x20000001;
    HOST_CHECK(Create(Data, Header + 10) == InvalidParameter);
    Node[5] = 0x80000000;
    HOST_CHECK(Create(Data, Header + 10) == InvalidParameter);

    for (i = 0; i < ARRAY_SIZE(Data) - Header; i++)
        Node[i] = CombineModeUnion;
    HOST_CHECK(Create(Data, ARRAY_SIZE(Data)) == InvalidParameter);
    return HOST_CHECK_DONE();
}
