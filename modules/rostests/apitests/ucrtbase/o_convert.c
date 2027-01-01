/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the number conversions of ucrtbase and their _o_ exports
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "o_exports.h"
#include <locale.h>
#include <float.h>
#include <math.h>
#include <wchar.h>

typedef double (__cdecl *STRTOLD)(const char *, char **);
typedef double (__cdecl *STRTOLDL)(const char *, char **, _locale_t);
typedef double (__cdecl *WCSTOLD)(const wchar_t *, wchar_t **);
typedef double (__cdecl *WCSTOLDL)(const wchar_t *, wchar_t **, _locale_t);

static _locale_t CLocale, German;

static void TestFromNarrow(void)
{
    BOTH(atoi, "atoi", "_o_atoi",
        ok_int(pfn("  -123x"), -123);
        ok_int(pfn("+7"), 7);
        ok_int(pfn("x1"), 0);
        errno = 0;
        ok_int(pfn("99999999999999999999"), 2147483647);
        ok_int(errno, ERANGE);
        ok_int(pfn("-99999999999999999999"), -2147483647 - 1);
        errno = 0;
        ok_int(pfn(NULL), 0);
        ok_int(errno, EINVAL));
    BOTH(_atoi_l, "_atoi_l", "_o__atoi_l",
        ok_int(pfn("  -123x", CLocale), -123);
        ok_int(pfn("+7", CLocale), 7);
        ok_int(pfn("x1", CLocale), 0);
        errno = 0;
        ok_int(pfn("99999999999999999999", CLocale), 2147483647);
        ok_int(errno, ERANGE);
        ok_int(pfn("-99999999999999999999", CLocale), -2147483647 - 1);
        errno = 0;
        ok_int(pfn(NULL, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH(atol, "atol", "_o_atol",
        ok_int(pfn("  -123x"), -123);
        ok_int(pfn("+7"), 7);
        ok_int(pfn("x1"), 0);
        errno = 0;
        ok_int(pfn("99999999999999999999"), 2147483647);
        ok_int(errno, ERANGE);
        ok_int(pfn("-99999999999999999999"), -2147483647 - 1);
        errno = 0;
        ok_int(pfn(NULL), 0);
        ok_int(errno, EINVAL));
    BOTH(_atol_l, "_atol_l", "_o__atol_l",
        ok_int(pfn("  -123x", CLocale), -123);
        ok_int(pfn("+7", CLocale), 7);
        ok_int(pfn("x1", CLocale), 0);
        errno = 0;
        ok_int(pfn("99999999999999999999", CLocale), 2147483647);
        ok_int(errno, ERANGE);
        ok_int(pfn("-99999999999999999999", CLocale), -2147483647 - 1);
        errno = 0;
        ok_int(pfn(NULL, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH(atoll, "atoll", "_o_atoll",
        ok_int(pfn("  -123x"), -123);
        ok_int(pfn("+7"), 7);
        ok_int(pfn("x1"), 0);
        errno = 0;
        ok_int(pfn("99999999999999999999"), 9223372036854775807LL);
        ok_int(errno, ERANGE);
        ok_int(pfn("-99999999999999999999"), -9223372036854775807LL - 1);
        errno = 0;
        ok_int(pfn(NULL), 0);
        ok_int(errno, EINVAL));
    BOTH(_atoll_l, "_atoll_l", "_o__atoll_l",
        ok_int(pfn("  -123x", CLocale), -123);
        ok_int(pfn("+7", CLocale), 7);
        ok_int(pfn("x1", CLocale), 0);
        errno = 0;
        ok_int(pfn("99999999999999999999", CLocale), 9223372036854775807LL);
        ok_int(errno, ERANGE);
        ok_int(pfn("-99999999999999999999", CLocale), -9223372036854775807LL - 1);
        errno = 0;
        ok_int(pfn(NULL, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH(_atoi64, "_atoi64", "_o__atoi64",
        ok_int(pfn("  -123x"), -123);
        ok_int(pfn("+7"), 7);
        ok_int(pfn("x1"), 0);
        errno = 0;
        ok_int(pfn("99999999999999999999"), 9223372036854775807LL);
        ok_int(errno, ERANGE);
        ok_int(pfn("-99999999999999999999"), -9223372036854775807LL - 1);
        errno = 0;
        ok_int(pfn(NULL), 0);
        ok_int(errno, EINVAL));
    BOTH(_atoi64_l, "_atoi64_l", "_o__atoi64_l",
        ok_int(pfn("  -123x", CLocale), -123);
        ok_int(pfn("+7", CLocale), 7);
        ok_int(pfn("x1", CLocale), 0);
        errno = 0;
        ok_int(pfn("99999999999999999999", CLocale), 9223372036854775807LL);
        ok_int(errno, ERANGE);
        ok_int(pfn("-99999999999999999999", CLocale), -9223372036854775807LL - 1);
        errno = 0;
        ok_int(pfn(NULL, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH(atof, "atof", "_o_atof",
        ok(pfn("-1.5e2x") == -150.0, "%s: wrong value\n", Name);
        ok(pfn("x") == 0.0, "%s: wrong value\n", Name);
        errno = 0;
        ok(pfn(NULL) == 0.0, "%s: wrong value\n", Name);
        ok_int(errno, EINVAL));
    BOTH(_atof_l, "_atof_l", "_o__atof_l",
        ok(pfn("1.5", CLocale) == 1.5, "%s: wrong value\n", Name);
        ok(pfn("1,5", German) == 1.5, "%s: wrong value\n", Name);
        ok(pfn("1,5", CLocale) == 1.0, "%s: wrong value\n", Name));
    BOTH(strtol, "strtol", "_o_strtol",
        const char *s = " 0x1Fz";
        char *End = NULL;
        ok_int(pfn(s, &End, 0), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16), 31);
        ok_int(pfn("-077", NULL, 0), -63);
        ok_int(pfn("zz", NULL, 36), 1295);
        s = "-";
        ok_int(pfn(s, &End, 10), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn("99999999999999999999", NULL, 10), 2147483647);
        ok_int(errno, ERANGE);
        ok_int(pfn("-99999999999999999999", NULL, 10), -2147483647 - 1);
        errno = 0;
        ok_int(pfn("1", NULL, 1), 0);
        ok_int(errno, EINVAL));
    BOTH(_strtol_l, "_strtol_l", "_o__strtol_l",
        const char *s = " 0x1Fz";
        char *End = NULL;
        ok_int(pfn(s, &End, 0, CLocale), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16, CLocale), 31);
        ok_int(pfn("-077", NULL, 0, CLocale), -63);
        ok_int(pfn("zz", NULL, 36, CLocale), 1295);
        s = "-";
        ok_int(pfn(s, &End, 10, CLocale), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn("99999999999999999999", NULL, 10, CLocale), 2147483647);
        ok_int(errno, ERANGE);
        ok_int(pfn("-99999999999999999999", NULL, 10, CLocale), -2147483647 - 1);
        errno = 0;
        ok_int(pfn("1", NULL, 1, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH(strtoll, "strtoll", "_o_strtoll",
        const char *s = " 0x1Fz";
        char *End = NULL;
        ok_int(pfn(s, &End, 0), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16), 31);
        ok_int(pfn("-077", NULL, 0), -63);
        ok_int(pfn("zz", NULL, 36), 1295);
        s = "-";
        ok_int(pfn(s, &End, 10), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn("99999999999999999999", NULL, 10), 9223372036854775807LL);
        ok_int(errno, ERANGE);
        ok_int(pfn("-99999999999999999999", NULL, 10), -9223372036854775807LL - 1);
        errno = 0;
        ok_int(pfn("1", NULL, 1), 0);
        ok_int(errno, EINVAL));
    BOTH(_strtoll_l, "_strtoll_l", "_o__strtoll_l",
        const char *s = " 0x1Fz";
        char *End = NULL;
        ok_int(pfn(s, &End, 0, CLocale), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16, CLocale), 31);
        ok_int(pfn("-077", NULL, 0, CLocale), -63);
        ok_int(pfn("zz", NULL, 36, CLocale), 1295);
        s = "-";
        ok_int(pfn(s, &End, 10, CLocale), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn("99999999999999999999", NULL, 10, CLocale), 9223372036854775807LL);
        ok_int(errno, ERANGE);
        ok_int(pfn("-99999999999999999999", NULL, 10, CLocale), -9223372036854775807LL - 1);
        errno = 0;
        ok_int(pfn("1", NULL, 1, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH(_strtoi64, "_strtoi64", "_o__strtoi64",
        const char *s = " 0x1Fz";
        char *End = NULL;
        ok_int(pfn(s, &End, 0), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16), 31);
        ok_int(pfn("-077", NULL, 0), -63);
        ok_int(pfn("zz", NULL, 36), 1295);
        s = "-";
        ok_int(pfn(s, &End, 10), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn("99999999999999999999", NULL, 10), 9223372036854775807LL);
        ok_int(errno, ERANGE);
        ok_int(pfn("-99999999999999999999", NULL, 10), -9223372036854775807LL - 1);
        errno = 0;
        ok_int(pfn("1", NULL, 1), 0);
        ok_int(errno, EINVAL));
    BOTH(_strtoi64_l, "_strtoi64_l", "_o__strtoi64_l",
        const char *s = " 0x1Fz";
        char *End = NULL;
        ok_int(pfn(s, &End, 0, CLocale), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16, CLocale), 31);
        ok_int(pfn("-077", NULL, 0, CLocale), -63);
        ok_int(pfn("zz", NULL, 36, CLocale), 1295);
        s = "-";
        ok_int(pfn(s, &End, 10, CLocale), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn("99999999999999999999", NULL, 10, CLocale), 9223372036854775807LL);
        ok_int(errno, ERANGE);
        ok_int(pfn("-99999999999999999999", NULL, 10, CLocale), -9223372036854775807LL - 1);
        errno = 0;
        ok_int(pfn("1", NULL, 1, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH(strtoul, "strtoul", "_o_strtoul",
        const char *s = " 0x1Fz";
        char *End = NULL;
        ok_int(pfn(s, &End, 0), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16), 31);
        ok_int(pfn("-077", NULL, 0), (unsigned long)-63);
        ok_int(pfn("zz", NULL, 36), 1295);
        s = "-";
        ok_int(pfn(s, &End, 10), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn("99999999999999999999", NULL, 10), 4294967295U);
        ok_int(errno, ERANGE);
        errno = 0;
        ok_int(pfn("1", NULL, 1), 0);
        ok_int(errno, EINVAL));
    BOTH(_strtoul_l, "_strtoul_l", "_o__strtoul_l",
        const char *s = " 0x1Fz";
        char *End = NULL;
        ok_int(pfn(s, &End, 0, CLocale), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16, CLocale), 31);
        ok_int(pfn("-077", NULL, 0, CLocale), (unsigned long)-63);
        ok_int(pfn("zz", NULL, 36, CLocale), 1295);
        s = "-";
        ok_int(pfn(s, &End, 10, CLocale), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn("99999999999999999999", NULL, 10, CLocale), 4294967295U);
        ok_int(errno, ERANGE);
        errno = 0;
        ok_int(pfn("1", NULL, 1, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH(strtoull, "strtoull", "_o_strtoull",
        const char *s = " 0x1Fz";
        char *End = NULL;
        ok_int(pfn(s, &End, 0), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16), 31);
        ok_int(pfn("-077", NULL, 0), -63);
        ok_int(pfn("zz", NULL, 36), 1295);
        s = "-";
        ok_int(pfn(s, &End, 10), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn("99999999999999999999", NULL, 10), -1);
        ok_int(errno, ERANGE);
        errno = 0;
        ok_int(pfn("1", NULL, 1), 0);
        ok_int(errno, EINVAL));
    BOTH(_strtoull_l, "_strtoull_l", "_o__strtoull_l",
        const char *s = " 0x1Fz";
        char *End = NULL;
        ok_int(pfn(s, &End, 0, CLocale), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16, CLocale), 31);
        ok_int(pfn("-077", NULL, 0, CLocale), -63);
        ok_int(pfn("zz", NULL, 36, CLocale), 1295);
        s = "-";
        ok_int(pfn(s, &End, 10, CLocale), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn("99999999999999999999", NULL, 10, CLocale), -1);
        ok_int(errno, ERANGE);
        errno = 0;
        ok_int(pfn("1", NULL, 1, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH(_strtoui64, "_strtoui64", "_o__strtoui64",
        const char *s = " 0x1Fz";
        char *End = NULL;
        ok_int(pfn(s, &End, 0), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16), 31);
        ok_int(pfn("-077", NULL, 0), -63);
        ok_int(pfn("zz", NULL, 36), 1295);
        s = "-";
        ok_int(pfn(s, &End, 10), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn("99999999999999999999", NULL, 10), -1);
        ok_int(errno, ERANGE);
        errno = 0;
        ok_int(pfn("1", NULL, 1), 0);
        ok_int(errno, EINVAL));
    BOTH(_strtoui64_l, "_strtoui64_l", "_o__strtoui64_l",
        const char *s = " 0x1Fz";
        char *End = NULL;
        ok_int(pfn(s, &End, 0, CLocale), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16, CLocale), 31);
        ok_int(pfn("-077", NULL, 0, CLocale), -63);
        ok_int(pfn("zz", NULL, 36, CLocale), 1295);
        s = "-";
        ok_int(pfn(s, &End, 10, CLocale), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn("99999999999999999999", NULL, 10, CLocale), -1);
        ok_int(errno, ERANGE);
        errno = 0;
        ok_int(pfn("1", NULL, 1, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH(strtod, "strtod", "_o_strtod",
        const char *s = " -1.5e2x";
        char *End = NULL;
        ok(pfn(s, &End) == -150.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s + 7);
        ok(pfn("0x1.8p1", NULL) == 3.0, "%s: wrong hexadecimal value\n", Name);
        ok(_isnan(pfn("nan", NULL)), "%s: no NaN\n", Name);
        errno = 0;
        ok(pfn("1e999", NULL) == INFINITY, "%s: no overflow\n", Name);
        ok_int(errno, ERANGE);
        s = "e5";
        ok(pfn(s, &End) == 0.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s));
    BOTH(_strtod_l, "_strtod_l", "_o__strtod_l",
        const char *s = " -1.5e2x";
        char *End = NULL;
        ok(pfn(s, &End, CLocale) == -150.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s + 7);
        ok(pfn("0x1.8p1", NULL, CLocale) == 3.0, "%s: wrong hexadecimal value\n", Name);
        ok(_isnan(pfn("nan", NULL, CLocale)), "%s: no NaN\n", Name);
        errno = 0;
        ok(pfn("1e999", NULL, CLocale) == INFINITY, "%s: no overflow\n", Name);
        ok_int(errno, ERANGE);
        s = "e5";
        ok(pfn(s, &End, CLocale) == 0.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s);
        ok(pfn("1,5", NULL, German) == 1.5, "%s: wrong decimal point\n", Name));
    BOTH(strtof, "strtof", "_o_strtof",
        const char *s = " -1.5e2x";
        char *End = NULL;
        ok(pfn(s, &End) == -150.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s + 7);
        ok(pfn("0x1.8p1", NULL) == 3.0, "%s: wrong hexadecimal value\n", Name);
        ok(_isnan(pfn("nan", NULL)), "%s: no NaN\n", Name);
        errno = 0;
        ok(pfn("1e999", NULL) == INFINITY, "%s: no overflow\n", Name);
        ok_int(errno, ERANGE);
        s = "e5";
        ok(pfn(s, &End) == 0.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s));
    BOTH(_strtof_l, "_strtof_l", "_o__strtof_l",
        const char *s = " -1.5e2x";
        char *End = NULL;
        ok(pfn(s, &End, CLocale) == -150.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s + 7);
        ok(pfn("0x1.8p1", NULL, CLocale) == 3.0, "%s: wrong hexadecimal value\n", Name);
        ok(_isnan(pfn("nan", NULL, CLocale)), "%s: no NaN\n", Name);
        errno = 0;
        ok(pfn("1e999", NULL, CLocale) == INFINITY, "%s: no overflow\n", Name);
        ok_int(errno, ERANGE);
        s = "e5";
        ok(pfn(s, &End, CLocale) == 0.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s);
        ok(pfn("1,5", NULL, German) == 1.5, "%s: wrong decimal point\n", Name));
    BOTH_TYPE(STRTOLD, "strtold", "_o_strtold",
        const char *s = " -1.5e2x";
        char *End = NULL;
        ok(pfn(s, &End) == -150.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s + 7);
        ok(pfn("0x1.8p1", NULL) == 3.0, "%s: wrong hexadecimal value\n", Name);
        ok(_isnan(pfn("nan", NULL)), "%s: no NaN\n", Name);
        errno = 0;
        ok(pfn("1e999", NULL) == INFINITY, "%s: no overflow\n", Name);
        ok_int(errno, ERANGE);
        s = "e5";
        ok(pfn(s, &End) == 0.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s));
    BOTH_TYPE(STRTOLDL, "_strtold_l", "_o__strtold_l",
        const char *s = " -1.5e2x";
        char *End = NULL;
        ok(pfn(s, &End, CLocale) == -150.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s + 7);
        ok(pfn("0x1.8p1", NULL, CLocale) == 3.0, "%s: wrong hexadecimal value\n", Name);
        ok(_isnan(pfn("nan", NULL, CLocale)), "%s: no NaN\n", Name);
        errno = 0;
        ok(pfn("1e999", NULL, CLocale) == INFINITY, "%s: no overflow\n", Name);
        ok_int(errno, ERANGE);
        s = "e5";
        ok(pfn(s, &End, CLocale) == 0.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s);
        ok(pfn("1,5", NULL, German) == 1.5, "%s: wrong decimal point\n", Name));
}

static void TestFromWide(void)
{
    BOTH(_wtoi, "_wtoi", "_o__wtoi",
        ok_int(pfn(L"  -123x"), -123);
        ok_int(pfn(L"+7"), 7);
        ok_int(pfn(L"x1"), 0);
        errno = 0;
        ok_int(pfn(L"99999999999999999999"), 2147483647);
        ok_int(errno, ERANGE);
        ok_int(pfn(L"-99999999999999999999"), -2147483647 - 1);
        errno = 0;
        ok_int(pfn(NULL), 0);
        ok_int(errno, EINVAL));
    BOTH(_wtoi_l, "_wtoi_l", "_o__wtoi_l",
        ok_int(pfn(L"  -123x", CLocale), -123);
        ok_int(pfn(L"+7", CLocale), 7);
        ok_int(pfn(L"x1", CLocale), 0);
        errno = 0;
        ok_int(pfn(L"99999999999999999999", CLocale), 2147483647);
        ok_int(errno, ERANGE);
        ok_int(pfn(L"-99999999999999999999", CLocale), -2147483647 - 1);
        errno = 0;
        ok_int(pfn(NULL, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH(_wtol, "_wtol", "_o__wtol",
        ok_int(pfn(L"  -123x"), -123);
        ok_int(pfn(L"+7"), 7);
        ok_int(pfn(L"x1"), 0);
        errno = 0;
        ok_int(pfn(L"99999999999999999999"), 2147483647);
        ok_int(errno, ERANGE);
        ok_int(pfn(L"-99999999999999999999"), -2147483647 - 1);
        errno = 0;
        ok_int(pfn(NULL), 0);
        ok_int(errno, EINVAL));
    BOTH(_wtol_l, "_wtol_l", "_o__wtol_l",
        ok_int(pfn(L"  -123x", CLocale), -123);
        ok_int(pfn(L"+7", CLocale), 7);
        ok_int(pfn(L"x1", CLocale), 0);
        errno = 0;
        ok_int(pfn(L"99999999999999999999", CLocale), 2147483647);
        ok_int(errno, ERANGE);
        ok_int(pfn(L"-99999999999999999999", CLocale), -2147483647 - 1);
        errno = 0;
        ok_int(pfn(NULL, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH(_wtoll, "_wtoll", "_o__wtoll",
        ok_int(pfn(L"  -123x"), -123);
        ok_int(pfn(L"+7"), 7);
        ok_int(pfn(L"x1"), 0);
        errno = 0;
        ok_int(pfn(L"99999999999999999999"), 9223372036854775807LL);
        ok_int(errno, ERANGE);
        ok_int(pfn(L"-99999999999999999999"), -9223372036854775807LL - 1);
        errno = 0;
        ok_int(pfn(NULL), 0);
        ok_int(errno, EINVAL));
    BOTH(_wtoll_l, "_wtoll_l", "_o__wtoll_l",
        ok_int(pfn(L"  -123x", CLocale), -123);
        ok_int(pfn(L"+7", CLocale), 7);
        ok_int(pfn(L"x1", CLocale), 0);
        errno = 0;
        ok_int(pfn(L"99999999999999999999", CLocale), 9223372036854775807LL);
        ok_int(errno, ERANGE);
        ok_int(pfn(L"-99999999999999999999", CLocale), -9223372036854775807LL - 1);
        errno = 0;
        ok_int(pfn(NULL, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH(_wtoi64, "_wtoi64", "_o__wtoi64",
        ok_int(pfn(L"  -123x"), -123);
        ok_int(pfn(L"+7"), 7);
        ok_int(pfn(L"x1"), 0);
        errno = 0;
        ok_int(pfn(L"99999999999999999999"), 9223372036854775807LL);
        ok_int(errno, ERANGE);
        ok_int(pfn(L"-99999999999999999999"), -9223372036854775807LL - 1);
        errno = 0;
        ok_int(pfn(NULL), 0);
        ok_int(errno, EINVAL));
    BOTH(_wtoi64_l, "_wtoi64_l", "_o__wtoi64_l",
        ok_int(pfn(L"  -123x", CLocale), -123);
        ok_int(pfn(L"+7", CLocale), 7);
        ok_int(pfn(L"x1", CLocale), 0);
        errno = 0;
        ok_int(pfn(L"99999999999999999999", CLocale), 9223372036854775807LL);
        ok_int(errno, ERANGE);
        ok_int(pfn(L"-99999999999999999999", CLocale), -9223372036854775807LL - 1);
        errno = 0;
        ok_int(pfn(NULL, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH(_wtof, "_wtof", "_o__wtof",
        ok(pfn(L"-1.5e2x") == -150.0, "%s: wrong value\n", Name);
        ok(pfn(L"x") == 0.0, "%s: wrong value\n", Name);
        errno = 0;
        ok(pfn(NULL) == 0.0, "%s: wrong value\n", Name);
        ok_int(errno, EINVAL));
    BOTH(_wtof_l, "_wtof_l", "_o__wtof_l",
        ok(pfn(L"1.5", CLocale) == 1.5, "%s: wrong value\n", Name);
        ok(pfn(L"1,5", German) == 1.5, "%s: wrong value\n", Name);
        ok(pfn(L"1,5", CLocale) == 1.0, "%s: wrong value\n", Name));
    BOTH(wcstol, "wcstol", "_o_wcstol",
        const wchar_t *s = L" 0x1Fz";
        wchar_t *End = NULL;
        ok_int(pfn(s, &End, 0), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16), 31);
        ok_int(pfn(L"-077", NULL, 0), -63);
        ok_int(pfn(L"zz", NULL, 36), 1295);
        s = L"-";
        ok_int(pfn(s, &End, 10), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn(L"99999999999999999999", NULL, 10), 2147483647);
        ok_int(errno, ERANGE);
        ok_int(pfn(L"-99999999999999999999", NULL, 10), -2147483647 - 1);
        errno = 0;
        ok_int(pfn(L"1", NULL, 1), 0);
        ok_int(errno, EINVAL));
    BOTH(_wcstol_l, "_wcstol_l", "_o__wcstol_l",
        const wchar_t *s = L" 0x1Fz";
        wchar_t *End = NULL;
        ok_int(pfn(s, &End, 0, CLocale), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16, CLocale), 31);
        ok_int(pfn(L"-077", NULL, 0, CLocale), -63);
        ok_int(pfn(L"zz", NULL, 36, CLocale), 1295);
        s = L"-";
        ok_int(pfn(s, &End, 10, CLocale), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn(L"99999999999999999999", NULL, 10, CLocale), 2147483647);
        ok_int(errno, ERANGE);
        ok_int(pfn(L"-99999999999999999999", NULL, 10, CLocale), -2147483647 - 1);
        errno = 0;
        ok_int(pfn(L"1", NULL, 1, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH(wcstoll, "wcstoll", "_o_wcstoll",
        const wchar_t *s = L" 0x1Fz";
        wchar_t *End = NULL;
        ok_int(pfn(s, &End, 0), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16), 31);
        ok_int(pfn(L"-077", NULL, 0), -63);
        ok_int(pfn(L"zz", NULL, 36), 1295);
        s = L"-";
        ok_int(pfn(s, &End, 10), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn(L"99999999999999999999", NULL, 10), 9223372036854775807LL);
        ok_int(errno, ERANGE);
        ok_int(pfn(L"-99999999999999999999", NULL, 10), -9223372036854775807LL - 1);
        errno = 0;
        ok_int(pfn(L"1", NULL, 1), 0);
        ok_int(errno, EINVAL));
    BOTH(_wcstoll_l, "_wcstoll_l", "_o__wcstoll_l",
        const wchar_t *s = L" 0x1Fz";
        wchar_t *End = NULL;
        ok_int(pfn(s, &End, 0, CLocale), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16, CLocale), 31);
        ok_int(pfn(L"-077", NULL, 0, CLocale), -63);
        ok_int(pfn(L"zz", NULL, 36, CLocale), 1295);
        s = L"-";
        ok_int(pfn(s, &End, 10, CLocale), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn(L"99999999999999999999", NULL, 10, CLocale), 9223372036854775807LL);
        ok_int(errno, ERANGE);
        ok_int(pfn(L"-99999999999999999999", NULL, 10, CLocale), -9223372036854775807LL - 1);
        errno = 0;
        ok_int(pfn(L"1", NULL, 1, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH(_wcstoi64, "_wcstoi64", "_o__wcstoi64",
        const wchar_t *s = L" 0x1Fz";
        wchar_t *End = NULL;
        ok_int(pfn(s, &End, 0), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16), 31);
        ok_int(pfn(L"-077", NULL, 0), -63);
        ok_int(pfn(L"zz", NULL, 36), 1295);
        s = L"-";
        ok_int(pfn(s, &End, 10), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn(L"99999999999999999999", NULL, 10), 9223372036854775807LL);
        ok_int(errno, ERANGE);
        ok_int(pfn(L"-99999999999999999999", NULL, 10), -9223372036854775807LL - 1);
        errno = 0;
        ok_int(pfn(L"1", NULL, 1), 0);
        ok_int(errno, EINVAL));
    BOTH(_wcstoi64_l, "_wcstoi64_l", "_o__wcstoi64_l",
        const wchar_t *s = L" 0x1Fz";
        wchar_t *End = NULL;
        ok_int(pfn(s, &End, 0, CLocale), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16, CLocale), 31);
        ok_int(pfn(L"-077", NULL, 0, CLocale), -63);
        ok_int(pfn(L"zz", NULL, 36, CLocale), 1295);
        s = L"-";
        ok_int(pfn(s, &End, 10, CLocale), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn(L"99999999999999999999", NULL, 10, CLocale), 9223372036854775807LL);
        ok_int(errno, ERANGE);
        ok_int(pfn(L"-99999999999999999999", NULL, 10, CLocale), -9223372036854775807LL - 1);
        errno = 0;
        ok_int(pfn(L"1", NULL, 1, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH(wcstoul, "wcstoul", "_o_wcstoul",
        const wchar_t *s = L" 0x1Fz";
        wchar_t *End = NULL;
        ok_int(pfn(s, &End, 0), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16), 31);
        ok_int(pfn(L"-077", NULL, 0), (unsigned long)-63);
        ok_int(pfn(L"zz", NULL, 36), 1295);
        s = L"-";
        ok_int(pfn(s, &End, 10), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn(L"99999999999999999999", NULL, 10), 4294967295U);
        ok_int(errno, ERANGE);
        errno = 0;
        ok_int(pfn(L"1", NULL, 1), 0);
        ok_int(errno, EINVAL));
    BOTH(_wcstoul_l, "_wcstoul_l", "_o__wcstoul_l",
        const wchar_t *s = L" 0x1Fz";
        wchar_t *End = NULL;
        ok_int(pfn(s, &End, 0, CLocale), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16, CLocale), 31);
        ok_int(pfn(L"-077", NULL, 0, CLocale), (unsigned long)-63);
        ok_int(pfn(L"zz", NULL, 36, CLocale), 1295);
        s = L"-";
        ok_int(pfn(s, &End, 10, CLocale), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn(L"99999999999999999999", NULL, 10, CLocale), 4294967295U);
        ok_int(errno, ERANGE);
        errno = 0;
        ok_int(pfn(L"1", NULL, 1, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH(wcstoull, "wcstoull", "_o_wcstoull",
        const wchar_t *s = L" 0x1Fz";
        wchar_t *End = NULL;
        ok_int(pfn(s, &End, 0), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16), 31);
        ok_int(pfn(L"-077", NULL, 0), -63);
        ok_int(pfn(L"zz", NULL, 36), 1295);
        s = L"-";
        ok_int(pfn(s, &End, 10), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn(L"99999999999999999999", NULL, 10), -1);
        ok_int(errno, ERANGE);
        errno = 0;
        ok_int(pfn(L"1", NULL, 1), 0);
        ok_int(errno, EINVAL));
    BOTH(_wcstoull_l, "_wcstoull_l", "_o__wcstoull_l",
        const wchar_t *s = L" 0x1Fz";
        wchar_t *End = NULL;
        ok_int(pfn(s, &End, 0, CLocale), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16, CLocale), 31);
        ok_int(pfn(L"-077", NULL, 0, CLocale), -63);
        ok_int(pfn(L"zz", NULL, 36, CLocale), 1295);
        s = L"-";
        ok_int(pfn(s, &End, 10, CLocale), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn(L"99999999999999999999", NULL, 10, CLocale), -1);
        ok_int(errno, ERANGE);
        errno = 0;
        ok_int(pfn(L"1", NULL, 1, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH(_wcstoui64, "_wcstoui64", "_o__wcstoui64",
        const wchar_t *s = L" 0x1Fz";
        wchar_t *End = NULL;
        ok_int(pfn(s, &End, 0), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16), 31);
        ok_int(pfn(L"-077", NULL, 0), -63);
        ok_int(pfn(L"zz", NULL, 36), 1295);
        s = L"-";
        ok_int(pfn(s, &End, 10), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn(L"99999999999999999999", NULL, 10), -1);
        ok_int(errno, ERANGE);
        errno = 0;
        ok_int(pfn(L"1", NULL, 1), 0);
        ok_int(errno, EINVAL));
    BOTH(_wcstoui64_l, "_wcstoui64_l", "_o__wcstoui64_l",
        const wchar_t *s = L" 0x1Fz";
        wchar_t *End = NULL;
        ok_int(pfn(s, &End, 0, CLocale), 31);
        ok_ptr_eq(End, s + 5);
        ok_int(pfn(s, &End, 16, CLocale), 31);
        ok_int(pfn(L"-077", NULL, 0, CLocale), -63);
        ok_int(pfn(L"zz", NULL, 36, CLocale), 1295);
        s = L"-";
        ok_int(pfn(s, &End, 10, CLocale), 0);
        ok_ptr_eq(End, s);
        errno = 0;
        ok_int(pfn(L"99999999999999999999", NULL, 10, CLocale), -1);
        ok_int(errno, ERANGE);
        errno = 0;
        ok_int(pfn(L"1", NULL, 1, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH(wcstod, "wcstod", "_o_wcstod",
        const wchar_t *s = L" -1.5e2x";
        wchar_t *End = NULL;
        ok(pfn(s, &End) == -150.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s + 7);
        ok(pfn(L"0x1.8p1", NULL) == 3.0, "%s: wrong hexadecimal value\n", Name);
        ok(_isnan(pfn(L"nan", NULL)), "%s: no NaN\n", Name);
        errno = 0;
        ok(pfn(L"1e999", NULL) == INFINITY, "%s: no overflow\n", Name);
        ok_int(errno, ERANGE);
        s = L"e5";
        ok(pfn(s, &End) == 0.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s));
    BOTH(_wcstod_l, "_wcstod_l", "_o__wcstod_l",
        const wchar_t *s = L" -1.5e2x";
        wchar_t *End = NULL;
        ok(pfn(s, &End, CLocale) == -150.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s + 7);
        ok(pfn(L"0x1.8p1", NULL, CLocale) == 3.0, "%s: wrong hexadecimal value\n", Name);
        ok(_isnan(pfn(L"nan", NULL, CLocale)), "%s: no NaN\n", Name);
        errno = 0;
        ok(pfn(L"1e999", NULL, CLocale) == INFINITY, "%s: no overflow\n", Name);
        ok_int(errno, ERANGE);
        s = L"e5";
        ok(pfn(s, &End, CLocale) == 0.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s);
        ok(pfn(L"1,5", NULL, German) == 1.5, "%s: wrong decimal point\n", Name));
    BOTH(wcstof, "wcstof", "_o_wcstof",
        const wchar_t *s = L" -1.5e2x";
        wchar_t *End = NULL;
        ok(pfn(s, &End) == -150.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s + 7);
        ok(pfn(L"0x1.8p1", NULL) == 3.0, "%s: wrong hexadecimal value\n", Name);
        ok(_isnan(pfn(L"nan", NULL)), "%s: no NaN\n", Name);
        errno = 0;
        ok(pfn(L"1e999", NULL) == INFINITY, "%s: no overflow\n", Name);
        ok_int(errno, ERANGE);
        s = L"e5";
        ok(pfn(s, &End) == 0.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s));
    BOTH(_wcstof_l, "_wcstof_l", "_o__wcstof_l",
        const wchar_t *s = L" -1.5e2x";
        wchar_t *End = NULL;
        ok(pfn(s, &End, CLocale) == -150.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s + 7);
        ok(pfn(L"0x1.8p1", NULL, CLocale) == 3.0, "%s: wrong hexadecimal value\n", Name);
        ok(_isnan(pfn(L"nan", NULL, CLocale)), "%s: no NaN\n", Name);
        errno = 0;
        ok(pfn(L"1e999", NULL, CLocale) == INFINITY, "%s: no overflow\n", Name);
        ok_int(errno, ERANGE);
        s = L"e5";
        ok(pfn(s, &End, CLocale) == 0.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s);
        ok(pfn(L"1,5", NULL, German) == 1.5, "%s: wrong decimal point\n", Name));
    BOTH_TYPE(WCSTOLD, "wcstold", "_o_wcstold",
        const wchar_t *s = L" -1.5e2x";
        wchar_t *End = NULL;
        ok(pfn(s, &End) == -150.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s + 7);
        ok(pfn(L"0x1.8p1", NULL) == 3.0, "%s: wrong hexadecimal value\n", Name);
        ok(_isnan(pfn(L"nan", NULL)), "%s: no NaN\n", Name);
        errno = 0;
        ok(pfn(L"1e999", NULL) == INFINITY, "%s: no overflow\n", Name);
        ok_int(errno, ERANGE);
        s = L"e5";
        ok(pfn(s, &End) == 0.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s));
    BOTH_TYPE(WCSTOLDL, "_wcstold_l", "_o__wcstold_l",
        const wchar_t *s = L" -1.5e2x";
        wchar_t *End = NULL;
        ok(pfn(s, &End, CLocale) == -150.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s + 7);
        ok(pfn(L"0x1.8p1", NULL, CLocale) == 3.0, "%s: wrong hexadecimal value\n", Name);
        ok(_isnan(pfn(L"nan", NULL, CLocale)), "%s: no NaN\n", Name);
        errno = 0;
        ok(pfn(L"1e999", NULL, CLocale) == INFINITY, "%s: no overflow\n", Name);
        ok_int(errno, ERANGE);
        s = L"e5";
        ok(pfn(s, &End, CLocale) == 0.0, "%s: wrong value\n", Name);
        ok_ptr_eq(End, s);
        ok(pfn(L"1,5", NULL, German) == 1.5, "%s: wrong decimal point\n", Name));
}

static void TestToText(void)
{
    BOTH(_itoa, "_itoa", "_o__itoa",
        char Buffer[70];
        ok_ptr_eq(pfn(-15, Buffer, 10), Buffer);
        ok_a(Buffer, "-15");
        pfn(-15, Buffer, 16);
        ok_a(Buffer, "fffffff1");
        pfn(5, Buffer, 2);
        ok_a(Buffer, "101");
        pfn(35, Buffer, 36);
        ok_a(Buffer, "z");
        pfn(0, Buffer, 10);
        ok_a(Buffer, "0"));
    BOTH(_itoa_s, "_itoa_s", "_o__itoa_s",
        char Buffer[70];
        ok_int(pfn(-15, Buffer, 70, 10), 0);
        ok_a(Buffer, "-15");
        ok_int(pfn(123, Buffer, 4, 10), 0);
        ok_a(Buffer, "123");
        ok_int(pfn(123, Buffer, 3, 10), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(1, Buffer, 70, 37), EINVAL);
        ok_int(pfn(1, NULL, 70, 10), EINVAL));
    BOTH(_ltoa, "_ltoa", "_o__ltoa",
        char Buffer[70];
        ok_ptr_eq(pfn(-15, Buffer, 10), Buffer);
        ok_a(Buffer, "-15");
        pfn(-15, Buffer, 16);
        ok_a(Buffer, "fffffff1");
        pfn(5, Buffer, 2);
        ok_a(Buffer, "101");
        pfn(35, Buffer, 36);
        ok_a(Buffer, "z");
        pfn(0, Buffer, 10);
        ok_a(Buffer, "0"));
    BOTH(_ltoa_s, "_ltoa_s", "_o__ltoa_s",
        char Buffer[70];
        ok_int(pfn(-15, Buffer, 70, 10), 0);
        ok_a(Buffer, "-15");
        ok_int(pfn(123, Buffer, 4, 10), 0);
        ok_a(Buffer, "123");
        ok_int(pfn(123, Buffer, 3, 10), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(1, Buffer, 70, 37), EINVAL);
        ok_int(pfn(1, NULL, 70, 10), EINVAL));
    BOTH(_i64toa, "_i64toa", "_o__i64toa",
        char Buffer[70];
        ok_ptr_eq(pfn(-15, Buffer, 10), Buffer);
        ok_a(Buffer, "-15");
        pfn(-15, Buffer, 16);
        ok_a(Buffer, "fffffffffffffff1");
        pfn(5, Buffer, 2);
        ok_a(Buffer, "101");
        pfn(35, Buffer, 36);
        ok_a(Buffer, "z");
        pfn(0, Buffer, 10);
        ok_a(Buffer, "0"));
    BOTH(_i64toa_s, "_i64toa_s", "_o__i64toa_s",
        char Buffer[70];
        ok_int(pfn(-15, Buffer, 70, 10), 0);
        ok_a(Buffer, "-15");
        ok_int(pfn(123, Buffer, 4, 10), 0);
        ok_a(Buffer, "123");
        ok_int(pfn(123, Buffer, 3, 10), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(1, Buffer, 70, 37), EINVAL);
        ok_int(pfn(1, NULL, 70, 10), EINVAL));
    BOTH(_ultoa, "_ultoa", "_o__ultoa",
        char Buffer[70];
        ok_ptr_eq(pfn(-15, Buffer, 10), Buffer);
        ok_a(Buffer, "4294967281");
        pfn(-15, Buffer, 16);
        ok_a(Buffer, "fffffff1");
        pfn(5, Buffer, 2);
        ok_a(Buffer, "101");
        pfn(35, Buffer, 36);
        ok_a(Buffer, "z");
        pfn(0, Buffer, 10);
        ok_a(Buffer, "0"));
    BOTH(_ultoa_s, "_ultoa_s", "_o__ultoa_s",
        char Buffer[70];
        ok_int(pfn(-15, Buffer, 70, 10), 0);
        ok_a(Buffer, "4294967281");
        ok_int(pfn(123, Buffer, 4, 10), 0);
        ok_a(Buffer, "123");
        ok_int(pfn(123, Buffer, 3, 10), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(1, Buffer, 70, 37), EINVAL);
        ok_int(pfn(1, NULL, 70, 10), EINVAL));
    BOTH(_ui64toa, "_ui64toa", "_o__ui64toa",
        char Buffer[70];
        ok_ptr_eq(pfn(-15, Buffer, 10), Buffer);
        ok_a(Buffer, "18446744073709551601");
        pfn(-15, Buffer, 16);
        ok_a(Buffer, "fffffffffffffff1");
        pfn(5, Buffer, 2);
        ok_a(Buffer, "101");
        pfn(35, Buffer, 36);
        ok_a(Buffer, "z");
        pfn(0, Buffer, 10);
        ok_a(Buffer, "0"));
    BOTH(_ui64toa_s, "_ui64toa_s", "_o__ui64toa_s",
        char Buffer[70];
        ok_int(pfn(-15, Buffer, 70, 10), 0);
        ok_a(Buffer, "18446744073709551601");
        ok_int(pfn(123, Buffer, 4, 10), 0);
        ok_a(Buffer, "123");
        ok_int(pfn(123, Buffer, 3, 10), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(1, Buffer, 70, 37), EINVAL);
        ok_int(pfn(1, NULL, 70, 10), EINVAL));
    BOTH(_itow, "_itow", "_o__itow",
        wchar_t Buffer[70];
        ok_ptr_eq(pfn(-15, Buffer, 10), Buffer);
        ok_w(Buffer, L"-15");
        pfn(-15, Buffer, 16);
        ok_w(Buffer, L"fffffff1");
        pfn(5, Buffer, 2);
        ok_w(Buffer, L"101");
        pfn(35, Buffer, 36);
        ok_w(Buffer, L"z");
        pfn(0, Buffer, 10);
        ok_w(Buffer, L"0"));
    BOTH(_itow_s, "_itow_s", "_o__itow_s",
        wchar_t Buffer[70];
        ok_int(pfn(-15, Buffer, 70, 10), 0);
        ok_w(Buffer, L"-15");
        ok_int(pfn(123, Buffer, 4, 10), 0);
        ok_w(Buffer, L"123");
        ok_int(pfn(123, Buffer, 3, 10), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(1, Buffer, 70, 37), EINVAL);
        ok_int(pfn(1, NULL, 70, 10), EINVAL));
    BOTH(_ltow, "_ltow", "_o__ltow",
        wchar_t Buffer[70];
        ok_ptr_eq(pfn(-15, Buffer, 10), Buffer);
        ok_w(Buffer, L"-15");
        pfn(-15, Buffer, 16);
        ok_w(Buffer, L"fffffff1");
        pfn(5, Buffer, 2);
        ok_w(Buffer, L"101");
        pfn(35, Buffer, 36);
        ok_w(Buffer, L"z");
        pfn(0, Buffer, 10);
        ok_w(Buffer, L"0"));
    BOTH(_ltow_s, "_ltow_s", "_o__ltow_s",
        wchar_t Buffer[70];
        ok_int(pfn(-15, Buffer, 70, 10), 0);
        ok_w(Buffer, L"-15");
        ok_int(pfn(123, Buffer, 4, 10), 0);
        ok_w(Buffer, L"123");
        ok_int(pfn(123, Buffer, 3, 10), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(1, Buffer, 70, 37), EINVAL);
        ok_int(pfn(1, NULL, 70, 10), EINVAL));
    BOTH(_i64tow, "_i64tow", "_o__i64tow",
        wchar_t Buffer[70];
        ok_ptr_eq(pfn(-15, Buffer, 10), Buffer);
        ok_w(Buffer, L"-15");
        pfn(-15, Buffer, 16);
        ok_w(Buffer, L"fffffffffffffff1");
        pfn(5, Buffer, 2);
        ok_w(Buffer, L"101");
        pfn(35, Buffer, 36);
        ok_w(Buffer, L"z");
        pfn(0, Buffer, 10);
        ok_w(Buffer, L"0"));
    BOTH(_i64tow_s, "_i64tow_s", "_o__i64tow_s",
        wchar_t Buffer[70];
        ok_int(pfn(-15, Buffer, 70, 10), 0);
        ok_w(Buffer, L"-15");
        ok_int(pfn(123, Buffer, 4, 10), 0);
        ok_w(Buffer, L"123");
        ok_int(pfn(123, Buffer, 3, 10), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(1, Buffer, 70, 37), EINVAL);
        ok_int(pfn(1, NULL, 70, 10), EINVAL));
    BOTH(_ultow, "_ultow", "_o__ultow",
        wchar_t Buffer[70];
        ok_ptr_eq(pfn(-15, Buffer, 10), Buffer);
        ok_w(Buffer, L"4294967281");
        pfn(-15, Buffer, 16);
        ok_w(Buffer, L"fffffff1");
        pfn(5, Buffer, 2);
        ok_w(Buffer, L"101");
        pfn(35, Buffer, 36);
        ok_w(Buffer, L"z");
        pfn(0, Buffer, 10);
        ok_w(Buffer, L"0"));
    BOTH(_ultow_s, "_ultow_s", "_o__ultow_s",
        wchar_t Buffer[70];
        ok_int(pfn(-15, Buffer, 70, 10), 0);
        ok_w(Buffer, L"4294967281");
        ok_int(pfn(123, Buffer, 4, 10), 0);
        ok_w(Buffer, L"123");
        ok_int(pfn(123, Buffer, 3, 10), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(1, Buffer, 70, 37), EINVAL);
        ok_int(pfn(1, NULL, 70, 10), EINVAL));
    BOTH(_ui64tow, "_ui64tow", "_o__ui64tow",
        wchar_t Buffer[70];
        ok_ptr_eq(pfn(-15, Buffer, 10), Buffer);
        ok_w(Buffer, L"18446744073709551601");
        pfn(-15, Buffer, 16);
        ok_w(Buffer, L"fffffffffffffff1");
        pfn(5, Buffer, 2);
        ok_w(Buffer, L"101");
        pfn(35, Buffer, 36);
        ok_w(Buffer, L"z");
        pfn(0, Buffer, 10);
        ok_w(Buffer, L"0"));
    BOTH(_ui64tow_s, "_ui64tow_s", "_o__ui64tow_s",
        wchar_t Buffer[70];
        ok_int(pfn(-15, Buffer, 70, 10), 0);
        ok_w(Buffer, L"18446744073709551601");
        ok_int(pfn(123, Buffer, 4, 10), 0);
        ok_w(Buffer, L"123");
        ok_int(pfn(123, Buffer, 3, 10), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(1, Buffer, 70, 37), EINVAL);
        ok_int(pfn(1, NULL, 70, 10), EINVAL));
}

static void TestFloatText(void)
{
    BOTH(_atodbl, "_atodbl", "_o__atodbl",
        _CRT_DOUBLE Value;
        ok_int(pfn(&Value, "-2.5"), 0);
        ok(Value.x == -2.5, "%s: wrong value\n", Name);
        ok_int(pfn(&Value, "1e999"), _OVERFLOW);
        ok_int(pfn(&Value, "1e-999"), _UNDERFLOW));
    BOTH(_atodbl_l, "_atodbl_l", "_o__atodbl_l",
        _CRT_DOUBLE Value;
        ok_int(pfn(&Value, "2,5", German), 0);
        ok(Value.x == 2.5, "%s: wrong value\n", Name);
        ok_int(pfn(&Value, "2,5", CLocale), 0);
        ok(Value.x == 2.0, "%s: wrong value\n", Name);
        ok_int(pfn(&Value, "1e999", CLocale), _OVERFLOW));
    BOTH(_atoflt, "_atoflt", "_o__atoflt",
        _CRT_FLOAT Value;
        ok_int(pfn(&Value, "-2.5"), 0);
        ok(Value.f == -2.5, "%s: wrong value\n", Name);
        ok_int(pfn(&Value, "1e99"), _OVERFLOW);
        ok_int(pfn(&Value, "1e-99"), _UNDERFLOW));
    BOTH(_atoflt_l, "_atoflt_l", "_o__atoflt_l",
        _CRT_FLOAT Value;
        ok_int(pfn(&Value, "2,5", German), 0);
        ok(Value.f == 2.5, "%s: wrong value\n", Name);
        ok_int(pfn(&Value, "2,5", CLocale), 0);
        ok(Value.f == 2.0, "%s: wrong value\n", Name);
        ok_int(pfn(&Value, "1e99", CLocale), _OVERFLOW));
    {
        /* 1.5 as an 80-bit extended number: sign and exponent 3fff, mantissa c000000000000000 */
        static const unsigned char Extended[10] = { 0, 0, 0, 0, 0, 0, 0, 0xc0, 0xff, 0x3f };
        BOTH(_atoldbl, "_atoldbl", "_o__atoldbl",
            _LDOUBLE Value;
            ok_int(pfn(&Value, "1.5"), 0);
            ok(!memcmp(&Value, Extended, 10), "%s: wrong bytes\n", Name);
            ok_int(pfn(&Value, "1e9999"), _OVERFLOW));
        BOTH(_atoldbl_l, "_atoldbl_l", "_o__atoldbl_l",
            _LDOUBLE Value;
            ok_int(pfn(&Value, "1,5", German), 0);
            ok(!memcmp(&Value, Extended, 10), "%s: wrong bytes\n", Name);
            ok_int(pfn(&Value, "1e9999", CLocale), _OVERFLOW));
    }
    BOTH(_ecvt, "_ecvt", "_o__ecvt",
        int Point = 9, Sign = 9;
        ok_a(pfn(3.1415926535, 10, &Point, &Sign), "3141592654");
        ok_int(Point, 1);
        ok_int(Sign, 0);
        ok_a(pfn(-0.015, 2, &Point, &Sign), "15");
        ok_int(Point, -1);
        ok(Sign != 0, "%s: no sign\n", Name));
    BOTH(_fcvt, "_fcvt", "_o__fcvt",
        int Point = 9, Sign = 9;
        ok_a(pfn(3.1415926535, 7, &Point, &Sign), "31415927");
        ok_int(Point, 1);
        ok_int(Sign, 0);
        ok_a(pfn(-12.25, 2, &Point, &Sign), "1225");
        ok_int(Point, 2);
        ok(Sign != 0, "%s: no sign\n", Name));
    BOTH(_ecvt_s, "_ecvt_s", "_o__ecvt_s",
        char Buffer[20];
        int Point = 9, Sign = 9;
        ok_int(pfn(Buffer, 20, 3.1415926535, 10, &Point, &Sign), 0);
        ok_a(Buffer, "3141592654");
        ok_int(Point, 1);
        ok_int(Sign, 0);
        ok_int(pfn(NULL, 20, 1.0, 5, &Point, &Sign), EINVAL);
        ok_int(pfn(Buffer, 20, 1.0, 5, NULL, &Sign), EINVAL));
    BOTH(_fcvt_s, "_fcvt_s", "_o__fcvt_s",
        char Buffer[20];
        int Point = 9, Sign = 9;
        ok_int(pfn(Buffer, 20, 3.1415926535, 7, &Point, &Sign), 0);
        ok_a(Buffer, "31415927");
        ok_int(Point, 1);
        ok_int(Sign, 0);
        ok_int(pfn(NULL, 20, 1.0, 5, &Point, &Sign), EINVAL));
    BOTH(_gcvt, "_gcvt", "_o__gcvt",
        char Buffer[30];
        ok_ptr_eq(pfn(12.5, 5, Buffer), Buffer);
        ok_a(Buffer, "12.5");
        pfn(-0.25, 5, Buffer);
        ok_a(Buffer, "-0.25"));
    BOTH(_gcvt_s, "_gcvt_s", "_o__gcvt_s",
        char Buffer[30];
        ok_int(pfn(Buffer, 30, 12.5, 5), 0);
        ok_a(Buffer, "12.5");
        ok_int(pfn(NULL, 30, 12.5, 5), EINVAL);
        ok_int(pfn(Buffer, 5, 12.5, 5), ERANGE);
        ok_int(Buffer[0], 0));
}

START_TEST(o_convert)
{
    _invalid_parameter_handler Previous = _set_invalid_parameter_handler(IgnoreInvalidParameter);

    CLocale = _create_locale(LC_ALL, "C");
    German = _create_locale(LC_ALL, "German_Germany.1252");
    ok(CLocale && German, "Cannot create the locales\n");
    if (CLocale && German)
    {
        TestFromNarrow();
        TestFromWide();
        TestToText();
        TestFloatText();
    }
    _free_locale(CLocale);
    _free_locale(German);
    _set_invalid_parameter_handler(Previous);
}
