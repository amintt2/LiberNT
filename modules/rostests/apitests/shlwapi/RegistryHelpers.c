/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the registry helpers of shlwapi in both character sets
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <shlwapi.h>

#define ok_status(Call, Expected) \
    do { LONG Error_ = (Call); ok(Error_ == (Expected), "%s: error %ld, expected %ld\n", #Call, Error_, (LONG)(Expected)); } while (0)

#define T(x) x
#define FN(x) x##A
#define CH CHAR
#define EQUAL !lstrcmpA
#define NAME(x) x##_A
#include "RegistryHelpers.h"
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
#include "RegistryHelpers.h"

START_TEST(RegistryHelpers)
{
    WCHAR Name[80];
    DWORD Disposition = 0;
    HKEY Key;

    /* A new key stands in for HKEY_CURRENT_USER, so nothing of the user is touched */
    wsprintfW(Name, L"Software\\LiberNT_RegistryHelpers_%lx_%lx", GetCurrentProcessId(), GetTickCount());
    if (RegCreateKeyExW(HKEY_CURRENT_USER, Name, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &Key, &Disposition) != ERROR_SUCCESS)
    {
        skip("No key for the test\n");
        return;
    }
    if (Disposition != REG_CREATED_NEW_KEY || RegOverridePredefKey(HKEY_CURRENT_USER, Key) != ERROR_SUCCESS)
    {
        skip("The key exists or cannot stand in for the user key\n");
        RegCloseKey(Key);
        return;
    }
    TestKeys_A();
    TestKeys_W();
    TestStreams_A();
    TestStreams_W();
    TestPaths_A();
    TestPaths_W();
    TestUserKeys_A();
    TestUserKeys_W();
    ok_status(RegOverridePredefKey(HKEY_CURRENT_USER, NULL), ERROR_SUCCESS);
    RegCloseKey(Key);
    ok_status(RegDeleteTreeW(HKEY_CURRENT_USER, Name), ERROR_SUCCESS);
}
