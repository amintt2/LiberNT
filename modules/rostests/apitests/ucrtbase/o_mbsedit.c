/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the multibyte string functions of ucrtbase that write, and their _o_ exports
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "o_exports.h"
#include <locale.h>
#include <mbctype.h>
#include <mbstring.h>

/* Code page 932: 82a0 is hiragana A, 8341 katakana A, 8260 and 8281 fullwidth A and a, b1 halfwidth katakana A */
#undef U
#define U(String) ((const unsigned char *)(String))

static _locale_t Japanese;

static void TestEdit(void)
{
    BOTH(_mbslwr, "_mbslwr", "_o__mbslwr",
        unsigned char Buffer[12] = "A\x82\x60\x83\x41";
        ok_ptr_eq(pfn(Buffer), Buffer);
        ok_a(Buffer, "a\x82\x81\x83\x41"));
    BOTH(_mbslwr_l, "_mbslwr_l", "_o__mbslwr_l",
        unsigned char Buffer[12] = "A\x82\x60\x83\x41";
        ok_ptr_eq(pfn(Buffer, Japanese), Buffer);
        ok_a(Buffer, "a\x82\x81\x83\x41"));
    BOTH(_mbsupr, "_mbsupr", "_o__mbsupr",
        unsigned char Buffer[12] = "a\x82\x81\x83\x61";
        ok_ptr_eq(pfn(Buffer), Buffer);
        ok_a(Buffer, "A\x82\x60\x83\x61"));
    BOTH(_mbsupr_l, "_mbsupr_l", "_o__mbsupr_l",
        unsigned char Buffer[12] = "a\x82\x81\x83\x61";
        ok_ptr_eq(pfn(Buffer, Japanese), Buffer);
        ok_a(Buffer, "A\x82\x60\x83\x61"));
    BOTH(_mbslwr_s, "_mbslwr_s", "_o__mbslwr_s",
        unsigned char Buffer[12] = "A\x82\x60";
        ok_int(pfn(Buffer, 4), 0);
        ok_a(Buffer, "a\x82\x81");
        ok_int(pfn(Buffer, 3), EINVAL);
        ok_int(pfn(NULL, 3), EINVAL));
    BOTH(_mbslwr_s_l, "_mbslwr_s_l", "_o__mbslwr_s_l",
        unsigned char Buffer[12] = "A\x82\x60";
        ok_int(pfn(Buffer, 4, Japanese), 0);
        ok_a(Buffer, "a\x82\x81");
        ok_int(pfn(Buffer, 3, Japanese), EINVAL);
        ok_int(pfn(NULL, 3, Japanese), EINVAL));
    BOTH(_mbsupr_s, "_mbsupr_s", "_o__mbsupr_s",
        unsigned char Buffer[12] = "a\x82\x81";
        ok_int(pfn(Buffer, 4), 0);
        ok_a(Buffer, "A\x82\x60");
        ok_int(pfn(Buffer, 3), EINVAL);
        ok_int(pfn(NULL, 3), EINVAL));
    BOTH(_mbsupr_s_l, "_mbsupr_s_l", "_o__mbsupr_s_l",
        unsigned char Buffer[12] = "a\x82\x81";
        ok_int(pfn(Buffer, 4, Japanese), 0);
        ok_a(Buffer, "A\x82\x60");
        ok_int(pfn(Buffer, 3, Japanese), EINVAL);
        ok_int(pfn(NULL, 3, Japanese), EINVAL));
    BOTH(_mbsrev, "_mbsrev", "_o__mbsrev",
        unsigned char Buffer[12] = "a\x82\xa0""b";
        ok_ptr_eq(pfn(Buffer), Buffer);
        ok_a(Buffer, "b\x82\xa0""a"));
    BOTH(_mbsrev_l, "_mbsrev_l", "_o__mbsrev_l",
        unsigned char Buffer[12] = "a\x82\xa0""b";
        ok_ptr_eq(pfn(Buffer, Japanese), Buffer);
        ok_a(Buffer, "b\x82\xa0""a"));
    BOTH(_mbsset, "_mbsset", "_o__mbsset",
        unsigned char Buffer[12] = "abcd";
        ok_ptr_eq(pfn(Buffer, 0x82a0), Buffer);
        ok_a(Buffer, "\x82\xa0\x82\xa0"));
    BOTH(_mbsset_l, "_mbsset_l", "_o__mbsset_l",
        unsigned char Buffer[12] = "abcd";
        ok_ptr_eq(pfn(Buffer, 0x82a0, Japanese), Buffer);
        ok_a(Buffer, "\x82\xa0\x82\xa0"));
    BOTH(_mbsnset, "_mbsnset", "_o__mbsnset",
        unsigned char Buffer[12] = "abcd";
        ok_ptr_eq(pfn(Buffer, 0x82a0, 1), Buffer);
        ok_a(Buffer, "\x82\xa0""cd"));
    BOTH(_mbsnset_l, "_mbsnset_l", "_o__mbsnset_l",
        unsigned char Buffer[12] = "abcd";
        ok_ptr_eq(pfn(Buffer, 0x82a0, 1, Japanese), Buffer);
        ok_a(Buffer, "\x82\xa0""cd"));
    BOTH(_mbsnbset, "_mbsnbset", "_o__mbsnbset",
        unsigned char Buffer[12] = "abcd";
        ok_ptr_eq(pfn(Buffer, 0x82a0, 2), Buffer);
        ok_a(Buffer, "\x82\xa0""cd"));
    BOTH(_mbsnbset_l, "_mbsnbset_l", "_o__mbsnbset_l",
        unsigned char Buffer[12] = "abcd";
        ok_ptr_eq(pfn(Buffer, 0x82a0, 2, Japanese), Buffer);
        ok_a(Buffer, "\x82\xa0""cd"));
    BOTH(_mbsncat, "_mbsncat", "_o__mbsncat",
        unsigned char Buffer[12] = "x";
        ok_ptr_eq(pfn(Buffer, U("a\x82\xa0""b"), 2), Buffer);
        ok_a(Buffer, "xa\x82\xa0"));
    BOTH(_mbsncat_l, "_mbsncat_l", "_o__mbsncat_l",
        unsigned char Buffer[12] = "x";
        ok_ptr_eq(pfn(Buffer, U("a\x82\xa0""b"), 2, Japanese), Buffer);
        ok_a(Buffer, "xa\x82\xa0"));
    BOTH(_mbsnbcat, "_mbsnbcat", "_o__mbsnbcat",
        unsigned char Buffer[12] = "x";
        ok_ptr_eq(pfn(Buffer, U("a\x82\xa0""b"), 3), Buffer);
        ok_a(Buffer, "xa\x82\xa0"));
    BOTH(_mbsnbcat_l, "_mbsnbcat_l", "_o__mbsnbcat_l",
        unsigned char Buffer[12] = "x";
        ok_ptr_eq(pfn(Buffer, U("a\x82\xa0""b"), 3, Japanese), Buffer);
        ok_a(Buffer, "xa\x82\xa0"));
    BOTH(_mbsncpy, "_mbsncpy", "_o__mbsncpy",
        unsigned char Buffer[12] = "zzzzzz";
        ok_ptr_eq(pfn(Buffer, U("a\x82\xa0""b"), 2), Buffer);
        ok_a(Buffer, "a\x82\xa0zzz"));
    BOTH(_mbsncpy_l, "_mbsncpy_l", "_o__mbsncpy_l",
        unsigned char Buffer[12] = "zzzzzz";
        ok_ptr_eq(pfn(Buffer, U("a\x82\xa0""b"), 2, Japanese), Buffer);
        ok_a(Buffer, "a\x82\xa0zzz"));
    BOTH(_mbsnbcpy, "_mbsnbcpy", "_o__mbsnbcpy",
        unsigned char Buffer[12] = "zzzzzz";
        ok_ptr_eq(pfn(Buffer, U("a\x82\xa0""b"), 3), Buffer);
        ok_a(Buffer, "a\x82\xa0zzz");
        pfn(Buffer, U("q"), 4);
        ok_a(Buffer, "q");
        ok_int(Buffer[3], 0));
    BOTH(_mbsnbcpy_l, "_mbsnbcpy_l", "_o__mbsnbcpy_l",
        unsigned char Buffer[12] = "zzzzzz";
        ok_ptr_eq(pfn(Buffer, U("a\x82\xa0""b"), 3, Japanese), Buffer);
        ok_a(Buffer, "a\x82\xa0zzz");
        pfn(Buffer, U("q"), 4, Japanese);
        ok_a(Buffer, "q");
        ok_int(Buffer[3], 0));
    BOTH(_mbccpy, "_mbccpy", "_o__mbccpy",
        unsigned char Buffer[12] = "zzzz";
        pfn(Buffer, U("\x82\xa0""b"));
        ok_a(Buffer, "\x82\xa0zz"));
    BOTH(_mbccpy_l, "_mbccpy_l", "_o__mbccpy_l",
        unsigned char Buffer[12] = "zzzz";
        pfn(Buffer, U("\x82\xa0""b"), Japanese);
        ok_a(Buffer, "\x82\xa0zz"));
}

