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

static BOOL MakeFile(PCWSTR Name)
{
    HANDLE Handle = CreateFileW(Name, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);

    ok(Handle != INVALID_HANDLE_VALUE, "CreateFileW: %lu\n", GetLastError());
    if (Handle == INVALID_HANDLE_VALUE)
        return FALSE;
    CloseHandle(Handle);
    return TRUE;
}

static BOOL MakeDirectory(PCWSTR Name, PCWSTR Security)
{
    SECURITY_ATTRIBUTES Attributes;
    BOOL Made;

    if (Security != NULL && !MakeAttributes(Security, &Attributes))
    {
        ok(FALSE, "%ls: %lu\n", Security, GetLastError());
        return FALSE;
    }
    Made = CreateDirectoryW(Name, Security != NULL ? &Attributes : NULL);
    ok(Made, "CreateDirectoryW: %lu\n", GetLastError());
    if (Security != NULL)
        LocalFree(Attributes.lpSecurityDescriptor);
    return Made;
}

static void TestExplicitFolder(PCWSTR Top, PCWSTR Middle, PCWSTR File)
{
    WCHAR Ancestor[MAX_PATH];
    LONG Gap;

    /* A given list is taken as it is, so it has to let the test itself create and delete */
    if (!MakeDirectory(Middle, L"D:AI(A;;FA;;;SY)(A;;FA;;;BA)(A;;FA;;;WD)(A;OICI;FR;;;AU)(A;CI;FR;;;NU)"))
        return;
    if (MakeFile(File))
    {
        Gap = FindGap(File, SE_FILE_OBJECT, FALSE, WinAuthenticatedUserSid, Ancestor);
        ok(Gap == 1 && SameDirectory(Ancestor, Middle), "Parent: %ld, %ls\n", Gap, Ancestor);
        Gap = FindGap(File, SE_FILE_OBJECT, FALSE, WinNetworkSid, Ancestor);
        ok(Gap == -100, "A container entry reached the file: %ld\n", Gap);
        ok(DeleteFileW(File), "DeleteFileW: %lu\n", GetLastError());
    }
    Gap = FindGap(Middle, SE_FILE_OBJECT, TRUE, WinAuthenticatedUserSid, Ancestor);
    ok(Gap == 0 && *Ancestor == 0, "Explicit: %ld, %ls\n", Gap, Ancestor);
    Gap = FindGap(Top, SE_FILE_OBJECT, TRUE, WinWorldSid, Ancestor);
    ok(Gap == 0 && *Ancestor == 0, "Protected: %ld, %ls\n", Gap, Ancestor);
    ok(RemoveDirectoryW(Middle), "RemoveDirectoryW: %lu\n", GetLastError());
}

static void TestInheritingFolder(PCWSTR Top, PCWSTR Middle, PCWSTR File)
{
    WCHAR Ancestor[MAX_PATH];
    LONG Gap;

    if (!MakeDirectory(Middle, NULL))
        return;
    Gap = FindGap(Middle, SE_FILE_OBJECT, TRUE, WinWorldSid, Ancestor);
    ok(Gap == 1 && SameDirectory(Ancestor, Top), "Directory: %ld, %ls\n", Gap, Ancestor);
    if (MakeFile(File))
    {
        Gap = FindGap(File, SE_FILE_OBJECT, FALSE, WinWorldSid, Ancestor);
        ok(Gap == 2 && SameDirectory(Ancestor, Top), "Grandparent: %ld, %ls\n", Gap, Ancestor);
        ok(DeleteFileW(File), "DeleteFileW: %lu\n", GetLastError());
    }
    ok(RemoveDirectoryW(Middle), "RemoveDirectoryW: %lu\n", GetLastError());
}

