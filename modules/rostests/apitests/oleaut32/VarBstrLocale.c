/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Fractions as strings in a locale with a decimal comma and in an invalid one
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <ole2.h>

#define INVALID_LCID 0xdead

typedef enum
{
    FromR4,
    FromR8,
    FromCy,
    FromDec
} CONVERSION;

typedef struct
{
    CONVERSION Kind;
    LCID Locale;
    double Real;
    LONGLONG Scaled;
    PCWSTR Text;
} LOCALE_TEST;

#define FRENCH MAKELCID(MAKELANGID(LANG_FRENCH, SUBLANG_FRENCH), SORT_DEFAULT)

static const LOCALE_TEST Tests[] =
{
    { FromR4, FRENCH, 0.5, 0, L"0,5" },
    { FromR4, FRENCH, -0.5, 0, L"-0,5" },
    { FromR8, FRENCH, 0.5, 0, L"0,5" },
    { FromR8, FRENCH, -0.5, 0, L"-0,5" },
    { FromR8, FRENCH, -0.123456789012345, 0, L"-0,123456789012345" },
    { FromCy, FRENCH, 0, 5000, L"0,5" },
    { FromCy, FRENCH, 0, -5000, L"-0,5" },
    { FromDec, FRENCH, 0, 5, L"0,5" },
    { FromDec, FRENCH, 0, -5, L"-0,5" },
    { FromR4, INVALID_LCID, 0.5, 0, L"0.5" },
    { FromR4, INVALID_LCID, -0.5, 0, L"-0.5" },
    { FromR8, INVALID_LCID, 0.5, 0, L"0.5" },
    { FromR8, INVALID_LCID, -0.5, 0, L"-0.5" },
    { FromR8, INVALID_LCID, -0.123456789012345, 0, L"-0.123456789012345" },
    { FromR8, INVALID_LCID, -1.5e300, 0, L"-1.5E+300" },
    { FromR8, INVALID_LCID, -2, 0, L"-2" },
    { FromCy, INVALID_LCID, 0, 5000, L"0.5" },
    { FromCy, INVALID_LCID, 0, -5000, L"-0.5" },
    { FromDec, INVALID_LCID, 0, 5, L"0.5" },
    { FromDec, INVALID_LCID, 0, -5, L"-0.5" },
};

static HRESULT
Convert(const LOCALE_TEST *Test, BSTR *Text)
{
    DECIMAL Decimal = { 0 };
    CY Currency;

    switch (Test->Kind)
    {
        case FromR4:
            return VarBstrFromR4((FLOAT)Test->Real, Test->Locale, LOCALE_NOUSEROVERRIDE, Text);
        case FromR8:
            return VarBstrFromR8(Test->Real, Test->Locale, LOCALE_NOUSEROVERRIDE, Text);
        case FromCy:
            Currency.int64 = Test->Scaled;
            return VarBstrFromCy(Currency, Test->Locale, LOCALE_NOUSEROVERRIDE, Text);
        default:
            Decimal.scale = 1;
            Decimal.sign = Test->Scaled < 0 ? DECIMAL_NEG : 0;
            Decimal.Lo64 = Test->Scaled < 0 ? -Test->Scaled : Test->Scaled;
            return VarBstrFromDec(&Decimal, Test->Locale, LOCALE_NOUSEROVERRIDE, Text);
    }
}

START_TEST(VarBstrLocale)
{
    WCHAR Separator[16];
    BSTR Text;
    HRESULT hr;
    UINT Index;

    ok(GetLocaleInfoW(FRENCH, LOCALE_SDECIMAL | LOCALE_NOUSEROVERRIDE, Separator, _countof(Separator)) == 2 &&
       Separator[0] == L',', "The French decimal separator is not a comma\n");
    ok(!GetLocaleInfoW(INVALID_LCID, LOCALE_SDECIMAL | LOCALE_NOUSEROVERRIDE, Separator, _countof(Separator)),
       "The locale 0x%x exists\n", INVALID_LCID);

    for (Index = 0; Index < _countof(Tests); ++Index)
    {
        Text = NULL;
        hr = Convert(&Tests[Index], &Text);
        ok(hr == S_OK, "%u: returned %#lx\n", Index, hr);
        ok(Text && !wcscmp(Text, Tests[Index].Text), "%u: %ls instead of %ls\n", Index,
           Text ? Text : L"(null)", Tests[Index].Text);
        SysFreeString(Text);
    }
}
