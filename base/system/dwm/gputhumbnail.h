/*
 * PROJECT:     LiberNT Desktop Window Manager
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Placement of a thumbnail in its destination window
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

typedef struct _DWM_GPU_THUMBNAIL
{
    LONGLONG Left, Top, Right, Bottom;                  /* the whole source window, scaled, in canvas px */
    LONGLONG ClipLeft, ClipTop, ClipRight, ClipBottom;  /* the part of it that is shown */
} DWM_GPU_THUMBNAIL;

static inline LONGLONG
DwmGpuThumbnailEdge(LONGLONG Edge, LONGLONG Source, LONGLONG SourceSize, LONGLONG Destination, LONGLONG DestinationSize)
{
    const LONGLONG Scaled = (Edge - Source) * DestinationSize * 2 + SourceSize;
    LONGLONG Result = Scaled / (SourceSize * 2);

    if (Scaled < 0 && Scaled % (SourceSize * 2) != 0)
        --Result;
    return Destination + Result;
}

static inline LONGLONG
DwmGpuThumbnailFit(LONGLONG Size, LONGLONG Source, LONGLONG SourceSize)
{
    return max((Size * Source * 2 + SourceSize) / (SourceSize * 2), 1);
}

static inline BOOL
DwmGpuPlaceThumbnail(const DWM_THUMBNAIL *Thumbnail, const DWM_WIN *Source, const DWM_WIN *Destination,
                     LONG OriginX, LONG OriginY, DWM_GPU_THUMBNAIL *Place)
{
    LONGLONG Left, Top, Width, Height, SourceLeft, SourceTop, SourceRight, SourceBottom;
    const LONGLONG WindowX = (LONGLONG)Destination->x - OriginX, WindowY = (LONGLONG)Destination->y - OriginY;
    LONGLONG AreaLeft, AreaTop, AreaRight, AreaBottom;

    if (Source->cx <= 0 || Source->cy <= 0)
        return FALSE;
    if (Thumbnail->Flags & DWM_THUMBNAIL_CLIENT_ONLY)
    {
        AreaLeft = Source->ClientX;
        AreaTop = Source->ClientY;
        AreaRight = AreaLeft + Source->ClientWidth;
        AreaBottom = AreaTop + Source->ClientHeight;
    }
    else
    {
        AreaLeft = Source->ResizeBorderLeft;
        AreaTop = Source->ResizeBorderTop;
        AreaRight = (LONGLONG)Source->cx - Source->ResizeBorderRight;
        AreaBottom = (LONGLONG)Source->cy - Source->ResizeBorderBottom;
    }
    SourceLeft = AreaLeft;
    SourceTop = AreaTop;
    SourceRight = AreaRight;
    SourceBottom = AreaBottom;
    if (Thumbnail->Flags & DWM_THUMBNAIL_HAS_SOURCE)
    {
        SourceLeft = AreaLeft + Thumbnail->SourceRect.left;
        SourceTop = AreaTop + Thumbnail->SourceRect.top;
        SourceRight = AreaLeft + Thumbnail->SourceRect.right;
        SourceBottom = AreaTop + Thumbnail->SourceRect.bottom;
    }
    if (SourceRight <= SourceLeft || SourceBottom <= SourceTop)
        return FALSE;

    Left = WindowX + Destination->ClientX;
    Top = WindowY + Destination->ClientY;
    Width = SourceRight - SourceLeft;
    Height = SourceBottom - SourceTop;
    if (Thumbnail->Flags & DWM_THUMBNAIL_HAS_DESTINATION)
    {
        Left += Thumbnail->DestinationRect.left;
        Top += Thumbnail->DestinationRect.top;
        Width = (LONGLONG)Thumbnail->DestinationRect.right - Thumbnail->DestinationRect.left;
        Height = (LONGLONG)Thumbnail->DestinationRect.bottom - Thumbnail->DestinationRect.top;
    }
    /* Larger sizes would overflow the scaled edges */
    if (Width <= 0 || Height <= 0 || Width > MAXSHORT || Height > MAXSHORT)
        return FALSE;
    /* One scale for both directions.
       FIXME: that Windows 11 centers the picture in the rest of the rectangle was not compared */
    if (Width * (SourceBottom - SourceTop) > Height * (SourceRight - SourceLeft))
    {
        const LONGLONG Fit = DwmGpuThumbnailFit(Height, SourceRight - SourceLeft, SourceBottom - SourceTop);

        Left += (Width - Fit) / 2;
        Width = Fit;
    }
    else
    {
        const LONGLONG Fit = DwmGpuThumbnailFit(Width, SourceBottom - SourceTop, SourceRight - SourceLeft);

        Top += (Height - Fit) / 2;
        Height = Fit;
    }

#define EDGE_X(Edge) DwmGpuThumbnailEdge(Edge, SourceLeft, SourceRight - SourceLeft, Left, Width)
#define EDGE_Y(Edge) DwmGpuThumbnailEdge(Edge, SourceTop, SourceBottom - SourceTop, Top, Height)
    Place->Left = EDGE_X(0);
    Place->Top = EDGE_Y(0);
    Place->Right = EDGE_X(Source->cx);
    Place->Bottom = EDGE_Y(Source->cy);
    Place->ClipLeft = max(max(Left, EDGE_X(AreaLeft)), WindowX);
    Place->ClipTop = max(max(Top, EDGE_Y(AreaTop)), WindowY);
    Place->ClipRight = min(min(Left + Width, EDGE_X(AreaRight)), WindowX + Destination->cx);
    Place->ClipBottom = min(min(Top + Height, EDGE_Y(AreaBottom)), WindowY + Destination->cy);
#undef EDGE_X
#undef EDGE_Y
    return Place->ClipRight > Place->ClipLeft && Place->ClipBottom > Place->ClipTop;
}
