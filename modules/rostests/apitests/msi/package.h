/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Small packages for the installation tests
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <apitest.h>
#include <windows.h>
#include <msi.h>
#include <msidefs.h>
#include <msiquery.h>
#include <strsafe.h>

/* The tables and actions that every package here has. TARGETDIR is given on the command line. */
#define PACKAGE_BASE_TABLES(Name, ProductCode) \
    L"CREATE TABLE `Property` (`Property` CHAR(72) NOT NULL, `Value` CHAR(0) NOT NULL PRIMARY KEY `Property`)", \
    L"INSERT INTO `Property` (`Property`, `Value`) VALUES ('ProductName', '" Name L"')", \
    L"INSERT INTO `Property` (`Property`, `Value`) VALUES ('ProductVersion', '1.0.0')", \
    L"INSERT INTO `Property` (`Property`, `Value`) VALUES ('ProductLanguage', '1033')", \
    L"INSERT INTO `Property` (`Property`, `Value`) VALUES ('Manufacturer', 'LiberNT')", \
    L"INSERT INTO `Property` (`Property`, `Value`) VALUES ('ProductCode', '" ProductCode L"')", \
    L"CREATE TABLE `Directory` (`Directory` CHAR(72) NOT NULL, `Directory_Parent` CHAR(72), `DefaultDir` CHAR(255) NOT NULL LOCALIZABLE PRIMARY KEY `Directory`)", \
    L"INSERT INTO `Directory` (`Directory`, `Directory_Parent`, `DefaultDir`) VALUES ('TARGETDIR', '', 'SourceDir')", \
    L"INSERT INTO `Directory` (`Directory`, `Directory_Parent`, `DefaultDir`) VALUES ('APPDIR', 'TARGETDIR', 'app:.')", \
    L"CREATE TABLE `Feature` (`Feature` CHAR(38) NOT NULL, `Feature_Parent` CHAR(38), `Title` CHAR(64), `Description` CHAR(255), `Display` SHORT, `Level` SHORT NOT NULL, `Directory_` CHAR(72), `Attributes` SHORT NOT NULL PRIMARY KEY `Feature`)", \
    L"INSERT INTO `Feature` (`Feature`, `Feature_Parent`, `Title`, `Description`, `Display`, `Level`, `Directory_`, `Attributes`) VALUES ('main', '', '', '', 0, 1, '', 0)", \
    L"CREATE TABLE `Component` (`Component` CHAR(72) NOT NULL, `ComponentId` CHAR(38), `Directory_` CHAR(72) NOT NULL, `Attributes` SHORT NOT NULL, `Condition` CHAR(255), `KeyPath` CHAR(72) PRIMARY KEY `Component`)", \
    L"CREATE TABLE `FeatureComponents` (`Feature_` CHAR(38) NOT NULL, `Component_` CHAR(72) NOT NULL PRIMARY KEY `Feature_`, `Component_`)", \
    L"CREATE TABLE `File` (`File` CHAR(72) NOT NULL, `Component_` CHAR(72) NOT NULL, `FileName` CHAR(255) NOT NULL LOCALIZABLE, `FileSize` LONG NOT NULL, `Version` CHAR(72), `Language` CHAR(20), `Attributes` SHORT, `Sequence` LONG NOT NULL PRIMARY KEY `File`)", \
    L"CREATE TABLE `Media` (`DiskId` SHORT NOT NULL, `LastSequence` LONG NOT NULL, `DiskPrompt` CHAR(64), `Cabinet` CHAR(255), `VolumeLabel` CHAR(32), `Source` CHAR(72) PRIMARY KEY `DiskId`)", \
    L"INSERT INTO `Media` (`DiskId`, `LastSequence`, `DiskPrompt`, `Cabinet`, `VolumeLabel`, `Source`) VALUES (1, 9, '', '', 'DISK1', '')", \
    L"CREATE TABLE `InstallExecuteSequence` (`Action` CHAR(72) NOT NULL, `Condition` CHAR(255), `Sequence` SHORT PRIMARY KEY `Action`)", \
    PACKAGE_ACTION(L"CostInitialize", L"100"), \
    PACKAGE_ACTION(L"FileCost", L"200"), \
    PACKAGE_ACTION(L"CostFinalize", L"300"), \
    PACKAGE_ACTION(L"InstallValidate", L"400"), \
    PACKAGE_ACTION(L"InstallInitialize", L"500"), \
    PACKAGE_ACTION(L"ProcessComponents", L"510"), \
    PACKAGE_ACTION(L"UnpublishFeatures", L"520"), \
    PACKAGE_ACTION(L"RegisterUser", L"610"), \
    PACKAGE_ACTION(L"RegisterProduct", L"620"), \
    PACKAGE_ACTION(L"PublishFeatures", L"630"), \
    PACKAGE_ACTION(L"PublishProduct", L"640"), \
    PACKAGE_ACTION(L"InstallFinalize", L"700")

