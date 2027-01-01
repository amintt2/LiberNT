/*
 * PROJECT:     LiberNT color management
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Create and use color transforms
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "windef.h"
#include "winbase.h"
#include "wingdi.h"
#include "winuser.h"
#include "icm.h"

#include "mscms_priv.h"

#include "pixels.h"

#define MAX_PROFILES 10
#define MAX_STEPS (MAX_PROFILES + 1)
#define BLOCK_PIXELS 256

#define TRANSFORM_MODE_MASK 0xffff

struct chain
{
    cmsHPROFILE profiles[MAX_STEPS];
    cmsUInt32Number intents[MAX_STEPS];
    unsigned int count;
};

static void close_transform( struct object *obj )
{
    struct transform *transform = (struct transform *)obj;

    if (transform->cmstransform) cmsDeleteTransform( transform->cmstransform );
    if (transform->to_lab) cmsDeleteTransform( transform->to_lab );
    if (transform->to_device) cmsDeleteTransform( transform->to_device );
    if (transform->from_device) cmsDeleteTransform( transform->from_device );
}

static struct transform *grab_transform( HTRANSFORM handle )
{
    struct object *obj = grab_object( handle, OBJECT_TYPE_TRANSFORM );

    if (!obj) SetLastError( ERROR_INVALID_TRANSFORM );
    return (struct transform *)obj;
}

static BOOL is_pcs( cmsColorSpaceSignature space )
{
    return space == cmsSigXYZData || space == cmsSigLabData;
}

static BOOL is_device_profile( cmsHPROFILE profile )
{
    cmsProfileClassSignature class = cmsGetDeviceClass( profile );

    return class == cmsSigInputClass || class == cmsSigDisplayClass || class == cmsSigOutputClass;
}

/* Finds the color spaces at both ends. Every profile must take the colors of the one before it. */
static BOOL get_chain_spaces( const struct chain *chain, cmsColorSpaceSignature *input, cmsColorSpaceSignature *output )
{
    cmsColorSpaceSignature current = 0;
    unsigned int i;

    for (i = 0; i < chain->count; i++)
    {
        cmsProfileClassSignature class = cmsGetDeviceClass( chain->profiles[i] );
        cmsColorSpaceSignature device = cmsGetColorSpace( chain->profiles[i] ), pcs = cmsGetPCS( chain->profiles[i] );
        BOOL forward = class == cmsSigLinkClass || class == cmsSigAbstractClass || (i ? !is_pcs( current ) : TRUE);
        cmsColorSpaceSignature from = forward ? device : pcs;

        if (!i) *input = class == cmsSigNamedColorClass ? cmsSig1colorData : from;
        else if (from != current && !(is_pcs( from ) && is_pcs( current ))) return FALSE;
        current = forward ? pcs : device;
    }
    *output = current;
    return TRUE;
}

static DWORD word_format( cmsColorSpaceSignature space )
{
    int channels = cmsChannelsOfColorSpace( space );

    if (channels < 1 || channels > MAX_PIXEL_CHANNELS) return 0;
    return COLORSPACE_SH(space == cmsSig1colorData ? PT_ANY : _cmsLCMScolorSpace( space )) | CHANNELS_SH(channels) |
           BYTES_SH(2);
}

static cmsHTRANSFORM build_transform( const struct chain *chain, DWORD input, DWORD output, DWORD flags )
{
    cmsHPROFILE profiles[MAX_STEPS];
    cmsUInt32Number intents[MAX_STEPS];
    cmsFloat64Number adaptation[MAX_STEPS];
    cmsBool compensation[MAX_STEPS];
    unsigned int i;

    for (i = 0; i < chain->count; i++)
    {
        profiles[i] = chain->profiles[i];
        intents[i] = chain->intents[i];
        adaptation[i] = 1.0;
        compensation[i] = FALSE;
    }
    return cmsCreateExtendedTransform( NULL, chain->count, profiles, compensation, intents, adaptation, NULL, 0,
                                       input, output, flags );
}

