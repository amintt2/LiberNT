/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test transforms, profile elements and settings of mscms and the functions of icm32
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <wingdi.h>
#include <winuser.h>
#include <icm.h>

#define TEST_TAG 0x6c6e7430
#define TEST_SPACE 0x4c4e5431

static DWORD Swap(DWORD Value)
{
    return Value >> 24 | (Value >> 8 & 0xff00) | (Value << 8 & 0xff0000) | Value << 24;
}

/* The primaries of Adobe RGB */
static void InitWideSpace(LOGCOLORSPACEW *Space)
{
    static const double Xyz[9] = { 0.5767, 0.2973, 0.0270, 0.1856, 0.6274, 0.0707, 0.1882, 0.0753, 0.9911 };
    LONG *Values = (LONG *)&Space->lcsEndpoints;
    UINT i;

    ZeroMemory(Space, sizeof(*Space));
    Space->lcsSignature = LCS_SIGNATURE;
    Space->lcsVersion = 0x400;
    Space->lcsSize = sizeof(*Space);
    Space->lcsCSType = LCS_CALIBRATED_RGB;
    Space->lcsIntent = LCS_GM_GRAPHICS;
    for (i = 0; i < ARRAYSIZE(Xyz); i++)
        Values[i] = (LONG)(Xyz[i] * 1073741824.0);
    Space->lcsGammaRed = Space->lcsGammaGreen = Space->lcsGammaBlue = 0x23333;
}

static BYTE *CreateProfileData(BOOL Wide)
{
    LOGCOLORSPACEW Space;
    BYTE *Data = NULL;
    BOOL Result;

    InitWideSpace(&Space);
    if (!Wide)
        Space.lcsCSType = LCS_sRGB;
    Result = CreateProfileFromLogColorSpaceW(&Space, &Data);
    ok(Result && Data, "Wide %d: error %lu\n", Wide, GetLastError());
    return Data;
}

static HPROFILE OpenMemory(BYTE *Data, DWORD Access)
{
    PROFILE Profile = { PROFILE_MEMBUFFER, Data, Swap(*(DWORD *)Data) };

    return OpenColorProfileW(&Profile, Access, 0, OPEN_EXISTING);
}

