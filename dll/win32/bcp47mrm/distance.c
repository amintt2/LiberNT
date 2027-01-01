/*
 * PROJECT:     LiberNT Resource Language Tags
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Nearness of language tags
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <windows.h>
#include <wchar.h>

BOOL WINAPI IsWellFormedTag(LPCWSTR Tag);

/* FIXME: only the order, 1.0 and 0.0 are documented; the values between them are not those of Windows 11 */
#define MATCH_EXACT         1.0
#define MATCH_VARIANT       0.9
#define MATCH_REGION        0.8
#define MATCH_MACRO_REGION  0.7
#define MATCH_NEUTRAL       0.6
#define MATCH_ORTHOGRAPHY   0.5
#define MATCH_PREFERRED     0.4
#define MATCH_SIBLING       0.3
#define MATCH_UNDETERMINED  0.1
#define MATCH_NONE          0.0

typedef struct _LANGUAGE_TAG
{
    WCHAR Name[LOCALE_NAME_MAX_LENGTH];
    WCHAR Language[12];
    WCHAR Script[5];
    WCHAR Region[4];
    WCHAR Variants[LOCALE_NAME_MAX_LENGTH];
} LANGUAGE_TAG;

typedef struct _MACRO_REGION
{
    WCHAR Code[4];
    WCHAR Parent[4];
    LPCWSTR Members;
} MACRO_REGION;

/* United Nations M.49 composition of geographic regions */
static const MACRO_REGION MacroRegions[] =
{
    { L"002", L"", L"" },
    { L"009", L"", L"" },
    { L"019", L"", L"" },
    { L"142", L"", L"" },
    { L"150", L"", L"" },
    { L"202", L"002", L"" },
    { L"419", L"019", L"" },
    { L"015", L"002", L"DZ EG LY MA SD TN EH" },
    { L"014", L"202", L"IO BI KM DJ ER ET TF KE MG MW MU YT MZ RE RW SC SO SS UG TZ ZM ZW" },
    { L"017", L"202", L"AO CM CF TD CG CD GQ GA ST" },
    { L"018", L"202", L"BW SZ LS NA ZA" },
    { L"011", L"202", L"BJ BF CV CI GM GH GN GW LR ML MR NE NG SH SN SL TG" },
    { L"021", L"019", L"BM CA GL PM US" },
    { L"029", L"419", L"AI AG AW BS BB BQ VG KY CU CW DM DO GD GP HT JM MQ MS PR BL KN LC MF VC SX TT TC VI" },
    { L"013", L"419", L"BZ CR SV GT HN MX NI PA" },
    { L"005", L"419", L"AR BO BV BR CL CO EC FK GF GY PY PE GS SR UY VE" },
    { L"143", L"142", L"KZ KG TJ TM UZ" },
    { L"030", L"142", L"CN HK MO KP JP MN KR TW" },
    { L"035", L"142", L"BN KH ID LA MY MM PH SG TH TL VN" },
    { L"034", L"142", L"AF BD BT IN IR MV NP PK LK" },
    { L"145", L"142", L"AM AZ BH CY GE IQ IL JO KW LB OM QA SA PS SY TR AE YE" },
    { L"151", L"150", L"BY BG CZ HU PL MD RO RU SK UA" },
    { L"154", L"150", L"AX DK EE FO FI GG IS IE IM JE LV LT NO SJ SE GB" },
    { L"039", L"150", L"AL AD BA HR GI GR VA IT MT ME MK PT SM RS SI ES" },
    { L"155", L"150", L"AT BE FR DE LI LU MC NL CH" },
    { L"053", L"009", L"AU CX CC HM NZ NF" },
    { L"054", L"009", L"FJ NC PG SB VU" },
    { L"057", L"009", L"GU KI MH FM NR MP PW UM" },
    { L"061", L"009", L"AS CK PF NU PN WS TK TO TV WF" }
};

/* Grandfathered tags of the IANA language subtag registry and their preferred values. Those without one stand for themselves. */
static const struct
{
    LPCWSTR Tag;
    LPCWSTR Preferred;
} Grandfathered[] =
{
    { L"art-lojban", L"jbo" },
    { L"cel-gaulish", NULL },
    { L"en-GB-oed", L"en-GB-oxendict" },
    { L"i-ami", L"ami" },
    { L"i-bnn", L"bnn" },
    { L"i-default", NULL },
    { L"i-enochian", NULL },
    { L"i-hak", L"hak" },
    { L"i-klingon", L"tlh" },
    { L"i-lux", L"lb" },
    { L"i-mingo", NULL },
    { L"i-navajo", L"nv" },
    { L"i-pwn", L"pwn" },
    { L"i-tao", L"tao" },
    { L"i-tay", L"tay" },
    { L"i-tsu", L"tsu" },
    { L"no-bok", L"nb" },
    { L"no-nyn", L"nn" },
    { L"sgn-BE-FR", L"sfb" },
    { L"sgn-BE-NL", L"vgt" },
    { L"sgn-CH-DE", L"sgg" },
    { L"zh-guoyu", L"cmn" },
    { L"zh-hakka", L"hak" },
    { L"zh-min", NULL },
    { L"zh-min-nan", L"nan" },
    { L"zh-xiang", L"hsn" }
};