/* The gamut is that of the device at the given place of the chain. A transform without it still translates. */
static void add_gamut( struct transform *transform, const struct chain *chain, unsigned int device )
{
    cmsHPROFILE lab, profile = chain->profiles[device];
    DWORD format = word_format( cmsGetColorSpace( profile ) ), flags = cmsFLAGS_NOOPTIMIZE | cmsFLAGS_NOCACHE;
    DWORD intent = chain->intents[device] == INTENT_ABSOLUTE_COLORIMETRIC ? INTENT_ABSOLUTE_COLORIMETRIC :
                   INTENT_RELATIVE_COLORIMETRIC;
    struct chain source = *chain;

    if (!device || !format || !is_device_profile( profile ) || !(lab = cmsCreateLab4Profile( NULL ))) return;

    source.profiles[device] = lab;
    source.intents[device] = intent;
    source.count = device + 1;
    transform->to_lab = build_transform( &source, transform->input_format, TYPE_Lab_DBL, flags );
    transform->to_device = cmsCreateTransform( lab, TYPE_Lab_DBL, profile, format, intent, flags );
    transform->from_device = cmsCreateTransform( profile, format, lab, TYPE_Lab_DBL, intent, flags );
    transform->tolerance = cmsIsMatrixShaper( profile ) ? 1 : 5;
    cmsCloseProfile( lab );
}

static HTRANSFORM create_transform( const struct chain *chain, unsigned int gamut_device, DWORD flags )
{
    struct transform *transform;
    DWORD output, cms_flags = 0;
    HTRANSFORM handle = NULL;

    if (!(transform = calloc( 1, sizeof(*transform) )))
    {
        SetLastError( ERROR_NOT_ENOUGH_MEMORY );
        return NULL;
    }
    transform->hdr.type = OBJECT_TYPE_TRANSFORM;
    transform->hdr.close = close_transform;
    transform->wcs = !!(flags & WCS_ALWAYS);

    if (!get_chain_spaces( chain, &transform->input, &transform->output ))
    {
        SetLastError( ERROR_COLORSPACE_MISMATCH );
        goto failed;
    }
    transform->input_format = word_format( transform->input );
    output = word_format( transform->output );
    if (!transform->input_format || !output)
    {
        SetLastError( ERROR_TRANSFORM_NOT_SUPPORTED );
        goto failed;
    }
    if ((flags & TRANSFORM_MODE_MASK) == BEST_MODE) cms_flags = cmsFLAGS_HIGHRESPRECALC;
    else if (flags & FAST_TRANSLATE) cms_flags = cmsFLAGS_LOWRESPRECALC;
    if (!(transform->cmstransform = build_transform( chain, transform->input_format, output, cms_flags )))
    {
        SetLastError( ERROR_INVALID_PROFILE );
        goto failed;
    }
    add_gamut( transform, chain, gamut_device );
    if ((handle = alloc_handle( &transform->hdr ))) return handle;
    SetLastError( ERROR_NOT_ENOUGH_MEMORY );

failed:
    close_transform( &transform->hdr );
    free( transform );
    return NULL;
}

static DWORD space_intent( DWORD intent )
{
    switch (intent)
    {
    case LCS_GM_BUSINESS:
        return INTENT_SATURATION;
    case LCS_GM_GRAPHICS:
        return INTENT_RELATIVE_COLORIMETRIC;
    case LCS_GM_ABS_COLORIMETRIC:
        return INTENT_ABSOLUTE_COLORIMETRIC;
    default:
        return INTENT_PERCEPTUAL;
    }
}

/******************************************************************************
 * CreateColorTransformW            [MSCMS.@]
 */
