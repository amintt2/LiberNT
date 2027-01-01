/*
 * PROJECT:     LiberNT GDI+
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Pixel arithmetic of the GDI+ effects and of the color reduction
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "effectpixels.h"

/* alpha * color * BLUR_SCALE summed over the widest box (2 * 85 + 1) fits in 32 bits */
#define BLUR_SCALE 256

static int limit_int(int value, int low, int high)
{
    return value < low ? low : value > high ? high : value;
}

static float larger(float a, float b)
{
    return a > b ? a : b;
}

static float smaller(float a, float b)
{
    return a < b ? a : b;
}

static unsigned char to_byte(float value)
{
    if (!(value > 0.0f)) return 0;
    if (value >= 255.0f) return 255;
    return (unsigned char)(value + 0.5f);
}

static void blur_row(const unsigned int *src, unsigned int *dst, int width, int half)
{
    unsigned int box = 2 * half + 1;
    int c, x;

    for (c = 0; c < EFFECT_CHANNELS; c++)
    {
        unsigned int sum = 0;

        for (x = 0; x < half && x < width; x++)
            sum += src[x * EFFECT_CHANNELS + c];
        for (x = 0; x < width; x++)
        {
            if (x + half < width) sum += src[(x + half) * EFFECT_CHANNELS + c];
            if (x - half - 1 >= 0) sum -= src[(x - half - 1) * EFFECT_CHANNELS + c];
            dst[x * EFFECT_CHANNELS + c] = (sum + half) / box;
        }
    }
}

static void blur_columns(const unsigned int *src, unsigned int *dst, unsigned int *sums, int width, int height,
    int half)
{
    size_t row = (size_t)width * EFFECT_CHANNELS, i;
    unsigned int box = 2 * half + 1;
    int y;

    memset(sums, 0, row * sizeof(*sums));
    for (y = 0; y < half && y < height; y++)
        for (i = 0; i < row; i++)
            sums[i] += src[y * row + i];

    for (y = 0; y < height; y++)
    {
        if (y + half < height)
            for (i = 0; i < row; i++)
                sums[i] += src[(y + half) * row + i];
        if (y - half - 1 >= 0)
            for (i = 0; i < row; i++)
                sums[i] -= src[(y - half - 1) * row + i];
        for (i = 0; i < row; i++)
            dst[y * row + i] = (sums[i] + half) / box;
    }
}

/* Three box filters whose radii add up to the radius come close to a Gaussian kernel of that radius. */
int effect_blur(const unsigned char *src, int src_width, int src_height, int radius,
    int left, int top, int width, int height, unsigned char *dst)
{
    int half[3], canvas_width, canvas_height, x, y, pass;
    unsigned int *from, *to, *sums;
    size_t row;

    radius = limit_int(radius, 0, EFFECT_MAX_RADIUS);
    half[0] = radius / 3;
    half[1] = (radius - half[0]) / 2;
    half[2] = radius - half[0] - half[1];

    canvas_width = width + 2 * radius;
    canvas_height = height + 2 * radius;
    row = (size_t)canvas_width * EFFECT_CHANNELS;
    if (row > (size_t)-1 / sizeof(*from) / canvas_height) return 0;

    from = calloc(canvas_height, row * sizeof(*from));
    to = malloc(canvas_height * row * sizeof(*to));
    sums = malloc(row * sizeof(*sums));
    if (!from || !to || !sums)
    {
        free(from);
        free(to);
        free(sums);
        return 0;
    }

    for (y = 0; y < canvas_height; y++)
    {
        int src_y = y + top - radius;

        if (src_y < 0 || src_y >= src_height) continue;
        for (x = 0; x < canvas_width; x++)
        {
            int src_x = x + left - radius;
            const unsigned char *pixel;
            unsigned int *out = from + y * row + (size_t)x * EFFECT_CHANNELS, weight;

            if (src_x < 0 || src_x >= src_width) continue;
            pixel = src + ((size_t)src_y * src_width + src_x) * EFFECT_CHANNELS;
            weight = pixel[EFFECT_ALPHA] * BLUR_SCALE;
            out[EFFECT_BLUE] = pixel[EFFECT_BLUE] * weight;
            out[EFFECT_GREEN] = pixel[EFFECT_GREEN] * weight;
            out[EFFECT_RED] = pixel[EFFECT_RED] * weight;
            out[EFFECT_ALPHA] = 255 * weight;
        }
    }

    for (pass = 0; pass < 3; pass++)
    {
        if (!half[pass]) continue;
        for (y = 0; y < canvas_height; y++)
            blur_row(from + y * row, to + y * row, canvas_width, half[pass]);
        blur_columns(to, from, sums, canvas_width, canvas_height, half[pass]);
    }

    for (y = 0; y < height; y++)
        for (x = 0; x < width; x++)
        {
            const unsigned int *in = from + (y + radius) * row + (size_t)(x + radius) * EFFECT_CHANNELS;
            unsigned int alpha = in[EFFECT_ALPHA];
            unsigned char *out = dst + ((size_t)y * width + x) * EFFECT_CHANNELS;
            int c;

            out[EFFECT_ALPHA] = (alpha + 255 * BLUR_SCALE / 2) / (255 * BLUR_SCALE);
            for (c = 0; c < EFFECT_ALPHA; c++)
                out[c] = out[EFFECT_ALPHA] ? to_byte(in[c] * 255.0f / alpha) : 0;
        }

    free(to);
    free(from);
    free(sums);
    return 1;
}

