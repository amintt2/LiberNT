/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the gamma functions of ucrtbase, their _o_ exports and msvcr120
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "o_exports.h"
#include <fenv.h>
#include <float.h>
#include <math.h>

/* The values follow from the definition of the functions. C11 7.12.8, F.10.5.3 and F.10.5.4 name the errors and the flags. */
typedef struct _CASE { const char *Base, *Twin; double X, Expected; int Error, Flags; } CASE;

typedef double (__cdecl *GAMMA)(double);
typedef float (__cdecl *GAMMAF)(float);
typedef int *(__cdecl *GETERRNO)(void);

static const CASE Doubles[] =
{
    { "lgamma", "_o_lgamma", 0.5, 0.5723649429247004, 0, 0 },
    { "lgamma", "_o_lgamma", 5.0, 3.178053830347945, 0, 0 },
    { "lgamma", "_o_lgamma", 10.0, 12.801827480081467, 0, 0 },
    { "lgamma", "_o_lgamma", 2.5, 0.2846828704729192, 0, 0 },
    { "lgamma", "_o_lgamma", 1.0, 0.0, 0, 0 },
    { "lgamma", "_o_lgamma", 2.0, 0.0, 0, 0 },
    { "lgamma", "_o_lgamma", 100.0, 359.1342053695754, 0, 0 },
    { "lgamma", "_o_lgamma", -0.5, 1.265512123484645, 0, 0 },
    { "lgamma", "_o_lgamma", 0.0, INFINITY, ERANGE, FE_DIVBYZERO },
    { "lgamma", "_o_lgamma", -3.0, INFINITY, ERANGE, FE_DIVBYZERO },
    { "lgamma", "_o_lgamma", NAN, NAN, 0, 0 },
    { "lgamma", "_o_lgamma", 1e200, 4.595170185988091e+202, 0, 0 },
    { "lgamma", "_o_lgamma", 1e306, INFINITY, ERANGE, FE_OVERFLOW },
    { "lgammal", "_o_lgammal", 0.5, 0.5723649429247004, 0, 0 },
    { "lgammal", "_o_lgammal", 5.0, 3.178053830347945, 0, 0 },
    { "lgammal", "_o_lgammal", 10.0, 12.801827480081467, 0, 0 },
    { "lgammal", "_o_lgammal", 2.5, 0.2846828704729192, 0, 0 },
    { "lgammal", "_o_lgammal", 1.0, 0.0, 0, 0 },
    { "lgammal", "_o_lgammal", 2.0, 0.0, 0, 0 },
    { "lgammal", "_o_lgammal", 100.0, 359.1342053695754, 0, 0 },
    { "lgammal", "_o_lgammal", -0.5, 1.265512123484645, 0, 0 },
    { "lgammal", "_o_lgammal", 0.0, INFINITY, ERANGE, FE_DIVBYZERO },
    { "lgammal", "_o_lgammal", -3.0, INFINITY, ERANGE, FE_DIVBYZERO },
    { "lgammal", "_o_lgammal", NAN, NAN, 0, 0 },
    { "lgammal", "_o_lgammal", 1e200, 4.595170185988091e+202, 0, 0 },
    { "lgammal", "_o_lgammal", 1e306, INFINITY, ERANGE, FE_OVERFLOW },
    { "tgamma", "_o_tgamma", 0.5, 1.7724538509055159, 0, 0 },
    { "tgamma", "_o_tgamma", 5.0, 24.0, 0, 0 },
    { "tgamma", "_o_tgamma", 1.5, 0.886226925452758, 0, 0 },
    { "tgamma", "_o_tgamma", 30.0, 8.841761993739702e+30, 0, 0 },
    { "tgamma", "_o_tgamma", 0.0, INFINITY, ERANGE, FE_DIVBYZERO },
    { "tgamma", "_o_tgamma", INFINITY, INFINITY, 0, 0 },
    { "tgamma", "_o_tgamma", 171.0, 7.257415615307999e+306, 0, 0 },
    { "tgamma", "_o_tgamma", 172.0, INFINITY, ERANGE, FE_OVERFLOW },
    { "tgamma", "_o_tgamma", -1.5, 2.3632718012073544, 0, 0 },
    { "tgamma", "_o_tgamma", NAN, NAN, 0, 0 },
    { "tgamma", "_o_tgamma", -1.0, NAN, EDOM, FE_INVALID },
    { "tgamma", "_o_tgamma", -0.0, -INFINITY, ERANGE, FE_DIVBYZERO },
    { "tgamma", "_o_tgamma", 200.0, INFINITY, ERANGE, FE_OVERFLOW },
    { "tgammal", "_o_tgammal", 0.5, 1.7724538509055159, 0, 0 },
    { "tgammal", "_o_tgammal", 5.0, 24.0, 0, 0 },
    { "tgammal", "_o_tgammal", 1.5, 0.886226925452758, 0, 0 },
    { "tgammal", "_o_tgammal", 30.0, 8.841761993739702e+30, 0, 0 },
    { "tgammal", "_o_tgammal", 0.0, INFINITY, ERANGE, FE_DIVBYZERO },
    { "tgammal", "_o_tgammal", INFINITY, INFINITY, 0, 0 },
    { "tgammal", "_o_tgammal", 171.0, 7.257415615307999e+306, 0, 0 },
    { "tgammal", "_o_tgammal", 172.0, INFINITY, ERANGE, FE_OVERFLOW },
    { "tgammal", "_o_tgammal", -1.5, 2.3632718012073544, 0, 0 },
    { "tgammal", "_o_tgammal", NAN, NAN, 0, 0 },
    { "tgammal", "_o_tgammal", -1.0, NAN, EDOM, FE_INVALID },
    { "tgammal", "_o_tgammal", -0.0, -INFINITY, ERANGE, FE_DIVBYZERO },
    { "tgammal", "_o_tgammal", 200.0, INFINITY, ERANGE, FE_OVERFLOW },
};