HTRANSFORM WINAPI CreateColorTransformW( LPLOGCOLORSPACEW space, HPROFILE dest, HPROFILE target, DWORD flags )
{
    struct profile *dst, *tgt = NULL;
    DWORD intent, proof_intent = INTENT_ABSOLUTE_COLORIMETRIC;
    HTRANSFORM ret = NULL;
    struct chain chain;

    if (!space)
    {
        SetLastError( ERROR_INVALID_PARAMETER );
        return NULL;
    }
    if (!(dst = (struct profile *)grab_object( dest, OBJECT_TYPE_PROFILE )) ||
        (target && !(tgt = (struct profile *)grab_object( target, OBJECT_TYPE_PROFILE ))))
    {
        if (dst) release_object( &dst->hdr );
        SetLastError( ERROR_INVALID_PROFILE );
        return NULL;
    }

    if ((chain.profiles[0] = open_space_profile( space )))
    {
        intent = space_intent( space->lcsIntent );
        chain.intents[0] = chain.intents[1] = intent;
        if (tgt)
        {
            if (flags & USE_RELATIVE_COLORIMETRIC) proof_intent = INTENT_RELATIVE_COLORIMETRIC;
            chain.profiles[1] = chain.profiles[2] = tgt->cmsprofile;
            chain.profiles[3] = dst->cmsprofile;
            chain.intents[2] = INTENT_RELATIVE_COLORIMETRIC;
            chain.intents[3] = proof_intent;
            chain.count = 4;
        }
        else
        {
            chain.profiles[1] = dst->cmsprofile;
            chain.count = 2;
        }
        ret = create_transform( &chain, 1, flags );
        cmsCloseProfile( chain.profiles[0] );
    }

    if (tgt) release_object( &tgt->hdr );
    release_object( &dst->hdr );
    return ret;
}

/******************************************************************************
 * CreateColorTransformA            [MSCMS.@]
 */
HTRANSFORM WINAPI CreateColorTransformA( LPLOGCOLORSPACEA space, HPROFILE dest, HPROFILE target, DWORD flags )
{
    LOGCOLORSPACEW spaceW;

    if (!space)
    {
        SetLastError( ERROR_INVALID_PARAMETER );
        return NULL;
    }
    convert_space( space, &spaceW );
    return CreateColorTransformW( &spaceW, dest, target, flags );
}

static BOOL grab_chain( const HPROFILE *handles, DWORD count, const DWORD *intents, DWORD intent_count,
                        struct profile **profiles, struct chain *chain )
{
    DWORD i, first;

    if (!handles || !count || count > MAX_PROFILES || !intents ||
        (intent_count != 1 && intent_count != count && intent_count + 1 != count))
    {
        SetLastError( ERROR_INVALID_PARAMETER );
        return FALSE;
    }
    /* a list without the first intent leaves the source profile without one */
    first = intent_count + 1 == count && intent_count != 1;

    for (i = 0; i < count; i++)
    {
        if (!(profiles[i] = (struct profile *)grab_object( handles[i], OBJECT_TYPE_PROFILE )))
        {
            while (i--) release_object( &profiles[i]->hdr );
            SetLastError( ERROR_INVALID_PROFILE );
            return FALSE;
        }
        chain->profiles[i] = profiles[i]->cmsprofile;
        if (intent_count == 1) chain->intents[i] = i ? INTENT_RELATIVE_COLORIMETRIC : intents[0];
        else chain->intents[i] = intents[i < first ? 0 : i - first];
        if (chain->intents[i] == ~0u) chain->intents[i] = cmsGetHeaderRenderingIntent( chain->profiles[i] );
    }
    chain->count = count;
    for (i = 0; i < count; i++)
        if (chain->intents[i] > INTENT_ABSOLUTE_COLORIMETRIC)
        {
            for (i = 0; i < count; i++) release_object( &profiles[i]->hdr );
            SetLastError( ERROR_INVALID_PARAMETER );
            return FALSE;
        }
    return TRUE;
}

/******************************************************************************
 * CreateMultiProfileTransform      [MSCMS.@]
 */
