/*
 * PROJECT:     LiberNT GDI+
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Apply effects to bitmaps and convert their pixel format
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#include "effectpixels.h"

C_ASSERT(sizeof(struct ColorLUTParams) == EFFECT_CHANNELS * 256);
C_ASSERT((int)EFFECT_CURVE_BLACK_SATURATION == (int)AdjustBlackSaturation);

WINE_DEFAULT_DEBUG_CHANNEL(gdiplus);

static INT effect_radius(const CGpEffect *effect)
{
    REAL radius = 0.0f;

    if (effect->type == BlurEffect) radius = effect->params.blur.radius;
    else if (effect->type == SharpenEffect) radius = effect->params.sharpen.radius;

    if (!(radius > 0.0f)) return 0;
    return gdip_round(min(radius, (REAL)EFFECT_MAX_RADIUS));
}

static BOOL effect_lut(const CGpEffect *effect, struct ColorLUTParams *params)
{
    unsigned char (*lut)[256] = (unsigned char (*)[256])params;

    switch (effect->type)
    {
    case ColorLUTEffect:
        *params = effect->params.lut;
        return TRUE;
    case BrightnessContrastEffect:
        effect_lut_brightness(lut, effect->params.brightness.brightnessLevel, effect->params.brightness.contrastLevel);
        return TRUE;
    case ColorBalanceEffect:
        effect_lut_balance(lut, effect->params.balance.cyanRed, effect->params.balance.magentaGreen,
            effect->params.balance.yellowBlue);
        return TRUE;
    case LevelsEffect:
        effect_lut_levels(lut, effect->params.levels.highlight, effect->params.levels.midtone,
            effect->params.levels.shadow);
        return TRUE;
    case ColorCurveEffect:
        effect_lut_curve(lut, (enum effect_curve)effect->params.curve.adjustment, effect->params.curve.channel,
            effect->params.curve.adjustValue);
        return TRUE;
    default:
        return FALSE;
    }
}

static GpStatus copy_pixels(GpBitmap *bitmap, const RECT *area, UINT mode, BYTE *pixels)
{
    BitmapData data;
    GpStatus status;
    GpRect rect;

    rect.X = area->left;
    rect.Y = area->top;
    rect.Width = area->right - area->left;
    rect.Height = area->bottom - area->top;
    memset(&data, 0, sizeof(data));
    data.Stride = rect.Width * 4;
    data.Scan0 = pixels;

    status = GdipBitmapLockBits(bitmap, &rect, mode | ImageLockModeUserInputBuf, PixelFormat32bppARGB, &data);
    if (status != Ok) return status;
    return GdipBitmapUnlockBits(bitmap, &data);
}

static BYTE *alloc_pixels(INT width, INT height)
{
    if (width <= 0 || height <= 0 || width > MAXLONG / 4 / height) return NULL;
    return malloc((SIZE_T)width * height * 4);
}

static void apply_red_eye(const CGpEffect *effect, const RECT *area, BYTE *pixels)
{
    INT width = area->right - area->left, y;
    RECT eye;
    UINT i;

    for (i = 0; i < effect->params.redeye.numberOfAreas; i++)
    {
        if (!IntersectRect(&eye, &effect->params.redeye.areas[i], area)) continue;
        for (y = eye.top; y < eye.bottom; y++)
            effect_red_eye(pixels + ((SIZE_T)(y - area->top) * width + eye.left - area->left) * 4,
                eye.right - eye.left);
    }
}

/* Gives the pixels that the effect makes of the area, and the rectangle they cover. */
static GpStatus render_effect(GpBitmap *bitmap, const CGpEffect *effect, const RECT *area, BOOL expand,
    RECT *covered, BYTE **result, struct ColorLUTParams *lut, BOOL *has_lut)
{
    INT radius = effect_radius(effect), width, height, input_width;
    BYTE *input, *output, *source;
    RECT read, bounds;
    GpStatus status;
    SIZE_T count;

    *has_lut = effect_lut(effect, lut);
    *covered = *area;
    read = *area;
    if (expand)
        InflateRect(covered, radius, radius);
    else
    {
        SetRect(&bounds, 0, 0, bitmap->width, bitmap->height);
        InflateRect(&read, radius, radius);
        IntersectRect(&read, &read, &bounds);
    }

    input_width = read.right - read.left;
    input = alloc_pixels(input_width, read.bottom - read.top);
    if (!input) return OutOfMemory;
    status = copy_pixels(bitmap, &read, ImageLockModeRead, input);
    if (status != Ok)
    {
        free(input);
        return status;
    }

    width = covered->right - covered->left;
    height = covered->bottom - covered->top;
    count = (SIZE_T)width * height;

    if (radius)
    {
        output = alloc_pixels(width, height);
        if (!output || !effect_blur(input, input_width, read.bottom - read.top, radius,
                covered->left - read.left, covered->top - read.top, width, height, output))
        {
            free(input);
            free(output);
            return OutOfMemory;
        }
        if (effect->type == SharpenEffect)
        {
            INT y;

            for (y = 0; y < height; y++)
            {
                source = input + ((SIZE_T)(covered->top - read.top + y) * input_width + covered->left - read.left) * 4;
                effect_sharpen(source, output + (SIZE_T)y * width * 4, width, effect->params.sharpen.amount,
                    output + (SIZE_T)y * width * 4);
            }
        }
        free(input);
        *result = output;
        return Ok;
    }

    if (*has_lut)
        effect_apply_lut(input, count, (unsigned char (*)[256])lut);
    else if (effect->type == ColorMatrixEffect)
        effect_matrix(input, count, effect->params.matrix.m);
    else if (effect->type == HueSaturationLightnessEffect)
        effect_hsl(input, count, effect->params.hue.hueLevel, effect->params.hue.saturationLevel,
            effect->params.hue.lightnessLevel);
    else if (effect->type == TintEffect)
        effect_tint(input, count, effect->params.tint.hue, effect->params.tint.amount);
    else if (effect->type == RedEyeCorrectionEffect)
        apply_red_eye(effect, area, input);

    *result = input;
    return Ok;
}

