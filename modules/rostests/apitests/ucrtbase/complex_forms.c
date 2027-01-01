/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the float and long double forms of the complex and C99 functions
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "o_exports.h"
#include <float.h>
#include <math.h>

/* long double is double in this ABI; the compiler may think otherwise, so the types are written out */
typedef struct _CD { double Re, Im; } CD;
typedef struct _CF { float Re, Im; } CF;
typedef CD (__cdecl *UNARYD)(CD);
typedef CF (__cdecl *UNARYF)(CF);
typedef CD (__cdecl *BINARYD)(CD, CD);
typedef double (__cdecl *ANGLED)(CD);
typedef double (__cdecl *D1)(double);
typedef double (__cdecl *D2)(double, double);

typedef struct _CASE { const char *Name; CD Input, Expected; } CASE;

/* Principal values of the mathematical definitions */
static const CASE FloatCases[] =
{
    { "cacosf", { 0.5, -0.25 }, { 1.069187473519396, 0.28139605624529274 } },
    { "cacosf", { -1.5, 2.0 }, { 2.1773078449946515, -1.6224941488715938 } },
    { "cacoshf", { 0.5, -0.25 }, { 0.28139605624529274, -1.069187473519396 } },
    { "cacoshf", { -1.5, 2.0 }, { 1.6224941488715938, 2.1773078449946515 } },
    { "casinf", { 0.5, -0.25 }, { 0.5016088532755008, -0.28139605624529274 } },
    { "casinf", { -1.5, 2.0 }, { -0.6065115181997547, 1.6224941488715938 } },
    { "casinhf", { 0.5, -0.25 }, { 0.49267568342077056, -0.2243284526346675 } },
    { "casinhf", { -1.5, 2.0 }, { -1.6004100552346139, 0.887765146183905 } },
    { "catanf", { 0.5, -0.25 }, { 0.4842544903299662, -0.20058661813123432 } },
    { "catanf", { -1.5, 2.0 }, { -1.311223269671635, 0.3104282830771958 } },
    { "catanhf", { 0.5, -0.25 }, { 0.5003700000525311, -0.3143981432077165 } },
    { "catanhf", { -1.5, 2.0 }, { -0.22008968066202295, 1.2452579660726568 } },
    { "ccosf", { 0.5, -0.25 }, { 0.9051501505596068, 0.12110879604381165 } },
    { "ccosf", { -1.5, 2.0 }, { 0.26612719531354573, 3.617775073940137 } },
    { "ccoshf", { 0.5, -0.25 }, { 1.0925708047319176, -0.12892104172809826 } },
    { "ccoshf", { -1.5, 2.0 }, { -0.9789478196465577, -1.936148329510507 } },
    { "csinf", { 0.5, -0.25 }, { 0.494485780933195, -0.22168816414957482 } },
    { "csinf", { -1.5, 2.0 }, { -3.752771340479298, 0.25655395609048176 } },
    { "csinhf", { 0.5, -0.25 }, { 0.504895714387995, -0.2789791283502615 } },
    { "csinhf", { -1.5, 2.0 }, { 0.8860929093625314, 2.139040009980677 } },
    { "ctanf", { 0.5, -0.25 }, { 0.504500702698564, -0.31242069250258875 } },
    { "ctanf", { -1.5, 2.0 }, { -0.005362060922003057, 1.036920282100185 } },
    { "ctanhf", { 0.5, -0.25 }, { 0.4854872810241353, -0.19805544995134958 } },
    { "ctanhf", { -1.5, 2.0 }, { -1.064144399176537, -0.08039101531016819 } },
    { "clog10f", { 0.5, -0.25 }, { -0.25257498915995297, -0.20135959813668655 } },
    { "cprojf", { 0.5, -0.25 }, { 0.5, -0.25 } },
    { "cprojf", { INFINITY, -2.0 }, { INFINITY, -0.0 } },
};

