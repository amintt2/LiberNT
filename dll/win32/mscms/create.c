/*
 * PROJECT:     LiberNT color management
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Create profiles and change their elements
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "windef.h"
#include "winbase.h"
#include "winnls.h"
#include "wingdi.h"
#include "winuser.h"
#include "icm.h"

#include "mscms_priv.h"

#include "tags.h"

#define TAG_PS2_COLOR_SPACE 0x70733273 /* 'ps2s' */
#define TAG_PS2_INTENT      0x70733269 /* 'ps2i' */
#define TAG_PS2_RENDERING   0x70736430 /* 'psd0', one per intent */
#define TAG_NAMED_COLOR2    0x6e636c32 /* 'ncl2' */
#define DATA_TYPE           0x64617461 /* 'data' */
#define DATA_HEADER         12

static struct profile *grab_profile( HPROFILE handle )
{
    struct object *obj = grab_object( handle, OBJECT_TYPE_PROFILE );

    if (!obj) SetLastError( ERROR_INVALID_PROFILE );
    return (struct profile *)obj;
}

/* The caller of the public functions frees the buffer with GlobalFree. */
BOOL save_profile( cmsHPROFILE profile, BYTE **data )
{
    cmsUInt32Number size = 0;

    *data = NULL;
    if (!cmsSaveProfileToMem( profile, NULL, &size ) || !size)
    {
        SetLastError( ERROR_INVALID_PROFILE );
        return FALSE;
    }
    if (!(*data = GlobalAlloc( GPTR, size ))) return FALSE;
    if (cmsSaveProfileToMem( profile, *data, &size )) return TRUE;
    GlobalFree( *data );
    *data = NULL;
    SetLastError( ERROR_INVALID_PROFILE );
    return FALSE;
}

/* lcms works on its own copy of the file. */
void reload_profile( struct profile *profile )
{
    cmsHPROFILE cmsprofile = cmsOpenProfileFromMem( profile->data, profile->size );

    if (!cmsprofile) return;
    cmsCloseProfile( profile->cmsprofile );
    profile->cmsprofile = cmsprofile;
}

void convert_space( const LOGCOLORSPACEA *space, LOGCOLORSPACEW *spaceW )
{
    memcpy( spaceW, space, FIELD_OFFSET(LOGCOLORSPACEA, lcsFilename) );
    spaceW->lcsSize = sizeof(*spaceW);
    if (!MultiByteToWideChar( CP_ACP, 0, space->lcsFilename, -1, spaceW->lcsFilename, MAX_PATH ))
        spaceW->lcsFilename[0] = 0;
}

static BOOL get_primary( const CIEXYZ *endpoint, cmsCIExyY *primary, double *white )
{
    double x = endpoint->ciexyzX / 1073741824.0, y = endpoint->ciexyzY / 1073741824.0;
    double z = endpoint->ciexyzZ / 1073741824.0, sum = x + y + z;

    if (!(sum > 0)) return FALSE;
    primary->x = x / sum;
    primary->y = y / sum;
    primary->Y = 1;
    white[0] += x;
    white[1] += y;
    white[2] += z;
    return TRUE;
}

static cmsHPROFILE create_calibrated_profile( const LOGCOLORSPACEW *space )
{
    const DWORD gammas[3] = { space->lcsGammaRed, space->lcsGammaGreen, space->lcsGammaBlue };
    cmsToneCurve *curves[3] = { NULL, NULL, NULL };
    cmsHPROFILE profile = NULL;
    double white[3] = { 0, 0, 0 };
    cmsCIExyYTRIPLE primaries;
    cmsCIExyY white_point;
    cmsCIEXYZ white_xyz;
    int i;

    if (!get_primary( &space->lcsEndpoints.ciexyzRed, &primaries.Red, white ) ||
        !get_primary( &space->lcsEndpoints.ciexyzGreen, &primaries.Green, white ) ||
        !get_primary( &space->lcsEndpoints.ciexyzBlue, &primaries.Blue, white ) || !(white[1] > 0)) return NULL;
    white_xyz.X = white[0] / white[1];
    white_xyz.Y = 1;
    white_xyz.Z = white[2] / white[1];
    cmsXYZ2xyY( &white_point, &white_xyz );

    for (i = 0; i < 3; i++)
        if (!gammas[i] || !(curves[i] = cmsBuildGamma( NULL, gammas[i] / 65536.0 ))) break;
    if (i == 3) profile = cmsCreateRGBProfile( &white_point, &primaries, curves );
    for (i = 0; i < 3; i++)
        if (curves[i]) cmsFreeToneCurve( curves[i] );
    return profile;
}

