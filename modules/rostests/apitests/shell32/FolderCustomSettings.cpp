/*
 * PROJECT:     LiberNT API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for SHGetSetFolderCustomSettings
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "shelltest.h"

typedef HRESULT (WINAPI *FN_SHGetSetFolderCustomSettings)(LPSHFOLDERCUSTOMSETTINGSW, PCWSTR, DWORD);

static const CLSID TestClass = { 0x5b1f4a60, 0x7d6e, 0x4f0b, { 0x9a, 0x11, 0x20, 0x31, 0x42, 0x53, 0x64, 0x75 } };

START_TEST(FolderCustomSettings)
{
    WCHAR Folder[MAX_PATH], Ini[MAX_PATH], Icon[MAX_PATH], Tip[MAX_PATH], Logo[MAX_PATH], Small[4], Unique[40];
    WCHAR IconText[] = L"C:\\icons\\test.ico", TipText[] = L"A tip \x03A9 text", OtherTip[] = L"Second", LogoText[] = L"C:\\logo.bmp";
    SHFOLDERCUSTOMSETTINGSW Settings;
    CLSID Class;
    DWORD Attributes;
    HRESULT hr;
    FN_SHGetSetFolderCustomSettings pSHGetSetFolderCustomSettings = (FN_SHGetSetFolderCustomSettings)
        GetProcAddress(GetModuleHandleW(L"shell32.dll"), "SHGetSetFolderCustomSettings");

    if (!pSHGetSetFolderCustomSettings)
    {
        skip("SHGetSetFolderCustomSettings is missing\n");
        return;
    }
    /* Only a folder that this run makes itself is used and removed */
    if (!GetTempPathW(_countof(Folder), Folder) || FAILED(CoCreateGuid(&Class)) ||
        !StringFromGUID2(Class, Unique, _countof(Unique)) || !PathAppendW(Folder, Unique) || !CreateDirectoryW(Folder, NULL))
    {
        ok(FALSE, "No folder for the test, error %lu\n", GetLastError());
        return;
    }
    PathCombineW(Ini, Folder, L"desktop.ini");

    ZeroMemory(&Settings, sizeof(Settings));
    Settings.dwSize = sizeof(Settings);
    Settings.dwMask = FCSM_ICONFILE | FCSM_INFOTIP | FCSM_CLSID | FCSM_LOGO;
    Settings.pszIconFile = IconText;
    Settings.iIconIndex = 3;
    Settings.pszInfoTip = TipText;
    Settings.pszLogo = LogoText;
    Class = TestClass;
    Settings.pclsid = &Class;
    hr = pSHGetSetFolderCustomSettings(&Settings, Folder, FCS_FORCEWRITE);
    ok_hex(hr, S_OK);

    Attributes = GetFileAttributesW(Ini);
    ok(Attributes != INVALID_FILE_ATTRIBUTES, "desktop.ini is missing\n");
    ok((Attributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) == (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM),
       "Attributes 0x%lx\n", Attributes);
    ok(PathIsSystemFolderW(Folder, 0), "The folder is not marked\n");

    ZeroMemory(&Settings, sizeof(Settings));
    Settings.dwSize = sizeof(Settings);
    Settings.dwMask = FCSM_ICONFILE | FCSM_INFOTIP | FCSM_CLSID | FCSM_LOGO;
    Settings.pszIconFile = Icon;
    Settings.cchIconFile = _countof(Icon);
    Settings.pszInfoTip = Tip;
    Settings.cchInfoTip = _countof(Tip);
    Settings.pszLogo = Logo;
    Settings.cchLogo = _countof(Logo);
    Class = CLSID_NULL;
    Settings.pclsid = &Class;
    Icon[0] = Tip[0] = Logo[0] = UNICODE_NULL;
    hr = pSHGetSetFolderCustomSettings(&Settings, Folder, FCS_READ);
    ok_hex(hr, S_OK);
    ok_wstr(Icon, IconText);
    ok_int(Settings.iIconIndex, 3);
    ok_wstr(Tip, TipText);
    ok_wstr(Logo, LogoText);
    ok(IsEqualGUID(Class, TestClass), "Wrong class %s\n", wine_dbgstr_guid(&Class));

    /* FCS_WRITE keeps a text that is already there, FCS_FORCEWRITE replaces it */
    Settings.dwMask = FCSM_INFOTIP;
    Settings.pszInfoTip = OtherTip;
    Settings.cchInfoTip = 0;
    hr = pSHGetSetFolderCustomSettings(&Settings, Folder, FCS_WRITE);
    ok_hex(hr, S_OK);
    Settings.dwMask = FCSM_INFOTIP;
    Settings.pszInfoTip = Tip;
    Settings.cchInfoTip = _countof(Tip);
    hr = pSHGetSetFolderCustomSettings(&Settings, Folder, FCS_READ);
    ok_hex(hr, S_OK);
    ok_wstr(Tip, TipText);

    Settings.dwMask = FCSM_INFOTIP;
    Settings.pszInfoTip = OtherTip;
    Settings.cchInfoTip = 0;
    hr = pSHGetSetFolderCustomSettings(&Settings, Folder, FCS_FORCEWRITE);
    ok_hex(hr, S_OK);
    Settings.dwMask = FCSM_INFOTIP;
    Settings.pszInfoTip = Tip;
    Settings.cchInfoTip = _countof(Tip);
    hr = pSHGetSetFolderCustomSettings(&Settings, Folder, FCS_READ);
    ok_hex(hr, S_OK);
    ok_wstr(Tip, OtherTip);

    Settings.dwMask = FCSM_INFOTIP;
    Settings.pszInfoTip = Small;
    Settings.cchInfoTip = _countof(Small);
    hr = pSHGetSetFolderCustomSettings(&Settings, Folder, FCS_READ);
    ok(FAILED(hr), "A short buffer gave 0x%lx\n", hr);

    SetFileAttributesW(Ini, FILE_ATTRIBUTE_NORMAL);
    DeleteFileW(Ini);
    SetFileAttributesW(Folder, FILE_ATTRIBUTE_NORMAL);
    ok(RemoveDirectoryW(Folder), "RemoveDirectoryW failed with %lu\n", GetLastError());

    Settings.dwMask = FCSM_INFOTIP;
    hr = pSHGetSetFolderCustomSettings(&Settings, Folder, FCS_READ);
    ok(FAILED(hr), "A missing folder gave 0x%lx\n", hr);
}