HTRANSFORM WINAPI CreateMultiProfileTransform( PHPROFILE handles, DWORD count, PDWORD intents, DWORD intent_count,
                                               DWORD flags, DWORD cmm )
{
    struct profile *profiles[MAX_PROFILES];
    HTRANSFORM ret = NULL;
    BOOL link = FALSE;
    struct chain chain;
    DWORD i;

    if (!grab_chain( handles, count, intents, intent_count, profiles, &chain )) return NULL;

    for (i = 0; i < count; i++)
        if (cmsGetDeviceClass( chain.profiles[i] ) == cmsSigLinkClass) link = TRUE;
    if (link == (count == 1))
        ret = create_transform( &chain, count - 1, flags );
    else
        SetLastError( ERROR_INVALID_PARAMETER );

    for (i = 0; i < count; i++) release_object( &profiles[i]->hdr );
    return ret;
}

/******************************************************************************
 * CreateDeviceLinkProfile          [MSCMS.@]
 */
BOOL WINAPI CreateDeviceLinkProfile( PHPROFILE handles, DWORD count, PDWORD intents, DWORD intent_count, DWORD flags,
                                     PBYTE *data, DWORD cmm )
{
    struct profile *profiles[MAX_PROFILES];
    cmsColorSpaceSignature input, output;
    cmsHTRANSFORM transform = NULL;
    cmsHPROFILE link = NULL;
    struct chain chain;
    BOOL ret = FALSE;
    DWORD i;

    if (!data || count < 2)
    {
        SetLastError( ERROR_INVALID_PARAMETER );
        return FALSE;
    }
    *data = NULL;
    if (!grab_chain( handles, count, intents, intent_count, profiles, &chain )) return FALSE;

    if (!is_device_profile( chain.profiles[0] ) || !is_device_profile( chain.profiles[count - 1] ))
        SetLastError( ERROR_INVALID_PROFILE );
    else if (!get_chain_spaces( &chain, &input, &output ))
        SetLastError( ERROR_COLORSPACE_MISMATCH );
    else if (!word_format( input ) || !word_format( output ) ||
             !(transform = build_transform( &chain, word_format( input ), word_format( output ), 0 )) ||
             !(link = cmsTransform2DeviceLink( transform, 2.1, 0 )))
        SetLastError( ERROR_TRANSFORM_NOT_SUPPORTED );
    else
        ret = save_profile( link, data );

    if (link) cmsCloseProfile( link );
    if (transform) cmsDeleteTransform( transform );
    for (i = 0; i < count; i++) release_object( &profiles[i]->hdr );
    return ret;
}

/******************************************************************************
 * DeleteColorTransform             [MSCMS.@]
 */
BOOL WINAPI DeleteColorTransform( HTRANSFORM handle )
{
    struct transform *transform = grab_transform( handle );

    if (!transform) return FALSE;
    free_handle( handle );
    release_object( &transform->hdr );
    return TRUE;
}

static BOOL space_fits( cmsColorSpaceSignature space, enum pixel_space pixels, unsigned int channels )
{
    static const cmsColorSpaceSignature spaces[] =
    {
        0, cmsSigGrayData, cmsSigRgbData, cmsSigXYZData, cmsSigYxyData, cmsSigLabData, cmsSigCmykData, cmsSig1colorData
    };

    if (pixels != PIXEL_ANY) return space == spaces[pixels];
    return channels && cmsChannelsOfColorSpace( space ) == (int)channels;
}

