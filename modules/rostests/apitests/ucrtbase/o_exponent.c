/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for _dexp, _fdexp, _dunscale and _except1 of ucrtbase and their _o_ exports
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "o_exports.h"
#include <fenv.h>
#include <float.h>
#include <limits.h>
#include <fpieee.h>
#include <math.h>

/*
 * _dexp computes y * e^x * 2^exponent and returns the class of the result
 * (P. J. Plauger, The Standard C Library, _Exp; corecrt_math.h of the SDK). The
 * numbers are those of the definition. A masked floating point exception gives
 * the default result of IEEE 754, one that is not masked is raised as EXCEPTION_FLT_OVERFLOW (0xC0000091).
 */

typedef short (__cdecl *DEXP)(double *, double, long);
typedef short (__cdecl *FDEXP)(float *, float, long);
typedef short (__cdecl *DUNSCALE)(short *, double *);
typedef double (__cdecl *EXCEPT1)(unsigned long, _FP_OPERATION_CODE, double, double, unsigned long, void *);

static const struct { double X, Y; long Exponent; double Expected; short Class; } Doubles[] =
{
    { 0.0, 1.0, 0, 1.0, _FINITE },
    { 0.0, -3.0, 2, -12.0, _FINITE },
    { 1.0, 1.0, 0, 2.718281828459045, _FINITE },
    { 1.0, 2.0, -1, 2.718281828459045, _FINITE },
    { -1.0, 1.0, 0, 0.36787944117144233, _FINITE },
    { 700.0, 1.0, 0, 1.0142320547350045e+304, _FINITE },
    /* e^x alone is too large or too small */
    { 710.0, 0.5, 0, 1.1169973830808557e+308, _FINITE },
    { 750.0, 1.0, -1082, 1.0148599616314599, _FINITE },
    { -750.0, 1.0, 1082, 0.9853576235212083, _FINITE },
    /* Large parts that cancel */
    { 800000.0, 1.0, -1154156, 1.0229326568908537, _FINITE },
    { -800000.0, 1.0, 1154156, 0.97758145979955691, _FINITE },
    { 800000.0, -3.0, -1154156, -3.068797970672561, _FINITE },
    { 2000000.0, 1.0, -2885391, 0.52916073777214645, _FINITE },
    { 1400000000.0, 1.0, -2019773012, 41683705619642.578, _FINITE },
    { -1400000000.0, 1.0, 2019773012, 2.3990189574910797e-14, _FINITE },
    { 1e300, 1.0, LONG_MIN, INFINITY, _INFCODE },
    { -1e300, -1.0, LONG_MAX, 0.0, 0 },
    { 1.0, 1.0, LONG_MAX, INFINITY, _INFCODE },
    { 1.0, 1.0, LONG_MIN, 0.0, 0 },
    { 800.0, 1.0, 0, INFINITY, _INFCODE },
    { 800.0, -1.0, 0, -INFINITY, _INFCODE },
    { -800.0, 1.0, 0, 0.0, 0 },
    { 0.0, 1.0, 2000, INFINITY, _INFCODE },
    { 0.0, 1.0, -2000, 0.0, 0 },
    { 5.0, 0.0, 0, 0.0, 0 },
    { INFINITY, 1.0, 0, INFINITY, _INFCODE },
    { -INFINITY, 1.0, 0, 0.0, 0 },
    { NAN, 1.0, 0, NAN, _NANCODE },
};

static BOOL IsClose(double Value, double Expected, double Epsilon)
{
    if (_isnan(Value) || _isnan(Expected))
        return _isnan(Value) && _isnan(Expected);
    if (!_finite(Value) || !_finite(Expected) || Expected == 0.0)
        return Value == Expected;
    return fabs(Value - Expected) <= 4 * Epsilon * fabs(Expected);
}

