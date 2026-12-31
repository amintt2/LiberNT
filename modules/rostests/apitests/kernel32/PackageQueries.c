/*
 * PROJECT:     LiberNT API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for package identifiers, package locations and the information of an installed package
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <appmodel.h>
#include <sddl.h>

#define FULL_NAME L"LiberNT.PackageQueries_1.2.3.4_x64__3m4fkjhr2ab88"
#define FAMILY_NAME L"LiberNT.PackageQueries_3m4fkjhr2ab88"
#define PUBLISHER L"CN=LiberNT Test"
#define INDEX_KEY L"SOFTWARE\\LiberNT\\AppModel"

typedef LONG (WINAPI *PFN_NAME_FROM_ID)(const PACKAGE_ID *, UINT32 *, PWSTR);
typedef LONG (WINAPI *PFN_SPLIT_FAMILY)(PCWSTR, UINT32 *, PWSTR, UINT32 *, PWSTR);
typedef LONG (WINAPI *PFN_VERIFY_ID)(const PACKAGE_ID *);
typedef LONG (WINAPI *PFN_PATH_FROM_ID)(const PACKAGE_ID *, UINT32, UINT32 *, PWSTR);
typedef LONG (WINAPI *PFN_PATH2)(PCWSTR, PackagePathType, UINT32 *, PWSTR);
typedef LONG (WINAPI *PFN_PATH)(PCWSTR, UINT32 *, PWSTR);
typedef LONG (WINAPI *PFN_CURRENT_PATH2)(PackagePathType, UINT32 *, PWSTR);
typedef LONG (WINAPI *PFN_ORIGIN)(PCWSTR, PackageOrigin *);
typedef HRESULT (WINAPI *PFN_ISMSIX)(PCWSTR, BOOL *);
typedef LONG (WINAPI *PFN_OPEN)(PCWSTR, UINT32, PACKAGE_INFO_REFERENCE *);
typedef LONG (WINAPI *PFN_OPEN_USER)(PSID, PCWSTR, UINT32, PACKAGE_INFO_REFERENCE *);
typedef LONG (WINAPI *PFN_INFO)(PACKAGE_INFO_REFERENCE, UINT32, UINT32 *, BYTE *, UINT32 *);
typedef LONG (WINAPI *PFN_INFO2)(PACKAGE_INFO_REFERENCE, UINT32, PackagePathType, UINT32 *, BYTE *, UINT32 *);
typedef LONG (WINAPI *PFN_IDS)(PACKAGE_INFO_REFERENCE, UINT32 *, BYTE *, UINT32 *);
typedef LONG (WINAPI *PFN_CLOSE)(PACKAGE_INFO_REFERENCE);
typedef LONG (WINAPI *PFN_POLICY)(HANDLE, int *);

static HMODULE Kernel32;

static
PVOID
Load(
    _In_ PCSTR Name)
{
    PVOID Function = (PVOID)GetProcAddress(Kernel32, Name);

    ok(Function != NULL, "kernel32 lacks %s\n", Name);
    return Function;
}

static
VOID
TestIdentifiers(VOID)
{
    PFN_NAME_FROM_ID FullName = Load("PackageFullNameFromId");
    PFN_SPLIT_FAMILY Split = Load("PackageNameAndPublisherIdFromFamilyName");
    PFN_VERIFY_ID Verify = Load("VerifyPackageId");
    PFN_PATH_FROM_ID PathFromId = Load("GetPackagePath");
    WCHAR Name[128], Publisher[32];
    UINT32 Length, PublisherLength;
    PACKAGE_ID Id = { 0 };

    if (!FullName || !Split || !Verify || !PathFromId)
        return;

    Id.name = (PWSTR)L"LiberNT.PackageQueries";
    Id.publisher = (PWSTR)PUBLISHER;
    Id.processorArchitecture = PROCESSOR_ARCHITECTURE_AMD64;
    Id.version.Major = 1;
    Id.version.Minor = 2;
    Id.version.Build = 3;
    Id.version.Revision = 4;
    Length = 0;
    ok_long(FullName(&Id, &Length, NULL), ERROR_INSUFFICIENT_BUFFER);
    ok_int(Length, ARRAYSIZE(FULL_NAME));
    Name[0] = UNICODE_NULL;
    ok_long(FullName(&Id, &Length, Name), ERROR_SUCCESS);
    ok_wstr(Name, FULL_NAME);
    ok_int(Length, ARRAYSIZE(FULL_NAME));
    Length = ARRAYSIZE(FULL_NAME) - 1;
    ok_long(FullName(&Id, &Length, Name), ERROR_INSUFFICIENT_BUFFER);
    ok_int(Length, ARRAYSIZE(FULL_NAME));
    ok_long(FullName(&Id, NULL, Name), ERROR_INVALID_PARAMETER);
    ok_long(FullName(NULL, &Length, Name), ERROR_INVALID_PARAMETER);
    ok_long(FullName(&Id, &Length, NULL), ERROR_INVALID_PARAMETER);

    Id.resourceId = (PWSTR)L"split.fr";
    Id.processorArchitecture = PROCESSOR_ARCHITECTURE_NEUTRAL;
    Length = ARRAYSIZE(Name);
    ok_long(FullName(&Id, &Length, Name), ERROR_SUCCESS);
    ok_wstr(Name, L"LiberNT.PackageQueries_1.2.3.4_neutral_split.fr_3m4fkjhr2ab88");
    Id.resourceId = NULL;
    Id.processorArchitecture = PROCESSOR_ARCHITECTURE_AMD64;

    ok_long(Verify(&Id), ERROR_SUCCESS);
    ok_long(Verify(NULL), ERROR_INVALID_PARAMETER);
    Id.name = (PWSTR)L"Has_Underscore";
    ok_long(Verify(&Id), ERROR_INVALID_PARAMETER);
    Id.name = (PWSTR)L"ab";
    ok_long(Verify(&Id), ERROR_INVALID_PARAMETER);
    Id.name = NULL;
    ok_long(Verify(&Id), ERROR_INVALID_PARAMETER);
    Id.name = (PWSTR)L"LiberNT.PackageQueries";
    Id.processorArchitecture = 0x1234;
    ok_long(Verify(&Id), ERROR_INVALID_PARAMETER);
    Id.processorArchitecture = PROCESSOR_ARCHITECTURE_AMD64;

    Length = 0;
    ok_long(PathFromId(&Id, 0, &Length, NULL), ERROR_NOT_FOUND);
    ok_long(PathFromId(NULL, 0, &Length, NULL), ERROR_INVALID_PARAMETER);
    ok_long(PathFromId(&Id, 0, NULL, NULL), ERROR_INVALID_PARAMETER);

    Length = PublisherLength = 0;
    ok_long(Split(FAMILY_NAME, &Length, NULL, &PublisherLength, NULL), ERROR_INSUFFICIENT_BUFFER);
    ok_int(Length, ARRAYSIZE(L"LiberNT.PackageQueries"));
    ok_int(PublisherLength, 14);
    ok_long(Split(FAMILY_NAME, &Length, Name, &PublisherLength, Publisher), ERROR_SUCCESS);
    ok_wstr(Name, L"LiberNT.PackageQueries");
    ok_wstr(Publisher, L"3m4fkjhr2ab88");
    PublisherLength = 13;
    ok_long(Split(FAMILY_NAME, &Length, Name, &PublisherLength, Publisher), ERROR_INSUFFICIENT_BUFFER);
    ok_int(PublisherLength, 14);
    ok_long(Split(L"nofamily", &Length, Name, &PublisherLength, Publisher), ERROR_INVALID_PARAMETER);
    ok_long(Split(NULL, &Length, Name, &PublisherLength, Publisher), ERROR_INVALID_PARAMETER);
}

static
VOID
TestMissingPackage(VOID)
{
    PFN_PATH2 Path2 = Load("GetPackagePathByFullName2");
    PFN_PATH2 StagedPath2 = Load("GetStagedPackagePathByFullName2");
    PFN_CURRENT_PATH2 CurrentPath2 = Load("GetCurrentPackagePath2");
    PFN_ORIGIN Origin = Load("GetStagedPackageOrigin");
    PackageOrigin Value;
    UINT32 Length;

    if (!Path2 || !StagedPath2 || !CurrentPath2 || !Origin)
        return;

    Length = 0;
    ok_long(Path2(FULL_NAME, PackagePathType_Install, &Length, NULL), ERROR_NOT_FOUND);
    ok_long(Path2(FULL_NAME, PackagePathType_Effective, &Length, NULL), ERROR_NOT_FOUND);
    ok_long(StagedPath2(FULL_NAME, PackagePathType_Install, &Length, NULL), ERROR_NOT_FOUND);
    ok_long(Path2(L"bad", PackagePathType_Install, &Length, NULL), ERROR_INVALID_PARAMETER);
    ok_long(CurrentPath2(PackagePathType_Install, &Length, NULL), APPMODEL_ERROR_NO_PACKAGE);
    ok_long(CurrentPath2(PackagePathType_Effective, &Length, NULL), APPMODEL_ERROR_NO_PACKAGE);
    ok_long(Origin(FULL_NAME, &Value), ERROR_NOT_FOUND);
    ok_long(Origin(L"bad", &Value), ERROR_INVALID_PARAMETER);
}

static
VOID
TestPolicies(VOID)
{
    static const struct
    {
        PCSTR Name;
        int Expected;
    } Policies[] =
    {
        { "AppPolicyGetClrCompat", AppPolicyClrCompat_ClassicDesktop },
        { "AppPolicyGetCreateFileAccess", AppPolicyCreateFileAccess_Full },
        { "AppPolicyGetLifecycleManagement", AppPolicyLifecycleManagement_Unmanaged },
    };
    PFN_POLICY Policy;
    HANDLE Token;
    ULONG Index;
    int Value;

    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &Token))
    {
        ok(FALSE, "OpenProcessToken failed: %lu\n", GetLastError());
        return;
    }
    for (Index = 0; Index < ARRAYSIZE(Policies); Index++)
    {
        Policy = Load(Policies[Index].Name);
        if (!Policy)
            continue;
        Value = 0xdead;
        ok_long(Policy(Token, &Value), ERROR_SUCCESS);
        ok(Value == Policies[Index].Expected, "%s: policy %d\n", Policies[Index].Name, Value);
        ok_long(Policy(NULL, &Value), ERROR_INVALID_PARAMETER);
        ok_long(Policy(Token, NULL), ERROR_INVALID_PARAMETER);
    }
    CloseHandle(Token);
}

static
BOOL
WriteManifest(
    _In_ PCWSTR Folder,
    _In_ PCSTR Text)
{
    WCHAR Path[MAX_PATH];
    HANDLE File;
    DWORD Written;
    BOOL Success;

    StringCchPrintfW(Path, ARRAYSIZE(Path), L"%s\\AppxManifest.xml", Folder);
    File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    Success = WriteFile(File, Text, (DWORD)strlen(Text), &Written, NULL);
    CloseHandle(File);
    return Success;
}

/* Only a key that did not exist counts, so that the test never deletes the entry of a real package */
static
BOOL
CreateIndexEntry(
    _In_ PCWSTR Key,
    _In_opt_ PCWSTR Folder)
{
    DWORD Ready = 2, Disposition;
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
    if (Folder && !Error)
        Error = RegSetValueExW(Handle, L"Publisher", 0, REG_SZ, (PBYTE)PUBLISHER, sizeof(PUBLISHER));
    if (!Error)
        Error = RegSetValueExW(Handle, L"State", 0, REG_DWORD, (PBYTE)&Ready, sizeof(Ready));
    RegCloseKey(Handle);
    ok_long(Error, ERROR_SUCCESS);
    return TRUE;
}

