/*
 * PROJECT:     LiberNT color management
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Channels of the bitmap and color formats
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <string.h>

#include "windef.h"
#include "winbase.h"
#include "wingdi.h"
#include "winuser.h"
#include "icm.h"

#include "pixels.h"

enum pixel_layout
{
    LAYOUT_BYTES,
    LAYOUT_WORDS,
    LAYOUT_555,
    LAYOUT_555_SWAPPED,
    LAYOUT_565,
    LAYOUT_10,
    LAYOUT_INDEX
};

static const struct pixel_format formats[] =
{
    { BM_GRAY,         PIXEL_GRAY,  1, 1, LAYOUT_BYTES, { 0 } },
    { BM_16b_GRAY,     PIXEL_GRAY,  1, 2, LAYOUT_WORDS, { 0 } },
    { BM_x555RGB,      PIXEL_RGB,   3, 2, LAYOUT_555,   { 10, 5, 0 } },
    { BM_x555XYZ,      PIXEL_XYZ,   3, 2, LAYOUT_555,   { 10, 5, 0 } },
    { BM_x555Yxy,      PIXEL_YXY,   3, 2, LAYOUT_555,   { 10, 5, 0 } },
    { BM_x555Lab,      PIXEL_LAB,   3, 2, LAYOUT_555,   { 10, 5, 0 } },
    { BM_x555G3CH,     PIXEL_ANY,   3, 2, LAYOUT_555_SWAPPED, { 10, 5, 0 } },
    { BM_565RGB,       PIXEL_RGB,   3, 2, LAYOUT_565,   { 11, 5, 0 } },
    { BM_RGBTRIPLETS,  PIXEL_RGB,   3, 3, LAYOUT_BYTES, { 2, 1, 0 } },
    { BM_BGRTRIPLETS,  PIXEL_RGB,   3, 3, LAYOUT_BYTES, { 0, 1, 2 } },
    { BM_XYZTRIPLETS,  PIXEL_XYZ,   3, 3, LAYOUT_BYTES, { 0, 1, 2 } },
    { BM_YxyTRIPLETS,  PIXEL_YXY,   3, 3, LAYOUT_BYTES, { 0, 1, 2 } },
    { BM_LabTRIPLETS,  PIXEL_LAB,   3, 3, LAYOUT_BYTES, { 0, 1, 2 } },
    { BM_G3CHTRIPLETS, PIXEL_ANY,   3, 3, LAYOUT_BYTES, { 0, 1, 2 } },
    { BM_xRGBQUADS,    PIXEL_RGB,   3, 4, LAYOUT_BYTES, { 2, 1, 0 } },
    { BM_xBGRQUADS,    PIXEL_RGB,   3, 4, LAYOUT_BYTES, { 0, 1, 2 } },
    { BM_xG3CHQUADS,   PIXEL_ANY,   3, 4, LAYOUT_BYTES, { 0, 1, 2 } },
    { BM_CMYKQUADS,    PIXEL_CMYK,  4, 4, LAYOUT_BYTES, { 3, 2, 1, 0 } },
    { BM_KYMCQUADS,    PIXEL_CMYK,  4, 4, LAYOUT_BYTES, { 0, 1, 2, 3 } },
    { BM_10b_RGB,      PIXEL_RGB,   3, 4, LAYOUT_10,    { 20, 10, 0 } },
    { BM_10b_XYZ,      PIXEL_XYZ,   3, 4, LAYOUT_10,    { 20, 10, 0 } },
    { BM_10b_Yxy,      PIXEL_YXY,   3, 4, LAYOUT_10,    { 20, 10, 0 } },
    { BM_10b_Lab,      PIXEL_LAB,   3, 4, LAYOUT_10,    { 20, 10, 0 } },
    { BM_10b_G3CH,     PIXEL_ANY,   3, 4, LAYOUT_10,    { 20, 10, 0 } },
    { BM_16b_RGB,      PIXEL_RGB,   3, 6, LAYOUT_WORDS, { 0, 2, 4 } },
    { BM_16b_XYZ,      PIXEL_XYZ,   3, 6, LAYOUT_WORDS, { 0, 2, 4 } },
    { BM_16b_Yxy,      PIXEL_YXY,   3, 6, LAYOUT_WORDS, { 0, 2, 4 } },
    { BM_16b_Lab,      PIXEL_LAB,   3, 6, LAYOUT_WORDS, { 0, 2, 4 } },
    { BM_16b_G3CH,     PIXEL_ANY,   3, 6, LAYOUT_WORDS, { 4, 2, 0 } },
    { BM_5CHANNEL,     PIXEL_ANY,   5, 5, LAYOUT_BYTES, { 0, 1, 2, 3, 4 } },
    { BM_6CHANNEL,     PIXEL_ANY,   6, 6, LAYOUT_BYTES, { 0, 1, 2, 3, 4, 5 } },
    { BM_7CHANNEL,     PIXEL_ANY,   7, 7, LAYOUT_BYTES, { 0, 1, 2, 3, 4, 5, 6 } },
    { BM_8CHANNEL,     PIXEL_ANY,   8, 8, LAYOUT_BYTES, { 0, 1, 2, 3, 4, 5, 6, 7 } },
    { BM_NAMED_INDEX,  PIXEL_NAMED, 1, 4, LAYOUT_INDEX, { 0 } },
};

const struct pixel_format *find_pixel_format( unsigned int format )
{
    unsigned int i;

    for (i = 0; i < sizeof(formats) / sizeof(formats[0]); i++)
        if (formats[i].format == format) return &formats[i];
    return NULL;
}

int has_extra_byte( const struct pixel_format *format )
{
    return format->layout == LAYOUT_BYTES && format->channels == 3 && format->bytes == 4;
}

static unsigned int channel_limit( const struct pixel_format *format, unsigned int channel )
{
    if (format->layout == LAYOUT_10) return 1023;
    return format->layout == LAYOUT_565 && channel == 1 ? 63 : 31;
}

static unsigned int read_index( unsigned int index )
{
    /* named colors count from 1; the largest value is no color of any profile */
    return index && index < 0x10000 ? index - 1 : 0xffff;
}

