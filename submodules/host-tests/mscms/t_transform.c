/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test color transforms, profile elements and pixel formats with the real lcms2
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdio.h>

#include "windef.h"
#include "icm.h"
#include "mscms_priv.h"
#include "pixels.h"

DWORD last_error;

static unsigned int checks, failures;

static DWORD read_big( const void *data )
{
    DWORD value;

    memcpy( &value, data, sizeof(value) );
    return RtlUlongByteSwap( value );
}

#define CHECK(condition, ...) \
    do \
    { \
        checks++; \
        if (!(condition)) \
        { \
            failures++; \
            printf( "line %d: ", __LINE__ ); \
            printf( __VA_ARGS__ ); \
            printf( "\n" ); \
        } \
    } while (0)

/* handle.c in short */
static struct object *objects[64];

HANDLE alloc_handle( struct object *obj )
{
    ULONG_PTR i;

    for (i = 0; i < ARRAY_SIZE(objects); i++)
        if (!objects[i])
        {
            objects[i] = obj;
            obj->refs++;
            return (HANDLE)(i + 1);
        }
    return NULL;
}

struct object *grab_object( HANDLE handle, enum object_type type )
{
    ULONG_PTR i = (ULONG_PTR)handle - 1;

    if (i >= ARRAY_SIZE(objects) || !objects[i] || objects[i]->type != type) return NULL;
    objects[i]->refs++;
    return objects[i];
}

void release_object( struct object *obj )
{
    if (--obj->refs) return;
    obj->close( obj );
    free( obj );
}

void free_handle( HANDLE handle )
{
    struct object *obj = objects[(ULONG_PTR)handle - 1];

    objects[(ULONG_PTR)handle - 1] = NULL;
    release_object( obj );
}

static void close_profile( struct object *obj )
{
    struct profile *profile = (struct profile *)obj;

    cmsCloseProfile( profile->cmsprofile );
    free( profile->data );
}

static HPROFILE open_memory( const void *data, DWORD size )
{
    struct profile *profile = calloc( 1, sizeof(*profile) );

    profile->hdr.type = OBJECT_TYPE_PROFILE;
    profile->hdr.close = close_profile;
    profile->access = PROFILE_READWRITE;
    profile->data = malloc( size );
    memcpy( profile->data, data, size );
    profile->size = size;
    profile->cmsprofile = cmsOpenProfileFromMem( data, size );
    if (profile->cmsprofile) return alloc_handle( &profile->hdr );
    free( profile->data );
    free( profile );
    return NULL;
}

HPROFILE WINAPI OpenColorProfileW( PPROFILE file, DWORD access, DWORD sharing, DWORD creation )
{
    (void)file, (void)access, (void)sharing, (void)creation;
    return NULL;
}

BOOL WINAPI CloseColorProfile( HPROFILE handle )
{
    free_handle( handle );
    return TRUE;
}

static HPROFILE open_lcms( cmsHPROFILE source )
{
    HPROFILE handle;
    BYTE *data;

    if (!save_profile( source, &data )) return NULL;
    handle = open_memory( data, read_big( data ) );
    GlobalFree( data );
    cmsCloseProfile( source );
    return handle;
}

static HPROFILE open_srgb( void )
{
    return open_lcms( cmsCreate_sRGBProfile() );
}

/* The primaries of Adobe RGB */
static LOGCOLORSPACEW wide_space( void )
{
    static const double xyz[9] = { 0.5767, 0.2973, 0.0270, 0.1856, 0.6274, 0.0707, 0.1882, 0.0753, 0.9911 };
    LOGCOLORSPACEW space = { 0 };
    LONG *values = (LONG *)&space.lcsEndpoints;
    unsigned int i;

    space.lcsCSType = LCS_CALIBRATED_RGB;
    space.lcsIntent = LCS_GM_GRAPHICS;
    for (i = 0; i < 9; i++) values[i] = (LONG)(xyz[i] * 1073741824.0);
    space.lcsGammaRed = space.lcsGammaGreen = space.lcsGammaBlue = 0x23333;
    return space;
}

