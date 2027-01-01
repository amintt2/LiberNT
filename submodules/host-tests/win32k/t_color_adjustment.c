/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Color adjustment values change the pixels of a halftone stretch in the documented direction
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "subsystems/win/win32k/gdi/dib/coloradj.c"
#include <hostrt.h>

static const COLORADJUSTMENT Default =
{
    sizeof(COLORADJUSTMENT), 0, ILLUMINANT_DEVICE_DEFAULT, 10000, 10000, 10000,
    REFERENCE_BLACK_MIN, REFERENCE_WHITE_MAX, 0, 0, 0, 0
};

static ULONG Adjust(const COLORADJUSTMENT *pca, ULONG Pixel)
{
    COLOR_ADJUSTER Adjuster;
    ULONG Pixels[3] = { 0xDEADBEEF, Pixel, 0xDEADBEEF };

    DIB_InitColorAdjuster(&Adjuster, pca);
    DIB_AdjustColors(&Adjuster, &Pixels[1], 1);
    HOST_CHECK(Pixels[0] == 0xDEADBEEF && Pixels[2] == 0xDEADBEEF);
    return Pixels[1];
}

static ULONG Gray(ULONG Level)
{
    return Level * 0x010101;
}

int main(void)
{
    static const WORD Gammas[] = { RGB_GAMMA_MIN, 5000, 9999, 10001, 20000, RGB_GAMMA_MAX };
    COLORADJUSTMENT ca = Default;
    ULONG i, Level, Last, Value;

    HOST_CHECK(!DIB_IsColorAdjusted(&ca));
    for (Level = 0; Level < 256; Level++)
        HOST_CHECK(Adjust(&ca, Gray(Level)) == Gray(Level));

    ca.caFlags = CA_NEGATIVE;
    HOST_CHECK(DIB_IsColorAdjusted(&ca));
    HOST_CHECK(Adjust(&ca, 0x0AC864) == 0xF5379B);
    HOST_CHECK(Adjust(&ca, 0xFF0AC864) == 0xF5379B);

    for (i = 0; i < RTL_NUMBER_OF(Gammas); i++)
    {
        ca = Default;
        ca.caRedGamma = Gammas[i];
        HOST_CHECK(DIB_IsColorAdjusted(&ca));
        HOST_CHECK(Adjust(&ca, 0) == 0);
        HOST_CHECK(Adjust(&ca, 0xFFFFFF) == 0xFFFFFF);
        for (Last = Level = 0; Level < 256; Level++, Last = Value)
        {
            Value = Adjust(&ca, Gray(Level));
            HOST_CHECK((Value & 0xFFFF) == (Gray(Level) & 0xFFFF));
            Value >>= 16;
            HOST_CHECK(Value >= Last);
            HOST_CHECK(Gammas[i] > 10000 ? Value <= Level : Value >= Level);
        }
    }
    ca = Default;
    ca.caGreenGamma = 20000;
    Value = (Adjust(&ca, Gray(128)) >> 8) & 0xFF;
    HOST_CHECK(Value >= 63 && Value <= 65);
    ca.caGreenGamma = 5000;
    Value = (Adjust(&ca, Gray(64)) >> 8) & 0xFF;
    HOST_CHECK(Value >= 127 && Value <= 129);

    ca = Default;
    ca.caReferenceBlack = REFERENCE_BLACK_MAX;
    ca.caReferenceWhite = REFERENCE_WHITE_MIN;
    HOST_CHECK(Adjust(&ca, Gray(100)) == 0);
    HOST_CHECK(Adjust(&ca, Gray(155)) == 0xFFFFFF);

    for (i = 0; i < 2; i++)
    {
        SHORT Amount = i ? 100 : -100;

        ca = Default;
        ca.caContrast = Amount;
        HOST_CHECK(Adjust(&ca, 0xFFFFFF) == (i ? 0xFFFFFF : 0x808080));
        ca = Default;
        ca.caBrightness = Amount;
        HOST_CHECK(Adjust(&ca, Gray(77)) == (i ? 0xFFFFFF : 0));
        ca = Default;
        ca.caColorfulness = Amount;
        HOST_CHECK(Adjust(&ca, Gray(77)) == Gray(77));
        Value = Adjust(&ca, 0x804020);
        if (i)
            HOST_CHECK((Value >> 16) > 0x80 && (Value & 0xFF) < 0x20);
        else
            HOST_CHECK(Value == Gray(Value & 0xFF));
        ca = Default;
        ca.caRedGreenTint = Amount;
        Value = Adjust(&ca, Gray(128));
        HOST_CHECK((Value & 0xFF) == 128);
        HOST_CHECK(i ? (Value >> 16) > ((Value >> 8) & 0xFF) : (Value >> 16) < ((Value >> 8) & 0xFF));
    }

    return HOST_CHECK_DONE();
}
