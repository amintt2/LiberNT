/*
 * PROJECT:     LiberNT API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     An installed package that exists for one test only
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <sddl.h>
#include "TemporaryPackage.h"

#define INDEX_KEY L"SOFTWARE\\LiberNT\\AppModel"

/* Only a key that did not exist counts, so that a test never deletes the entry of a real package */
static
BOOL
CreateIndexEntry(
    _In_ PCWSTR Key,
    _In_opt_ PCWSTR Folder,
    _In_opt_ PCWSTR Publisher)
{
    DWORD Ready = 2, Unpacked = 0, Disposition;
    HKEY Handle;
    LONG Error;

    Error = RegCreateKeyExW(HKEY_LOCAL_MACHINE, Key, 0, NULL, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, NULL, &Handle,
                            &Disposition);
    if (Error)
        return FALSE;
    if (Disposition != REG_CREATED_NEW_KEY)
    {
        ok(FALSE, "%ls exists already\n", Key);
        RegCloseKey(Handle);
        return FALSE;
    }
    if (Folder)
        Error = RegSetValueExW(Handle, L"Path", 0, REG_SZ, (PBYTE)Folder, (lstrlenW(Folder) + 1) * sizeof(WCHAR));
    /* Elevated processes do not use packages that are unpacked or that do not say what they are */
    if (Folder && !Error)
        Error = RegSetValueExW(Handle, L"Unpacked", 0, REG_DWORD, (PBYTE)&Unpacked, sizeof(Unpacked));
    if (Publisher && !Error)
    {
        Error = RegSetValueExW(Handle, L"Publisher", 0, REG_SZ, (PBYTE)Publisher,
                               (lstrlenW(Publisher) + 1) * sizeof(WCHAR));
    }
    if (!Error)
        Error = RegSetValueExW(Handle, L"State", 0, REG_DWORD, (PBYTE)&Ready, sizeof(Ready));
    RegCloseKey(Handle);
    ok_long(Error, ERROR_SUCCESS);
    return TRUE;
}

/* Writes the entries that the deployment service would write for the current user; FALSE where that is not possible */
BOOL
AddTemporaryPackage(
    _In_ PCWSTR FullName,
    _In_ PCWSTR Publisher,
    _Out_ PTEMPORARY_PACKAGE Package)
{
    BYTE Buffer[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    WCHAR Name[160];
    PWSTR Sid = NULL;
    HANDLE Token;
    DWORD Size;
    HKEY Key;

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\LiberNT", 0, KEY_READ | KEY_WOW64_64KEY, &Key))
    {
        skip("no LiberNT package index\n");
        return FALSE;
    }
    RegCloseKey(Key);

    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &Token))
    {
        if (GetTokenInformation(Token, TokenUser, Buffer, sizeof(Buffer), &Size))
            ConvertSidToStringSidW(((PTOKEN_USER)Buffer)->User.Sid, &Sid);
        CloseHandle(Token);
    }
    ok(Sid != NULL, "no user SID: %lu\n", GetLastError());
    if (!Sid)
        return FALSE;
    StringCchPrintfW(Package->PackageKey, ARRAYSIZE(Package->PackageKey), INDEX_KEY L"\\Packages\\%s", FullName);
    StringCchPrintfW(Package->UserKey, ARRAYSIZE(Package->UserKey), INDEX_KEY L"\\Users\\%s\\%s", Sid, FullName);
    LocalFree(Sid);

    GetTempPathW(ARRAYSIZE(Package->Folder), Package->Folder);
    StringCchPrintfW(Name, ARRAYSIZE(Name), L"%s.%lu", FullName, GetCurrentProcessId());
    StringCchCatW(Package->Folder, ARRAYSIZE(Package->Folder), Name);
    if (!CreateDirectoryW(Package->Folder, NULL))
    {
        ok(FALSE, "no folder: %lu\n", GetLastError());
        return FALSE;
    }
    if (CreateIndexEntry(Package->PackageKey, Package->Folder, Publisher))
    {
        if (CreateIndexEntry(Package->UserKey, NULL, NULL))
            return TRUE;
        RegDeleteKeyExW(HKEY_LOCAL_MACHINE, Package->PackageKey, KEY_WOW64_64KEY, 0);
    }
    RemoveDirectoryW(Package->Folder);
    skip("the package index cannot be written\n");
    return FALSE;
}

BOOL
WriteTemporaryManifest(
    _In_ const TEMPORARY_PACKAGE *Package,
    _In_ PCSTR Text)
{
    DWORD Length = (DWORD)strlen(Text), Written = 0;
    WCHAR Path[MAX_PATH + 32];
    HANDLE File;
    BOOL Success;

    StringCchPrintfW(Path, ARRAYSIZE(Path), L"%s\\AppxManifest.xml", Package->Folder);
    File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (File != INVALID_HANDLE_VALUE)
    {
        Success = WriteFile(File, Text, Length, &Written, NULL) && Written == Length;
        CloseHandle(File);
        if (Success)
            return TRUE;
    }
    ok(FALSE, "no manifest: %lu\n", GetLastError());
    return FALSE;
}

VOID
RemoveTemporaryPackage(
    _In_ const TEMPORARY_PACKAGE *Package)
{
    WCHAR Path[MAX_PATH + 32];

    ok_long(RegDeleteKeyExW(HKEY_LOCAL_MACHINE, Package->UserKey, KEY_WOW64_64KEY, 0), ERROR_SUCCESS);
    ok_long(RegDeleteKeyExW(HKEY_LOCAL_MACHINE, Package->PackageKey, KEY_WOW64_64KEY, 0), ERROR_SUCCESS);
    StringCchPrintfW(Path, ARRAYSIZE(Path), L"%s\\AppxManifest.xml", Package->Folder);
    DeleteFileW(Path);
    RemoveDirectoryW(Package->Folder);
}