static HPROFILE open_named( void )
{
    cmsHPROFILE profile = cmsCreateProfilePlaceholder( NULL );
    cmsNAMEDCOLORLIST *list = cmsAllocNamedColorList( NULL, 2, 4, "LNT ", " C" );
    cmsUInt16Number red[3] = { 0x8000, 0xc000, 0xa000 }, blue[3] = { 0x5000, 0x9000, 0x3000 };
    cmsUInt16Number device[cmsMAXCHANNELS] = { 0, 0xffff, 0xffff, 0 };
    static const char names[2][32] = { "Red", "Blue" };

    cmsSetProfileVersion( profile, 2.1 );
    cmsSetDeviceClass( profile, cmsSigNamedColorClass );
    cmsSetColorSpace( profile, cmsSigCmykData );
    cmsSetPCS( profile, cmsSigLabData );
    cmsAppendNamedColor( list, names[0], red, device );
    cmsAppendNamedColor( list, names[1], blue, device );
    cmsWriteTag( profile, cmsSigNamedColor2Tag, list );
    cmsFreeNamedColorList( list );
    return open_lcms( profile );
}

static void test_formats( void )
{
    static const struct { BMFORMAT format; BYTE pixel[8]; WORD values[4]; } known[] =
    {
        { BM_RGBTRIPLETS,  { 1, 2, 3 }, { 0x303, 0x202, 0x101 } },
        { BM_BGRTRIPLETS,  { 1, 2, 3 }, { 0x101, 0x202, 0x303 } },
        { BM_xRGBQUADS,    { 1, 2, 3 }, { 0x303, 0x202, 0x101 } },
        { BM_KYMCQUADS,    { 1, 2, 3, 4 }, { 0x101, 0x202, 0x303, 0x404 } },
        { BM_CMYKQUADS,    { 1, 2, 3, 4 }, { 0x404, 0x303, 0x202, 0x101 } },
        { BM_x555RGB,      { 0x00, 0x7c }, { 0xffff, 0, 0 } },
        { BM_x555RGB,      { 0x1f, 0x00 }, { 0, 0, 0xffff } },
        { BM_565RGB,       { 0x00, 0xf8 }, { 0xffff, 0, 0 } },
        { BM_565RGB,       { 0xe0, 0x07 }, { 0, 0xffff, 0 } },
        { BM_x555G3CH,     { 0x7c, 0x00 }, { 0xffff, 0, 0 } },
        { BM_10b_RGB,      { 0x00, 0x00, 0xf0, 0x3f }, { 0xffff, 0, 0 } },
        { BM_10b_RGB,      { 0xff, 0x03, 0x00, 0x00 }, { 0, 0, 0xffff } },
        { BM_16b_RGB,      { 1, 2, 3, 4, 5, 6 }, { 0x201, 0x403, 0x605 } },
        { BM_16b_G3CH,     { 1, 2, 3, 4, 5, 6 }, { 0x605, 0x403, 0x201 } },
        { BM_NAMED_INDEX,  { 5, 0, 0, 0 }, { 4 } },
    };
    unsigned int i, format, value;

    for (i = 0; i < ARRAY_SIZE(known); i++)
    {
        const struct pixel_format *entry = find_pixel_format( known[i].format );
        WORD values[8] = { 0 };
        BYTE pixel[8] = { 0 };

        read_pixels( entry, known[i].pixel, values, 1 );
        CHECK( !memcmp( values, known[i].values, 2 * entry->channels ), "%#x: %#x %#x %#x", known[i].format, values[0],
               values[1], values[2] );
        write_pixels( entry, pixel, values, 1 );
        CHECK( !memcmp( pixel, known[i].pixel, entry->bytes ), "%#x: does not come back", known[i].format );
    }
    for (format = 0; format < 0x800; format++)
    {
        const struct pixel_format *entry = find_pixel_format( format );
        BYTE *pixel, *again;

        if (!entry) continue;
        pixel = malloc( entry->bytes );
        again = calloc( 1, entry->bytes );
        for (value = 0; value < 256; value++)
        {
            WORD values[8];

            for (i = 0; i < entry->bytes; i++) pixel[i] = again[i] = value * (i + 1);
            if (format == BM_NAMED_INDEX) pixel[2] = again[2] = pixel[3] = again[3] = 0, pixel[0] = again[0] = value | 1;
            read_pixels( entry, pixel, values, 1 );
            write_pixels( entry, again, values, 1 );
            read_pixels( entry, again, values + 0, 1 );
            write_pixels( entry, pixel, values, 1 );
            CHECK( !memcmp( pixel, again, entry->bytes ), "format %#x, value %u", format, value );
        }
        free( pixel );
        free( again );
    }
}