static
VOID
CheckApplications(
    _In_ PACKAGE_INFO_REFERENCE Reference,
    _In_ PCWSTR Folder)
{
    PFN_IDS GetIds = Load("GetPackageApplicationIds");
    UINT32 Size, Count, Required;
    PWSTR Buffer[64];

    if (!GetIds)
        return;

    ok(WriteManifest(Folder,
                     "<?xml version=\"1.0\"?><!-- <Applications><Application Id=\"No\"/></Applications> -->"
                     "<Package><Identity Name=\"a>b\"/><Applications>"
                     "<Application Id=\"First\" Executable=\"a.exe\"><VisualElements DisplayName='x'/>"
                     "<Extensions><Application Id=\"Inner\"/></Extensions></Application>"
                     "<Application\r\n Executable='b.exe' Id='Second.App'/>"
                     "</Applications><Extensions><Application Id=\"Outside\"/></Extensions></Package>"),
       "no manifest: %lu\n", GetLastError());
    Size = Count = 0;
    ok_long(GetIds(Reference, &Size, NULL, &Count), ERROR_INSUFFICIENT_BUFFER);
    ok_int(Count, 2);
    Required = 2 * sizeof(PWSTR) + sizeof(FAMILY_NAME L"!First") + sizeof(FAMILY_NAME L"!Second.App");
    ok_int(Size, Required);
    Size = sizeof(Buffer);
    if (GetIds(Reference, &Size, (PBYTE)Buffer, &Count) == ERROR_SUCCESS && Count == 2)
    {
        ok_wstr(Buffer[0], FAMILY_NAME L"!First");
        ok_wstr(Buffer[1], FAMILY_NAME L"!Second.App");
    }
    else
    {
        ok(FALSE, "no application IDs, %u bytes, %u\n", Size, Count);
    }

    ok(WriteManifest(Folder, "<Package><Properties/></Package>"), "no manifest: %lu\n", GetLastError());
    Size = 0;
    Count = 7;
    ok_long(GetIds(Reference, &Size, NULL, &Count), ERROR_SUCCESS);
    ok_int(Size, 0);
    ok_int(Count, 0);

    ok(WriteManifest(Folder, "<Package><Applications><Application Id=\"Open"), "no manifest: %lu\n", GetLastError());
    ok(GetIds(Reference, &Size, NULL, &Count) != ERROR_SUCCESS, "damaged manifest accepted\n");
}

