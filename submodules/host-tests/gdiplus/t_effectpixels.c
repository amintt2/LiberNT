/*
 * PROJECT:     LiberNT host tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check the pixel arithmetic of the GDI+ effects
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "effectpixels.h"

static int failures, checks;

#define CHECK(Condition, ...) \
    do \
    { \
        checks++; \
        if (!(Condition)) \
        { \
            failures++; \
            printf("%d: ", __LINE__); \
            printf(__VA_ARGS__); \
            printf("\n"); \
        } \
    } while (0)

#define SIZE 61

static void fill(unsigned char *bits, int count, int red, int green, int blue, int alpha)
{
    for (; count--; bits += 4)
    {
        bits[EFFECT_RED] = red;
        bits[EFFECT_GREEN] = green;
        bits[EFFECT_BLUE] = blue;
        bits[EFFECT_ALPHA] = alpha;
    }
}

static void test_blur(void)
{
    static const int radii[] = { 0, 1, 2, 3, 7, 20, 255 };
    static unsigned char src[SIZE * SIZE * 4], dst[(SIZE + 40) * (SIZE + 40) * 4];
    unsigned int i;
    int x, y, sum;

    for (i = 0; i < sizeof(radii) / sizeof(radii[0]); i++)
    {
        fill(src, SIZE * SIZE, 200, 100, 50, 255);
        CHECK(effect_blur(src, SIZE, SIZE, radii[i], SIZE / 2, SIZE / 2, 1, 1, dst), "no memory");
        CHECK(dst[EFFECT_RED] == 200 && dst[EFFECT_GREEN] == 100 && dst[EFFECT_BLUE] == 50,
            "radius %d changes a plain color to %d %d %d", radii[i], dst[2], dst[1], dst[0]);
        CHECK((dst[EFFECT_ALPHA] == 255) == (radii[i] <= SIZE / 2), "radius %d: alpha %d", radii[i], dst[3]);
    }

    /* a single white point on black keeps its light and stays inside the radius */
    fill(src, SIZE * SIZE, 0, 0, 0, 255);
    fill(src + (30 * SIZE + 30) * 4, 1, 255, 255, 255, 255);
    for (y = 29; y <= 31; y++)
        fill(src + (y * SIZE + 29) * 4, 3, 255, 255, 255, 255);
    effect_blur(src, SIZE, SIZE, 4, 0, 0, SIZE, SIZE, dst);
    for (y = 0, sum = 0; y < SIZE; y++)
        for (x = 0; x < SIZE; x++)
        {
            int value = dst[(y * SIZE + x) * 4];

            sum += value;
            if (abs(x - 30) > 5 || abs(y - 30) > 5) CHECK(!value, "light at %d %d: %d", x, y, value);
            CHECK(value == dst[(x * SIZE + y) * 4], "not symmetric at %d %d", x, y);
            CHECK(value == dst[(y * SIZE + 60 - x) * 4], "not mirrored at %d %d", x, y);
        }
    CHECK(abs(sum - 9 * 255) < 40, "sum of light is %d, was %d", sum, 9 * 255);
    CHECK(dst[(30 * SIZE + 30) * 4] > dst[(30 * SIZE + 31) * 4] && dst[(30 * SIZE + 31) * 4] > dst[(30 * SIZE + 33) * 4],
        "light does not fall from the middle");

    /* outside of the image is transparent, and transparent pixels do not darken the color */
    fill(src, SIZE * SIZE, 255, 0, 0, 255);
    effect_blur(src, SIZE, SIZE, 20, -20, -20, SIZE + 40, SIZE + 40, dst);
    CHECK(dst[EFFECT_ALPHA] == 0, "corner alpha %d", dst[EFFECT_ALPHA]);
    i = (50 * (SIZE + 40) + 20) * 4;
    CHECK(abs(dst[i + EFFECT_ALPHA] - 128) < 12, "edge alpha %d", dst[i + EFFECT_ALPHA]);
    CHECK(dst[i + EFFECT_RED] == 255 && !dst[i], "edge color %d %d", dst[i + EFFECT_RED], dst[i]);
    i = (50 * (SIZE + 40) + 50) * 4;
    CHECK(dst[i + EFFECT_ALPHA] == 255, "middle alpha %d", dst[i + EFFECT_ALPHA]);
}

