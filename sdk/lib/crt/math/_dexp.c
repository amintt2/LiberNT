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

#define LN2_HIGH 6.93147180369123816490e-01 /* the low 32 bits are zero, so that a product with an exponent is exact */
#define LN2_LOW  1.90821492927058770002e-10

/* *Px = Y * e^*Px * 2^Eoff. The parts are combined last: e^*Px alone may be out of range where the result is not. */
short __cdecl _dexp(double *Px, double Y, long Eoff)
{
    double X = *Px, Power;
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

    /* Further out no Y and no reasonable Eoff bring the result back into range; the conversions below stay exact */
    if (X > 1000000.0)
        X = 1000000.0;
    else if (X < -1000000.0)
        X = -1000000.0;
    if (Eoff > 1000000)
        Eoff = 1000000;
    else if (Eoff < -1000000)
        Eoff = -1000000;

    Power = floor(X / (LN2_HIGH + LN2_LOW) + 0.5);
    X = (X - Power * LN2_HIGH) - Power * LN2_LOW;
    *Px = frexp(Y, &Exponent) * exp(X);
    return _dscale(Px, (long)Power + Exponent + Eoff);
}

short __cdecl _fdexp(float *Px, float Y, long Eoff)
{
    double X = *Px;

    _dexp(&X, Y, Eoff);
    *Px = (float)X;
    return _fdtest(Px);
}