/* FIXME: the documentation gives the direction of the amount, not the strength of its unit */
void effect_sharpen(const unsigned char *src, const unsigned char *blurred, size_t count, float amount,
    unsigned char *dst)
{
    size_t i;
    int c;

    amount = amount < 0.0f ? 0.0f : amount > 100.0f ? 1.0f : amount / 100.0f;
    for (i = 0; i < count; i++, src += EFFECT_CHANNELS, blurred += EFFECT_CHANNELS, dst += EFFECT_CHANNELS)
    {
        for (c = 0; c < EFFECT_ALPHA; c++)
            dst[c] = to_byte(src[c] + ((float)src[c] - blurred[c]) * amount);
        dst[EFFECT_ALPHA] = src[EFFECT_ALPHA];
    }
}

/* FIXME: the documentation does not say which pixels count as red eyes */
void effect_red_eye(unsigned char *bits, size_t count)
{
    for (; count--; bits += EFFECT_CHANNELS)
    {
        int other = (bits[EFFECT_GREEN] + bits[EFFECT_BLUE]) / 2;

        if (2 * bits[EFFECT_RED] > 3 * other && bits[EFFECT_RED] - other > 32)
            bits[EFFECT_RED] = other;
    }
}

static float hue_to_channel(float low, float high, float hue)
{
    if (hue < 0.0f) hue += 360.0f;
    if (hue >= 360.0f) hue -= 360.0f;
    if (hue < 60.0f) return low + (high - low) * hue / 60.0f;
    if (hue < 180.0f) return high;
    if (hue < 240.0f) return low + (high - low) * (240.0f - hue) / 60.0f;
    return low;
}

/* hue in degrees from red over yellow and green; saturation and lightness from 0 to 1 */
static void hsl_to_color(float hue, float saturation, float lightness, float color[3])
{
    float high = lightness <= 0.5f ? lightness * (1.0f + saturation) : lightness + saturation - lightness * saturation;
    float low = 2.0f * lightness - high;

    color[EFFECT_RED] = hue_to_channel(low, high, hue + 120.0f);
    color[EFFECT_GREEN] = hue_to_channel(low, high, hue);
    color[EFFECT_BLUE] = hue_to_channel(low, high, hue - 120.0f);
}

