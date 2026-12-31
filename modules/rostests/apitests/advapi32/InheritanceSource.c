/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test GetInheritanceSourceW with files and registry keys
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <aclapi.h>
#include <sddl.h>

static GENERIC_MAPPING FileMapping = {FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE, FILE_ALL_ACCESS};
static GENERIC_MAPPING KeyMapping = {KEY_READ, KEY_WRITE, KEY_EXECUTE, KEY_ALL_ACCESS};

static BOOL MakeAttributes(PCWSTR Text, SECURITY_ATTRIBUTES *Attributes)
{
    Attributes->nLength = sizeof(*Attributes);
    Attributes->bInheritHandle = FALSE;
    Attributes->lpSecurityDescriptor = NULL;
    return ConvertStringSecurityDescriptorToSecurityDescriptorW(Text, SDDL_REVISION_1,
                                                                &Attributes->lpSecurityDescriptor, NULL);
}

static LONG FindGap(PCWSTR Name, SE_OBJECT_TYPE Type, BOOL Container, WELL_KNOWN_SID_TYPE Account, PWSTR Ancestor)
{
    PINHERITED_FROMW Sources;
    PSECURITY_DESCRIPTOR Descriptor;
    BYTE Sid[SECURITY_MAX_SID_SIZE];
    DWORD Size = sizeof(Sid), Error, Index;
    LONG Gap = -100;
    PACL Dacl;

    *Ancestor = 0;
    ok(CreateWellKnownSid(Account, NULL, Sid, &Size), "CreateWellKnownSid: %lu\n", GetLastError());
    Error = GetNamedSecurityInfoW((PWSTR)Name, Type, DACL_SECURITY_INFORMATION, NULL, NULL, &Dacl, NULL, &Descriptor);
    ok(Error == ERROR_SUCCESS, "%ls: GetNamedSecurityInfoW: %lu\n", Name, Error);
    if (Error != ERROR_SUCCESS)
        return Gap;
    Sources = LocalAlloc(LMEM_FIXED, Dacl->AceCount * sizeof(*Sources));
    FillMemory(Sources, Dacl->AceCount * sizeof(*Sources), 0x55);
    Error = GetInheritanceSourceW((PWSTR)Name, Type, DACL_SECURITY_INFORMATION, Container, NULL, 0, Dacl, NULL,
                                  Type == SE_FILE_OBJECT ? &FileMapping : &KeyMapping, Sources);
    ok(Error == ERROR_SUCCESS, "%ls: GetInheritanceSourceW: %lu\n", Name, Error);
    for (Index = 0; Error == ERROR_SUCCESS && Index < Dacl->AceCount; Index++)
    {
        PACCESS_ALLOWED_ACE Ace;

        ok(GetAce(Dacl, Index, (PVOID *)&Ace), "GetAce: %lu\n", GetLastError());
        ok((Sources[Index].GenerationGap == 0) == !(Ace->Header.AceFlags & INHERITED_ACE), "%ls: ACE %lu: gap %ld\n",
           Name, Index, Sources[Index].GenerationGap);
        ok((Sources[Index].GenerationGap > 0) == (Sources[Index].AncestorName != NULL), "%ls: ACE %lu: name %p\n",
           Name, Index, Sources[Index].AncestorName);
        if (EqualSid(&Ace->SidStart, Sid))
        {
            Gap = Sources[Index].GenerationGap;
            if (Sources[Index].AncestorName != NULL)
                lstrcpynW(Ancestor, Sources[Index].AncestorName, MAX_PATH);
        }
    }
    if (Error == ERROR_SUCCESS)
        ok(FreeInheritedFromArray(Sources, Dacl->AceCount, NULL) == ERROR_SUCCESS, "FreeInheritedFromArray failed\n");
    LocalFree(Sources);
    LocalFree(Descriptor);
    return Gap;
}

static BOOL SameDirectory(PCWSTR First, PCWSTR Second)
{
    SIZE_T Length = wcslen(Second);

    return _wcsnicmp(First, Second, Length) == 0 && (First[Length] == 0 || wcscmp(First + Length, L"\\") == 0);
}

