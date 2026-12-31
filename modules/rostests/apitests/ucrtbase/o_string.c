/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the string functions of ucrtbase and their _o_ exports
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "o_exports.h"
#include <locale.h>
#include <wchar.h>

static _locale_t CLocale, German;

typedef wchar_t *(__cdecl *WCSTOK)(wchar_t *, const wchar_t *, wchar_t **);
typedef errno_t (__cdecl *MEMCPY_S)(void *, size_t, const void *, size_t);
typedef errno_t (__cdecl *WMEMCPY_S)(wchar_t *, size_t, const wchar_t *, size_t);

static void TestNarrow(void)
{
    BOTH(_stricmp, "_stricmp", "_o__stricmp",
        ok(pfn("abc", "abc") == 0, "%s: equal strings differ\n", Name);
        ok(pfn("abc", "abd") < 0, "%s: abc is not below abd\n", Name);
        ok(pfn("abd", "abc") > 0, "%s: abd is not above abc\n", Name);
        ok(pfn("ab", "abc") < 0, "%s: a prefix is not below\n", Name);
        ok(pfn("aBC", "AbC") == 0, "%s: the case counts\n", Name);
        errno = 0;
        ok_int(pfn(NULL, "a"), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_stricmp_l, "_stricmp_l", "_o__stricmp_l",
        ok(pfn("abc", "abc", CLocale) == 0, "%s: equal strings differ\n", Name);
        ok(pfn("abc", "abd", CLocale) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn("abd", "abc", CLocale) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn("ab", "abc", CLocale) < 0, "%s: a prefix is not below\n", Name);
        ok(pfn("aBC", "AbC", CLocale) == 0, "%s: the case counts\n", Name);
        ok(pfn("\xe4", "\xc4", German) == 0, "%s: German letters differ by case\n", Name);
        errno = 0;
        ok_int(pfn(NULL, "a", CLocale), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_strnicmp, "_strnicmp", "_o__strnicmp",
        ok(pfn("abc", "abc", 3) == 0, "%s: equal strings differ\n", Name);
        ok(pfn("abc", "abd", 3) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn("abd", "abc", 3) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn("abcX", "abcY", 3) == 0, "%s: the count is ignored\n", Name);
        ok(pfn("a", "b", 0) == 0, "%s: a count of 0 compares\n", Name);
        ok(pfn("aBC", "AbC", 3) == 0, "%s: the case counts\n", Name);
        errno = 0;
        ok_int(pfn(NULL, "a", 1), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_strnicmp_l, "_strnicmp_l", "_o__strnicmp_l",
        ok(pfn("abc", "abc", 3, CLocale) == 0, "%s: equal strings differ\n", Name);
        ok(pfn("abc", "abd", 3, CLocale) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn("abd", "abc", 3, CLocale) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn("abcX", "abcY", 3, CLocale) == 0, "%s: the count is ignored\n", Name);
        ok(pfn("a", "b", 0, CLocale) == 0, "%s: a count of 0 compares\n", Name);
        ok(pfn("aBC", "AbC", 3, CLocale) == 0, "%s: the case counts\n", Name);
        ok(pfn("\xe4", "\xc4", 1, German) == 0, "%s: German letters differ by case\n", Name);
        errno = 0;
        ok_int(pfn(NULL, "a", 1, CLocale), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(strcoll, "strcoll", "_o_strcoll",
        ok(pfn("abc", "abc") == 0, "%s: equal strings differ\n", Name);
        ok(pfn("abc", "abd") < 0, "%s: abc is not below abd\n", Name);
        ok(pfn("abd", "abc") > 0, "%s: abd is not above abc\n", Name);
        ok(pfn("ab", "abc") < 0, "%s: a prefix is not below\n", Name);
        ok(pfn("abc", "ABC") != 0, "%s: the case is ignored\n", Name);
        errno = 0;
        ok_int(pfn(NULL, "a"), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_strcoll_l, "_strcoll_l", "_o__strcoll_l",
        ok(pfn("abc", "abc", CLocale) == 0, "%s: equal strings differ\n", Name);
        ok(pfn("abc", "abd", CLocale) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn("abd", "abc", CLocale) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn("ab", "abc", CLocale) < 0, "%s: a prefix is not below\n", Name);
        ok(pfn("abc", "ABC", CLocale) != 0, "%s: the case is ignored\n", Name);
        errno = 0;
        ok_int(pfn(NULL, "a", CLocale), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_stricoll, "_stricoll", "_o__stricoll",
        ok(pfn("abc", "abc") == 0, "%s: equal strings differ\n", Name);
        ok(pfn("abc", "abd") < 0, "%s: abc is not below abd\n", Name);
        ok(pfn("abd", "abc") > 0, "%s: abd is not above abc\n", Name);
        ok(pfn("ab", "abc") < 0, "%s: a prefix is not below\n", Name);
        ok(pfn("aBC", "AbC") == 0, "%s: the case counts\n", Name);
        errno = 0;
        ok_int(pfn(NULL, "a"), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_stricoll_l, "_stricoll_l", "_o__stricoll_l",
        ok(pfn("abc", "abc", CLocale) == 0, "%s: equal strings differ\n", Name);
        ok(pfn("abc", "abd", CLocale) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn("abd", "abc", CLocale) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn("ab", "abc", CLocale) < 0, "%s: a prefix is not below\n", Name);
        ok(pfn("aBC", "AbC", CLocale) == 0, "%s: the case counts\n", Name);
        ok(pfn("\xe4", "\xc4", German) == 0, "%s: German letters differ by case\n", Name);
        errno = 0;
        ok_int(pfn(NULL, "a", CLocale), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_strncoll, "_strncoll", "_o__strncoll",
        ok(pfn("abc", "abc", 3) == 0, "%s: equal strings differ\n", Name);
        ok(pfn("abc", "abd", 3) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn("abd", "abc", 3) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn("abcX", "abcY", 3) == 0, "%s: the count is ignored\n", Name);
        ok(pfn("a", "b", 0) == 0, "%s: a count of 0 compares\n", Name);
        ok(pfn("abc", "ABC", 3) != 0, "%s: the case is ignored\n", Name);
        errno = 0;
        ok_int(pfn(NULL, "a", 1), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_strncoll_l, "_strncoll_l", "_o__strncoll_l",
        ok(pfn("abc", "abc", 3, CLocale) == 0, "%s: equal strings differ\n", Name);
        ok(pfn("abc", "abd", 3, CLocale) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn("abd", "abc", 3, CLocale) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn("abcX", "abcY", 3, CLocale) == 0, "%s: the count is ignored\n", Name);
        ok(pfn("a", "b", 0, CLocale) == 0, "%s: a count of 0 compares\n", Name);
        ok(pfn("abc", "ABC", 3, CLocale) != 0, "%s: the case is ignored\n", Name);
        errno = 0;
        ok_int(pfn(NULL, "a", 1, CLocale), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_strnicoll, "_strnicoll", "_o__strnicoll",
        ok(pfn("abc", "abc", 3) == 0, "%s: equal strings differ\n", Name);
        ok(pfn("abc", "abd", 3) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn("abd", "abc", 3) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn("abcX", "abcY", 3) == 0, "%s: the count is ignored\n", Name);
        ok(pfn("a", "b", 0) == 0, "%s: a count of 0 compares\n", Name);
        ok(pfn("aBC", "AbC", 3) == 0, "%s: the case counts\n", Name);
        errno = 0;
        ok_int(pfn(NULL, "a", 1), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_strnicoll_l, "_strnicoll_l", "_o__strnicoll_l",
        ok(pfn("abc", "abc", 3, CLocale) == 0, "%s: equal strings differ\n", Name);
        ok(pfn("abc", "abd", 3, CLocale) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn("abd", "abc", 3, CLocale) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn("abcX", "abcY", 3, CLocale) == 0, "%s: the count is ignored\n", Name);
        ok(pfn("a", "b", 0, CLocale) == 0, "%s: a count of 0 compares\n", Name);
        ok(pfn("aBC", "AbC", 3, CLocale) == 0, "%s: the case counts\n", Name);
        ok(pfn("\xe4", "\xc4", 1, German) == 0, "%s: German letters differ by case\n", Name);
        errno = 0;
        ok_int(pfn(NULL, "a", 1, CLocale), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_strlwr, "_strlwr", "_o__strlwr",
        char Buffer[8];
        strcpy(Buffer, "aBC1z");
        ok_ptr_eq(pfn(Buffer), Buffer);
        ok_a(Buffer, "abc1z");
        errno = 0;
        ok_ptr_eq(pfn(NULL), NULL);
        ok_int(errno, EINVAL));
    BOTH(_strlwr_s, "_strlwr_s", "_o__strlwr_s",
        char Buffer[8];
        strcpy(Buffer, "aBC1z");
        ok_int(pfn(Buffer, 6), 0);
        ok_a(Buffer, "abc1z");
        strcpy(Buffer, "aBC1z");
        ok_int(pfn(Buffer, 5), EINVAL);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 5), EINVAL));
    BOTH(_strlwr_l, "_strlwr_l", "_o__strlwr_l",
        char Buffer[8];
        strcpy(Buffer, "aBC1z");
        ok_ptr_eq(pfn(Buffer, CLocale), Buffer);
        ok_a(Buffer, "abc1z");
        strcpy(Buffer, "\xc4");
        pfn(Buffer, German);
        ok_a(Buffer, "\xe4");
        errno = 0;
        ok_ptr_eq(pfn(NULL, CLocale), NULL);
        ok_int(errno, EINVAL));
    BOTH(_strlwr_s_l, "_strlwr_s_l", "_o__strlwr_s_l",
        char Buffer[8];
        strcpy(Buffer, "aBC1z");
        ok_int(pfn(Buffer, 6, CLocale), 0);
        ok_a(Buffer, "abc1z");
        strcpy(Buffer, "\xc4");
        ok_int(pfn(Buffer, 8, German), 0);
        ok_a(Buffer, "\xe4");
        strcpy(Buffer, "aBC1z");
        ok_int(pfn(Buffer, 5, CLocale), EINVAL);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 5, CLocale), EINVAL));
    BOTH(_strupr, "_strupr", "_o__strupr",
        char Buffer[8];
        strcpy(Buffer, "aBc1Z");
        ok_ptr_eq(pfn(Buffer), Buffer);
        ok_a(Buffer, "ABC1Z");
        errno = 0;
        ok_ptr_eq(pfn(NULL), NULL);
        ok_int(errno, EINVAL));
    BOTH(_strupr_s, "_strupr_s", "_o__strupr_s",
        char Buffer[8];
        strcpy(Buffer, "aBc1Z");
        ok_int(pfn(Buffer, 6), 0);
        ok_a(Buffer, "ABC1Z");
        strcpy(Buffer, "aBc1Z");
        ok_int(pfn(Buffer, 5), EINVAL);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 5), EINVAL));
    BOTH(_strupr_l, "_strupr_l", "_o__strupr_l",
        char Buffer[8];
        strcpy(Buffer, "aBc1Z");
        ok_ptr_eq(pfn(Buffer, CLocale), Buffer);
        ok_a(Buffer, "ABC1Z");
        strcpy(Buffer, "\xe4");
        pfn(Buffer, German);
        ok_a(Buffer, "\xc4");
        errno = 0;
        ok_ptr_eq(pfn(NULL, CLocale), NULL);
        ok_int(errno, EINVAL));
    BOTH(_strupr_s_l, "_strupr_s_l", "_o__strupr_s_l",
        char Buffer[8];
        strcpy(Buffer, "aBc1Z");
        ok_int(pfn(Buffer, 6, CLocale), 0);
        ok_a(Buffer, "ABC1Z");
        strcpy(Buffer, "\xe4");
        ok_int(pfn(Buffer, 8, German), 0);
        ok_a(Buffer, "\xc4");
        strcpy(Buffer, "aBc1Z");
        ok_int(pfn(Buffer, 5, CLocale), EINVAL);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 5, CLocale), EINVAL));
    BOTH(strcpy_s, "strcpy_s", "_o_strcpy_s",
        char Buffer[8] = "zzzzzz";
        ok_int(pfn(Buffer, 4, "abc"), 0);
        ok_a(Buffer, "abc");
        ok_int(pfn(Buffer, 3, "abc"), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 3, "abc"), EINVAL);
        strcpy(Buffer, "x");
        ok_int(pfn(Buffer, 3, NULL), EINVAL);
        ok_int(Buffer[0], 0);
        ok_int(pfn(Buffer, 0, "a"), EINVAL));
    BOTH(strcat_s, "strcat_s", "_o_strcat_s",
        char Buffer[8] = "ab";
        ok_int(pfn(Buffer, 5, "cd"), 0);
        ok_a(Buffer, "abcd");
        ok_int(pfn(Buffer, 5, "e"), ERANGE);
        ok_int(Buffer[0], 0);
        strcpy(Buffer, "abcd");
        ok_int(pfn(Buffer, 4, "e"), EINVAL);
        ok_int(pfn(NULL, 4, "e"), EINVAL));
    BOTH(strncpy_s, "strncpy_s", "_o_strncpy_s",
        char Buffer[8] = "zzzzzz";
        ok_int(pfn(Buffer, 4, "abcdef", 3), 0);
        ok_a(Buffer, "abc");
        ok_int(pfn(Buffer, 4, "abcdef", _TRUNCATE), STRUNCATE);
        ok_a(Buffer, "abc");
        ok_int(pfn(Buffer, 3, "abcdef", 3), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 3, "abc", 1), EINVAL));
    BOTH(strncat_s, "strncat_s", "_o_strncat_s",
        char Buffer[8] = "ab";
        ok_int(pfn(Buffer, 5, "cdef", 2), 0);
        ok_a(Buffer, "abcd");
        ok_int(pfn(Buffer, 6, "efg", _TRUNCATE), STRUNCATE);
        ok_a(Buffer, "abcde");
        ok_int(pfn(Buffer, 6, "fg", 2), ERANGE);
        ok_int(Buffer[0], 0));
    BOTH(_strset_s, "_strset_s", "_o__strset_s",
        char Buffer[8] = "abcd";
        ok_int(pfn(Buffer, 5, 'x'), 0);
        ok_a(Buffer, "xxxx");
        ok_int(pfn(Buffer, 4, 'y'), EINVAL);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 4, 'y'), EINVAL));
    BOTH(_strnset_s, "_strnset_s", "_o__strnset_s",
        char Buffer[8] = "abcd";
        ok_int(pfn(Buffer, 5, 'x', 2), 0);
        ok_a(Buffer, "xxcd");
        ok_int(pfn(Buffer, 5, 'y', 9), 0);
        ok_a(Buffer, "yyyy");
        ok_int(pfn(Buffer, 4, 'z', 4), EINVAL);
        ok_int(Buffer[0], 0));
    BOTH(_strdup, "_strdup", "_o__strdup",
        char *Copy = pfn("abc");
        ok_a(Copy, "abc");
        free(Copy);
        ok_ptr_eq(pfn(NULL), NULL));
    BOTH(_strxfrm_l, "_strxfrm_l", "_o__strxfrm_l",
        char Buffer[8] = "zzzzzz";
        ok_int(pfn(Buffer, "abc", 8, CLocale), 3);
        ok_a(Buffer, "abc");
        ok_int(pfn(NULL, "abc", 0, CLocale), 3);
        errno = 0;
        ok_int(pfn(Buffer, NULL, 8, CLocale), INT_MAX);
        ok_int(errno, EINVAL));
    BOTH(strtok_s, "strtok_s", "_o_strtok_s",
        char Buffer[] = ",a,;bc";
        char *Next = NULL;
        ok_a(pfn(Buffer, ",;", &Next), "a");
        ok_a(pfn(NULL, ",;", &Next), "bc");
        ok_ptr_eq(pfn(NULL, ",;", &Next), NULL);
        errno = 0;
        ok_ptr_eq(pfn(Buffer, NULL, &Next), NULL);
        ok_int(errno, EINVAL));
    BOTH(strtok, "strtok", "_o_strtok",
        char Buffer[] = ",a,;bc";
        ok_a(pfn(Buffer, ",;"), "a");
        ok_a(pfn(NULL, ",;"), "bc");
        ok_ptr_eq(pfn(NULL, ",;"), NULL));
    BOTH(strerror, "strerror", "_o_strerror",
        ok_a(pfn(ENOENT), "No such file or directory");
        ok_a(pfn(0), "No error");
        ok_a(pfn(9999), "Unknown error"));
    BOTH(_strerror, "_strerror", "_o__strerror",
        errno = ENOENT;
        ok_a(pfn("pre"), "pre: No such file or directory\n");
        errno = ENOENT;
        ok_a(pfn(NULL), "No such file or directory\n"));
    BOTH(strerror_s, "strerror_s", "_o_strerror_s",
        char Buffer[40];
        ok_int(pfn(Buffer, 40, ENOENT), 0);
        ok_a(Buffer, "No such file or directory");
        ok_int(pfn(Buffer, 8, ENOENT), 0);
        ok_a(Buffer, "No such");
        ok_int(pfn(NULL, 8, ENOENT), EINVAL);
        ok_int(pfn(Buffer, 0, ENOENT), EINVAL));
    BOTH(_strerror_s, "_strerror_s", "_o__strerror_s",
        char Buffer[40];
        errno = ENOENT;
        ok_int(pfn(Buffer, 40, "pre"), 0);
        ok_a(Buffer, "pre: No such file or directory");
        ok_int(pfn(NULL, 40, "pre"), EINVAL));
}

static void TestWide(void)
{
    BOTH(_wcsicmp, "_wcsicmp", "_o__wcsicmp",
        ok(pfn(L"abc", L"abc") == 0, "%s: equal strings differ\n", Name);
        ok(pfn(L"abc", L"abd") < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(L"abd", L"abc") > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(L"ab", L"abc") < 0, "%s: a prefix is not below\n", Name);
        ok(pfn(L"aBC", L"AbC") == 0, "%s: the case counts\n", Name);
        errno = 0;
        ok_int(pfn(NULL, L"a"), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_wcsicmp_l, "_wcsicmp_l", "_o__wcsicmp_l",
        ok(pfn(L"abc", L"abc", CLocale) == 0, "%s: equal strings differ\n", Name);
        ok(pfn(L"abc", L"abd", CLocale) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(L"abd", L"abc", CLocale) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(L"ab", L"abc", CLocale) < 0, "%s: a prefix is not below\n", Name);
        ok(pfn(L"aBC", L"AbC", CLocale) == 0, "%s: the case counts\n", Name);
        ok(pfn(L"\x00e4", L"\x00c4", German) == 0, "%s: German letters differ by case\n", Name);
        errno = 0;
        ok_int(pfn(NULL, L"a", CLocale), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_wcsnicmp, "_wcsnicmp", "_o__wcsnicmp",
        ok(pfn(L"abc", L"abc", 3) == 0, "%s: equal strings differ\n", Name);
        ok(pfn(L"abc", L"abd", 3) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(L"abd", L"abc", 3) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(L"abcX", L"abcY", 3) == 0, "%s: the count is ignored\n", Name);
        ok(pfn(L"a", L"b", 0) == 0, "%s: a count of 0 compares\n", Name);
        ok(pfn(L"aBC", L"AbC", 3) == 0, "%s: the case counts\n", Name);
        errno = 0;
        ok_int(pfn(NULL, L"a", 1), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_wcsnicmp_l, "_wcsnicmp_l", "_o__wcsnicmp_l",
        ok(pfn(L"abc", L"abc", 3, CLocale) == 0, "%s: equal strings differ\n", Name);
        ok(pfn(L"abc", L"abd", 3, CLocale) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(L"abd", L"abc", 3, CLocale) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(L"abcX", L"abcY", 3, CLocale) == 0, "%s: the count is ignored\n", Name);
        ok(pfn(L"a", L"b", 0, CLocale) == 0, "%s: a count of 0 compares\n", Name);
        ok(pfn(L"aBC", L"AbC", 3, CLocale) == 0, "%s: the case counts\n", Name);
        ok(pfn(L"\x00e4", L"\x00c4", 1, German) == 0, "%s: German letters differ by case\n", Name);
        errno = 0;
        ok_int(pfn(NULL, L"a", 1, CLocale), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(wcscoll, "wcscoll", "_o_wcscoll",
        ok(pfn(L"abc", L"abc") == 0, "%s: equal strings differ\n", Name);
        ok(pfn(L"abc", L"abd") < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(L"abd", L"abc") > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(L"ab", L"abc") < 0, "%s: a prefix is not below\n", Name);
        ok(pfn(L"abc", L"ABC") != 0, "%s: the case is ignored\n", Name);
        errno = 0;
        ok_int(pfn(NULL, L"a"), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_wcscoll_l, "_wcscoll_l", "_o__wcscoll_l",
        ok(pfn(L"abc", L"abc", CLocale) == 0, "%s: equal strings differ\n", Name);
        ok(pfn(L"abc", L"abd", CLocale) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(L"abd", L"abc", CLocale) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(L"ab", L"abc", CLocale) < 0, "%s: a prefix is not below\n", Name);
        ok(pfn(L"abc", L"ABC", CLocale) != 0, "%s: the case is ignored\n", Name);
        errno = 0;
        ok_int(pfn(NULL, L"a", CLocale), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_wcsicoll, "_wcsicoll", "_o__wcsicoll",
        ok(pfn(L"abc", L"abc") == 0, "%s: equal strings differ\n", Name);
        ok(pfn(L"abc", L"abd") < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(L"abd", L"abc") > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(L"ab", L"abc") < 0, "%s: a prefix is not below\n", Name);
        ok(pfn(L"aBC", L"AbC") == 0, "%s: the case counts\n", Name);
        errno = 0;
        ok_int(pfn(NULL, L"a"), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_wcsicoll_l, "_wcsicoll_l", "_o__wcsicoll_l",
        ok(pfn(L"abc", L"abc", CLocale) == 0, "%s: equal strings differ\n", Name);
        ok(pfn(L"abc", L"abd", CLocale) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(L"abd", L"abc", CLocale) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(L"ab", L"abc", CLocale) < 0, "%s: a prefix is not below\n", Name);
        ok(pfn(L"aBC", L"AbC", CLocale) == 0, "%s: the case counts\n", Name);
        ok(pfn(L"\x00e4", L"\x00c4", German) == 0, "%s: German letters differ by case\n", Name);
        errno = 0;
        ok_int(pfn(NULL, L"a", CLocale), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_wcsncoll, "_wcsncoll", "_o__wcsncoll",
        ok(pfn(L"abc", L"abc", 3) == 0, "%s: equal strings differ\n", Name);
        ok(pfn(L"abc", L"abd", 3) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(L"abd", L"abc", 3) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(L"abcX", L"abcY", 3) == 0, "%s: the count is ignored\n", Name);
        ok(pfn(L"a", L"b", 0) == 0, "%s: a count of 0 compares\n", Name);
        ok(pfn(L"abc", L"ABC", 3) != 0, "%s: the case is ignored\n", Name);
        errno = 0;
        ok_int(pfn(NULL, L"a", 1), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_wcsncoll_l, "_wcsncoll_l", "_o__wcsncoll_l",
        ok(pfn(L"abc", L"abc", 3, CLocale) == 0, "%s: equal strings differ\n", Name);
        ok(pfn(L"abc", L"abd", 3, CLocale) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(L"abd", L"abc", 3, CLocale) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(L"abcX", L"abcY", 3, CLocale) == 0, "%s: the count is ignored\n", Name);
        ok(pfn(L"a", L"b", 0, CLocale) == 0, "%s: a count of 0 compares\n", Name);
        ok(pfn(L"abc", L"ABC", 3, CLocale) != 0, "%s: the case is ignored\n", Name);
        errno = 0;
        ok_int(pfn(NULL, L"a", 1, CLocale), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_wcsnicoll, "_wcsnicoll", "_o__wcsnicoll",
        ok(pfn(L"abc", L"abc", 3) == 0, "%s: equal strings differ\n", Name);
        ok(pfn(L"abc", L"abd", 3) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(L"abd", L"abc", 3) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(L"abcX", L"abcY", 3) == 0, "%s: the count is ignored\n", Name);
        ok(pfn(L"a", L"b", 0) == 0, "%s: a count of 0 compares\n", Name);
        ok(pfn(L"aBC", L"AbC", 3) == 0, "%s: the case counts\n", Name);
        errno = 0;
        ok_int(pfn(NULL, L"a", 1), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_wcsnicoll_l, "_wcsnicoll_l", "_o__wcsnicoll_l",
        ok(pfn(L"abc", L"abc", 3, CLocale) == 0, "%s: equal strings differ\n", Name);
        ok(pfn(L"abc", L"abd", 3, CLocale) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(L"abd", L"abc", 3, CLocale) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(L"abcX", L"abcY", 3, CLocale) == 0, "%s: the count is ignored\n", Name);
        ok(pfn(L"a", L"b", 0, CLocale) == 0, "%s: a count of 0 compares\n", Name);
        ok(pfn(L"aBC", L"AbC", 3, CLocale) == 0, "%s: the case counts\n", Name);
        ok(pfn(L"\x00e4", L"\x00c4", 1, German) == 0, "%s: German letters differ by case\n", Name);
        errno = 0;
        ok_int(pfn(NULL, L"a", 1, CLocale), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_wcslwr, "_wcslwr", "_o__wcslwr",
        wchar_t Buffer[8];
        wcscpy(Buffer, L"aBC1z");
        ok_ptr_eq(pfn(Buffer), Buffer);
        ok_w(Buffer, L"abc1z");
        errno = 0;
        ok_ptr_eq(pfn(NULL), NULL);
        ok_int(errno, EINVAL));
    BOTH(_wcslwr_s, "_wcslwr_s", "_o__wcslwr_s",
        wchar_t Buffer[8];
        wcscpy(Buffer, L"aBC1z");
        ok_int(pfn(Buffer, 6), 0);
        ok_w(Buffer, L"abc1z");
        wcscpy(Buffer, L"aBC1z");
        ok_int(pfn(Buffer, 5), EINVAL);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 5), EINVAL));
    BOTH(_wcslwr_l, "_wcslwr_l", "_o__wcslwr_l",
        wchar_t Buffer[8];
        wcscpy(Buffer, L"aBC1z");
        ok_ptr_eq(pfn(Buffer, CLocale), Buffer);
        ok_w(Buffer, L"abc1z");
        wcscpy(Buffer, L"\x00c4");
        pfn(Buffer, German);
        ok_w(Buffer, L"\x00e4");
        errno = 0;
        ok_ptr_eq(pfn(NULL, CLocale), NULL);
        ok_int(errno, EINVAL));
    BOTH(_wcslwr_s_l, "_wcslwr_s_l", "_o__wcslwr_s_l",
        wchar_t Buffer[8];
        wcscpy(Buffer, L"aBC1z");
        ok_int(pfn(Buffer, 6, CLocale), 0);
        ok_w(Buffer, L"abc1z");
        wcscpy(Buffer, L"\x00c4");
        ok_int(pfn(Buffer, 8, German), 0);
        ok_w(Buffer, L"\x00e4");
        wcscpy(Buffer, L"aBC1z");
        ok_int(pfn(Buffer, 5, CLocale), EINVAL);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 5, CLocale), EINVAL));
    BOTH(_wcsupr, "_wcsupr", "_o__wcsupr",
        wchar_t Buffer[8];
        wcscpy(Buffer, L"aBc1Z");
        ok_ptr_eq(pfn(Buffer), Buffer);
        ok_w(Buffer, L"ABC1Z");
        errno = 0;
        ok_ptr_eq(pfn(NULL), NULL);
        ok_int(errno, EINVAL));
    BOTH(_wcsupr_s, "_wcsupr_s", "_o__wcsupr_s",
        wchar_t Buffer[8];
        wcscpy(Buffer, L"aBc1Z");
        ok_int(pfn(Buffer, 6), 0);
        ok_w(Buffer, L"ABC1Z");
        wcscpy(Buffer, L"aBc1Z");
        ok_int(pfn(Buffer, 5), EINVAL);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 5), EINVAL));
    BOTH(_wcsupr_l, "_wcsupr_l", "_o__wcsupr_l",
        wchar_t Buffer[8];
        wcscpy(Buffer, L"aBc1Z");
        ok_ptr_eq(pfn(Buffer, CLocale), Buffer);
        ok_w(Buffer, L"ABC1Z");
        wcscpy(Buffer, L"\x00e4");
        pfn(Buffer, German);
        ok_w(Buffer, L"\x00c4");
        errno = 0;
        ok_ptr_eq(pfn(NULL, CLocale), NULL);
        ok_int(errno, EINVAL));
    BOTH(_wcsupr_s_l, "_wcsupr_s_l", "_o__wcsupr_s_l",
        wchar_t Buffer[8];
        wcscpy(Buffer, L"aBc1Z");
        ok_int(pfn(Buffer, 6, CLocale), 0);
        ok_w(Buffer, L"ABC1Z");
        wcscpy(Buffer, L"\x00e4");
        ok_int(pfn(Buffer, 8, German), 0);
        ok_w(Buffer, L"\x00c4");
        wcscpy(Buffer, L"aBc1Z");
        ok_int(pfn(Buffer, 5, CLocale), EINVAL);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 5, CLocale), EINVAL));
    BOTH(wcscpy_s, "wcscpy_s", "_o_wcscpy_s",
        wchar_t Buffer[8] = L"zzzzzz";
        ok_int(pfn(Buffer, 4, L"abc"), 0);
        ok_w(Buffer, L"abc");
        ok_int(pfn(Buffer, 3, L"abc"), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 3, L"abc"), EINVAL);
        wcscpy(Buffer, L"x");
        ok_int(pfn(Buffer, 3, NULL), EINVAL);
        ok_int(Buffer[0], 0);
        ok_int(pfn(Buffer, 0, L"a"), EINVAL));
    BOTH(wcscat_s, "wcscat_s", "_o_wcscat_s",
        wchar_t Buffer[8] = L"ab";
        ok_int(pfn(Buffer, 5, L"cd"), 0);
        ok_w(Buffer, L"abcd");
        ok_int(pfn(Buffer, 5, L"e"), ERANGE);
        ok_int(Buffer[0], 0);
        wcscpy(Buffer, L"abcd");
        ok_int(pfn(Buffer, 4, L"e"), EINVAL);
        ok_int(pfn(NULL, 4, L"e"), EINVAL));
    BOTH(wcsncpy_s, "wcsncpy_s", "_o_wcsncpy_s",
        wchar_t Buffer[8] = L"zzzzzz";
        ok_int(pfn(Buffer, 4, L"abcdef", 3), 0);
        ok_w(Buffer, L"abc");
        ok_int(pfn(Buffer, 4, L"abcdef", _TRUNCATE), STRUNCATE);
        ok_w(Buffer, L"abc");
        ok_int(pfn(Buffer, 3, L"abcdef", 3), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 3, L"abc", 1), EINVAL));
    BOTH(wcsncat_s, "wcsncat_s", "_o_wcsncat_s",
        wchar_t Buffer[8] = L"ab";
        ok_int(pfn(Buffer, 5, L"cdef", 2), 0);
        ok_w(Buffer, L"abcd");
        ok_int(pfn(Buffer, 6, L"efg", _TRUNCATE), STRUNCATE);
        ok_w(Buffer, L"abcde");
        ok_int(pfn(Buffer, 6, L"fg", 2), ERANGE);
        ok_int(Buffer[0], 0));
    BOTH(_wcsset_s, "_wcsset_s", "_o__wcsset_s",
        wchar_t Buffer[8] = L"abcd";
        ok_int(pfn(Buffer, 5, L'x'), 0);
        ok_w(Buffer, L"xxxx");
        ok_int(pfn(Buffer, 4, L'y'), EINVAL);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 4, L'y'), EINVAL));
    BOTH(_wcsnset_s, "_wcsnset_s", "_o__wcsnset_s",
        wchar_t Buffer[8] = L"abcd";
        ok_int(pfn(Buffer, 5, L'x', 2), 0);
        ok_w(Buffer, L"xxcd");
        ok_int(pfn(Buffer, 5, L'y', 9), 0);
        ok_w(Buffer, L"yyyy");
        ok_int(pfn(Buffer, 4, L'z', 4), EINVAL);
        ok_int(Buffer[0], 0));
    BOTH(_wcsdup, "_wcsdup", "_o__wcsdup",
        wchar_t *Copy = pfn(L"abc");
        ok_w(Copy, L"abc");
        free(Copy);
        ok_ptr_eq(pfn(NULL), NULL));
    BOTH(_wcsset, "_wcsset", "_o__wcsset",
        wchar_t Buffer[8] = L"abcd";
        ok_ptr_eq(pfn(Buffer, L'x'), Buffer);
        ok_w(Buffer, L"xxxx"));
    BOTH(_wcsnset, "_wcsnset", "_o__wcsnset",
        wchar_t Buffer[8] = L"abcd";
        ok_ptr_eq(pfn(Buffer, L'x', 3), Buffer);
        ok_w(Buffer, L"xxxd");
        pfn(Buffer, L'y', 9);
        ok_w(Buffer, L"yyyy"));
    BOTH(wcscpy, "wcscpy", "_o_wcscpy",
        wchar_t Buffer[8] = L"zzzzzz";
        ok_ptr_eq(pfn(Buffer, L"abc"), Buffer);
        ok_w(Buffer, L"abc");
        ok_int(Buffer[4], L'z'));
    BOTH(_wcsxfrm_l, "_wcsxfrm_l", "_o__wcsxfrm_l",
        wchar_t Buffer[8] = L"zzzzzz";
        ok_int(pfn(Buffer, L"abc", 8, CLocale), 3);
        ok_w(Buffer, L"abc");
        ok_int(pfn(NULL, L"abc", 0, CLocale), 3);
        errno = 0;
        ok_int(pfn(Buffer, NULL, 8, CLocale), INT_MAX);
        ok_int(errno, EINVAL));
    BOTH(wcstok_s, "wcstok_s", "_o_wcstok_s",
        wchar_t Buffer[] = L",a,;bc";
        wchar_t *Next = NULL;
        ok_w(pfn(Buffer, L",;", &Next), L"a");
        ok_w(pfn(NULL, L",;", &Next), L"bc");
        ok_ptr_eq(pfn(NULL, L",;", &Next), NULL);
        errno = 0;
        ok_ptr_eq(pfn(Buffer, NULL, &Next), NULL);
        ok_int(errno, EINVAL));
    BOTH_TYPE(WCSTOK, "wcstok", "_o_wcstok",
        wchar_t Buffer[] = L",a,;bc";
        wchar_t *Next = NULL;
        ok_w(pfn(Buffer, L",;", &Next), L"a");
        ok_w(pfn(NULL, L",;", &Next), L"bc");
        ok_ptr_eq(pfn(NULL, L",;", &Next), NULL));
    BOTH(_wcserror, "_wcserror", "_o__wcserror",
        ok_w(pfn(ENOENT), L"No such file or directory");
        ok_w(pfn(0), L"No error");
        ok_w(pfn(9999), L"Unknown error"));
    BOTH(__wcserror, "__wcserror", "_o___wcserror",
        errno = ENOENT;
        ok_w(pfn(L"pre"), L"pre: No such file or directory\n");
        errno = ENOENT;
        ok_w(pfn(NULL), L"No such file or directory\n"));
    BOTH(_wcserror_s, "_wcserror_s", "_o__wcserror_s",
        wchar_t Buffer[40];
        ok_int(pfn(Buffer, 40, ENOENT), 0);
        ok_w(Buffer, L"No such file or directory");
        ok_int(pfn(Buffer, 8, ENOENT), 0);
        ok_w(Buffer, L"No such");
        ok_int(pfn(NULL, 8, ENOENT), EINVAL);
        ok_int(pfn(Buffer, 0, ENOENT), EINVAL));
}

static void TestMemory(void)
{
    BOTH(_memicmp, "_memicmp", "_o__memicmp",
        ok_int(pfn("aBc", "AbCx", 3), 0);
        ok(pfn("abc", "abd", 3) < 0, "%s: abc is not below abd\n", Name);
        ok_int(pfn("a", "b", 0), 0);
        errno = 0;
        ok_int(pfn(NULL, "b", 1), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_memicmp_l, "_memicmp_l", "_o__memicmp_l",
        ok_int(pfn("aBc", "AbCx", 3, CLocale), 0);
        ok(pfn("abd", "abc", 3, CLocale) > 0, "%s: abd is not above abc\n", Name);
        ok_int(pfn("\xe4", "\xc4", 1, German), 0);
        ok(pfn("\xe4", "\xc4", 1, CLocale) != 0, "%s: the C locale folds German letters\n", Name));
    BOTH_TYPE(MEMCPY_S, "memcpy_s", "_o_memcpy_s",
        char Buffer[4] = "xyz";
        ok_int(pfn(Buffer, 4, "ab", 2), 0);
        ok_a(Buffer, "abz");
        ok_int(pfn(Buffer, 2, "abc", 3), ERANGE);
        ok_int(Buffer[0] | Buffer[1], 0);
        ok_int(Buffer[2], 'z');
        ok_int(pfn(NULL, 2, "abc", 1), EINVAL);
        ok_int(pfn(NULL, 0, NULL, 0), 0));
    BOTH_TYPE(WMEMCPY_S, "wmemcpy_s", "_o_wmemcpy_s",
        wchar_t Buffer[4] = L"xyz";
        ok_int(pfn(Buffer, 4, L"ab", 2), 0);
        ok_w(Buffer, L"abz");
        ok_int(pfn(Buffer, 2, L"abc", 3), ERANGE);
        ok_int(Buffer[0] | Buffer[1], 0);
        ok_int(pfn(NULL, 2, L"abc", 1), EINVAL));
    BOTH_TYPE(WMEMCPY_S, "wmemmove_s", "_o_wmemmove_s",
        wchar_t Buffer[6] = L"abcde";
        ok_int(pfn(Buffer + 1, 5, Buffer, 3), 0);
        ok_w(Buffer, L"aabce");
        ok_int(pfn(Buffer, 2, L"abc", 3), ERANGE);
        ok_int(pfn(NULL, 2, L"abc", 1), EINVAL));
    BOTH(_swab, "_swab", "_o__swab",
        char Source[] = "badcfe";
        char Buffer[] = "zzzzzz";
        pfn(Source, Buffer, 4);
        ok_a(Buffer, "abcdzz"));
}

START_TEST(o_string)
{
    _invalid_parameter_handler Previous = _set_invalid_parameter_handler(IgnoreInvalidParameter);

    CLocale = _create_locale(LC_ALL, "C");
    German = _create_locale(LC_ALL, "German_Germany.1252");
    ok(CLocale && German, "Cannot create the locales\n");
    if (CLocale && German)
    {
        TestNarrow();
        TestWide();
        TestMemory();
    }
    _free_locale(CLocale);
    _free_locale(German);
    _set_invalid_parameter_handler(Previous);
}
