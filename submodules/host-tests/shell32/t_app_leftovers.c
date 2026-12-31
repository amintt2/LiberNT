/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests which folders may be offered after a program is uninstalled
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdio.h>
#include <windef.h>
#include <winnt.h>

#include "dll/win32/windows.storage/folders/AppLeftovers.h"

static int Failures;

#define CHECK(Condition) \
    do { if (!(Condition)) { Failures++; printf("FAIL line %d: %s\n", __LINE__, #Condition); } } while (0)

static const PCWSTR Shared[] =
{
    L"C:\\Program Files", L"C:\\Program Files (x86)", L"C:\\Users\\ann\\AppData\\Local", L"C:\\Users\\ann\\AppData\\Roaming\\",
    L"C:\\ProgramData", L"C:\\Users\\ann", L"C:\\Users\\ann\\AppData\\Local\\Programs"
};
static const PCWSTR Closed[] =
{
    L"C:\\Windows", L"C:\\Program Files\\Common Files", L"C:\\Users\\ann\\Documents", L"C:\\ProgramData\\Microsoft"
};
static const PCWSTR Used[] =
{
    L"C:\\Program Files\\Vendor\\Other", L"D:\\Games\\chess\\chess.exe", L"C:\\Program Files\\Suite", L""
};

static const struct { PCWSTR Path; BOOL Allowed; } Folders[] =
{
    { L"C:\\Program Files\\Alpha", TRUE },
    { L"C:\\Program Files\\Alpha\\", TRUE },
    { L"C:\\Program Files\\Vendor\\Alpha", TRUE },
    { L"C:\\Program Files\\Suite 2", TRUE },
    { L"C:\\Users\\ann\\AppData\\Roaming\\Alpha", TRUE },
    { L"C:\\ProgramData\\Alpha", TRUE },
    { L"C:\\Windows Tools", TRUE },
    { L"D:\\Alpha", TRUE },
    { L"D:\\R", TRUE },
    { L"C:\\", FALSE },
    { L"C:", FALSE },
    { L"", FALSE },
    { L"Alpha", FALSE },
    { L"\\\\server\\share\\Alpha", FALSE },
    { L"\\\\?\\C:\\Alpha", FALSE },
    { L"C:\\Program Files", FALSE },
    { L"c:\\program files\\", FALSE },
    { L"C:\\Users", FALSE },
    { L"C:\\Users\\ann", FALSE },
    { L"C:\\Users\\ann\\AppData", FALSE },
    { L"C:\\Users\\ann\\AppData\\Local\\Programs", FALSE },
    { L"C:\\Windows", FALSE },
    { L"C:\\WINDOWS\\System32\\Alpha", FALSE },
    { L"C:\\Program Files\\Common Files\\Alpha", FALSE },
    { L"C:\\Users\\ann\\Documents\\Alpha", FALSE },
    { L"C:\\ProgramData\\Microsoft\\Alpha", FALSE },
    { L"C:\\Program Files\\Vendor", FALSE },
    { L"C:\\Program Files\\Vendor\\Other", FALSE },
    { L"C:\\Program Files\\Suite\\Alpha", FALSE },
    { L"D:\\Games", FALSE },
    { L"D:\\Games\\chess", FALSE },
    { L"C:\\Program Files\\Alpha\\..\\Vendor", FALSE },
    { L"C:\\Program Files\\.", FALSE },
    { L"C:\\Program Files\\\\Alpha", FALSE },
    { L"C:\\Program Files\\Alpha*", FALSE },
    { L"C:\\Program Files\\Alpha.", FALSE },
    { L"C:\\Program Files\\Alpha ", FALSE },
    { L"C:/Program Files/Alpha", FALSE },
    { L"C:\\Program Files\\Alpha:stream", FALSE },
};

int
main(void)
{
    UINT Index;

    for (Index = 0; Index < sizeof(Folders) / sizeof(Folders[0]); Index++)
    {
        if (LeftoverAllowed(Folders[Index].Path, Shared, sizeof(Shared) / sizeof(Shared[0]), Closed,
                            sizeof(Closed) / sizeof(Closed[0]), Used, sizeof(Used) / sizeof(Used[0])) != Folders[Index].Allowed)
        {
            Failures++;
            printf("FAIL folder %u\n", Index);
        }
    }
    CHECK(LeftoverNameValid(L"Alpha"));
    CHECK(LeftoverNameValid(L"7-Zip 23.01 (x64)"));
    CHECK(!LeftoverNameValid(L""));
    CHECK(!LeftoverNameValid(L"R"));
    CHECK(!LeftoverNameValid(L"."));
    CHECK(!LeftoverNameValid(L".."));
    CHECK(!LeftoverNameValid(L"..\\Alpha"));
    CHECK(!LeftoverNameValid(L"Vendor/Alpha"));
    CHECK(!LeftoverNameValid(L"Alpha*"));
    CHECK(!LeftoverNameValid(L"C:"));
    CHECK(!LeftoverNameValid(L"Alpha "));
    CHECK(!LeftoverNameValid(L"Alpha\n"));
    CHECK(LeftoverNamedAfter(L"C:\\Program Files\\7-Zip", L"7-Zip 23.01 (x64)"));
    CHECK(LeftoverNamedAfter(L"C:\\Program Files\\7-zip\\", L"7-Zip"));
    CHECK(!LeftoverNamedAfter(L"C:\\Program Files\\7-Zip", L"7-Zipper"));
    CHECK(!LeftoverNamedAfter(L"D:\\Games", L"Chess"));
    CHECK(!LeftoverNamedAfter(L"D:\\", L"Chess"));
    CHECK(LeftoverSame(L"C:\\Alpha", L"c:\\alpha\\"));
    CHECK(!LeftoverSame(L"C:\\Alpha", L"C:\\Alpha\\Beta"));
    printf("%d failures\n", Failures);
    return Failures != 0;
}
