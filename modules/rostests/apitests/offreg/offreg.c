/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Offline registry library
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winreg.h>
#include <winuser.h>
#include <sddl.h>
#include <offreg.h>

#define KEY_TOTAL 1100

static WCHAR Folder[MAX_PATH];
static WCHAR HiveName[MAX_PATH];
static BYTE Big[40000];

/* TRUE when this call created the hive file */
static BOOL Test_Build(void)
{
    BOOL Created;
    ORHKEY Root = NULL, Key = NULL, Again = NULL, Child = NULL;
    DWORD Error, Disposition = 0, Major, Minor, Flags, Number = 0x12345678, i;
    PSECURITY_DESCRIPTOR Descriptor;
    WCHAR Name[32];

    ORGetVersion(&Major, &Minor);
    ok(Major == 1, "Got version %lu.%lu\n", Major, Minor);

    Error = ORCreateHive(&Root);
    ok(Error == ERROR_SUCCESS && Root, "Got error %lu\n", Error);
    if (Error)
        return FALSE;

    Error = ORCreateKey(Root, L"Software\\Vendor", L"Class", REG_OPTION_NON_VOLATILE, NULL, &Key, &Disposition);
    ok(Error == ERROR_SUCCESS, "Got error %lu\n", Error);
    ok(Disposition == REG_CREATED_NEW_KEY, "Got %lu\n", Disposition);
    Error = ORCreateKey(Root, L"software\\VENDOR", NULL, REG_OPTION_NON_VOLATILE, NULL, &Again, &Disposition);
    ok(Error == ERROR_SUCCESS, "Got error %lu\n", Error);
    ok(Disposition == REG_OPENED_EXISTING_KEY, "Got %lu\n", Disposition);
    ORCloseKey(Again);

    Error = OROpenKey(Root, L"Missing", &Again);
    ok(Error == ERROR_FILE_NOT_FOUND, "Got error %lu\n", Error);
    Error = OROpenKey(Root, NULL, &Again);
    ok(Error == ERROR_INVALID_PARAMETER, "Got error %lu for the root key\n", Error);
    Error = ORCloseKey(Root);
    ok(Error == ERROR_INVALID_PARAMETER, "Got error %lu for the root key\n", Error);

    for (i = 0; i < sizeof(Big); i++)
        Big[i] = (BYTE)(i * 7 + i / 251);

    ok(!ORSetValue(Key, NULL, REG_SZ, (PBYTE)L"default", sizeof(L"default")), "Default value\n");
    ok(!ORSetValue(Key, L"Number", REG_DWORD, (PBYTE)&Number, sizeof(Number)), "Number\n");
    ok(!ORSetValue(Key, L"Open", REG_SZ, (PBYTE)L"abc", 3 * sizeof(WCHAR)), "String without an end\n");
    ok(!ORSetValue(Key, L"Empty", REG_BINARY, NULL, 0), "Empty\n");
    ok(!ORSetValue(Key, L"Big \x03b1", REG_BINARY, Big, sizeof(Big)), "Big\n");
    ok(!ORSetValue(Key, L"Gone", REG_BINARY, Big, 5), "Gone\n");
    ok(!ORDeleteValue(Key, L"GONE"), "Delete\n");
    ok(ORDeleteValue(Key, L"Gone") == ERROR_FILE_NOT_FOUND, "Deleted twice\n");

    Error = ORSetVirtualFlags(Key, 2);
    ok(Error == ERROR_SUCCESS, "Got error %lu\n", Error);
    Error = ORGetVirtualFlags(Key, &Flags);
    ok(Error == ERROR_SUCCESS && Flags == 2, "Got error %lu, flags %lu\n", Error, Flags);

    ok(ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;KA;;;SY)", SDDL_REVISION_1, &Descriptor, NULL),
       "Error %lu\n", GetLastError());
    Error = ORSetKeySecurity(Key, DACL_SECURITY_INFORMATION, Descriptor);
    ok(Error == ERROR_SUCCESS, "Got error %lu\n", Error);
    LocalFree(Descriptor);

    for (i = 0; i < KEY_TOTAL; i++)
    {
        wsprintfW(Name, L"Many\\Key%lu", i * 7919 % KEY_TOTAL);
        Error = ORCreateKey(Root, Name, NULL, 0, NULL, &Child, NULL);
        if (Error)
            break;
        ORCloseKey(Child);
    }
    ok(Error == ERROR_SUCCESS, "Got error %lu for key %lu\n", Error, i);

    Error = ORDeleteKey(Root, L"Software");
    ok(Error == ERROR_KEY_HAS_CHILDREN, "Got error %lu\n", Error);

    ok(!ORCreateKey(Root, L"Deleted", NULL, 0, NULL, &Child, NULL), "Deleted\n");
    ok(!ORDeleteKey(Child, NULL), "Delete an open key\n");
    Error = ORSetValue(Child, L"x", REG_NONE, NULL, 0);
    ok(Error != ERROR_SUCCESS, "Set a value of a deleted key\n");
    ok(!ORCloseKey(Child), "Close a deleted key\n");

    Error = ORSaveHive(Root, HiveName, 6, 1);
    ok(Error == ERROR_SUCCESS, "Got error %lu\n", Error);
    Created = Error == ERROR_SUCCESS;
    if (Created)
    {
        Error = ORSaveHive(Root, HiveName, 6, 1);
        ok(Error == ERROR_ALREADY_EXISTS, "Got error %lu\n", Error);
    }
    Error = ORSaveHive(Root, L"never", 4, 0);
    ok(Error == ERROR_INVALID_PARAMETER, "Got error %lu\n", Error);

    ORCloseKey(Key);
    Error = ORCloseHive(Root);
    ok(Error == ERROR_SUCCESS, "Got error %lu\n", Error);
    return Created;
}