static BOOL check_gamut( const struct transform *transform, const WORD *values, BYTE *result, DWORD count )
{
    cmsCIELab wanted[BLOCK_PIXELS], shown[BLOCK_PIXELS];
    WORD device[BLOCK_PIXELS * MAX_PIXEL_CHANNELS];
    DWORD i;

    if (!transform->to_lab || !transform->to_device || !transform->from_device)
    {
        SetLastError( ERROR_TRANSFORM_NOT_SUPPORTED );
        return FALSE;
    }
    cmsDoTransform( transform->to_lab, values, wanted, count );
    cmsDoTransform( transform->to_device, wanted, device, count );
    cmsDoTransform( transform->from_device, device, shown, count );
    for (i = 0; i < count; i++)
    {
        /* FIXME: the gamut tag of the profile is not used */
        double distance = cmsDeltaE( &wanted[i], &shown[i] ) - transform->tolerance;

        result[i] = !(distance > 0) ? 0 : distance >= 254 ? 255 : (BYTE)(distance + 1);
    }
    return TRUE;
}

static BOOL is_bitmap_format( const struct pixel_format *format, cmsColorSpaceSignature space, DWORD width, DWORD *stride )
{
    if (!format || !space_fits( space, format->space, format->channels ))
    {
        SetLastError( format ? ERROR_COLORSPACE_MISMATCH : ERROR_INVALID_PARAMETER );
        return FALSE;
    }
    if (width > 0x7ffffff0 / format->bytes)
    {
        SetLastError( ERROR_INVALID_PARAMETER );
        return FALSE;
    }
    if (!*stride) *stride = (width * format->bytes + 3) & ~3u;
    return TRUE;
}

static BOOL report_progress( PBMCALLBACKFN callback, DWORD height, DWORD row, LPARAM data )
{
    if (!callback || callback( height, row, data )) return TRUE;
    SetLastError( ERROR_CANCELLED );
    return FALSE;
}

/******************************************************************************
 * TranslateBitmapBits              [MSCMS.@]
 */
BOOL WINAPI TranslateBitmapBits( HTRANSFORM handle, PVOID srcbits, BMFORMAT input, DWORD width, DWORD height,
                                 DWORD inputstride, PVOID destbits, BMFORMAT output, DWORD outputstride,
                                 PBMCALLBACKFN callback, LPARAM data )
{
    const struct pixel_format *from = find_pixel_format( input ), *to = find_pixel_format( output );
    WORD source[BLOCK_PIXELS * MAX_PIXEL_CHANNELS], target[BLOCK_PIXELS * MAX_PIXEL_CHANNELS];
    struct transform *transform = grab_transform( handle );
    BYTE extra[BLOCK_PIXELS];
    DWORD row, x, i, count;
    BOOL ret = FALSE, keep_extra;

    if (!transform) return FALSE;
    if (!srcbits || !destbits || input == BM_XYZTRIPLETS || input == BM_YxyTRIPLETS)
    {
        SetLastError( ERROR_INVALID_PARAMETER );
        goto done;
    }
    if (!is_bitmap_format( from, transform->input, width, &inputstride ) ||
        !is_bitmap_format( to, transform->output, width, &outputstride )) goto done;
    keep_extra = has_extra_byte( from ) && has_extra_byte( to );

    for (row = 0; row < height; row++)
    {
        const BYTE *read = (const BYTE *)srcbits + (SIZE_T)inputstride * row;
        BYTE *write = (BYTE *)destbits + (SIZE_T)outputstride * row;

        for (x = 0; x < width; x += count)
        {
            count = min( width - x, BLOCK_PIXELS );
            read_pixels( from, read, source, count );
            for (i = 0; keep_extra && i < count; i++) extra[i] = read[4 * i + 3];
            cmsDoTransform( transform->cmstransform, source, target, count );
            write_pixels( to, write, target, count );
            for (i = 0; keep_extra && i < count; i++) write[4 * i + 3] = extra[i];
            read += count * from->bytes;
            write += count * to->bytes;
        }
        if (!report_progress( callback, height, row + 1, data )) goto done;
    }
    ret = TRUE;

done:
    release_object( &transform->hdr );
    return ret;
}

/******************************************************************************
 * CheckBitmapBits                  [MSCMS.@]
 */