static const CASE Floats[] =
{
    { "lgammaf", "_o_lgammaf", 0.5, 0.5723649429247004, 0, 0 },
    { "lgammaf", "_o_lgammaf", 5.0, 3.178053830347945, 0, 0 },
    { "lgammaf", "_o_lgammaf", 10.0, 12.801827480081467, 0, 0 },
    { "lgammaf", "_o_lgammaf", 2.5, 0.2846828704729192, 0, 0 },
    { "lgammaf", "_o_lgammaf", 1.0, 0.0, 0, 0 },
    { "lgammaf", "_o_lgammaf", 2.0, 0.0, 0, 0 },
    { "lgammaf", "_o_lgammaf", 100.0, 359.1342053695754, 0, 0 },
    { "lgammaf", "_o_lgammaf", -0.5, 1.265512123484645, 0, 0 },
    { "lgammaf", "_o_lgammaf", 0.0, INFINITY, ERANGE, FE_DIVBYZERO },
    { "lgammaf", "_o_lgammaf", -3.0, INFINITY, ERANGE, FE_DIVBYZERO },
    { "lgammaf", "_o_lgammaf", NAN, NAN, 0, 0 },
    { "tgammaf", "_o_tgammaf", 0.5, 1.7724538509055159, 0, 0 },
    { "tgammaf", "_o_tgammaf", 5.0, 24.0, 0, 0 },
    { "tgammaf", "_o_tgammaf", 1.5, 0.886226925452758, 0, 0 },
    { "tgammaf", "_o_tgammaf", 30.0, 8.841761993739702e+30, 0, 0 },
    { "tgammaf", "_o_tgammaf", 0.0, INFINITY, ERANGE, FE_DIVBYZERO },
    { "tgammaf", "_o_tgammaf", INFINITY, INFINITY, 0, 0 },
    { "tgammaf", "_o_tgammaf", 36.0, INFINITY, ERANGE, FE_OVERFLOW },
    { "tgammaf", "_o_tgammaf", -1.5, 2.3632718012073544, 0, 0 },
    { "tgammaf", "_o_tgammaf", NAN, NAN, 0, 0 },
    { "tgammaf", "_o_tgammaf", -1.0, NAN, EDOM, FE_INVALID },
    { "tgammaf", "_o_tgammaf", -0.0, -INFINITY, ERANGE, FE_DIVBYZERO },
    { "tgammaf", "_o_tgammaf", 200.0, INFINITY, ERANGE, FE_OVERFLOW },
};