static void CopySubtag(LPWSTR Target, LPCWSTR Source, SIZE_T Length)
{
    CopyMemory(Target, Source, Length * sizeof(WCHAR));
    Target[Length] = UNICODE_NULL;
}

static SIZE_T SubtagLength(LPCWSTR Text)
{
    return wcscspn(Text, L"-");
}

static LPCWSTR SkipSubtag(LPCWSTR Text)
{
    Text += SubtagLength(Text);
    return *Text ? Text + 1 : Text;
}

static BOOL IsAlphabetic(LPCWSTR Text)
{
    return (Text[0] >= 'a' && Text[0] <= 'z') || (Text[0] >= 'A' && Text[0] <= 'Z');
}

static void InferScript(LANGUAGE_TAG *Tag)
{
    WCHAR Name[LOCALE_NAME_MAX_LENGTH], Scripts[64];
    LPCWSTR Script = Scripts;

    wcscpy(Name, Tag->Language);
    if (Tag->Region[0] && IsAlphabetic(Tag->Region))
    {
        wcscat(Name, L"-");
        wcscat(Name, Tag->Region);
    }

    if (!GetLocaleInfoEx(Name, LOCALE_SSCRIPTS, Scripts, ARRAYSIZE(Scripts)) &&
        !GetLocaleInfoEx(Tag->Language, LOCALE_SSCRIPTS, Scripts, ARRAYSIZE(Scripts)))
    {
        return;
    }

    /* The list is in alphabetical order: Hani stands before the script that Chinese is written in, Hans or Hant */
    if (!wcsncmp(Scripts, L"Hani;Hans", 9) || !wcsncmp(Scripts, L"Hani;Hant", 9))
        Script += 5;
    if (wcscspn(Script, L";") == 4)
        CopySubtag(Tag->Script, Script, 4);
}

static BOOL ParseTag(LPCWSTR Name, LANGUAGE_TAG *Tag)
{
    LPCWSTR Text = Name, Variants;
    SIZE_T Length;
    DWORD Index;

    if (!IsWellFormedTag(Name))
        return FALSE;

    ZeroMemory(Tag, sizeof(*Tag));
    for (Index = 0; Index < ARRAYSIZE(Grandfathered); Index++)
    {
        if (_wcsicmp(Name, Grandfathered[Index].Tag) != 0)
            continue;
        if (!Grandfathered[Index].Preferred)
        {
            wcscpy(Tag->Name, Name);
            wcscpy(Tag->Language, Name);
            return TRUE;
        }
        Text = Grandfathered[Index].Preferred;
        break;
    }
    wcscpy(Tag->Name, Text);

    Length = SubtagLength(Text);
    CopySubtag(Tag->Language, Text, Length);
    if (Length == 1)
        return TRUE;
    Text = SkipSubtag(Text);

    if (SubtagLength(Text) == 3 && IsAlphabetic(Text))
    {
        CopySubtag(Tag->Language, Text, 3);
        Text = SkipSubtag(Text);
    }
    if (SubtagLength(Text) == 4 && IsAlphabetic(Text))
    {
        CopySubtag(Tag->Script, Text, 4);
        Text = SkipSubtag(Text);
    }
    if (SubtagLength(Text) == 2 || (SubtagLength(Text) == 3 && !IsAlphabetic(Text)))
    {
        /* The world is the same as no region */
        if (wcsncmp(Text, L"001", 3) != 0)
            CopySubtag(Tag->Region, Text, SubtagLength(Text));
        Text = SkipSubtag(Text);
    }

    Variants = Text;
    while (SubtagLength(Text) > 1)
        Text = SkipSubtag(Text);
    Length = Text - Variants;
    if (Length && Variants[Length - 1] == '-')
        Length--;
    CopySubtag(Tag->Variants, Variants, Length);

    if (!Tag->Script[0] && _wcsicmp(Tag->Language, L"und") != 0)
        InferScript(Tag);
    return TRUE;
}

static BOOL IsMember(const MACRO_REGION *Macro, LPCWSTR Region)
{
    LPCWSTR Member;

    for (Member = Macro->Members; *Member; Member += Member[2] ? 3 : 2)
    {
        if (!_wcsnicmp(Member, Region, 2))
            return TRUE;
    }
    return FALSE;
}