BOOL WINAPI CheckBitmapBits( HTRANSFORM handle, PVOID srcbits, BMFORMAT format, DWORD width, DWORD height, DWORD stride,
                             PBYTE result, PBMCALLBACKFN callback, LPARAM data )
{
    const struct pixel_format *from = find_pixel_format( format );
    WORD source[BLOCK_PIXELS * MAX_PIXEL_CHANNELS];
    struct transform *transform = grab_transform( handle );
    BOOL ret = FALSE;
    DWORD row, x, count;

    if (!transform) return FALSE;
    if (!srcbits || !result)
    {
        SetLastError( ERROR_INVALID_PARAMETER );
        goto done;
    }
    if (!is_bitmap_format( from, transform->input, width, &stride )) goto done;

    for (row = 0; row < height; row++)
    {
        const BYTE *read = (const BYTE *)srcbits + (SIZE_T)stride * row;

        for (x = 0; x < width; x += count, result += count)
        {
            count = min( width - x, BLOCK_PIXELS );
            read_pixels( from, read, source, count );
            if (!check_gamut( transform, source, result, count )) goto done;
            read += count * from->bytes;
        }
        if (!report_progress( callback, height, row + 1, data )) goto done;
    }
    ret = TRUE;

done:
    release_object( &transform->hdr );
    return ret;
}

/******************************************************************************
 * TranslateColors                  [MSCMS.@]
 */
BOOL WINAPI TranslateColors( HTRANSFORM handle, PCOLOR in, DWORD count, COLORTYPE input_type, PCOLOR out,
                             COLORTYPE output_type )
{
    WORD source[BLOCK_PIXELS * MAX_PIXEL_CHANNELS], target[BLOCK_PIXELS * MAX_PIXEL_CHANNELS];
    unsigned int input_channels, output_channels;
    enum pixel_space from = get_color_space( input_type, &input_channels );
    enum pixel_space to = get_color_space( output_type, &output_channels );
    struct transform *transform = grab_transform( handle );
    DWORD i, block;
    BOOL ret = FALSE;

    if (!transform) return FALSE;
    if (count && (!in || !out))
        SetLastError( ERROR_INVALID_PARAMETER );
    else if (!space_fits( transform->input, from, input_channels ) ||
             !space_fits( transform->output, to, output_channels ))
        SetLastError( ERROR_COLORSPACE_MISMATCH );
    else
    {
        for (; count; count -= block, in += block, out += block)
        {
            block = min( count, BLOCK_PIXELS );
            for (i = 0; i < block; i++) read_color( input_type, &in[i], source + i * input_channels );
            cmsDoTransform( transform->cmstransform, source, target, block );
            for (i = 0; i < block; i++) write_color( output_type, &out[i], target + i * output_channels );
        }
        ret = TRUE;
    }
    release_object( &transform->hdr );
    return ret;
}

/******************************************************************************
 * CheckColors                      [MSCMS.@]
 */
BOOL WINAPI CheckColors( HTRANSFORM handle, PCOLOR colors, DWORD count, COLORTYPE type, PBYTE result )
{
    WORD source[BLOCK_PIXELS * MAX_PIXEL_CHANNELS];
    unsigned int channels;
    enum pixel_space space = get_color_space( type, &channels );
    struct transform *transform = grab_transform( handle );
    DWORD i, block;
    BOOL ret = TRUE;

    if (!transform) return FALSE;
    if ((count && !colors) || !result)
    {
        SetLastError( ERROR_INVALID_PARAMETER );
        ret = FALSE;
    }
    else if (!space_fits( transform->input, space, channels ))
    {
        SetLastError( ERROR_COLORSPACE_MISMATCH );
        ret = FALSE;
    }
    for (; ret && count; count -= block, colors += block, result += block)
    {
        block = min( count, BLOCK_PIXELS );
        for (i = 0; i < block; i++) read_color( type, &colors[i], source + i * channels );
        ret = check_gamut( transform, source, result, block );
    }
    release_object( &transform->hdr );
    return ret;
}

