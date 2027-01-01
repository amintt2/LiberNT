/*
 * PROJECT:     LiberNT API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for package identifiers, package locations and the information of an installed package
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <appmodel.h>
#include "TemporaryPackage.h"

#define FULL_NAME L"LiberNT.PackageQueries_1.2.3.4_x64__3m4fkjhr2ab88"
#define FAMILY_NAME L"LiberNT.PackageQueries_3m4fkjhr2ab88"
#define PUBLISHER L"CN=LiberNT Test"
#define FRAMEWORK_FULL_NAME L"LiberNT.PackageFramework_2.0.0.0_neutral__3m4fkjhr2ab88"
#define FRAMEWORK_RESOURCE_FULL_NAME L"LiberNT.PackageFramework_3.0.0.0_neutral_split.fr_3m4fkjhr2ab88"
#define RESOURCE_FULL_NAME L"LiberNT.PackageQueries_1.2.3.4_neutral_split.fr_3m4fkjhr2ab88"

#define PACKAGE_START "<?xml version=\"1.0\"?><Package xmlns=\"" FOUNDATION_NAMESPACE "\">"
#define MANIFEST_NEEDING(Version) \
    PACKAGE_START "<Dependencies><PackageDependency Name=\"LiberNT.PackageFramework\" MinVersion=\"" Version \
    "\" Publisher=\"CN=LiberNT&#x20;Test\"/></Dependencies></Package>"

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
VOID
CheckApplications(
    _In_ PACKAGE_INFO_REFERENCE Reference,
    _In_ const TEMPORARY_PACKAGE *Package)
{
    static const PCSTR Damaged[] =
    {
        PACKAGE_START "<Applications><Application Id=\"Open",
        PACKAGE_START "<Applications><Application Id=\"App\"/></Applications>",
        PACKAGE_START "<Applications><Application/></Applications></Package>",
        PACKAGE_START "<Applications><Application Id=\"App&#33;\"/></Applications></Package>",
        "<!DOCTYPE Package [<!ENTITY a \"b\">]><Package xmlns=\"" FOUNDATION_NAMESPACE "\"/>",
        "<Package/>",
    };
    PFN_IDS GetIds = Load("GetPackageApplicationIds");
    UINT32 Size, Count, Required;
    PWSTR Buffer[64];
    ULONG Index;

    if (!GetIds)
        return;

    /* The prefix x means another vocabulary, f the one of the package, whatever the local names are */
    WriteTemporaryManifest(Package,
                           "<?xml version=\"1.0\"?><!-- <Applications><Application Id=\"No\"/></Applications> -->"
                           "<f:Package xmlns:f=\"" FOUNDATION_NAMESPACE "\" xmlns:x=\"urn:libernt:test\">"
                           "<f:Identity Name=\"a>b\"/>"
                           "<x:Applications><x:Application Id=\"Foreign\"/><f:Application Id=\"Lost\"/>"
                           "</x:Applications>"
                           "<f:Applications><x:Application Id=\"Extension\"/>"
                           "<f:Application x:Id=\"Other\" Id=\"App&#49;\" Executable=\"a.exe\">"
                           "<f:Extensions><f:Application Id=\"Inner\"/></f:Extensions></f:Application>"
                           "<f:Application\r\n Executable='b.exe' Id='Second&#x2E;App'/>"
                           "</f:Applications><f:Extensions><f:Application Id=\"Outside\"/></f:Extensions></f:Package>");
    Size = Count = 0;
    ok_long(GetIds(Reference, &Size, NULL, &Count), ERROR_INSUFFICIENT_BUFFER);
    ok_int(Count, 2);
    Required = 2 * sizeof(PWSTR) + sizeof(FAMILY_NAME L"!App1") + sizeof(FAMILY_NAME L"!Second.App");
    ok_int(Size, Required);
    Size = sizeof(Buffer);
    if (GetIds(Reference, &Size, (PBYTE)Buffer, &Count) == ERROR_SUCCESS && Count == 2)
    {
        ok_wstr(Buffer[0], FAMILY_NAME L"!App1");
        ok_wstr(Buffer[1], FAMILY_NAME L"!Second.App");
    }
    else
    {
        ok(FALSE, "no application IDs, %u bytes, %u\n", Size, Count);
    }

    WriteTemporaryManifest(Package, PACKAGE_START "<Properties/></Package>");
    Size = 0;
    Count = 7;
    ok_long(GetIds(Reference, &Size, NULL, &Count), ERROR_SUCCESS);
    ok_int(Size, 0);
    ok_int(Count, 0);

    for (Index = 0; Index < ARRAYSIZE(Damaged); Index++)
    {
        WriteTemporaryManifest(Package, Damaged[Index]);
        Size = 0;
        Count = 7;
        ok(GetIds(Reference, &Size, NULL, &Count) == ERROR_INVALID_DATA, "damaged manifest %lu accepted\n", Index);
    }
}