static BOOL IsClose(double Value, double Expected, double Epsilon)
{
    if (_isnan(Value) || _isnan(Expected))
        return _isnan(Value) && _isnan(Expected);
    if (!_finite(Value) || !_finite(Expected) || Expected == 0.0)
        return Value == Expected && _copysign(1.0, Value) == _copysign(1.0, Expected);
    return fabs(Value - Expected) <= 16 * Epsilon * fabs(Expected);
}

static void Check(const char *Name, const CASE *Case, double Value, double Epsilon, int Error)
{
    int Flags = fetestexcept(FE_INVALID | FE_DIVBYZERO | FE_OVERFLOW), Expected = Case->Error ? Case->Error : 12345;

    ok(IsClose(Value, Case->Expected, Epsilon), "%s(%.17g) is %.17g, expected %.17g\n", Name, Case->X, Value, Case->Expected);
    if (Case->Error || !_isnan(Case->X))
        ok(Error == Expected, "%s(%.17g) set errno to %d, expected %d\n", Name, Case->X, Error, Expected);
    ok(Flags == Case->Flags, "%s(%.17g) raised the flags %#x, expected %#x\n", Name, Case->X, Flags, Case->Flags);
}

static void TestTables(void)
{
    unsigned int i;

    for (i = 0; i < _countof(Doubles); i++)
    {
        BOTH_TYPE(GAMMA, Doubles[i].Base, Doubles[i].Twin,
            double Value;
            feclearexcept(FE_ALL_EXCEPT);
            errno = 12345;
            Value = pfn(Doubles[i].X);
            Check(Name, &Doubles[i], Value, DBL_EPSILON, errno));
    }
    for (i = 0; i < _countof(Floats); i++)
    {
        BOTH_TYPE(GAMMAF, Floats[i].Base, Floats[i].Twin,
            float Value;
            feclearexcept(FE_ALL_EXCEPT);
            errno = 12345;
            Value = pfn((float)Floats[i].X);
            Check(Name, &Floats[i], Value, FLT_EPSILON, errno));
    }
}

/* This library has an errno of its own */
static void TestOldLibrary(void)
{
    HMODULE Module = LoadLibraryW(L"msvcr120.dll");
    GETERRNO GetErrno;
    GAMMA Gamma, LogGamma;

    if (!Module)
    {
        skip("msvcr120.dll is not installed\n");
        return;
    }
    GetErrno = (GETERRNO)(void *)GetProcAddress(Module, "_errno");
    Gamma = (GAMMA)(void *)GetProcAddress(Module, "tgamma");
    LogGamma = (GAMMA)(void *)GetProcAddress(Module, "lgamma");
    ok(GetErrno && Gamma && LogGamma, "msvcr120 does not export the functions\n");
    if (GetErrno && Gamma && LogGamma)
    {
        *GetErrno() = 0;
        ok(IsClose(Gamma(172.0), INFINITY, 0), "tgamma(172) is finite\n");
        ok(*GetErrno() == ERANGE, "tgamma set errno to %d\n", *GetErrno());
        *GetErrno() = 0;
        ok(IsClose(LogGamma(-3.0), INFINITY, 0), "lgamma(-3) is finite\n");
        ok(*GetErrno() == ERANGE, "lgamma set errno to %d\n", *GetErrno());
        ok(IsClose(Gamma(5.0), 24.0, DBL_EPSILON), "tgamma(5) is wrong\n");
        ok(IsClose(LogGamma(5.0), 3.178053830347945, DBL_EPSILON), "lgamma(5) is wrong\n");
    }
    FreeLibrary(Module);
}

START_TEST(o_gamma)
{
    TestTables();
    TestOldLibrary();
}
