/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the lists of Group Policy objects and for CreateProfile
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winreg.h>
#include <sddl.h>
#include <userenv.h>
#include <strsafe.h>
#include <objbase.h>
#include <disposable.h>

#define HISTORY L"Software\\Microsoft\\Windows\\CurrentVersion\\Group Policy\\History\\"

static GUID Extension;
static WCHAR History[128];

static VOID WriteEntry(PCWSTR Number, PCWSTR Name, DWORD Version)
{
    WCHAR Path[256];

    StringCchPrintfW(Path, ARRAYSIZE(Path), L"%s\\%s", History, Number);
    RegSetKeyValueW(HKEY_CURRENT_USER, Path, L"GPOName", REG_SZ, Name, (wcslen(Name) + 1) * sizeof(WCHAR));
    RegSetKeyValueW(HKEY_CURRENT_USER, Path, L"DisplayName", REG_SZ, L"Shown", sizeof(L"Shown"));
    RegSetKeyValueW(HKEY_CURRENT_USER, Path, L"FileSysPath", REG_SZ, L"C:\\Policy", sizeof(L"C:\\Policy"));
    RegSetKeyValueW(HKEY_CURRENT_USER, Path, L"Version", REG_DWORD, &Version, sizeof(Version));
}

static VOID TestApplied(VOID)
{
    PGROUP_POLICY_OBJECTW List = (PVOID)1;
    PGROUP_POLICY_OBJECTA AnsiList;
    WCHAR Name[40];
    DWORD Disposition, Error;
    HKEY Key;

    if (FAILED(CoCreateGuid(&Extension)) || !StringFromGUID2(&Extension, Name, ARRAYSIZE(Name)))
    {
        skip("No identifier\n");
        return;
    }
    StringCchPrintfW(History, ARRAYSIZE(History), HISTORY L"%s", Name);

    ok_long(GetAppliedGPOListW(0, NULL, NULL, &Extension, &List), ERROR_SUCCESS);
    ok(List == NULL, "a list without a history: %p\n", List);
    ok_long(GetAppliedGPOListW(0, L"\\\\nowhere", NULL, &Extension, &List), ERROR_INVALID_PARAMETER);

    Error = RegCreateKeyExW(HKEY_CURRENT_USER, History, 0, NULL, 0, KEY_READ, NULL, &Key, &Disposition);
    ok_long(Error, ERROR_SUCCESS);
    if (Error != ERROR_SUCCESS)
        return;
    RegCloseKey(Key);
    ok_long(Disposition, REG_CREATED_NEW_KEY);
    if (Disposition != REG_CREATED_NEW_KEY)
        return;

    WriteEntry(L"0", L"First", 0x10002);
    WriteEntry(L"1", L"Second", 3);
    WriteEntry(L"3", L"After a gap", 4);
    ok_long(GetAppliedGPOListW(0, NULL, NULL, &Extension, &List), ERROR_SUCCESS);
    ok(List != NULL && List->pNext != NULL, "the history was not read\n");
    if (List && List->pNext)
    {
        ok_wstr(List->szGPOName, L"First");
        ok_wstr(List->lpDisplayName, L"Shown");
        ok_wstr(List->lpFileSysPath, L"C:\\Policy");
        ok(List->lpDSPath == NULL, "a path that was never stored: %p\n", List->lpDSPath);
        ok_long(List->dwVersion, 0x10002);
        ok(List->pPrev == NULL && List->pNext->pPrev == List, "the links are wrong\n");
        ok_wstr(List->pNext->szGPOName, L"Second");
        ok(List->pNext->pNext == NULL, "an entry after a gap was read\n");
    }
    ok(FreeGPOListW(List), "the list was not freed\n");

    ok_long(GetAppliedGPOListA(0, NULL, NULL, &Extension, &AnsiList), ERROR_SUCCESS);
    if (AnsiList)
    {
        ok_str(AnsiList->szGPOName, "First");
        ok_str(AnsiList->lpFileSysPath, "C:\\Policy");
    }
    ok(FreeGPOListA(AnsiList), "the list was not freed\n");
    ok_long(GetAppliedGPOListW(GPO_LIST_FLAG_MACHINE, NULL, NULL, &Extension, &List), ERROR_SUCCESS);
    ok(List == NULL, "the computer has the history of the user\n");
    ok_long(RegDeleteTreeW(HKEY_CURRENT_USER, History), ERROR_SUCCESS);
}