/* Asks for members of the graph and compares them with the expected names and properties */
static
VOID
CheckGraph(
    _In_ PACKAGE_INFO_REFERENCE Reference,
    _In_ UINT32 Flags,
    _In_ UINT32 Expected,
    _In_opt_ PCWSTR First,
    _In_ UINT32 FirstProperties,
    _In_opt_ PCWSTR Second,
    _In_ UINT32 SecondProperties)
{
    PFN_INFO GetInfo = Load("GetPackageInfo");
    BYTE Buffer[4096];
    PACKAGE_INFO *Info = (PACKAGE_INFO *)Buffer;
    UINT32 Size = sizeof(Buffer), Count = 7;
    LONG Error;

    if (!GetInfo)
        return;
    Error = GetInfo(Reference, Flags, &Size, Buffer, &Count);
    ok(Error == ERROR_SUCCESS && Count == Expected, "flags %x: error %ld, %u packages\n", Flags, Error, Count);
    if (Error != ERROR_SUCCESS || Count != Expected)
        return;
    if (First)
    {
        ok_wstr(Info[0].packageFullName, First);
        ok_hex(Info[0].flags, FirstProperties);
    }
    if (Second)
    {
        ok_wstr(Info[1].packageFullName, Second);
        ok_hex(Info[1].flags, SecondProperties);
    }
}

static
VOID
TestGraph(
    _In_ PACKAGE_INFO_REFERENCE Reference,
    _In_ const TEMPORARY_PACKAGE *Package)
{
    PFN_OPEN Open = Load("OpenPackageInfoByFullName");
    PFN_CLOSE Close = Load("ClosePackageInfo");
    PACKAGE_INFO_REFERENCE Other = NULL;
    TEMPORARY_PACKAGE Framework, Resource;
    BOOL HasResource;

    if (!Open || !Close || !AddTemporaryPackage(FRAMEWORK_FULL_NAME, PUBLISHER, &Framework))
        return;
    WriteTemporaryManifest(&Framework,
                           PACKAGE_START "<Properties><Framework> true </Framework></Properties></Package>");
    WriteTemporaryManifest(Package, MANIFEST_NEEDING("1.5.0.0"));
    CheckGraph(Reference, PACKAGE_FILTER_HEAD, 1, FULL_NAME, 0, NULL, 0);
    CheckGraph(Reference, PACKAGE_FILTER_DIRECT, 1, FRAMEWORK_FULL_NAME, PACKAGE_PROPERTY_FRAMEWORK, NULL, 0);
    CheckGraph(Reference, PACKAGE_INFORMATION_BASIC, 2, FULL_NAME, 0, FRAMEWORK_FULL_NAME, PACKAGE_PROPERTY_FRAMEWORK);
    CheckGraph(Reference, PACKAGE_FILTER_RESOURCE, 0, NULL, 0, NULL, 0);
    CheckGraph(Reference, PACKAGE_FILTER_DYNAMIC, 0, NULL, 0, NULL, 0);
    WriteTemporaryManifest(Package, MANIFEST_NEEDING("2.0.0.1"));
    CheckGraph(Reference, PACKAGE_FILTER_DIRECT, 0, NULL, 0, NULL, 0);

    /* A newer resource package has the same family name but is no framework */
    HasResource = AddTemporaryPackage(FRAMEWORK_RESOURCE_FULL_NAME, PUBLISHER, &Resource);
    if (HasResource)
    {
        WriteTemporaryManifest(&Resource,
                               PACKAGE_START "<Properties><ResourcePackage>true</ResourcePackage></Properties>"
                               "</Package>");
        CheckGraph(Reference, PACKAGE_FILTER_DIRECT, 0, NULL, 0, NULL, 0);
        WriteTemporaryManifest(Package, MANIFEST_NEEDING("1.5.0.0"));
        CheckGraph(Reference, PACKAGE_FILTER_DIRECT, 1, FRAMEWORK_FULL_NAME, PACKAGE_PROPERTY_FRAMEWORK, NULL, 0);
        WriteTemporaryManifest(&Resource,
                               PACKAGE_START "<Properties><Framework>true</Framework><ResourcePackage>true"
                               "</ResourcePackage></Properties></Package>");
        CheckGraph(Reference, PACKAGE_FILTER_DIRECT, 1, FRAMEWORK_FULL_NAME, PACKAGE_PROPERTY_FRAMEWORK, NULL, 0);
        WriteTemporaryManifest(&Resource, "<Package");
        CheckGraph(Reference, PACKAGE_FILTER_DIRECT, 1, FRAMEWORK_FULL_NAME, PACKAGE_PROPERTY_FRAMEWORK, NULL, 0);
    }

    /* Without a framework the family does not satisfy the dependency */
    WriteTemporaryManifest(Package, MANIFEST_NEEDING("1.5.0.0"));
    WriteTemporaryManifest(&Framework, PACKAGE_START "<Properties/></Package>");
    CheckGraph(Reference, PACKAGE_FILTER_DIRECT, 0, NULL, 0, NULL, 0);
    WriteTemporaryManifest(&Framework,
                           PACKAGE_START "<Properties><Framework>true</Framework></Properties></Package>");
    if (HasResource)
        RemoveTemporaryPackage(&Resource);

    ok_long(Open(FRAMEWORK_FULL_NAME, 0, &Other), ERROR_SUCCESS);
    if (Other)
    {
        CheckGraph(Other, PACKAGE_FILTER_HEAD, 1, FRAMEWORK_FULL_NAME, PACKAGE_PROPERTY_FRAMEWORK, NULL, 0);
        ok_long(Close(Other), ERROR_SUCCESS);
    }
    RemoveTemporaryPackage(&Framework);

    if (!AddTemporaryPackage(RESOURCE_FULL_NAME, PUBLISHER, &Resource))
        return;
    WriteTemporaryManifest(&Resource,
                           PACKAGE_START "<Properties><ResourcePackage>1</ResourcePackage></Properties></Package>");
    CheckGraph(Reference, PACKAGE_FILTER_RESOURCE, 1, RESOURCE_FULL_NAME, PACKAGE_PROPERTY_RESOURCE, NULL, 0);
    CheckGraph(Reference, PACKAGE_FILTER_HEAD, 1, FULL_NAME, 0, NULL, 0);
    RemoveTemporaryPackage(&Resource);
}

