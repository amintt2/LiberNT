/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Keep the registry changes of a test in a key of its own
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

/* Until RestoreRoot the process sees a new empty key in place of Root */
static BOOL ReplaceRoot(HKEY Root, WCHAR Name[64])
{
    DWORD Disposition;
    LSTATUS Status;
    HKEY Key;

    wsprintfW(Name, L"Software\\LiberNT_urlmon_%lx_%lx", GetCurrentProcessId(), GetTickCount());
    Status = RegCreateKeyExW(HKEY_CURRENT_USER, Name, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &Key, &Disposition);
    ok(Status == ERROR_SUCCESS, "error %ld\n", Status);
    if (Status != ERROR_SUCCESS)
        return FALSE;
    if (Disposition != REG_CREATED_NEW_KEY)
    {
        skip("The test key exists\n");
        RegCloseKey(Key);
        return FALSE;
    }
    Status = RegOverridePredefKey(Root, Key);
    ok(Status == ERROR_SUCCESS, "error %ld\n", Status);
    RegCloseKey(Key);
    if (Status != ERROR_SUCCESS)
        RegDeleteTreeW(HKEY_CURRENT_USER, Name);
    return Status == ERROR_SUCCESS;
}

static void RestoreRoot(HKEY Root, const WCHAR *Name)
{
    LSTATUS Status = RegOverridePredefKey(Root, NULL);

    ok(Status == ERROR_SUCCESS, "error %ld\n", Status);
    if (Status == ERROR_SUCCESS)
        Status = RegDeleteTreeW(HKEY_CURRENT_USER, Name);
    ok(Status == ERROR_SUCCESS, "error %ld\n", Status);
}