void read_pixels( const struct pixel_format *format, const unsigned char *pixels, unsigned short *values,
                  unsigned int count )
{
    unsigned int i;

    for (; count; count--, pixels += format->bytes)
    {
        unsigned int packed = 0;

        if (format->layout == LAYOUT_INDEX)
        {
            *values++ = read_index( pixels[0] | pixels[1] << 8 | pixels[2] << 16 | (unsigned int)pixels[3] << 24 );
            continue;
        }
        if (format->layout == LAYOUT_555_SWAPPED)
            packed = pixels[0] << 8 | pixels[1];
        else if (format->layout >= LAYOUT_555)
        {
            packed = pixels[0] | pixels[1] << 8;
            if (format->bytes == 4) packed |= pixels[2] << 16 | (unsigned int)pixels[3] << 24;
        }

        for (i = 0; i < format->channels; i++)
        {
            unsigned int place = format->place[i];

            if (format->layout == LAYOUT_BYTES)
                *values++ = pixels[place] * 257;
            else if (format->layout == LAYOUT_WORDS)
                *values++ = pixels[place] | pixels[place + 1] << 8;
            else
            {
                unsigned int limit = channel_limit( format, i );

                *values++ = ((packed >> place & limit) * 65535 + limit / 2) / limit;
            }
        }
    }
}

void write_pixels( const struct pixel_format *format, unsigned char *pixels, const unsigned short *values,
                   unsigned int count )
{
    unsigned int i;

    for (; count; count--, pixels += format->bytes)
    {
        unsigned int packed = 0;

        for (i = 0; i < format->channels; i++, values++)
        {
            unsigned int place = format->place[i];

            if (format->layout == LAYOUT_BYTES)
                pixels[place] = (*values * 255u + 32767) / 65535;
            else if (format->layout == LAYOUT_WORDS)
            {
                pixels[place] = *values & 0xff;
                pixels[place + 1] = *values >> 8;
            }
            else if (format->layout == LAYOUT_INDEX)
                packed = *values + 1u;
            else
                packed |= (*values * channel_limit( format, i ) + 32767) / 65535 << place;
        }
        if (format->layout == LAYOUT_555_SWAPPED)
        {
            pixels[0] = packed >> 8;
            pixels[1] = packed & 0xff;
        }
        else if (format->layout >= LAYOUT_555)
            for (i = 0; i < format->bytes; i++) pixels[i] = packed >> 8 * i & 0xff;
    }
}

