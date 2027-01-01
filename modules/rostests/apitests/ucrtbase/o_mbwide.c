/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the multibyte and wide character conversions of ucrtbase and their _o_ exports
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "o_exports.h"
#include <locale.h>
#include <mbstring.h>
#include <uchar.h>
#include <wchar.h>

/* Code page 932: 82a0 is hiragana A, U+3042. German code page 1252 has no such character. */
static _locale_t CLocale, German, Japanese;

static void TestLocale(void)
{
    BOTH(_mblen_l, "_mblen_l", "_o__mblen_l",
        ok_int(pfn("\x82\xa0", 2, Japanese), 2);
        ok_int(pfn("a", 1, Japanese), 1);
        ok_int(pfn("", 1, Japanese), 0);
        ok_int(pfn("\x82\xa0", 1, Japanese), -1));
    BOTH(_mbtowc_l, "_mbtowc_l", "_o__mbtowc_l",
        wchar_t c = 0;
        ok_int(pfn(&c, "\x82\xa0", 2, Japanese), 2);
        ok_int(c, 0x3042);
        ok_int(pfn(&c, "\x82\xa0", 1, Japanese), -1);
        ok_int(pfn(&c, "", 1, Japanese), 0));
    BOTH(_mbstrlen_l, "_mbstrlen_l", "_o__mbstrlen_l",
        ok_int(pfn("a\x82\xa0""b", Japanese), 3);
        ok_int(pfn("a\x82", Japanese), -1));
    BOTH(_mbstrnlen_l, "_mbstrnlen_l", "_o__mbstrnlen_l",
        ok_int(pfn("a\x82\xa0""b", 9, Japanese), 3);
        ok_int(pfn("a\x82\xa0""b", 3, Japanese), 3);
        ok_int(pfn("\x82\xa0", 9, Japanese), 1);
        ok_int(pfn("", 9, Japanese), 0));
    BOTH(_mbstowcs_l, "_mbstowcs_l", "_o__mbstowcs_l",
        wchar_t Buffer[6] = L"zzzzz";
        ok_int(pfn(Buffer, "a\x82\xa0", 6, Japanese), 2);
        ok_w(Buffer, L"a\x3042");
        ok_int(pfn(NULL, "a\x82\xa0", 0, Japanese), 2);
        errno = 0;
        ok_int(pfn(Buffer, "a\x82", 6, Japanese), -1);
        ok_int(errno, EILSEQ));
    BOTH(_mbstowcs_s_l, "_mbstowcs_s_l", "_o__mbstowcs_s_l",
        wchar_t Buffer[6];
        size_t Count = 0;
        ok_int(pfn(&Count, Buffer, 6, "a\x82\xa0", _TRUNCATE, Japanese), 0);
        ok_w(Buffer, L"a\x3042");
        ok_int(Count, 3);
        ok_int(pfn(&Count, Buffer, 3, "abcd", _TRUNCATE, Japanese), STRUNCATE);
        ok_w(Buffer, L"ab");
        ok_int(pfn(&Count, Buffer, 3, "abcd", 4, Japanese), ERANGE);
        ok_int(Buffer[0], 0));
    BOTH(_wcstombs_l, "_wcstombs_l", "_o__wcstombs_l",
        char Buffer[6] = "zzzzz";
        ok_int(pfn(Buffer, L"a\x3042", 6, Japanese), 3);
        ok_a(Buffer, "a\x82\xa0");
        ok_int(pfn(NULL, L"a\x3042", 0, Japanese), 3);
        errno = 0;
        ok_int(pfn(Buffer, L"\x3042", 6, German), -1);
        ok_int(errno, EILSEQ));
    BOTH(_wcstombs_s_l, "_wcstombs_s_l", "_o__wcstombs_s_l",
        char Buffer[6];
        size_t Count = 0;
        ok_int(pfn(&Count, Buffer, 6, L"a\x3042", _TRUNCATE, Japanese), 0);
        ok_a(Buffer, "a\x82\xa0");
        ok_int(Count, 4);
        ok_int(pfn(&Count, Buffer, 3, L"abcd", _TRUNCATE, Japanese), STRUNCATE);
        ok_a(Buffer, "ab");
        ok_int(pfn(&Count, Buffer, 3, L"abcd", 4, Japanese), ERANGE);
        ok_int(Buffer[0], 0));
    BOTH(_wctomb_l, "_wctomb_l", "_o__wctomb_l",
        char Buffer[6] = "zzzzz";
        ok_int(pfn(Buffer, 0x3042, Japanese), 2);
        ok_a(Buffer, "\x82\xa0zzz");
        ok_int(pfn(Buffer, 0x3042, German), -1));
    BOTH(_wctomb_s_l, "_wctomb_s_l", "_o__wctomb_s_l",
        char Buffer[6] = "zzzzz";
        int Count = 0;
        ok_int(pfn(&Count, Buffer, 6, 0x3042, Japanese), 0);
        ok_int(Count, 2);
        ok(!memcmp(Buffer, "\x82\xa0", 2), "%s: wrong bytes\n", Name);
        ok_int(pfn(&Count, Buffer, 1, 0x3042, Japanese), ERANGE);
        ok_int(pfn(&Count, Buffer, 6, 0x3042, German), EILSEQ));
}