static void test_colors(void)
{
    static const float swap[5][5] = { { 0, 0, 1 }, { 0, 1 }, { 1 }, { 0, 0, 0, 1 }, { 0, 0.5f, 0, -0.25f, 1 } };
    unsigned char pixel[4], before[4], blurred[4], lut[4][256];
    int i, c;

    fill(pixel, 1, 10, 20, 30, 200);
    effect_matrix(pixel, 1, swap);
    CHECK(pixel[2] == 30 && pixel[1] == 148 && pixel[0] == 10 && pixel[3] == 136, "matrix: %d %d %d %d",
        pixel[2], pixel[1], pixel[0], pixel[3]);

    for (i = 0; i < 4096; i++)
    {
        fill(pixel, 1, (i & 15) * 17, (i >> 4 & 15) * 17, (i >> 8) * 17, i & 255);
        memcpy(before, pixel, 4);
        effect_hsl(pixel, 1, 0, 0, 0);
        effect_tint(pixel, 1, 77, 0);
        CHECK(!memcmp(before, pixel, 4), "color %#x changed", i);
    }
    fill(pixel, 1, 255, 0, 0, 9);
    effect_hsl(pixel, 1, 120, 0, 0);
    CHECK(pixel[2] == 0 && pixel[1] == 255 && pixel[0] == 0 && pixel[3] == 9, "red + 120: %d %d %d", pixel[2], pixel[1], pixel[0]);
    effect_hsl(pixel, 1, -120, 0, 0);
    CHECK(pixel[2] == 255 && pixel[1] == 0 && pixel[0] == 0, "green - 120: %d %d %d", pixel[2], pixel[1], pixel[0]);
    effect_hsl(pixel, 1, 0, -100, 0);
    CHECK(pixel[2] == 128 && pixel[1] == 128 && pixel[0] == 128, "gray: %d %d %d", pixel[2], pixel[1], pixel[0]);
    effect_hsl(pixel, 1, 0, 0, 100);
    CHECK(pixel[2] == 255 && pixel[1] == 255 && pixel[0] == 255, "white: %d %d %d", pixel[2], pixel[1], pixel[0]);

    for (i = 0; i < 6; i++)
    {
        /* blue, cyan, green, yellow, red, magenta */
        static const int hues[] = { 0, 60, 120, 180, -120, -60 }, channels[] = { 1, 3, 2, 6, 4, 5 };

        fill(pixel, 1, 128, 128, 128, 255);
        effect_tint(pixel, 1, hues[i], 50);
        for (c = 0; c < 3; c++)
            CHECK((pixel[c] > 128) == (channels[i] >> c & 1), "tint %d channel %d is %d", hues[i], c, pixel[c]);
        fill(pixel, 1, 128, 128, 128, 255);
        effect_tint(pixel, 1, hues[i], -50);
        for (c = 0; c < 3; c++)
            CHECK((pixel[c] < 128) == (channels[i] >> c & 1), "tint -%d channel %d is %d", hues[i], c, pixel[c]);
    }

    fill(pixel, 1, 200, 60, 40, 255);
    effect_red_eye(pixel, 1);
    CHECK(pixel[2] == 50 && pixel[1] == 60 && pixel[0] == 40, "red eye: %d %d %d", pixel[2], pixel[1], pixel[0]);
    fill(pixel, 1, 200, 160, 140, 255);
    effect_red_eye(pixel, 1);
    CHECK(pixel[2] == 200, "skin: %d", pixel[2]);

    fill(pixel, 1, 150, 100, 0, 77);
    fill(blurred, 1, 100, 100, 100, 255);
    effect_sharpen(pixel, blurred, 1, 50, pixel);
    CHECK(pixel[2] == 175 && pixel[1] == 100 && pixel[0] == 0 && pixel[3] == 77, "sharpen: %d %d %d %d",
        pixel[2], pixel[1], pixel[0], pixel[3]);

    effect_lut_brightness(lut, 0, 0);
    for (i = 0; i < 256; i++) CHECK(lut[0][i] == i && lut[2][i] == i && lut[3][i] == i, "brightness 0 changes %d", i);
    effect_lut_brightness(lut, 255, 0);
    CHECK(lut[1][0] == 255 && lut[3][0] == 0, "brightness 255: %d %d", lut[1][0], lut[3][0]);
    effect_lut_brightness(lut, 0, 100);
    CHECK(lut[1][127] == 0 && lut[1][128] == 255, "contrast 100: %d %d", lut[1][127], lut[1][128]);
    effect_lut_brightness(lut, 0, -100);
    CHECK(lut[1][0] == lut[1][255], "contrast -100: %d %d", lut[1][0], lut[1][255]);

    effect_lut_levels(lut, 100, 0, 0);
    for (i = 0; i < 256; i++) CHECK(lut[0][i] == i, "levels change %d to %d", i, lut[0][i]);
    effect_lut_levels(lut, 80, 0, 20);
    CHECK(lut[0][51] == 0 && lut[0][204] == 255 && lut[0][52] > 0 && lut[0][203] < 255, "levels 20 80");
    effect_lut_levels(lut, 100, 50, 0);
    CHECK(lut[0][0] == 0 && lut[0][255] == 255 && lut[0][128] > 128, "midtone 50: %d", lut[0][128]);
    effect_lut_levels(lut, 0, 0, 100);
    CHECK(lut[0][0] == 0 && lut[0][255] == 255, "crossed levels: %d %d", lut[0][0], lut[0][255]);

    for (c = EFFECT_CURVE_EXPOSURE; c <= EFFECT_CURVE_BLACK_SATURATION; c++)
    {
        effect_lut_curve(lut, c, 1, c == EFFECT_CURVE_WHITE_SATURATION ? 255 : 0);
        for (i = 0; i < 256; i++) CHECK(lut[2][i] == i, "curve %d changes %d to %d", c, i, lut[2][i]);
        effect_lut_curve(lut, c, 1, c == EFFECT_CURVE_WHITE_SATURATION ? 200 : 60);
        for (i = 1; i < 256; i++) CHECK(lut[2][i] >= lut[2][i - 1] || c == EFFECT_CURVE_HIGHLIGHT || c == EFFECT_CURVE_SHADOW,
            "curve %d falls at %d", c, i);
        CHECK(lut[0][99] == 99 && lut[1][99] == 99 && lut[3][99] == 99, "curve %d changes other channels", c);
    }
    effect_lut_curve(lut, EFFECT_CURVE_WHITE_SATURATION, 0, 240);
    CHECK(lut[0][240] == 255 && lut[1][241] == 255 && lut[2][120] == 128 && lut[2][0] == 0, "white saturation");
    effect_lut_curve(lut, EFFECT_CURVE_BLACK_SATURATION, 0, 15);
    CHECK(lut[0][15] == 0 && lut[1][14] == 0 && lut[2][135] == 128 && lut[2][255] == 255, "black saturation");
}