static void TestExp(void)
{
    unsigned int i;

    for (i = 0; i < _countof(Doubles); i++)
    {
        BOTH_TYPE(DEXP, "_dexp", "_o__ldexp",
            double Value = Doubles[i].X;
            short Class = pfn(&Value, Doubles[i].Y, Doubles[i].Exponent);
            ok(IsClose(Value, Doubles[i].Expected, DBL_EPSILON), "%s %u: %.17g, expected %.17g\n", Name, i, Value, Doubles[i].Expected);
            ok(Class == Doubles[i].Class, "%s %u: class %d, expected %d\n", Name, i, Class, Doubles[i].Class));
    }

    BOTH_TYPE(FDEXP, "_fdexp", "_o__fdexp",
        float Value = 1.0f;
        ok(pfn(&Value, 2.0f, 3) == _FINITE, "%s: wrong class\n", Name);
        ok(IsClose(Value, 43.49250925534472, FLT_EPSILON), "%s: %.9g\n", Name, Value);
        Value = 89.0f;
        ok(pfn(&Value, 1.0f, 0) == _INFCODE && Value == INFINITY, "%s: %.9g\n", Name, Value);
        Value = 89.0f;
        ok(pfn(&Value, 1.0f, -1) == _FINITE && IsClose(Value, 2.2448063e+38, FLT_EPSILON), "%s: %.9g\n", Name, Value);
        Value = 800000.0f;
        ok(pfn(&Value, 1.0f, -1154156) == _FINITE && IsClose(Value, 1.0229326568908537, FLT_EPSILON), "%s: %.9g\n", Name, Value);
        Value = -800000.0f;
        ok(pfn(&Value, -1.0f, 1154156) == _FINITE && IsClose(Value, -0.97758145979955691, FLT_EPSILON), "%s: %.9g\n", Name, Value);
        Value = -200.0f;
        ok(pfn(&Value, 1.0f, 0) == 0 && Value == 0.0f, "%s: %.9g\n", Name, Value));
}

static void TestUnscale(void)
{
    BOTH_TYPE(DUNSCALE, "_dunscale", "_o__dunscale",
        double Value = -12.0;
        short Exponent = 99;
        ok(pfn(&Exponent, &Value) == _FINITE, "%s: wrong class\n", Name);
        ok(Value == -0.75 && Exponent == 4, "%s: %g * 2^%d\n", Name, Value, Exponent);
        Value = INFINITY;
        ok(pfn(&Exponent, &Value) == _INFCODE && Exponent == 0, "%s: wrong infinity\n", Name));
}

#if defined(_M_AMD64) || defined(_M_IX86)
#ifdef _M_AMD64
#define ALL_MASKED 0x1f80
#define OVERFLOW_UNMASKED (0x1f80 & ~0x0400)
#else
#define ALL_MASKED 0x027f
#define OVERFLOW_UNMASKED (0x027f & ~0x0008)
#endif

static void TestExcept(void)
{
    static const struct { unsigned long Exceptions; double Result, Expected; int Flags; } Masked[] =
    {
        { 0x01, 5.0, INFINITY, FE_OVERFLOW },
        { 0x11, -5.0, -INFINITY, FE_OVERFLOW | FE_INEXACT },
        { 0x12, 5.0, 0.0, FE_UNDERFLOW | FE_INEXACT },
        { 0x04, INFINITY, INFINITY, FE_DIVBYZERO },
        { 0x08, NAN, NAN, FE_INVALID },
        { 0x10, 5.0, 5.0, FE_INEXACT },
    };
    unsigned int Control = _control87(0, 0), i;

    for (i = 0; i < _countof(Masked); i++)
    {
        BOTH_TYPE(EXCEPT1, "_except1", "_o__except1",
            double Value;
            int Flags;
            feclearexcept(FE_ALL_EXCEPT);
            Value = pfn(Masked[i].Exceptions, _FpCodeExp, 1.0, Masked[i].Result, ALL_MASKED, NULL);
            Flags = fetestexcept(FE_ALL_EXCEPT);
            /* The documentation of feraiseexcept: FE_INEXACT can come with FE_OVERFLOW and FE_UNDERFLOW unasked */
            if (Masked[i].Flags & (FE_OVERFLOW | FE_UNDERFLOW))
                Flags &= ~FE_INEXACT | Masked[i].Flags;
            ok(IsClose(Value, Masked[i].Expected, 0), "%s %u: %g, expected %g\n", Name, i, Value, Masked[i].Expected);
            ok(Flags == Masked[i].Flags, "%s %u: flags %#x, expected %#x\n", Name, i, Flags, Masked[i].Flags));
    }
    ok(_control87(0, 0) == Control, "The control word is %#x, expected %#x\n", _control87(0, 0), Control);

    BOTH_TYPE(EXCEPT1, "_except1", "_o__except1",
        DWORD Code = 0;
        __try
        {
            pfn(0x01, _FpCodeExp, 1.0, 5.0, OVERFLOW_UNMASKED, NULL);
        }
        __except (Code = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER)
        {
        }
        _clearfp();
        _control87(Control, _MCW_EM | _MCW_RC);
        ok(Code == 0xC0000091, "%s raised %#lx\n", Name, Code));
}
#endif

START_TEST(o_exponent)
{
    TestExp();
    TestUnscale();
#if defined(_M_AMD64) || defined(_M_IX86)
    TestExcept();
#endif
}
