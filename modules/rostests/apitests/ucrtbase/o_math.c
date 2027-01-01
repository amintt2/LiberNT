/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the floating-point functions of ucrtbase and their _o_ exports
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "o_exports.h"
#include <fenv.h>
#include <float.h>
#include <math.h>

/*
 * No public source describes these functions, so their expectations are not verified: _d_int, _dclass, _dlog, _dnorm, _dpcomp, _dpoly, _dscale, _dsign,
 * _dsin, _dtest and their _fd and _ld forms.
 */

/*
 * The values follow from the mathematical definitions, rounded to double. C11 F.10 names the flags: "invalid" for a domain error,
 * "overflow" for a result that is too large, and neither of them, nor "divide-by-zero", without an error.
 * errno keeps its value without an error. It is not checked for a NaN, where the documentation of some functions names _DOMAIN.
 */
typedef struct _CASE1 { const char *Base, *Twin; double X, Expected; int Error; } CASE1;
typedef struct _CASE2 { const char *Base, *Twin; double X, Y, Expected; int Error; } CASE2;

typedef double (__cdecl *D1)(double);
typedef float (__cdecl *F1)(float);
typedef double (__cdecl *D2)(double, double);
typedef float (__cdecl *F2)(float, float);
typedef float (__cdecl *FD2)(float, double);
typedef double (__cdecl *D3)(double, double, double);
typedef float (__cdecl *F3)(float, float, float);
typedef double (__cdecl *DP)(double, double *);
typedef double (__cdecl *DI)(double, int);
typedef double (__cdecl *DL)(double, long);
typedef float (__cdecl *FI)(float, int);
typedef float (__cdecl *FL)(float, long);
typedef double (__cdecl *BESSELN)(int, double);
typedef long (__cdecl *LD)(double);
typedef long (__cdecl *LF)(float);
typedef long long (__cdecl *LLD)(double);
typedef long long (__cdecl *LLF)(float);
typedef double (__cdecl *DQ)(double, double, int *);
typedef float (__cdecl *FQ)(float, float, int *);
typedef double (__cdecl *NAND)(const char *);
typedef float (__cdecl *NANF)(const char *);
typedef short (__cdecl *CLASSD)(double);
typedef int (__cdecl *SIGND)(double);
typedef int (__cdecl *COMPD)(double, double);
typedef short (__cdecl *TESTD)(double *);
typedef short (__cdecl *SCALED)(double *, long);
typedef double (__cdecl *DU)(double, unsigned int);
typedef float (__cdecl *FU)(float, unsigned int);
typedef short (__cdecl *INTD)(double *, short);
typedef short (__cdecl *INTF)(float *, short);
typedef short (__cdecl *NORMD)(unsigned short *);
typedef double (__cdecl *POLYD)(double, const double *, int);

