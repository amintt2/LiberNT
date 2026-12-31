/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the character class functions of ucrtbase and their _o_ exports
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "o_exports.h"
#include <ctype.h>
#include <locale.h>
#include <wchar.h>
#include <wctype.h>

/*
 * No public source describes these functions, so their expectations are not verified: ___lc_codepage_func, ___mb_cur_max_l_func, __pctype_func,
 * __pwctype_func, _isctype, _isctype_l, is_wctype.
 */

typedef int (__cdecl *CLASSIFY)(int);
typedef int (__cdecl *CLASSIFYL)(int, _locale_t);
typedef int (__cdecl *WCLASSIFY)(wint_t);
typedef int (__cdecl *WCLASSIFYL)(wint_t, _locale_t);
typedef BOOL (*MEMBER)(int);

static _locale_t CLocale, German;

/* C11 7.4: the classes of the "C" locale */
static BOOL IsUpper(int c) { return c >= 'A' && c <= 'Z'; }
static BOOL IsLower(int c) { return c >= 'a' && c <= 'z'; }
static BOOL IsAlpha(int c) { return IsUpper(c) || IsLower(c); }
static BOOL IsDigit(int c) { return c >= '0' && c <= '9'; }
static BOOL IsAlnum(int c) { return IsAlpha(c) || IsDigit(c); }
static BOOL IsXdigit(int c) { return IsDigit(c) || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f'); }
static BOOL IsBlank(int c) { return c == ' ' || c == '\t'; }
static BOOL IsSpace(int c) { return c == ' ' || (c >= 9 && c <= 13); }
static BOOL IsCntrl(int c) { return c < 32 || c == 127; }
static BOOL IsPrint(int c) { return c >= 32 && c < 127; }
static BOOL IsGraph(int c) { return c > 32 && c < 127; }
static BOOL IsPunct(int c) { return IsGraph(c) && !IsAlnum(c); }
static BOOL IsLowerOrDigit(int c) { return IsLower(c) || IsDigit(c); }
static BOOL IsSymbolFirst(int c) { return IsAlpha(c) || c == '_'; }
static BOOL IsSymbol(int c) { return IsAlnum(c) || c == '_'; }

#define CHECK_CLASS(Call, Member) \
    do \
    { \
        int c; \
        for (c = 0; c < 128; c++) \
            ok(!!(Call) == !!Member(c), "%s(%d) is wrong\n", Name, c); \
    } while (0)

#define ONE(Function, Base, ...) \
    do \
    { \
        const char *Name = Base; \
        __typeof__(&Function) pfn = (__typeof__(&Function))GetCrtExport(Name); \
        if (pfn) \
        { \
            __VA_ARGS__; \
        } \
    } while (0)

static void TestClasses(void)
{
    BOTH_TYPE(CLASSIFY, "isalnum", "_o_isalnum", CHECK_CLASS(pfn(c), IsAlnum));
    BOTH_TYPE(WCLASSIFY, "iswalnum", "_o_iswalnum", CHECK_CLASS(pfn(c), IsAlnum));
    ONE(_isalnum_l, "_isalnum_l", CHECK_CLASS(pfn(c, CLocale), IsAlnum));
    ONE(_iswalnum_l, "_iswalnum_l", CHECK_CLASS(pfn(c, CLocale), IsAlnum));
    BOTH_TYPE(CLASSIFY, "isalpha", "_o_isalpha", CHECK_CLASS(pfn(c), IsAlpha));
    BOTH_TYPE(WCLASSIFY, "iswalpha", "_o_iswalpha", CHECK_CLASS(pfn(c), IsAlpha));
    ONE(_isalpha_l, "_isalpha_l", CHECK_CLASS(pfn(c, CLocale), IsAlpha));
    ONE(_iswalpha_l, "_iswalpha_l", CHECK_CLASS(pfn(c, CLocale), IsAlpha));
    BOTH_TYPE(CLASSIFY, "isblank", "_o_isblank", CHECK_CLASS(pfn(c), IsBlank));
    BOTH_TYPE(WCLASSIFY, "iswblank", "_o_iswblank", CHECK_CLASS(pfn(c), IsBlank));
    ONE(_isblank_l, "_isblank_l", CHECK_CLASS(pfn(c, CLocale), IsBlank));
    ONE(_iswblank_l, "_iswblank_l", CHECK_CLASS(pfn(c, CLocale), IsBlank));
    BOTH_TYPE(CLASSIFY, "iscntrl", "_o_iscntrl", CHECK_CLASS(pfn(c), IsCntrl));
    BOTH_TYPE(WCLASSIFY, "iswcntrl", "_o_iswcntrl", CHECK_CLASS(pfn(c), IsCntrl));
    ONE(_iscntrl_l, "_iscntrl_l", CHECK_CLASS(pfn(c, CLocale), IsCntrl));
    ONE(_iswcntrl_l, "_iswcntrl_l", CHECK_CLASS(pfn(c, CLocale), IsCntrl));
    BOTH_TYPE(CLASSIFY, "isdigit", "_o_isdigit", CHECK_CLASS(pfn(c), IsDigit));
    BOTH_TYPE(WCLASSIFY, "iswdigit", "_o_iswdigit", CHECK_CLASS(pfn(c), IsDigit));
    ONE(_isdigit_l, "_isdigit_l", CHECK_CLASS(pfn(c, CLocale), IsDigit));
    ONE(_iswdigit_l, "_iswdigit_l", CHECK_CLASS(pfn(c, CLocale), IsDigit));
    BOTH_TYPE(CLASSIFY, "isgraph", "_o_isgraph", CHECK_CLASS(pfn(c), IsGraph));
    BOTH_TYPE(WCLASSIFY, "iswgraph", "_o_iswgraph", CHECK_CLASS(pfn(c), IsGraph));
    ONE(_isgraph_l, "_isgraph_l", CHECK_CLASS(pfn(c, CLocale), IsGraph));
    ONE(_iswgraph_l, "_iswgraph_l", CHECK_CLASS(pfn(c, CLocale), IsGraph));
    BOTH_TYPE(CLASSIFY, "islower", "_o_islower", CHECK_CLASS(pfn(c), IsLower));
    BOTH_TYPE(WCLASSIFY, "iswlower", "_o_iswlower", CHECK_CLASS(pfn(c), IsLower));
    ONE(_islower_l, "_islower_l", CHECK_CLASS(pfn(c, CLocale), IsLower));
    ONE(_iswlower_l, "_iswlower_l", CHECK_CLASS(pfn(c, CLocale), IsLower));
    BOTH_TYPE(CLASSIFY, "isprint", "_o_isprint", CHECK_CLASS(pfn(c), IsPrint));
    BOTH_TYPE(WCLASSIFY, "iswprint", "_o_iswprint", CHECK_CLASS(pfn(c), IsPrint));
    ONE(_isprint_l, "_isprint_l", CHECK_CLASS(pfn(c, CLocale), IsPrint));
    ONE(_iswprint_l, "_iswprint_l", CHECK_CLASS(pfn(c, CLocale), IsPrint));
    BOTH_TYPE(CLASSIFY, "ispunct", "_o_ispunct", CHECK_CLASS(pfn(c), IsPunct));
    BOTH_TYPE(WCLASSIFY, "iswpunct", "_o_iswpunct", CHECK_CLASS(pfn(c), IsPunct));
    ONE(_ispunct_l, "_ispunct_l", CHECK_CLASS(pfn(c, CLocale), IsPunct));
    ONE(_iswpunct_l, "_iswpunct_l", CHECK_CLASS(pfn(c, CLocale), IsPunct));
    BOTH_TYPE(CLASSIFY, "isspace", "_o_isspace", CHECK_CLASS(pfn(c), IsSpace));
    BOTH_TYPE(WCLASSIFY, "iswspace", "_o_iswspace", CHECK_CLASS(pfn(c), IsSpace));
    ONE(_isspace_l, "_isspace_l", CHECK_CLASS(pfn(c, CLocale), IsSpace));
    ONE(_iswspace_l, "_iswspace_l", CHECK_CLASS(pfn(c, CLocale), IsSpace));
    BOTH_TYPE(CLASSIFY, "isupper", "_o_isupper", CHECK_CLASS(pfn(c), IsUpper));
    BOTH_TYPE(WCLASSIFY, "iswupper", "_o_iswupper", CHECK_CLASS(pfn(c), IsUpper));
    ONE(_isupper_l, "_isupper_l", CHECK_CLASS(pfn(c, CLocale), IsUpper));
    ONE(_iswupper_l, "_iswupper_l", CHECK_CLASS(pfn(c, CLocale), IsUpper));
    BOTH_TYPE(CLASSIFY, "isxdigit", "_o_isxdigit", CHECK_CLASS(pfn(c), IsXdigit));
    BOTH_TYPE(WCLASSIFY, "iswxdigit", "_o_iswxdigit", CHECK_CLASS(pfn(c), IsXdigit));
    ONE(_isxdigit_l, "_isxdigit_l", CHECK_CLASS(pfn(c, CLocale), IsXdigit));
    ONE(_iswxdigit_l, "_iswxdigit_l", CHECK_CLASS(pfn(c, CLocale), IsXdigit));
    ONE(__iswcsym, "__iswcsym", CHECK_CLASS(pfn(c), IsSymbol));
    ONE(__iswcsymf, "__iswcsymf", CHECK_CLASS(pfn(c), IsSymbolFirst));
    ONE(_iswcsym_l, "_iswcsym_l", CHECK_CLASS(pfn(c, CLocale), IsSymbol));
    ONE(_iswcsymf_l, "_iswcsymf_l", CHECK_CLASS(pfn(c, CLocale), IsSymbolFirst));
    BOTH(iswascii, "iswascii", "_o_iswascii", ok(pfn(127), "%s(127) is 0\n", Name); ok(!pfn(128), "%s(128) is not 0\n", Name));
    ONE(_isalpha_l, "_isalpha_l", ok(pfn(0xe4, German), "%s: a German letter is none\n", Name); ok(!pfn(0xe4, CLocale), "%s: e4 is a letter in the C locale\n", Name));
    ONE(_isupper_l, "_isupper_l", ok(pfn(0xc4, German), "%s: c4 is not upper case\n", Name); ok(!pfn(0xe4, German), "%s: e4 is upper case\n", Name));
}

static void TestMasks(void)
{
    BOTH(_isctype, "_isctype", "_o__isctype", CHECK_CLASS(pfn(c, _UPPER), IsUpper); CHECK_CLASS(pfn(c, _DIGIT | _LOWER), IsLowerOrDigit));
    BOTH(_isctype_l, "_isctype_l", "_o__isctype_l", CHECK_CLASS(pfn(c, _UPPER, CLocale), IsUpper); ok(pfn(0xe4, _LOWER, German), "%s: e4 is not lower case\n", Name));
    BOTH(iswctype, "iswctype", "_o_iswctype", CHECK_CLASS(pfn(c, _UPPER), IsUpper); CHECK_CLASS(pfn(c, _DIGIT | _LOWER), IsLowerOrDigit));
    BOTH(is_wctype, "is_wctype", "_o_is_wctype", CHECK_CLASS(pfn(c, _UPPER), IsUpper); CHECK_CLASS(pfn(c, _DIGIT | _LOWER), IsLowerOrDigit));
    BOTH(_iswctype_l, "_iswctype_l", "_o__iswctype_l", CHECK_CLASS(pfn(c, _UPPER, CLocale), IsUpper); CHECK_CLASS(pfn(c, _DIGIT | _LOWER, CLocale), IsLowerOrDigit));
    BOTH(__pctype_func, "__pctype_func", "_o___pctype_func", CHECK_CLASS(pfn()[c] & _UPPER, IsUpper); CHECK_CLASS(pfn()[c] & _SPACE, IsSpace); ok_int(pfn()[-1], 0));
    BOTH(__pwctype_func, "__pwctype_func", "_o___pwctype_func", CHECK_CLASS(pfn()[c] & _UPPER, IsUpper); CHECK_CLASS(pfn()[c] & _PUNCT, IsPunct); ok_int(pfn()[-1], 0));
}

static void TestCase(void)
{
    int c;

    for (c = 0; c < 128; c++)
    {
        int Lower = IsUpper(c) ? c + 32 : c, Upper = IsLower(c) ? c - 32 : c;

        BOTH(tolower, "tolower", "_o_tolower", ok_int(pfn(c), Lower));
        BOTH(toupper, "toupper", "_o_toupper", ok_int(pfn(c), Upper));
        BOTH(towlower, "towlower", "_o_towlower", ok_int(pfn(c), Lower));
        BOTH(towupper, "towupper", "_o_towupper", ok_int(pfn(c), Upper));
        BOTH(_tolower_l, "_tolower_l", "_o__tolower_l", ok_int(pfn(c, CLocale), Lower));
        BOTH(_toupper_l, "_toupper_l", "_o__toupper_l", ok_int(pfn(c, CLocale), Upper));
        BOTH(_towlower_l, "_towlower_l", "_o__towlower_l", ok_int(pfn(c, CLocale), Lower));
        BOTH(_towupper_l, "_towupper_l", "_o__towupper_l", ok_int(pfn(c, CLocale), Upper));
        /* These two require a letter of the other case */
        if (IsUpper(c)) BOTH_TYPE(CLASSIFY, "_tolower", "_o__tolower", ok_int(pfn(c), c + 32));
        if (IsLower(c)) BOTH_TYPE(CLASSIFY, "_toupper", "_o__toupper", ok_int(pfn(c), c - 32));
    }
    BOTH(_tolower_l, "_tolower_l", "_o__tolower_l", ok_int(pfn(0xc4, German), 0xe4); ok_int(pfn(0xc4, CLocale), 0xc4));
    BOTH(_toupper_l, "_toupper_l", "_o__toupper_l", ok_int(pfn(0xe4, German), 0xc4); ok_int(pfn(0xe4, CLocale), 0xe4));
    BOTH(_towlower_l, "_towlower_l", "_o__towlower_l", ok_int(pfn(0xc4, German), 0xe4));
    BOTH(_towupper_l, "_towupper_l", "_o__towupper_l", ok_int(pfn(0xe4, German), 0xc4));
}

static void TestLeadBytes(void)
{
    _locale_t Japanese = _create_locale(LC_ALL, "Japanese_Japan.932");
    char *Saved = _strdup(setlocale(LC_CTYPE, NULL));

    ok(Japanese != NULL, "Cannot create the locale\n");
    if (Japanese)
    {
        BOTH(_isleadbyte_l, "_isleadbyte_l", "_o__isleadbyte_l", ok(pfn(0x82, Japanese), "%s: 82 is none\n", Name); ok(!pfn('a', Japanese), "%s: a is one\n", Name); ok(!pfn(0x82, CLocale), "%s: 82 is one in the C locale\n", Name));
        ONE(___mb_cur_max_l_func, "___mb_cur_max_l_func", ok_int(pfn(Japanese), 2); ok_int(pfn(CLocale), 1));
        _free_locale(Japanese);
    }
    BOTH(isleadbyte, "isleadbyte", "_o_isleadbyte", ok(!pfn(0x82), "%s: 82 is one in the C locale\n", Name));
    BOTH(___mb_cur_max_func, "___mb_cur_max_func", "_o____mb_cur_max_func", ok_int(pfn(), 1));
    ok(setlocale(LC_CTYPE, "Japanese_Japan.932") != NULL, "Cannot set the locale\n");
    BOTH(isleadbyte, "isleadbyte", "_o_isleadbyte", ok(pfn(0x82), "%s: 82 is none\n", Name); ok(!pfn('a'), "%s: a is one\n", Name));
    BOTH(___mb_cur_max_func, "___mb_cur_max_func", "_o____mb_cur_max_func", ok_int(pfn(), 2));
    BOTH(___lc_codepage_func, "___lc_codepage_func", "_o____lc_codepage_func", ok_int(pfn(), 932));
    setlocale(LC_CTYPE, Saved);
    free(Saved);
}

START_TEST(o_ctype)
{
    CLocale = _create_locale(LC_ALL, "C");
    German = _create_locale(LC_ALL, "German_Germany.1252");
    ok(CLocale && German, "Cannot create the locales\n");
    if (CLocale && German)
    {
        TestClasses();
        TestMasks();
        TestCase();
        TestLeadBytes();
    }
    _free_locale(CLocale);
    _free_locale(German);
}