static
VOID
CheckInstalled(
    _In_ const TEMPORARY_PACKAGE *Package)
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
    ok_wstr((PWSTR)Buffer, Package->Folder);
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
    ok_hex(Info->flags, 0);
    ok_wstr(Info->path, Package->Folder);
    ok_wstr(Info->packageFullName, FULL_NAME);
    ok_wstr(Info->packageFamilyName, FAMILY_NAME);
    ok_wstr(Info->packageId.name, L"LiberNT.PackageQueries");
    ok_wstr(Info->packageId.publisherId, L"3m4fkjhr2ab88");
    ok(Info->packageId.publisher == NULL, "basic information has a publisher\n");
    ok_int(Info->packageId.version.Build, 3);
    ok_int(Info->packageId.processorArchitecture, PROCESSOR_ARCHITECTURE_AMD64);

    Size = sizeof(Buffer);
    ok_long(GetInfo2(Reference, PACKAGE_INFORMATION_FULL, PackagePathType_Effective, &Size, Buffer, NULL),
            ERROR_SUCCESS);
    ok_wstr(Info->packageId.publisher, PUBLISHER);
    ok_int(Size, Required + sizeof(PUBLISHER));

    Size = 0;
    Count = 7;
    ok_long(GetInfo(Reference, PACKAGE_FILTER_DIRECT, &Size, NULL, &Count), ERROR_SUCCESS);
    ok_int(Count, 0);

    TestGraph(Reference, Package);
    CheckApplications(Reference, Package);
    ok_long(Close(Reference), ERROR_SUCCESS);
}

static
VOID
TestInstalled(VOID)
{
    PFN_PATH GetPath = Load("GetPackagePathByFullName");
    TEMPORARY_PACKAGE Package;
    UINT32 Length = 0;

    if (!GetPath || !AddTemporaryPackage(FULL_NAME, PUBLISHER, &Package))
        return;
    ok_long(GetPath(FULL_NAME, &Length, NULL), ERROR_INSUFFICIENT_BUFFER);
    if (WriteTemporaryManifest(&Package, PACKAGE_START "</Package>"))
        CheckInstalled(&Package);
    RemoveTemporaryPackage(&Package);
}

START_TEST(PackageQueries)
{
    Kernel32 = GetModuleHandleW(L"kernel32.dll");
    TestIdentifiers();
    TestMissingPackage();
    TestPolicies();
    TestInstalled();
}
