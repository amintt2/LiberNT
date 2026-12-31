/*
 * PROJECT:     LiberNT API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for SHRegDeleteUSValue and SHRegDeleteEmptyUSKey
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winreg.h>
#include <shlwapi.h>

#define TEST_KEY L"Software\\LiberNT SHRegDeleteUS Test"

static BOOL HasValue(HKEY Root, LPCWSTR Name)
{
    return SHGetValueW(Root, TEST_KEY, Name, NULL, NULL, NULL) == ERROR_SUCCESS;
}

static BOOL HasKey(HKEY Root, LPCWSTR Name)
{
    HKEY Key;

    if (RegOpenKeyExW(Root, Name, 0, KEY_READ, &Key) != ERROR_SUCCESS)
        return FALSE;
    RegCloseKey(Key);
    return TRUE;
}

static void SetValues(LPCWSTR Name)
{
    DWORD Data = 1;

    ok_long(SHSetValueW(HKEY_CURRENT_USER, TEST_KEY, Name, REG_DWORD, &Data, sizeof(Data)), ERROR_SUCCESS);
    ok_long(SHSetValueW(HKEY_LOCAL_MACHINE, TEST_KEY, Name, REG_DWORD, &Data, sizeof(Data)), ERROR_SUCCESS);
}

START_TEST(SHRegDeleteUS)
{
    DWORD Data = 1;
    HUSKEY Key;
    LONG Error;

    Error = SHSetValueW(HKEY_LOCAL_MACHINE, TEST_KEY, L"Probe", REG_DWORD, &Data, sizeof(Data));
    if (Error != ERROR_SUCCESS)
    {
        skip("HKEY_LOCAL_MACHINE is not writable (%ld)\n", Error);
        return;
    }
    SetValues(L"Value");
    Error = SHRegOpenUSKeyW(TEST_KEY, KEY_ALL_ACCESS, NULL, &Key, FALSE);
    ok_long(Error, ERROR_SUCCESS);
    if (Error == ERROR_SUCCESS)
    {
        /* The default takes the user's value first and the machine's value next */
        ok_long(SHRegDeleteUSValueW(Key, L"Value", SHREGDEL_DEFAULT), ERROR_SUCCESS);
        ok_int(HasValue(HKEY_CURRENT_USER, L"Value"), FALSE);
        ok_int(HasValue(HKEY_LOCAL_MACHINE, L"Value"), TRUE);
        ok_long(SHRegDeleteUSValueW(Key, L"Value", SHREGDEL_DEFAULT), ERROR_SUCCESS);
        ok_int(HasValue(HKEY_LOCAL_MACHINE, L"Value"), FALSE);
        ok_long(SHRegDeleteUSValueW(Key, L"Value", SHREGDEL_DEFAULT), ERROR_FILE_NOT_FOUND);

        SetValues(L"Value");
        ok_long(SHRegDeleteUSValueA(Key, "Value", SHREGDEL_HKLM), ERROR_SUCCESS);
        ok_int(HasValue(HKEY_CURRENT_USER, L"Value"), TRUE);
        ok_int(HasValue(HKEY_LOCAL_MACHINE, L"Value"), FALSE);
        ok_long(SHRegDeleteUSValueA(Key, "Value", SHREGDEL_HKCU), ERROR_SUCCESS);
        ok_int(HasValue(HKEY_CURRENT_USER, L"Value"), FALSE);

        SetValues(L"Value");
        ok_long(SHRegDeleteUSValueW(Key, L"Value", SHREGDEL_BOTH), ERROR_SUCCESS);
        ok_int(HasValue(HKEY_CURRENT_USER, L"Value"), FALSE);
        ok_int(HasValue(HKEY_LOCAL_MACHINE, L"Value"), FALSE);

        /* Only an empty key goes away */
        ok_long(SHSetValueW(HKEY_CURRENT_USER, TEST_KEY L"\\Full", L"Value", REG_DWORD, &Data, sizeof(Data)), ERROR_SUCCESS);
        ok(SHRegDeleteEmptyUSKeyW(Key, L"Full", SHREGDEL_HKCU) != ERROR_SUCCESS, "A key with a value was deleted\n");
        ok_int(HasKey(HKEY_CURRENT_USER, TEST_KEY L"\\Full"), TRUE);
        ok_long(SHDeleteValueW(HKEY_CURRENT_USER, TEST_KEY L"\\Full", L"Value"), ERROR_SUCCESS);
        ok_long(SHRegDeleteEmptyUSKeyA(Key, "Full", SHREGDEL_HKCU), ERROR_SUCCESS);
        ok_int(HasKey(HKEY_CURRENT_USER, TEST_KEY L"\\Full"), FALSE);
        SHRegCloseUSKey(Key);
    }
    SHDeleteKeyW(HKEY_CURRENT_USER, TEST_KEY);
    SHDeleteKeyW(HKEY_LOCAL_MACHINE, TEST_KEY);
}