static void Test_Transforms(BYTE *WideData, BYTE *SmallData)
{
    HPROFILE Profiles[2] = { OpenMemory(WideData, PROFILE_READ), OpenMemory(SmallData, PROFILE_READ) };
    DWORD Intents[2] = { INTENT_RELATIVE_COLORIMETRIC, INTENT_RELATIVE_COLORIMETRIC };
    BYTE Source[16], Target[16], Quads[4] = { 0x80, 0x80, 0x80, 0x7e }, Results[2], *Link = NULL;
    COLOR Colors[2];
    HTRANSFORM Transform;
    BOOL Result;
    UINT i;

    ok(Profiles[0] && Profiles[1], "The new profiles do not open\n");
    Transform = CreateMultiProfileTransform(Profiles, 2, Intents, 2, ENABLE_GAMUT_CHECKING, INDEX_DONT_CARE);
    ok(Transform != NULL, "error %lu\n", GetLastError());
    if (!Transform)
        return;

    /* Rows of two pixels end with two bytes of padding when the stride is 0. */
    for (i = 0; i < sizeof(Source); i++)
        Source[i] = i % 8 < 6 ? 0x80 : 0;
    FillMemory(Target, sizeof(Target), 0xee);
    Result = TranslateBitmapBits(Transform, Source, BM_RGBTRIPLETS, 2, 2, 0, Target, BM_RGBTRIPLETS, 0, NULL, 0);
    ok(Result, "error %lu\n", GetLastError());
    for (i = 0; i < 6; i++)
        ok(Target[8 + i] >= 0x7c && Target[8 + i] <= 0x84, "Byte %u of the second row is %#x\n", i, Target[8 + i]);

    Result = TranslateBitmapBits(Transform, Quads, BM_xRGBQUADS, 1, 1, 0, Quads, BM_xBGRQUADS, 0, NULL, 0);
    ok(Result, "error %lu\n", GetLastError());
    ok(Quads[3] == 0x7e, "The fourth byte became %#x\n", Quads[3]);

    SetLastError(0xdeadbeef);
    Result = TranslateBitmapBits(Transform, Source, BM_KYMCQUADS, 1, 1, 0, Target, BM_RGBTRIPLETS, 0, NULL, 0);
    ok(!Result, "CMYK pixels went through an RGB transform\n");

    ZeroMemory(Colors, sizeof(Colors));
    Colors[0].rgb.red = Colors[0].rgb.green = Colors[0].rgb.blue = 0x8000;
    Colors[1].rgb.green = 0xffff;
    FillMemory(Results, sizeof(Results), 0xee);
    Result = CheckColors(Transform, Colors, 2, COLOR_RGB, Results);
    ok(Result, "error %lu\n", GetLastError());
    ok(Results[0] == 0, "gray: %u\n", Results[0]);
    ok(Results[1] != 0 && Results[1] != 0xee, "green: %u\n", Results[1]);

    Result = WcsTranslateColors(Transform, 1, 3, COLOR_BYTE, 3, Source, 3, COLOR_BYTE, 3, Target);
    ok(!Result, "WcsTranslateColors took an ICC transform\n");
    ok(GetCMMInfo(Transform, CMM_IDENT) != 0, "no identity\n");
    ok(DeleteColorTransform(Transform), "error %lu\n", GetLastError());

    Result = CreateDeviceLinkProfile(Profiles, 2, Intents, 2, 0, &Link, INDEX_DONT_CARE);
    ok(Result && Link, "error %lu\n", GetLastError());
    if (Result && Link)
    {
        ok(((PROFILEHEADER *)Link)->phClass == Swap(CLASS_LINK), "class %#lx\n", Swap(((PROFILEHEADER *)Link)->phClass));
        GlobalFree(Link);
    }
    CloseColorProfile(Profiles[0]);
    CloseColorProfile(Profiles[1]);
}

static void Test_Elements(BYTE *Data)
{
    HPROFILE Profile = OpenMemory(Data, PROFILE_READWRITE);
    BYTE Text[8] = "ABCDEFG", Buffer[16];
    DWORD Size, Count = 0, NewCount = 0;
    BOOL Result, Reference = FALSE, Present = TRUE;

    ok(GetCountColorProfileElements(Profile, &Count), "error %lu\n", GetLastError());
    Result = SetColorProfileElementSize(Profile, TEST_TAG, sizeof(Text));
    ok(Result, "error %lu\n", GetLastError());
    GetCountColorProfileElements(Profile, &NewCount);
    ok(NewCount == Count + 1, "%lu elements, before %lu\n", NewCount, Count);
    Size = sizeof(Text);
    ok(SetColorProfileElement(Profile, TEST_TAG, 0, &Size, Text), "error %lu\n", GetLastError());
    ok(SetColorProfileElementReference(Profile, TEST_TAG + 1, TEST_TAG), "error %lu\n", GetLastError());
    ok(!SetColorProfileElementReference(Profile, TEST_TAG + 1, TEST_TAG), "The tag was created twice\n");
    Size = sizeof(Buffer);
    Result = GetColorProfileElement(Profile, TEST_TAG + 1, 0, &Size, Buffer, &Reference);
    ok(Result && Size == sizeof(Text) && !memcmp(Buffer, Text, sizeof(Text)), "size %lu\n", Size);
    ok(Reference, "The tag is no reference\n");

    ok(SetColorProfileElementSize(Profile, TEST_TAG, 0), "error %lu\n", GetLastError());
    ok(IsColorProfileTagPresent(Profile, TEST_TAG, &Present) && !Present, "The tag is still there\n");
    ok(IsColorProfileTagPresent(Profile, TEST_TAG + 1, &Present) && Present, "The other tag is gone\n");
    CloseColorProfile(Profile);
}