static GpStatus return_aux_data(BOOL use, const struct ColorLUTParams *lut, BOOL has_lut, void **data, INT *size)
{
    if (data) *data = NULL;
    if (size) *size = 0;
    /* TODO: tables of HueSaturationLightnessEffect */
    if (!use || !has_lut || !data || !size) return Ok;

    *data = GdipAlloc(sizeof(*lut));
    if (!*data) return OutOfMemory;
    memcpy(*data, lut, sizeof(*lut));
    *size = sizeof(*lut);
    return Ok;
}

static BOOL effect_area(GpBitmap *bitmap, const RECT *roi, RECT *area)
{
    SetRect(area, 0, 0, bitmap->width, bitmap->height);
    return !roi || IntersectRect(area, area, roi);
}

static BOOL is_bitmap(const GpBitmap *bitmap)
{
    return bitmap && bitmap->image.type == ImageTypeBitmap;
}

static GpStatus create_effect_bitmap(GpBitmap *bitmap, const CGpEffect *effect, const RECT *area, RECT *covered,
    GpBitmap **result, struct ColorLUTParams *lut, BOOL *has_lut)
{
    BOOL expand = effect->type == BlurEffect && effect->params.blur.expandEdge;
    GpBitmap *created = NULL;
    BYTE *pixels;
    GpStatus status;
    RECT all;

    status = render_effect(bitmap, effect, area, expand, covered, &pixels, lut, has_lut);
    if (status != Ok) return status;

    SetRect(&all, 0, 0, covered->right - covered->left, covered->bottom - covered->top);
    status = GdipCreateBitmapFromScan0(all.right, all.bottom, 0, PixelFormat32bppARGB, NULL, &created);
    if (status == Ok) status = copy_pixels(created, &all, ImageLockModeWrite, pixels);
    if (status == Ok)
    {
        created->image.xres = bitmap->image.xres;
        created->image.yres = bitmap->image.yres;
        *result = created;
    }
    else if (created) GdipDisposeImage(&created->image);
    free(pixels);
    return status;
}