static BOOL cancel( ULONG height, ULONG row, LPARAM data )
{
    (void)height;
    return row < (ULONG)data;
}

static void test_bitmaps( void )
{
    HPROFILE profiles[2] = { open_srgb(), open_srgb() };
    DWORD intents[2] = { INTENT_PERCEPTUAL, INTENT_PERCEPTUAL };
    HTRANSFORM transform = CreateMultiProfileTransform( profiles, 2, intents, 1, 0, 0 );
    BYTE source[3 * 8], target[3 * 8], quads[8] = { 0xcc, 0, 0, 0x7e, 1, 2, 3, 0x80 };
    static BYTE large[2 * 4 * 1000], copy[sizeof(large)];
    unsigned int i;

    CHECK( transform != NULL, "error %u", last_error );
    CloseColorProfile( profiles[0] );
    CloseColorProfile( profiles[1] );
    if (!transform) return;

    /* two pixels per row need two bytes of padding */
    for (i = 0; i < sizeof(source); i++) source[i] = i * 10;
    memset( target, 0xee, sizeof(target) );
    CHECK( TranslateBitmapBits( transform, source, BM_RGBTRIPLETS, 2, 3, 0, target, BM_RGBTRIPLETS, 0, NULL, 0 ),
           "error %u", last_error );
    for (i = 0; i < sizeof(source); i++)
        if (i % 8 < 6) CHECK( abs( target[i] - source[i] ) <= 1, "byte %u: %u, not %u", i, target[i], source[i] );
        else CHECK( target[i] == 0xee, "padding byte %u was written", i );

    CHECK( TranslateBitmapBits( transform, quads, BM_xRGBQUADS, 2, 1, 0, quads, BM_xBGRQUADS, 0, NULL, 0 ),
           "error %u", last_error );
    CHECK( quads[0] == 0 && quads[2] == 0xcc && quads[3] == 0x7e && quads[7] == 0x80, "%02x %02x %02x %02x, %02x",
           quads[0], quads[1], quads[2], quads[3], quads[7] );

    for (i = 0; i < sizeof(large); i++) large[i] = copy[i] = i * 7;
    CHECK( TranslateBitmapBits( transform, large, BM_xRGBQUADS, 1000, 2, 0, large, BM_RGBTRIPLETS, 3000, NULL, 0 ),
           "error %u", last_error );
    for (i = 0; i < 2000; i++)
        CHECK( abs( large[3 * i] - copy[4 * i] ) <= 1 && abs( large[3 * i + 2] - copy[4 * i + 2] ) <= 1, "pixel %u", i );

    last_error = 0;
    CHECK( !TranslateBitmapBits( transform, source, BM_KYMCQUADS, 1, 1, 0, target, BM_RGBTRIPLETS, 0, NULL, 0 ) &&
           last_error == ERROR_COLORSPACE_MISMATCH, "error %u", last_error );
    CHECK( !TranslateBitmapBits( transform, source, 0x999, 1, 1, 0, target, BM_RGBTRIPLETS, 0, NULL, 0 ) &&
           last_error == ERROR_INVALID_PARAMETER, "error %u", last_error );
    memset( target, 0xee, sizeof(target) );
    CHECK( !TranslateBitmapBits( transform, source, BM_RGBTRIPLETS, 2, 3, 0, target, BM_RGBTRIPLETS, 0, cancel, 2 ) &&
           last_error == ERROR_CANCELLED, "error %u", last_error );
    CHECK( target[8] != 0xee && target[16] == 0xee, "the callback did not stop after the second row" );

    CHECK( GetCMMInfo( transform, CMM_IDENT ) == CMM_WINDOWS_DEFAULT, "identity" );
    CHECK( DeleteColorTransform( transform ) && !DeleteColorTransform( transform ), "delete" );
    CHECK( last_error == ERROR_INVALID_TRANSFORM, "error %u", last_error );
}

