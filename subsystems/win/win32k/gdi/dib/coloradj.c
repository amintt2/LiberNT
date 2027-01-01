/*
 * PROJECT:     LiberNT win32k
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Color adjustment of halftone stretching
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <win32k.h>
#include "coloradj.h"

#define ONE 0x10000

/* 2 to the power of -1/2, -1/4, -1/8 ... in 1/65536 */
static const ULONG Roots[16] =
{
    46341, 55109, 60097, 62757, 64132, 64830, 65182, 65359, 65447, 65492, 65514, 65525, 65530, 65533, 65535, 65535
};

/* Value to the power of Exponent / 10000, all values in 1/65536. The kernel has no floating point here. */
static ULONG
Power(ULONG Value, ULONG Exponent)
{
    ULONGLONG Scaled;
    ULONG Bit, Fraction = 0, Shift = 0, Result, i;

    ASSERT(Value <= ONE);
    if (Value == 0 || Value == ONE || Exponent == 10000)
        return Value;

    while (Value < ONE)
    {
        Value <<= 1;
        Shift++;
    }
    for (Bit = ONE / 2; Bit; Bit >>= 1)
    {
        Value = (ULONG)(((ULONGLONG)Value * Value) >> 16);
        if (Value >= 2 * ONE)
        {
            Value >>= 1;
            Fraction |= Bit;
        }
    }

    Scaled = ((ULONGLONG)Shift * ONE - Fraction) * Exponent / 10000;
    if (Scaled >= 17 * ONE)
        return 0;
    Result = ONE;
    for (i = 0, Bit = ONE / 2; i < RTL_NUMBER_OF(Roots); i++, Bit >>= 1)
    {
        if (Scaled & Bit)
            Result = (ULONG)(((ULONGLONG)Result * Roots[i]) >> 16);
    }
    return Result >> (ULONG)(Scaled >> 16);
}

static BYTE
ClampToByte(LONG Value)
{
    return (BYTE)(Value < 0 ? 0 : Value > 255 ? 255 : Value);
}

BOOL
DIB_IsColorAdjusted(
    _In_ const COLORADJUSTMENT *pca)
{
    return (pca->caFlags & CA_NEGATIVE) ||
           pca->caRedGamma != 10000 || pca->caGreenGamma != 10000 || pca->caBlueGamma != 10000 ||
           pca->caReferenceBlack != REFERENCE_BLACK_MIN || pca->caReferenceWhite != REFERENCE_WHITE_MAX ||
           pca->caContrast || pca->caBrightness || pca->caColorfulness || pca->caRedGreenTint;
}

VOID
DIB_InitColorAdjuster(
    _Out_ PCOLOR_ADJUSTER Adjuster,
    _In_ const COLORADJUSTMENT *pca)
{
    const ULONG Gammas[3] = { pca->caRedGamma, pca->caGreenGamma, pca->caBlueGamma };
    LONG Black = pca->caReferenceBlack, White = pca->caReferenceWhite, Level, Value;
    ULONG Channel;

    ASSERT(Black < White);
    for (Channel = 0; Channel < 3; Channel++)
    {
        for (Level = 0; Level < 256; Level++)
        {
            Value = (LONG)(((LONGLONG)Level * 10000 - Black * 255LL) * ONE / (255LL * (White - Black)));
            Value = (LONG)Power(min(max(Value, 0), ONE), Gammas[Channel]);

            /* FIXME: only the direction and the range of contrast, brightness, colorfulness and tint are documented */
            Value = ONE / 2 + (LONG)((LONGLONG)(Value - ONE / 2) * (100 + pca->caContrast) / 100);
            Value += pca->caBrightness * ONE / 100;
            Value = min(max(Value, 0), ONE);
            Adjuster->Levels[Channel][Level] = (BYTE)((Value * 255 + ONE / 2) / ONE);
        }
    }
    Adjuster->Colorfulness = pca->caColorfulness;
    Adjuster->RedGreenTint = pca->caRedGreenTint;
    Adjuster->Negative = (pca->caFlags & CA_NEGATIVE) != 0;
}

VOID
DIB_AdjustColors(
    _In_ const COLOR_ADJUSTER *Adjuster,
    _Inout_updates_(Count) PULONG Pixels,
    _In_ ULONG Count)
{
    for (; Count; Count--, Pixels++)
    {
        LONG Red = Adjuster->Levels[0][(*Pixels >> 16) & 0xFF];
        LONG Green = Adjuster->Levels[1][(*Pixels >> 8) & 0xFF];
        LONG Blue = Adjuster->Levels[2][*Pixels & 0xFF];

        if (Adjuster->Colorfulness)
        {
            LONG Gray = (Red * 77 + Green * 150 + Blue * 29 + 128) >> 8;

            Red = ClampToByte(Gray + (Red - Gray) * (100 + Adjuster->Colorfulness) / 100);
            Green = ClampToByte(Gray + (Green - Gray) * (100 + Adjuster->Colorfulness) / 100);
            Blue = ClampToByte(Gray + (Blue - Gray) * (100 + Adjuster->Colorfulness) / 100);
        }
        if (Adjuster->RedGreenTint)
        {
            Red = ClampToByte(Red + Adjuster->RedGreenTint * 255 / 200);
            Green = ClampToByte(Green - Adjuster->RedGreenTint * 255 / 200);
        }
        *Pixels = (ULONG)Red << 16 | (ULONG)Green << 8 | (ULONG)Blue;
        if (Adjuster->Negative)
            *Pixels ^= 0xFFFFFF;
    }
}