static void Test_Read(void)
{
    static BYTE Data[sizeof(Big)];
    ORHKEY Root = NULL, Key = NULL;
    DWORD Error, Type, Size, Flags, SubKeys, MaxName, Values, MaxValueName, MaxValue, i;
    WCHAR Name[64], Class[16], Last[64] = L"";
    PSECURITY_DESCRIPTOR Descriptor = Data;
    PWSTR String;

    Error = OROpenHive(HiveName, &Root);
    ok(Error == ERROR_SUCCESS, "Got error %lu\n", Error);
    if (Error)
        return;

    Error = OROpenKey(Root, L"SOFTWARE\\Vendor", &Key);
    ok(Error == ERROR_SUCCESS, "Got error %lu\n", Error);

    Size = ARRAYSIZE(Class);
    Error = ORQueryInfoKey(Key, Class, &Size, &SubKeys, NULL, NULL, &Values, &MaxValueName, &MaxValue, NULL, NULL);
    ok(Error == ERROR_SUCCESS, "Got error %lu\n", Error);
    ok(!wcscmp(Class, L"Class") && Size == 5, "Got class %ls, %lu\n", Class, Size);
    ok(SubKeys == 0, "Got %lu keys\n", SubKeys);
    ok(Values == 5, "Got %lu values\n", Values);
    ok(MaxValueName == 6, "Got %lu\n", MaxValueName);
    ok(MaxValue == sizeof(Big), "Got %lu\n", MaxValue);

    Size = sizeof(Data);
    Error = ORGetValue(Root, L"Software\\Vendor", NULL, &Type, Data, &Size);
    ok(Error == ERROR_SUCCESS && Type == REG_SZ && Size == sizeof(L"default"), "Got error %lu, type %lu, size %lu\n", Error, Type, Size);
    ok(!wcscmp((PWSTR)Data, L"default"), "Got %ls\n", (PWSTR)Data);

    Size = sizeof(Data);
    Error = ORGetValue(Key, NULL, L"number", &Type, Data, &Size);
    ok(Error == ERROR_SUCCESS && Type == REG_DWORD && Size == 4, "Got error %lu, type %lu, size %lu\n", Error, Type, Size);
    ok(*(PDWORD)Data == 0x12345678, "Got 0x%lx\n", *(PDWORD)Data);

    memset(Data, 0xcc, 16);
    Size = sizeof(Data);
    Error = ORGetValue(Key, NULL, L"Open", NULL, Data, &Size);
    ok(Error == ERROR_SUCCESS, "Got error %lu\n", Error);
    ok(!wcscmp((PWSTR)Data, L"abc"), "The string has no end\n");
    Size = 3 * sizeof(WCHAR);
    Error = ORGetValue(Key, NULL, L"Open", NULL, Data, &Size);
    ok(Error == ERROR_MORE_DATA, "Got error %lu\n", Error);

    Size = 0;
    Error = ORGetValue(Key, NULL, L"Empty", &Type, NULL, &Size);
    ok(Error == ERROR_SUCCESS && !Size, "Got error %lu, size %lu\n", Error, Size);

    Size = sizeof(Data);
    Error = ORGetValue(Key, NULL, L"Big \x03b1", &Type, Data, &Size);
    ok(Error == ERROR_SUCCESS && Size == sizeof(Big), "Got error %lu, size %lu\n", Error, Size);
    ok(!memcmp(Data, Big, sizeof(Big)), "The big value has changed\n");

    Error = ORGetVirtualFlags(Key, &Flags);
    ok(Error == ERROR_SUCCESS && Flags == 2, "Got error %lu, flags %lu\n", Error, Flags);

    Size = sizeof(Data);
    Error = ORGetKeySecurity(Key, DACL_SECURITY_INFORMATION, Descriptor, &Size);
    ok(Error == ERROR_SUCCESS, "Got error %lu\n", Error);
    if (!Error && ConvertSecurityDescriptorToStringSecurityDescriptorW(Descriptor, SDDL_REVISION_1, DACL_SECURITY_INFORMATION, &String, NULL))
    {
        ok(!wcscmp(String, L"D:P(A;;KA;;;SY)"), "Got %ls\n", String);
        LocalFree(String);
    }
    Size = 4;
    Error = ORGetKeySecurity(Key, DACL_SECURITY_INFORMATION, Descriptor, &Size);
    ok(Error == ERROR_INSUFFICIENT_BUFFER && Size > 4, "Got error %lu, size %lu\n", Error, Size);
    ORCloseKey(Key);

    Error = OROpenKey(Root, L"Many", &Key);
    ok(Error == ERROR_SUCCESS, "Got error %lu\n", Error);
    Error = ORQueryInfoKey(Key, NULL, NULL, &SubKeys, &MaxName, NULL, NULL, NULL, NULL, NULL, NULL);
    ok(Error == ERROR_SUCCESS && SubKeys == KEY_TOTAL && MaxName == 7, "Got error %lu, %lu keys, %lu\n", Error, SubKeys, MaxName);
    for (i = 0; ; i++)
    {
        Size = ARRAYSIZE(Name);
        Error = OREnumKey(Key, i, Name, &Size, NULL, NULL, NULL);
        if (Error)
            break;
        if (_wcsicmp(Last, Name) >= 0)
            break;
        wcscpy(Last, Name);
    }
    ok(Error == ERROR_NO_MORE_ITEMS && i == KEY_TOTAL, "Got error %lu after %lu keys, last %ls\n", Error, i, Last);
    ORCloseKey(Key);

    Error = ORCloseHive(Root);
    ok(Error == ERROR_SUCCESS, "Got error %lu\n", Error);
}

