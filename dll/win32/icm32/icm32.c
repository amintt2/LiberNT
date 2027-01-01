/*
 * PROJECT:     LiberNT color management
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The default color management module, on top of mscms
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>

#include "windef.h"
#include "winbase.h"
#include "wingdi.h"
#include "winuser.h"
#include "icm.h"

#include "resource.h"

/* Transforms of a color management module start at 256; smaller values are errors. */
#define FIRST_TRANSFORM 256
#define MODULE_VERSION 0x00050000

static HCMTRANSFORM from_mscms( HTRANSFORM transform )
{
    return transform ? (HCMTRANSFORM)((ULONG_PTR)transform + FIRST_TRANSFORM - 1) : NULL;
}

static HTRANSFORM to_mscms( HCMTRANSFORM transform )
{
    return (ULONG_PTR)transform < FIRST_TRANSFORM ? NULL :
           (HTRANSFORM)((ULONG_PTR)transform - FIRST_TRANSFORM + 1);
}

static BOOL no_longer_supported( void )
{
    SetLastError( ERROR_NOT_SUPPORTED );
    return FALSE;
}

static HPROFILE open_mapped_profile( LPDEVCHARACTER data )
{
    const BYTE *size = data;
    PROFILE profile = { PROFILE_MEMBUFFER, data, 0 };
    HPROFILE handle;

    profile.cbDataSize = (DWORD)size[0] << 24 | size[1] << 16 | size[2] << 8 | size[3];
    if ((handle = OpenColorProfileW( &profile, PROFILE_READ, 0, OPEN_EXISTING ))) return handle;
    SetLastError( ERROR_INVALID_PROFILE );
    return NULL;
}

static HCMTRANSFORM create_transform( LPLOGCOLORSPACEA spaceA, LPLOGCOLORSPACEW spaceW, LPDEVCHARACTER device,
                                      LPDEVCHARACTER target, DWORD flags )
{
    HPROFILE device_profile, target_profile = NULL;
    HTRANSFORM transform = NULL;

    if ((!spaceA && !spaceW) || !device)
    {
        SetLastError( ERROR_INVALID_PARAMETER );
        return NULL;
    }
    if (!(device_profile = open_mapped_profile( device ))) return NULL;
    if (!target || (target_profile = open_mapped_profile( target )))
        transform = spaceW ? CreateColorTransformW( spaceW, device_profile, target_profile, flags ) :
                    CreateColorTransformA( spaceA, device_profile, target_profile, flags );
    if (target_profile) CloseColorProfile( target_profile );
    CloseColorProfile( device_profile );
    return from_mscms( transform );
}

HCMTRANSFORM WINAPI CMCreateTransform( LPLOGCOLORSPACEA space, LPDEVCHARACTER device, LPDEVCHARACTER target )
{
    return create_transform( space, NULL, device, target, 0 );
}

HCMTRANSFORM WINAPI CMCreateTransformW( LPLOGCOLORSPACEW space, LPDEVCHARACTER device, LPDEVCHARACTER target )
{
    return create_transform( NULL, space, device, target, 0 );
}

HCMTRANSFORM WINAPI CMCreateTransformExt( LPLOGCOLORSPACEA space, LPDEVCHARACTER device, LPDEVCHARACTER target,
                                          DWORD flags )
{
    return create_transform( space, NULL, device, target, flags );
}

HCMTRANSFORM WINAPI CMCreateTransformExtW( LPLOGCOLORSPACEW space, LPDEVCHARACTER device, LPDEVCHARACTER target,
                                           DWORD flags )
{
    return create_transform( NULL, space, device, target, flags );
}

HCMTRANSFORM WINAPI CMCreateMultiProfileTransform( PHPROFILE profiles, DWORD count, PDWORD intents, DWORD intent_count,
                                                   DWORD flags )
{
    return from_mscms( CreateMultiProfileTransform( profiles, count, intents, intent_count, flags, INDEX_DONT_CARE ) );
}

BOOL WINAPI CMDeleteTransform( HCMTRANSFORM transform )
{
    return DeleteColorTransform( to_mscms( transform ) );
}

BOOL WINAPI CMCreateDeviceLinkProfile( PHPROFILE profiles, DWORD count, PDWORD intents, DWORD intent_count, DWORD flags,
                                       LPBYTE *data )
{
    return CreateDeviceLinkProfile( profiles, count, intents, intent_count, flags, data, INDEX_DONT_CARE );
}

