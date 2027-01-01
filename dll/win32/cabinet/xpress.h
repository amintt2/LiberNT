/*
 * PROJECT:     LiberNT Cabinet library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Xpress compression, as described in [MS-XCA]
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define XPRESS_BLOCK 65536

typedef struct _XPRESS_WORK
{
    DWORD Head[32768];
    DWORD Previous[65536];
    DWORD Tokens[XPRESS_BLOCK];
    WORD Table[32768];
} XPRESS_WORK;

/* The size functions give the space that is always enough, the others return FALSE when the output does not fit */
SIZE_T XpressBound(SIZE_T Size);
SIZE_T XpressHuffBound(SIZE_T Size);
BOOL XpressCompress(XPRESS_WORK *Work, DWORD Level, const BYTE *In, SIZE_T InSize, BYTE *Out, SIZE_T OutSize, SIZE_T *Written);
BOOL XpressHuffCompress(XPRESS_WORK *Work, DWORD Level, const BYTE *In, SIZE_T InSize, BYTE *Out, SIZE_T OutSize, SIZE_T *Written);

/* OutSize is the exact size of the original data */
BOOL XpressDecompress(const BYTE *In, SIZE_T InSize, BYTE *Out, SIZE_T OutSize);
BOOL XpressHuffDecompress(XPRESS_WORK *Work, const BYTE *In, SIZE_T InSize, BYTE *Out, SIZE_T OutSize);