GpStatus WINGDIPAPI GdipBitmapApplyEffect(GpBitmap *bitmap, CGpEffect *effect,
    RECT *roi, BOOL useAuxData, VOID **auxData, INT *auxDataSize)
{
    struct ColorLUTParams lut;
    RECT area, covered;
    BYTE *pixels;
    BOOL has_lut;
    GpStatus status;

    TRACE("(%p %p %s %d %p %p)\n", bitmap, effect, wine_dbgstr_rect(roi), useAuxData, auxData, auxDataSize);

    if (!is_bitmap(bitmap) || !effect || !effect_area(bitmap, roi, &area))
        return InvalidParameter;

    status = render_effect(bitmap, effect, &area, FALSE, &covered, &pixels, &lut, &has_lut);
    if (status != Ok) return status;

    status = copy_pixels(bitmap, &area, ImageLockModeWrite, pixels);
    free(pixels);
    if (status != Ok) return status;
    return return_aux_data(useAuxData, &lut, has_lut, auxData, auxDataSize);
}

GpStatus WINGDIPAPI GdipBitmapCreateApplyEffect(GpBitmap **inputBitmaps,
    INT numInputs, CGpEffect *effect, RECT *roi, RECT *outputRect,
    GpBitmap **outputBitmap, BOOL useAuxData, VOID **auxData, INT *auxDataSize)
{
    struct ColorLUTParams lut;
    RECT area, covered;
    GpBitmap *result;
    GpStatus status;
    BOOL has_lut;

    TRACE("(%p %d %p %s %p %p %d %p %p)\n", inputBitmaps, numInputs, effect, wine_dbgstr_rect(roi), outputRect,
        outputBitmap, useAuxData, auxData, auxDataSize);

    if (!inputBitmaps || numInputs != 1 || !effect || !outputBitmap || !is_bitmap(inputBitmaps[0]) ||
        !effect_area(inputBitmaps[0], roi, &area))
        return InvalidParameter;

    status = create_effect_bitmap(inputBitmaps[0], effect, &area, &covered, &result, &lut, &has_lut);
    if (status != Ok) return status;

    status = return_aux_data(useAuxData, &lut, has_lut, auxData, auxDataSize);
    if (status != Ok)
    {
        GdipDisposeImage(&result->image);
        return status;
    }
    if (outputRect) *outputRect = covered;
    *outputBitmap = result;
    return Ok;
}

GpStatus draw_image_effect(GpGraphics *graphics, GpBitmap *bitmap, const GpRectF *src_rect, GpUnit src_unit,
    GDIPCONST GpMatrix *transform, const CGpEffect *effect, GpImageAttributes *attributes)
{
    REAL scale_x, scale_y, left, top, right, bottom;
    struct ColorLUTParams lut;
    RECT area, covered, wanted;
    GpPointF points[3];
    GpBitmap *result;
    GpStatus status;
    BOOL has_lut;

    scale_x = units_to_pixels(1.0, src_unit, bitmap->image.xres, graphics->printer_display);
    scale_y = units_to_pixels(1.0, src_unit, bitmap->image.yres, graphics->printer_display);
    left = src_rect->X * scale_x;
    top = src_rect->Y * scale_y;
    right = left + src_rect->Width * scale_x;
    bottom = top + src_rect->Height * scale_y;
    if (!(right > left) || !(bottom > top)) return InvalidParameter;

    SetRect(&wanted, floorf(max(left, 0.0f)), floorf(max(top, 0.0f)),
        ceilf(min(right, (REAL)bitmap->width)), ceilf(min(bottom, (REAL)bitmap->height)));
    if (!effect_area(bitmap, &wanted, &area)) return Ok;

    status = create_effect_bitmap(bitmap, effect, &area, &covered, &result, &lut, &has_lut);
    if (status != Ok) return status;

    if (effect->type == BlurEffect && effect->params.blur.expandEdge)
    {
        INT radius = effect_radius(effect);

        left -= radius;
        top -= radius;
        right += radius;
        bottom += radius;
    }

    points[0].X = points[2].X = left / scale_x;
    points[0].Y = points[1].Y = top / scale_y;
    points[1].X = right / scale_x;
    points[2].Y = bottom / scale_y;
    if (transform) GdipTransformMatrixPoints((GpMatrix *)transform, points, 3);

    status = GdipDrawImagePointsRect(graphics, &result->image, points, 3, left - covered.left, top - covered.top,
        right - left, bottom - top, UnitPixel, attributes, NULL, NULL);
    GdipDisposeImage(&result->image);
    return status;
}

