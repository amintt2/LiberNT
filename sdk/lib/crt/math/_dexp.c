/*
 * PROJECT:     LiberNT CRT
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Implementation of _dexp and _fdexp.
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <math.h>

short __cdecl _dscale(double *Px, long Lexp);
short __cdecl _dtest(double *Px);
short __cdecl _fdtest(float *Px);

#define LN2_HIGH 6.93147180369123816490e-01 /* the low 21 bits are zero, so that a product with 21 bits is exact */
#define LN2_LOW  1.90821492927058770002e-10

/* *Px = Y * e^*Px * 2^Eoff. The parts are combined last: e^*Px alone may be out of range where the result is not. */
short __cdecl _dexp(double *Px, double Y, long Eoff)
{
    double X = *Px;
    long long Power, Part, Scale;
    int Exponent;

    if (isnan(X) || isnan(Y))
    {
        *Px = X + Y;
        return _NANCODE;
    }
    if (isinf(X) || isinf(Y))
    {
        *Px = Y * exp(X);
        return _dtest(Px);
    }
    if (Y == 0.0)
    {
        *Px = Y;
        return 0;
    }

    /* Beyond this no Eoff brings the result back into range */
    if (X > 1500000000.0)
        X = 1500000000.0;
    else if (X < -1500000000.0)
        X = -1500000000.0;

    Power = (long long)floor(X / (LN2_HIGH + LN2_LOW) + 0.5);
    Part = Power / 65536 * 65536;
    X = ((X - (double)Part * LN2_HIGH) - (double)(Power - Part) * LN2_HIGH) - (double)Power * LN2_LOW;
    *Px = frexp(Y, &Exponent) * exp(X);

    /* Only the sum decides; its parts may each be far out of range and cancel */
    Scale = Power + Exponent + Eoff;
    if (Scale > 100000)
        Scale = 100000;
    else if (Scale < -100000)
        Scale = -100000;
    return _dscale(Px, (long)Scale);
}

short __cdecl _fdexp(float *Px, float Y, long Eoff)
{
    double X = *Px;

    _dexp(&X, Y, Eoff);
    *Px = (float)X;
    return _fdtest(Px);
}