static const CASE1 Double1[] =
{
    { "acos", "_o_acos", 0.5, 1.0471975511965979, 0 },
    { "acos", "_o_acos", -1.0, 3.141592653589793, 0 },
    { "acos", "_o_acos", 0.25, 1.318116071652818, 0 },
    { "acos", "_o_acos", NAN, NAN, 0 },
    { "acos", "_o_acos", 2.0, NAN, EDOM },
    { "acosh", "_o_acosh", 1.0, 0.0, 0 },
    { "acosh", "_o_acosh", 1.5, 0.9624236501192069, 0 },
    { "acosh", "_o_acosh", 10.0, 2.993222846126381, 0 },
    { "acosh", "_o_acosh", NAN, NAN, 0 },
    { "acosh", "_o_acosh", 0.5, NAN, EDOM },
    { "asin", "_o_asin", 0.5, 0.5235987755982989, 0 },
    { "asin", "_o_asin", -1.0, -1.5707963267948966, 0 },
    { "asin", "_o_asin", 0.25, 0.25268025514207865, 0 },
    { "asin", "_o_asin", NAN, NAN, 0 },
    { "asin", "_o_asin", -2.0, NAN, EDOM },
    { "asin", "_o_asin", -0.0, -0.0, 0 },
    { "asinh", "_o_asinh", 0.5, 0.48121182505960347, 0 },
    { "asinh", "_o_asinh", -2.0, -1.4436354751788103, 0 },
    { "asinh", "_o_asinh", 10.0, 2.99822295029797, 0 },
    { "asinh", "_o_asinh", NAN, NAN, 0 },
    { "asinh", "_o_asinh", -0.0, -0.0, 0 },
    { "atan", "_o_atan", 0.5, 0.4636476090008061, 0 },
    { "atan", "_o_atan", -1.0, -0.7853981633974483, 0 },
    { "atan", "_o_atan", 10.0, 1.4711276743037347, 0 },
    { "atan", "_o_atan", NAN, NAN, 0 },
    { "atan", "_o_atan", -0.0, -0.0, 0 },
    { "atanh", "_o_atanh", 0.5, 0.5493061443340549, 0 },
    { "atanh", "_o_atanh", -0.25, -0.25541281188299536, 0 },
    { "atanh", "_o_atanh", NAN, NAN, 0 },
    { "atanh", "_o_atanh", -0.0, -0.0, 0 },
    { "cbrt", "_o_cbrt", 27.0, 3.0, 0 },
    { "cbrt", "_o_cbrt", -8.0, -2.0, 0 },
    { "cbrt", "_o_cbrt", 2.0, 1.259921049894873, 0 },
    { "cbrt", "_o_cbrt", NAN, NAN, 0 },
    { "cbrt", "_o_cbrt", -0.0, -0.0, 0 },
    { "ceil", "_o_ceil", 1.25, 2.0, 0 },
    { "ceil", "_o_ceil", -1.25, -1.0, 0 },
    { "ceil", "_o_ceil", 3.0, 3.0, 0 },
    { "ceil", "_o_ceil", NAN, NAN, 0 },
    { "ceil", "_o_ceil", -0.0, -0.0, 0 },
    { "cos", "_o_cos", 0.5, 0.8775825618903728, 0 },
    { "cos", "_o_cos", 2.0, -0.4161468365471424, 0 },
    { "cos", "_o_cos", -1.0, 0.5403023058681398, 0 },
    { "cos", "_o_cos", NAN, NAN, 0 },
    { "cosh", "_o_cosh", 0.5, 1.1276259652063807, 0 },
    { "cosh", "_o_cosh", -2.0, 3.7621956910836314, 0 },
    { "cosh", "_o_cosh", 0.0, 1.0, 0 },
    { "cosh", "_o_cosh", NAN, NAN, 0 },
    { "cosh", "_o_cosh", 10000.0, INFINITY, ERANGE },
    { "erf", "_o_erf", 0.5, 0.5204998778130465, 0 },
    { "erf", "_o_erf", -1.0, -0.8427007929497149, 0 },
    { "erf", "_o_erf", 0.0, 0.0, 0 },
    { "erf", "_o_erf", NAN, NAN, 0 },
    { "erf", "_o_erf", -0.0, -0.0, 0 },
    { "erfc", "_o_erfc", 0.5, 0.4795001221869534, 0 },
    { "erfc", "_o_erfc", -1.0, 1.842700792949715, 0 },
    { "erfc", "_o_erfc", 2.0, 0.004677734981047265, 0 },
    { "erfc", "_o_erfc", NAN, NAN, 0 },
    { "exp", "_o_exp", 1.0, 2.718281828459045, 0 },
    { "exp", "_o_exp", -2.0, 0.1353352832366127, 0 },
    { "exp", "_o_exp", 0.0, 1.0, 0 },
    { "exp", "_o_exp", NAN, NAN, 0 },
    { "exp", "_o_exp", 10000.0, INFINITY, ERANGE },
    { "exp2", "_o_exp2", 3.0, 8.0, 0 },
    { "exp2", "_o_exp2", -1.0, 0.5, 0 },
    { "exp2", "_o_exp2", 0.5, 1.4142135623730951, 0 },
    { "exp2", "_o_exp2", NAN, NAN, 0 },
    { "fabs", "_o_fabs", -1.5, 1.5, 0 },
    { "fabs", "_o_fabs", 2.0, 2.0, 0 },
    { "fabs", "_o_fabs", NAN, NAN, 0 },
    { "floor", "_o_floor", 1.75, 1.0, 0 },
    { "floor", "_o_floor", -1.25, -2.0, 0 },
    { "floor", "_o_floor", 3.0, 3.0, 0 },
    { "floor", "_o_floor", NAN, NAN, 0 },
    { "floor", "_o_floor", -0.0, -0.0, 0 },
    { "log", "_o_log", 2.0, 0.6931471805599453, 0 },
    { "log", "_o_log", 10.0, 2.302585092994046, 0 },
    { "log", "_o_log", 0.5, -0.6931471805599453, 0 },
    { "log", "_o_log", NAN, NAN, 0 },
    { "log", "_o_log", -1.0, NAN, EDOM },
    { "log10", "_o_log10", 1000.0, 3.0, 0 },
    { "log10", "_o_log10", 2.0, 0.3010299956639812, 0 },
    { "log10", "_o_log10", 0.5, -0.3010299956639812, 0 },
    { "log10", "_o_log10", NAN, NAN, 0 },
    { "log10", "_o_log10", -1.0, NAN, EDOM },
    { "log1p", "_o_log1p", 1.0, 0.6931471805599453, 0 },
    { "log1p", "_o_log1p", -0.5, -0.6931471805599453, 0 },
    { "log1p", "_o_log1p", 1e-10, 9.999999999500001e-11, 0 },
    { "log1p", "_o_log1p", NAN, NAN, 0 },
    { "log1p", "_o_log1p", -0.0, -0.0, 0 },
    { "log2", "_o_log2", 8.0, 3.0, 0 },
    { "log2", "_o_log2", 10.0, 3.321928094887362, 0 },
    { "log2", "_o_log2", 0.5, -1.0, 0 },
    { "log2", "_o_log2", NAN, NAN, 0 },
    { "logb", "_o_logb", 8.0, 3.0, 0 },
    { "logb", "_o_logb", -10.0, 3.0, 0 },
    { "logb", "_o_logb", 0.375, -2.0, 0 },
    { "logb", "_o_logb", NAN, NAN, 0 },
    { "_logb", "_o__logb", 8.0, 3.0, 0 },
    { "_logb", "_o__logb", -10.0, 3.0, 0 },
    { "_logb", "_o__logb", 0.375, -2.0, 0 },
    { "_logb", "_o__logb", NAN, NAN, 0 },
    { "nearbyint", "_o_nearbyint", 2.5, 2.0, 0 },
    { "nearbyint", "_o_nearbyint", 3.5, 4.0, 0 },
    { "nearbyint", "_o_nearbyint", -1.5, -2.0, 0 },
    { "nearbyint", "_o_nearbyint", 0.4, 0.0, 0 },
    { "nearbyint", "_o_nearbyint", NAN, NAN, 0 },
    { "rint", "_o_rint", 2.5, 2.0, 0 },
    { "rint", "_o_rint", 3.5, 4.0, 0 },
    { "rint", "_o_rint", -1.5, -2.0, 0 },
    { "rint", "_o_rint", 0.4, 0.0, 0 },
    { "rint", "_o_rint", NAN, NAN, 0 },
    { "rint", "_o_rint", -0.0, -0.0, 0 },
    { "round", "_o_round", 2.5, 3.0, 0 },
    { "round", "_o_round", -2.5, -3.0, 0 },
    { "round", "_o_round", 0.4, 0.0, 0 },
    { "round", "_o_round", NAN, NAN, 0 },
    { "round", "_o_round", -0.0, -0.0, 0 },
    { "sin", "_o_sin", 0.5, 0.479425538604203, 0 },
    { "sin", "_o_sin", 2.0, 0.9092974268256817, 0 },
    { "sin", "_o_sin", -1.0, -0.8414709848078965, 0 },
    { "sin", "_o_sin", NAN, NAN, 0 },
    { "sin", "_o_sin", -0.0, -0.0, 0 },
    { "sinh", "_o_sinh", 0.5, 0.5210953054937474, 0 },
    { "sinh", "_o_sinh", -2.0, -3.6268604078470186, 0 },
    { "sinh", "_o_sinh", NAN, NAN, 0 },
    { "sinh", "_o_sinh", -10000.0, -INFINITY, ERANGE },
    { "sinh", "_o_sinh", -0.0, -0.0, 0 },
    { "sqrt", "_o_sqrt", 2.0, 1.4142135623730951, 0 },
    { "sqrt", "_o_sqrt", 144.0, 12.0, 0 },
    { "sqrt", "_o_sqrt", 0.25, 0.5, 0 },
    { "sqrt", "_o_sqrt", NAN, NAN, 0 },
    { "sqrt", "_o_sqrt", -1.0, NAN, EDOM },
    { "sqrt", "_o_sqrt", -0.0, -0.0, 0 },
    { "tan", "_o_tan", 0.5, 0.5463024898437905, 0 },
    { "tan", "_o_tan", 2.0, -2.185039863261519, 0 },
    { "tan", "_o_tan", -1.0, -1.5574077246549023, 0 },
    { "tan", "_o_tan", NAN, NAN, 0 },
    { "tan", "_o_tan", -0.0, -0.0, 0 },
    { "tanh", "_o_tanh", 0.5, 0.46211715726000974, 0 },
    { "tanh", "_o_tanh", -2.0, -0.9640275800758169, 0 },
    { "tanh", "_o_tanh", NAN, NAN, 0 },
    { "tanh", "_o_tanh", -0.0, -0.0, 0 },
    { "acoshl", "_o_acoshl", 1.0, 0.0, 0 },
    { "acoshl", "_o_acoshl", 1.5, 0.9624236501192069, 0 },
    { "acoshl", "_o_acoshl", 10.0, 2.993222846126381, 0 },
    { "acoshl", "_o_acoshl", NAN, NAN, 0 },
    { "acoshl", "_o_acoshl", 0.5, NAN, EDOM },
    { "asinhl", "_o_asinhl", 0.5, 0.48121182505960347, 0 },
    { "asinhl", "_o_asinhl", -2.0, -1.4436354751788103, 0 },
    { "asinhl", "_o_asinhl", 10.0, 2.99822295029797, 0 },
    { "asinhl", "_o_asinhl", NAN, NAN, 0 },
    { "atanhl", "_o_atanhl", 0.5, 0.5493061443340549, 0 },
    { "atanhl", "_o_atanhl", -0.25, -0.25541281188299536, 0 },
    { "atanhl", "_o_atanhl", NAN, NAN, 0 },
    { "erfcl", "_o_erfcl", 0.5, 0.4795001221869534, 0 },
    { "erfcl", "_o_erfcl", -1.0, 1.842700792949715, 0 },
    { "erfcl", "_o_erfcl", 2.0, 0.004677734981047265, 0 },
    { "erfcl", "_o_erfcl", NAN, NAN, 0 },
    { "erfl", "_o_erfl", 0.5, 0.5204998778130465, 0 },
    { "erfl", "_o_erfl", -1.0, -0.8427007929497149, 0 },
    { "erfl", "_o_erfl", 0.0, 0.0, 0 },
    { "erfl", "_o_erfl", NAN, NAN, 0 },
    { "exp2l", "_o_exp2l", 3.0, 8.0, 0 },
    { "exp2l", "_o_exp2l", -1.0, 0.5, 0 },
    { "exp2l", "_o_exp2l", 0.5, 1.4142135623730951, 0 },
    { "exp2l", "_o_exp2l", NAN, NAN, 0 },
    { "log1pl", "_o_log1pl", 1.0, 0.6931471805599453, 0 },
    { "log1pl", "_o_log1pl", -0.5, -0.6931471805599453, 0 },
    { "log1pl", "_o_log1pl", 1e-10, 9.999999999500001e-11, 0 },
    { "log1pl", "_o_log1pl", NAN, NAN, 0 },
    { "log2l", "_o_log2l", 8.0, 3.0, 0 },
    { "log2l", "_o_log2l", 10.0, 3.321928094887362, 0 },
    { "log2l", "_o_log2l", 0.5, -1.0, 0 },
    { "log2l", "_o_log2l", NAN, NAN, 0 },
    { "logbl", "_o_logbl", 8.0, 3.0, 0 },
    { "logbl", "_o_logbl", -10.0, 3.0, 0 },
    { "logbl", "_o_logbl", 0.375, -2.0, 0 },
    { "logbl", "_o_logbl", NAN, NAN, 0 },
    { "nearbyintl", "_o_nearbyintl", 2.5, 2.0, 0 },
    { "nearbyintl", "_o_nearbyintl", 3.5, 4.0, 0 },
    { "nearbyintl", "_o_nearbyintl", -1.5, -2.0, 0 },
    { "nearbyintl", "_o_nearbyintl", 0.4, 0.0, 0 },
    { "nearbyintl", "_o_nearbyintl", NAN, NAN, 0 },
    { "rintl", "_o_rintl", 2.5, 2.0, 0 },
    { "rintl", "_o_rintl", 3.5, 4.0, 0 },
    { "rintl", "_o_rintl", -1.5, -2.0, 0 },
    { "rintl", "_o_rintl", 0.4, 0.0, 0 },
    { "rintl", "_o_rintl", NAN, NAN, 0 },
    { "roundl", "_o_roundl", 2.5, 3.0, 0 },
    { "roundl", "_o_roundl", -2.5, -3.0, 0 },
    { "roundl", "_o_roundl", 0.4, 0.0, 0 },
    { "roundl", "_o_roundl", NAN, NAN, 0 },
    { "_j0", "_o__j0", 1.0, 0.7651976865579666, 0 },
    { "_j0", "_o__j0", 2.0, 0.22389077914123565, 0 },
    { "_j1", "_o__j1", 1.0, 0.4400505857449335, 0 },
    { "_j1", "_o__j1", 2.0, 0.5767248077568734, 0 },
    { "_y0", "_o__y0", 1.0, 0.08825696421567697, 0 },
    { "_y0", "_o__y0", 2.0, 0.5103756726497451, 0 },
    { "_y1", "_o__y1", 1.0, -0.7812128213002887, 0 },
    { "_y1", "_o__y1", 2.0, -0.10703243154093755, 0 },
};

