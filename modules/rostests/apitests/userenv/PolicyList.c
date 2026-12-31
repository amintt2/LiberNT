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

#define HISTORY L"Software\\Microsoft\\Windows\\CurrentVersion\\Group Policy\\History\\"
#define EXTENSION L"{6B7A1E52-93C4-4D0B-8E21-5F0C7A9D3E14}"
#define TEST_SID L"S-1-5-21-1111111111-2222222222-3333333333-4321"

static GUID Extension = {0x6B7A1E52, 0x93C4, 0x4D0B, {0x8E, 0x21, 0x5F, 0x0C, 0x7A, 0x9D, 0x3E, 0x14}};

static VOID WriteEntry(PCWSTR Number, PCWSTR Name, DWORD Version)
{
    WCHAR Path[256];

    StringCchPrintfW(Path, ARRAYSIZE(Path), HISTORY EXTENSION L"\\%s", Number);
    RegSetKeyValueW(HKEY_CURRENT_USER, Path, L"GPOName", REG_SZ, Name, (wcslen(Name) + 1) * sizeof(WCHAR));
    RegSetKeyValueW(HKEY_CURRENT_USER, Path, L"DisplayName", REG_SZ, L"Shown", sizeof(L"Shown"));
    RegSetKeyValueW(HKEY_CURRENT_USER, Path, L"FileSysPath", REG_SZ, L"C:\\Policy", sizeof(L"C:\\Policy"));
    RegSetKeyValueW(HKEY_CURRENT_USER, Path, L"Version", REG_DWORD, &Version, sizeof(Version));
}

static VOID TestApplied(VOID)
{
    PGROUP_POLICY_OBJECTW List = (PVOID)1;
    PGROUP_POLICY_OBJECTA AnsiList;

    ok_long(GetAppliedGPOListW(0, NULL, NULL, &Extension, &List), ERROR_SUCCESS);
    ok(List == NULL, "a list without a history: %p\n", List);
    ok_long(GetAppliedGPOListW(0, L"\\\\nowhere", NULL, &Extension, &List), ERROR_INVALID_PARAMETER);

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
    RegDeleteTreeW(HKEY_CURRENT_USER, HISTORY EXTENSION);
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
    WCHAR Path[MAX_PATH] = L"?", Second[MAX_PATH];
    HRESULT hr;

    ok_hex(CreateProfile(NULL, L"user", Path, MAX_PATH), E_INVALIDARG);
    hr = CreateProfile(L"no SID", L"user", Path, MAX_PATH);
    ok(FAILED(hr), "a wrong SID was accepted\n");

    hr = CreateProfile(TEST_SID, L"LntProfileTest", Path, MAX_PATH);
    if (hr == E_ACCESSDENIED)
    {
        skip("Administrator rights are needed\n");
        return;
    }
    ok_hex(hr, S_OK);
    if (FAILED(hr))
        return;
    ok(wcsstr(Path, L"LntProfileTest") != NULL, "path %ls\n", Path);
    ok(GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES, "no folder %ls\n", Path);
    ok_hex(CreateProfile(TEST_SID, L"LntProfileTest", Second, MAX_PATH), HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS));
    ok(DeleteProfileW(TEST_SID, NULL, NULL), "error %lu\n", GetLastError());
    ok(GetFileAttributesW(Path) == INVALID_FILE_ATTRIBUTES, "the folder stayed\n");
}

START_TEST(PolicyList)
{
    TestApplied();
    TestAvailable();
    TestCreateProfile();
}
