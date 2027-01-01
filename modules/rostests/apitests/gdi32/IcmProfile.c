/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test for the color profile and color adjustment functions of gdi32
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

static WCHAR g_Default[MAX_PATH];
static WCHAR g_Copy[MAX_PATH];
static WCHAR g_Broken[MAX_PATH];

/* A file that is there already stays as it is. */
static BOOL WriteBroken(void)
{
    BYTE Zero[256] = { 0 };
    DWORD Written;
    HANDLE File = CreateFileW(g_Broken, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    BOOL Ret;

    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    Ret = WriteFile(File, Zero, sizeof(Zero), &Written, NULL);
    CloseHandle(File);
    if (!Ret)
        DeleteFileW(g_Broken);
    return Ret;
}

static void Test_Profile(void)
{
    WCHAR Path[MAX_PATH];
    CHAR PathA[MAX_PATH];
    DWORD Size;
    HDC hdc = CreateCompatibleDC(NULL), hdc2 = CreateCompatibleDC(NULL);

    ok_int(SetICMProfileW(hdc, g_Copy), TRUE);
    Size = _countof(Path);
    ok_int(GetICMProfileW(hdc, &Size, Path), TRUE);
    ok_wstr(Path, g_Copy);
    ok_int(Size, lstrlenW(g_Copy) + 1);
    Size = _countof(PathA);
    ok_int(GetICMProfileA(hdc, &Size, PathA), TRUE);
    ok_int(Size, lstrlenA(PathA) + 1);

    Size = _countof(Path);
    ok_int(GetICMProfileW(hdc2, &Size, Path), TRUE);
    ok_wstr(Path, g_Default);

    ok_int(SetICMProfileW(hdc, L"C:\\does not exist.icm"), FALSE);
    ok_int(SetICMProfileW(hdc, g_Broken), FALSE);
    Size = _countof(Path);
    ok_int(GetICMProfileW(hdc, &Size, Path), TRUE);
    ok_wstr(Path, g_Copy);

    ok_int(SetICMProfileA(hdc, PathA), TRUE);
    ok_int(SetICMProfileW(hdc, g_Default), TRUE);
    Size = _countof(Path);
    ok_int(GetICMProfileW(hdc, &Size, Path), TRUE);
    ok_wstr(Path, g_Default);

    DeleteDC(hdc);
    DeleteDC(hdc2);
}

typedef struct _ENUM_STATE
{
    int Calls;
    int Stop;
    BOOL FoundDefault;
} ENUM_STATE;

static int CALLBACK EnumProc(LPWSTR Name, LPARAM lParam)
{
    ENUM_STATE *State = (ENUM_STATE *)lParam;

    State->Calls++;
    if (!lstrcmpiW(Name, g_Default))
        State->FoundDefault = TRUE;
    return State->Stop ? 0 : 7;
}

static void Test_Enum(void)
{
    ENUM_STATE State = { 0 };
    HDC hdc = GetDC(NULL);

    ok_int(EnumICMProfilesW(hdc, EnumProc, (LPARAM)&State), 7);
    ok(State.Calls >= 1, "no profile listed\n");
    ok(State.FoundDefault, "sRGB is missing\n");

    memset(&State, 0, sizeof(State));
    State.Stop = 1;
    ok_int(EnumICMProfilesW(hdc, EnumProc, (LPARAM)&State), 0);
    ok_int(State.Calls, 1);
    ReleaseDC(NULL, hdc);
}

static void Test_Colors(void)
{
    static const RGBTRIPLE Triples[4] = { { 0, 0, 0 }, { 255, 255, 255 }, { 0, 0, 255 }, { 100, 150, 200 } };
    struct { WORD Version, Count; PALETTEENTRY Entries[3]; } Log =
        { 0x300, 3, { { 10, 20, 30, 0 }, { 200, 100, 50, PC_NOCOLLAPSE }, { 255, 255, 255, 0 } } };
    PALETTEENTRY Entries[3];
    HPALETTE hpal = CreatePalette((LOGPALETTE *)&Log);
    LOGCOLORSPACEW lcs;
    HCOLORSPACE hcs;
    BYTE Result[4];
    HDC hdc = CreateCompatibleDC(NULL);
    int i;

    ok_int(CheckColorsInGamut(hdc, (void *)Triples, Result, 4), FALSE);

    ok_int(SetICMMode(hdc, ICM_ON), ICM_ON);
    memset(Result, 0xCC, sizeof(Result));
    ok_int(CheckColorsInGamut(hdc, (void *)Triples, Result, 4), TRUE);
    for (i = 0; i < 4; i++)
        ok(Result[i] == 0, "color %d: %u\n", i, Result[i]);

    ok_int(ColorCorrectPalette(hdc, hpal, 0, 3), TRUE);
    ok_int(GetPaletteEntries(hpal, 0, 3, Entries), 3);
    for (i = 0; i < 3; i++)
    {
        ok(abs(Entries[i].peRed - Log.Entries[i].peRed) <= 2 &&
           abs(Entries[i].peGreen - Log.Entries[i].peGreen) <= 2 &&
           abs(Entries[i].peBlue - Log.Entries[i].peBlue) <= 2,
           "entry %d: %u %u %u\n", i, Entries[i].peRed, Entries[i].peGreen, Entries[i].peBlue);
    }
    ok_int(ColorCorrectPalette(hdc, (HPALETTE)hdc, 0, 3), FALSE);

    memset(&lcs, 0, sizeof(lcs));
    lcs.lcsSignature = LCS_SIGNATURE;
    lcs.lcsVersion = 0x400;
    lcs.lcsSize = sizeof(lcs);
    lcs.lcsCSType = LCS_CALIBRATED_RGB;
    lcs.lcsIntent = LCS_GM_GRAPHICS;
    lcs.lcsEndpoints.ciexyzRed.ciexyzX = 0x1A64D8E0;
    lcs.lcsEndpoints.ciexyzRed.ciexyzY = 0x0D9926C0;
    lcs.lcsEndpoints.ciexyzRed.ciexyzZ = 0x013CB000;
    lcs.lcsEndpoints.ciexyzGreen.ciexyzX = 0x16DBD800;
    lcs.lcsEndpoints.ciexyzGreen.ciexyzY = 0x2DC5D680;
    lcs.lcsEndpoints.ciexyzGreen.ciexyzZ = 0x07A19580;
    lcs.lcsEndpoints.ciexyzBlue.ciexyzX = 0x0B8D4FC0;
    lcs.lcsEndpoints.ciexyzBlue.ciexyzY = 0x049F2A80;
    lcs.lcsEndpoints.ciexyzBlue.ciexyzZ = 0x3CD66100;
    lcs.lcsGammaRed = lcs.lcsGammaGreen = lcs.lcsGammaBlue = 0x00010000;
    hcs = CreateColorSpaceW(&lcs);
    ok(hcs != NULL, "CreateColorSpaceW failed\n");
    SetColorSpace(hdc, hcs);
    SetPaletteEntries(hpal, 0, 3, Log.Entries);
    ok_int(ColorCorrectPalette(hdc, hpal, 0, 1), TRUE);
    GetPaletteEntries(hpal, 0, 3, Entries);
    ok(Entries[0].peRed > Log.Entries[0].peRed + 20, "linear red became %u\n", Entries[0].peRed);
    ok_int(Entries[1].peRed, Log.Entries[1].peRed);

    DeleteDC(hdc);
    DeleteColorSpace(hcs);
    DeleteObject(hpal);
}

static void Test_ColorAdjustment(void)
{
    COLORADJUSTMENT ca, ca2;
    HDC hdc = CreateCompatibleDC(NULL);

    memset(&ca, 0xCC, sizeof(ca));
    ok_int(GetColorAdjustment(hdc, &ca), TRUE);
    ok_int(ca.caSize, sizeof(ca));
    ok_int(ca.caFlags, 0);
    ok_int(ca.caIlluminantIndex, ILLUMINANT_DEVICE_DEFAULT);
    ok_int(ca.caRedGamma, 10000);
    ok_int(ca.caGreenGamma, 10000);
    ok_int(ca.caBlueGamma, 10000);
    ok_int(ca.caReferenceBlack, 0);
    ok_int(ca.caReferenceWhite, 10000);
    ok_int(ca.caContrast, 0);
    ok_int(ca.caBrightness, 0);
    ok_int(ca.caColorfulness, 0);
    ok_int(ca.caRedGreenTint, 0);

    ok_int(SaveDC(hdc), 1);
    ca2 = ca;
    ca2.caFlags = CA_NEGATIVE;
    ca2.caContrast = -40;
    ca2.caRedGamma = 20000;
    ok_int(SetColorAdjustment(hdc, &ca2), TRUE);
    memset(&ca, 0, sizeof(ca));
    ok_int(GetColorAdjustment(hdc, &ca), TRUE);
    ok_int(memcmp(&ca, &ca2, sizeof(ca)), 0);
    ok_int(RestoreDC(hdc, 1), TRUE);
    ok_int(GetColorAdjustment(hdc, &ca), TRUE);
    ok_int(ca.caContrast, 0);
    ok_int(ca.caRedGamma, 10000);
    DeleteDC(hdc);

    ok_int(SetColorAdjustment(NULL, &ca2), FALSE);
    ok_int(GetColorAdjustment(NULL, &ca2), FALSE);
}

static void Check_Stretch(int Line, HDC hdc, DWORD *Bits, HDC hdcSrc, int Mode, COLORREF Expected)
{
    BITMAPINFO bmi = { { sizeof(BITMAPINFOHEADER), 2, -2, 1, 32, BI_RGB } };
    DWORD Source[4];
    int Kind, i;

    for (i = 0; i < 4; i++)
        Source[i] = 0x0AC864;
    SetStretchBltMode(hdc, Mode);
    SetBrushOrgEx(hdc, 0, 0, NULL);
    for (Kind = 0; Kind < 2; Kind++)
    {
        memset(Bits, 0x55, 8 * 8 * sizeof(DWORD));
        if (Kind == 0)
            ok_(__FILE__, Line)(StretchBlt(hdc, 0, 0, 8, 8, hdcSrc, 0, 0, 2, 2, SRCCOPY), "StretchBlt failed\n");
        else
            ok_(__FILE__, Line)(StretchDIBits(hdc, 0, 0, 8, 8, 0, 0, 2, 2, Source, &bmi, DIB_RGB_COLORS, SRCCOPY) != 0,
                                "StretchDIBits failed\n");
        GdiFlush();
        for (i = 0; i < 8 * 8; i++)
        {
            COLORREF Color = RGB((Bits[i] >> 16) & 0xFF, (Bits[i] >> 8) & 0xFF, Bits[i] & 0xFF);

            if (abs(GetRValue(Color) - GetRValue(Expected)) > 4 || abs(GetGValue(Color) - GetGValue(Expected)) > 4 ||
                abs(GetBValue(Color) - GetBValue(Expected)) > 4)
            {
                break;
            }
        }
        ok_(__FILE__, Line)(i == 8 * 8, "%s: pixel %d is 0x%08lx, expected color 0x%06lx\n",
                            Kind ? "StretchDIBits" : "StretchBlt", i, i < 8 * 8 ? Bits[i] : 0, Expected);
    }
}

static void Test_AdjustedPixels(void)
{
    BITMAPINFO bmi = { { sizeof(BITMAPINFOHEADER), 8, -8, 1, 32, BI_RGB } };
    const COLORREF Plain = RGB(0x0A, 0xC8, 0x64), Negative = RGB(0xF5, 0x37, 0x9B);
    HDC hdc = CreateCompatibleDC(NULL), hdcSrc = CreateCompatibleDC(NULL);
    DWORD *Bits = NULL, *SourceBits = NULL;
    HBITMAP hbm, hbmSrc;
    COLORADJUSTMENT ca;
    int i;

    hbm = CreateDIBSection(NULL, &bmi, DIB_RGB_COLORS, (void **)&Bits, NULL, 0);
    hbmSrc = CreateDIBSection(NULL, &bmi, DIB_RGB_COLORS, (void **)&SourceBits, NULL, 0);
    if (!Bits || !SourceBits)
    {
        skip("no DIB section\n");
        goto Cleanup;
    }
    hbm = SelectObject(hdc, hbm);
    hbmSrc = SelectObject(hdcSrc, hbmSrc);
    for (i = 0; i < 8 * 8; i++)
        SourceBits[i] = 0x0AC864;

    Check_Stretch(__LINE__, hdc, Bits, hdcSrc, HALFTONE, Plain);
    ok_int(SaveDC(hdc), 1);
    ok_int(GetColorAdjustment(hdc, &ca), TRUE);
    ca.caFlags = CA_NEGATIVE;
    ok_int(SetColorAdjustment(hdc, &ca), TRUE);
    Check_Stretch(__LINE__, hdc, Bits, hdcSrc, HALFTONE, Negative);
    Check_Stretch(__LINE__, hdc, Bits, hdcSrc, COLORONCOLOR, Plain);
    ok_int(RestoreDC(hdc, 1), TRUE);
    Check_Stretch(__LINE__, hdc, Bits, hdcSrc, HALFTONE, Plain);
    hbm = SelectObject(hdc, hbm);
    hbmSrc = SelectObject(hdcSrc, hbmSrc);

Cleanup:
    DeleteObject(hbm);
    DeleteObject(hbmSrc);
    DeleteDC(hdc);
    DeleteDC(hdcSrc);
}

static int CALLBACK FindAdjustment(HDC hdc, HANDLETABLE *Table, const ENHMETARECORD *Record, int Count, LPARAM lParam)
{
    if (Record->iType == EMR_SETCOLORADJUSTMENT)
        *(COLORADJUSTMENT *)lParam = ((const EMRSETCOLORADJUSTMENT *)Record)->ColorAdjustment;
    return 1;
}

static void Test_MetafileAdjustment(void)
{
    COLORADJUSTMENT ca, Found;
    HDC hdc = CreateCompatibleDC(NULL), hdcMeta;
    HENHMETAFILE hemf;

    GetColorAdjustment(hdc, &ca);
    DeleteDC(hdc);
    ca.caBrightness = 33;
    memset(&Found, 0, sizeof(Found));

    hdcMeta = CreateEnhMetaFileW(NULL, NULL, NULL, NULL);
    ok_int(SetColorAdjustment(hdcMeta, &ca), TRUE);
    hemf = CloseEnhMetaFile(hdcMeta);
    EnumEnhMetaFile(NULL, hemf, FindAdjustment, &Found, NULL);
    ok_int(Found.caBrightness, 33);
    DeleteEnhMetaFile(hemf);
}

static void Test_RegKey(void)
{
    SetLastError(0xdeadbeef);
    ok_int(UpdateICMRegKeyW(1, NULL, g_Default, ICM_QUERYPROFILE), FALSE);
    ok_int(UpdateICMRegKeyW(0, NULL, NULL, ICM_QUERYPROFILE), FALSE);
    ok_int(UpdateICMRegKeyW(0, NULL, g_Copy, ICM_QUERYPROFILE), FALSE);
    ok_int(UpdateICMRegKeyW(0, NULL, g_Broken, ICM_ADDPROFILE), FALSE);
}

static void Test_CharacterPlacement(void)
{
    static const WCHAR Text[] = L"one two six";
    GCP_RESULTSW Results;
    WCHAR Out[16];
    INT Dx[16], Plain[16], Caret[16], Sum, i, Limit;
    HDC hdc = CreateCompatibleDC(NULL);
    DWORD Ret;

    memset(&Results, 0, sizeof(Results));
    Results.lStructSize = sizeof(Results);
    Results.lpDx = Plain;
    Results.nGlyphs = 16;
    Ret = GetCharacterPlacementW(hdc, Text, 11, 0, &Results, 0);
    ok(Ret != 0, "failed\n");
    ok_int(Results.nMaxFit, 11);
    for (Sum = i = 0; i < 11; i++)
        Sum += Plain[i];
    ok_int(LOWORD(Ret), Sum);

    Limit = Plain[0] + Plain[1] + Plain[2] + Plain[3] + Plain[4];
    Results.lpDx = Dx;
    Results.lpCaretPos = Caret;
    Results.lpOutString = Out;
    Results.nGlyphs = 16;
    Ret = GetCharacterPlacementW(hdc, Text, 11, Limit, &Results, GCP_MAXEXTENT);
    ok_int(LOWORD(Ret), Limit);
    ok_int(Results.nGlyphs, 5);
    ok_int(Results.nMaxFit, 5);

    Results.nGlyphs = 16;
    Ret = GetCharacterPlacementW(hdc, Text, 11, Limit - 1, &Results, GCP_MAXEXTENT);
    ok_int(LOWORD(Ret), Limit - Plain[4]);
    ok_int(Results.nMaxFit, 4);

    Results.nGlyphs = 16;
    Ret = GetCharacterPlacementW(hdc, Text, 11, Sum + 25, &Results, GCP_MAXEXTENT | GCP_JUSTIFY);
    ok_int(LOWORD(Ret), Sum + 25);
    ok_int(Results.nMaxFit, 11);
    for (Limit = i = 0; i < 11; i++)
        Limit += Dx[i];
    ok_int(Limit, Sum + 25);
    ok_int(Caret[10] + Dx[10], Sum + 25);

    Results.nGlyphs = 16;
    ok_int(GetCharacterPlacementW(hdc, L"   ", 3, 1000, &Results, GCP_MAXEXTENT | GCP_JUSTIFY), 0);
    DeleteDC(hdc);
}

START_TEST(IcmProfile)
{
    WCHAR Temp[MAX_PATH], Directory[MAX_PATH];
    DWORD Size = _countof(g_Default), Length;
    WIN32_FILE_ATTRIBUTE_DATA Data;
    BOOL Copied, Written;
    HDC hdc = CreateCompatibleDC(NULL);

    ok_int(GetICMProfileW(hdc, &Size, g_Default), TRUE);
    DeleteDC(hdc);

    Test_ColorAdjustment();
    Test_AdjustedPixels();
    Test_MetafileAdjustment();
    Test_CharacterPlacement();

    /* All files are in a new directory of this run. */
    Length = GetTempPathW(_countof(Temp), Temp);
    if (!Length || Length > _countof(Temp) - 60)
    {
        skip("no usable temporary path\n");
        return;
    }
    _snwprintf(Directory, _countof(Directory), L"%slntprofile-%lx-%lx", Temp, GetCurrentProcessId(), GetTickCount());
    if (!CreateDirectoryW(Directory, NULL))
    {
        skip("no new directory, error %lu\n", GetLastError());
        return;
    }
    _snwprintf(g_Copy, _countof(g_Copy), L"%s\\profile.icm", Directory);
    _snwprintf(g_Broken, _countof(g_Broken), L"%s\\broken.icm", Directory);

    Written = WriteBroken();
    Copied = CopyFileW(g_Default, g_Copy, TRUE);
    if (Written && Copied)
    {
        ok(!CopyFileW(g_Default, g_Broken, TRUE) && !WriteBroken(), "a file was overwritten\n");
        ok(GetFileAttributesExW(g_Broken, GetFileExInfoStandard, &Data) && Data.nFileSizeLow == 256, "the file changed\n");
        Test_Profile();
        Test_Enum();
        Test_Colors();
        Test_RegKey();
    }
    else
    {
        skip("profile files are not available, error %lu\n", GetLastError());
    }

    if (Copied)
        ok(DeleteFileW(g_Copy), "error %lu\n", GetLastError());
    if (Written)
        ok(DeleteFileW(g_Broken), "error %lu\n", GetLastError());
    ok(RemoveDirectoryW(Directory), "error %lu\n", GetLastError());
}