static const CASE1 Float1[] =
{
    { "acosf", "_o_acosf", 0.5, 1.0471975511965979, 0 },
    { "acosf", "_o_acosf", -1.0, 3.141592653589793, 0 },
    { "acosf", "_o_acosf", 0.25, 1.318116071652818, 0 },
    { "acosf", "_o_acosf", NAN, NAN, 0 },
    { "acosf", "_o_acosf", 2.0, NAN, EDOM },
    { "acoshf", "_o_acoshf", 1.0, 0.0, 0 },
    { "acoshf", "_o_acoshf", 1.5, 0.9624236501192069, 0 },
    { "acoshf", "_o_acoshf", 10.0, 2.993222846126381, 0 },
    { "acoshf", "_o_acoshf", NAN, NAN, 0 },
    { "acoshf", "_o_acoshf", 0.5, NAN, EDOM },
    { "asinf", "_o_asinf", 0.5, 0.5235987755982989, 0 },
    { "asinf", "_o_asinf", -1.0, -1.5707963267948966, 0 },
    { "asinf", "_o_asinf", 0.25, 0.25268025514207865, 0 },
    { "asinf", "_o_asinf", NAN, NAN, 0 },
    { "asinf", "_o_asinf", -2.0, NAN, EDOM },
    { "asinf", "_o_asinf", -0.0, -0.0, 0 },
    { "asinhf", "_o_asinhf", 0.5, 0.48121182505960347, 0 },
    { "asinhf", "_o_asinhf", -2.0, -1.4436354751788103, 0 },
    { "asinhf", "_o_asinhf", 10.0, 2.99822295029797, 0 },
    { "asinhf", "_o_asinhf", NAN, NAN, 0 },
    { "asinhf", "_o_asinhf", -0.0, -0.0, 0 },
    { "atanf", "_o_atanf", 0.5, 0.4636476090008061, 0 },
    { "atanf", "_o_atanf", -1.0, -0.7853981633974483, 0 },
    { "atanf", "_o_atanf", 10.0, 1.4711276743037347, 0 },
    { "atanf", "_o_atanf", NAN, NAN, 0 },
    { "atanf", "_o_atanf", -0.0, -0.0, 0 },
    { "atanhf", "_o_atanhf", 0.5, 0.5493061443340549, 0 },
    { "atanhf", "_o_atanhf", -0.25, -0.25541281188299536, 0 },
    { "atanhf", "_o_atanhf", NAN, NAN, 0 },
    { "atanhf", "_o_atanhf", -0.0, -0.0, 0 },
    { "cbrtf", "_o_cbrtf", 27.0, 3.0, 0 },
    { "cbrtf", "_o_cbrtf", -8.0, -2.0, 0 },
    { "cbrtf", "_o_cbrtf", 2.0, 1.259921049894873, 0 },
    { "cbrtf", "_o_cbrtf", NAN, NAN, 0 },
    { "cbrtf", "_o_cbrtf", -0.0, -0.0, 0 },
    { "ceilf", "_o_ceilf", 1.25, 2.0, 0 },
    { "ceilf", "_o_ceilf", -1.25, -1.0, 0 },
    { "ceilf", "_o_ceilf", 3.0, 3.0, 0 },
    { "ceilf", "_o_ceilf", NAN, NAN, 0 },
    { "ceilf", "_o_ceilf", -0.0, -0.0, 0 },
    { "cosf", "_o_cosf", 0.5, 0.8775825618903728, 0 },
    { "cosf", "_o_cosf", 2.0, -0.4161468365471424, 0 },
    { "cosf", "_o_cosf", -1.0, 0.5403023058681398, 0 },
    { "cosf", "_o_cosf", NAN, NAN, 0 },
    { "coshf", "_o_coshf", 0.5, 1.1276259652063807, 0 },
    { "coshf", "_o_coshf", -2.0, 3.7621956910836314, 0 },
    { "coshf", "_o_coshf", 0.0, 1.0, 0 },
    { "coshf", "_o_coshf", NAN, NAN, 0 },
    { "coshf", "_o_coshf", 10000.0, INFINITY, ERANGE },
    { "erfcf", "_o_erfcf", 0.5, 0.4795001221869534, 0 },
    { "erfcf", "_o_erfcf", -1.0, 1.842700792949715, 0 },
    { "erfcf", "_o_erfcf", 2.0, 0.004677734981047265, 0 },
    { "erfcf", "_o_erfcf", NAN, NAN, 0 },
    { "erff", "_o_erff", 0.5, 0.5204998778130465, 0 },
    { "erff", "_o_erff", -1.0, -0.8427007929497149, 0 },
    { "erff", "_o_erff", 0.0, 0.0, 0 },
    { "erff", "_o_erff", NAN, NAN, 0 },
    { "erff", "_o_erff", -0.0, -0.0, 0 },
    { "exp2f", "_o_exp2f", 3.0, 8.0, 0 },
    { "exp2f", "_o_exp2f", -1.0, 0.5, 0 },
    { "exp2f", "_o_exp2f", 0.5, 1.4142135623730951, 0 },
    { "exp2f", "_o_exp2f", NAN, NAN, 0 },
    { "expf", "_o_expf", 1.0, 2.718281828459045, 0 },
    { "expf", "_o_expf", -2.0, 0.1353352832366127, 0 },
    { "expf", "_o_expf", 0.0, 1.0, 0 },
    { "expf", "_o_expf", NAN, NAN, 0 },
    { "expf", "_o_expf", 10000.0, INFINITY, ERANGE },
    { "floorf", "_o_floorf", 1.75, 1.0, 0 },
    { "floorf", "_o_floorf", -1.25, -2.0, 0 },
    { "floorf", "_o_floorf", 3.0, 3.0, 0 },
    { "floorf", "_o_floorf", NAN, NAN, 0 },
    { "floorf", "_o_floorf", -0.0, -0.0, 0 },
    { "log10f", "_o_log10f", 1000.0, 3.0, 0 },
    { "log10f", "_o_log10f", 2.0, 0.3010299956639812, 0 },
    { "log10f", "_o_log10f", 0.5, -0.3010299956639812, 0 },
    { "log10f", "_o_log10f", NAN, NAN, 0 },
    { "log10f", "_o_log10f", -1.0, NAN, EDOM },
    { "log1pf", "_o_log1pf", 1.0, 0.6931471805599453, 0 },
    { "log1pf", "_o_log1pf", -0.5, -0.6931471805599453, 0 },
    { "log1pf", "_o_log1pf", 1.000000013351432e-10, 1.000000013301432e-10, 0 },
    { "log1pf", "_o_log1pf", NAN, NAN, 0 },
    { "log1pf", "_o_log1pf", -0.0, -0.0, 0 },
    { "log2f", "_o_log2f", 8.0, 3.0, 0 },
    { "log2f", "_o_log2f", 10.0, 3.321928094887362, 0 },
    { "log2f", "_o_log2f", 0.5, -1.0, 0 },
    { "log2f", "_o_log2f", NAN, NAN, 0 },
    { "logbf", "_o_logbf", 8.0, 3.0, 0 },
    { "logbf", "_o_logbf", -10.0, 3.0, 0 },
    { "logbf", "_o_logbf", 0.375, -2.0, 0 },
    { "logbf", "_o_logbf", NAN, NAN, 0 },
    { "_logbf", "_o__logbf", 8.0, 3.0, 0 },
    { "_logbf", "_o__logbf", -10.0, 3.0, 0 },
    { "_logbf", "_o__logbf", 0.375, -2.0, 0 },
    { "_logbf", "_o__logbf", NAN, NAN, 0 },
    { "logf", "_o_logf", 2.0, 0.6931471805599453, 0 },
    { "logf", "_o_logf", 10.0, 2.302585092994046, 0 },
    { "logf", "_o_logf", 0.5, -0.6931471805599453, 0 },
    { "logf", "_o_logf", NAN, NAN, 0 },
    { "logf", "_o_logf", -1.0, NAN, EDOM },
    { "nearbyintf", "_o_nearbyintf", 2.5, 2.0, 0 },
    { "nearbyintf", "_o_nearbyintf", 3.5, 4.0, 0 },
    { "nearbyintf", "_o_nearbyintf", -1.5, -2.0, 0 },
    { "nearbyintf", "_o_nearbyintf", 0.4000000059604645, 0.0, 0 },
    { "nearbyintf", "_o_nearbyintf", NAN, NAN, 0 },
    { "rintf", "_o_rintf", 2.5, 2.0, 0 },
    { "rintf", "_o_rintf", 3.5, 4.0, 0 },
    { "rintf", "_o_rintf", -1.5, -2.0, 0 },
    { "rintf", "_o_rintf", 0.4000000059604645, 0.0, 0 },
    { "rintf", "_o_rintf", NAN, NAN, 0 },
    { "rintf", "_o_rintf", -0.0, -0.0, 0 },
    { "roundf", "_o_roundf", 2.5, 3.0, 0 },
    { "roundf", "_o_roundf", -2.5, -3.0, 0 },
    { "roundf", "_o_roundf", 0.4000000059604645, 0.0, 0 },
    { "roundf", "_o_roundf", NAN, NAN, 0 },
    { "roundf", "_o_roundf", -0.0, -0.0, 0 },
    { "sinhf", "_o_sinhf", 0.5, 0.5210953054937474, 0 },
    { "sinhf", "_o_sinhf", -2.0, -3.6268604078470186, 0 },
    { "sinhf", "_o_sinhf", NAN, NAN, 0 },
    { "sinhf", "_o_sinhf", -10000.0, -INFINITY, ERANGE },
    { "sinhf", "_o_sinhf", -0.0, -0.0, 0 },
    { "sinf", "_o_sinf", 0.5, 0.479425538604203, 0 },
    { "sinf", "_o_sinf", 2.0, 0.9092974268256817, 0 },
    { "sinf", "_o_sinf", -1.0, -0.8414709848078965, 0 },
    { "sinf", "_o_sinf", NAN, NAN, 0 },
    { "sinf", "_o_sinf", -0.0, -0.0, 0 },
    { "sqrtf", "_o_sqrtf", 2.0, 1.4142135623730951, 0 },
    { "sqrtf", "_o_sqrtf", 144.0, 12.0, 0 },
    { "sqrtf", "_o_sqrtf", 0.25, 0.5, 0 },
    { "sqrtf", "_o_sqrtf", NAN, NAN, 0 },
    { "sqrtf", "_o_sqrtf", -1.0, NAN, EDOM },
    { "sqrtf", "_o_sqrtf", -0.0, -0.0, 0 },
    { "tanhf", "_o_tanhf", 0.5, 0.46211715726000974, 0 },
    { "tanhf", "_o_tanhf", -2.0, -0.9640275800758169, 0 },
    { "tanhf", "_o_tanhf", NAN, NAN, 0 },
    { "tanhf", "_o_tanhf", -0.0, -0.0, 0 },
    { "tanf", "_o_tanf", 0.5, 0.5463024898437905, 0 },
    { "tanf", "_o_tanf", 2.0, -2.185039863261519, 0 },
    { "tanf", "_o_tanf", -1.0, -1.5574077246549023, 0 },
    { "tanf", "_o_tanf", NAN, NAN, 0 },
    { "tanf", "_o_tanf", -0.0, -0.0, 0 },
};