void effect_hsl(unsigned char *bits, size_t count, int hue, int saturation, int lightness)
{
    float saturate, lighten;

    hue = limit_int(hue, -180, 180);
    saturate = limit_int(saturation, -100, 100) / 100.0f;
    lighten = limit_int(lightness, -100, 100) / 100.0f;

    for (; count--; bits += EFFECT_CHANNELS)
    {
        float r = bits[EFFECT_RED] / 255.0f, g = bits[EFFECT_GREEN] / 255.0f, b = bits[EFFECT_BLUE] / 255.0f;
        float high = larger(r, larger(g, b)), low = smaller(r, smaller(g, b)), delta = high - low;
        float l = (high + low) / 2.0f, s = 0.0f, h = 0.0f, color[3];
        int c;

        if (delta > 0.0f)
        {
            s = l <= 0.5f ? delta / (high + low) : delta / (2.0f - high - low);
            if (high == r) h = 60.0f * (g - b) / delta;
            else if (high == g) h = 120.0f + 60.0f * (b - r) / delta;
            else h = 240.0f + 60.0f * (r - g) / delta;
        }

        h = fmodf(h + hue + 720.0f, 360.0f);
        if (saturate < 0.0f) s *= 1.0f + saturate;
        else s = smaller(s * (1.0f + saturate), 1.0f);
        if (lighten < 0.0f) l *= 1.0f + lighten;
        else l += (1.0f - l) * lighten;

        hsl_to_color(h, s, l, color);
        for (c = 0; c < EFFECT_ALPHA; c++)
            bits[c] = to_byte(color[c] * 255.0f);
    }
}

/* FIXME: the documentation gives the direction of the amount, not its strength; it is a blend with the pure
 * hue of the same luminance here */
void effect_tint(unsigned char *bits, size_t count, int hue, int amount)
{
    float color[3], mean, blend;
    int c;

    /* 0 is blue and positive angles go over cyan to green */
    hsl_to_color(fmodf(240.0f - limit_int(hue, -180, 180) + 360.0f, 360.0f), 1.0f, 0.5f, color);
    mean = 0.299f * color[EFFECT_RED] + 0.587f * color[EFFECT_GREEN] + 0.114f * color[EFFECT_BLUE];
    blend = limit_int(amount, -100, 100) / 100.0f;

    for (; count--; bits += EFFECT_CHANNELS)
    {
        float luminance = 0.299f * bits[EFFECT_RED] + 0.587f * bits[EFFECT_GREEN] + 0.114f * bits[EFFECT_BLUE];
        float range = smaller(luminance, 255.0f - luminance);

        for (c = 0; c < EFFECT_ALPHA; c++)
            bits[c] = to_byte(bits[c] + (color[c] - mean) * range * blend);
    }
}

void effect_matrix(unsigned char *bits, size_t count, const float matrix[5][5])
{
    static const int order[4] = { EFFECT_RED, EFFECT_GREEN, EFFECT_BLUE, EFFECT_ALPHA };

    for (; count--; bits += EFFECT_CHANNELS)
    {
        float in[4];
        int i, j;

        for (i = 0; i < 4; i++)
            in[i] = bits[order[i]];
        for (i = 0; i < 4; i++)
        {
            float sum = matrix[4][i] * 255.0f;

            for (j = 0; j < 4; j++)
                sum += matrix[j][i] * in[j];
            bits[order[i]] = to_byte(sum);
        }
    }
}

static void lut_identity(unsigned char lut[256])
{
    int i;

    for (i = 0; i < 256; i++)
        lut[i] = i;
}

static float contrast_value(float value, int contrast)
{
    contrast = limit_int(contrast, -100, 100);
    if (contrast == 100) return value < 127.5f ? 0.0f : 255.0f;
    return 127.5f + (value - 127.5f) *
        (contrast < 0 ? (100 + contrast) / 100.0f : 100.0f / (100 - contrast));
}

/* positive values lighten, black and white stay */
static float midtone_value(float value, int midtone)
{
    return 255.0f * powf(value / 255.0f, powf(2.0f, -limit_int(midtone, -100, 100) / 50.0f));
}

/* FIXME: the documentation gives the range of brightness and contrast, not their curves */
void effect_lut_brightness(unsigned char lut[EFFECT_CHANNELS][256], int brightness, int contrast)
{
    int i;

    brightness = limit_int(brightness, -255, 255);
    for (i = 0; i < 256; i++)
        lut[EFFECT_BLUE][i] = to_byte(contrast_value(limit_int(i + brightness, 0, 255), contrast));
    memcpy(lut[EFFECT_GREEN], lut[EFFECT_BLUE], 256);
    memcpy(lut[EFFECT_RED], lut[EFFECT_BLUE], 256);
    lut_identity(lut[EFFECT_ALPHA]);
}