static void TestSecure(void)
{
    BOTH(_mbccpy_s, "_mbccpy_s", "_o__mbccpy_s",
        unsigned char Buffer[12] = "zzzz";
        int Copied = 0;
        ok_int(pfn(Buffer, 3, &Copied, U("\x82\xa0""b")), 0);
        ok_a(Buffer, "\x82\xa0zz");
        ok_int(Copied, 2);
        ok_int(pfn(Buffer, 1, &Copied, U("\x82\xa0""b")), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 3, &Copied, U("a")), EINVAL));
    BOTH(_mbccpy_s_l, "_mbccpy_s_l", "_o__mbccpy_s_l",
        unsigned char Buffer[12] = "zzzz";
        int Copied = 0;
        ok_int(pfn(Buffer, 3, &Copied, U("\x82\xa0""b"), Japanese), 0);
        ok_a(Buffer, "\x82\xa0zz");
        ok_int(Copied, 2);
        ok_int(pfn(Buffer, 1, &Copied, U("\x82\xa0""b"), Japanese), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 3, &Copied, U("a"), Japanese), EINVAL));
    BOTH(_mbscpy_s, "_mbscpy_s", "_o__mbscpy_s",
        unsigned char Buffer[12] = "zzzz";
        ok_int(pfn(Buffer, 4, U("a\x82\xa0")), 0);
        ok_a(Buffer, "a\x82\xa0");
        ok_int(pfn(Buffer, 3, U("a\x82\xa0")), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 3, U("a")), EINVAL));
    BOTH(_mbscpy_s_l, "_mbscpy_s_l", "_o__mbscpy_s_l",
        unsigned char Buffer[12] = "zzzz";
        ok_int(pfn(Buffer, 4, U("a\x82\xa0"), Japanese), 0);
        ok_a(Buffer, "a\x82\xa0");
        ok_int(pfn(Buffer, 3, U("a\x82\xa0"), Japanese), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 3, U("a"), Japanese), EINVAL));
    BOTH(_mbscat_s, "_mbscat_s", "_o__mbscat_s",
        unsigned char Buffer[12] = "x";
        ok_int(pfn(Buffer, 4, U("\x82\xa0")), 0);
        ok_a(Buffer, "x\x82\xa0");
        ok_int(pfn(Buffer, 4, U("y")), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 3, U("a")), EINVAL));
    BOTH(_mbscat_s_l, "_mbscat_s_l", "_o__mbscat_s_l",
        unsigned char Buffer[12] = "x";
        ok_int(pfn(Buffer, 4, U("\x82\xa0"), Japanese), 0);
        ok_a(Buffer, "x\x82\xa0");
        ok_int(pfn(Buffer, 4, U("y"), Japanese), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 3, U("a"), Japanese), EINVAL));
    BOTH(_mbsncpy_s, "_mbsncpy_s", "_o__mbsncpy_s",
        unsigned char Buffer[12] = "zzzz";
        ok_int(pfn(Buffer, 4, U("a\x82\xa0""b"), 2), 0);
        ok_a(Buffer, "a\x82\xa0");
        ok_int(pfn(Buffer, 3, U("a\x82\xa0""b"), 2), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 3, U("a"), 1), EINVAL));
    BOTH(_mbsncpy_s_l, "_mbsncpy_s_l", "_o__mbsncpy_s_l",
        unsigned char Buffer[12] = "zzzz";
        ok_int(pfn(Buffer, 4, U("a\x82\xa0""b"), 2, Japanese), 0);
        ok_a(Buffer, "a\x82\xa0");
        ok_int(pfn(Buffer, 3, U("a\x82\xa0""b"), 2, Japanese), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 3, U("a"), 1, Japanese), EINVAL));
    BOTH(_mbsncat_s, "_mbsncat_s", "_o__mbsncat_s",
        unsigned char Buffer[12] = "x";
        ok_int(pfn(Buffer, 5, U("a\x82\xa0""b"), 2), 0);
        ok_a(Buffer, "xa\x82\xa0");
        ok_int(pfn(Buffer, 5, U("yz"), 1), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 3, U("a"), 1), EINVAL));
    BOTH(_mbsncat_s_l, "_mbsncat_s_l", "_o__mbsncat_s_l",
        unsigned char Buffer[12] = "x";
        ok_int(pfn(Buffer, 5, U("a\x82\xa0""b"), 2, Japanese), 0);
        ok_a(Buffer, "xa\x82\xa0");
        ok_int(pfn(Buffer, 5, U("yz"), 1, Japanese), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 3, U("a"), 1, Japanese), EINVAL));
    BOTH(_mbsnset_s, "_mbsnset_s", "_o__mbsnset_s",
        unsigned char Buffer[12] = "abcd";
        ok_int(pfn(Buffer, 5, 0x82a0, 1), 0);
        ok_a(Buffer, "\x82\xa0" "cd");
        ok_int(pfn(Buffer, 4, 'x', 4), EINVAL);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 4, 'x', 1), EINVAL));
    BOTH(_mbsnset_s_l, "_mbsnset_s_l", "_o__mbsnset_s_l",
        unsigned char Buffer[12] = "abcd";
        ok_int(pfn(Buffer, 5, 0x82a0, 1, Japanese), 0);
        ok_a(Buffer, "\x82\xa0" "cd");
        ok_int(pfn(Buffer, 4, 'x', 4, Japanese), EINVAL);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 4, 'x', 1, Japanese), EINVAL));
    BOTH(_mbsnbcpy_s, "_mbsnbcpy_s", "_o__mbsnbcpy_s",
        unsigned char Buffer[12] = "zzzz";
        ok_int(pfn(Buffer, 4, U("a\x82\xa0""b"), 3), 0);
        ok_a(Buffer, "a\x82\xa0");
        ok_int(pfn(Buffer, 3, U("a\x82\xa0""b"), 3), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 3, U("a"), 1), EINVAL));
    BOTH(_mbsnbcpy_s_l, "_mbsnbcpy_s_l", "_o__mbsnbcpy_s_l",
        unsigned char Buffer[12] = "zzzz";
        ok_int(pfn(Buffer, 4, U("a\x82\xa0""b"), 3, Japanese), 0);
        ok_a(Buffer, "a\x82\xa0");
        ok_int(pfn(Buffer, 3, U("a\x82\xa0""b"), 3, Japanese), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 3, U("a"), 1, Japanese), EINVAL));
    BOTH(_mbsnbcat_s, "_mbsnbcat_s", "_o__mbsnbcat_s",
        unsigned char Buffer[12] = "x";
        ok_int(pfn(Buffer, 5, U("a\x82\xa0""b"), 3), 0);
        ok_a(Buffer, "xa\x82\xa0");
        ok_int(pfn(Buffer, 5, U("yz"), 1), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 3, U("a"), 1), EINVAL));
    BOTH(_mbsnbcat_s_l, "_mbsnbcat_s_l", "_o__mbsnbcat_s_l",
        unsigned char Buffer[12] = "x";
        ok_int(pfn(Buffer, 5, U("a\x82\xa0""b"), 3, Japanese), 0);
        ok_a(Buffer, "xa\x82\xa0");
        ok_int(pfn(Buffer, 5, U("yz"), 1, Japanese), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 3, U("a"), 1, Japanese), EINVAL));
    BOTH(_mbsnbset_s, "_mbsnbset_s", "_o__mbsnbset_s",
        unsigned char Buffer[12] = "abcd";
        ok_int(pfn(Buffer, 5, 0x82a0, 2), 0);
        ok_a(Buffer, "\x82\xa0""cd");
        ok_int(pfn(Buffer, 4, 'x', 4), EINVAL);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 4, 'x', 1), EINVAL));
    BOTH(_mbsnbset_s_l, "_mbsnbset_s_l", "_o__mbsnbset_s_l",
        unsigned char Buffer[12] = "abcd";
        ok_int(pfn(Buffer, 5, 0x82a0, 2, Japanese), 0);
        ok_a(Buffer, "\x82\xa0""cd");
        ok_int(pfn(Buffer, 4, 'x', 4, Japanese), EINVAL);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 4, 'x', 1, Japanese), EINVAL));
    BOTH(_mbsset_s, "_mbsset_s", "_o__mbsset_s",
        unsigned char Buffer[12] = "abcd";
        ok_int(pfn(Buffer, 5, 0x82a0), 0);
        ok_a(Buffer, "\x82\xa0\x82\xa0");
        ok_int(pfn(Buffer, 4, 'x'), EINVAL);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 4, 'x'), EINVAL));
    BOTH(_mbsset_s_l, "_mbsset_s_l", "_o__mbsset_s_l",
        unsigned char Buffer[12] = "abcd";
        ok_int(pfn(Buffer, 5, 0x82a0, Japanese), 0);
        ok_a(Buffer, "\x82\xa0\x82\xa0");
        ok_int(pfn(Buffer, 4, 'x', Japanese), EINVAL);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 4, 'x', Japanese), EINVAL));
    BOTH(_mbstok, "_mbstok", "_o__mbstok",
        unsigned char Buffer[12] = ",a\x83\x41""AB";
        ok_a(pfn(Buffer, U(",A")), "a\x83\x41");
        ok_a(pfn(NULL, U(",A")), "B");
        ok_ptr_eq(pfn(NULL, U(",A")), NULL));
    BOTH(_mbstok_l, "_mbstok_l", "_o__mbstok_l",
        unsigned char Buffer[12] = ",a\x83\x41""AB";
        ok_a(pfn(Buffer, U(",A"), Japanese), "a\x83\x41");
        ok_a(pfn(NULL, U(",A"), Japanese), "B");
        ok_ptr_eq(pfn(NULL, U(",A"), Japanese), NULL));
    BOTH(_mbstok_s, "_mbstok_s", "_o__mbstok_s",
        unsigned char Buffer[12] = ",a\x83\x41""AB";
        unsigned char *Next = NULL;
        ok_a(pfn(Buffer, U(",A"), &Next), "a\x83\x41");
        ok_a(pfn(NULL, U(",A"), &Next), "B");
        ok_ptr_eq(pfn(NULL, U(",A"), &Next), NULL);
        errno = 0;
        ok_ptr_eq(pfn(Buffer, NULL, &Next), NULL);
        ok_int(errno, EINVAL));
    BOTH(_mbstok_s_l, "_mbstok_s_l", "_o__mbstok_s_l",
        unsigned char Buffer[12] = ",a\x83\x41""AB";
        unsigned char *Next = NULL;
        ok_a(pfn(Buffer, U(",A"), &Next, Japanese), "a\x83\x41");
        ok_a(pfn(NULL, U(",A"), &Next, Japanese), "B");
        ok_ptr_eq(pfn(NULL, U(",A"), &Next, Japanese), NULL);
        errno = 0;
        ok_ptr_eq(pfn(Buffer, NULL, &Next, Japanese), NULL);
        ok_int(errno, EINVAL));
}

START_TEST(o_mbsedit)
{
    _invalid_parameter_handler Previous = _set_invalid_parameter_handler(IgnoreInvalidParameter);
    int CodePage = _getmbcp();

    Japanese = _create_locale(LC_ALL, "Japanese_Japan.932");
    ok(Japanese != NULL, "Cannot create the locale\n");
    ok(_setmbcp(932) == 0, "Cannot select code page 932\n");
    if (Japanese)
    {
        TestEdit();
        TestSecure();
        _free_locale(Japanese);
    }
    _setmbcp(CodePage);
    _set_invalid_parameter_handler(Previous);
}