static const CASE2 Double2[] =
{
    { "atan2", "_o_atan2", 1.0, 2.0, 0.4636476090008061, 0 },
    { "atan2", "_o_atan2", -1.0, -2.0, -2.677945044588987, 0 },
    { "atan2", "_o_atan2", 0.0, -1.0, 3.141592653589793, 0 },
    { "fmod", "_o_fmod", 5.5, 2.0, 1.5, 0 },
    { "fmod", "_o_fmod", -5.5, 2.0, -1.5, 0 },
    { "fmod", "_o_fmod", 6.0, 3.0, 0.0, 0 },
    { "fmod", "_o_fmod", 1.0, 0.0, NAN, EDOM },
    { "pow", "_o_pow", 2.0, 10.0, 1024.0, 0 },
    { "pow", "_o_pow", 9.0, 0.5, 3.0, 0 },
    { "pow", "_o_pow", 2.0, -2.0, 0.25, 0 },
    { "pow", "_o_pow", -1.0, 0.5, NAN, EDOM },
    { "pow", "_o_pow", 10.0, 1000.0, INFINITY, ERANGE },
    { "remainder", "_o_remainder", 5.5, 2.0, -0.5, 0 },
    { "remainder", "_o_remainder", 5.0, 2.0, 1.0, 0 },
    { "remainder", "_o_remainder", 7.0, 2.0, -1.0, 0 },
    { "remainder", "_o_remainder", 1.0, 0.0, NAN, EDOM },
    { "nextafter", "_o_nextafter", 1.0, 2.0, 1.0000000000000002, 0 },
    { "nextafter", "_o_nextafter", 1.0, 0.0, 0.9999999999999999, 0 },
    { "nextafter", "_o_nextafter", 1.0, 1.0, 1.0, 0 },
    { "nextafter", "_o_nextafter", 0.0, 1.0, 5e-324, 0 },
    { "hypot", "_o_hypot", 3.0, 4.0, 5.0, 0 },
    { "hypot", "_o_hypot", -5.0, 12.0, 13.0, 0 },
    { "remainderl", "_o_remainderl", 5.5, 2.0, -0.5, 0 },
    { "remainderl", "_o_remainderl", 5.0, 2.0, 1.0, 0 },
    { "remainderl", "_o_remainderl", 7.0, 2.0, -1.0, 0 },
    { "remainderl", "_o_remainderl", 1.0, 0.0, NAN, EDOM },
    { "nextafterl", "_o_nextafterl", 1.0, 2.0, 1.0000000000000002, 0 },
    { "nextafterl", "_o_nextafterl", 1.0, 0.0, 0.9999999999999999, 0 },
    { "nextafterl", "_o_nextafterl", 1.0, 1.0, 1.0, 0 },
    { "nextafterl", "_o_nextafterl", 0.0, 1.0, 5e-324, 0 },
    { "nexttoward", "_o_nexttoward", 1.0, 2.0, 1.0000000000000002, 0 },
    { "nexttoward", "_o_nexttoward", 1.0, 0.0, 0.9999999999999999, 0 },
    { "nexttoward", "_o_nexttoward", 1.0, 1.0, 1.0, 0 },
    { "nexttoward", "_o_nexttoward", 0.0, 1.0, 5e-324, 0 },
    { "nexttowardl", "_o_nexttowardl", 1.0, 2.0, 1.0000000000000002, 0 },
    { "nexttowardl", "_o_nexttowardl", 1.0, 0.0, 0.9999999999999999, 0 },
    { "nexttowardl", "_o_nexttowardl", 1.0, 1.0, 1.0, 0 },
    { "nexttowardl", "_o_nexttowardl", 0.0, 1.0, 5e-324, 0 },
    { "_hypot", "_o__hypot", 3.0, 4.0, 5.0, 0 },
    { "_hypot", "_o__hypot", -5.0, 12.0, 13.0, 0 },
    { "_nextafter", "_o__nextafter", 1.0, 2.0, 1.0000000000000002, 0 },
    { "_nextafter", "_o__nextafter", 1.0, 0.0, 0.9999999999999999, 0 },
    { "_nextafter", "_o__nextafter", 1.0, 1.0, 1.0, 0 },
    { "_nextafter", "_o__nextafter", 0.0, 1.0, 5e-324, 0 },
};