static void Test_PostScript(BYTE *Data)
{
    HPROFILE Profile = OpenMemory(Data, PROFILE_READ);
    DWORD Size = 0;
    BOOL Binary = FALSE;
    BYTE *Text;

    ok(GetPS2ColorSpaceArray(Profile, INTENT_PERCEPTUAL, CSA_ABC, NULL, &Size, &Binary), "error %lu\n", GetLastError());
    ok(Size > 100, "size %lu\n", Size);
    Text = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Size + 1);
    ok(GetPS2ColorSpaceArray(Profile, INTENT_PERCEPTUAL, CSA_ABC, Text, &Size, &Binary), "error %lu\n", GetLastError());
    ok(!Binary && strstr((char *)Text, "CIEBased") != NULL, "no color space\n");
    HeapFree(GetProcessHeap(), 0, Text);
    Size = 0;
    ok(GetPS2ColorRenderingDictionary(Profile, INTENT_PERCEPTUAL, NULL, &Size, &Binary) && Size, "error %lu\n", GetLastError());
    CloseColorProfile(Profile);
}

static void Test_Settings(void)
{
    static const WCHAR Device[] = L"LiberNT test printer";
    DWORD Intent, OldIntent;
    BOOL PerUser = 2, HadIntent;
    WCHAR Path[MAX_PATH];
    DWORD Size = sizeof(Path);

    HadIntent = WcsGetDefaultRenderingIntent(WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER, &OldIntent);
    ok(WcsSetDefaultRenderingIntent(WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER, INTENT_SATURATION), "error %lu\n", GetLastError());
    Intent = 99;
    ok(WcsGetDefaultRenderingIntent(WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER, &Intent), "error %lu\n", GetLastError());
    ok(Intent == INTENT_SATURATION, "intent %lu\n", Intent);
    ok(!WcsSetDefaultRenderingIntent(WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER, 77), "Intent 77 was accepted\n");
    ok(WcsSetDefaultRenderingIntent(WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER, MAXDWORD), "error %lu\n", GetLastError());
    ok(!WcsGetDefaultRenderingIntent(WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER, &Intent), "The setting is still there\n");
    if (HadIntent)
        WcsSetDefaultRenderingIntent(WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER, OldIntent);

    ok(!WcsGetUsePerUserProfiles(NULL, CLASS_PRINTER, &PerUser), "No device was accepted\n");
    if (WcsSetUsePerUserProfiles(Device, CLASS_PRINTER, TRUE))
    {
        ok(WcsGetUsePerUserProfiles(Device, CLASS_PRINTER, &PerUser) && PerUser == TRUE, "%d\n", PerUser);
        ok(WcsSetUsePerUserProfiles(Device, CLASS_PRINTER, FALSE), "error %lu\n", GetLastError());
        ok(WcsGetUsePerUserProfiles(Device, CLASS_PRINTER, &PerUser) && !PerUser, "%d\n", PerUser);
    }
    else
        skip("The device has to exist here: error %lu\n", GetLastError());

    ok(!GetStandardColorSpaceProfileW(NULL, TEST_SPACE, Path, &Size), "The test space is registered already\n");
    ok(!SetStandardColorSpaceProfileW(NULL, TEST_SPACE, (PWSTR)L"no such profile.icm"), "A missing profile was registered\n");
    ok(SetStandardColorSpaceProfileW(NULL, TEST_SPACE, (PWSTR)L"sRGB Color Space Profile.icm"), "error %lu\n", GetLastError());
    Size = sizeof(Path);
    ok(GetStandardColorSpaceProfileW(NULL, TEST_SPACE, Path, &Size), "error %lu\n", GetLastError());
    ok(GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES, "%ls does not exist\n", Path);
    WcsSetDefaultColorProfile(WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER, NULL, CPT_ICC, CPST_NONE, TEST_SPACE, NULL);
}

