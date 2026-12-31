/*
 * PROJECT:     LiberNT API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for SHRegDeleteUSValue and SHRegDeleteEmptyUSKey
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winreg.h>
#include <shlwapi.h>
#include <strsafe.h>

static WCHAR TestKey[80], FullKey[88];

static BOOL HasValue(HKEY Root, LPCWSTR Name)
{
    return SHGetValueW(Root, TestKey, Name, NULL, NULL, NULL) == ERROR_SUCCESS;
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

    ok_long(SHSetValueW(HKEY_CURRENT_USER, TestKey, Name, REG_DWORD, &Data, sizeof(Data)), ERROR_SUCCESS);
    ok_long(SHSetValueW(HKEY_LOCAL_MACHINE, TestKey, Name, REG_DWORD, &Data, sizeof(Data)), ERROR_SUCCESS);
}

/* Fails if the key is already there, so the test never touches a key that it did not make */
static LONG CreateNew(HKEY Root)
{
    DWORD Disposition;
    HKEY Key;
    LONG Error;

    Error = RegCreateKeyExW(Root, TestKey, 0, NULL, 0, KEY_READ, NULL, &Key, &Disposition);
    if (Error != ERROR_SUCCESS)
        return Error;
    RegCloseKey(Key);
    return Disposition == REG_CREATED_NEW_KEY ? ERROR_SUCCESS : ERROR_ALREADY_EXISTS;
}

START_TEST(SHRegDeleteUS)
{
    DWORD Data = 1;
    HUSKEY Key;
    LONG Error;

    StringCchPrintfW(TestKey, ARRAYSIZE(TestKey), L"Software\\LiberNT SHRegDeleteUS %08lx %08lx", GetCurrentProcessId(), GetTickCount());
    StringCchPrintfW(FullKey, ARRAYSIZE(FullKey), L"%s\\Full", TestKey);
    Error = CreateNew(HKEY_LOCAL_MACHINE);
    if (Error == ERROR_ACCESS_DENIED)
    {
        skip("HKEY_LOCAL_MACHINE is not writable\n");
        return;
    }
    ok_long(Error, ERROR_SUCCESS);
    if (Error != ERROR_SUCCESS)
        return;
    Error = CreateNew(HKEY_CURRENT_USER);
    ok_long(Error, ERROR_SUCCESS);
    if (Error != ERROR_SUCCESS)
    {
        RegDeleteKeyW(HKEY_LOCAL_MACHINE, TestKey);
        return;
    }
    SetValues(L"Value");
    Error = SHRegOpenUSKeyW(TestKey, KEY_ALL_ACCESS, NULL, &Key, FALSE);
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
        ok_long(SHSetValueW(HKEY_CURRENT_USER, FullKey, L"Value", REG_DWORD, &Data, sizeof(Data)), ERROR_SUCCESS);
        ok(SHRegDeleteEmptyUSKeyW(Key, L"Full", SHREGDEL_HKCU) != ERROR_SUCCESS, "A key with a value was deleted\n");
        ok_int(HasKey(HKEY_CURRENT_USER, FullKey), TRUE);
        ok_long(SHDeleteValueW(HKEY_CURRENT_USER, FullKey, L"Value"), ERROR_SUCCESS);
        ok_long(SHRegDeleteEmptyUSKeyA(Key, "Full", SHREGDEL_HKCU), ERROR_SUCCESS);
        ok_int(HasKey(HKEY_CURRENT_USER, FullKey), FALSE);
        SHRegCloseUSKey(Key);
    }
    SHDeleteKeyW(HKEY_CURRENT_USER, TestKey);
    SHDeleteKeyW(HKEY_LOCAL_MACHINE, TestKey);
}
