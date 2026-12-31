/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the string and color helpers of shlwapi
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <shlwapi.h>

#define ok_text(Text, Expected) ok(!lstrcmpA(Text, Expected), "\"%s\", expected \"%s\"\n", Text, Expected)
#define ok_wide(Text, Expected) ok(!lstrcmpW(Text, Expected), "%s, expected %s\n", wine_dbgstr_w(Text), wine_dbgstr_w(Expected))

static void CheckColor(int Line, COLORREF Color, WORD Hue, WORD Luma, WORD Saturation)
{
    WORD h = 999, l = 999, s = 999;

    ColorRGBToHLS(Color, &h, &l, &s);
    /* The hue has no meaning without saturation */
    ok_(__FILE__, Line)((h == Hue || !Saturation) && l == Luma && s == Saturation,
                        "%06lx: (%u, %u, %u), expected (%u, %u, %u)\n", Color, h, l, s, Hue, Luma, Saturation);
    ok_(__FILE__, Line)(ColorHLSToRGB(Hue, Luma, Saturation) == Color, "%06lx, expected %06lx\n", ColorHLSToRGB(Hue, Luma, Saturation), Color);
}

static void TestColors(void)
{
    /* All three values have the range 0 to 240, a third of the circle of hues is 80 */
    CheckColor(__LINE__, RGB(255, 0, 0), 0, 120, 240);
    CheckColor(__LINE__, RGB(0, 255, 0), 80, 120, 240);
    CheckColor(__LINE__, RGB(0, 0, 255), 160, 120, 240);
    CheckColor(__LINE__, RGB(255, 255, 0), 40, 120, 240);
    CheckColor(__LINE__, RGB(0, 255, 255), 120, 120, 240);
    CheckColor(__LINE__, RGB(255, 0, 255), 200, 120, 240);
    CheckColor(__LINE__, RGB(255, 255, 255), 160, 240, 0);
    CheckColor(__LINE__, RGB(0, 0, 0), 160, 0, 0);

    /* The luma is in units of 0.1 percent of the total range */
    ok_hex(ColorAdjustLuma(RGB(255, 0, 0), 1000, FALSE), RGB(255, 255, 255));
    ok_hex(ColorAdjustLuma(RGB(255, 0, 0), 500, FALSE), RGB(255, 0, 0));
    ok_hex(ColorAdjustLuma(RGB(255, 0, 0), 0, FALSE), RGB(0, 0, 0));
    ok_hex(ColorAdjustLuma(RGB(255, 0, 0), 0, TRUE), RGB(255, 0, 0));
    ok_hex(ColorAdjustLuma(RGB(255, 0, 0), 1000, TRUE), RGB(255, 255, 255));
    ok_hex(ColorAdjustLuma(RGB(255, 0, 0), -1000, TRUE), RGB(0, 0, 0));
}

static int FormatA(char *Buffer, int Size, const char *Format, ...)
{
    va_list Arguments;
    int Result;

    va_start(Arguments, Format);
    Result = wvnsprintfA(Buffer, Size, Format, Arguments);
    va_end(Arguments);
    return Result;
}

static int FormatW(WCHAR *Buffer, int Size, const WCHAR *Format, ...)
{
    va_list Arguments;
    int Result;

    va_start(Arguments, Format);
    Result = wvnsprintfW(Buffer, Size, Format, Arguments);
    va_end(Arguments);
    return Result;
}