static void test_gamut( void )
{
    LOGCOLORSPACEW space = wide_space();
    HPROFILE srgb = open_srgb();
    HTRANSFORM transform = CreateColorTransformW( &space, srgb, NULL, 0 ), wcs;
    COLOR colors[4] = { { .rgb = { 0x8000, 0x8000, 0x8000 } }, { .rgb = { 0, 0xffff, 0 } },
                        { .rgb = { 0x4000, 0xffff, 0x4000 } }, { .rgb = { 0xffff, 0xffff, 0xffff } } }, out[4];
    BYTE green[3] = { 0, 255, 0 }, result[4] = { 9, 9, 9, 9 };
    float real[3] = { 0.5f, 0.5f, 0.5f }, real_out[3];

    CHECK( transform != NULL, "error %u", last_error );
    if (!transform) return;
    CHECK( CheckColors( transform, colors, 4, COLOR_RGB, result ), "error %u", last_error );
    CHECK( !result[0] && !result[3], "gray %u, white %u", result[0], result[3] );
    CHECK( result[1] > 5 && result[2] && result[1] >= result[2], "green %u, lighter green %u", result[1], result[2] );
    CHECK( CheckBitmapBits( transform, green, BM_BGRTRIPLETS, 1, 1, 0, result, NULL, 0 ) && result[0] == result[1],
           "bitmap %u, color %u", result[0], result[1] );

    CHECK( TranslateColors( transform, colors, 4, COLOR_RGB, out, COLOR_RGB ), "error %u", last_error );
    CHECK( out[1].rgb.red == 0 && out[1].rgb.green > 0xfe00, "green became %04x %04x %04x", out[1].rgb.red,
           out[1].rgb.green, out[1].rgb.blue );
    CHECK( out[3].rgb.red > 0xff00 && out[3].rgb.green > 0xff00 && out[3].rgb.blue > 0xff00, "white became %04x %04x %04x",
           out[3].rgb.red, out[3].rgb.green, out[3].rgb.blue );
    CHECK( !TranslateColors( transform, colors, 1, COLOR_CMYK, out, COLOR_RGB ) && last_error == ERROR_COLORSPACE_MISMATCH,
           "error %u", last_error );
    CHECK( !WcsTranslateColors( transform, 1, 3, COLOR_FLOAT, 12, real, 3, COLOR_FLOAT, 12, real_out ),
           "an ICC transform was accepted" );
    DeleteColorTransform( transform );

    space = (LOGCOLORSPACEW){ .lcsCSType = LCS_sRGB };
    wcs = CreateColorTransformW( &space, srgb, NULL, WCS_ALWAYS );
    CHECK( WcsTranslateColors( wcs, 1, 3, COLOR_FLOAT, 12, real, 3, COLOR_FLOAT, 12, real_out ) &&
           real_out[1] > 0.499f && real_out[1] < 0.501f, "error %u, %f", last_error, real_out[1] );
    CHECK( !WcsTranslateColors( wcs, 2, 3, COLOR_FLOAT, 12, real, 3, COLOR_FLOAT, 12, real_out ), "short buffer" );
    CHECK( WcsCheckColors( wcs, 1, 3, COLOR_FLOAT, 12, real, result ) && !result[0], "result %u", result[0] );
    DeleteColorTransform( wcs );

    transform = CreateColorTransformW( &space, srgb, srgb, USE_RELATIVE_COLORIMETRIC );
    CHECK( transform && TranslateColors( transform, colors, 1, COLOR_RGB, out, COLOR_RGB ) &&
           abs( out[0].rgb.green - 0x8000 ) < 0x100, "proof: %04x", out[0].rgb.green );
    DeleteColorTransform( transform );
    CloseColorProfile( srgb );
}

