/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the multibyte character functions of ucrtbase and their _o_ exports
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "o_exports.h"
#include <locale.h>
#include <mbctype.h>
#include <mbstring.h>

/* No public source describes these functions, so their expectations are not verified: __p__mbcasemap, __p__mbctype. */

/* Code page 932: 82a0 is hiragana A, 8341 katakana A, 8260 and 8281 fullwidth A and a, b1 halfwidth katakana A */
#undef U
#define U(String) ((const unsigned char *)(String))

static _locale_t Japanese;

static void TestCharacters(void)
{
    BOTH(_ismbbkana, "_ismbbkana", "_o__ismbbkana",
        ok(pfn(0xb1) != 0, "%s(0xb1) is 0\n", Name);
        ok(pfn(0xa1) != 0, "%s(0xa1) is 0\n", Name);
        ok(pfn('a') == 0, "%s('a') is not 0\n", Name);
        ok(pfn(0x82) == 0, "%s(0x82) is not 0\n", Name));
    BOTH(_ismbbkana_l, "_ismbbkana_l", "_o__ismbbkana_l",
        ok(pfn(0xb1, Japanese) != 0, "%s(0xb1) is 0\n", Name);
        ok(pfn(0xa1, Japanese) != 0, "%s(0xa1) is 0\n", Name);
        ok(pfn('a', Japanese) == 0, "%s('a') is not 0\n", Name);
        ok(pfn(0x82, Japanese) == 0, "%s(0x82) is not 0\n", Name));
    BOTH(_ismbblead, "_ismbblead", "_o__ismbblead",
        ok(pfn(0x81) != 0, "%s(0x81) is 0\n", Name);
        ok(pfn(0x9f) != 0, "%s(0x9f) is 0\n", Name);
        ok(pfn(0xe0) != 0, "%s(0xe0) is 0\n", Name);
        ok(pfn(0xfc) != 0, "%s(0xfc) is 0\n", Name);
        ok(pfn('a') == 0, "%s('a') is not 0\n", Name);
        ok(pfn(0xb1) == 0, "%s(0xb1) is not 0\n", Name);
        ok(pfn(0x80) == 0, "%s(0x80) is not 0\n", Name));
    BOTH(_ismbblead_l, "_ismbblead_l", "_o__ismbblead_l",
        ok(pfn(0x81, Japanese) != 0, "%s(0x81) is 0\n", Name);
        ok(pfn(0x9f, Japanese) != 0, "%s(0x9f) is 0\n", Name);
        ok(pfn(0xe0, Japanese) != 0, "%s(0xe0) is 0\n", Name);
        ok(pfn(0xfc, Japanese) != 0, "%s(0xfc) is 0\n", Name);
        ok(pfn('a', Japanese) == 0, "%s('a') is not 0\n", Name);
        ok(pfn(0xb1, Japanese) == 0, "%s(0xb1) is not 0\n", Name);
        ok(pfn(0x80, Japanese) == 0, "%s(0x80) is not 0\n", Name));
    BOTH(_ismbbtrail, "_ismbbtrail", "_o__ismbbtrail",
        ok(pfn(0x40) != 0, "%s(0x40) is 0\n", Name);
        ok(pfn(0x7e) != 0, "%s(0x7e) is 0\n", Name);
        ok(pfn(0x80) != 0, "%s(0x80) is 0\n", Name);
        ok(pfn(0xfc) != 0, "%s(0xfc) is 0\n", Name);
        ok(pfn(0x20) == 0, "%s(0x20) is not 0\n", Name);
        ok(pfn(0x7f) == 0, "%s(0x7f) is not 0\n", Name);
        ok(pfn(0xfd) == 0, "%s(0xfd) is not 0\n", Name));
    BOTH(_ismbbtrail_l, "_ismbbtrail_l", "_o__ismbbtrail_l",
        ok(pfn(0x40, Japanese) != 0, "%s(0x40) is 0\n", Name);
        ok(pfn(0x7e, Japanese) != 0, "%s(0x7e) is 0\n", Name);
        ok(pfn(0x80, Japanese) != 0, "%s(0x80) is 0\n", Name);
        ok(pfn(0xfc, Japanese) != 0, "%s(0xfc) is 0\n", Name);
        ok(pfn(0x20, Japanese) == 0, "%s(0x20) is not 0\n", Name);
        ok(pfn(0x7f, Japanese) == 0, "%s(0x7f) is not 0\n", Name);
        ok(pfn(0xfd, Japanese) == 0, "%s(0xfd) is not 0\n", Name));
    BOTH(_ismbbkalnum, "_ismbbkalnum", "_o__ismbbkalnum",
        ok(pfn(0xb1) != 0, "%s(0xb1) is 0\n", Name);
        ok(pfn('a') == 0, "%s('a') is not 0\n", Name);
        ok(pfn(0xa1) == 0, "%s(0xa1) is not 0\n", Name));
    BOTH(_ismbbkalnum_l, "_ismbbkalnum_l", "_o__ismbbkalnum_l",
        ok(pfn(0xb1, Japanese) != 0, "%s(0xb1) is 0\n", Name);
        ok(pfn('a', Japanese) == 0, "%s('a') is not 0\n", Name);
        ok(pfn(0xa1, Japanese) == 0, "%s(0xa1) is not 0\n", Name));
    BOTH(_ismbbkpunct, "_ismbbkpunct", "_o__ismbbkpunct",
        ok(pfn(0xa1) != 0, "%s(0xa1) is 0\n", Name);
        ok(pfn(0xa5) != 0, "%s(0xa5) is 0\n", Name);
        ok(pfn('!') == 0, "%s('!') is not 0\n", Name);
        ok(pfn(0xb1) == 0, "%s(0xb1) is not 0\n", Name));
    BOTH(_ismbbkpunct_l, "_ismbbkpunct_l", "_o__ismbbkpunct_l",
        ok(pfn(0xa1, Japanese) != 0, "%s(0xa1) is 0\n", Name);
        ok(pfn(0xa5, Japanese) != 0, "%s(0xa5) is 0\n", Name);
        ok(pfn('!', Japanese) == 0, "%s('!') is not 0\n", Name);
        ok(pfn(0xb1, Japanese) == 0, "%s(0xb1) is not 0\n", Name));
    BOTH(_ismbbkprint, "_ismbbkprint", "_o__ismbbkprint",
        ok(pfn(0xa1) != 0, "%s(0xa1) is 0\n", Name);
        ok(pfn(0xb1) != 0, "%s(0xb1) is 0\n", Name);
        ok(pfn('a') == 0, "%s('a') is not 0\n", Name);
        ok(pfn(0x82) == 0, "%s(0x82) is not 0\n", Name));
    BOTH(_ismbbkprint_l, "_ismbbkprint_l", "_o__ismbbkprint_l",
        ok(pfn(0xa1, Japanese) != 0, "%s(0xa1) is 0\n", Name);
        ok(pfn(0xb1, Japanese) != 0, "%s(0xb1) is 0\n", Name);
        ok(pfn('a', Japanese) == 0, "%s('a') is not 0\n", Name);
        ok(pfn(0x82, Japanese) == 0, "%s(0x82) is not 0\n", Name));
    BOTH(_ismbbalnum, "_ismbbalnum", "_o__ismbbalnum",
        ok(pfn('a') != 0, "%s('a') is 0\n", Name);
        ok(pfn('7') != 0, "%s('7') is 0\n", Name);
        ok(pfn(0xb1) != 0, "%s(0xb1) is 0\n", Name);
        ok(pfn('!') == 0, "%s('!') is not 0\n", Name);
        ok(pfn(0xa1) == 0, "%s(0xa1) is not 0\n", Name));
    BOTH(_ismbbalnum_l, "_ismbbalnum_l", "_o__ismbbalnum_l",
        ok(pfn('a', Japanese) != 0, "%s('a') is 0\n", Name);
        ok(pfn('7', Japanese) != 0, "%s('7') is 0\n", Name);
        ok(pfn(0xb1, Japanese) != 0, "%s(0xb1) is 0\n", Name);
        ok(pfn('!', Japanese) == 0, "%s('!') is not 0\n", Name);
        ok(pfn(0xa1, Japanese) == 0, "%s(0xa1) is not 0\n", Name));
    BOTH(_ismbbalpha, "_ismbbalpha", "_o__ismbbalpha",
        ok(pfn('a') != 0, "%s('a') is 0\n", Name);
        ok(pfn(0xb1) != 0, "%s(0xb1) is 0\n", Name);
        ok(pfn('7') == 0, "%s('7') is not 0\n", Name);
        ok(pfn('!') == 0, "%s('!') is not 0\n", Name));
    BOTH(_ismbbalpha_l, "_ismbbalpha_l", "_o__ismbbalpha_l",
        ok(pfn('a', Japanese) != 0, "%s('a') is 0\n", Name);
        ok(pfn(0xb1, Japanese) != 0, "%s(0xb1) is 0\n", Name);
        ok(pfn('7', Japanese) == 0, "%s('7') is not 0\n", Name);
        ok(pfn('!', Japanese) == 0, "%s('!') is not 0\n", Name));
    BOTH(_ismbbgraph, "_ismbbgraph", "_o__ismbbgraph",
        ok(pfn('a') != 0, "%s('a') is 0\n", Name);
        ok(pfn('!') != 0, "%s('!') is 0\n", Name);
        ok(pfn(0xb1) != 0, "%s(0xb1) is 0\n", Name);
        ok(pfn(' ') == 0, "%s(' ') is not 0\n", Name);
        ok(pfn('\t') == 0, "%s('\t') is not 0\n", Name));
    BOTH(_ismbbgraph_l, "_ismbbgraph_l", "_o__ismbbgraph_l",
        ok(pfn('a', Japanese) != 0, "%s('a') is 0\n", Name);
        ok(pfn('!', Japanese) != 0, "%s('!') is 0\n", Name);
        ok(pfn(0xb1, Japanese) != 0, "%s(0xb1) is 0\n", Name);
        ok(pfn(' ', Japanese) == 0, "%s(' ') is not 0\n", Name);
        ok(pfn('\t', Japanese) == 0, "%s('\t') is not 0\n", Name));
    BOTH(_ismbbprint, "_ismbbprint", "_o__ismbbprint",
        ok(pfn('a') != 0, "%s('a') is 0\n", Name);
        ok(pfn(' ') != 0, "%s(' ') is 0\n", Name);
        ok(pfn(0xa1) != 0, "%s(0xa1) is 0\n", Name);
        ok(pfn('\t') == 0, "%s('\t') is not 0\n", Name));
    BOTH(_ismbbprint_l, "_ismbbprint_l", "_o__ismbbprint_l",
        ok(pfn('a', Japanese) != 0, "%s('a') is 0\n", Name);
        ok(pfn(' ', Japanese) != 0, "%s(' ') is 0\n", Name);
        ok(pfn(0xa1, Japanese) != 0, "%s(0xa1) is 0\n", Name);
        ok(pfn(1, Japanese) == 0, "%s(1) is not 0\n", Name));
    BOTH(_ismbbpunct, "_ismbbpunct", "_o__ismbbpunct",
        ok(pfn('!') != 0, "%s('!') is 0\n", Name);
        ok(pfn(0xa1) != 0, "%s(0xa1) is 0\n", Name);
        ok(pfn('a') == 0, "%s('a') is not 0\n", Name);
        ok(pfn(0xb1) == 0, "%s(0xb1) is not 0\n", Name));
    BOTH(_ismbbpunct_l, "_ismbbpunct_l", "_o__ismbbpunct_l",
        ok(pfn('!', Japanese) != 0, "%s('!') is 0\n", Name);
        ok(pfn(0xa1, Japanese) != 0, "%s(0xa1) is 0\n", Name);
        ok(pfn('a', Japanese) == 0, "%s('a') is not 0\n", Name);
        ok(pfn(0xb1, Japanese) == 0, "%s(0xb1) is not 0\n", Name));
    BOTH(_ismbbblank, "_ismbbblank", "_o__ismbbblank",
        ok(pfn(' ') != 0, "%s(' ') is 0\n", Name);
        ok(pfn('\t') != 0, "%s('\t') is 0\n", Name);
        ok(pfn('a') == 0, "%s('a') is not 0\n", Name);
        ok(pfn('\n') == 0, "%s('\n') is not 0\n", Name));
    BOTH(_ismbbblank_l, "_ismbbblank_l", "_o__ismbbblank_l",
        ok(pfn(' ', Japanese) != 0, "%s(' ') is 0\n", Name);
        ok(pfn('\t', Japanese) != 0, "%s('\t') is 0\n", Name);
        ok(pfn('a', Japanese) == 0, "%s('a') is not 0\n", Name);
        ok(pfn('\n', Japanese) == 0, "%s('\n') is not 0\n", Name));
    BOTH(_ismbcalnum, "_ismbcalnum", "_o__ismbcalnum",
        ok(pfn('a') != 0, "%s('a') is 0\n", Name);
        ok(pfn(0x8281) != 0, "%s(0x8281) is 0\n", Name);
        ok(pfn(0x8250) != 0, "%s(0x8250) is 0\n", Name);
        ok(pfn('!') == 0, "%s('!') is not 0\n", Name));
    BOTH(_ismbcalnum_l, "_ismbcalnum_l", "_o__ismbcalnum_l",
        ok(pfn('a', Japanese) != 0, "%s('a') is 0\n", Name);
        ok(pfn(0x8281, Japanese) != 0, "%s(0x8281) is 0\n", Name);
        ok(pfn(0x8250, Japanese) != 0, "%s(0x8250) is 0\n", Name);
        ok(pfn('!', Japanese) == 0, "%s('!') is not 0\n", Name));
    BOTH(_ismbcalpha, "_ismbcalpha", "_o__ismbcalpha",
        ok(pfn('a') != 0, "%s('a') is 0\n", Name);
        ok(pfn(0x8281) != 0, "%s(0x8281) is 0\n", Name);
        ok(pfn(0x8260) != 0, "%s(0x8260) is 0\n", Name);
        ok(pfn('7') == 0, "%s('7') is not 0\n", Name);
        ok(pfn(0x8250) == 0, "%s(0x8250) is not 0\n", Name));
    BOTH(_ismbcalpha_l, "_ismbcalpha_l", "_o__ismbcalpha_l",
        ok(pfn('a', Japanese) != 0, "%s('a') is 0\n", Name);
        ok(pfn(0x8281, Japanese) != 0, "%s(0x8281) is 0\n", Name);
        ok(pfn(0x8260, Japanese) != 0, "%s(0x8260) is 0\n", Name);
        ok(pfn('7', Japanese) == 0, "%s('7') is not 0\n", Name);
        ok(pfn(0x8250, Japanese) == 0, "%s(0x8250) is not 0\n", Name));
    BOTH(_ismbcdigit, "_ismbcdigit", "_o__ismbcdigit",
        ok(pfn('7') != 0, "%s('7') is 0\n", Name);
        ok(pfn(0x8250) != 0, "%s(0x8250) is 0\n", Name);
        ok(pfn('a') == 0, "%s('a') is not 0\n", Name);
        ok(pfn(0x8281) == 0, "%s(0x8281) is not 0\n", Name));
    BOTH(_ismbcdigit_l, "_ismbcdigit_l", "_o__ismbcdigit_l",
        ok(pfn('7', Japanese) != 0, "%s('7') is 0\n", Name);
        ok(pfn(0x8250, Japanese) != 0, "%s(0x8250) is 0\n", Name);
        ok(pfn('a', Japanese) == 0, "%s('a') is not 0\n", Name);
        ok(pfn(0x8281, Japanese) == 0, "%s(0x8281) is not 0\n", Name));
    BOTH(_ismbclower, "_ismbclower", "_o__ismbclower",
        ok(pfn('a') != 0, "%s('a') is 0\n", Name);
        ok(pfn(0x8281) != 0, "%s(0x8281) is 0\n", Name);
        ok(pfn('A') == 0, "%s('A') is not 0\n", Name);
        ok(pfn(0x8260) == 0, "%s(0x8260) is not 0\n", Name));
    BOTH(_ismbclower_l, "_ismbclower_l", "_o__ismbclower_l",
        ok(pfn('a', Japanese) != 0, "%s('a') is 0\n", Name);
        ok(pfn(0x8281, Japanese) != 0, "%s(0x8281) is 0\n", Name);
        ok(pfn('A', Japanese) == 0, "%s('A') is not 0\n", Name);
        ok(pfn(0x8260, Japanese) == 0, "%s(0x8260) is not 0\n", Name));
    BOTH(_ismbcupper, "_ismbcupper", "_o__ismbcupper",
        ok(pfn('A') != 0, "%s('A') is 0\n", Name);
        ok(pfn(0x8260) != 0, "%s(0x8260) is 0\n", Name);
        ok(pfn('a') == 0, "%s('a') is not 0\n", Name);
        ok(pfn(0x8281) == 0, "%s(0x8281) is not 0\n", Name));
    BOTH(_ismbcupper_l, "_ismbcupper_l", "_o__ismbcupper_l",
        ok(pfn('A', Japanese) != 0, "%s('A') is 0\n", Name);
        ok(pfn(0x8260, Japanese) != 0, "%s(0x8260) is 0\n", Name);
        ok(pfn('a', Japanese) == 0, "%s('a') is not 0\n", Name);
        ok(pfn(0x8281, Japanese) == 0, "%s(0x8281) is not 0\n", Name));
    BOTH(_ismbcspace, "_ismbcspace", "_o__ismbcspace",
        ok(pfn(' ') != 0, "%s(' ') is 0\n", Name);
        ok(pfn('\n') != 0, "%s('\n') is 0\n", Name);
        ok(pfn('a') == 0, "%s('a') is not 0\n", Name);
        ok(pfn(0x8281) == 0, "%s(0x8281) is not 0\n", Name));
    BOTH(_ismbcspace_l, "_ismbcspace_l", "_o__ismbcspace_l",
        ok(pfn(' ', Japanese) != 0, "%s(' ') is 0\n", Name);
        ok(pfn('\n', Japanese) != 0, "%s('\n') is 0\n", Name);
        ok(pfn('a', Japanese) == 0, "%s('a') is not 0\n", Name);
        ok(pfn(0x8281, Japanese) == 0, "%s(0x8281) is not 0\n", Name));
    BOTH(_ismbcblank, "_ismbcblank", "_o__ismbcblank",
        ok(pfn(' ') != 0, "%s(' ') is 0\n", Name);
        ok(pfn('\t') != 0, "%s('\t') is 0\n", Name);
        ok(pfn('a') == 0, "%s('a') is not 0\n", Name);
        ok(pfn('\n') == 0, "%s('\n') is not 0\n", Name));
    BOTH(_ismbcblank_l, "_ismbcblank_l", "_o__ismbcblank_l",
        ok(pfn(' ', Japanese) != 0, "%s(' ') is 0\n", Name);
        ok(pfn('\t', Japanese) != 0, "%s('\t') is 0\n", Name);
        ok(pfn('a', Japanese) == 0, "%s('a') is not 0\n", Name);
        ok(pfn('\n', Japanese) == 0, "%s('\n') is not 0\n", Name));
    BOTH(_ismbcgraph, "_ismbcgraph", "_o__ismbcgraph",
        ok(pfn('a') != 0, "%s('a') is 0\n", Name);
        ok(pfn(0x8281) != 0, "%s(0x8281) is 0\n", Name);
        ok(pfn(' ') == 0, "%s(' ') is not 0\n", Name));
    BOTH(_ismbcgraph_l, "_ismbcgraph_l", "_o__ismbcgraph_l",
        ok(pfn('a', Japanese) != 0, "%s('a') is 0\n", Name);
        ok(pfn(0x8281, Japanese) != 0, "%s(0x8281) is 0\n", Name);
        ok(pfn(' ', Japanese) == 0, "%s(' ') is not 0\n", Name));
    BOTH(_ismbcprint, "_ismbcprint", "_o__ismbcprint",
        ok(pfn('a') != 0, "%s('a') is 0\n", Name);
        ok(pfn(' ') != 0, "%s(' ') is 0\n", Name);
        ok(pfn(0x8281) != 0, "%s(0x8281) is 0\n", Name);
        ok(pfn('\n') == 0, "%s('\n') is not 0\n", Name));
    BOTH(_ismbcprint_l, "_ismbcprint_l", "_o__ismbcprint_l",
        ok(pfn('a', Japanese) != 0, "%s('a') is 0\n", Name);
        ok(pfn(' ', Japanese) != 0, "%s(' ') is 0\n", Name);
        ok(pfn(0x8281, Japanese) != 0, "%s(0x8281) is 0\n", Name);
        ok(pfn('\n', Japanese) == 0, "%s('\n') is not 0\n", Name));
    BOTH(_ismbcpunct, "_ismbcpunct", "_o__ismbcpunct",
        ok(pfn('!') != 0, "%s('!') is 0\n", Name);
        ok(pfn('a') == 0, "%s('a') is not 0\n", Name);
        ok(pfn(0x8281) == 0, "%s(0x8281) is not 0\n", Name));
    BOTH(_ismbcpunct_l, "_ismbcpunct_l", "_o__ismbcpunct_l",
        ok(pfn('!', Japanese) != 0, "%s('!') is 0\n", Name);
        ok(pfn('a', Japanese) == 0, "%s('a') is not 0\n", Name);
        ok(pfn(0x8281, Japanese) == 0, "%s(0x8281) is not 0\n", Name));
    BOTH(_ismbchira, "_ismbchira", "_o__ismbchira",
        ok(pfn(0x829f) != 0, "%s(0x829f) is 0\n", Name);
        ok(pfn(0x82a0) != 0, "%s(0x82a0) is 0\n", Name);
        ok(pfn(0x82f1) != 0, "%s(0x82f1) is 0\n", Name);
        ok(pfn(0x829e) == 0, "%s(0x829e) is not 0\n", Name);
        ok(pfn(0x82f2) == 0, "%s(0x82f2) is not 0\n", Name);
        ok(pfn(0x8341) == 0, "%s(0x8341) is not 0\n", Name);
        ok(pfn('a') == 0, "%s('a') is not 0\n", Name));
    BOTH(_ismbchira_l, "_ismbchira_l", "_o__ismbchira_l",
        ok(pfn(0x829f, Japanese) != 0, "%s(0x829f) is 0\n", Name);
        ok(pfn(0x82a0, Japanese) != 0, "%s(0x82a0) is 0\n", Name);
        ok(pfn(0x82f1, Japanese) != 0, "%s(0x82f1) is 0\n", Name);
        ok(pfn(0x829e, Japanese) == 0, "%s(0x829e) is not 0\n", Name);
        ok(pfn(0x82f2, Japanese) == 0, "%s(0x82f2) is not 0\n", Name);
        ok(pfn(0x8341, Japanese) == 0, "%s(0x8341) is not 0\n", Name);
        ok(pfn('a', Japanese) == 0, "%s('a') is not 0\n", Name));
    BOTH(_ismbckata, "_ismbckata", "_o__ismbckata",
        ok(pfn(0x8340) != 0, "%s(0x8340) is 0\n", Name);
        ok(pfn(0x8341) != 0, "%s(0x8341) is 0\n", Name);
        ok(pfn(0x8396) != 0, "%s(0x8396) is 0\n", Name);
        ok(pfn(0x837f) == 0, "%s(0x837f) is not 0\n", Name);
        ok(pfn(0x8397) == 0, "%s(0x8397) is not 0\n", Name);
        ok(pfn(0x82a0) == 0, "%s(0x82a0) is not 0\n", Name));
    BOTH(_ismbckata_l, "_ismbckata_l", "_o__ismbckata_l",
        ok(pfn(0x8340, Japanese) != 0, "%s(0x8340) is 0\n", Name);
        ok(pfn(0x8341, Japanese) != 0, "%s(0x8341) is 0\n", Name);
        ok(pfn(0x8396, Japanese) != 0, "%s(0x8396) is 0\n", Name);
        ok(pfn(0x837f, Japanese) == 0, "%s(0x837f) is not 0\n", Name);
        ok(pfn(0x8397, Japanese) == 0, "%s(0x8397) is not 0\n", Name);
        ok(pfn(0x82a0, Japanese) == 0, "%s(0x82a0) is not 0\n", Name));
    BOTH(_ismbcsymbol, "_ismbcsymbol", "_o__ismbcsymbol",
        ok(pfn(0x8141) != 0, "%s(0x8141) is 0\n", Name);
        ok(pfn(0x81ac) != 0, "%s(0x81ac) is 0\n", Name);
        ok(pfn(0x82a0) == 0, "%s(0x82a0) is not 0\n", Name);
        ok(pfn('a') == 0, "%s('a') is not 0\n", Name));
    BOTH(_ismbcsymbol_l, "_ismbcsymbol_l", "_o__ismbcsymbol_l",
        ok(pfn(0x8141, Japanese) != 0, "%s(0x8141) is 0\n", Name);
        ok(pfn(0x81ac, Japanese) != 0, "%s(0x81ac) is 0\n", Name);
        ok(pfn(0x82a0, Japanese) == 0, "%s(0x82a0) is not 0\n", Name);
        ok(pfn('a', Japanese) == 0, "%s('a') is not 0\n", Name));
    BOTH(_ismbcl0, "_ismbcl0", "_o__ismbcl0",
        ok(pfn(0x8140) != 0, "%s(0x8140) is 0\n", Name);
        ok(pfn(0x82a0) != 0, "%s(0x82a0) is 0\n", Name);
        ok(pfn(0x889e) != 0, "%s(0x889e) is 0\n", Name);
        ok(pfn(0x889f) == 0, "%s(0x889f) is not 0\n", Name));
    BOTH(_ismbcl0_l, "_ismbcl0_l", "_o__ismbcl0_l",
        ok(pfn(0x8140, Japanese) != 0, "%s(0x8140) is 0\n", Name);
        ok(pfn(0x82a0, Japanese) != 0, "%s(0x82a0) is 0\n", Name);
        ok(pfn(0x889e, Japanese) != 0, "%s(0x889e) is 0\n", Name);
        ok(pfn(0x889f, Japanese) == 0, "%s(0x889f) is not 0\n", Name));
    BOTH(_ismbcl1, "_ismbcl1", "_o__ismbcl1",
        ok(pfn(0x889f) != 0, "%s(0x889f) is 0\n", Name);
        ok(pfn(0x9872) != 0, "%s(0x9872) is 0\n", Name);
        ok(pfn(0x889e) == 0, "%s(0x889e) is not 0\n", Name);
        ok(pfn(0x989f) == 0, "%s(0x989f) is not 0\n", Name));
    BOTH(_ismbcl1_l, "_ismbcl1_l", "_o__ismbcl1_l",
        ok(pfn(0x889f, Japanese) != 0, "%s(0x889f) is 0\n", Name);
        ok(pfn(0x9872, Japanese) != 0, "%s(0x9872) is 0\n", Name);
        ok(pfn(0x889e, Japanese) == 0, "%s(0x889e) is not 0\n", Name);
        ok(pfn(0x989f, Japanese) == 0, "%s(0x989f) is not 0\n", Name));
    BOTH(_ismbcl2, "_ismbcl2", "_o__ismbcl2",
        ok(pfn(0x989f) != 0, "%s(0x989f) is 0\n", Name);
        ok(pfn(0xeaa4) != 0, "%s(0xeaa4) is 0\n", Name);
        ok(pfn(0x9872) == 0, "%s(0x9872) is not 0\n", Name);
        ok(pfn(0x82a0) == 0, "%s(0x82a0) is not 0\n", Name));
    BOTH(_ismbcl2_l, "_ismbcl2_l", "_o__ismbcl2_l",
        ok(pfn(0x989f, Japanese) != 0, "%s(0x989f) is 0\n", Name);
        ok(pfn(0xeaa4, Japanese) != 0, "%s(0xeaa4) is 0\n", Name);
        ok(pfn(0x9872, Japanese) == 0, "%s(0x9872) is not 0\n", Name);
        ok(pfn(0x82a0, Japanese) == 0, "%s(0x82a0) is not 0\n", Name));
    BOTH(_ismbclegal, "_ismbclegal", "_o__ismbclegal",
        ok(pfn(0x82a0) != 0, "%s(0x82a0) is 0\n", Name);
        ok(pfn(0x8140) != 0, "%s(0x8140) is 0\n", Name);
        ok(pfn(0x8220) == 0, "%s(0x8220) is not 0\n", Name);
        ok(pfn(0x827f) == 0, "%s(0x827f) is not 0\n", Name));
    BOTH(_ismbclegal_l, "_ismbclegal_l", "_o__ismbclegal_l",
        ok(pfn(0x82a0, Japanese) != 0, "%s(0x82a0) is 0\n", Name);
        ok(pfn(0x8140, Japanese) != 0, "%s(0x8140) is 0\n", Name);
        ok(pfn(0x8220, Japanese) == 0, "%s(0x8220) is not 0\n", Name);
        ok(pfn(0x827f, Japanese) == 0, "%s(0x827f) is not 0\n", Name));
    BOTH(_mbbtombc, "_mbbtombc", "_o__mbbtombc",
        ok_int(pfn(0xb1), 0x8341);
        ok_int(pfn('A'), 0x8260);
        ok_int(pfn('7'), 0x8256));
    BOTH(_mbbtombc_l, "_mbbtombc_l", "_o__mbbtombc_l",
        ok_int(pfn(0xb1, Japanese), 0x8341);
        ok_int(pfn('A', Japanese), 0x8260);
        ok_int(pfn('7', Japanese), 0x8256));
    BOTH(_mbctombb, "_mbctombb", "_o__mbctombb",
        ok_int(pfn(0x8341), 0xb1);
        ok_int(pfn(0x8260), 'A');
        ok_int(pfn(0x889f), 0x889f));
    BOTH(_mbctombb_l, "_mbctombb_l", "_o__mbctombb_l",
        ok_int(pfn(0x8341, Japanese), 0xb1);
        ok_int(pfn(0x8260, Japanese), 'A');
        ok_int(pfn(0x889f, Japanese), 0x889f));
    BOTH(_mbcjistojms, "_mbcjistojms", "_o__mbcjistojms",
        ok_int(pfn(0x2422), 0x82a0);
        ok_int(pfn(0x2522), 0x8341);
        ok_int(pfn(0x2020), 0));
    BOTH(_mbcjistojms_l, "_mbcjistojms_l", "_o__mbcjistojms_l",
        ok_int(pfn(0x2422, Japanese), 0x82a0);
        ok_int(pfn(0x2522, Japanese), 0x8341);
        ok_int(pfn(0x2020, Japanese), 0));
    BOTH(_mbcjmstojis, "_mbcjmstojis", "_o__mbcjmstojis",
        ok_int(pfn(0x82a0), 0x2422);
        ok_int(pfn(0x8341), 0x2522);
        ok_int(pfn(0x20), 0));
    BOTH(_mbcjmstojis_l, "_mbcjmstojis_l", "_o__mbcjmstojis_l",
        ok_int(pfn(0x82a0, Japanese), 0x2422);
        ok_int(pfn(0x8341, Japanese), 0x2522);
        ok_int(pfn(0x20, Japanese), 0));
    BOTH(_mbctohira, "_mbctohira", "_o__mbctohira",
        ok_int(pfn(0x8341), 0x82a0);
        ok_int(pfn(0x82a0), 0x82a0);
        ok_int(pfn('a'), 'a'));
    BOTH(_mbctohira_l, "_mbctohira_l", "_o__mbctohira_l",
        ok_int(pfn(0x8341, Japanese), 0x82a0);
        ok_int(pfn(0x82a0, Japanese), 0x82a0);
        ok_int(pfn('a', Japanese), 'a'));
    BOTH(_mbctokata, "_mbctokata", "_o__mbctokata",
        ok_int(pfn(0x82a0), 0x8341);
        ok_int(pfn(0x8341), 0x8341);
        ok_int(pfn('a'), 'a'));
    BOTH(_mbctokata_l, "_mbctokata_l", "_o__mbctokata_l",
        ok_int(pfn(0x82a0, Japanese), 0x8341);
        ok_int(pfn(0x8341, Japanese), 0x8341);
        ok_int(pfn('a', Japanese), 'a'));
    BOTH(_mbctolower, "_mbctolower", "_o__mbctolower",
        ok_int(pfn(0x8260), 0x8281);
        ok_int(pfn('A'), 'a');
        ok_int(pfn(0x8281), 0x8281));
    BOTH(_mbctolower_l, "_mbctolower_l", "_o__mbctolower_l",
        ok_int(pfn(0x8260, Japanese), 0x8281);
        ok_int(pfn('A', Japanese), 'a');
        ok_int(pfn(0x8281, Japanese), 0x8281));
    BOTH(_mbctoupper, "_mbctoupper", "_o__mbctoupper",
        ok_int(pfn(0x8281), 0x8260);
        ok_int(pfn('a'), 'A');
        ok_int(pfn(0x8260), 0x8260));
    BOTH(_mbctoupper_l, "_mbctoupper_l", "_o__mbctoupper_l",
        ok_int(pfn(0x8281, Japanese), 0x8260);
        ok_int(pfn('a', Japanese), 'A');
        ok_int(pfn(0x8260, Japanese), 0x8260));
    BOTH(_mbbtype, "_mbbtype", "_o__mbbtype",
        ok_int(pfn('a', 0), _MBC_SINGLE);
        ok_int(pfn(0x82, 0), _MBC_LEAD);
        ok_int(pfn(0x40, 1), _MBC_TRAIL);
        ok_int(pfn(0x20, 1), _MBC_ILLEGAL));
    BOTH(_mbbtype_l, "_mbbtype_l", "_o__mbbtype_l",
        ok_int(pfn('a', 0, Japanese), _MBC_SINGLE);
        ok_int(pfn(0x82, 0, Japanese), _MBC_LEAD);
        ok_int(pfn(0x40, 1, Japanese), _MBC_TRAIL);
        ok_int(pfn(0x20, 1, Japanese), _MBC_ILLEGAL));
    BOTH(__p__mbctype, "__p__mbctype", "_o___p__mbctype",
        ok(pfn()[0x82 + 1] & _M1, "%s: 82 is not a lead byte\n", Name);
        ok(!(pfn()['a' + 1] & _M1), "%s: a is a lead byte\n", Name));
    BOTH(__p__mbcasemap, "__p__mbcasemap", "_o___p__mbcasemap",
        ok_int(pfn()['A'], 'a');
        ok_int(pfn()['a'], 'A'));
    BOTH(_setmbcp, "_setmbcp", "_o__setmbcp",
        ok_int(pfn(1252), 0);
        ok_int(_getmbcp(), 0);
        ok_int(pfn(932), 0);
        ok_int(pfn(12345), -1);
        ok_int(_getmbcp(), 932));
}

START_TEST(o_mbchar)
{
    _invalid_parameter_handler Previous = _set_invalid_parameter_handler(IgnoreInvalidParameter);
    int CodePage = _getmbcp();

    Japanese = _create_locale(LC_ALL, "Japanese_Japan.932");
    ok(Japanese != NULL, "Cannot create the locale\n");
    ok(_setmbcp(932) == 0, "Cannot select code page 932\n");
    if (Japanese)
    {
        BOTH(_getmbcp, "_getmbcp", "_o__getmbcp",
            ok_int(pfn(), 932);
            _setmbcp(949);
            ok_int(pfn(), 949);
            _setmbcp(932));
        TestCharacters();
        _free_locale(Japanese);
    }
    _setmbcp(CodePage);
    _set_invalid_parameter_handler(Previous);
}