/* The global locale is Japanese here */
static void TestGlobal(void)
{
    BOTH(mblen, "mblen", "_o_mblen",
        ok_int(pfn("\x82\xa0", 2), 2);
        ok_int(pfn("a", 1), 1);
        ok_int(pfn("", 1), 0);
        ok_int(pfn("\x82\xa0", 1), -1));
    BOTH(mbtowc, "mbtowc", "_o_mbtowc",
        wchar_t c = 0;
        ok_int(pfn(&c, "\x82\xa0", 2), 2);
        ok_int(c, 0x3042);
        ok_int(pfn(&c, "\x82\xa0", 1), -1));
    BOTH(_mbstrlen, "_mbstrlen", "_o__mbstrlen",
        ok_int(pfn("a\x82\xa0""b"), 3);
        ok_int(pfn("a\x82"), -1));
    BOTH(_mbstrnlen, "_mbstrnlen", "_o__mbstrnlen",
        ok_int(pfn("a\x82\xa0""b", 9), 3);
        ok_int(pfn("a\x82\xa0""b", 3), 3));
    BOTH(mbstowcs, "mbstowcs", "_o_mbstowcs",
        wchar_t Buffer[6] = L"zzzzz";
        ok_int(pfn(Buffer, "a\x82\xa0", 6), 2);
        ok_w(Buffer, L"a\x3042");
        ok_int(pfn(NULL, "a\x82\xa0", 0), 2);
        errno = 0;
        ok_int(pfn(Buffer, "a\x82", 6), -1);
        ok_int(errno, EILSEQ));
    BOTH(mbstowcs_s, "mbstowcs_s", "_o_mbstowcs_s",
        wchar_t Buffer[6];
        size_t Count = 0;
        ok_int(pfn(&Count, Buffer, 6, "a\x82\xa0", _TRUNCATE), 0);
        ok_w(Buffer, L"a\x3042");
        ok_int(Count, 3);
        ok_int(pfn(&Count, Buffer, 3, "abcd", 4), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(&Count, NULL, 3, "abcd", 4), EINVAL));
    BOTH(wcstombs, "wcstombs", "_o_wcstombs",
        char Buffer[6] = "zzzzz";
        ok_int(pfn(Buffer, L"a\x3042", 6), 3);
        ok_a(Buffer, "a\x82\xa0");
        ok_int(pfn(NULL, L"a\x3042", 0), 3);
        errno = 0;
        ok_int(pfn(Buffer, L"\x0e01", 6), -1);
        ok_int(errno, EILSEQ));
    BOTH(wcstombs_s, "wcstombs_s", "_o_wcstombs_s",
        char Buffer[6];
        size_t Count = 0;
        ok_int(pfn(&Count, Buffer, 6, L"a\x3042", _TRUNCATE), 0);
        ok_a(Buffer, "a\x82\xa0");
        ok_int(Count, 4);
        ok_int(pfn(&Count, Buffer, 3, L"abcd", 4), ERANGE);
        ok_int(Buffer[0], 0));
    BOTH(wctomb, "wctomb", "_o_wctomb",
        char Buffer[6] = "zzzzz";
        ok_int(pfn(Buffer, 0x3042), 2);
        ok_a(Buffer, "\x82\xa0zzz");
        ok_int(pfn(Buffer, 0x0e01), -1));
    BOTH(wctomb_s, "wctomb_s", "_o_wctomb_s",
        char Buffer[6] = "zzzzz";
        int Count = 0;
        ok_int(pfn(&Count, Buffer, 6, 0x3042), 0);
        ok_int(Count, 2);
        ok(!memcmp(Buffer, "\x82\xa0", 2), "%s: wrong bytes\n", Name);
        ok_int(pfn(&Count, Buffer, 1, 0x3042), ERANGE));
    BOTH(btowc, "btowc", "_o_btowc",
        ok_int(pfn('a'), 'a');
        ok_int(pfn(0xb1), 0xff71);
        ok_int(pfn(0x82), WEOF);
        ok_int(pfn(EOF), WEOF));
    BOTH(wctob, "wctob", "_o_wctob",
        ok_int(pfn('a'), 'a');
        ok_int(pfn(0x3042), EOF);
        ok_int(pfn(WEOF), EOF));
    BOTH(mbrlen, "mbrlen", "_o_mbrlen",
        mbstate_t State = { 0 };
        ok_int(pfn("\x82\xa0", 2, &State), 2);
        ok_int(pfn("\x82", 1, &State), -2);
        ok((int)pfn("\xa0", 1, &State) > 0, "%s: the character is not complete\n", Name);
        ok_int(pfn("", 1, &State), 0));
    BOTH(mbrtowc, "mbrtowc", "_o_mbrtowc",
        mbstate_t State = { 0 };
        wchar_t c = 0;
        ok_int(pfn(&c, "\x82\xa0", 2, &State), 2);
        ok_int(c, 0x3042);
        c = 0;
        ok_int(pfn(&c, "\x82", 1, &State), -2);
        ok((int)pfn(&c, "\xa0", 1, &State) > 0, "%s: the character is not complete\n", Name);
        ok_int(c, 0x3042));
    BOTH(wcrtomb, "wcrtomb", "_o_wcrtomb",
        mbstate_t State = { 0 };
        char Buffer[MB_LEN_MAX];
        ok_int(pfn(Buffer, 0x3042, &State), 2);
        ok(!memcmp(Buffer, "\x82\xa0", 2), "%s: wrong bytes\n", Name);
        errno = 0;
        ok_int(pfn(Buffer, 0x0e01, &State), -1);
        ok_int(errno, EILSEQ));
    BOTH(wcrtomb_s, "wcrtomb_s", "_o_wcrtomb_s",
        mbstate_t State = { 0 };
        char Buffer[MB_LEN_MAX];
        size_t Count = 0;
        ok_int(pfn(&Count, Buffer, MB_LEN_MAX, 0x3042, &State), 0);
        ok_int(Count, 2);
        ok(!memcmp(Buffer, "\x82\xa0", 2), "%s: wrong bytes\n", Name);
        ok(pfn(&Count, Buffer, 1, 0x3042, &State) != 0, "%s: no error\n", Name));
    BOTH(mbsrtowcs, "mbsrtowcs", "_o_mbsrtowcs",
        mbstate_t State = { 0 };
        const char *s = "a\x82\xa0";
        wchar_t Buffer[6];
        ok_int(pfn(NULL, &s, 0, &State), 2);
        ok_int(pfn(Buffer, &s, 6, &State), 2);
        ok_w(Buffer, L"a\x3042");
        ok_ptr_eq(s, NULL));
    BOTH(mbsrtowcs_s, "mbsrtowcs_s", "_o_mbsrtowcs_s",
        mbstate_t State = { 0 };
        const char *s = "a\x82\xa0";
        wchar_t Buffer[6];
        size_t Count = 0;
        ok_int(pfn(&Count, Buffer, 6, &s, _TRUNCATE, &State), 0);
        ok_w(Buffer, L"a\x3042");
        ok_int(Count, 3);
        ok_int(pfn(&Count, NULL, 3, &s, 4, &State), EINVAL));
    BOTH(wcsrtombs, "wcsrtombs", "_o_wcsrtombs",
        mbstate_t State = { 0 };
        const wchar_t *s = L"a\x3042";
        char Buffer[6];
        ok_int(pfn(NULL, &s, 0, &State), 3);
        ok_int(pfn(Buffer, &s, 6, &State), 3);
        ok_a(Buffer, "a\x82\xa0");
        ok_ptr_eq(s, NULL));
    BOTH(wcsrtombs_s, "wcsrtombs_s", "_o_wcsrtombs_s",
        mbstate_t State = { 0 };
        const wchar_t *s = L"a\x3042";
        char Buffer[6];
        size_t Count = 0;
        ok_int(pfn(&Count, Buffer, 6, &s, _TRUNCATE, &State), 0);
        ok_a(Buffer, "a\x82\xa0");
        ok_int(Count, 4);
        s = L"abcd";
        ok_int(pfn(&Count, Buffer, 3, &s, 4, &State), ERANGE);
        ok_int(Buffer[0], 0));
}

