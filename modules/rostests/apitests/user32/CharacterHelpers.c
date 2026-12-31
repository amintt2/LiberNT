/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the character functions of user32
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <wingdi.h>
#include <winuser.h>
#include <winnls.h>

static int __cdecl FormatA(char *Buffer, const char *Format, ...)
{
    va_list Arguments;
    int Result;

    va_start(Arguments, Format);
    Result = wvsprintfA(Buffer, Format, Arguments);
    va_end(Arguments);
    return Result;
}

static int __cdecl FormatW(WCHAR *Buffer, const WCHAR *Format, ...)
{
    va_list Arguments;
    int Result;

    va_start(Arguments, Format);
    Result = wvsprintfW(Buffer, Format, Arguments);
    va_end(Arguments);
    return Result;
}

START_TEST(CharacterHelpers)
{
    static const struct { WCHAR Char; BOOL Alpha, Digit, Lower, Upper; } Chars[] =
    {
        { 'a', 1, 0, 1, 0 }, { 'z', 1, 0, 1, 0 }, { 'A', 1, 0, 0, 1 }, { 'Z', 1, 0, 0, 1 },
        { '0', 0, 1, 0, 0 }, { '9', 0, 1, 0, 0 }, { ' ', 0, 0, 0, 0 }, { '_', 0, 0, 0, 0 },
        { '@', 0, 0, 0, 0 }, { '[', 0, 0, 0, 0 }, { '`', 0, 0, 0, 0 }, { '{', 0, 0, 0, 0 },
        /* a with diaeresis, A with diaeresis, multiplication sign: the same codes in code page 1252 */
        { 0xe4, 1, 0, 1, 0 }, { 0xc4, 1, 0, 0, 1 }, { 0xd7, 0, 0, 0, 0 },
        /* Greek and Cyrillic, wide only */
        { 0x3b1, 1, 0, 1, 0 }, { 0x416, 1, 0, 0, 1 }, { 0x5d0, 1, 0, 0, 0 },
    };
    WCHAR Wide[64];
    char Text[64];
    HKL Layouts[64], Layout;
    unsigned int i;
    int Count;

    for (i = 0; i < ARRAYSIZE(Chars); i++)
    {
        WCHAR c = Chars[i].Char;

        ok(!IsCharAlphaW(c) == !Chars[i].Alpha, "IsCharAlphaW(%#x) is wrong\n", c);
        ok(!IsCharAlphaNumericW(c) == !(Chars[i].Alpha || Chars[i].Digit), "IsCharAlphaNumericW(%#x) is wrong\n", c);
        ok(!IsCharLowerW(c) == !Chars[i].Lower, "IsCharLowerW(%#x) is wrong\n", c);
        ok(!IsCharUpperW(c) == !Chars[i].Upper, "IsCharUpperW(%#x) is wrong\n", c);
        if (c > 0xff || (c > 0x7f && GetACP() != 1252)) continue;
        ok(!IsCharAlphaA((CHAR)c) == !Chars[i].Alpha, "IsCharAlphaA(%#x) is wrong\n", c);
        ok(!IsCharAlphaNumericA((CHAR)c) == !(Chars[i].Alpha || Chars[i].Digit), "IsCharAlphaNumericA(%#x) is wrong\n", c);
        ok(!IsCharLowerA((CHAR)c) == !Chars[i].Lower, "IsCharLowerA(%#x) is wrong\n", c);
        ok(!IsCharUpperA((CHAR)c) == !Chars[i].Upper, "IsCharUpperA(%#x) is wrong\n", c);
    }

    /* Only the given number of characters is converted, a zero does not end it */
    memcpy(Text, "ab\0cd", 6);
    ok_int(CharUpperBuffA(Text, 4), 4);
    ok(!memcmp(Text, "AB\0Cd", 6), "%s\n", wine_dbgstr_an(Text, 6));

    ok_int(FormatA(Text, "%d|%5s|%-5s|%04X|%c|%%|%lu", -7, "ab", "cd", 0xbe, 'x', 4000000000ul), 34);
    ok_str(Text, "-7|   ab|cd   |00BE|x|%|4000000000");
    ok_int(FormatA(Text, "%.2s|%ls|%hs", "abc", L"wide", "ansi"), 12);
    ok_str(Text, "ab|wide|ansi");
    ok_int(FormatW(Wide, L"%d|%5s|%-5s|%04x|%S", -7, L"ab", L"cd", 0xbe, "ansi"), 24);
    ok_wstr(Wide, L"-7|   ab|cd   |00be|ansi");

    /* The low byte is the key, the high byte the shift state */
    ok_hex(VkKeyScanA('a') & 0xffff, 'A');
    ok_hex(VkKeyScanA('A') & 0xffff, 0x100 | 'A');
    ok_hex(VkKeyScanExA('b', GetKeyboardLayout(0)) & 0xffff, 'B');

    Count = GetKeyboardLayoutList(ARRAYSIZE(Layouts), Layouts);
    Layout = LoadKeyboardLayoutW(L"00000409", KLF_NOTELLSHELL);
    ok(Layout != NULL, "error %lu\n", GetLastError());
    ok_int(VkKeyScanExA('\xa4', Layout), -1);
    while (Count > 0 && Layouts[Count - 1] != Layout) Count--;
    if (!Count) UnloadKeyboardLayout(Layout);

    SetLastErrorEx(0x1234, 0);
    ok_int(GetLastError(), 0x1234);
}
