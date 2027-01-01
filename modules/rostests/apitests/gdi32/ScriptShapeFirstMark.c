/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Tests that shaping Thai text that starts with a dependent letter stays inside the arrays
 * COPYRIGHT:   Copyright 2026 amintt2
 */

#include <apitest.h>
#include <usp10.h>

#define MAX_GLYPHS 32
#define THAI_TAG 0x69616874

static void
TestText(HDC hDC, SCRIPT_CACHE *Cache, const WCHAR *Text, BOOL Rtl, const char *Name)
{
    SCRIPT_GLYPHPROP Props[MAX_GLYPHS + 2], Guard;
    SCRIPT_CHARPROP CharProps[MAX_GLYPHS];
    WORD Glyphs[MAX_GLYPHS], Clusters[MAX_GLYPHS];
    SCRIPT_ITEM Items[8];
    int Length = lstrlenW(Text), ItemCount = 0, GlyphCount = 0, Count = 0, MaxGlyphs;
    HRESULT hr;

    hr = ScriptItemize(Text, Length, _countof(Items) - 1, NULL, NULL, Items, &ItemCount);
    ok(hr == S_OK && ItemCount == 1, "%s: ScriptItemize returned %#lx, %d items\n", Name, hr, ItemCount);
    if (hr != S_OK)
        return;
    Items[0].a.fRTL = Rtl;
    Items[0].a.fLogicalOrder = FALSE;

    hr = ScriptShapeOpenType(hDC, Cache, &Items[0].a, THAI_TAG, 0, NULL, NULL, 0, Text, Length, MAX_GLYPHS, Clusters,
                             CharProps, Glyphs, Props + 1, &Count);
    ok(hr == S_OK, "%s: ScriptShapeOpenType returned %#lx\n", Name, hr);
    ok(Count > 0 && Count <= MAX_GLYPHS, "%s: %d glyphs\n", Name, Count);
    if (hr != S_OK || Count <= 0 || Count > MAX_GLYPHS)
        return;
    MaxGlyphs = max(Count, Length);

    memset(&Guard, 0xff, sizeof(Guard));
    memset(Props, 0, sizeof(Props));
    Props[0] = Props[MaxGlyphs + 1] = Guard;
    hr = ScriptShapeOpenType(hDC, Cache, &Items[0].a, THAI_TAG, 0, NULL, NULL, 0, Text, Length, MaxGlyphs, Clusters,
                             CharProps, Glyphs, Props + 1, &GlyphCount);
    ok(hr == S_OK, "%s: ScriptShapeOpenType returned %#lx\n", Name, hr);
    ok(GlyphCount == Count, "%s: %d glyphs instead of %d\n", Name, GlyphCount, Count);
    ok(!memcmp(&Props[0], &Guard, sizeof(Guard)), "%s: the entry before the array was changed\n", Name);
    ok(!memcmp(&Props[MaxGlyphs + 1], &Guard, sizeof(Guard)), "%s: the entry after the array was changed\n", Name);
}

START_TEST(ScriptShapeFirstMark)
{
    static const WCHAR *const Fonts[] = { L"Tahoma", L"Segoe UI", L"Leelawadee UI" };
    SCRIPT_CACHE Cache;
    HGDIOBJ OldFont;
    HFONT hFont;
    HDC hDC = CreateCompatibleDC(NULL);
    UINT i;

    for (i = 0; i < _countof(Fonts); ++i)
    {
        hFont = CreateFontW(-32, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, 0, 0, Fonts[i]);
        OldFont = SelectObject(hDC, hFont);
        Cache = NULL;
        trace("%ls\n", Fonts[i]);
        TestText(hDC, &Cache, L"\x0E01\x0E32", FALSE, "letters");
        TestText(hDC, &Cache, L"\x0E33\x0E01", FALSE, "sara am first");
        TestText(hDC, &Cache, L"\x0E31\x0E01", FALSE, "mark first");
        TestText(hDC, &Cache, L"\x0E33\x0E01", TRUE, "sara am first, right to left");
        ScriptFreeCache(&Cache);
        SelectObject(hDC, OldFont);
        DeleteObject(hFont);
    }
    DeleteDC(hDC);
}