static void test_elements( void )
{
    static const char text[] = "0123456789";
    HPROFILE handle = open_srgb();
    struct profile *profile = (struct profile *)grab_object( handle, OBJECT_TYPE_PROFILE );
    DWORD count = get_tag_count( profile ), size;
    struct tag_entry tag, other;
    const char *data;

    CHECK( !SetColorProfileElementSize( handle, 0x6c6e7430, 0 ) && last_error == ERROR_TAG_NOT_FOUND, "error %u", last_error );
    CHECK( SetColorProfileElementSize( handle, 0x6c6e7430, 10 ), "error %u", last_error );
    CHECK( get_tag_count( profile ) == count + 1, "%u tags", get_tag_count( profile ) );
    CHECK( get_adjusted_tag( profile, 0x6c6e7430, &tag ) && tag.size == 10 && !(tag.offset & 3), "size %u", tag.size );
    CHECK( read_big( profile->data ) == profile->size, "header size" );
    size = 10;
    CHECK( set_tag_data( profile, 0x6c6e7430, 0, text, &size ), "data" );

    CHECK( SetColorProfileElementReference( handle, 0x6c6e7431, 0x6c6e7430 ), "error %u", last_error );
    get_adjusted_tag( profile, 0x6c6e7430, &tag );
    get_adjusted_tag( profile, 0x6c6e7431, &other );
    CHECK( tag.offset == other.offset && tag.size == other.size, "the data is not shared" );
    CHECK( !SetColorProfileElementReference( handle, 0x6c6e7431, 0x6c6e7430 ) && last_error == ERROR_DUPLICATE_TAG,
           "error %u", last_error );
    CHECK( !SetColorProfileElementReference( handle, 0x6c6e7432, 0x6c6e7433 ) && last_error == ERROR_TAG_NOT_FOUND,
           "error %u", last_error );

    CHECK( SetColorProfileElementSize( handle, 0x6c6e7430, 14 ), "error %u", last_error );
    get_adjusted_tag( profile, 0x6c6e7430, &tag );
    get_adjusted_tag( profile, 0x6c6e7431, &other );
    data = profile->data;
    CHECK( tag.offset != other.offset && tag.size == 14 && other.size == 10, "still shared" );
    CHECK( !memcmp( data + tag.offset, "0123456789\0\0\0", 14 ), "the new end is not zero" );
    CHECK( !memcmp( data + other.offset, text, 10 ), "the reference lost its data" );

    SetColorProfileElementReference( handle, 0x6c6e7432, 0x6c6e7431 );
    CHECK( SetColorProfileElementSize( handle, 0x6c6e7431, 0 ), "error %u", last_error );
    CHECK( !get_adjusted_tag( profile, 0x6c6e7431, &other ), "the tag is still there" );
    CHECK( get_adjusted_tag( profile, 0x6c6e7432, &other ) && !memcmp( profile->data + other.offset, text, 10 ),
           "the data went away with one of its names" );
    CHECK( cmsIsMatrixShaper( profile->cmsprofile ), "the profile no longer works" );

    profile->access = PROFILE_READ;
    CHECK( !SetColorProfileElementSize( handle, 0x6c6e7430, 0 ) && last_error == ERROR_ACCESS_DENIED, "error %u", last_error );
    release_object( &profile->hdr );
    CloseColorProfile( handle );
}