/* FIXME: the documentation gives the direction of the balance, not its strength; one step is one level here */
void effect_lut_balance(unsigned char lut[EFFECT_CHANNELS][256], int red, int green, int blue)
{
    int i;

    for (i = 0; i < 256; i++)
    {
        lut[EFFECT_RED][i] = limit_int(i + limit_int(red, -100, 100), 0, 255);
        lut[EFFECT_GREEN][i] = limit_int(i + limit_int(green, -100, 100), 0, 255);
        lut[EFFECT_BLUE][i] = limit_int(i + limit_int(blue, -100, 100), 0, 255);
    }
    lut_identity(lut[EFFECT_ALPHA]);
}

static float stretch_value(float value, float low, float high)
{
    if (high <= low) return value < low ? 0.0f : 255.0f;
    if (value <= low) return 0.0f;
    if (value >= high) return 255.0f;
    return (value - low) * 255.0f / (high - low);
}

void effect_lut_levels(unsigned char lut[EFFECT_CHANNELS][256], int highlight, int midtone, int shadow)
{
    float low = limit_int(shadow, 0, 100) * 2.55f, high = limit_int(highlight, 0, 100) * 2.55f;
    int i;

    for (i = 0; i < 256; i++)
        lut[EFFECT_BLUE][i] = to_byte(midtone_value(stretch_value(i, low, high), midtone));
    memcpy(lut[EFFECT_GREEN], lut[EFFECT_BLUE], 256);
    memcpy(lut[EFFECT_RED], lut[EFFECT_BLUE], 256);
    lut_identity(lut[EFFECT_ALPHA]);
}

/* FIXME: only the two saturation curves are given exactly by the documentation, the others follow its words */
static float curve_value(enum effect_curve curve, float value, int adjust)
{
    switch (curve)
    {
    case EFFECT_CURVE_EXPOSURE:
        return value * powf(2.0f, limit_int(adjust, -255, 255) / 255.0f);
    case EFFECT_CURVE_DENSITY:
        return value + limit_int(adjust, -255, 255);
    case EFFECT_CURVE_CONTRAST:
        return contrast_value(value, adjust);
    case EFFECT_CURVE_HIGHLIGHT:
        if (value <= 127.5f) return value;
        return value + sinf((value - 127.5f) / 127.5f * 3.14159265f) * limit_int(adjust, -100, 100) * 0.4f;
    case EFFECT_CURVE_SHADOW:
        if (value >= 127.5f) return value;
        return value + sinf(value / 127.5f * 3.14159265f) * limit_int(adjust, -100, 100) * 0.4f;
    case EFFECT_CURVE_MIDTONE:
        return midtone_value(value, adjust);
    case EFFECT_CURVE_WHITE_SATURATION:
        return stretch_value(value, 0.0f, limit_int(adjust, 0, 255));
    case EFFECT_CURVE_BLACK_SATURATION:
        return stretch_value(value, limit_int(adjust, 0, 255), 255.0f);
    }
    return value;
}

void effect_lut_curve(unsigned char lut[EFFECT_CHANNELS][256], enum effect_curve curve, int channel, int value)
{
    static const int channels[4] = { -1, EFFECT_RED, EFFECT_GREEN, EFFECT_BLUE };
    int c, i;

    for (c = 0; c < EFFECT_CHANNELS; c++)
    {
        lut_identity(lut[c]);
        if (c == EFFECT_ALPHA || (channel && channels[channel & 3] != c)) continue;
        for (i = 0; i < 256; i++)
            lut[c][i] = to_byte(curve_value(curve, i, value));
    }
}

