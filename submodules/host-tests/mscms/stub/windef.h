/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The Windows declarations that the color transforms need
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define __LIBERNT__
#define WINAPI
#define CALLBACK
#define CONST const
#define TRUE 1
#define FALSE 0
#define DUMMYSTRUCTNAME
#define FIELD_OFFSET(type, field) offsetof(type, field)
#define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))
#define min(a, b) ((a) < (b) ? (a) : (b))
#define WINELIB_NAME_AW(name) name##W

typedef int BOOL, *PBOOL, *LPBOOL, INT;
typedef int32_t LONG, HRESULT;
typedef uint32_t DWORD, *PDWORD, *LPDWORD, ULONG, UINT, UINT32, COLORREF, *LPCOLORREF;
typedef uint64_t ULONGLONG;
typedef uint16_t WORD, WCHAR, *PWSTR, *LPWSTR;
typedef const uint16_t *PCWSTR, *LPCWSTR;
typedef uint8_t BYTE, *PBYTE, *LPBYTE;
typedef char *PSTR, *LPSTR;
typedef const char *PCSTR, *LPCSTR;
typedef void VOID, *PVOID, *LPVOID, *HANDLE, *HWND, *HKEY, *DLGPROC;
typedef intptr_t LPARAM;
typedef uintptr_t ULONG_PTR;
typedef size_t SIZE_T;

typedef struct { DWORD LowPart; LONG HighPart; } LUID;
typedef struct { BYTE rgbtBlue, rgbtGreen, rgbtRed; } RGBTRIPLE;
typedef struct { LONG ciexyzX, ciexyzY, ciexyzZ; } CIEXYZ;
typedef struct { CIEXYZ ciexyzRed, ciexyzGreen, ciexyzBlue; } CIEXYZTRIPLE;

#define MAX_PATH 260
#define CP_ACP 0
#define GPTR 0x40
#define OPEN_EXISTING 3
#define FILE_SHARE_READ 1

typedef struct
{
    DWORD lcsSignature, lcsVersion, lcsSize;
    LONG lcsCSType, lcsIntent;
    CIEXYZTRIPLE lcsEndpoints;
    DWORD lcsGammaRed, lcsGammaGreen, lcsGammaBlue;
    char lcsFilename[MAX_PATH];
} LOGCOLORSPACEA, *LPLOGCOLORSPACEA;

typedef struct
{
    DWORD lcsSignature, lcsVersion, lcsSize;
    LONG lcsCSType, lcsIntent;
    CIEXYZTRIPLE lcsEndpoints;
    DWORD lcsGammaRed, lcsGammaGreen, lcsGammaBlue;
    WCHAR lcsFilename[MAX_PATH];
} LOGCOLORSPACEW, *LPLOGCOLORSPACEW;

#define LCS_CALIBRATED_RGB 0
#define LCS_sRGB 0x73524742
#define LCS_WINDOWS_COLOR_SPACE 0x57696e20
#define LCS_GM_BUSINESS 1
#define LCS_GM_GRAPHICS 2
#define LCS_GM_IMAGES 4
#define LCS_GM_ABS_COLORIMETRIC 8

#define ERROR_SUCCESS 0
#define ERROR_ACCESS_DENIED 5
#define ERROR_NOT_ENOUGH_MEMORY 8
#define ERROR_INVALID_PARAMETER 87
#define ERROR_INSUFFICIENT_BUFFER 122
#define ERROR_NOT_FOUND 1168
#define ERROR_CANCELLED 1223
#define ERROR_TRANSFORM_NOT_SUPPORTED 2004
#define ERROR_INVALID_PROFILE 2011
#define ERROR_TAG_NOT_FOUND 2012
#define ERROR_DUPLICATE_TAG 2014
#define ERROR_PROFILE_NOT_FOUND 2016
#define ERROR_INVALID_COLORSPACE 2017
#define ERROR_INVALID_TRANSFORM 2020
#define ERROR_COLORSPACE_MISMATCH 2021
#define ERROR_INVALID_COLORINDEX 2022

extern DWORD last_error;

static inline void SetLastError( DWORD error )
{
    last_error = error;
}

static inline void *GlobalAlloc( UINT flags, SIZE_T size )
{
    (void)flags;
    return calloc( 1, size );
}

static inline void *GlobalFree( void *block )
{
    free( block );
    return NULL;
}

static inline int MultiByteToWideChar( UINT page, DWORD flags, const char *text, int length, WCHAR *out, int room )
{
    int i;

    (void)page, (void)flags, (void)length;
    for (i = 0; i < room; i++)
        if (!(out[i] = (BYTE)text[i])) return i + 1;
    return 0;
}

static inline ULONG RtlUlongByteSwap( ULONG value )
{
    return __builtin_bswap32( value );
}