static
VOID
CheckInstalled(
    _In_ PCWSTR Folder)
{
    PFN_OPEN Open = Load("OpenPackageInfoByFullName");
    PFN_OPEN_USER OpenUser = Load("OpenPackageInfoByFullNameForUser");
    PFN_INFO GetInfo = Load("GetPackageInfo");
    PFN_INFO2 GetInfo2 = Load("GetPackageInfo2");
    PFN_CLOSE Close = Load("ClosePackageInfo");
    PFN_PATH2 Path2 = Load("GetPackagePathByFullName2");
    PFN_ISMSIX IsMsix = Load("CheckIsMSIXPackage");
    PACKAGE_INFO_REFERENCE Reference = NULL;
    BYTE Buffer[2048];
    PACKAGE_INFO *Info = (PACKAGE_INFO *)Buffer;
    UINT32 Size, Count, Required;
    SID_IDENTIFIER_AUTHORITY World = { SECURITY_WORLD_SID_AUTHORITY };
    PSID Everyone;
    BOOL Result;

    if (!Open || !OpenUser || !GetInfo || !GetInfo2 || !Close || !Path2 || !IsMsix)
        return;

    Size = ARRAYSIZE(Buffer) / sizeof(WCHAR);
    ok_long(Path2(FULL_NAME, PackagePathType_Effective, &Size, (PWSTR)Buffer), ERROR_SUCCESS);
    ok_wstr((PWSTR)Buffer, Folder);
    ok_long(Path2(FULL_NAME, PackagePathType_Mutable, &Size, (PWSTR)Buffer), APPMODEL_ERROR_NO_MUTABLE_DIRECTORY);
    Result = FALSE;
    ok_hex(IsMsix(FULL_NAME, &Result), S_OK);
    ok(Result, "not an MSIX package\n");

    if (AllocateAndInitializeSid(&World, 1, SECURITY_WORLD_RID, 0, 0, 0, 0, 0, 0, 0, &Everyone))
    {
        ok_long(OpenUser(Everyone, FULL_NAME, 0, &Reference), ERROR_NOT_FOUND);
        FreeSid(Everyone);
    }

    ok_long(Open(FULL_NAME, 0, &Reference), ERROR_SUCCESS);
    if (!Reference)
        return;

    Required = Count = 0;
    ok_long(GetInfo(Reference, PACKAGE_FILTER_HEAD, &Required, NULL, &Count), ERROR_INSUFFICIENT_BUFFER);
    ok_int(Count, 1);
    ok(Required > sizeof(*Info) && Required <= sizeof(Buffer), "%u bytes\n", Required);
    memset(Buffer, 0xcc, sizeof(Buffer));
    Size = Required;
    ok_long(GetInfo(Reference, PACKAGE_FILTER_HEAD, &Size, Buffer, &Count), ERROR_SUCCESS);
    ok(Buffer[Required] == 0xcc && Buffer[Required - 1] != 0xcc, "%u bytes do not end the data\n", Required);
    ok_wstr(Info->path, Folder);
    ok_wstr(Info->packageFullName, FULL_NAME);
    ok_wstr(Info->packageFamilyName, FAMILY_NAME);
    ok_wstr(Info->packageId.name, L"LiberNT.PackageQueries");
    ok_wstr(Info->packageId.publisherId, L"3m4fkjhr2ab88");
    ok(Info->packageId.publisher == NULL, "basic information has a publisher\n");
    ok_int(Info->packageId.version.Build, 3);
    ok_int(Info->packageId.processorArchitecture, PROCESSOR_ARCHITECTURE_AMD64);

    Size = sizeof(Buffer);
    ok_long(GetInfo2(Reference, PACKAGE_INFORMATION_FULL, PackagePathType_Effective, &Size, Buffer, NULL), ERROR_SUCCESS);
    ok_wstr(Info->packageId.publisher, PUBLISHER);
    ok_int(Size, Required + sizeof(PUBLISHER));

    Size = 0;
    Count = 7;
    ok_long(GetInfo(Reference, PACKAGE_FILTER_DIRECT, &Size, NULL, &Count), ERROR_SUCCESS);
    ok_int(Count, 0);

    CheckApplications(Reference, Folder);
    ok_long(Close(Reference), ERROR_SUCCESS);
}