void effect_apply_lut(unsigned char *bits, size_t count, unsigned char lut[EFFECT_CHANNELS][256])
{
    for (; count--; bits += EFFECT_CHANNELS)
    {
        bits[EFFECT_BLUE] = lut[EFFECT_BLUE][bits[EFFECT_BLUE]];
        bits[EFFECT_GREEN] = lut[EFFECT_GREEN][bits[EFFECT_GREEN]];
        bits[EFFECT_RED] = lut[EFFECT_RED][bits[EFFECT_RED]];
        bits[EFFECT_ALPHA] = lut[EFFECT_ALPHA][bits[EFFECT_ALPHA]];
    }
}

/* rank of the cells of a clustered dot that grows from the middle in a spiral */
static void spiral_matrix(int ranks[16][16], int size)
{
    static const int steps[4][2] = { { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 } };
    int x = size / 2 - 1, y = size / 2 - 1, rank = 0, length = 1, direction = 0, i;

    while (rank < size * size)
    {
        for (i = 0; i < length; i++)
        {
            if (x >= 0 && x < size && y >= 0 && y < size) ranks[y][x] = rank++;
            x += steps[direction][0];
            y += steps[direction][1];
        }
        if (direction & 1) length++;
        direction = (direction + 1) & 3;
    }
}

static void threshold_matrix(float thresholds[16][16], enum effect_dither dither, int size)
{
    int ranks[16][16], x, y, bit, count = size * size;

    if (dither == EFFECT_DITHER_SPIRAL)
        spiral_matrix(ranks, size);
    else if (dither == EFFECT_DITHER_DUAL_SPIRAL)
    {
        int quarter[16][16], half = size / 2;

        spiral_matrix(quarter, half);
        for (y = 0; y < size; y++)
            for (x = 0; x < size; x++)
            {
                int rank = quarter[y % half][x % half] * 4 + 1;

                /* one dot grows from black, its neighbour shrinks from white */
                ranks[y][x] = (x / half + y / half) & 1 ? count - 1 - rank : rank;
            }
    }
    else
        for (y = 0; y < size; y++)
            for (x = 0; x < size; x++)
            {
                int rank = 0;

                for (bit = 1; bit < size; bit <<= 1)
                    rank = rank * 4 + (((x ^ y) & bit) ? 2 : 0) + ((y & bit) ? 1 : 0);
                ranks[y][x] = rank;
            }

    for (y = 0; y < size; y++)
        for (x = 0; x < size; x++)
            thresholds[y][x] = (ranks[y][x] + 0.5f) / count;
}

static float to_level(float value, int levels, float threshold)
{
    int level = limit_int((int)floorf(value * (levels - 1) / 255.0f + threshold), 0, levels - 1);

    return level * 255.0f / (levels - 1);
}

/* spreads the error of a pixel over its right and lower neighbours after Floyd and Steinberg */
static void diffuse(float *line, float *next, int x, int width, int c, float error)
{
    if (x + 1 < width)
    {
        line[(x + 1) * 3 + c] += error * 7.0f / 16.0f;
        next[(x + 1) * 3 + c] += error / 16.0f;
    }
    if (x) next[(x - 1) * 3 + c] += error * 3.0f / 16.0f;
    next[x * 3 + c] += error * 5.0f / 16.0f;
}

static float limit_error(float value)
{
    return value < 0.0f ? 0.0f : value > 255.0f ? 255.0f : value;
}