static void test_reduce(void)
{
    static const struct effect_levels black_white = { 2, 2, 2, 1 }, halftone = { 6, 6, 6, 0 };
    static const enum effect_dither kinds[] = { EFFECT_DITHER_ORDERED, EFFECT_DITHER_SPIRAL, EFFECT_DITHER_DUAL_SPIRAL,
        EFFECT_DITHER_ERROR_DIFFUSION };
    static const unsigned int palette[] = { 0x00123456, 0xff000000, 0xffffffff, 0xffff0000 };
    static unsigned char bits[64 * 64 * 4], indexes[64 * 64];
    unsigned int kind;
    int size, value, i, white;

    for (kind = 0; kind < 4; kind++)
        for (size = 4; size <= 16; size *= 2)
            for (value = 0; value <= 255; value += 51)
            {
                fill(bits, 64 * 64, value, value, value, 255);
                CHECK(effect_reduce(bits, 64, 64, kinds[kind], size, &black_white), "no memory");
                for (i = 0, white = 0; i < 64 * 64; i++)
                {
                    white += bits[i * 4] == 255;
                    CHECK(bits[i * 4] == 0 || bits[i * 4] == 255, "gray %d", bits[i * 4]);
                }
                CHECK(abs(white * 255 / 4096 - value) <= (size == 4 ? 16 : 5), "kind %d size %d: %d becomes %d",
                    kind, size, value, white * 255 / 4096);
                if (value % 51 == 0)
                {
                    fill(bits, 64 * 64, value, 255 - value, 0, 255);
                    effect_reduce(bits, 64, 64, kinds[kind], size, &halftone);
                    CHECK(bits[2] == value && bits[1] == 255 - value && bits[0] == 0, "level %d is %d %d", value, bits[2], bits[1]);
                }
            }

    fill(bits, 4, 250, 10, 10, 255);
    bits[4 + EFFECT_ALPHA] = 127;
    bits[8 + EFFECT_ALPHA] = 128;
    fill(bits + 12, 1, 0x12, 0x34, 0x56, 255);
    CHECK(effect_to_palette(bits, 4, 1, 0, 127.5f, palette, 4, indexes), "no memory");
    CHECK(indexes[0] == 3 && indexes[1] == 0 && indexes[2] == 3 && indexes[3] == 1, "indexes %d %d %d %d",
        indexes[0], indexes[1], indexes[2], indexes[3]);
    effect_to_palette(bits, 4, 1, 0, 100.0f, palette + 1, 3, indexes);
    CHECK(indexes[0] == 2 && indexes[1] == 2, "indexes without transparent entry %d %d", indexes[0], indexes[1]);
    for (i = 0; i < 2; i++)
    {
        static const unsigned int black_red[] = { 0xffff0000, 0xff000000 }, faint[] = { 0xff000000, 0x20100000, 0xffff0000 };

        fill(bits, 3, 255, 0, 0, 255);
        bits[EFFECT_ALPHA] = 5;
        effect_to_palette(bits, 3, 1, i, 127.5f, black_red, 2, indexes);
        CHECK(indexes[0] == 1 && indexes[1] == 0 && indexes[2] == 0, "low alpha red: %d %d %d", indexes[0], indexes[1], indexes[2]);
        effect_to_palette(bits, 3, 1, i, 127.5f, faint, 3, indexes);
        CHECK(indexes[0] == 1 && indexes[1] == 2, "low alpha red, faint entry: %d %d", indexes[0], indexes[1]);
    }

    fill(bits, 64 * 64, 128, 128, 128, 255);
    effect_to_palette(bits, 64, 64, 1, 0.0f, palette + 1, 2, indexes);
    for (i = 0, white = 0; i < 64 * 64; i++) white += indexes[i];
    CHECK(abs(white - 2048) < 100, "%d of 4096 are white", white);
}

int main(void)
{
    test_blur();
    test_colors();
    test_reduce();
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
