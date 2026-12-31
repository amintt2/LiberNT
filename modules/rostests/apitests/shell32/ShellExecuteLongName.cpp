/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Tests ShellExecuteExW with long names, classes, verbs and commands, and a missing closing quote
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

static WCHAR* LongString(LPCWSTR Prefix, UINT Length, UINT SpaceEvery)
{
    static WCHAR Buffer[0x4000];
    UINT i;

    StringCchCopyW(Buffer, _countof(Buffer), Prefix);
    for (i = lstrlenW(Buffer); i < Length; i++)
        Buffer[i] = (SpaceEvery && (i % SpaceEvery) == 0) ? L' ' : L'a';
    Buffer[i] = UNICODE_NULL;
    return Buffer;
}

static void SetClassValue(LPCWSTR SubKey, LPCWSTR Value)
{
    LSTATUS Status = SHSetValueW(HKEY_CURRENT_USER, SubKey, NULL, REG_SZ, Value, (lstrlenW(Value) + 1) * sizeof(WCHAR));
    ok(Status == ERROR_SUCCESS, "%ls: %ld\n", SubKey, Status);
}

static void TestExecute(const char *Name, UINT Length, ULONG Mask, LPCWSTR Verb, LPCWSTR File, LPCWSTR Parameters,
                        LPCWSTR Class, HKEY ClassKey)
{
    SHELLEXECUTEINFOW Info = { sizeof(Info) };
    BOOL Ret;

    Info.fMask = Mask | SEE_MASK_FLAG_NO_UI;
    Info.lpVerb = Verb;
    Info.lpFile = File;
    Info.lpParameters = Parameters;
    Info.lpClass = Class;
    Info.hkeyClass = ClassKey;
    Info.nShow = SW_HIDE;
    Ret = ShellExecuteExW(&Info);
    ok(!Ret, "%s, %u characters: ShellExecuteExW succeeded\n", Name, Length);
    ok((UINT_PTR)Info.hInstApp <= 32, "%s, %u characters: hInstApp is %p\n", Name, Length, Info.hInstApp);
}

static void CreateTestFile(LPCWSTR Name, LPWSTR File)
{
    HANDLE Handle;

    GetTempPathW(MAX_PATH, File);
    PathAppendW(File, Name);
    Handle = CreateFileW(File, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    ok(Handle != INVALID_HANDLE_VALUE, "CreateFileW failed: %lu\n", GetLastError());
    CloseHandle(Handle);
}

static void TestLongClassAndVerb(void)
{
    static const UINT Lengths[] = { 200, 230, 240, 255, 256, 259, 260, 300, 1000, 1010, 1023, 1024, 1100, 5000 };
    WCHAR File[MAX_PATH];
    LSTATUS Status;
    HKEY Key;
    UINT i;

    SetClassValue(L"Software\\Classes\\.lntlongverb", L"lntlongverb");
    SetClassValue(L"Software\\Classes\\lntlongverb\\shell\\open\\command", L"C:\\lntlongverb\\none.exe %1");
    CreateTestFile(L"test.lntlongverb", File);
    Status = RegOpenKeyExW(HKEY_CLASSES_ROOT, L"lntlongverb", 0, KEY_READ, &Key);
    ok(Status == ERROR_SUCCESS, "RegOpenKeyExW: %ld\n", Status);

    for (i = 0; i < _countof(Lengths); i++)
    {
        UINT Length = Lengths[i];

        TestExecute("verb", Length, 0, LongString(L"lnt", Length, 0), File, NULL, NULL, NULL);
        TestExecute("verb of a class", Length, SEE_MASK_CLASSNAME, LongString(L"lnt", Length, 0), File, NULL,
                    L"lntlongverb", NULL);
        if (Status == ERROR_SUCCESS)
        {
            TestExecute("verb of a class key", Length, SEE_MASK_CLASSKEY, LongString(L"lnt", Length, 0), File, NULL,
                        NULL, Key);
        }
        TestExecute("class", Length, SEE_MASK_CLASSNAME, L"open", File, NULL, LongString(L"lnt", Length, 0), NULL);
    }

    if (Status == ERROR_SUCCESS)
        RegCloseKey(Key);
    DeleteFileW(File);
    SHDeleteKeyW(HKEY_CURRENT_USER, L"Software\\Classes\\.lntlongverb");
    SHDeleteKeyW(HKEY_CURRENT_USER, L"Software\\Classes\\lntlongverb");
}

static void TestLongProfileCommand(void)
{
    static const UINT Lengths[] = { 200, 900, 1000, 1015, 1020 };
    WCHAR File[MAX_PATH], *Command;
    SHELLEXECUTEINFOW Info;
    BOOL Ret;
    UINT i;

    CreateTestFile(L"test.lntprofile", File);
    for (i = 0; i < _countof(Lengths); i++)
    {
        Command = LongString(L"C:\\lntprofile\\", Lengths[i], 0);
        StringCchCopyW(Command + Lengths[i] - 1, 2, L"^");
        ok(WriteProfileStringW(L"extensions", L"lntprofile", Command), "WriteProfileStringW failed: %lu\n", GetLastError());
        ZeroMemory(&Info, sizeof(Info));
        Info.cbSize = sizeof(Info);
        Info.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOCLOSEPROCESS;
        Info.lpFile = File;
        Info.nShow = SW_HIDE;
        Ret = ShellExecuteExW(&Info);
        ok(Ret == ((UINT_PTR)Info.hInstApp > 32), "profile command, %u characters: returned %d, hInstApp is %p\n",
           Lengths[i], Ret, Info.hInstApp);
        if (Info.hProcess)
        {
            TerminateProcess(Info.hProcess, 0);
            CloseHandle(Info.hProcess);
        }
    }
    WriteProfileStringW(L"extensions", L"lntprofile", NULL);
    DeleteFileW(File);
}

static void TestLongDdeCommand(void)
{
    static const UINT Lengths[] = { 200, 1000, 1100, 2000, 5000 };
    WCHAR File[MAX_PATH];
    UINT i;

    SetClassValue(L"Software\\Classes\\.lntlongdde", L"lntlongdde");
    SetClassValue(L"Software\\Classes\\lntlongdde\\shell\\open\\command", L"C:\\lntlongdde\\none.exe %1 %*");
    SetClassValue(L"Software\\Classes\\lntlongdde\\shell\\open\\ddeexec", L"[open(\"%1\")]");
    CreateTestFile(L"test.lntlongdde", File);
    for (i = 0; i < _countof(Lengths); i++)
        TestExecute("DDE command", Lengths[i], 0, L"open", File, LongString(L"lnt", Lengths[i], 100), NULL, NULL);
    DeleteFileW(File);
    SHDeleteKeyW(HKEY_CURRENT_USER, L"Software\\Classes\\.lntlongdde");
    SHDeleteKeyW(HKEY_CURRENT_USER, L"Software\\Classes\\lntlongdde");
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
    TestLongClassAndVerb();
    TestLongProfileCommand();
    TestLongDdeCommand();
    CoUninitialize();
}