int effect_reduce(unsigned char *bits, int width, int height, enum effect_dither dither, int matrix_size,
    const struct effect_levels *levels)
{
    float thresholds[16][16], *errors = NULL, *line = NULL, *next = NULL, *swap;
    int count[3], x, y, c;

    count[EFFECT_BLUE] = levels->blue;
    count[EFFECT_GREEN] = levels->green;
    count[EFFECT_RED] = levels->red;

    if (dither == EFFECT_DITHER_ERROR_DIFFUSION)
    {
        errors = calloc(width, 6 * sizeof(*errors));
        if (!errors) return 0;
        line = errors;
        next = errors + (size_t)width * 3;
    }
    else if (dither != EFFECT_DITHER_NONE)
        threshold_matrix(thresholds, dither, matrix_size);

    for (y = 0; y < height; y++)
    {
        for (x = 0; x < width; x++, bits += EFFECT_CHANNELS)
        {
            float gray = 0.299f * bits[EFFECT_RED] + 0.587f * bits[EFFECT_GREEN] + 0.114f * bits[EFFECT_BLUE];

            for (c = 0; c < EFFECT_ALPHA; c++)
            {
                float value = levels->gray ? gray : bits[c], threshold = 0.5f, result;

                if (errors)
                    value = limit_error(value + line[x * 3 + c]);
                else if (dither != EFFECT_DITHER_NONE)
                    threshold = thresholds[y % matrix_size][x % matrix_size];
                result = to_level(value, count[c], threshold);
                if (errors) diffuse(line, next, x, width, c, value - result);
                bits[c] = to_byte(result);
            }
        }
        if (errors)
        {
            swap = line;
            line = next;
            next = swap;
            memset(next, 0, (size_t)width * 3 * sizeof(*next));
        }
    }

    free(errors);
    return 1;
}

int effect_to_palette(const unsigned char *bits, int width, int height, int diffused, float alpha_limit,
    const unsigned int *palette, unsigned int palette_count, unsigned char *indexes)
{
    unsigned int i, transparent = palette_count, usable = 0, last_color = 0, last_index = 0;
    float *errors = NULL, *line = NULL, *next = NULL, *swap;
    int x, y, c, have_last = 0;

    for (i = 0; i < palette_count; i++)
    {
        if (palette[i] >> 24) usable++;
        else if (transparent == palette_count) transparent = i;
    }

    /* without a transparent entry the nearest one to transparent black stands for it */
    if (transparent == palette_count)
    {
        unsigned int best_distance = ~0u;

        for (i = 0; i < palette_count; i++)
        {
            unsigned int distance = 0;

            for (c = 0; c < EFFECT_CHANNELS; c++)
                distance += (palette[i] >> (c * 8) & 0xff) * (palette[i] >> (c * 8) & 0xff);
            if (distance < best_distance)
            {
                best_distance = distance;
                transparent = i;
            }
        }
    }

    if (diffused)
    {
        errors = calloc(width, 6 * sizeof(*errors));
        if (!errors) return 0;
        line = errors;
        next = errors + (size_t)width * 3;
    }

    for (y = 0; y < height; y++)
    {
        for (x = 0; x < width; x++, bits += EFFECT_CHANNELS)
        {
            int value[3];
            unsigned int color, best = 0, best_distance = ~0u;

            if (bits[EFFECT_ALPHA] < alpha_limit)
            {
                *indexes++ = transparent;
                continue;
            }

            for (c = 0; c < EFFECT_ALPHA; c++)
                value[c] = errors ? to_byte(bits[c] + line[x * 3 + c]) : bits[c];

            color = value[EFFECT_RED] << 16 | value[EFFECT_GREEN] << 8 | value[EFFECT_BLUE];
            if (have_last && color == last_color)
                best = last_index;
            else
            {
                for (i = 0; i < palette_count; i++)
                {
                    int red = (int)(palette[i] >> 16 & 0xff) - value[EFFECT_RED];
                    int green = (int)(palette[i] >> 8 & 0xff) - value[EFFECT_GREEN];
                    int blue = (int)(palette[i] & 0xff) - value[EFFECT_BLUE];
                    unsigned int distance = red * red + green * green + blue * blue;

                    if (usable && !(palette[i] >> 24)) continue;
                    if (distance < best_distance)
                    {
                        best_distance = distance;
                        best = i;
                        if (!distance) break;
                    }
                }
                last_color = color;
                last_index = best;
                have_last = 1;
            }

            if (errors)
                for (c = 0; c < EFFECT_ALPHA; c++)
                    diffuse(line, next, x, width, c, value[c] - (float)(palette[best] >> (c * 8) & 0xff));
            *indexes++ = best;
        }
        if (errors)
        {
            swap = line;
            line = next;
            next = swap;
            memset(next, 0, (size_t)width * 3 * sizeof(*next));
        }
    }

    free(errors);
    return 1;
}