static BOOL palette_levels(PaletteType type, struct effect_levels *levels)
{
    static const struct effect_levels fixed[] =
    {
        { 2, 2, 2, TRUE }, { 2, 2, 2 }, { 3, 3, 3 }, { 4, 4, 4 }, { 5, 5, 5 }, { 6, 6, 6 }, { 6, 7, 6 }, { 8, 8, 4 }
    };

    if (type < PaletteTypeFixedBW || type > PaletteTypeFixedHalftone256) return FALSE;
    *levels = fixed[type - PaletteTypeFixedBW];
    return TRUE;
}

static BOOL dither_kind(DitherType type, enum effect_dither *kind, INT *size)
{
    *size = 0;
    switch (type)
    {
    case DitherTypeNone:
    case DitherTypeSolid: *kind = EFFECT_DITHER_NONE; return TRUE;
    case DitherTypeOrdered4x4: *kind = EFFECT_DITHER_ORDERED; *size = 4; return TRUE;
    case DitherTypeOrdered8x8: *kind = EFFECT_DITHER_ORDERED; *size = 8; return TRUE;
    case DitherTypeOrdered16x16: *kind = EFFECT_DITHER_ORDERED; *size = 16; return TRUE;
    case DitherTypeSpiral4x4: *kind = EFFECT_DITHER_SPIRAL; *size = 4; return TRUE;
    case DitherTypeSpiral8x8: *kind = EFFECT_DITHER_SPIRAL; *size = 8; return TRUE;
    case DitherTypeDualSpiral4x4: *kind = EFFECT_DITHER_DUAL_SPIRAL; *size = 4; return TRUE;
    case DitherTypeDualSpiral8x8: *kind = EFFECT_DITHER_DUAL_SPIRAL; *size = 8; return TRUE;
    case DitherTypeErrorDiffusion: *kind = EFFECT_DITHER_ERROR_DIFFUSION; return TRUE;
    default: return FALSE;
    }
}

static void pack_indexes(const BYTE *indexes, INT width, INT height, INT bpp, INT stride, BYTE *bits)
{
    INT x, y;

    for (y = 0; y < height; y++, bits += stride)
        for (x = 0; x < width; x++)
        {
            INT bit = x * bpp;

            bits[bit / 8] |= *indexes++ << (8 - bpp - bit % 8);
        }
}

/*****************************************************************************
 * GdipBitmapConvertFormat [GDIPLUS.@]
 */
