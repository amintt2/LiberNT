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
    TestSizes();
    std::printf("%d failures\n", g_Failures);
    return g_Failures != 0;
}