static cmsHPROFILE create_space_profile( const LOGCOLORSPACEW *space )
{
    cmsHPROFILE profile;

    switch (space->lcsCSType)
    {
    case LCS_CALIBRATED_RGB:
        if (!(profile = create_calibrated_profile( space ))) SetLastError( ERROR_INVALID_PARAMETER );
        return profile;
    case LCS_sRGB:
    case LCS_WINDOWS_COLOR_SPACE:
        if (!(profile = cmsCreate_sRGBProfile())) SetLastError( ERROR_NOT_ENOUGH_MEMORY );
        return profile;
    default:
        SetLastError( ERROR_INVALID_COLORSPACE );
        return NULL;
    }
}

cmsHPROFILE open_space_profile( const LOGCOLORSPACEW *space )
{
    cmsHPROFILE cmsprofile = NULL;
    PROFILE file = { PROFILE_FILENAME, (void *)space->lcsFilename, sizeof(space->lcsFilename) };
    struct profile *profile;
    HPROFILE handle;

    if (!space->lcsFilename[0])
    {
        /* programs pass a structure without end points and expect sRGB */
        if (!(cmsprofile = create_space_profile( space ))) cmsprofile = cmsCreate_sRGBProfile();
        return cmsprofile;
    }
    if (!(handle = OpenColorProfileW( &file, PROFILE_READ, FILE_SHARE_READ, OPEN_EXISTING )))
    {
        SetLastError( ERROR_PROFILE_NOT_FOUND );
        return NULL;
    }
    if ((profile = grab_profile( handle )))
    {
        if (!(cmsprofile = cmsOpenProfileFromMem( profile->data, profile->size ))) SetLastError( ERROR_INVALID_PROFILE );
        release_object( &profile->hdr );
    }
    CloseColorProfile( handle );
    return cmsprofile;
}

/******************************************************************************
 * CreateProfileFromLogColorSpaceW  [MSCMS.@]
 */
BOOL WINAPI CreateProfileFromLogColorSpaceW( LPLOGCOLORSPACEW space, PBYTE *data )
{
    cmsHPROFILE profile;
    BOOL ret;

    if (data) *data = NULL;
    if (!space || !data || space->lcsFilename[0])
    {
        SetLastError( ERROR_INVALID_PARAMETER );
        return FALSE;
    }
    if (!(profile = create_space_profile( space ))) return FALSE;
    cmsSetProfileVersion( profile, 2.1 );
    cmsSetHeaderRenderingIntent( profile, INTENT_PERCEPTUAL );
    ret = save_profile( profile, data );
    cmsCloseProfile( profile );
    return ret;
}

/******************************************************************************
 * CreateProfileFromLogColorSpaceA  [MSCMS.@]
 */
BOOL WINAPI CreateProfileFromLogColorSpaceA( LPLOGCOLORSPACEA space, PBYTE *data )
{
    LOGCOLORSPACEW spaceW;

    if (space)
    {
        convert_space( space, &spaceW );
        spaceW.lcsFilename[0] = !!space->lcsFilename[0];
    }
    return CreateProfileFromLogColorSpaceW( space ? &spaceW : NULL, data );
}

static BOOL finish_change( struct profile *profile, DWORD error )
{
    if (!error) reload_profile( profile );
    else SetLastError( error );
    release_object( &profile->hdr );
    return !error;
}

/******************************************************************************
 * SetColorProfileElementSize       [MSCMS.@]
 */
BOOL WINAPI SetColorProfileElementSize( HPROFILE handle, TAGTYPE tag, DWORD size )
{
    struct profile *profile = grab_profile( handle );
    unsigned int new_size;
    DWORD error;

    if (!profile) return FALSE;
    new_size = profile->size;
    error = profile->access & PROFILE_READWRITE ?
            resize_tag( (unsigned char **)&profile->data, &new_size, tag, size ) : ERROR_ACCESS_DENIED;
    profile->size = new_size;
    return finish_change( profile, error );
}

/******************************************************************************
 * SetColorProfileElementReference  [MSCMS.@]
 */
BOOL WINAPI SetColorProfileElementReference( HPROFILE handle, TAGTYPE tag, TAGTYPE source )
{
    struct profile *profile = grab_profile( handle );
    unsigned int new_size;
    DWORD error;

    if (!profile) return FALSE;
    new_size = profile->size;
    error = profile->access & PROFILE_READWRITE ?
            reference_tag( (unsigned char **)&profile->data, &new_size, tag, source ) : ERROR_ACCESS_DENIED;
    profile->size = new_size;
    return finish_change( profile, error );
}

