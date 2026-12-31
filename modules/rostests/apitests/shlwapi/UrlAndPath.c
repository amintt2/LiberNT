/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the URL and path helpers of shlwapi in both character sets
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <shlwapi.h>
#include <strsafe.h>

/* Runs the statement for the ANSI and the wide function: T() and FN() pick the form */
#define T(x) x
#define FN(x) x##A
#define CH CHAR
#define EQUAL !lstrcmpA
#define NAME(x) x##_A
#include "UrlAndPath.h"
#undef T
#undef FN
#undef CH
#undef EQUAL
#undef NAME
#define T(x) L##x
#define FN(x) x##W
#define CH WCHAR
#define EQUAL !lstrcmpW
#define NAME(x) x##_W
#include "UrlAndPath.h"

START_TEST(UrlAndPath)
{
    TestUrl_A();
    TestUrl_W();
    TestPath_A();
    TestPath_W();
}