static BOOL Encompasses(LPCWSTR Outer, LPCWSTR Region)
{
    WCHAR Current[4];
    DWORD Index;

    if (IsAlphabetic(Outer))
        return FALSE;

    wcscpy(Current, Region);
    while (Current[0])
    {
        for (Index = 0; Index < ARRAYSIZE(MacroRegions); Index++)
        {
            if (IsAlphabetic(Current) ? IsMember(&MacroRegions[Index], Current) : !wcscmp(MacroRegions[Index].Code, Current))
                break;
        }
        if (Index == ARRAYSIZE(MacroRegions))
            return FALSE;

        wcscpy(Current, IsAlphabetic(Current) ? MacroRegions[Index].Code : MacroRegions[Index].Parent);
        if (!wcscmp(Current, Outer))
            return TRUE;
    }
    return FALSE;
}

static BOOL IsAmericanSpelling(LPCWSTR Region)
{
    return !_wcsicmp(Region, L"US") || !_wcsicmp(Region, L"PH") || !_wcsicmp(Region, L"LR");
}

/* The affined group of a region is served by its GB or US variant */
static BOOL HasAffinity(const LANGUAGE_TAG *First, const LANGUAGE_TAG *Second)
{
    LPCWSTR Hub;

    if (_wcsicmp(First->Language, L"en") != 0 ||
        IsAmericanSpelling(First->Region) != IsAmericanSpelling(Second->Region))
    {
        return FALSE;
    }

    Hub = IsAmericanSpelling(First->Region) ? L"US" : L"GB";
    return !_wcsicmp(First->Region, Hub) || !_wcsicmp(Second->Region, Hub);
}

static BOOL IsPreferredRegion(const LANGUAGE_TAG *Tag)
{
    WCHAR Neutral[LOCALE_NAME_MAX_LENGTH], Resolved[LOCALE_NAME_MAX_LENGTH];
    LPCWSTR Region;

    wcscpy(Neutral, Tag->Language);
    if (!ResolveLocaleName(Neutral, Resolved, ARRAYSIZE(Resolved)))
        return FALSE;
    Region = wcsrchr(Resolved, '-');
    return Region && !_wcsicmp(Region + 1, Tag->Region);
}

static double CompareTags(const LANGUAGE_TAG *First, const LANGUAGE_TAG *Second)
{
    BOOL Undetermined;

    if (!_wcsicmp(First->Name, Second->Name))
        return MATCH_EXACT;

    Undetermined = !_wcsicmp(First->Language, L"und") || !_wcsicmp(Second->Language, L"und");
    if (Undetermined)
    {
        if (First->Script[0] && Second->Script[0] && _wcsicmp(First->Script, Second->Script) != 0)
            return MATCH_NONE;
        return MATCH_UNDETERMINED;
    }

    if (_wcsicmp(First->Language, Second->Language) != 0 || _wcsicmp(First->Script, Second->Script) != 0 ||
        !_wcsicmp(First->Language, L"x"))
    {
        return MATCH_NONE;
    }

    if (!_wcsicmp(First->Region, Second->Region))
    {
        if (_wcsicmp(First->Variants, Second->Variants) != 0)
            return MATCH_REGION;
        return MATCH_VARIANT;
    }

    if (!First->Region[0] || !Second->Region[0])
        return MATCH_NEUTRAL;
    if (Encompasses(First->Region, Second->Region) || Encompasses(Second->Region, First->Region))
        return MATCH_MACRO_REGION;
    if (HasAffinity(First, Second))
        return MATCH_ORTHOGRAPHY;
    if (IsPreferredRegion(First) || IsPreferredRegion(Second))
        return MATCH_PREFERRED;
    return MATCH_SIBLING;
}

HRESULT WINAPI GetDistanceOfClosestLanguageInList(LPCWSTR pszLanguage, LPCWSTR pszLanguagesList, WCHAR wchListDelimiter,
                                                  double *pClosestDistance)
{
    WCHAR Name[LOCALE_NAME_MAX_LENGTH];
    LANGUAGE_TAG Candidate, Tag;
    double Closest = MATCH_NONE, Distance;
    LPCWSTR Item = pszLanguagesList;
    SIZE_T Length;

    if (!pClosestDistance)
        return E_INVALIDARG;
    *pClosestDistance = MATCH_NONE;
    if (!pszLanguage || !pszLanguagesList || !ParseTag(pszLanguage, &Candidate))
        return E_INVALIDARG;

    while (*Item && Closest < MATCH_EXACT)
    {
        for (Length = 0; Item[Length] && Item[Length] != wchListDelimiter; Length++)
            ;

        if (Length && Length < ARRAYSIZE(Name))
        {
            CopySubtag(Name, Item, Length);
            if (ParseTag(Name, &Tag))
            {
                Distance = CompareTags(&Candidate, &Tag);
                Closest = max(Closest, Distance);
            }
        }

        Item += Length;
        if (*Item || !wchListDelimiter)
            Item++;
    }

    *pClosestDistance = Closest;
    return Closest > MATCH_NONE ? S_OK : HRESULT_FROM_WIN32(ERROR_NO_MATCH);
}