static void test_named( void )
{
    HPROFILE handles[2] = { open_named(), open_srgb() };
    COLOR_NAME names[2] = { "Blue", "Red" }, back[2];
    DWORD indexes[2] = { 0 }, intent = INTENT_RELATIVE_COLORIMETRIC;
    NAMED_PROFILE_INFO info;
    HTRANSFORM transform;
    COLOR color, out;

    CHECK( GetNamedProfileInfo( handles[0], &info ), "error %u", last_error );
    CHECK( info.dwCount == 2 && info.dwCountDevCoordinates == 4 && !strcmp( info.szPrefix, "LNT " ) &&
           !strcmp( info.szSuffix, " C" ), "%u colors, prefix %s", info.dwCount, info.szPrefix );
    CHECK( !GetNamedProfileInfo( handles[1], &info ), "sRGB has named colors" );
    CHECK( ConvertColorNameToIndex( handles[0], names, indexes, 2 ) && indexes[0] == 2 && indexes[1] == 1, "%u %u",
           indexes[0], indexes[1] );
    CHECK( ConvertIndexToColorName( handles[0], indexes, back, 2 ) && !strcmp( back[0], "Blue" ), "%s", back[0] );
    indexes[1] = 3;
    CHECK( !ConvertIndexToColorName( handles[0], indexes, back, 2 ) && last_error == ERROR_INVALID_COLORINDEX, "error %u",
           last_error );
    strcpy( names[0], "Green" );
    CHECK( !ConvertColorNameToIndex( handles[0], names, indexes, 2 ), "green was found" );

    transform = CreateMultiProfileTransform( handles, 2, &intent, 1, 0, 0 );
    CHECK( transform != NULL, "error %u", last_error );
    color.named.dwIndex = 1;
    CHECK( transform && TranslateColors( transform, &color, 1, COLOR_NAMED, &out, COLOR_RGB ) && out.rgb.red > out.rgb.blue &&
           out.rgb.red > out.rgb.green, "error %u: %04x %04x %04x", last_error, out.rgb.red, out.rgb.green, out.rgb.blue );
    if (transform) DeleteColorTransform( transform );
    CloseColorProfile( handles[0] );
    CloseColorProfile( handles[1] );
}

static void test_creation( void )
{
    LOGCOLORSPACEW space = wide_space();
    HPROFILE handles[2], link;
    DWORD intents[2] = { INTENT_PERCEPTUAL, INTENT_PERCEPTUAL }, size = 0, needed;
    HTRANSFORM transform;
    COLOR color = { .rgb = { 0x2000, 0x9000, 0x5000 } }, direct, linked;
    BYTE *data, *text;
    BOOL binary = TRUE;

    CHECK( CreateProfileFromLogColorSpaceW( &space, &data ), "error %u", last_error );
    CHECK( read_big( data + 12 ) == CLASS_MONITOR && read_big( data + 16 ) == SPACE_RGB && data[8] == 2, "header" );
    handles[0] = open_memory( data, read_big( data ) );
    GlobalFree( data );
    handles[1] = open_srgb();
    CHECK( handles[0] != NULL, "the new profile does not open" );

    space.lcsFilename[0] = 'x';
    CHECK( !CreateProfileFromLogColorSpaceW( &space, &data ) && !data && last_error == ERROR_INVALID_PARAMETER, "error %u",
           last_error );
    space = (LOGCOLORSPACEW){ 0 };
    CHECK( !CreateProfileFromLogColorSpaceW( &space, &data ) && last_error == ERROR_INVALID_PARAMETER, "error %u", last_error );

    transform = CreateMultiProfileTransform( handles, 2, intents, 2, 0, 0 );
    CHECK( transform && TranslateColors( transform, &color, 1, COLOR_RGB, &direct, COLOR_RGB ), "error %u", last_error );
    DeleteColorTransform( transform );
    CHECK( CreateDeviceLinkProfile( handles, 2, intents, 2, 0, &data, 0 ), "error %u", last_error );
    CHECK( read_big( data + 12 ) == CLASS_LINK, "class %08x", read_big( data + 12 ) );
    link = open_memory( data, read_big( data ) );
    GlobalFree( data );
    transform = CreateMultiProfileTransform( &link, 1, intents, 1, 0, 0 );
    CHECK( transform && TranslateColors( transform, &color, 1, COLOR_RGB, &linked, COLOR_RGB ), "error %u", last_error );
    CHECK( abs( direct.rgb.red - linked.rgb.red ) < 0x300 && abs( direct.rgb.green - linked.rgb.green ) < 0x300,
           "direct %04x %04x, linked %04x %04x", direct.rgb.red, direct.rgb.green, linked.rgb.red, linked.rgb.green );
    if (transform) DeleteColorTransform( transform );
    CHECK( !CreateMultiProfileTransform( handles, 1, intents, 1, 0, 0 ), "one device profile gave a transform" );
    CHECK( !CreateMultiProfileTransform( handles, 11, intents, 1, 0, 0 ), "11 profiles were accepted" );
    CloseColorProfile( link );

    CHECK( GetPS2ColorSpaceArray( handles[1], INTENT_PERCEPTUAL, CSA_ABC, NULL, &size, &binary ) && size, "error %u",
           last_error );
    text = calloc( 1, size + 1 );
    needed = size;
    CHECK( GetPS2ColorSpaceArray( handles[1], INTENT_PERCEPTUAL, CSA_ABC, text, &size, &binary ) && size == needed && !binary &&
           strstr( (char *)text, "/CIEBasedABC" ), "error %u, %u of %u", last_error, size, needed );
    size = needed - 1;
    CHECK( !GetPS2ColorSpaceArray( handles[1], INTENT_PERCEPTUAL, CSA_ABC, text, &size, &binary ) &&
           last_error == ERROR_INSUFFICIENT_BUFFER && size == needed, "error %u", last_error );
    CHECK( !GetPS2ColorSpaceArray( handles[1], INTENT_PERCEPTUAL, CSA_CMYK, NULL, &size, &binary ), "RGB as CMYK" );
    free( text );
    CHECK( GetPS2ColorRenderingDictionary( handles[1], INTENT_PERCEPTUAL, NULL, &size, &binary ), "error %u", last_error );
    text = calloc( 1, size + 1 );
    CHECK( GetPS2ColorRenderingDictionary( handles[1], INTENT_PERCEPTUAL, text, &size, &binary ) &&
           strstr( (char *)text, "/ColorRenderingType 1" ) && !strstr( (char *)text, "setcolorrendering" ), "error %u",
           last_error );
    free( text );
    CloseColorProfile( handles[0] );
    CloseColorProfile( handles[1] );
}