static const CASE2 Float2[] =
{
    { "atan2f", "_o_atan2f", 1.0, 2.0, 0.4636476090008061, 0 },
    { "atan2f", "_o_atan2f", -1.0, -2.0, -2.677945044588987, 0 },
    { "atan2f", "_o_atan2f", 0.0, -1.0, 3.141592653589793, 0 },
    { "fmodf", "_o_fmodf", 5.5, 2.0, 1.5, 0 },
    { "fmodf", "_o_fmodf", -5.5, 2.0, -1.5, 0 },
    { "fmodf", "_o_fmodf", 6.0, 3.0, 0.0, 0 },
    { "fmodf", "_o_fmodf", 1.0, 0.0, NAN, EDOM },
    { "powf", "_o_powf", 2.0, 10.0, 1024.0, 0 },
    { "powf", "_o_powf", 9.0, 0.5, 3.0, 0 },
    { "powf", "_o_powf", 2.0, -2.0, 0.25, 0 },
    { "powf", "_o_powf", -1.0, 0.5, NAN, EDOM },
    { "powf", "_o_powf", 10.0, 1000.0, INFINITY, ERANGE },
    { "remainderf", "_o_remainderf", 5.5, 2.0, -0.5, 0 },
    { "remainderf", "_o_remainderf", 5.0, 2.0, 1.0, 0 },
    { "remainderf", "_o_remainderf", 7.0, 2.0, -1.0, 0 },
    { "remainderf", "_o_remainderf", 1.0, 0.0, NAN, EDOM },
    { "nextafterf", "_o_nextafterf", 1.0, 2.0, 1.0000001192092896, 0 },
    { "nextafterf", "_o_nextafterf", 1.0, 0.0, 0.9999999403953552, 0 },
    { "nextafterf", "_o_nextafterf", 1.0, 1.0, 1.0, 0 },
    { "nextafterf", "_o_nextafterf", 0.0, 1.0, 1.401298464324817e-45, 0 },
    { "_hypotf", "_o__hypotf", 3.0, 4.0, 5.0, 0 },
    { "_hypotf", "_o__hypotf", -5.0, 12.0, 13.0, 0 },
    { "_nextafterf", "_o__nextafterf", 1.0, 2.0, 1.0000001192092896, 0 },
    { "_nextafterf", "_o__nextafterf", 1.0, 0.0, 0.9999999403953552, 0 },
    { "_nextafterf", "_o__nextafterf", 1.0, 1.0, 1.0, 0 },
    { "_nextafterf", "_o__nextafterf", 0.0, 1.0, 1.401298464324817e-45, 0 },
};

/* Infinities and zeros must have the class and the sign that is expected */
static BOOL IsClose(double Value, double Expected, double Epsilon)
{
    if (_isnan(Value) || _isnan(Expected))
        return _isnan(Value) && _isnan(Expected);
    if (!_finite(Value) || !_finite(Expected) || Expected == 0.0)
        return Value == Expected && _copysign(1.0, Value) == _copysign(1.0, Expected);
    return fabs(Value - Expected) <= 16 * Epsilon * fabs(Expected);
}

static void Prepare(void)
{
    feclearexcept(FE_ALL_EXCEPT);
    errno = 12345;
}

static void CheckResult(const char *Name, double X, double Y, double Value, double Expected, double Epsilon, double Smallest, int Error)
{
    int Current = errno, Flags = fetestexcept(FE_INVALID | FE_DIVBYZERO | FE_OVERFLOW);
    int ExpectedFlags = Error == EDOM ? FE_INVALID : Error == ERANGE ? FE_OVERFLOW : 0;

    ok(IsClose(Value, Expected, Epsilon), "%s(%.17g, %.17g) is %.17g, expected %.17g\n", Name, X, Y, Value, Expected);
    /* C11, 7.12.1: whether a result below the normal range sets errno is up to the implementation */
    if (Error || (!_isnan(X) && (Expected == 0.0 || !(fabs(Expected) < Smallest))))
        ok(Current == (Error ? Error : 12345), "%s(%.17g, %.17g) set errno to %d, expected %d\n", Name, X, Y, Current, Error ? Error : 12345);
    ok(Flags == ExpectedFlags, "%s(%.17g, %.17g) raised the flags %#x, expected %#x\n", Name, X, Y, Flags, ExpectedFlags);
}