static void Test_Icm32(BYTE *WideData, BYTE *SmallData)
{
    HCMTRANSFORM (WINAPI *pCMCreateTransformExtW)(LPLOGCOLORSPACEW, LPDEVCHARACTER, LPDEVCHARACTER, DWORD);
    BOOL (WINAPI *pCMTranslateRGB)(HCMTRANSFORM, COLORREF, LPCOLORREF, DWORD);
    BOOL (WINAPI *pCMDeleteTransform)(HCMTRANSFORM);
    BOOL (WINAPI *pCMCreateProfileW)(LPLOGCOLORSPACEW, LPDEVCHARACTER *);
    DWORD (WINAPI *pCMGetInfo)(DWORD);
    HMODULE Module = LoadLibraryW(L"icm32.dll");
    LPDEVCHARACTER Data = NULL;
    LOGCOLORSPACEW Space;
    HCMTRANSFORM Transform;
    COLORREF Color = 0;
    WCHAR Name[80];

    ok(Module != NULL, "icm32.dll: error %lu\n", GetLastError());
    if (!Module)
        return;
    pCMCreateTransformExtW = (void *)GetProcAddress(Module, "CMCreateTransformExtW");
    pCMTranslateRGB = (void *)GetProcAddress(Module, "CMTranslateRGB");
    pCMDeleteTransform = (void *)GetProcAddress(Module, "CMDeleteTransform");
    pCMCreateProfileW = (void *)GetProcAddress(Module, "CMCreateProfileW");
    pCMGetInfo = (void *)GetProcAddress(Module, "CMGetInfo");
    if (!pCMCreateTransformExtW || !pCMTranslateRGB || !pCMDeleteTransform || !pCMGetInfo)
    {
        ok(0, "Functions are missing\n");
        FreeLibrary(Module);
        return;
    }

    InitWideSpace(&Space);
    Transform = pCMCreateTransformExtW(&Space, SmallData, NULL, 0);
    ok((ULONG_PTR)Transform >= 256 && (ULONG_PTR)Transform <= 65535, "transform %p, error %lu\n", Transform, GetLastError());
    ok(pCMTranslateRGB(Transform, RGB(255, 255, 255), &Color, CMS_FORWARD), "error %lu\n", GetLastError());
    ok(GetRValue(Color) >= 253 && GetGValue(Color) >= 253 && GetBValue(Color) >= 253, "white became %#lx\n", Color);
    ok(pCMTranslateRGB(Transform, RGB(200, 100, 50), &Color, CMS_FORWARD), "error %lu\n", GetLastError());
    ok(GetRValue(Color) > 203, "red became %u\n", GetRValue(Color));
    ok(pCMDeleteTransform(Transform), "error %lu\n", GetLastError());
    ok(pCMGetInfo(CMM_IDENT) != 0, "no identity\n");
    ok(LoadStringW(Module, pCMGetInfo(CMM_DESCRIPTION), Name, ARRAYSIZE(Name)) > 0, "no description\n");
    if (pCMCreateProfileW)
    {
        SetLastError(0xdeadbeef);
        ok(!pCMCreateProfileW(&Space, &Data) && GetLastError() == ERROR_NOT_SUPPORTED, "error %lu\n", GetLastError());
    }
    FreeLibrary(Module);
}

START_TEST(ColorTransforms)
{
    BYTE *Wide = CreateProfileData(TRUE), *Small = CreateProfileData(FALSE);

    if (Wide && Small)
    {
        Test_Transforms(Wide, Small);
        Test_Elements(Small);
        Test_PostScript(Small);
        Test_Icm32(Wide, Small);
    }
    Test_Settings();
    GlobalFree(Wide);
    GlobalFree(Small);
}