enum pixel_space get_color_space( unsigned int type, unsigned int *channels )
{
    *channels = 3;
    switch (type)
    {
    case COLOR_GRAY:
        *channels = 1;
        return PIXEL_GRAY;
    case COLOR_RGB:
        return PIXEL_RGB;
    case COLOR_XYZ:
        return PIXEL_XYZ;
    case COLOR_Yxy:
        return PIXEL_YXY;
    case COLOR_Lab:
        return PIXEL_LAB;
    case COLOR_3_CHANNEL:
        return PIXEL_ANY;
    case COLOR_CMYK:
        *channels = 4;
        return PIXEL_CMYK;
    case COLOR_5_CHANNEL:
    case COLOR_6_CHANNEL:
    case COLOR_7_CHANNEL:
    case COLOR_8_CHANNEL:
        *channels = type - COLOR_5_CHANNEL + 5;
        return PIXEL_ANY;
    case COLOR_NAMED:
        *channels = 1;
        return PIXEL_NAMED;
    default:
        *channels = 0;
        return PIXEL_ANY;
    }
}

void read_color( unsigned int type, const void *color, unsigned short *values )
{
    const COLOR *source = color;
    unsigned int channels, i;

    get_color_space( type, &channels );
    if (type == COLOR_NAMED)
        *values = read_index( source->named.dwIndex );
    else if (channels > 4)
        for (i = 0; i < channels; i++) values[i] = source->hifi.channel[i] * 257;
    else
        memcpy( values, source, channels * sizeof(*values) );
}

void write_color( unsigned int type, void *color, const unsigned short *values )
{
    COLOR *target = color;
    unsigned int channels, i;

    get_color_space( type, &channels );
    if (type == COLOR_NAMED)
        target->named.dwIndex = *values + 1u;
    else if (channels > 4)
        for (i = 0; i < channels; i++) target->hifi.channel[i] = (values[i] * 255u + 32767) / 65535;
    else
        memcpy( target, values, channels * sizeof(*values) );
}

unsigned int get_data_size( unsigned int type )
{
    switch (type)
    {
    case COLOR_BYTE:
        return 1;
    case COLOR_WORD:
    case COLOR_S2DOT13FIXED:
        return 2;
    case COLOR_FLOAT:
        return 4;
    default:
        return 0;
    }
}

static unsigned short from_unit( float value )
{
    if (!(value > 0)) return 0;
    return value >= 1 ? 65535 : (unsigned short)(value * 65535 + 0.5f);
}

void read_data( unsigned int type, const void *data, unsigned short *values, unsigned int count )
{
    const unsigned char *source = data;
    unsigned int i;

    for (i = 0; i < count; i++)
    {
        float real;
        short fixed;

        switch (type)
        {
        case COLOR_BYTE:
            values[i] = source[i] * 257;
            break;
        case COLOR_WORD:
            memcpy( &values[i], source + 2 * i, 2 );
            break;
        case COLOR_S2DOT13FIXED:
            memcpy( &fixed, source + 2 * i, 2 );
            values[i] = from_unit( fixed / 8192.0f );
            break;
        case COLOR_FLOAT:
            memcpy( &real, source + 4 * i, 4 );
            values[i] = from_unit( real );
            break;
        }
    }
}

void write_data( unsigned int type, void *data, const unsigned short *values, unsigned int count )
{
    unsigned char *target = data;
    unsigned int i;

    for (i = 0; i < count; i++)
    {
        float real = values[i] / 65535.0f;
        short fixed = (short)(real * 8192 + 0.5f);

        switch (type)
        {
        case COLOR_BYTE:
            target[i] = (values[i] * 255u + 32767) / 65535;
            break;
        case COLOR_WORD:
            memcpy( target + 2 * i, &values[i], 2 );
            break;
        case COLOR_S2DOT13FIXED:
            memcpy( target + 2 * i, &fixed, 2 );
            break;
        case COLOR_FLOAT:
            memcpy( target + 4 * i, &real, 4 );
            break;
        }
    }
}