static void TestTables(void)
{
    unsigned int i;

    for (i = 0; i < _countof(Double1); i++)
    {
        const CASE1 *Case = &Double1[i];
        BOTH_TYPE(D1, Case->Base, Case->Twin,
            double Value; Prepare(); Value = pfn(Case->X);
            CheckResult(Name, Case->X, 0, Value, Case->Expected, DBL_EPSILON, DBL_MIN, Case->Error));
    }
    for (i = 0; i < _countof(Float1); i++)
    {
        const CASE1 *Case = &Float1[i];
        BOTH_TYPE(F1, Case->Base, Case->Twin,
            float Value; Prepare(); Value = pfn((float)Case->X);
            CheckResult(Name, Case->X, 0, Value, (float)Case->Expected, FLT_EPSILON, FLT_MIN, Case->Error));
    }
    for (i = 0; i < _countof(Double2); i++)
    {
        const CASE2 *Case = &Double2[i];
        double Epsilon = strstr(Case->Base, "next") ? 0 : DBL_EPSILON;
        BOTH_TYPE(D2, Case->Base, Case->Twin,
            double Value; Prepare(); Value = pfn(Case->X, Case->Y);
            CheckResult(Name, Case->X, Case->Y, Value, Case->Expected, Epsilon, DBL_MIN, Case->Error));
    }
    for (i = 0; i < _countof(Float2); i++)
    {
        const CASE2 *Case = &Float2[i];
        double Epsilon = strstr(Case->Base, "next") ? 0 : FLT_EPSILON;
        BOTH_TYPE(F2, Case->Base, Case->Twin,
            float Value; Prepare(); Value = pfn((float)Case->X, (float)Case->Y);
            CheckResult(Name, Case->X, Case->Y, Value, (float)Case->Expected, Epsilon, FLT_MIN, Case->Error));
    }
}