static VOID TestAvailable(VOID)
{
    PGROUP_POLICY_OBJECTW List = NULL;
    HANDLE Token;

    OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_IMPERSONATE | TOKEN_DUPLICATE, &Token);
    SetLastError(0xDEAD);
    ok(!GetGPOListW(Token, L"CN=user", NULL, NULL, 0, &List), "a token and a name were accepted\n");
    ok_err(ERROR_INVALID_PARAMETER);
    ok(!GetGPOListW(NULL, NULL, NULL, NULL, 0, &List), "neither a token nor a name was accepted\n");

    ok(GetGPOListW(Token, NULL, NULL, NULL, GPO_LIST_FLAG_MACHINE, &List), "error %lu\n", GetLastError());
    if (List)
    {
        ok(LOWORD(List->dwVersion) != 0, "an empty policy is in the list\n");
        ok(List->lpFileSysPath != NULL, "no path\n");
    }
    FreeGPOListW(List);
    CloseHandle(Token);
}

static VOID TestCreateProfile(VOID)
{
    WCHAR Path[MAX_PATH] = L"?", Second[MAX_PATH], Sid[80], Name[32], Key[180];
    HRESULT hr;
    GUID Guid;
    HKEY Profile;

    ok_hex(CreateProfile(NULL, L"user", Path, MAX_PATH), E_INVALIDARG);
    hr = CreateProfile(L"no SID", L"user", Path, MAX_PATH);
    ok(FAILED(hr), "a wrong SID was accepted\n");

    if (!IsDisposableMachine() || FAILED(CoCreateGuid(&Guid)))
        return;
    StringCchPrintfW(Sid, ARRAYSIZE(Sid), L"S-1-5-21-%lu-%lu-%lu-4321", Guid.Data1,
                     *(PULONG)&Guid.Data4[0], *(PULONG)&Guid.Data4[4]);
    StringCchPrintfW(Name, ARRAYSIZE(Name), L"Lnt%08lx", Guid.Data1);
    StringCchPrintfW(Key, ARRAYSIZE(Key), L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList\\%s", Sid);
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, Key, 0, KEY_READ, &Profile) != ERROR_FILE_NOT_FOUND)
    {
        ok(FALSE, "%ls exists\n", Key);
        return;
    }

    hr = CreateProfile(Sid, Name, Path, 1);
    if (hr == E_ACCESSDENIED)
    {
        skip("Administrator rights are needed\n");
        return;
    }
    ok(FAILED(hr), "one character was enough for the path\n");
    if (is_reactos())
        ok_hex(hr, HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER));
    if (SUCCEEDED(hr))
    {
        DeleteProfileW(Sid, NULL, NULL);
        return;
    }
    ok_long(RegOpenKeyExW(HKEY_LOCAL_MACHINE, Key, 0, KEY_READ, &Profile), ERROR_FILE_NOT_FOUND);

    hr = CreateProfile(Sid, Name, Path, MAX_PATH);
    ok_hex(hr, S_OK);
    if (FAILED(hr))
        return;
    ok(wcslen(Path) > wcslen(Name) && !wcscmp(Path + wcslen(Path) - wcslen(Name), Name), "path %ls\n", Path);
    ok(GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES, "no folder %ls\n", Path);
    ok_hex(CreateProfile(Sid, Name, Second, MAX_PATH), HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS));
    ok(DeleteProfileW(Sid, NULL, NULL), "error %lu\n", GetLastError());
    ok(GetFileAttributesW(Path) == INVALID_FILE_ATTRIBUTES, "the folder stayed\n");
}

START_TEST(PolicyList)
{
    TestApplied();
    TestAvailable();
    TestCreateProfile();
}