static void TestStrings(void)
{
    /* The table of the documentation of StrFromTimeInterval */
    static const struct { DWORD Time; int Digits; const WCHAR *Text; } Times[] =
    {
        { 34000, 3, L"34 sec" }, { 34000, 2, L"34 sec" }, { 34000, 1, L"30 sec" },
        { 74000, 3, L"1 min 14 sec" }, { 74000, 2, L"1 min 10 sec" }, { 74000, 1, L"1 min" },
    };
    /* The table of the documentation of StrFormatByteSize */
    static const struct { DWORD Size; const char *Text; } Sizes[] =
    {
        { 532, "532 bytes" }, { 1340, "1.30 KB" }, { 23506, "22.9 KB" }, { 2400016, "2.28 MB" }, { 2400000000u, "2.23 GB" },
    };
    WCHAR Wide[64];
    char Text[64];
    unsigned int i;

    for (i = 0; i < ARRAYSIZE(Times); i++)
    {
        ok_int(StrFromTimeIntervalW(Wide, 64, Times[i].Time, Times[i].Digits), lstrlenW(Wide));
        StrTrimW(Wide, L" ");
        ok_wide(Wide, Times[i].Text);
    }

    for (i = 0; i < ARRAYSIZE(Sizes); i++)
    {
        ok(StrFormatByteSizeA(Sizes[i].Size, Text, 64) == Text, "another buffer\n");
        ok_text(Text, Sizes[i].Text);
    }

    lstrcpyA(Text, "File &New");
    ok_int(SHStripMneumonicA(Text), 'N');
    ok_text(Text, "File New");
    lstrcpyW(Wide, L"&Open");
    ok_int(SHStripMneumonicW(Wide), 'O');
    ok_wide(Wide, L"Open");

    ok_int(FormatA(Text, 64, "%d %s %04x", -5, "abc", 0xbe), 11);
    ok_text(Text, "-5 abc 00be");
    ok(FormatA(Text, 4, "%s", "abcdef") < 0, "no error for a small buffer\n");
    ok_text(Text, "abc");
    ok_int(FormatW(Wide, 64, L"%d %s %04x", -5, L"abc", 0xbe), 11);
    ok_wide(Wide, L"-5 abc 00be");
    ok(FormatW(Wide, 4, L"%s", L"abcdef") < 0, "no error for a small buffer\n");
    ok_wide(Wide, L"abc");
}

static void TestAssociations(void)
{
    PERCEIVED Type = 99;
    INT Flag = -1;
    LPWSTR Name = NULL;

    ok_hr(AssocGetPerceivedType(L".txt", &Type, &Flag, &Name), S_OK);
    ok_int(Type, PERCEIVED_TYPE_TEXT);
    ok(Name && !lstrcmpiW(Name, L"text"), "%s\n", wine_dbgstr_w(Name));
    ok(Flag != 0, "no flag\n");
    CoTaskMemFree(Name);
    Name = NULL;
    ok(FAILED(AssocGetPerceivedType(L".notype", &Type, &Flag, &Name)), "an unknown extension has a type\n");
    ok_int(Type, PERCEIVED_TYPE_UNSPECIFIED);
    ok(AssocIsDangerous(L".exe"), "a program is not dangerous\n");
    ok(AssocIsDangerous(L".vbs"), "a script is not dangerous\n");
    ok(!AssocIsDangerous(L".txt"), "a text is dangerous\n");
}

static DWORD WINAPI First(void *Data)
{
    InterlockedCompareExchange(Data, 1, 0);
    return 0;
}

static DWORD WINAPI Second(void *Data)
{
    InterlockedCompareExchange(Data, 2, 1);
    return 0;
}

static void TestThreads(void)
{
    LONG Step = 0;
    HMENU Menu = CreatePopupMenu(), Sub = CreatePopupMenu();
    int i;

    /* The function returns after the callback, which runs before the thread procedure */
    ok(SHCreateThread(Second, &Step, 0, First), "failed, error %lu\n", GetLastError());
    ok(Step == 1 || Step == 2, "the callback did not run\n");
    for (i = 0; i < 100 && Step != 2; i++) Sleep(20);
    ok_int(Step, 2);

    AppendMenuW(Menu, MF_STRING, 100, L"a");
    AppendMenuW(Menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(Menu, MF_STRING, 200, L"b");
    AppendMenuW(Menu, MF_POPUP, (UINT_PTR)Sub, L"c");
    ok_int(GetMenuPosFromID(Menu, 100), 0);
    ok_int(GetMenuPosFromID(Menu, 200), 2);
    ok_int(GetMenuPosFromID(Menu, 300), -1);
    DestroyMenu(Menu);
}

START_TEST(StringsAndColors)
{
    CoInitialize(NULL);
    TestColors();
    TestStrings();
    TestAssociations();
    TestThreads();
    CoUninitialize();
}