static void TestParts(void)
{
    static const double Coefficients[] = { 1.0, 2.0, 3.0 };
    static const float FloatCoefficients[] = { 1.0f, 2.0f, 3.0f };

    BOTH(frexp, "frexp", "_o_frexp", int e = 0; ok(pfn(10.0, &e) == 0.625, "%s: wrong fraction\n", Name); ok_int(e, 4);
        ok(pfn(-0.25, &e) == -0.5, "%s: wrong fraction\n", Name); ok_int(e, -1); ok(pfn(0.0, &e) == 0.0, "%s: wrong fraction\n", Name); ok_int(e, 0));
    BOTH_TYPE(DI, "ldexp", "_o_ldexp", ok(pfn(0.625, 4) == 10.0, "%s: wrong value\n", Name); ok(pfn(1.0, -1074) == 4.9406564584124654e-324, "%s: wrong denormal\n", Name);
        errno = 0; ok(pfn(1.0, 5000) == INFINITY, "%s: no overflow\n", Name); ok_int(errno, ERANGE));
    BOTH_TYPE(DP, "modf", "_o_modf", double i = 0; ok(pfn(3.75, &i) == 0.75 && i == 3.0, "%s: wrong parts\n", Name); ok(pfn(-3.75, &i) == -0.75 && i == -3.0, "%s: wrong parts\n", Name));
    BOTH(modff, "modff", "_o_modff", float i = 0; ok(pfn(3.75f, &i) == 0.75f && i == 3.0f, "%s: wrong parts\n", Name); ok(pfn(-3.75f, &i) == -0.75f && i == -3.0f, "%s: wrong parts\n", Name));
    BOTH_TYPE(DI, "scalbn", "_o_scalbn", ok(pfn(3.0, 3) == 24.0, "%s: wrong value\n", Name); ok(pfn(3.0, -1) == 1.5, "%s: wrong value\n", Name); ok(pfn(1.0, 5000) == INFINITY, "%s: no overflow\n", Name));
    BOTH_TYPE(DI, "scalbnl", "_o_scalbnl", ok(pfn(3.0, 3) == 24.0, "%s: wrong value\n", Name); ok(pfn(3.0, -1) == 1.5, "%s: wrong value\n", Name); ok(pfn(1.0, 5000) == INFINITY, "%s: no overflow\n", Name));
    BOTH_TYPE(DL, "scalbln", "_o_scalbln", ok(pfn(3.0, 3) == 24.0, "%s: wrong value\n", Name); ok(pfn(3.0, -1) == 1.5, "%s: wrong value\n", Name); ok(pfn(1.0, 5000) == INFINITY, "%s: no overflow\n", Name));
    BOTH_TYPE(DL, "scalblnl", "_o_scalblnl", ok(pfn(3.0, 3) == 24.0, "%s: wrong value\n", Name); ok(pfn(3.0, -1) == 1.5, "%s: wrong value\n", Name); ok(pfn(1.0, 5000) == INFINITY, "%s: no overflow\n", Name));
    BOTH_TYPE(DL, "_scalb", "_o__scalb", ok(pfn(3.0, 3) == 24.0, "%s: wrong value\n", Name); ok(pfn(3.0, -1) == 1.5, "%s: wrong value\n", Name); ok(pfn(1.0, 5000) == INFINITY, "%s: no overflow\n", Name));
    BOTH_TYPE(FI, "scalbnf", "_o_scalbnf", ok(pfn(3.0f, 3) == 24.0f, "%s: wrong value\n", Name); ok(pfn(1.0f, 500) == INFINITY, "%s: no overflow\n", Name));
    BOTH_TYPE(FL, "scalblnf", "_o_scalblnf", ok(pfn(3.0f, 3) == 24.0f, "%s: wrong value\n", Name); ok(pfn(1.0f, 500) == INFINITY, "%s: no overflow\n", Name));
    BOTH_TYPE(FL, "_scalbf", "_o__scalbf", ok(pfn(3.0f, 3) == 24.0f, "%s: wrong value\n", Name); ok(pfn(1.0f, 500) == INFINITY, "%s: no overflow\n", Name));
    BOTH_TYPE(DQ, "remquo", "_o_remquo", int q = 0; ok(pfn(7.0, 2.0, &q) == -1.0, "%s: wrong remainder\n", Name); ok_int(q & 7, 4); ok(pfn(-5.5, 2.0, &q) == 0.5, "%s: wrong remainder\n", Name); ok(q < 0 && (-q & 7) == 3, "%s: quotient %d\n", Name, q); ok(_isnan(pfn(1.0, 0.0, &q)), "%s: no NaN\n", Name));
    BOTH_TYPE(DQ, "remquol", "_o_remquol", int q = 0; ok(pfn(7.0, 2.0, &q) == -1.0, "%s: wrong remainder\n", Name); ok_int(q & 7, 4); ok(pfn(-5.5, 2.0, &q) == 0.5, "%s: wrong remainder\n", Name); ok(q < 0 && (-q & 7) == 3, "%s: quotient %d\n", Name, q); ok(_isnan(pfn(1.0, 0.0, &q)), "%s: no NaN\n", Name));
    BOTH_TYPE(FQ, "remquof", "_o_remquof", int q = 0; ok(pfn(7.0f, 2.0f, &q) == -1.0f, "%s: wrong remainder\n", Name); ok_int(q & 7, 4); ok(pfn(-5.5f, 2.0f, &q) == 0.5f, "%s: wrong remainder\n", Name); ok(_isnan(pfn(1.0f, 0.0f, &q)), "%s: no NaN\n", Name));
    BOTH_TYPE(D3, "fma", "_o_fma", ok(pfn(2.0, 3.0, 4.0) == 10.0, "%s: wrong value\n", Name); ok(pfn(1.0 + DBL_EPSILON, 1.0 - DBL_EPSILON, -1.0) == -DBL_EPSILON * DBL_EPSILON, "%s: rounded twice\n", Name); ok(_isnan(pfn(INFINITY, 0.0, 1.0)), "%s: no NaN\n", Name));
    BOTH_TYPE(D3, "fmal", "_o_fmal", ok(pfn(2.0, 3.0, 4.0) == 10.0, "%s: wrong value\n", Name); ok(pfn(1.0 + DBL_EPSILON, 1.0 - DBL_EPSILON, -1.0) == -DBL_EPSILON * DBL_EPSILON, "%s: rounded twice\n", Name); ok(_isnan(pfn(INFINITY, 0.0, 1.0)), "%s: no NaN\n", Name));
    BOTH_TYPE(F3, "fmaf", "_o_fmaf", ok(pfn(2.0f, 3.0f, 4.0f) == 10.0f, "%s: wrong value\n", Name); ok(pfn(1.0f + FLT_EPSILON, 1.0f - FLT_EPSILON, -1.0f) == -FLT_EPSILON * FLT_EPSILON, "%s: rounded twice\n", Name));
    BOTH_TYPE(FD2, "nexttowardf", "_o_nexttowardf", ok(pfn(1.0f, 2.0) == 1.0f + FLT_EPSILON, "%s: wrong value\n", Name); ok(pfn(1.0f, 1.0) == 1.0f, "%s: wrong value\n", Name); ok(pfn(1.0f, 1.0 + DBL_EPSILON) == 1.0f + FLT_EPSILON, "%s: direction was rounded\n", Name));
    BOTH_TYPE(BESSELN, "_jn", "_o__jn", ok(IsClose(pfn(2, 1.0), 0.11490348493190049, DBL_EPSILON), "%s: J2(1) is %.17g\n", Name, pfn(2, 1.0)); ok(IsClose(pfn(0, 1.0), 0.7651976865579666, DBL_EPSILON), "%s: J0(1) is wrong\n", Name));
    BOTH_TYPE(BESSELN, "_yn", "_o__yn", ok(IsClose(pfn(2, 1.0), -1.6506826068162543, DBL_EPSILON), "%s: Y2(1) is %.17g\n", Name, pfn(2, 1.0)); errno = 0; pfn(2, -1.0); ok_int(errno, EDOM));
    BOTH_TYPE(NAND, "nan", "_o_nan", ok(_isnan(pfn("")), "%s: not a NaN\n", Name));
    BOTH_TYPE(NAND, "nanl", "_o_nanl", ok(_isnan(pfn("")), "%s: not a NaN\n", Name));
    BOTH_TYPE(NANF, "nanf", "_o_nanf", ok(_isnan(pfn("")), "%s: not a NaN\n", Name));
    BOTH(_cabs, "_cabs", "_o__cabs", struct _complex z = { 3.0, -4.0 }; ok(pfn(z) == 5.0, "%s: wrong value\n", Name));

    /* C11 F.10.6: ties go to even with lrint in the default rounding mode, away from zero with lround */
    BOTH_TYPE(LD, "lrint", "_o_lrint", ok_int(pfn(2.5), 2); ok_int(pfn(3.5), 4); ok_int(pfn(-1.5), -2); ok_int(pfn(-2147483648.0), -2147483647LL - 1));
    BOTH_TYPE(LD, "lrintl", "_o_lrintl", ok_int(pfn(2.5), 2); ok_int(pfn(3.5), 4); ok_int(pfn(-1.5), -2));
    BOTH_TYPE(LF, "lrintf", "_o_lrintf", ok_int(pfn(2.5f), 2); ok_int(pfn(3.5f), 4); ok_int(pfn(-1.5f), -2));
    BOTH_TYPE(LLD, "llrint", "_o_llrint", ok_int(pfn(2.5), 2); ok_int(pfn(3.5), 4); ok_int(pfn(-1099511627776.0), -1099511627776LL));
    BOTH_TYPE(LLD, "llrintl", "_o_llrintl", ok_int(pfn(2.5), 2); ok_int(pfn(3.5), 4); ok_int(pfn(-1099511627776.0), -1099511627776LL));
    BOTH_TYPE(LLF, "llrintf", "_o_llrintf", ok_int(pfn(2.5f), 2); ok_int(pfn(3.5f), 4); ok_int(pfn(-1099511627776.0f), -1099511627776LL));
    BOTH_TYPE(LD, "lround", "_o_lround", ok_int(pfn(2.5), 3); ok_int(pfn(-2.5), -3); ok_int(pfn(0.49999999999999994), 0));
    BOTH_TYPE(LD, "lroundl", "_o_lroundl", ok_int(pfn(2.5), 3); ok_int(pfn(-2.5), -3); ok_int(pfn(0.49999999999999994), 0));
    BOTH_TYPE(LF, "lroundf", "_o_lroundf", ok_int(pfn(2.5f), 3); ok_int(pfn(-2.5f), -3); ok_int(pfn(0.4f), 0));
    BOTH_TYPE(LLD, "llround", "_o_llround", ok_int(pfn(2.5), 3); ok_int(pfn(-2.5), -3); ok_int(pfn(1099511627776.0), 1099511627776LL));
    BOTH_TYPE(LLD, "llroundl", "_o_llroundl", ok_int(pfn(2.5), 3); ok_int(pfn(-2.5), -3); ok_int(pfn(1099511627776.0), 1099511627776LL));
    BOTH_TYPE(LLF, "llroundf", "_o_llroundf", ok_int(pfn(2.5f), 3); ok_int(pfn(-2.5f), -3); ok_int(pfn(1099511627776.0f), 1099511627776LL));

    /* Horner's rule with the highest power first */
    BOTH_TYPE(POLYD, "_dpoly", "_o__dpoly", ok(pfn(2.0, Coefficients, 2) == 11.0, "%s: wrong value\n", Name); ok(pfn(2.0, Coefficients, 0) == 1.0, "%s: wrong constant\n", Name));
    BOTH_TYPE(POLYD, "_ldpoly", "_o__ldpoly", ok(pfn(2.0, Coefficients, 2) == 11.0, "%s: wrong value\n", Name); ok(pfn(2.0, Coefficients, 0) == 1.0, "%s: wrong constant\n", Name));
    BOTH(_fdpoly, "_fdpoly", "_o__fdpoly", ok(pfn(2.0f, FloatCoefficients, 2) == 11.0f, "%s: wrong value\n", Name); ok(pfn(2.0f, FloatCoefficients, 0) == 1.0f, "%s: wrong constant\n", Name));
    BOTH_TYPE(SCALED, "_dscale", "_o__dscale", double d = 3.0; ok_int(pfn(&d, 3), FP_NORMAL); ok(d == 24.0, "%s: wrong value\n", Name); d = 1.0; ok_int(pfn(&d, 5000), FP_INFINITE); ok(d == INFINITY, "%s: no overflow\n", Name));
    BOTH_TYPE(SCALED, "_ldscale", "_o__ldscale", double d = 3.0; ok_int(pfn(&d, 3), FP_NORMAL); ok(d == 24.0, "%s: wrong value\n", Name); d = 1.0; ok_int(pfn(&d, 5000), FP_INFINITE); ok(d == INFINITY, "%s: no overflow\n", Name));
    BOTH(_fdscale, "_fdscale", "_o__fdscale", float d = 3.0f; ok_int(pfn(&d, 3), FP_NORMAL); ok(d == 24.0f, "%s: wrong value\n", Name); d = 1.0f; ok_int(pfn(&d, 5000), FP_INFINITE); ok(d == INFINITY, "%s: no overflow\n", Name));

    /* Internal helpers of corecrt_math.h: the values are those math_dint.c, math_norm.c and math_poly_log.c measured on Windows 11 */
    BOTH_TYPE(DI, "_dlog", "_o__dlog", ok(pfn(1.0, 0) == 0.0 && pfn(2.0, -1) == 1.0 && pfn(10.0, 1) == 1.0, "%s: wrong value\n", Name); errno = 0; ok(_isnan(pfn(-1.0, 0)), "%s: no NaN\n", Name); ok_int(errno, EDOM));
    BOTH_TYPE(DI, "_ldlog", "_o__ldlog", ok(pfn(1.0, 0) == 0.0 && pfn(2.0, -1) == 1.0 && pfn(10.0, 1) == 1.0, "%s: wrong value\n", Name); errno = 0; ok(_isnan(pfn(-1.0, 0)), "%s: no NaN\n", Name); ok_int(errno, EDOM));
    BOTH_TYPE(FI, "_fdlog", "_o__fdlog", ok(pfn(1.0f, 0) == 0.0f && pfn(2.0f, -1) == 1.0f && pfn(10.0f, 1) == 1.0f, "%s: wrong value\n", Name); errno = 0; ok(_isnan(pfn(-1.0f, 0)), "%s: no NaN\n", Name); ok_int(errno, EDOM));
    BOTH_TYPE(DU, "_dsin", "_o__dsin", ok(IsClose(pfn(0.5, 0), 0.479425538604203, DBL_EPSILON) && IsClose(pfn(0.5, 1), 0.8775825618903728, DBL_EPSILON), "%s: wrong value\n", Name));
    BOTH_TYPE(DU, "_ldsin", "_o__ldsin", ok(IsClose(pfn(0.5, 0), 0.479425538604203, DBL_EPSILON) && IsClose(pfn(0.5, 1), 0.8775825618903728, DBL_EPSILON), "%s: wrong value\n", Name));
    BOTH_TYPE(FU, "_fdsin", "_o__fdsin", ok(IsClose(pfn(0.5f, 0), 0.479425538604203f, FLT_EPSILON) && IsClose(pfn(0.5f, 1), 0.8775825618903728f, FLT_EPSILON), "%s: wrong value\n", Name));
    BOTH_TYPE(INTD, "_d_int", "_o__d_int", double d = 1.5; ok_int(pfn(&d, 0), -1); ok(d == 1.0, "%s: wrong value\n", Name); d = 1.5; ok_int(pfn(&d, 1), 0); ok(d == 1.5, "%s: wrong value\n", Name));
    BOTH_TYPE(INTD, "_ld_int", "_o__ld_int", double d = 1.5; ok_int(pfn(&d, 0), -1); ok(d == 1.0, "%s: wrong value\n", Name); d = 1.5; ok_int(pfn(&d, 1), 0); ok(d == 1.5, "%s: wrong value\n", Name));
    BOTH_TYPE(INTF, "_fd_int", "_o__fd_int", float d = 1.5f; ok_int(pfn(&d, 0), -1); ok(d == 1.0f, "%s: wrong value\n", Name); d = 1.5f; ok_int(pfn(&d, 1), 0); ok(d == 1.5f, "%s: wrong value\n", Name));
    BOTH_TYPE(NORMD, "_dnorm", "_o__dnorm", union { unsigned long long Bits; double Value; } u = { 0x0004000000000000ULL }; ok_int(pfn((unsigned short *)&u), -1); ok_int(u.Bits, 0); u.Bits = 0x000fffffffffffffULL; ok_int(pfn((unsigned short *)&u), 0); ok_int(u.Bits, 0x000ffffffffffffeULL));
}