static BOOL is_data( const void *data, DWORD size, DWORD count, DWORD channels, COLORDATATYPE type,
                     cmsColorSpaceSignature space )
{
    DWORD item = get_data_size( type );

    if (!item || !data || (ULONGLONG)count * channels > size / item)
    {
        SetLastError( ERROR_INVALID_PARAMETER );
        return FALSE;
    }
    if (space_fits( space, PIXEL_ANY, channels )) return TRUE;
    SetLastError( ERROR_COLORSPACE_MISMATCH );
    return FALSE;
}

/* The Wcs functions refuse transforms that were not made with WCS_ALWAYS. */
static struct transform *grab_wcs_transform( HTRANSFORM handle )
{
    struct transform *transform = grab_transform( handle );

    if (!transform || transform->wcs) return transform;
    release_object( &transform->hdr );
    SetLastError( ERROR_INVALID_TRANSFORM );
    return NULL;
}

/******************************************************************************
 * WcsTranslateColors               [MSCMS.@]
 */
BOOL WINAPI WcsTranslateColors( HTRANSFORM handle, DWORD count, DWORD input_channels, COLORDATATYPE input_type,
                                DWORD input_size, PVOID input, DWORD output_channels, COLORDATATYPE output_type,
                                DWORD output_size, PVOID output )
{
    WORD source[BLOCK_PIXELS * MAX_PIXEL_CHANNELS], target[BLOCK_PIXELS * MAX_PIXEL_CHANNELS];
    struct transform *transform = grab_wcs_transform( handle );
    const BYTE *read = input;
    BYTE *write = output;
    BOOL ret = FALSE;
    DWORD block;

    if (!transform) return FALSE;
    if (is_data( input, input_size, count, input_channels, input_type, transform->input ) &&
        is_data( output, output_size, count, output_channels, output_type, transform->output ))
    {
        for (; count; count -= block)
        {
            block = min( count, BLOCK_PIXELS );
            read_data( input_type, read, source, block * input_channels );
            cmsDoTransform( transform->cmstransform, source, target, block );
            write_data( output_type, write, target, block * output_channels );
            read += block * input_channels * get_data_size( input_type );
            write += block * output_channels * get_data_size( output_type );
        }
        ret = TRUE;
    }
    release_object( &transform->hdr );
    return ret;
}

/******************************************************************************
 * WcsCheckColors                   [MSCMS.@]
 */
BOOL WINAPI WcsCheckColors( HTRANSFORM handle, DWORD count, DWORD channels, COLORDATATYPE type, DWORD size, PVOID input,
                            PBYTE result )
{
    WORD source[BLOCK_PIXELS * MAX_PIXEL_CHANNELS];
    struct transform *transform = grab_wcs_transform( handle );
    const BYTE *read = input;
    DWORD block;
    BOOL ret;

    if (!transform) return FALSE;
    ret = is_data( input, size, count, channels, type, transform->input );
    if (ret && !result)
    {
        SetLastError( ERROR_INVALID_PARAMETER );
        ret = FALSE;
    }
    for (; ret && count; count -= block, result += block)
    {
        block = min( count, BLOCK_PIXELS );
        read_data( type, read, source, block * channels );
        ret = check_gamut( transform, source, result, block );
        read += block * channels * get_data_size( type );
    }
    release_object( &transform->hdr );
    return ret;
}

/******************************************************************************
 * GetCMMInfo                       [MSCMS.@]
 */
DWORD WINAPI GetCMMInfo( HTRANSFORM handle, DWORD info )
{
    struct transform *transform = grab_transform( handle );

    if (!transform) return 0;
    release_object( &transform->hdr );
    switch (info)
    {
    case CMM_WIN_VERSION:
    case CMM_DLL_VERSION:
        return 0x00050000;
    case CMM_IDENT:
        return CMM_WINDOWS_DEFAULT;
    default:
        SetLastError( ERROR_INVALID_PARAMETER );
        return 0;
    }
}
