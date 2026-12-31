/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     An uninstallation leaves the INI keys that the package did not write
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "package.h"

#define PRODUCT_CODE L"{0C6E5B1D-7A34-4F0B-9D52-8E1F6A2B7C40}"

#define INI_VALUE(Id, File) \
    L"INSERT INTO `IniFile` (`IniFile`, `FileName`, `DirProperty`, `Section`, `Key`, `Value`, `Action`, `Component_`) VALUES ('" Id L"', '" File L"', 'APPDIR', 'shared', 'product', 'yes', 0, 'ini')"

static const PCWSTR Queries[] =
{
    PACKAGE_BASE_TABLES(L"msi_apitest inivalues", PRODUCT_CODE),
    PACKAGE_COMPONENT(L"ini", L"{0C6E5B1D-7A34-4F0B-9D52-8E1F6A2B7C41}", L""),
    L"CREATE TABLE `IniFile` (`IniFile` CHAR(72) NOT NULL, `FileName` CHAR(255) NOT NULL LOCALIZABLE, `DirProperty` CHAR(72), `Section` CHAR(96) NOT NULL LOCALIZABLE, `Key` CHAR(128) NOT NULL LOCALIZABLE, `Value` CHAR(255) NOT NULL LOCALIZABLE, `Action` SHORT NOT NULL, `Component_` CHAR(72) NOT NULL PRIMARY KEY `IniFile`)",
    INI_VALUE(L"one", L"user.ini"),
    INI_VALUE(L"two", L"line.ini"),
    INI_VALUE(L"three", L"product.ini"),
    PACKAGE_ACTION(L"RemoveIniValues", L"540"),
    PACKAGE_ACTION(L"WriteIniValues", L"550"),
};

static void
CheckValue(PCWSTR Path, PCWSTR Key, PCWSTR Expected)
{
    WCHAR Value[32];

    GetPrivateProfileStringW(L"shared", Key, L"", Value, _countof(Value), Path);
    ok(!wcscmp(Value, Expected), "%ls of %ls is '%ls', expected '%ls'\n", Key, Path, Value, Expected);
}

START_TEST(inivalues)
{
    WCHAR Root[MAX_PATH], App[MAX_PATH], Package[MAX_PATH], User[MAX_PATH], Line[MAX_PATH], Product[MAX_PATH];
    WCHAR Command[MAX_PATH + 32], Lines[64];
    INSTALLUILEVEL Level;

    if (!CreateTestRoot(Root, _countof(Root), L"msi_inivalues"))
    {
        skip("Cannot create the test folder, error %lu\n", GetLastError());
        return;
    }
    StringCchPrintfW(App, _countof(App), L"%lsapp", Root);
    StringCchPrintfW(Package, _countof(Package), L"%lspackage.msi", Root);
    StringCchPrintfW(User, _countof(User), L"%ls\\user.ini", App);
    StringCchPrintfW(Line, _countof(Line), L"%ls\\line.ini", App);
    StringCchPrintfW(Product, _countof(Product), L"%ls\\product.ini", App);
    StringCchPrintfW(Command, _countof(Command), L"TARGETDIR=\"%ls\"", Root);
    CreateDirectoryW(App, NULL);
    ok(CreateTestPackage(Package, Queries, _countof(Queries), L"{0C6E5B1D-7A34-4F0B-9D52-8E1F6A2B7C42}"),
       "Cannot create the package\n");

    Level = MsiSetInternalUI(INSTALLUILEVEL_NONE, NULL);
    ok_int(MsiInstallProductW(Package, Command), ERROR_SUCCESS);
    CheckValue(User, L"product", L"yes");
    CheckValue(Line, L"product", L"yes");
    CheckValue(Product, L"product", L"yes");

    /* What the user adds to the same section belongs to the user */
    ok(WritePrivateProfileStringW(L"shared", L"a key of the user", L"mine", User), "error %lu\n", GetLastError());
    ok(WriteTestFile(Line, "[shared]\r\nproduct=yes\r\na line without a value\r\n"), "error %lu\n", GetLastError());

    ok_int(MsiConfigureProductW(PRODUCT_CODE, 0, INSTALLSTATE_ABSENT), ERROR_SUCCESS);
    CheckValue(User, L"product", L"");
    CheckValue(User, L"a key of the user", L"mine");
    CheckValue(Line, L"product", L"");
    GetPrivateProfileSectionW(L"shared", Lines, _countof(Lines), Line);
    ok(!wcscmp(Lines, L"a line without a value"), "The section holds '%ls'\n", Lines);
    ok(GetFileAttributesW(Product) == INVALID_FILE_ATTRIBUTES, "The file of the product is still there\n");

    MsiSetInternalUI(Level, NULL);
    DeleteFileW(User);
    DeleteFileW(Line);
    DeleteFileW(Product);
    DeleteFileW(Package);
    RemoveDirectoryW(App);
    RemoveDirectoryW(Root);
}
