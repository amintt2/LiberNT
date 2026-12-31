/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Tests ShellExecuteW with long names and with a command that lacks its closing quote
 * COPYRIGHT:   Copyright 2026 amintt2
 */

#include "shelltest.h"
#include <shlwapi.h>
#include <strsafe.h>

static void TestLength(LPCWSTR Prefix, LPCWSTR Verb, UINT Length)
{
    static WCHAR Name[0x4000];
    UINT_PTR Ret;
    UINT i;

    StringCchCopyW(Name, _countof(Name), Prefix);
    for (i = lstrlenW(Name); i < Length; i++)
        Name[i] = L'a';
    Name[i] = UNICODE_NULL;

    Ret = (UINT_PTR)ShellExecuteW(NULL, Verb, Name, NULL, NULL, SW_HIDE);
    ok(Ret <= 32, "%ls, %u characters: ShellExecuteW returned %Iu\n", Prefix, Length, Ret);
}

static void TestMissingQuote(void)
{
    static const WCHAR Class[] = L"Software\\Classes\\lntmissingquote";
    static const WCHAR Extension[] = L"Software\\Classes\\.lntmissingquote";
    static const WCHAR Command[] = L"\"C:\\lntmissingquote\\none.exe %1";
    WCHAR File[MAX_PATH];
    HANDLE Handle;
    UINT_PTR Ret;
    LSTATUS Status;

    Status = SHSetValueW(HKEY_CURRENT_USER, Extension, NULL, REG_SZ, L"lntmissingquote", sizeof(L"lntmissingquote"));
    ok_long(Status, ERROR_SUCCESS);
    Status = SHSetValueW(HKEY_CURRENT_USER, L"Software\\Classes\\lntmissingquote\\shell\\open\\command", NULL, REG_SZ,
                         Command, sizeof(Command));
    ok_long(Status, ERROR_SUCCESS);

    GetTempPathW(_countof(File), File);
    PathAppendW(File, L"test.lntmissingquote");
    Handle = CreateFileW(File, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    ok(Handle != INVALID_HANDLE_VALUE, "CreateFileW failed: %lu\n", GetLastError());
    CloseHandle(Handle);

    Ret = (UINT_PTR)ShellExecuteW(NULL, L"open", File, NULL, NULL, SW_HIDE);
    ok(Ret <= 32, "ShellExecuteW returned %Iu\n", Ret);

    DeleteFileW(File);
    SHDeleteKeyW(HKEY_CURRENT_USER, Extension);
    SHDeleteKeyW(HKEY_CURRENT_USER, Class);
}

START_TEST(ShellExecuteLongName)
{
    static const UINT Lengths[] = { 200, 255, 259, 260, 261, 300, 600, 960, 970, 980, 1024, 1100, 5000 };
    UINT i;

    CoInitialize(NULL);
    for (i = 0; i < _countof(Lengths); i++)
    {
        TestLength(L"lntlongname", NULL, Lengths[i]);
        TestLength(L"C:\\lntlongname", L"open", Lengths[i]);
        TestLength(L"www.lntlongname", L"lntnoverb", Lengths[i]);
    }
    TestMissingQuote();
    CoUninitialize();
}