static void TestClasses(void)
{
    static const struct { double Value; short Class; int Sign, FpClass; } Classes[] =
    {
        { 1.5, FP_NORMAL, 0, _FPCLASS_PN }, { -1.5, FP_NORMAL, 1, _FPCLASS_NN }, { 0.0, FP_ZERO, 0, _FPCLASS_PZ }, { -0.0, FP_ZERO, 1, _FPCLASS_NZ },
        { INFINITY, FP_INFINITE, 0, _FPCLASS_PINF }, { -INFINITY, FP_INFINITE, 1, _FPCLASS_NINF },
    };
    unsigned int i;

    for (i = 0; i < _countof(Classes); i++)
    {
        double d = Classes[i].Value;
        float f = (float)d;

        BOTH_TYPE(CLASSD, "_dclass", "_o__dclass", ok_int(pfn(d), Classes[i].Class));
        BOTH_TYPE(CLASSD, "_ldclass", "_o__ldclass", ok_int(pfn(d), Classes[i].Class));
        BOTH(_fdclass, "_fdclass", "_o__fdclass", ok_int(pfn(f), Classes[i].Class));
        BOTH_TYPE(TESTD, "_dtest", "_o__dtest", ok_int(pfn(&d), Classes[i].Class));
        BOTH_TYPE(TESTD, "_ldtest", "_o__ldtest", ok_int(pfn(&d), Classes[i].Class));
        BOTH_TYPE(SIGND, "_dsign", "_o__dsign", ok_int(pfn(d) != 0, Classes[i].Sign));
        BOTH_TYPE(SIGND, "_ldsign", "_o__ldsign", ok_int(pfn(d) != 0, Classes[i].Sign));
        BOTH(_fdsign, "_fdsign", "_o__fdsign", ok_int(pfn(f) != 0, Classes[i].Sign));
        BOTH(_fpclass, "_fpclass", "_o__fpclass", ok_int(pfn(d), Classes[i].FpClass));
        BOTH_TYPE(int (__cdecl *)(float), "_fpclassf", "_o__fpclassf", ok_int(pfn(f), Classes[i].FpClass));
    }
    BOTH_TYPE(CLASSD, "_dclass", "_o__dclass", ok_int(pfn(NAN), FP_NAN); ok_int(pfn(4.9406564584124654e-324), FP_SUBNORMAL));
    BOTH_TYPE(COMPD, "_dpcomp", "_o__dpcomp", ok_int(pfn(1.0, 2.0), _FP_LT); ok_int(pfn(2.0, 2.0), _FP_EQ); ok_int(pfn(3.0, 2.0), _FP_GT); ok_int(pfn(NAN, 2.0), 0));
    BOTH_TYPE(COMPD, "_ldpcomp", "_o__ldpcomp", ok_int(pfn(1.0, 2.0), _FP_LT); ok_int(pfn(2.0, 2.0), _FP_EQ); ok_int(pfn(3.0, 2.0), _FP_GT); ok_int(pfn(NAN, 2.0), 0));
    BOTH(_fdpcomp, "_fdpcomp", "_o__fdpcomp", ok_int(pfn(1.0f, 2.0f), _FP_LT); ok_int(pfn(2.0f, 2.0f), _FP_EQ); ok_int(pfn(3.0f, 2.0f), _FP_GT); ok_int(pfn(NAN, 2.0f), 0));
}

START_TEST(o_math)
{
    TestTables();
    TestParts();
    TestClasses();
}