static void write_big( void *data, DWORD value )
{
    value = RtlUlongByteSwap( value );
    memcpy( data, &value, sizeof(value) );
}

/* Tables that lie about counts, places and sizes, as a tag that overlaps the table can write them into an open profile. */
static void test_crafted( void )
{
    static const DWORD counts[] = { 0xffffffff, 0x80000000, 0x15555556, 0x2aaaaaab, 1000000 };
    static const DWORD places[][2] =
    {
        { 0xffffffff, 1 }, { 1, 0xffffffff }, { 0xfffffff0, 0x20 }, { 0x80000000, 0x80000000 }
    };
    HPROFILE handle = open_named();
    struct profile *profile = (struct profile *)grab_object( handle, OBJECT_TYPE_PROFILE );
    DWORD count = get_tag_count( profile ), size = profile->size, i, j;
    struct tag_entry tag, colors;
    NAMED_PROFILE_INFO info;
    COLOR_NAME name = "Red";
    DWORD index;
    BYTE *copy = malloc( size ), *entry;

    memcpy( copy, profile->data, size );
    CHECK( count && get_adjusted_tag( profile, 0x6e636c32, &colors ), "no named colors" );

    for (i = 0; i < ARRAY_SIZE(counts); i++)
    {
        write_big( profile->data + 128, counts[i] );
        CHECK( !get_tag_count( profile ), "count %#x was accepted", counts[i] );
        CHECK( !get_tag_entry( profile, 1, &tag ), "count %#x: entry", counts[i] );
        CHECK( !SetColorProfileElementSize( handle, 0x6c6e7430, 8 ) && last_error == ERROR_INVALID_PROFILE, "error %u",
               last_error );
        CHECK( !SetColorProfileElementReference( handle, 0x6c6e7430, 0x6e636c32 ) && last_error == ERROR_INVALID_PROFILE,
               "error %u", last_error );
    }
    memcpy( profile->data, copy, size );

    for (i = 0; i < ARRAY_SIZE(places); i++)
    {
        for (j = 0; j < count; j++)
        {
            entry = (BYTE *)profile->data + 132 + 12 * j;
            write_big( entry + 4, places[i][0] );
            write_big( entry + 8, places[i][1] );
        }
        CHECK( !get_tag_entry( profile, 1, &tag ) && !get_adjusted_tag( profile, 0x6e636c32, &tag ), "place %u", i );
        CHECK( !GetNamedProfileInfo( handle, &info ), "place %u: named colors", i );
        CHECK( !SetColorProfileElementSize( handle, 0x6c6e7430, 8 ) && last_error == ERROR_INVALID_PROFILE, "error %u",
               last_error );
    }
    memcpy( profile->data, copy, size );

    write_big( profile->data + colors.offset + 12, 0xffffffff );
    CHECK( !GetNamedProfileInfo( handle, &info ), "color count" );
    CHECK( !ConvertColorNameToIndex( handle, &name, &index, 1 ), "color count" );
    write_big( profile->data + colors.offset + 12, 2 );
    write_big( profile->data + colors.offset + 16, 0x7fffffff );
    CHECK( !GetNamedProfileInfo( handle, &info ), "coordinate count" );
    memcpy( profile->data, copy, size );

    for (i = 0; i < 132; i++)
    {
        char *data = profile->data;

        profile->data = malloc( i ? i : 1 );
        memcpy( profile->data, data, i );
        profile->size = i;
        CHECK( !get_tag_count( profile ) && !SetColorProfileElementSize( handle, 0x6c6e7430, 8 ), "%u bytes", i );
        free( profile->data );
        profile->data = data;
        profile->size = size;
    }
    CHECK( GetNamedProfileInfo( handle, &info ) && info.dwCount == 2, "the profile no longer works" );
    CHECK( !SetColorProfileElementSize( handle, 0x6c6e7430, 0xffffffff ) && last_error == ERROR_NOT_ENOUGH_MEMORY, "error %u",
           last_error );
    free( copy );
    release_object( &profile->hdr );
    CloseColorProfile( handle );
}

