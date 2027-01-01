/*
 * PROJECT:     LiberNT Host Tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Tests how lntget reads and compares the version of its package source
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <cstdio>
#include "base/applications/cmdutils/lntget/source_version.hpp"

using namespace lntget;

static int g_Failures;

#define CHECK(Condition) \
    do { if (!(Condition)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #Condition); g_Failures++; } } while (0)

static void
TestText(void)
{
    static const char *const Bad[] = {"", ".", "1", "1.2.3", "1.2.3.", ".1.2.3", "1..2.3", "1.2.3.4.5", "1.2.3.4.", "1.2.3.65536", "99999999999.0.0.0",
                                      "1.2.3.-4", "1.2.3.4 ", " 1.2.3.4", "1.2.3.4\n", "1.2.3.x"};
    SourceVersion Version{9, 9, 9, 9};

    for (const char *Text : Bad)
        CHECK(!ParseSourceVersion(Text, Version) && Version == (SourceVersion{9, 9, 9, 9}));
    CHECK(ParseSourceVersion("2026.1231.2359.65535", Version) && Version == (SourceVersion{2026, 1231, 2359, 65535}));
    CHECK(SourceVersionText(Version) == "2026.1231.2359.65535");
    CHECK(ParseSourceVersion("0.0.0.0", Version) && SourceVersionText(Version) == "0.0.0.0");
}

static void
TestOrder(void)
{
    static const char *const Ascending[] = {"0.0.0.1", "1.9.0.0", "1.10.0.0", "2026.1231.2359.9", "2026.1231.2359.10", "2027.101.0.0"};
    const std::size_t Count = sizeof(Ascending) / sizeof(Ascending[0]);

    for (std::size_t Left = 0; Left < Count; Left++)
    {
        for (std::size_t Right = 0; Right < Count; Right++)
        {
            SourceVersion One, Other;
            CHECK(ParseSourceVersion(Ascending[Left], One) && ParseSourceVersion(Ascending[Right], Other) && (One < Other) == (Left < Right));
        }
    }
}

static void
TestManifest(void)
{
    static const char *const Good[] = {
        "<?xml version=\"1.0\"?><Package xmlns=\"x\"><Identity Name=\"N\" Publisher=\"CN=A, O=B\" Version=\"1.2.3.4\" /></Package>",
        "<Identity Version='1.2.3.4'/>", "<Identity\r\n\tName = \"a>b Version=\"\r\n Version = \"1.2.3.4\"></Identity>",
        "<Identity MinVersion=\"9.9.9.9\" Version=\"1.2.3.4\"/>"};
    static const char *const Bad[] = {
        "", "<Package Version=\"1.2.3.4\"/>", "<Identity/>", "<Identity Name=\"Version='1.2.3.4'\"/>", "<Identity Name=\"a\"/><Other Version=\"1.2.3.4\"/>",
        "<IdentityX Version=\"1.2.3.4\"/>", "<Identity Version=\"1.2.3\"/>", "<Identity Version=\"1.2.3.4", "<Identity Version=1.2.3.4/>",
        "<Identity Version", "<Identity Version="};
    SourceVersion Version;

    for (const char *Text : Good)
        CHECK(ReadManifestVersion(Text, Version) && Version == (SourceVersion{1, 2, 3, 4}));
    for (const char *Text : Bad)
        CHECK(!ReadManifestVersion(Text, Version));
}

int
main(void)
{
    TestText();
    TestOrder();
    TestManifest();
    std::printf("%d failures\n", g_Failures);
    return g_Failures != 0;
}