/* A temporary entry in the package index of LiberNT stands for an installed package */
static
VOID
TestInstalled(VOID)
{
    WCHAR Folder[MAX_PATH], Path[MAX_PATH + 32], PackageKey[256], UserKey[256];
    BYTE Buffer[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    PFN_PATH GetPath = Load("GetPackagePathByFullName");
    PWSTR Sid = NULL;
    UINT32 Length = 0;
    HANDLE Token;
    DWORD Size;
    HKEY Key;

    if (!GetPath)
        return;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\LiberNT", 0, KEY_READ | KEY_WOW64_64KEY, &Key))
    {
        skip("no LiberNT package index\n");
        return;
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
        return;

    GetTempPathW(ARRAYSIZE(Folder), Folder);
    StringCchPrintfW(Path, ARRAYSIZE(Path), L"PackageQueries%lu", GetCurrentProcessId());
    StringCchCatW(Folder, ARRAYSIZE(Folder), Path);
    StringCchPrintfW(PackageKey, ARRAYSIZE(PackageKey), INDEX_KEY L"\\Packages\\" FULL_NAME);
    StringCchPrintfW(UserKey, ARRAYSIZE(UserKey), INDEX_KEY L"\\Users\\%s\\" FULL_NAME, Sid);
    LocalFree(Sid);

    if (!CreateDirectoryW(Folder, NULL))
    {
        ok(FALSE, "no folder: %lu\n", GetLastError());
        return;
    }
    if (CreateIndexEntry(PackageKey, Folder))
    {
        if (CreateIndexEntry(UserKey, NULL))
        {
            ok_long(GetPath(FULL_NAME, &Length, NULL), ERROR_INSUFFICIENT_BUFFER);
            CheckInstalled(Folder);
            ok_long(RegDeleteKeyExW(HKEY_LOCAL_MACHINE, UserKey, KEY_WOW64_64KEY, 0), ERROR_SUCCESS);
        }
        ok_long(RegDeleteKeyExW(HKEY_LOCAL_MACHINE, PackageKey, KEY_WOW64_64KEY, 0), ERROR_SUCCESS);
    }
    else
    {
        skip("the package index cannot be written\n");
    }
    StringCchPrintfW(Path, ARRAYSIZE(Path), L"%s\\AppxManifest.xml", Folder);
    DeleteFileW(Path);
    RemoveDirectoryW(Folder);
}

START_TEST(PackageQueries)
{
    Kernel32 = GetModuleHandleW(L"kernel32.dll");
    TestIdentifiers();
    TestMissingPackage();
    TestPolicies();
    TestInstalled();
}
