/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the profile functions of kernel32 that work on whole sections, on structures and on win.ini
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <wingdi.h>
#include <winuser.h>
#include <winnls.h>

#define SECTION L"LiberNT profile test"

static WCHAR File[MAX_PATH];

static void TestPrivate(void)
{
    static const WCHAR Keys[] = L"one=1\0two=second\0";
    static const BYTE Data[] = { 0, 1, 0x7f, 0xff, 0xa5 };
    WCHAR Text[64];
    BYTE Read[8];

    ok(WritePrivateProfileSectionW(SECTION, Keys, File), "error %lu\n", GetLastError());
    /* The strings end with a second terminator, which the size leaves out */
    memset(Text, 'x', sizeof(Text));
    ok_int(GetPrivateProfileSectionW(SECTION, Text, 64, File), 17);
    ok(!memcmp(Text, Keys, 18 * sizeof(WCHAR)), "other keys: %s\n", wine_dbgstr_wn(Text, 18));
    /* A buffer that is too small: its size less two */
    memset(Text, 'x', sizeof(Text));
    ok_int(GetPrivateProfileSectionW(SECTION, Text, 10, File), 8);
    ok(!Text[8] && !Text[9], "no two terminators: %s\n", wine_dbgstr_wn(Text, 10));
    ok_int(GetPrivateProfileSectionW(L"no such section", Text, 64, File), 0);

    /* The new keys replace all keys of the section */
    ok(WritePrivateProfileSectionW(SECTION, L"three=3\0", File), "error %lu\n", GetLastError());
    ok_int(GetPrivateProfileIntW(SECTION, L"one", 77, File), 77);
    ok_int(GetPrivateProfileIntW(SECTION, L"three", 77, File), 3);
    ok(WritePrivateProfileSectionW(SECTION, NULL, File), "error %lu\n", GetLastError());
    ok_int(GetPrivateProfileSectionW(SECTION, Text, 64, File), 0);

    ok(WritePrivateProfileStructW(SECTION, L"data", (void *)Data, sizeof(Data), File), "error %lu\n", GetLastError());
    /* Two hexadecimal digits for each byte, then the checksum */
    ok_int(GetPrivateProfileStringW(SECTION, L"data", L"", Text, 64, File), 2 * sizeof(Data) + 2);
    ok(!wcsncmp(Text, L"00017FFFA5", 10), "%s\n", wine_dbgstr_w(Text));
    memset(Read, 0, sizeof(Read));
    ok(GetPrivateProfileStructW(SECTION, L"data", Read, sizeof(Data), File), "error %lu\n", GetLastError());
    ok(!memcmp(Read, Data, sizeof(Data)), "other data\n");
    ok(!GetPrivateProfileStructW(SECTION, L"data", Read, sizeof(Data) - 1, File), "a wrong size was accepted\n");
    ok(!GetPrivateProfileStructW(SECTION, L"missing", Read, sizeof(Data), File), "a missing structure was read\n");
    Text[1] = Text[1] == L'0' ? L'1' : L'0';
    WritePrivateProfileStringW(SECTION, L"data", Text, File);
    ok(!GetPrivateProfileStructW(SECTION, L"data", Read, sizeof(Data), File), "a wrong checksum was accepted\n");
}

/* These functions use win.ini */
static void TestWinIni(void)
{
    WCHAR Text[64], Section[64];
    char TextA[64], SectionA[64];
    DWORD Number = GetTickCount();

    /* A name that win.ini does not have: the test deletes this section */
    do wsprintfW(Section, L"LiberNT profile test %lu", Number++);
    while (GetProfileSectionW(Section, Text, 64));
    WideCharToMultiByte(CP_ACP, 0, Section, -1, SectionA, sizeof(SectionA), NULL, NULL);

    ok(WriteProfileSectionW(Section, L"number=42\0word=text\0"), "error %lu\n", GetLastError());
    ok_int(GetProfileIntW(Section, L"number", 7), 42);
    ok_int(GetProfileIntA(SectionA, "number", 7), 42);
    ok_int(GetProfileIntW(Section, L"missing", 7), 7);
    ok_int(GetProfileIntA(SectionA, "missing", 7), 7);
    ok_int(GetProfileSectionW(Section, Text, 64), 20);
    ok(!memcmp(Text, L"number=42\0word=text\0", 21 * sizeof(WCHAR)), "other keys: %s\n", wine_dbgstr_wn(Text, 21));
    ok_int(GetProfileSectionA(SectionA, TextA, 64), 20);
    ok(!memcmp(TextA, "number=42\0word=text\0", 21), "other keys: %s\n", wine_dbgstr_an(TextA, 21));
    ok_int(GetProfileStringW(Section, L"word", L"default", Text, 64), 4);
    ok(!wcscmp(Text, L"text"), "%s\n", wine_dbgstr_w(Text));
    ok_int(GetProfileStringW(Section, L"missing", L"default", Text, 64), 7);
    ok(!wcscmp(Text, L"default"), "%s\n", wine_dbgstr_w(Text));

    ok(WriteProfileStringW(Section, L"word", L"wide"), "error %lu\n", GetLastError());
    ok_int(GetProfileStringW(Section, L"word", L"", Text, 64), 4);
    ok(!wcscmp(Text, L"wide"), "%s\n", wine_dbgstr_w(Text));
    ok(WriteProfileStringA(SectionA, "word", "ansi"), "error %lu\n", GetLastError());
    GetProfileStringW(Section, L"word", L"", Text, 64);
    ok(!wcscmp(Text, L"ansi"), "%s\n", wine_dbgstr_w(Text));
    ok(WriteProfileStringA(SectionA, "word", NULL), "error %lu\n", GetLastError());
    ok_int(GetProfileStringW(Section, L"word", L"", Text, 64), 0);

    ok(WriteProfileSectionA(SectionA, "other=5\0"), "error %lu\n", GetLastError());
    ok_int(GetProfileIntA(SectionA, "number", 7), 7);
    ok_int(GetProfileIntA(SectionA, "other", 7), 5);
    ok(WriteProfileSectionA(SectionA, NULL), "error %lu\n", GetLastError());
    ok_int(GetProfileSectionA(SectionA, TextA, 64), 0);
}

START_TEST(ProfileSections)
{
    WCHAR Folder[MAX_PATH];

    GetTempPathW(MAX_PATH, Folder);
    GetTempFileNameW(Folder, L"ini", 0, File);
    TestPrivate();
    TestWinIni();
    DeleteFileW(File);
}
