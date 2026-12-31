/*
 * PROJECT:     LiberNT color management
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Channels of the bitmap and color formats
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#ifndef _MSCMS_PIXELS_H_
#define _MSCMS_PIXELS_H_

#define MAX_PIXEL_CHANNELS 8

enum pixel_space
{
    PIXEL_ANY,
    PIXEL_GRAY,
    PIXEL_RGB,
    PIXEL_XYZ,
    PIXEL_YXY,
    PIXEL_LAB,
    PIXEL_CMYK,
    PIXEL_NAMED
};

struct pixel_format
{
    unsigned short format;
    unsigned char space;
    unsigned char channels;
    unsigned char bytes;
    unsigned char layout;
    unsigned char place[MAX_PIXEL_CHANNELS]; /* of every channel: first byte, or first bit in packed formats */
};

const struct pixel_format *find_pixel_format( unsigned int format );
int has_extra_byte( const struct pixel_format *format );
/* The values have 16 bits per channel, in the order of the color space. */
void read_pixels( const struct pixel_format *format, const unsigned char *pixels, unsigned short *values,
                  unsigned int count );
void write_pixels( const struct pixel_format *format, unsigned char *pixels, const unsigned short *values,
                   unsigned int count );

enum pixel_space get_color_space( unsigned int type, unsigned int *channels );
void read_color( unsigned int type, const void *color, unsigned short *values );
void write_color( unsigned int type, void *color, const unsigned short *values );

/* Color data types of the Wcs functions. get_data_size returns 0 for unknown types. */
unsigned int get_data_size( unsigned int type );
void read_data( unsigned int type, const void *data, unsigned short *values, unsigned int count );
void write_data( unsigned int type, void *data, const unsigned short *values, unsigned int count );

#endif /* _MSCMS_PIXELS_H_ */
