/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the placement of thumbnails in the desktop compositor
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <libernt/dwmframe.h>
#include "../../../../base/system/dwm/gputhumbnail.h"

static DWM_THUMBNAIL Thumbnail;
static DWM_WIN Source, Destination;
static DWM_GPU_THUMBNAIL Place;

#define ok_place(L, T, R, B) \
    ok(Place.Left == (L) && Place.Top == (T) && Place.Right == (R) && Place.Bottom == (B), \
       "picture %d,%d-%d,%d\n", (int)Place.Left, (int)Place.Top, (int)Place.Right, (int)Place.Bottom)
#define ok_clip(L, T, R, B) \
    ok(Place.ClipLeft == (L) && Place.ClipTop == (T) && Place.ClipRight == (R) && Place.ClipBottom == (B), \
       "clip %d,%d-%d,%d\n", (int)Place.ClipLeft, (int)Place.ClipTop, (int)Place.ClipRight, (int)Place.ClipBottom)

static void Reset(void)
{
    ZeroMemory(&Thumbnail, sizeof(Thumbnail));
    ZeroMemory(&Source, sizeof(Source));
    ZeroMemory(&Destination, sizeof(Destination));
    Source.cx = 200;
    Source.cy = 100;
    Source.ClientX = 10;
    Source.ClientY = 20;
    Source.ClientWidth = 180;
    Source.ClientHeight = 60;
    Destination.x = 1000;
    Destination.y = 500;
    Destination.cx = 400;
    Destination.cy = 300;
    Destination.ClientX = 5;
    Destination.ClientY = 30;
    Destination.ClientWidth = 390;
    Destination.ClientHeight = 265;
}