GpStatus WINGDIPAPI GdipBitmapConvertFormat(GpBitmap *bitmap, PixelFormat format, DitherType dithertype,
    PaletteType palettetype, ColorPalette *palette, REAL alphathreshold)
{
    INT bpp = PIXELFORMATBPP(format), stride, matrix_size;
    BOOL indexed = (format & PixelFormatIndexed) != 0, fixed, sixteen;
    struct effect_levels levels = { 0 };
    ColorPalette *new_palette = NULL;
    BYTE *bits, *pixels = NULL, *indexes = NULL;
    enum effect_dither dither;
    GpStatus status = Ok;
    RECT area;

    TRACE("(%p, 0x%08x, %d, %d, %p, %f)\n", bitmap, format, dithertype, palettetype, palette, alphathreshold);

    if (!is_bitmap(bitmap) || !dither_kind(dithertype, &dither, &matrix_size))
        return InvalidParameter;

    switch (format)
    {
    case PixelFormat1bppIndexed:
    case PixelFormat4bppIndexed:
    case PixelFormat8bppIndexed:
    case PixelFormat16bppGrayScale:
    case PixelFormat16bppRGB555:
    case PixelFormat16bppRGB565:
    case PixelFormat16bppARGB1555:
    case PixelFormat24bppRGB:
    case PixelFormat32bppRGB:
    case PixelFormat32bppARGB:
    case PixelFormat32bppPARGB:
    case PixelFormat48bppRGB:
    case PixelFormat64bppARGB:
    case PixelFormat64bppPARGB:
        break;
    default:
        return InvalidParameter;
    }

    fixed = palette_levels(palettetype, &levels);
    sixteen = format == PixelFormat16bppRGB555 || format == PixelFormat16bppRGB565 ||
              format == PixelFormat16bppARGB1555;
    if (indexed)
    {
        if (!palette || !palette->Count || palette->Count > 1u << bpp) return InvalidParameter;
        if (matrix_size && !fixed) return InvalidParameter;
    }
    else
    {
        if (matrix_size && (!sixteen || dithertype != DitherTypeOrdered4x4)) return InvalidParameter;
        if (format == bitmap->format) return Ok;
        levels.red = levels.blue = 32;
        levels.green = format == PixelFormat16bppRGB565 ? 64 : 32;
        levels.gray = FALSE;
    }

    if (bitmap->lockmode) return WrongState;
    if (bitmap->width > (MAXLONG - 31) / bpp) return OutOfMemory;
    stride = ((bitmap->width * bpp + 31) & ~31) / 8;
    bits = calloc(bitmap->height, stride);
    if (!bits) return OutOfMemory;

    SetRect(&area, 0, 0, bitmap->width, bitmap->height);
    if (indexed || sixteen)
    {
        pixels = alloc_pixels(bitmap->width, bitmap->height);
        status = pixels ? copy_pixels(bitmap, &area, ImageLockModeRead, pixels) : OutOfMemory;
    }

    if (status == Ok && ((indexed && matrix_size) || sixteen) &&
        !effect_reduce(pixels, bitmap->width, bitmap->height, dither, matrix_size, &levels))
        status = OutOfMemory;

    if (status == Ok && indexed)
    {
        SIZE_T size = FIELD_OFFSET(ColorPalette, Entries) + palette->Count * sizeof(ARGB);

        indexes = malloc((SIZE_T)bitmap->width * bitmap->height);
        new_palette = malloc(size);
        if (!indexes || !new_palette ||
            !effect_to_palette(pixels, bitmap->width, bitmap->height, dither == EFFECT_DITHER_ERROR_DIFFUSION,
                alphathreshold * 2.55f, (const unsigned int *)palette->Entries, palette->Count, indexes))
            status = OutOfMemory;
        else
        {
            memcpy(new_palette, palette, size);
            pack_indexes(indexes, bitmap->width, bitmap->height, bpp, stride, bits);
        }
    }
    else if (status == Ok && sixteen)
    {
        SIZE_T i, count = (SIZE_T)bitmap->width * bitmap->height;

        if (format == PixelFormat16bppARGB1555)
            for (i = 0; i < count; i++)
                pixels[i * 4 + EFFECT_ALPHA] = pixels[i * 4 + EFFECT_ALPHA] < alphathreshold * 2.55f ? 0 : 255;
        status = convert_pixels(bitmap->width, bitmap->height, stride, bits, format, NULL,
            bitmap->width * 4, pixels, PixelFormat32bppARGB, NULL);
    }
    else if (status == Ok)
        status = convert_pixels(bitmap->width, bitmap->height, stride, bits, format, NULL,
            bitmap->stride, bitmap->bits, bitmap->format, bitmap->image.palette);

    free(indexes);
    free(pixels);
    if (status != Ok)
    {
        free(new_palette);
        free(bits);
        return status;
    }

    if (!image_lock(&bitmap->image))
    {
        free(new_palette);
        free(bits);
        return ObjectBusy;
    }
    free(bitmap->own_bits);
    free(bitmap->image.palette);
    bitmap->own_bits = bitmap->bits = bits;
    bitmap->stride = stride;
    bitmap->format = format;
    bitmap->image.palette = new_palette;
    image_unlock(&bitmap->image);
    return Ok;
}