BOOL WINAPI CMCreateProfile( LPLOGCOLORSPACEA space, LPDEVCHARACTER *data )
{
    return no_longer_supported();
}

BOOL WINAPI CMCreateProfileW( LPLOGCOLORSPACEW space, LPDEVCHARACTER *data )
{
    return no_longer_supported();
}

BOOL WINAPI CMCheckColors( HCMTRANSFORM transform, LPCOLOR colors, DWORD count, COLORTYPE type, LPBYTE result )
{
    return CheckColors( to_mscms( transform ), colors, count, type, result );
}

BOOL WINAPI CMCheckColorsInGamut( HCMTRANSFORM transform, RGBTRIPLE *colors, LPBYTE result, UINT count )
{
    return no_longer_supported();
}

BOOL WINAPI CMCheckRGBs( HCMTRANSFORM transform, LPVOID bits, BMFORMAT format, DWORD width, DWORD height, DWORD stride,
                         LPBYTE result, PBMCALLBACKFN callback, LPARAM data )
{
    return CheckBitmapBits( to_mscms( transform ), bits, format, width, height, stride, result, callback, data );
}

BOOL WINAPI CMTranslateColors( HCMTRANSFORM transform, LPCOLOR input, DWORD count, COLORTYPE input_type, LPCOLOR output,
                               COLORTYPE output_type )
{
    return TranslateColors( to_mscms( transform ), input, count, input_type, output, output_type );
}

BOOL WINAPI CMTranslateRGB( HCMTRANSFORM transform, COLORREF color, LPCOLORREF result, DWORD flags )
{
    COLORREF translated = 0;

    if (!result || (flags != CMS_FORWARD && flags != CMS_BACKWARD))
    {
        SetLastError( ERROR_INVALID_PARAMETER );
        return FALSE;
    }
    /* TODO: transforms have no way back */
    if (flags == CMS_BACKWARD) return no_longer_supported();
    color &= 0xffffff;
    if (!TranslateBitmapBits( to_mscms( transform ), &color, BM_xBGRQUADS, 1, 1, 0, &translated, BM_xBGRQUADS, 0, NULL, 0 ) &&
        (GetLastError() != ERROR_COLORSPACE_MISMATCH ||
         !TranslateBitmapBits( to_mscms( transform ), &color, BM_xBGRQUADS, 1, 1, 0, &translated, BM_CMYKQUADS, 0, NULL, 0 )))
        return FALSE;
    *result = translated;
    return TRUE;
}

BOOL WINAPI CMTranslateRGBs( HCMTRANSFORM transform, LPVOID source, BMFORMAT input, DWORD width, DWORD height,
                             DWORD stride, LPVOID target, BMFORMAT output, DWORD direction )
{
    return no_longer_supported();
}

BOOL WINAPI CMTranslateRGBsExt( HCMTRANSFORM transform, LPVOID source, BMFORMAT input, DWORD width, DWORD height,
                                DWORD input_stride, LPVOID target, BMFORMAT output, DWORD output_stride,
                                LPBMCALLBACKFN callback, LPARAM data )
{
    return TranslateBitmapBits( to_mscms( transform ), source, input, width, height, input_stride, target, output,
                                output_stride, callback, data );
}

BOOL WINAPI CMConvertColorNameToIndex( HPROFILE profile, PCOLOR_NAME names, PDWORD indexes, DWORD count )
{
    return ConvertColorNameToIndex( profile, names, indexes, count );
}

BOOL WINAPI CMConvertIndexToColorName( HPROFILE profile, PDWORD indexes, PCOLOR_NAME names, DWORD count )
{
    return ConvertIndexToColorName( profile, indexes, names, count );
}

BOOL WINAPI CMGetNamedProfileInfo( HPROFILE profile, PNAMED_PROFILE_INFO info )
{
    return GetNamedProfileInfo( profile, info );
}

BOOL WINAPI CMIsProfileValid( HPROFILE profile, LPBOOL valid )
{
    return IsColorProfileValid( profile, valid );
}

DWORD WINAPI CMGetInfo( DWORD info )
{
    switch (info)
    {
    case CMM_WIN_VERSION:
    case CMM_DRIVER_VERSION:
    case CMM_DLL_VERSION:
    case CMM_VERSION:
        return MODULE_VERSION;
    case CMM_IDENT:
        return CMM_WINDOWS_DEFAULT;
    case CMM_DESCRIPTION:
        return IDS_DESCRIPTION;
    default:
        SetLastError( ERROR_INVALID_PARAMETER );
        return 0;
    }
}
