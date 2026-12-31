/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Order of language matches
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>

static HRESULT (WINAPI *pGetDistance)(LPCWSTR, LPCWSTR, WCHAR, double *);

/* Best match first, as the documentation of the resource management system lists them */
static const LPCWSTR Order[] =
{
    L"en-AU",
    L"en-AU-variant1",
    L"en-053",
    L"en",
    L"en-GB",
    L"en-US",
    L"en-CA",
    L"und"
};

static const struct
{
    LPCWSTR Language;
    LPCWSTR List;
} Different[] =
{
    { L"en-AU", L"fr-FR" },
    { L"zh-Hant", L"zh-Hans" },
    { L"zh-TW", L"zh-Hans-CN" },
    { L"en-US", L"und-Cyrl" },
    { L"en-US", L"" },
    { L"i-klingon", L"i-navajo" },
    { L"i-default", L"i-mingo" },
    { L"i-enochian", L"i-default" },
    { L"i-default", L"en-US" },
    { L"zh-min", L"zh-Hans" }
};

static const struct
{
    LPCWSTR Language;
    LPCWSTR List;
} Equal[] =
{
    { L"i-klingon", L"I-KLINGON" },
    { L"I-Default", L"i-default" },
    { L"i-navajo", L"nv" },
    { L"i-lux", L"lb" },
    { L"zh-min-nan", L"nan" }
};

static const struct
{
    LPCWSTR Language;
    LPCWSTR Better;
    LPCWSTR Worse;
} Pairs[] =
{
    { L"fr-BE", L"fr-FR", L"fr-CA" },
    { L"en-HK", L"en-GB", L"en-US" },
    { L"en-PH", L"en-US", L"en-GB" },
    { L"es-MX", L"es-419", L"es-ES" },
    { L"zh-CN", L"zh-Hans", L"zh-SG" },
    { L"en-Latn-US", L"en-US", L"en-GB" },
    { L"ru", L"und-Cyrl", L"und-Latn" },
    { L"es-001", L"es", L"es-ES" },
    { L"i-lux", L"lb-LU", L"de-LU" }
};

static double Distance(LPCWSTR Language, LPCWSTR List)
{
    double Value = -1.0;

    pGetDistance(Language, List, ';', &Value);
    return Value;
}

START_TEST(GetDistanceOfClosestLanguageInList)
{
    HMODULE Module = LoadLibraryW(L"bcp47mrm.dll");
    double Value, Previous;
    HRESULT hr;
    ULONG i;

    pGetDistance = (void *)GetProcAddress(Module, "GetDistanceOfClosestLanguageInList");
    ok(pGetDistance != NULL, "GetDistanceOfClosestLanguageInList is missing\n");
    if (!pGetDistance)
        return;

    Value = -1.0;
    hr = pGetDistance(L"en-US", L"fr-FR;en-US", ';', &Value);
    ok_hex(hr, S_OK);
    ok(Value == 1.0, "Exact match is %f\n", Value);

    Value = -1.0;
    hr = pGetDistance(L"en-us", L"fr-FR\0EN-US\0", 0, &Value);
    ok_hex(hr, S_OK);
    ok(Value == 1.0, "Exact match is %f\n", Value);

    for (i = 0; i < ARRAYSIZE(Different); i++)
    {
        Value = -1.0;
        hr = pGetDistance(Different[i].Language, Different[i].List, ';', &Value);
        ok(hr == HRESULT_FROM_WIN32(ERROR_NO_MATCH), "%lu: hr is 0x%lx\n", i, hr);
        ok(Value == 0.0, "%lu: distance is %f\n", i, Value);
    }

    for (i = 0; i < ARRAYSIZE(Equal); i++)
    {
        Value = -1.0;
        hr = pGetDistance(Equal[i].Language, Equal[i].List, ';', &Value);
        ok(hr == S_OK, "%ls: hr is 0x%lx\n", Equal[i].Language, hr);
        ok(Value == 1.0, "%ls: distance to %ls is %f\n", Equal[i].Language, Equal[i].List, Value);
    }

    Previous = 2.0;
    for (i = 0; i < ARRAYSIZE(Order); i++)
    {
        Value = -1.0;
        hr = pGetDistance(L"en-AU", Order[i], ';', &Value);
        ok(hr == S_OK, "%ls: hr is 0x%lx\n", Order[i], hr);
        ok(Value > 0.0 && Value <= 1.0, "%ls: distance is %f\n", Order[i], Value);
        ok(Value < Previous, "%ls: %f is not below %f\n", Order[i], Value, Previous);
        Previous = Value;
    }

    for (i = 0; i < ARRAYSIZE(Pairs); i++)
    {
        double Better = Distance(Pairs[i].Language, Pairs[i].Better);
        double Worse = Distance(Pairs[i].Language, Pairs[i].Worse);

        ok(Better > Worse, "%ls: %ls is %f, %ls is %f\n", Pairs[i].Language, Pairs[i].Better, Better, Pairs[i].Worse, Worse);
    }

    ok(Distance(L"es-001", L"es-MX") == Distance(L"es", L"es-MX"), "The world is not the same as no region\n");
}