#define PACKAGE_ACTION(Name, Sequence) \
    L"INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('" Name L"', " Sequence L")"

#define PACKAGE_COMPONENT(Name, Id, KeyPath) \
    L"INSERT INTO `Component` (`Component`, `ComponentId`, `Directory_`, `Attributes`, `Condition`, `KeyPath`) VALUES ('" Name L"', '" Id L"', 'APPDIR', 0, '', '" KeyPath L"')", \
    L"INSERT INTO `FeatureComponents` (`Feature_`, `Component_`) VALUES ('main', '" Name L"')"

#define PACKAGE_FILE(Name, Component, Sequence) \
    L"INSERT INTO `File` (`File`, `Component_`, `FileName`, `FileSize`, `Version`, `Language`, `Attributes`, `Sequence`) VALUES ('" Name L"', '" Component L"', '" Name L"', 4, '', '', 8192, " Sequence L")"

static BOOL
CreateTestPackage(PCWSTR Package, const PCWSTR *Queries, UINT Count, PCWSTR PackageCode)
{
    MSIHANDLE Database, Summary, View;
    BOOL Result = TRUE;
    UINT i;

    if (MsiOpenDatabaseW(Package, (LPCWSTR)MSIDBOPEN_CREATE, &Database))
        return FALSE;
    for (i = 0; Result && i < Count; i++)
    {
        Result = !MsiDatabaseOpenViewW(Database, Queries[i], &View);
        if (Result)
        {
            Result = !MsiViewExecute(View, 0);
            MsiViewClose(View);
            MsiCloseHandle(View);
        }
        if (!Result)
            trace("Query failed: %ls\n", Queries[i]);
    }
    if (Result && !MsiGetSummaryInformationW(Database, NULL, 4, &Summary))
    {
        Result = !MsiSummaryInfoSetPropertyW(Summary, PID_TEMPLATE, VT_LPSTR, 0, NULL, L"Intel;1033") &&
                 !MsiSummaryInfoSetPropertyW(Summary, PID_REVNUMBER, VT_LPSTR, 0, NULL, PackageCode) &&
                 !MsiSummaryInfoSetPropertyW(Summary, PID_PAGECOUNT, VT_I4, 200, NULL, NULL) &&
                 !MsiSummaryInfoSetPropertyW(Summary, PID_WORDCOUNT, VT_I4, 0, NULL, NULL) &&
                 !MsiSummaryInfoPersist(Summary);
        MsiCloseHandle(Summary);
    }
    else
    {
        Result = FALSE;
    }
    Result = Result && !MsiDatabaseCommit(Database);
    MsiCloseHandle(Database);
    return Result;
}

static BOOL
WriteTestFile(PCWSTR Path, PCSTR Text)
{
    DWORD Written = 0, Length = (DWORD)strlen(Text);
    HANDLE File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    BOOL Result;

    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    Result = WriteFile(File, Text, Length, &Written, NULL) && Written == Length;
    CloseHandle(File);
    return Result;
}

static BOOL
CreateTestRoot(PWSTR Root, UINT Size, PCWSTR Name)
{
    GetTempPathW(Size, Root);
    StringCchPrintfW(Root + wcslen(Root), Size - wcslen(Root), L"%ls_%lu\\", Name, GetCurrentProcessId());
    return CreateDirectoryW(Root, NULL);
}
