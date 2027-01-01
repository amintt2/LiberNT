/*
 * PROJECT:     LiberNT Host Tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Tests which names and sizes of an archive lntget refuses
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <cstdio>
#include "base/applications/cmdutils/lntget/archive.hpp"

using namespace lntget;

static int g_Failures;

#define CHECK(Condition) \
    do { if (!(Condition)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #Condition); g_Failures++; } } while (0)

static void
TestNames(void)
{
    static const wchar_t *const Reserved[] = {L"CON", L"con", L"Prn.txt", L"aux.tar.gz", L"NUL", L"nul .txt", L"CONIN$", L"conout$.log",
                                              L"COM1", L"com9.dll", L"LPT1.txt", L"lpt3  ", L"COM\x00B9", L"LPT\x00B2.txt", L"com\x00B3"};
    static const wchar_t *const Plain[] = {L"", L" ", L".con", L"console", L"CON1", L"COM", L"COM10", L"COMA", L"LPTX.txt", L"xCON",
                                           L"auxiliary.c", L"conin", L"file.con", L" con"};

    for (const wchar_t *Name : Reserved)
        CHECK(IsReservedName(Name));
    for (const wchar_t *Name : Plain)
        CHECK(!IsReservedName(Name));
}

static void
TestPaths(void)
{
    static const struct { const wchar_t *Path, *Clean; } Good[] = {
        {L"tool.exe", L"tool.exe"}, {L".\\HxDSetup.exe", L"HxDSetup.exe"}, {L"././bin/tool.exe", L"bin\\tool.exe"},
        {L"a/./b", L"a\\b"}, {L"a\\.\\.\\b/c", L"a\\b\\c"}, {L"docs/", L"docs\\"}, {L"docs/.", L"docs\\"}, {L"docs/./", L"docs\\"},
        {L"bin/console.exe", L"bin\\console.exe"}, {L"a/..b", L"a\\..b"}, {L".hidden/a b", L".hidden\\a b"}, {L"a..b/ c", L"a..b\\ c"}};
    static const wchar_t *const Bad[] = {
        L"", L".", L"./", L"..", L"../evil.exe", L"a\\..\\..\\b", L"a/..", L"C:\\Windows\\x.dll", L"C:x.dll", L"a/b:stream", L"/etc/x",
        L"\\\\server\\x", L"a//b", L"a//", L"a/.. /b", L"con.txt", L"bin/Lpt1 .dll", L"nul/tool.exe", L"...", L"foo./x", L"foo /x", L"a/foo.",
        L"a/foo ", L"a/foo. /x", L"a/. /x", L".//a"};
    std::wstring Clean;

    for (const auto &Case : Good)
        CHECK(CleanArchivePath(Case.Path, Clean) && Clean == Case.Clean);
    for (const wchar_t *Path : Bad)
        CHECK(!CleanArchivePath(Path, Clean));
}

static void
TestFileNames(void)
{
    static const struct { const wchar_t *Name, *Clean; } Cases[] = {
        {L"", L""}, {L"Vendor.Tool", L"Vendor.Tool"}, {L"1.0 beta", L"1.0 beta"}, {L".", L"_"}, {L"..", L"__"}, {L"1.0.", L"1.0_"},
        {L"1.0. ", L"1.0__"}, {L"a/..\\b", L"a_.._b"}, {L"a:b*?\"<>|", L"a_b______"}, {L"a\nb", L"a_b"}, {L"nul", L"_nul"}, {L"COM1.exe", L"_COM1.exe"}};

    for (const auto &Case : Cases)
        CHECK(CleanFileName(Case.Name) == Case.Clean);
}

static void
TestSizes(void)
{
    const unsigned long long Limit = 8ull << 30;
    unsigned long long Total = 0;

    CHECK(AddWithinLimit(Total, 1, Limit) && Total == 1);
    CHECK(!AddWithinLimit(Total, ~0ull, Limit) && Total == 1);
    CHECK(!AddWithinLimit(Total, Limit, Limit) && Total == 1);
    CHECK(AddWithinLimit(Total, Limit - 1, Limit) && Total == Limit);
    CHECK(AddWithinLimit(Total, 0, Limit) && Total == Limit);
    CHECK(!AddWithinLimit(Total, 1, Limit) && Total == Limit);
    Total = Limit + 1;
    CHECK(!AddWithinLimit(Total, 0, Limit));
}

int
main(void)
{
    TestNames();
    TestPaths();
    TestFileNames();
    TestSizes();
    std::printf("%d failures\n", g_Failures);
    return g_Failures != 0;
}
