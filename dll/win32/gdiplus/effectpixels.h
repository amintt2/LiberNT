/*
 * PROJECT:     LiberNT GDI+
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Pixel arithmetic of the GDI+ effects and of the color reduction
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#ifndef _EFFECTPIXELS_H_
#define _EFFECTPIXELS_H_

/* Images are rows of blue, green, red, alpha bytes without padding, alpha not multiplied into the colors. */

#define EFFECT_MAX_RADIUS 255

enum effect_channel
{
    EFFECT_BLUE,
    EFFECT_GREEN,
    EFFECT_RED,
    EFFECT_ALPHA,
    EFFECT_CHANNELS
};

/* values are the CurveAdjustments of gdipluseffects.h */
enum effect_curve
{
    EFFECT_CURVE_EXPOSURE,
    EFFECT_CURVE_DENSITY,
    EFFECT_CURVE_CONTRAST,
    EFFECT_CURVE_HIGHLIGHT,
    EFFECT_CURVE_SHADOW,
    EFFECT_CURVE_MIDTONE,
    EFFECT_CURVE_WHITE_SATURATION,
    EFFECT_CURVE_BLACK_SATURATION
};

enum effect_dither
{
    EFFECT_DITHER_NONE,
    EFFECT_DITHER_ORDERED,
    EFFECT_DITHER_SPIRAL,
    EFFECT_DITHER_DUAL_SPIRAL,
    EFFECT_DITHER_ERROR_DIFFUSION
};

struct effect_levels
{
    int red, green, blue; /* number of evenly spaced levels per channel */
    int gray;             /* the three channels take the level of the luminance */
};

/* 0 when there is not enough memory */
int effect_blur(const unsigned char *src, int src_width, int src_height, int radius,
    int left, int top, int width, int height, unsigned char *dst);
void effect_sharpen(const unsigned char *src, const unsigned char *blurred, size_t count, float amount,
    unsigned char *dst);
void effect_red_eye(unsigned char *bits, size_t count);
void effect_tint(unsigned char *bits, size_t count, int hue, int amount);
void effect_hsl(unsigned char *bits, size_t count, int hue, int saturation, int lightness);
void effect_matrix(unsigned char *bits, size_t count, const float matrix[5][5]);

void effect_lut_brightness(unsigned char lut[EFFECT_CHANNELS][256], int brightness, int contrast);
void effect_lut_balance(unsigned char lut[EFFECT_CHANNELS][256], int red, int green, int blue);
void effect_lut_levels(unsigned char lut[EFFECT_CHANNELS][256], int highlight, int midtone, int shadow);
/* channel: 0 for all colors, 1 red, 2 green, 3 blue */
void effect_lut_curve(unsigned char lut[EFFECT_CHANNELS][256], enum effect_curve curve, int channel, int value);
void effect_apply_lut(unsigned char *bits, size_t count, unsigned char lut[EFFECT_CHANNELS][256]);

/* Reduces every color to the levels. matrix_size is 4, 8 or 16 and only used by the ordered and spiral kinds.
 * 0 when there is not enough memory. */
int effect_reduce(unsigned char *bits, int width, int height, enum effect_dither dither, int matrix_size,
    const struct effect_levels *levels);
/* Writes one palette index per pixel. Pixels with an alpha below alpha_limit take the transparent entry when
 * the palette has one. palette entries are 0xAARRGGBB. 0 when there is not enough memory. */
int effect_to_palette(const unsigned char *bits, int width, int height, int diffuse, float alpha_limit,
    const unsigned int *palette, unsigned int palette_count, unsigned char *indexes);

#endif /* _EFFECTPIXELS_H_ */