/* These two always read UTF-8. U+1f600 needs a surrogate pair. */
static void TestUtf8(void)
{
    BOTH(mbrtoc16, "mbrtoc16", "_o_mbrtoc16",
        mbstate_t State = { 0 };
        char16_t c = 0;
        ok_int(pfn(&c, "\xe3\x81\x82", 3, &State), 3);
        ok_int(c, 0x3042);
        ok_int(pfn(&c, "\xf0\x9f\x98\x80", 4, &State), 4);
        ok_int(c, 0xd83d);
        ok_int(pfn(&c, "x", 1, &State), -3);
        ok_int(c, 0xde00);
        errno = 0;
        ok_int(pfn(&c, "\xff", 1, &State), -1);
        ok_int(errno, EILSEQ));
    BOTH(mbrtoc32, "mbrtoc32", "_o_mbrtoc32",
        mbstate_t State = { 0 };
        char32_t c = 0;
        ok_int(pfn(&c, "\xf0\x9f\x98\x80", 4, &State), 4);
        ok_int(c, 0x1f600);
        ok_int(pfn(&c, "\xe3", 1, &State), -2);
        ok_int(pfn(&c, "\x81\x82", 2, &State), 2);
        ok_int(c, 0x3042);
        errno = 0;
        ok_int(pfn(&c, "\xff", 1, &State), -1);
        ok_int(errno, EILSEQ));
}

START_TEST(o_mbwide)
{
    _invalid_parameter_handler Previous = _set_invalid_parameter_handler(IgnoreInvalidParameter);
    char *Saved = _strdup(setlocale(LC_CTYPE, NULL));

    CLocale = _create_locale(LC_ALL, "C");
    German = _create_locale(LC_ALL, "German_Germany.1252");
    Japanese = _create_locale(LC_ALL, "Japanese_Japan.932");
    ok(CLocale && German && Japanese, "Cannot create the locales\n");
    if (CLocale && German && Japanese)
    {
        TestLocale();
        ok(setlocale(LC_CTYPE, "Japanese_Japan.932") != NULL, "Cannot set the locale\n");
        TestGlobal();
        TestUtf8();
        setlocale(LC_CTYPE, Saved);
    }
    free(Saved);
    _free_locale(CLocale);
    _free_locale(German);
    _free_locale(Japanese);
    _set_invalid_parameter_handler(Previous);
}