static void test_damaged( void )
{
    unsigned int round, state = 4711, i, opened = 0;
    BYTE *data;

    for (round = 0; round < 500; round++)
    {
        HPROFILE handle, srgb;
        HPROFILE pair[2];
        DWORD intent = round & 3, size, tag;
        NAMED_PROFILE_INFO info;
        COLOR_NAME name = "Red";
        struct profile *profile;

        srgb = round & 1 ? open_named() : open_srgb();
        profile = (struct profile *)grab_object( srgb, OBJECT_TYPE_PROFILE );
        size = profile->size;
        data = malloc( size );
        memcpy( data, profile->data, size );
        release_object( &profile->hdr );
        CloseColorProfile( srgb );
        for (i = 0; i < 3; i++)
        {
            state = state * 1664525 + 1013904223;
            data[128 + (state >> 8) % (min( size, 600 ) - 128)] = state >> 24;
        }
        if ((handle = open_memory( data, size )))
        {
            opened++;
            profile = (struct profile *)grab_object( handle, OBJECT_TYPE_PROFILE );
            tag = read_big( profile->data + 132 );
            release_object( &profile->hdr );
            GetNamedProfileInfo( handle, &info );
            ConvertColorNameToIndex( handle, &name, &intent, 1 );
            intent = round & 3;
            SetColorProfileElementReference( handle, 0x6c6e7431, tag );
            SetColorProfileElementSize( handle, tag, round % 300 );
            pair[0] = handle;
            pair[1] = open_srgb();
            srgb = CreateMultiProfileTransform( pair, 2, &intent, 1, 0, 0 );
            if (srgb) DeleteColorTransform( srgb );
            CloseColorProfile( pair[1] );
            CloseColorProfile( handle );
        }
        free( data );
    }
    CHECK( opened > 50, "only %u damaged profiles were opened", opened );
}

int main( void )
{
    test_formats();
    test_bitmaps();
    test_gamut();
    test_elements();
    test_named();
    test_creation();
    test_crafted();
    test_damaged();
    printf( "%u checks, %u failures\n", checks, failures );
    return failures != 0;
}