START_TEST(ThumbnailPlace)
{
    Reset();
    ok_int(DwmGpuPlaceThumbnail(&Thumbnail, &Source, &Destination, 0, 0, &Place), TRUE);
    ok_place(1005, 530, 1205, 630);
    ok_clip(1005, 530, 1205, 630);

    /* Half size, on a canvas that starts left of and above the primary display */
    Thumbnail.Flags = DWM_THUMBNAIL_HAS_DESTINATION;
    SetRect((RECT *)&Thumbnail.DestinationRect, 10, 10, 110, 60);
    ok_int(DwmGpuPlaceThumbnail(&Thumbnail, &Source, &Destination, -100, -50, &Place), TRUE);
    ok_place(1115, 590, 1215, 640);
    ok_clip(1115, 590, 1215, 640);

    /* The client area alone fills the destination, the frame around it lies outside the clip */
    Thumbnail.Flags |= DWM_THUMBNAIL_CLIENT_ONLY;
    SetRect((RECT *)&Thumbnail.DestinationRect, 0, 0, 90, 30);
    ok_int(DwmGpuPlaceThumbnail(&Thumbnail, &Source, &Destination, 0, 0, &Place), TRUE);
    ok_place(1000, 520, 1100, 570);
    ok_clip(1005, 530, 1095, 560);

    /* A source rectangle counts from the client area */
    Thumbnail.Flags |= DWM_THUMBNAIL_HAS_SOURCE;
    SetRect((RECT *)&Thumbnail.SourceRect, 90, 0, 180, 60);
    SetRect((RECT *)&Thumbnail.DestinationRect, 0, 0, 90, 60);
    ok_int(DwmGpuPlaceThumbnail(&Thumbnail, &Source, &Destination, 0, 0, &Place), TRUE);
    ok_place(905, 510, 1105, 610);
    ok_clip(1005, 530, 1095, 590);

    /* What a source rectangle has outside the source stays empty */
    SetRect((RECT *)&Thumbnail.SourceRect, -90, 0, 90, 60);
    SetRect((RECT *)&Thumbnail.DestinationRect, 0, 0, 180, 60);
    ok_int(DwmGpuPlaceThumbnail(&Thumbnail, &Source, &Destination, 0, 0, &Place), TRUE);
    ok_clip(1095, 530, 1185, 590);
    SetRect((RECT *)&Thumbnail.SourceRect, 180, 0, 360, 60);
    ok_int(DwmGpuPlaceThumbnail(&Thumbnail, &Source, &Destination, 0, 0, &Place), FALSE);
    SetRect((RECT *)&Thumbnail.SourceRect, 10, 10, 10, 60);
    ok_int(DwmGpuPlaceThumbnail(&Thumbnail, &Source, &Destination, 0, 0, &Place), FALSE);

    /* The destination window cuts the thumbnail off */
    Reset();
    Thumbnail.Flags = DWM_THUMBNAIL_HAS_DESTINATION;
    SetRect((RECT *)&Thumbnail.DestinationRect, -50, 200, 1950, 1200);
    ok_int(DwmGpuPlaceThumbnail(&Thumbnail, &Source, &Destination, 0, 0, &Place), TRUE);
    ok_place(955, 730, 2955, 1730);
    ok_clip(1000, 730, 1400, 800);
    SetRect((RECT *)&Thumbnail.DestinationRect, 500, 0, 600, 100);
    ok_int(DwmGpuPlaceThumbnail(&Thumbnail, &Source, &Destination, 0, 0, &Place), FALSE);
    SetRect((RECT *)&Thumbnail.DestinationRect, 10, 10, 10, 20);
    ok_int(DwmGpuPlaceThumbnail(&Thumbnail, &Source, &Destination, 0, 0, &Place), FALSE);
    SetRect((RECT *)&Thumbnail.DestinationRect, MINLONG, 0, MAXLONG, 100);
    ok_int(DwmGpuPlaceThumbnail(&Thumbnail, &Source, &Destination, 0, 0, &Place), FALSE);

    /* One scale for both directions, the rest of the rectangle stays empty */
    Reset();
    Thumbnail.Flags = DWM_THUMBNAIL_HAS_DESTINATION;
    SetRect((RECT *)&Thumbnail.DestinationRect, 0, 0, 100, 100);
    ok_int(DwmGpuPlaceThumbnail(&Thumbnail, &Source, &Destination, 0, 0, &Place), TRUE);
    ok_place(1005, 555, 1105, 605);
    ok_clip(1005, 555, 1105, 605);
    SetRect((RECT *)&Thumbnail.DestinationRect, 0, 0, 100, 20);
    ok_int(DwmGpuPlaceThumbnail(&Thumbnail, &Source, &Destination, 0, 0, &Place), TRUE);
    ok_place(1035, 530, 1075, 550);
    ok_clip(1035, 530, 1075, 550);
    Thumbnail.Flags |= DWM_THUMBNAIL_HAS_SOURCE;
    SetRect((RECT *)&Thumbnail.SourceRect, 0, 0, 100, 100);
    SetRect((RECT *)&Thumbnail.DestinationRect, 0, 0, 200, 50);
    ok_int(DwmGpuPlaceThumbnail(&Thumbnail, &Source, &Destination, 0, 0, &Place), TRUE);
    ok_place(1080, 530, 1180, 580);
    ok_clip(1080, 530, 1130, 580);
    SetRect((RECT *)&Thumbnail.SourceRect, 0, 0, 200, 1);
    SetRect((RECT *)&Thumbnail.DestinationRect, 0, 0, 50, 51);
    ok_int(DwmGpuPlaceThumbnail(&Thumbnail, &Source, &Destination, 0, 0, &Place), TRUE);
    ok_clip(1005, 555, 1055, 556);

    /* The invisible resize borders are no part of the picture */
    Reset();
    Source.ResizeBorderLeft = Source.ResizeBorderRight = Source.ResizeBorderBottom = 7;
    ok_int(DwmGpuPlaceThumbnail(&Thumbnail, &Source, &Destination, 0, 0, &Place), TRUE);
    ok_place(998, 530, 1198, 630);
    ok_clip(1005, 530, 1191, 623);
}
