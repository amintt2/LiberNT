/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the multibyte string functions of ucrtbase and their _o_ exports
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

static void TestQueries(void)
{
    BOTH(_mbclen, "_mbclen", "_o__mbclen",
        ok_int(pfn(U("\x82\xa0")), 2);
        ok_int(pfn(U("ab")), 1));
    BOTH(_mbclen_l, "_mbclen_l", "_o__mbclen_l",
        ok_int(pfn(U("\x82\xa0"), Japanese), 2);
        ok_int(pfn(U("ab"), Japanese), 1));
    BOTH(_mbslen, "_mbslen", "_o__mbslen",
        ok_int(pfn(U("a\x82\xa0""b")), 3);
        ok_int(pfn(U("")), 0));
    BOTH(_mbslen_l, "_mbslen_l", "_o__mbslen_l",
        ok_int(pfn(U("a\x82\xa0""b"), Japanese), 3);
        ok_int(pfn(U(""), Japanese), 0));
    BOTH(_mbsnlen, "_mbsnlen", "_o__mbsnlen",
        ok_int(pfn(U("a\x82\xa0""b"), 9), 3);
        ok_int(pfn(U("a\x82\xa0""b"), 3), 3));
    BOTH(_mbsnlen_l, "_mbsnlen_l", "_o__mbsnlen_l",
        ok_int(pfn(U("a\x82\xa0""b"), 9, Japanese), 3);
        ok_int(pfn(U("a\x82\xa0""b"), 3, Japanese), 3));
    BOTH(_mbsbtype, "_mbsbtype", "_o__mbsbtype",
        ok_int(pfn(U("a\x82\xa0""b"), 0), _MBC_SINGLE);
        ok_int(pfn(U("a\x82\xa0""b"), 1), _MBC_LEAD);
        ok_int(pfn(U("a\x82\xa0""b"), 2), _MBC_TRAIL);
        ok_int(pfn(U("a\x82\xa0""b"), 3), _MBC_SINGLE));
    BOTH(_mbsbtype_l, "_mbsbtype_l", "_o__mbsbtype_l",
        ok_int(pfn(U("a\x82\xa0""b"), 0, Japanese), _MBC_SINGLE);
        ok_int(pfn(U("a\x82\xa0""b"), 1, Japanese), _MBC_LEAD);
        ok_int(pfn(U("a\x82\xa0""b"), 2, Japanese), _MBC_TRAIL);
        ok_int(pfn(U("a\x82\xa0""b"), 3, Japanese), _MBC_SINGLE));
    BOTH(_mbsnbcnt, "_mbsnbcnt", "_o__mbsnbcnt",
        ok_int(pfn(U("a\x82\xa0""b"), 2), 3);
        ok_int(pfn(U("a\x82\xa0""b"), 9), 4);
        ok_int(pfn(U("a\x82\xa0""b"), 0), 0));
    BOTH(_mbsnbcnt_l, "_mbsnbcnt_l", "_o__mbsnbcnt_l",
        ok_int(pfn(U("a\x82\xa0""b"), 2, Japanese), 3);
        ok_int(pfn(U("a\x82\xa0""b"), 9, Japanese), 4);
        ok_int(pfn(U("a\x82\xa0""b"), 0, Japanese), 0));
    BOTH(_mbsnccnt, "_mbsnccnt", "_o__mbsnccnt",
        ok_int(pfn(U("a\x82\xa0""b"), 3), 2);
        ok_int(pfn(U("a\x82\xa0""b"), 9), 3);
        ok_int(pfn(U("a\x82\xa0""b"), 0), 0));
    BOTH(_mbsnccnt_l, "_mbsnccnt_l", "_o__mbsnccnt_l",
        ok_int(pfn(U("a\x82\xa0""b"), 3, Japanese), 2);
        ok_int(pfn(U("a\x82\xa0""b"), 9, Japanese), 3);
        ok_int(pfn(U("a\x82\xa0""b"), 0, Japanese), 0));
    BOTH(_mbsinc, "_mbsinc", "_o__mbsinc",
        const unsigned char *s = U("a\x82\xa0""b");
        ok_ptr_eq(pfn(s), s + 1);
        ok_ptr_eq(pfn(s + 1), s + 3));
    BOTH(_mbsinc_l, "_mbsinc_l", "_o__mbsinc_l",
        const unsigned char *s = U("a\x82\xa0""b");
        ok_ptr_eq(pfn(s, Japanese), s + 1);
        ok_ptr_eq(pfn(s + 1, Japanese), s + 3));
    BOTH(_mbsdec, "_mbsdec", "_o__mbsdec",
        const unsigned char *s = U("a\x82\xa0""b");
        ok_ptr_eq(pfn(s, s + 3), s + 1);
        ok_ptr_eq(pfn(s, s + 1), s);
        ok_ptr_eq(pfn(s, s), NULL));
    BOTH(_mbsdec_l, "_mbsdec_l", "_o__mbsdec_l",
        const unsigned char *s = U("a\x82\xa0""b");
        ok_ptr_eq(pfn(s, s + 3, Japanese), s + 1);
        ok_ptr_eq(pfn(s, s + 1, Japanese), s);
        ok_ptr_eq(pfn(s, s, Japanese), NULL));
    BOTH(_mbsninc, "_mbsninc", "_o__mbsninc",
        const unsigned char *s = U("a\x82\xa0""b");
        ok_ptr_eq(pfn(s, 2), s + 3);
        ok_ptr_eq(pfn(s, 0), s);
        ok_ptr_eq(pfn(NULL, 1), NULL));
    BOTH(_mbsninc_l, "_mbsninc_l", "_o__mbsninc_l",
        const unsigned char *s = U("a\x82\xa0""b");
        ok_ptr_eq(pfn(s, 2, Japanese), s + 3);
        ok_ptr_eq(pfn(s, 0, Japanese), s);
        ok_ptr_eq(pfn(NULL, 1, Japanese), NULL));
    BOTH(_mbsnextc, "_mbsnextc", "_o__mbsnextc",
        const unsigned char *s = U("a\x82\xa0""b");
        ok_int(pfn(s), 'a');
        ok_int(pfn(s + 1), 0x82a0);
        ok_int(pfn(s + 4), 0));
    BOTH(_mbsnextc_l, "_mbsnextc_l", "_o__mbsnextc_l",
        const unsigned char *s = U("a\x82\xa0""b");
        ok_int(pfn(s, Japanese), 'a');
        ok_int(pfn(s + 1, Japanese), 0x82a0);
        ok_int(pfn(s + 4, Japanese), 0));
    BOTH(_ismbslead, "_ismbslead", "_o__ismbslead",
        const unsigned char *s = U("a\x82\xa0""b");
        ok_int(pfn(s, s), 0);
        ok_int(pfn(s, s + 1), -1);
        ok_int(pfn(s, s + 2), 0));
    BOTH(_ismbslead_l, "_ismbslead_l", "_o__ismbslead_l",
        const unsigned char *s = U("a\x82\xa0""b");
        ok_int(pfn(s, s, Japanese), 0);
        ok_int(pfn(s, s + 1, Japanese), -1);
        ok_int(pfn(s, s + 2, Japanese), 0));
    BOTH(_ismbstrail, "_ismbstrail", "_o__ismbstrail",
        const unsigned char *s = U("a\x82\xa0""b");
        ok_int(pfn(s, s), 0);
        ok_int(pfn(s, s + 1), 0);
        ok_int(pfn(s, s + 2), -1));
    BOTH(_ismbstrail_l, "_ismbstrail_l", "_o__ismbstrail_l",
        const unsigned char *s = U("a\x82\xa0""b");
        ok_int(pfn(s, s, Japanese), 0);
        ok_int(pfn(s, s + 1, Japanese), 0);
        ok_int(pfn(s, s + 2, Japanese), -1));
    BOTH(_mbschr, "_mbschr", "_o__mbschr",
        const unsigned char *s = U("\x83\x41""A\x83\x41");
        ok_ptr_eq(pfn(s, 'A'), s + 2);
        ok_ptr_eq(pfn(s, 0x8341), s);
        ok_ptr_eq(pfn(s, 0x82a0), NULL);
        ok_ptr_eq(pfn(s, 0), s + 5));
    BOTH(_mbschr_l, "_mbschr_l", "_o__mbschr_l",
        const unsigned char *s = U("\x83\x41""A\x83\x41");
        ok_ptr_eq(pfn(s, 'A', Japanese), s + 2);
        ok_ptr_eq(pfn(s, 0x8341, Japanese), s);
        ok_ptr_eq(pfn(s, 0x82a0, Japanese), NULL);
        ok_ptr_eq(pfn(s, 0, Japanese), s + 5));
    BOTH(_mbsrchr, "_mbsrchr", "_o__mbsrchr",
        const unsigned char *s = U("\x83\x41""A\x83\x41");
        ok_ptr_eq(pfn(s, 'A'), s + 2);
        ok_ptr_eq(pfn(s, 0x8341), s + 3);
        ok_ptr_eq(pfn(s, 0x82a0), NULL));
    BOTH(_mbsrchr_l, "_mbsrchr_l", "_o__mbsrchr_l",
        const unsigned char *s = U("\x83\x41""A\x83\x41");
        ok_ptr_eq(pfn(s, 'A', Japanese), s + 2);
        ok_ptr_eq(pfn(s, 0x8341, Japanese), s + 3);
        ok_ptr_eq(pfn(s, 0x82a0, Japanese), NULL));
    BOTH(_mbsstr, "_mbsstr", "_o__mbsstr",
        const unsigned char *s = U("\x83\x41""A\x83\x41");
        ok_ptr_eq(pfn(s, U("A")), s + 2);
        ok_ptr_eq(pfn(s, U("A\x83\x41")), s + 2);
        ok_ptr_eq(pfn(s, U("\x82\xa0")), NULL);
        ok_ptr_eq(pfn(s, U("")), s));
    BOTH(_mbsstr_l, "_mbsstr_l", "_o__mbsstr_l",
        const unsigned char *s = U("\x83\x41""A\x83\x41");
        ok_ptr_eq(pfn(s, U("A"), Japanese), s + 2);
        ok_ptr_eq(pfn(s, U("A\x83\x41"), Japanese), s + 2);
        ok_ptr_eq(pfn(s, U("\x82\xa0"), Japanese), NULL);
        ok_ptr_eq(pfn(s, U(""), Japanese), s));
    BOTH(_mbspbrk, "_mbspbrk", "_o__mbspbrk",
        const unsigned char *s = U("\x83\x41""A\x83\x41");
        ok_ptr_eq(pfn(s, U("\x82\xa0""A")), s + 2);
        ok_ptr_eq(pfn(s, U("\x82\xa0")), NULL));
    BOTH(_mbspbrk_l, "_mbspbrk_l", "_o__mbspbrk_l",
        const unsigned char *s = U("\x83\x41""A\x83\x41");
        ok_ptr_eq(pfn(s, U("\x82\xa0""A"), Japanese), s + 2);
        ok_ptr_eq(pfn(s, U("\x82\xa0"), Japanese), NULL));
    BOTH(_mbscspn, "_mbscspn", "_o__mbscspn",
        const unsigned char *s = U("\x83\x41""A\x83\x41");
        ok_int(pfn(s, U("A")), 2);
        ok_int(pfn(s, U("\x83\x41")), 0);
        ok_int(pfn(s, U("\x82\xa0")), 5));
    BOTH(_mbscspn_l, "_mbscspn_l", "_o__mbscspn_l",
        const unsigned char *s = U("\x83\x41""A\x83\x41");
        ok_int(pfn(s, U("A"), Japanese), 2);
        ok_int(pfn(s, U("\x83\x41"), Japanese), 0);
        ok_int(pfn(s, U("\x82\xa0"), Japanese), 5));
    BOTH(_mbsspn, "_mbsspn", "_o__mbsspn",
        const unsigned char *s = U("\x83\x41""A\x83\x41");
        ok_int(pfn(s, U("\x83\x41")), 2);
        ok_int(pfn(s, U("A\x83\x41")), 5);
        ok_int(pfn(s, U("A")), 0));
    BOTH(_mbsspn_l, "_mbsspn_l", "_o__mbsspn_l",
        const unsigned char *s = U("\x83\x41""A\x83\x41");
        ok_int(pfn(s, U("\x83\x41"), Japanese), 2);
        ok_int(pfn(s, U("A\x83\x41"), Japanese), 5);
        ok_int(pfn(s, U("A"), Japanese), 0));
    BOTH(_mbsspnp, "_mbsspnp", "_o__mbsspnp",
        const unsigned char *s = U("\x83\x41""A\x83\x41");
        ok_ptr_eq(pfn(s, U("\x83\x41")), s + 2);
        ok_ptr_eq(pfn(s, U("A\x83\x41")), NULL);
        ok_ptr_eq(pfn(s, U("A")), s));
    BOTH(_mbsspnp_l, "_mbsspnp_l", "_o__mbsspnp_l",
        const unsigned char *s = U("\x83\x41""A\x83\x41");
        ok_ptr_eq(pfn(s, U("\x83\x41"), Japanese), s + 2);
        ok_ptr_eq(pfn(s, U("A\x83\x41"), Japanese), NULL);
        ok_ptr_eq(pfn(s, U("A"), Japanese), s));
    BOTH(_mbscmp, "_mbscmp", "_o__mbscmp",
        ok_int(pfn(U("abc"), U("abc")), 0);
        ok(pfn(U("abc"), U("abd")) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc")) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC")) != 0, "%s: wrong treatment of the case\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a")), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbscmp_l, "_mbscmp_l", "_o__mbscmp_l",
        ok_int(pfn(U("abc"), U("abc"), Japanese), 0);
        ok(pfn(U("abc"), U("abd"), Japanese) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc"), Japanese) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC"), Japanese) != 0, "%s: wrong treatment of the case\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a"), Japanese), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbsicmp, "_mbsicmp", "_o__mbsicmp",
        ok_int(pfn(U("abc"), U("abc")), 0);
        ok(pfn(U("abc"), U("abd")) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc")) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC")) == 0, "%s: wrong treatment of the case\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a")), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbsicmp_l, "_mbsicmp_l", "_o__mbsicmp_l",
        ok_int(pfn(U("abc"), U("abc"), Japanese), 0);
        ok(pfn(U("abc"), U("abd"), Japanese) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc"), Japanese) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC"), Japanese) == 0, "%s: wrong treatment of the case\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a"), Japanese), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbsncmp, "_mbsncmp", "_o__mbsncmp",
        ok_int(pfn(U("abc"), U("abc"), 3), 0);
        ok(pfn(U("abc"), U("abd"), 3) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc"), 3) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC"), 3) != 0, "%s: wrong treatment of the case\n", Name);
        ok_int(pfn(U("abcX"), U("abcY"), 3), 0);
        ok_int(pfn(U("a"), U("b"), 0), 0);
        ok_int(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 2), 0);
        ok(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 3) < 0, "%s: counts bytes\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a"), 3), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbsncmp_l, "_mbsncmp_l", "_o__mbsncmp_l",
        ok_int(pfn(U("abc"), U("abc"), 3, Japanese), 0);
        ok(pfn(U("abc"), U("abd"), 3, Japanese) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc"), 3, Japanese) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC"), 3, Japanese) != 0, "%s: wrong treatment of the case\n", Name);
        ok_int(pfn(U("abcX"), U("abcY"), 3, Japanese), 0);
        ok_int(pfn(U("a"), U("b"), 0, Japanese), 0);
        ok_int(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 2, Japanese), 0);
        ok(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 3, Japanese) < 0, "%s: counts bytes\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a"), 3, Japanese), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbsnicmp, "_mbsnicmp", "_o__mbsnicmp",
        ok_int(pfn(U("abc"), U("abc"), 3), 0);
        ok(pfn(U("abc"), U("abd"), 3) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc"), 3) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC"), 3) == 0, "%s: wrong treatment of the case\n", Name);
        ok_int(pfn(U("abcX"), U("abcY"), 3), 0);
        ok_int(pfn(U("a"), U("b"), 0), 0);
        ok_int(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 2), 0);
        ok(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 3) < 0, "%s: counts bytes\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a"), 3), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbsnicmp_l, "_mbsnicmp_l", "_o__mbsnicmp_l",
        ok_int(pfn(U("abc"), U("abc"), 3, Japanese), 0);
        ok(pfn(U("abc"), U("abd"), 3, Japanese) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc"), 3, Japanese) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC"), 3, Japanese) == 0, "%s: wrong treatment of the case\n", Name);
        ok_int(pfn(U("abcX"), U("abcY"), 3, Japanese), 0);
        ok_int(pfn(U("a"), U("b"), 0, Japanese), 0);
        ok_int(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 2, Japanese), 0);
        ok(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 3, Japanese) < 0, "%s: counts bytes\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a"), 3, Japanese), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbsnbcmp, "_mbsnbcmp", "_o__mbsnbcmp",
        ok_int(pfn(U("abc"), U("abc"), 3), 0);
        ok(pfn(U("abc"), U("abd"), 3) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc"), 3) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC"), 3) != 0, "%s: wrong treatment of the case\n", Name);
        ok_int(pfn(U("abcX"), U("abcY"), 3), 0);
        ok_int(pfn(U("a"), U("b"), 0), 0);
        ok_int(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 3), 0);
        ok(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 4) < 0, "%s: counts characters\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a"), 3), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbsnbcmp_l, "_mbsnbcmp_l", "_o__mbsnbcmp_l",
        ok_int(pfn(U("abc"), U("abc"), 3, Japanese), 0);
        ok(pfn(U("abc"), U("abd"), 3, Japanese) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc"), 3, Japanese) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC"), 3, Japanese) != 0, "%s: wrong treatment of the case\n", Name);
        ok_int(pfn(U("abcX"), U("abcY"), 3, Japanese), 0);
        ok_int(pfn(U("a"), U("b"), 0, Japanese), 0);
        ok_int(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 3, Japanese), 0);
        ok(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 4, Japanese) < 0, "%s: counts characters\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a"), 3, Japanese), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbsnbicmp, "_mbsnbicmp", "_o__mbsnbicmp",
        ok_int(pfn(U("abc"), U("abc"), 3), 0);
        ok(pfn(U("abc"), U("abd"), 3) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc"), 3) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC"), 3) == 0, "%s: wrong treatment of the case\n", Name);
        ok_int(pfn(U("abcX"), U("abcY"), 3), 0);
        ok_int(pfn(U("a"), U("b"), 0), 0);
        ok_int(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 3), 0);
        ok(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 4) < 0, "%s: counts characters\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a"), 3), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbsnbicmp_l, "_mbsnbicmp_l", "_o__mbsnbicmp_l",
        ok_int(pfn(U("abc"), U("abc"), 3, Japanese), 0);
        ok(pfn(U("abc"), U("abd"), 3, Japanese) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc"), 3, Japanese) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC"), 3, Japanese) == 0, "%s: wrong treatment of the case\n", Name);
        ok_int(pfn(U("abcX"), U("abcY"), 3, Japanese), 0);
        ok_int(pfn(U("a"), U("b"), 0, Japanese), 0);
        ok_int(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 3, Japanese), 0);
        ok(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 4, Japanese) < 0, "%s: counts characters\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a"), 3, Japanese), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbscoll, "_mbscoll", "_o__mbscoll",
        ok_int(pfn(U("abc"), U("abc")), 0);
        ok(pfn(U("abc"), U("abd")) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc")) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC")) != 0, "%s: wrong treatment of the case\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a")), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbscoll_l, "_mbscoll_l", "_o__mbscoll_l",
        ok_int(pfn(U("abc"), U("abc"), Japanese), 0);
        ok(pfn(U("abc"), U("abd"), Japanese) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc"), Japanese) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC"), Japanese) != 0, "%s: wrong treatment of the case\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a"), Japanese), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbsicoll, "_mbsicoll", "_o__mbsicoll",
        ok_int(pfn(U("abc"), U("abc")), 0);
        ok(pfn(U("abc"), U("abd")) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc")) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC")) == 0, "%s: wrong treatment of the case\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a")), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbsicoll_l, "_mbsicoll_l", "_o__mbsicoll_l",
        ok_int(pfn(U("abc"), U("abc"), Japanese), 0);
        ok(pfn(U("abc"), U("abd"), Japanese) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc"), Japanese) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC"), Japanese) == 0, "%s: wrong treatment of the case\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a"), Japanese), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbsncoll, "_mbsncoll", "_o__mbsncoll",
        ok_int(pfn(U("abc"), U("abc"), 3), 0);
        ok(pfn(U("abc"), U("abd"), 3) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc"), 3) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC"), 3) != 0, "%s: wrong treatment of the case\n", Name);
        ok_int(pfn(U("abcX"), U("abcY"), 3), 0);
        ok_int(pfn(U("a"), U("b"), 0), 0);
        ok_int(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 2), 0);
        ok(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 3) < 0, "%s: counts bytes\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a"), 3), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbsncoll_l, "_mbsncoll_l", "_o__mbsncoll_l",
        ok_int(pfn(U("abc"), U("abc"), 3, Japanese), 0);
        ok(pfn(U("abc"), U("abd"), 3, Japanese) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc"), 3, Japanese) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC"), 3, Japanese) != 0, "%s: wrong treatment of the case\n", Name);
        ok_int(pfn(U("abcX"), U("abcY"), 3, Japanese), 0);
        ok_int(pfn(U("a"), U("b"), 0, Japanese), 0);
        ok_int(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 2, Japanese), 0);
        ok(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 3, Japanese) < 0, "%s: counts bytes\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a"), 3, Japanese), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbsnicoll, "_mbsnicoll", "_o__mbsnicoll",
        ok_int(pfn(U("abc"), U("abc"), 3), 0);
        ok(pfn(U("abc"), U("abd"), 3) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc"), 3) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC"), 3) == 0, "%s: wrong treatment of the case\n", Name);
        ok_int(pfn(U("abcX"), U("abcY"), 3), 0);
        ok_int(pfn(U("a"), U("b"), 0), 0);
        ok_int(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 2), 0);
        ok(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 3) < 0, "%s: counts bytes\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a"), 3), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbsnicoll_l, "_mbsnicoll_l", "_o__mbsnicoll_l",
        ok_int(pfn(U("abc"), U("abc"), 3, Japanese), 0);
        ok(pfn(U("abc"), U("abd"), 3, Japanese) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc"), 3, Japanese) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC"), 3, Japanese) == 0, "%s: wrong treatment of the case\n", Name);
        ok_int(pfn(U("abcX"), U("abcY"), 3, Japanese), 0);
        ok_int(pfn(U("a"), U("b"), 0, Japanese), 0);
        ok_int(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 2, Japanese), 0);
        ok(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 3, Japanese) < 0, "%s: counts bytes\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a"), 3, Japanese), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbsnbcoll, "_mbsnbcoll", "_o__mbsnbcoll",
        ok_int(pfn(U("abc"), U("abc"), 3), 0);
        ok(pfn(U("abc"), U("abd"), 3) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc"), 3) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC"), 3) != 0, "%s: wrong treatment of the case\n", Name);
        ok_int(pfn(U("abcX"), U("abcY"), 3), 0);
        ok_int(pfn(U("a"), U("b"), 0), 0);
        ok_int(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 3), 0);
        ok(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 4) < 0, "%s: counts characters\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a"), 3), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbsnbcoll_l, "_mbsnbcoll_l", "_o__mbsnbcoll_l",
        ok_int(pfn(U("abc"), U("abc"), 3, Japanese), 0);
        ok(pfn(U("abc"), U("abd"), 3, Japanese) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc"), 3, Japanese) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC"), 3, Japanese) != 0, "%s: wrong treatment of the case\n", Name);
        ok_int(pfn(U("abcX"), U("abcY"), 3, Japanese), 0);
        ok_int(pfn(U("a"), U("b"), 0, Japanese), 0);
        ok_int(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 3, Japanese), 0);
        ok(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 4, Japanese) < 0, "%s: counts characters\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a"), 3, Japanese), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbsnbicoll, "_mbsnbicoll", "_o__mbsnbicoll",
        ok_int(pfn(U("abc"), U("abc"), 3), 0);
        ok(pfn(U("abc"), U("abd"), 3) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc"), 3) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC"), 3) == 0, "%s: wrong treatment of the case\n", Name);
        ok_int(pfn(U("abcX"), U("abcY"), 3), 0);
        ok_int(pfn(U("a"), U("b"), 0), 0);
        ok_int(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 3), 0);
        ok(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 4) < 0, "%s: counts characters\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a"), 3), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    BOTH(_mbsnbicoll_l, "_mbsnbicoll_l", "_o__mbsnbicoll_l",
        ok_int(pfn(U("abc"), U("abc"), 3, Japanese), 0);
        ok(pfn(U("abc"), U("abd"), 3, Japanese) < 0, "%s: abc is not below abd\n", Name);
        ok(pfn(U("abd"), U("abc"), 3, Japanese) > 0, "%s: abd is not above abc\n", Name);
        ok(pfn(U("aBc"), U("AbC"), 3, Japanese) == 0, "%s: wrong treatment of the case\n", Name);
        ok_int(pfn(U("abcX"), U("abcY"), 3, Japanese), 0);
        ok_int(pfn(U("a"), U("b"), 0, Japanese), 0);
        ok_int(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 3, Japanese), 0);
        ok(pfn(U("a\x82\xa0X"), U("a\x82\xa0Y"), 4, Japanese) < 0, "%s: counts characters\n", Name);
        errno = 0;
        ok_int(pfn(NULL, U("a"), 3, Japanese), _NLSCMPERROR);
        ok_int(errno, EINVAL));
    {
        const char *Name = "_mbsdup";
        unsigned char *(__cdecl *pfn)(const unsigned char *) = (unsigned char *(__cdecl *)(const unsigned char *))GetCrtExport(Name);
        if (pfn)
        {
            unsigned char *Copy = pfn(U("a\x82\xa0"));
            ok_a(Copy, "a\x82\xa0");
            free(Copy);
            ok_ptr_eq(pfn(NULL), NULL);
        }
    }
}

START_TEST(o_mbstring)
{
    _invalid_parameter_handler Previous = _set_invalid_parameter_handler(IgnoreInvalidParameter);
    int CodePage = _getmbcp();

    Japanese = _create_locale(LC_ALL, "Japanese_Japan.932");
    ok(Japanese != NULL, "Cannot create the locale\n");
    ok(_setmbcp(932) == 0, "Cannot select code page 932\n");
    if (Japanese)
    {
        TestQueries();
        _free_locale(Japanese);
    }
    _setmbcp(CodePage);
    _set_invalid_parameter_handler(Previous);
}