static void TestFiles(void)
{
    WCHAR Short[MAX_PATH], Temp[MAX_PATH], Top[MAX_PATH], Middle[MAX_PATH], File[MAX_PATH];
    DWORD Length;

    Length = GetTempPathW(_countof(Short), Short);
    if (Length != 0 && Length < _countof(Short))
        Length = GetLongPathNameW(Short, Temp, _countof(Temp));
    if (Length == 0 || Length >= _countof(Temp))
    {
        skip("No usable temporary folder: length %lu, error %lu\n", Length, GetLastError());
        return;
    }
    if (FAILED(StringCchPrintfW(Top, _countof(Top), L"%sInherit%08lx%08lx", Temp, GetCurrentProcessId(),
                                GetTickCount())) ||
        FAILED(StringCchPrintfW(Middle, _countof(Middle), L"%s\\middle", Top)) ||
        FAILED(StringCchPrintfW(File, _countof(File), L"%s\\file.txt", Middle)))
    {
        skip("The temporary folder %ls is too long\n", Temp);
        return;
    }

    if (!MakeDirectory(Top, L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;WD)"))
        return;
    TestExplicitFolder(Top, Middle, File);
    TestInheritingFolder(Top, Middle, File);
    ok(RemoveDirectoryW(Top), "RemoveDirectoryW: %lu\n", GetLastError());
}

static void TestKeys(void)
{
    WCHAR Path[64], Name[96], ChildName[96], Ancestor[MAX_PATH];
    SECURITY_ATTRIBUTES Attributes;
    BOOL Present, Defaulted;
    DWORD Disposition = 0, Error;
    HKEY Key, Child;
    PACL Dacl = NULL;
    LONG Gap;

    _snwprintf(Path, _countof(Path), L"Software\\LiberNTInherit%08lx%08lx", GetCurrentProcessId(), GetTickCount());
    _snwprintf(Name, _countof(Name), L"CURRENT_USER\\%s", Path);
    _snwprintf(ChildName, _countof(ChildName), L"%s\\a\\b", Name);
    if (!MakeAttributes(L"D:P(A;CI;KA;;;SY)(A;CI;KA;;;BA)(A;CI;KA;;;WD)", &Attributes))
    {
        ok(FALSE, "No descriptor: %lu\n", GetLastError());
        return;
    }
    Error = RegCreateKeyExW(HKEY_CURRENT_USER, Path, 0, NULL, 0, KEY_ALL_ACCESS, &Attributes, &Key, &Disposition);
    ok(Error == ERROR_SUCCESS, "No key: %lu\n", Error);
    if (Error != ERROR_SUCCESS)
    {
        LocalFree(Attributes.lpSecurityDescriptor);
        return;
    }
    ok(Disposition == REG_CREATED_NEW_KEY, "%ls exists\n", Path);
    if (Disposition != REG_CREATED_NEW_KEY)
    {
        LocalFree(Attributes.lpSecurityDescriptor);
        RegCloseKey(Key);
        return;
    }
    /* Only SetSecurityInfo makes the list auto-inherited, and only then do new keys below mark what they inherit */
    GetSecurityDescriptorDacl(Attributes.lpSecurityDescriptor, &Present, &Dacl, &Defaulted);
    Error = SetSecurityInfo(Key, SE_REGISTRY_KEY, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, NULL,
                            NULL, Dacl, NULL);
    ok(Error == ERROR_SUCCESS, "SetSecurityInfo: %lu\n", Error);
    LocalFree(Attributes.lpSecurityDescriptor);
    Error = RegCreateKeyExW(Key, L"a\\b", 0, NULL, 0, KEY_ALL_ACCESS, NULL, &Child, NULL);
    ok(Error == ERROR_SUCCESS, "No child: %lu\n", Error);
    if (Error == ERROR_SUCCESS)
    {
        RegCloseKey(Child);
        Gap = FindGap(ChildName, SE_REGISTRY_KEY, TRUE, WinWorldSid, Ancestor);
        ok(Gap == 2 && !_wcsicmp(Ancestor, Name), "Key: %ld, %ls\n", Gap, Ancestor);
    }
    Gap = FindGap(Name, SE_REGISTRY_KEY, TRUE, WinWorldSid, Ancestor);
    ok(Gap == 0, "Explicit key: %ld\n", Gap);

    RegDeleteKeyW(Key, L"a\\b");
    RegDeleteKeyW(Key, L"a");
    RegCloseKey(Key);
    ok(RegDeleteKeyW(HKEY_CURRENT_USER, Path) == ERROR_SUCCESS, "%ls stays\n", Path);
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