static struct profile *grab_named_profile( HPROFILE handle, struct named_colors *colors )
{
    struct profile *profile = grab_profile( handle );
    struct tag_entry tag;

    if (!profile) return NULL;
    /* TODO: profiles of version 1 with an 'ncol' table */
    if (get_adjusted_tag( profile, TAG_NAMED_COLOR2, &tag ) &&
        open_named_colors( (const unsigned char *)profile->data + tag.offset, tag.size, colors )) return profile;
    release_object( &profile->hdr );
    SetLastError( ERROR_INVALID_PROFILE );
    return NULL;
}

/******************************************************************************
 * GetNamedProfileInfo              [MSCMS.@]
 */
BOOL WINAPI GetNamedProfileInfo( HPROFILE handle, PNAMED_PROFILE_INFO info )
{
    struct named_colors colors;
    struct profile *profile;

    if (!info)
    {
        SetLastError( ERROR_INVALID_PARAMETER );
        return FALSE;
    }
    if (!(profile = grab_named_profile( handle, &colors ))) return FALSE;
    info->dwFlags = colors.flags;
    info->dwCount = colors.count;
    info->dwCountDevCoordinates = colors.coordinates;
    memcpy( info->szPrefix, colors.prefix, sizeof(info->szPrefix) );
    memcpy( info->szSuffix, colors.suffix, sizeof(info->szSuffix) );
    info->szPrefix[sizeof(info->szPrefix) - 1] = 0;
    info->szSuffix[sizeof(info->szSuffix) - 1] = 0;
    release_object( &profile->hdr );
    return TRUE;
}

/******************************************************************************
 * ConvertColorNameToIndex          [MSCMS.@]
 */
BOOL WINAPI ConvertColorNameToIndex( HPROFILE handle, PCOLOR_NAME names, PDWORD indexes, DWORD count )
{
    struct named_colors colors;
    struct profile *profile;
    BOOL ret = TRUE;
    DWORD i;

    if (!names || !indexes)
    {
        SetLastError( ERROR_INVALID_PARAMETER );
        return FALSE;
    }
    if (!(profile = grab_named_profile( handle, &colors ))) return FALSE;
    for (i = 0; i < count; i++)
        if (!(indexes[i] = find_named_color( &colors, names[i] ))) ret = FALSE;
    release_object( &profile->hdr );
    if (!ret) SetLastError( ERROR_NOT_FOUND );
    return ret;
}

/******************************************************************************
 * ConvertIndexToColorName          [MSCMS.@]
 */
BOOL WINAPI ConvertIndexToColorName( HPROFILE handle, PDWORD indexes, PCOLOR_NAME names, DWORD count )
{
    struct named_colors colors;
    struct profile *profile;
    BOOL ret = TRUE;
    DWORD i;

    if (!names || !indexes)
    {
        SetLastError( ERROR_INVALID_PARAMETER );
        return FALSE;
    }
    if (!(profile = grab_named_profile( handle, &colors ))) return FALSE;
    for (i = 0; i < count; i++)
        if (!get_named_color( &colors, indexes[i], names[i] ))
        {
            names[i][0] = 0;
            ret = FALSE;
        }
    release_object( &profile->hdr );
    if (!ret) SetLastError( ERROR_INVALID_COLORINDEX );
    return ret;
}

static BOOL return_bytes( const void *data, DWORD needed, BYTE *buffer, DWORD *size )
{
    BOOL fits = !buffer || *size >= needed;

    if (buffer && fits) memcpy( buffer, data, needed );
    *size = needed;
    if (!fits) SetLastError( ERROR_INSUFFICIENT_BUFFER );
    return fits;
}

/* PostScript text that the maker of the profile put into it */
static const BYTE *find_postscript( const struct profile *profile, DWORD type, BOOL allow_binary, DWORD *size,
                                    BOOL *binary )
{
    struct tag_entry tag;
    const BYTE *data;

    if (!get_adjusted_tag( profile, type, &tag ) || tag.size <= DATA_HEADER) return NULL;
    data = (const BYTE *)profile->data + tag.offset;
    if (((DWORD)data[0] << 24 | data[1] << 16 | data[2] << 8 | data[3]) != DATA_TYPE) return NULL;
    *binary = data[11] & 1;
    if (*binary && !allow_binary) return NULL;
    *size = tag.size - DATA_HEADER;
    return data + DATA_HEADER;
}

