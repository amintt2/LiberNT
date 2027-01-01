/*
 * PROJECT:     LiberNT win32k
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Color adjustment of halftone stretching
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

typedef struct _COLOR_ADJUSTER
{
    BYTE Levels[3][256]; /* red, green, blue */
    LONG Colorfulness;
    LONG RedGreenTint;
    BOOL Negative;
} COLOR_ADJUSTER, *PCOLOR_ADJUSTER;

BOOL
DIB_IsColorAdjusted(
    _In_ const COLORADJUSTMENT *pca);

VOID
DIB_InitColorAdjuster(
    _Out_ PCOLOR_ADJUSTER Adjuster,
    _In_ const COLORADJUSTMENT *pca);

/* The pixels are 0x00RRGGBB */
VOID
DIB_AdjustColors(
    _In_ const COLOR_ADJUSTER *Adjuster,
    _Inout_updates_(Count) PULONG Pixels,
    _In_ ULONG Count);