static void Test_Damaged(void)
{
    ORHKEY Root;
    HANDLE File;
    DWORD Error, Done = 0, Size;
    BYTE Byte = 0xff;
    BOOL Changed;

    File = CreateFileW(HiveName, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    ok(File != INVALID_HANDLE_VALUE, "Error %lu\n", GetLastError());
    if (File == INVALID_HANDLE_VALUE)
        return;
    Changed = SetFilePointer(File, 40, NULL, FILE_BEGIN) == 40;
    ok(Changed, "Seek: error %lu\n", GetLastError());
    if (Changed)
    {
        Changed = WriteFile(File, &Byte, 1, &Done, NULL) && Done == 1;
        ok(Changed, "Write: error %lu, %lu bytes\n", GetLastError(), Done);
    }
    CloseHandle(File);

    if (Changed)
    {
        Root = (ORHKEY)1;
        Error = OROpenHive(HiveName, &Root);
        ok(Error != ERROR_SUCCESS, "A hive with a wrong checksum was opened\n");
        ok(!Root, "Got %p\n", Root);
    }

    File = CreateFileW(HiveName, GENERIC_WRITE, 0, NULL, TRUNCATE_EXISTING, 0, NULL);
    ok(File != INVALID_HANDLE_VALUE, "Truncate: error %lu\n", GetLastError());
    if (File == INVALID_HANDLE_VALUE)
        return;
    Size = GetFileSize(File, NULL);
    ok(Size == 0, "The file still has %lu bytes\n", Size);
    CloseHandle(File);
    if (Size)
        return;
    Error = OROpenHive(HiveName, &Root);
    ok(Error != ERROR_SUCCESS, "An empty file was opened\n");
}

/* The kernel must be able to load what the library writes */
static void Test_Kernel(void)
{
    HKEY Key, Vendor;
    DWORD Size = sizeof(Big), Keys = 0;
    static BYTE Data[sizeof(Big)];
    LONG Error;

    Error = RegLoadAppKeyW(HiveName, &Key, KEY_READ, 0, 0);
    ok(Error == ERROR_SUCCESS, "Got error %ld\n", Error);
    if (Error)
        return;

    Error = RegOpenKeyExW(Key, L"Software\\Vendor", 0, KEY_READ, &Vendor);
    ok(Error == ERROR_SUCCESS || Error == ERROR_ACCESS_DENIED, "Got error %ld\n", Error);
    if (!Error)
    {
        Error = RegQueryValueExW(Vendor, L"Big \x03b1", NULL, NULL, Data, &Size);
        ok(Error == ERROR_SUCCESS && !memcmp(Data, Big, sizeof(Big)), "Got error %ld, size %lu\n", Error, Size);
        RegCloseKey(Vendor);
    }

    Error = RegOpenKeyExW(Key, L"Many", 0, KEY_READ, &Vendor);
    ok(Error == ERROR_SUCCESS, "Got error %ld\n", Error);
    if (!Error)
    {
        RegQueryInfoKeyW(Vendor, NULL, NULL, NULL, &Keys, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
        ok(Keys == KEY_TOTAL, "Got %lu keys\n", Keys);
        RegCloseKey(Vendor);
    }
    RegCloseKey(Key);
}

/* Only for a hive this run created: removes it and the logs the kernel adds next to it, "hive.*" and "hive{*" */
static void Remove_Hive(void)
{
    WCHAR Path[MAX_PATH];
    WIN32_FIND_DATAW Data;
    HANDLE Find;

    wsprintfW(Path, L"%s*", HiveName);
    Find = FindFirstFileW(Path, &Data);
    if (Find != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (Data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                continue;
            if (Data.cFileName[4] && Data.cFileName[4] != L'.' && Data.cFileName[4] != L'{')
                continue;
            wsprintfW(Path, L"%s\\%s", Folder, Data.cFileName);
            ok(DeleteFileW(Path), "%ls was not deleted: error %lu\n", Path, GetLastError());
        } while (FindNextFileW(Find, &Data));
        FindClose(Find);
    }
}

START_TEST(offreg)
{
    WCHAR Temp[MAX_PATH - 64];
    DWORD Length;

    Length = GetTempPathW(ARRAYSIZE(Temp), Temp);
    ok(Length && Length < ARRAYSIZE(Temp), "Temporary path: %lu, error %lu\n", Length, GetLastError());
    if (!Length || Length >= ARRAYSIZE(Temp))
        return;
    wsprintfW(Folder, L"%soffreg_%lu_%lu", Temp, GetCurrentProcessId(), GetTickCount());
    wsprintfW(HiveName, L"%s\\hive", Folder);
    if (!CreateDirectoryW(Folder, NULL))
    {
        ok(FALSE, "No new folder %ls: error %lu\n", Folder, GetLastError());
        return;
    }

    if (Test_Build())
    {
        Test_Read();
        Test_Kernel();
        Test_Damaged();
        Remove_Hive();
    }
    ok(RemoveDirectoryW(Folder), "The folder was not deleted: error %lu\n", GetLastError());
}