static BOOL return_postscript( HPROFILE handle, DWORD tag, cmsPSResourceType resource, DWORD intent, DWORD channels,
                               BYTE *buffer, DWORD *size, BOOL *binary )
{
    struct profile *profile;
    BOOL ret = FALSE, is_binary = FALSE;
    const BYTE *data;
    BYTE *built;
    DWORD needed;

    if (!size || !binary || intent > INTENT_ABSOLUTE_COLORIMETRIC)
    {
        SetLastError( ERROR_INVALID_PARAMETER );
        return FALSE;
    }
    if (!(profile = grab_profile( handle ))) return FALSE;

    if (channels && cmsChannelsOfColorSpace( cmsGetColorSpace( profile->cmsprofile ) ) != (int)channels)
        SetLastError( ERROR_COLORSPACE_MISMATCH );
    else if ((data = find_postscript( profile, tag, *binary, &needed, &is_binary )))
        ret = return_bytes( data, needed, buffer, size );
    else
    {
        is_binary = FALSE;
        needed = resource == cmsPS_RESOURCE_CSA ?
                 cmsGetPostScriptCSA( NULL, profile->cmsprofile, intent, 0, NULL, 0 ) :
                 cmsGetPostScriptCRD( NULL, profile->cmsprofile, intent, cmsFLAGS_NODEFAULTRESOURCEDEF, NULL, 0 );
        if (!needed)
            SetLastError( ERROR_INVALID_PROFILE );
        else if (!buffer)
            ret = return_bytes( NULL, needed, NULL, size );
        else if (!(built = malloc( needed + 1 )))
            SetLastError( ERROR_NOT_ENOUGH_MEMORY );
        else
        {
            if (resource == cmsPS_RESOURCE_CSA)
                needed = cmsGetPostScriptCSA( NULL, profile->cmsprofile, intent, 0, built, needed + 1 );
            else
                needed = cmsGetPostScriptCRD( NULL, profile->cmsprofile, intent, cmsFLAGS_NODEFAULTRESOURCEDEF, built,
                                              needed + 1 );
            ret = return_bytes( built, needed, buffer, size );
            free( built );
        }
    }
    if (ret) *binary = is_binary;
    release_object( &profile->hdr );
    return ret;
}

/******************************************************************************
 * GetPS2ColorRenderingDictionary   [MSCMS.@]
 */
BOOL WINAPI GetPS2ColorRenderingDictionary( HPROFILE handle, DWORD intent, PBYTE buffer, PDWORD size, PBOOL binary )
{
    return return_postscript( handle, TAG_PS2_RENDERING + intent, cmsPS_RESOURCE_CRD, intent, 0, buffer, size, binary );
}

/******************************************************************************
 * GetPS2ColorSpaceArray            [MSCMS.@]
 */
BOOL WINAPI GetPS2ColorSpaceArray( HPROFILE handle, DWORD intent, DWORD type, PBYTE buffer, PDWORD size, PBOOL binary )
{
    static const BYTE channels[] = { 0, 1, 3, 3, 4, 1, 3, 4, 3 };

    if (type < CSA_A || type > CSA_Lab)
    {
        SetLastError( ERROR_INVALID_PARAMETER );
        return FALSE;
    }
    return return_postscript( handle, TAG_PS2_COLOR_SPACE, cmsPS_RESOURCE_CSA, intent, channels[type], buffer, size,
                              binary );
}

/******************************************************************************
 * GetPS2ColorRenderingIntent       [MSCMS.@]
 */
BOOL WINAPI GetPS2ColorRenderingIntent( HPROFILE handle, DWORD intent, PBYTE buffer, PDWORD size )
{
    static const char *const names[] = { "/Perceptual", "/RelativeColorimetric", "/Saturation", "/AbsoluteColorimetric" };
    struct profile *profile;
    const BYTE *data = NULL;
    DWORD needed;
    BOOL ret, binary;

    if (!size || intent > INTENT_ABSOLUTE_COLORIMETRIC)
    {
        SetLastError( ERROR_INVALID_PARAMETER );
        return FALSE;
    }
    if (!(profile = grab_profile( handle ))) return FALSE;
    if (cmsGetHeaderRenderingIntent( profile->cmsprofile ) == intent)
        data = find_postscript( profile, TAG_PS2_INTENT, FALSE, &needed, &binary );
    if (!data)
    {
        data = (const BYTE *)names[intent];
        needed = strlen( names[intent] ) + 1;
    }
    ret = return_bytes( data, needed, buffer, size );
    release_object( &profile->hdr );
    return ret;
}