static const CASE LongCases[] =
{
    { "cacosl", { 0.5, -0.25 }, { 1.069187473519396, 0.28139605624529274 } },
    { "cacosl", { -1.5, 2.0 }, { 2.1773078449946515, -1.6224941488715938 } },
    { "cacoshl", { 0.5, -0.25 }, { 0.28139605624529274, -1.069187473519396 } },
    { "cacoshl", { -1.5, 2.0 }, { 1.6224941488715938, 2.1773078449946515 } },
    { "casinl", { 0.5, -0.25 }, { 0.5016088532755008, -0.28139605624529274 } },
    { "casinl", { -1.5, 2.0 }, { -0.6065115181997547, 1.6224941488715938 } },
    { "casinhl", { 0.5, -0.25 }, { 0.49267568342077056, -0.2243284526346675 } },
    { "casinhl", { -1.5, 2.0 }, { -1.6004100552346139, 0.887765146183905 } },
    { "catanl", { 0.5, -0.25 }, { 0.4842544903299662, -0.20058661813123432 } },
    { "catanl", { -1.5, 2.0 }, { -1.311223269671635, 0.3104282830771958 } },
    { "catanhl", { 0.5, -0.25 }, { 0.5003700000525311, -0.3143981432077165 } },
    { "catanhl", { -1.5, 2.0 }, { -0.22008968066202295, 1.2452579660726568 } },
    { "ccosl", { 0.5, -0.25 }, { 0.9051501505596068, 0.12110879604381165 } },
    { "ccosl", { -1.5, 2.0 }, { 0.26612719531354573, 3.617775073940137 } },
    { "ccoshl", { 0.5, -0.25 }, { 1.0925708047319176, -0.12892104172809826 } },
    { "ccoshl", { -1.5, 2.0 }, { -0.9789478196465577, -1.936148329510507 } },
    { "cexpl", { 0.5, -0.25 }, { 1.5974665191199127, -0.4079001700783598 } },
    { "cexpl", { -1.5, 2.0 }, { -0.09285491028402633, 0.2028916804701695 } },
    { "clogl", { 0.5, -0.25 }, { -0.5815754049028404, -0.4636476090008061 } },
    { "clogl", { -1.5, 2.0 }, { 0.9162907318741551, 2.214297435588181 } },
    { "csinl", { 0.5, -0.25 }, { 0.494485780933195, -0.22168816414957482 } },
    { "csinl", { -1.5, 2.0 }, { -3.752771340479298, 0.25655395609048176 } },
    { "csinhl", { 0.5, -0.25 }, { 0.504895714387995, -0.2789791283502615 } },
    { "csinhl", { -1.5, 2.0 }, { 0.8860929093625314, 2.139040009980677 } },
    { "ctanl", { 0.5, -0.25 }, { 0.504500702698564, -0.31242069250258875 } },
    { "ctanl", { -1.5, 2.0 }, { -0.005362060922003057, 1.036920282100185 } },
    { "ctanhl", { 0.5, -0.25 }, { 0.4854872810241353, -0.19805544995134958 } },
    { "ctanhl", { -1.5, 2.0 }, { -1.064144399176537, -0.08039101531016819 } },
    { "clog10l", { 0.5, -0.25 }, { -0.25257498915995297, -0.20135959813668655 } },
    { "conjl", { 0.5, -0.25 }, { 0.5, 0.25 } },
    { "conjl", { -1.5, 2.0 }, { -1.5, -2.0 } },
};

static BOOL IsClose(double Value, double Expected, double Epsilon)
{
    if (!_finite(Value) || !_finite(Expected) || Expected == 0.0)
        return Value == Expected && _copysign(1.0, Value) == _copysign(1.0, Expected);
    return fabs(Value - Expected) <= 16 * Epsilon * (1 + fabs(Expected));
}

static void CheckComplex(const char *Name, CD Value, CD Expected, double Epsilon)
{
    ok(IsClose(Value.Re, Expected.Re, Epsilon) && IsClose(Value.Im, Expected.Im, Epsilon),
       "%s: %.17g%+.17gi, expected %.17g%+.17gi\n", Name, Value.Re, Value.Im, Expected.Re, Expected.Im);
}

START_TEST(complex_forms)
{
    CD Base = { 0.5, -0.25 }, Exponent = { 1.5, 0.5 }, Power = { 0.29081019585130535, -0.4395076785423725 };
    UNARYF Unary;
    UNARYD UnaryLong;
    BINARYD Pow;
    ANGLED Angle;
    D1 Trunc;
    D2 Binary;
    unsigned int i;

    for (i = 0; i < _countof(FloatCases); i++)
    {
        const CASE *Case = &FloatCases[i];
        CF Input = { (float)Case->Input.Re, (float)Case->Input.Im };

        Unary = (UNARYF)GetCrtExport(Case->Name);
        if (Unary)
        {
            CF Value = Unary(Input);
            CD Wide = { Value.Re, Value.Im };
            CheckComplex(Case->Name, Wide, Case->Expected, FLT_EPSILON);
        }
    }
    for (i = 0; i < _countof(LongCases); i++)
    {
        UnaryLong = (UNARYD)GetCrtExport(LongCases[i].Name);
        if (UnaryLong)
            CheckComplex(LongCases[i].Name, UnaryLong(LongCases[i].Input), LongCases[i].Expected, DBL_EPSILON);
    }
    Pow = (BINARYD)GetCrtExport("cpowl");
    if (Pow)
        CheckComplex("cpowl", Pow(Base, Exponent), Power, DBL_EPSILON);
    Angle = (ANGLED)GetCrtExport("cargl");
    if (Angle)
        ok(IsClose(Angle(Base), -0.4636476090008061, DBL_EPSILON), "cargl: %.17g\n", Angle(Base));

    Trunc = (D1)GetCrtExport("truncl");
    if (Trunc)
        ok(Trunc(2.75) == 2.0 && Trunc(-2.75) == -2.0 && Trunc(INFINITY) == INFINITY, "truncl: wrong value\n");
    Binary = (D2)GetCrtExport("fdiml");
    if (Binary)
        ok(Binary(5.0, 3.0) == 2.0 && Binary(3.0, 5.0) == 0.0 && _isnan(Binary(NAN, 1.0)), "fdiml: wrong value\n");
    Binary = (D2)GetCrtExport("fmaxl");
    if (Binary)
        ok(Binary(5.0, 3.0) == 5.0 && Binary(-5.0, 3.0) == 3.0 && Binary(NAN, 1.0) == 1.0, "fmaxl: wrong value\n");
    Binary = (D2)GetCrtExport("fminl");
    if (Binary)
        ok(Binary(5.0, 3.0) == 3.0 && Binary(-5.0, 3.0) == -5.0 && Binary(1.0, NAN) == 1.0, "fminl: wrong value\n");
}