static void TestFiles(void)
{
    WCHAR Temp[MAX_PATH], Top[MAX_PATH], Middle[MAX_PATH], File[MAX_PATH], Ancestor[MAX_PATH];
    SECURITY_ATTRIBUTES Attributes;
    HANDLE Handle;
    LONG Gap;

    GetTempPathW(_countof(Temp), Temp);
    GetLongPathNameW(Temp, Temp, _countof(Temp));
    _snwprintf(Top, _countof(Top), L"%sInherit%lu", Temp, GetCurrentProcessId());
    _snwprintf(Middle, _countof(Middle), L"%s\\middle", Top);
    _snwprintf(File, _countof(File), L"%s\\file.txt", Middle);

    if (!MakeAttributes(L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;WD)", &Attributes))
        return;
    ok(CreateDirectoryW(Top, &Attributes), "CreateDirectoryW: %lu\n", GetLastError());
    LocalFree(Attributes.lpSecurityDescriptor);
    if (!MakeAttributes(L"D:AI(A;OICI;FR;;;AU)(A;CI;FR;;;NU)", &Attributes))
        return;
    ok(CreateDirectoryW(Middle, &Attributes), "CreateDirectoryW: %lu\n", GetLastError());
    LocalFree(Attributes.lpSecurityDescriptor);
    Handle = CreateFileW(File, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    ok(Handle != INVALID_HANDLE_VALUE, "CreateFileW: %lu\n", GetLastError());
    CloseHandle(Handle);

    Gap = FindGap(File, SE_FILE_OBJECT, FALSE, WinAuthenticatedUserSid, Ancestor);
    ok(Gap == 1 && SameDirectory(Ancestor, Middle), "Parent: %ld, %ls\n", Gap, Ancestor);
    Gap = FindGap(File, SE_FILE_OBJECT, FALSE, WinNetworkSid, Ancestor);
    ok(Gap == -100, "A container entry reached the file: %ld\n", Gap);
    Gap = FindGap(Middle, SE_FILE_OBJECT, TRUE, WinAuthenticatedUserSid, Ancestor);
    ok(Gap == 0 && *Ancestor == 0, "Explicit: %ld, %ls\n", Gap, Ancestor);
    Gap = FindGap(Top, SE_FILE_OBJECT, TRUE, WinWorldSid, Ancestor);
    ok(Gap == 0 && *Ancestor == 0, "Protected: %ld, %ls\n", Gap, Ancestor);

    ok(DeleteFileW(File), "DeleteFileW: %lu\n", GetLastError());
    ok(RemoveDirectoryW(Middle), "RemoveDirectoryW: %lu\n", GetLastError());
    ok(CreateDirectoryW(Middle, NULL), "CreateDirectoryW: %lu\n", GetLastError());
    Handle = CreateFileW(File, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    ok(Handle != INVALID_HANDLE_VALUE, "CreateFileW: %lu\n", GetLastError());
    CloseHandle(Handle);
    Gap = FindGap(Middle, SE_FILE_OBJECT, TRUE, WinWorldSid, Ancestor);
    ok(Gap == 1 && SameDirectory(Ancestor, Top), "Directory: %ld, %ls\n", Gap, Ancestor);
    Gap = FindGap(File, SE_FILE_OBJECT, FALSE, WinWorldSid, Ancestor);
    ok(Gap == 2 && SameDirectory(Ancestor, Top), "Grandparent: %ld, %ls\n", Gap, Ancestor);

    DeleteFileW(File);
    RemoveDirectoryW(Middle);
    ok(RemoveDirectoryW(Top), "RemoveDirectoryW: %lu\n", GetLastError());
}

static void TestKeys(void)
{
    static const WCHAR Path[] = L"Software\\LiberNTInherit";
    SECURITY_ATTRIBUTES Attributes;
    WCHAR Ancestor[MAX_PATH];
    HKEY Key, Child;
    LONG Gap;

    if (!MakeAttributes(L"D:P(A;CI;KA;;;SY)(A;CI;KA;;;BA)(A;CI;KA;;;WD)", &Attributes))
        return;
    ok(RegCreateKeyExW(HKEY_CURRENT_USER, Path, 0, NULL, 0, KEY_ALL_ACCESS, &Attributes, &Key, NULL) == ERROR_SUCCESS,
       "No key\n");
    LocalFree(Attributes.lpSecurityDescriptor);
    ok(RegCreateKeyExW(Key, L"a\\b", 0, NULL, 0, KEY_ALL_ACCESS, NULL, &Child, NULL) == ERROR_SUCCESS, "No child\n");
    RegCloseKey(Child);

    Gap = FindGap(L"CURRENT_USER\\Software\\LiberNTInherit\\a\\b", SE_REGISTRY_KEY, TRUE, WinWorldSid, Ancestor);
    ok(Gap == 2 && !_wcsicmp(Ancestor, L"CURRENT_USER\\Software\\LiberNTInherit"), "Key: %ld, %ls\n", Gap, Ancestor);
    Gap = FindGap(L"CURRENT_USER\\Software\\LiberNTInherit", SE_REGISTRY_KEY, TRUE, WinWorldSid, Ancestor);
    ok(Gap == 0, "Explicit key: %ld\n", Gap);

    RegDeleteKeyW(Key, L"a\\b");
    RegDeleteKeyW(Key, L"a");
    RegCloseKey(Key);
    RegDeleteKeyW(HKEY_CURRENT_USER, Path);
}

static void TestParameters(void)
{
    WCHAR Directory[MAX_PATH], Missing[] = L"C:\\LiberNT.no.such.file";
    INHERITED_FROMW Source;
    BYTE Buffer[64];
    PACL Acl = (PACL)Buffer;
    DWORD Error;

    GetWindowsDirectoryW(Directory, _countof(Directory));
    ok(InitializeAcl(Acl, sizeof(Buffer), ACL_REVISION), "InitializeAcl: %lu\n", GetLastError());
    Error = GetInheritanceSourceW(Directory, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, TRUE, NULL, 0, Acl, NULL,
                                  &FileMapping, &Source);
    ok(Error == ERROR_SUCCESS, "Empty list: %lu\n", Error);
    Error = GetInheritanceSourceW(Missing, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, FALSE, NULL, 0, Acl, NULL,
                                  &FileMapping, &Source);
    ok(Error != ERROR_SUCCESS, "A missing file has a source\n");
    Error = GetInheritanceSourceA("C:\\", SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, TRUE, NULL, 0, Acl, NULL,
                                  &FileMapping, (PINHERITED_FROMA)&Source);
    ok(Error == ERROR_CALL_NOT_IMPLEMENTED, "GetInheritanceSourceA: %lu\n", Error);
}

START_TEST(InheritanceSource)
{
    TestParameters();
    TestFiles();
    TestKeys();
}
