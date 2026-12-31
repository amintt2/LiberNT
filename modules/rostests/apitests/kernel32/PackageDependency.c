/*
 * PROJECT:     LiberNT API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for dynamic package dependencies
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <appmodel.h>
#include "TemporaryPackage.h"

#define FAMILY_NAME L"LiberNT.DependencyTest_3m4fkjhr2ab88"
#define FULL_NAME L"LiberNT.DependencyTest_2.0.0.0_neutral__3m4fkjhr2ab88"
#define ARTIFACT_KEY L"Software\\LiberNTDependencyTest"

typedef HRESULT (WINAPI *PFN_CREATE)(PSID, PCWSTR, PACKAGE_VERSION, PackageDependencyProcessorArchitectures,
                                     PackageDependencyLifetimeKind, PCWSTR, CreatePackageDependencyOptions, PWSTR *);
typedef HRESULT (WINAPI *PFN_DELETE)(PCWSTR);
typedef HRESULT (WINAPI *PFN_ADD)(PCWSTR, INT32, AddPackageDependencyOptions, PACKAGEDEPENDENCY_CONTEXT *, PWSTR *);
typedef HRESULT (WINAPI *PFN_REMOVE)(PACKAGEDEPENDENCY_CONTEXT);
typedef HRESULT (WINAPI *PFN_RESOLVE)(PCWSTR, PWSTR *);
typedef HRESULT (WINAPI *PFN_CONTEXT_ID)(PACKAGEDEPENDENCY_CONTEXT, PWSTR *);
typedef UINT32 (WINAPI *PFN_REVISION)(VOID);
typedef HRESULT (WINAPI *PFN_FIND)(const FindPackageDependencyCriteria *, UINT32 *, PWSTR **);
typedef HRESULT (WINAPI *PFN_USERS)(PCWSTR, PSID, BOOL, UINT32 *, DWORD **);

static PFN_CREATE Create;
static PFN_DELETE Delete;
static PFN_ADD Add;
static PFN_REMOVE Remove;
static PFN_RESOLVE Resolve;
static PFN_CONTEXT_ID ContextId;
static PFN_REVISION Revision;
static PFN_FIND Find;
static PFN_USERS Users;

static
VOID
FreeText(
    _In_opt_ PVOID Memory)
{
    if (Memory)
        HeapFree(GetProcessHeap(), 0, Memory);
}

static
VOID
TestParameters(VOID)
{
    PACKAGEDEPENDENCY_CONTEXT Context;
    PACKAGE_VERSION Version = { { 0 } };
    PWSTR Id, Name;

    ok_hex(Create(NULL, FAMILY_NAME, Version, 0, PackageDependencyLifetimeKind_Process, NULL, 0, NULL), E_INVALIDARG);
    ok_hex(Create(NULL, NULL, Version, 0, PackageDependencyLifetimeKind_Process, NULL, 0, &Id), E_INVALIDARG);
    ok_hex(Create(NULL, FAMILY_NAME, Version, 0, PackageDependencyLifetimeKind_Process, L"C:\\", 0, &Id), E_INVALIDARG);
    ok_hex(Create(NULL, FAMILY_NAME, Version, 0, PackageDependencyLifetimeKind_FilePath, NULL, 0, &Id), E_INVALIDARG);
    ok_hex(Create(NULL, FAMILY_NAME, Version, 0, PackageDependencyLifetimeKind_Process, NULL, 0, &Id),
           STATEREPOSITORY_E_DEPENDENCY_NOT_RESOLVED);
    ok_hex(Delete(NULL), E_INVALIDARG);
    ok_hex(Add(NULL, 0, 0, &Context, &Name), E_INVALIDARG);
    ok_hex(Add(L"x", 0, 0, NULL, &Name), E_INVALIDARG);
    ok_hex(Remove(NULL), E_INVALIDARG);
    ok_hex(Resolve(NULL, &Name), E_INVALIDARG);
    ok_hex(Resolve(L"x", NULL), E_INVALIDARG);
    ok_hex(ContextId(NULL, &Id), E_INVALIDARG);
    ok(FAILED(Resolve(L"no such dependency", &Name)), "an unknown dependency resolves\n");

    /* Without the check a dependency on a missing package exists and resolves to nothing */
    Id = NULL;
    ok_hex(Create(NULL, FAMILY_NAME, Version, 0, PackageDependencyLifetimeKind_Process, NULL,
                  CreatePackageDependencyOptions_DoNotVerifyDependencyResolution, &Id), S_OK);
    ok(Id && *Id, "no identifier\n");
    if (!Id)
        return;
    Name = (PWSTR)Id;
    ok_hex(Resolve(Id, &Name), S_OK);
    ok(Name == NULL, "resolved to %p\n", Name);
    ok(FAILED(Add(Id, 0, 0, &Context, NULL)), "a missing package was added\n");
    ok_hex(Delete(Id), S_OK);
    ok(FAILED(Resolve(Id, &Name)), "a deleted dependency resolves\n");
    FreeText(Id);
}

static
VOID
TestGraph(
    _In_ PCWSTR Folder)
{
    PACKAGEDEPENDENCY_CONTEXT Context = NULL;
    PACKAGE_VERSION Version = { { 0 } };
    WCHAR Path[4096], OldPath[4096];
    PWSTR Id = NULL, Name = NULL, Other = NULL;
    UINT32 OldRevision, Count = 0;
    DWORD *Processes = NULL;

    Version.Major = 2;
    Version.Minor = 1;
    ok_hex(Create(NULL, FAMILY_NAME, Version, 0, PackageDependencyLifetimeKind_Process, NULL, 0, &Id),
           STATEREPOSITORY_E_DEPENDENCY_NOT_RESOLVED);
    Version.Minor = 0;
    ok_hex(Create(NULL, FAMILY_NAME, Version, PackageDependencyProcessorArchitectures_X64,
                  PackageDependencyLifetimeKind_Process, NULL, 0, &Id), STATEREPOSITORY_E_DEPENDENCY_NOT_RESOLVED);
    ok_hex(Create(NULL, FAMILY_NAME, Version, 0, PackageDependencyLifetimeKind_Process, NULL, 0, &Id), S_OK);
    if (!Id)
        return;
    ok_hex(Resolve(Id, &Name), S_OK);
    ok(Name && !wcscmp(Name, FULL_NAME), "resolved to %ls\n", Name ? Name : L"nothing");
    FreeText(Name);
    ok_hex(Users(Id, NULL, FALSE, &Count, &Processes), S_OK);
    ok_int(Count, 0);

    OldPath[0] = UNICODE_NULL;
    GetEnvironmentVariableW(L"PATH", OldPath, ARRAYSIZE(OldPath));
    OldRevision = Revision();
    Name = NULL;
    ok_hex(Add(Id, PACKAGE_DEPENDENCY_RANK_DEFAULT, 0, &Context, &Name), S_OK);
    ok(Context != NULL, "no context\n");
    ok(Name && !wcscmp(Name, FULL_NAME), "added %ls\n", Name ? Name : L"nothing");
    FreeText(Name);
    if (Context)
    {
        ok(Revision() != OldRevision, "the revision stays %u\n", OldRevision);
        ok_hex(ContextId(Context, &Other), S_OK);
        ok(Other && !wcscmp(Other, Id), "context of %ls\n", Other ? Other : L"nothing");
        FreeText(Other);
        GetEnvironmentVariableW(L"PATH", Path, ARRAYSIZE(Path));
        ok(!_wcsnicmp(Path, Folder, wcslen(Folder)), "the package is not searched first\n");
        ok_hex(Users(Id, NULL, FALSE, &Count, &Processes), S_OK);
        ok(Count == 1 && Processes && Processes[0] == GetCurrentProcessId(), "%u processes\n", Count);
        FreeText(Processes);
        OldRevision = Revision();
        ok_hex(Remove(Context), S_OK);
        ok(Revision() != OldRevision, "the revision stays %u\n", OldRevision);
        GetEnvironmentVariableW(L"PATH", Path, ARRAYSIZE(Path));
        ok(!wcscmp(Path, OldPath), "PATH was not restored\n");
    }
    ok_hex(Delete(Id), S_OK);
    FreeText(Id);
}

static
VOID
TestLifetime(VOID)
{
    FindPackageDependencyCriteria Criteria = { NULL, FALSE, FAMILY_NAME };
    PACKAGE_VERSION Version = { { 0 } };
    PWSTR Id = NULL, Name = NULL, *Ids = NULL;
    UINT32 Count = 0;
    HKEY Key;

    ok(FAILED(Create(NULL, FAMILY_NAME, Version, 0, PackageDependencyLifetimeKind_RegistryKey,
                     L"HKEY_CURRENT_USER\\" ARTIFACT_KEY, 0, &Id)), "a missing key keeps a dependency alive\n");
    if (RegCreateKeyExW(HKEY_CURRENT_USER, ARTIFACT_KEY, 0, NULL, 0, KEY_READ, NULL, &Key, NULL))
    {
        ok(FALSE, "no test key\n");
        return;
    }
    RegCloseKey(Key);

    ok_hex(Create(NULL, FAMILY_NAME, Version, 0, PackageDependencyLifetimeKind_RegistryKey,
                  L"HKEY_CURRENT_USER\\" ARTIFACT_KEY, 0, &Id), S_OK);
    if (Id)
    {
        ok_hex(Find(&Criteria, &Count, &Ids), S_OK);
        ok(Count == 1 && Ids && !wcscmp(Ids[0], Id), "%u dependencies\n", Count);
        FreeText(Ids);
        ok_hex(Resolve(Id, &Name), S_OK);
        ok(Name && !wcscmp(Name, FULL_NAME), "resolved to %ls\n", Name ? Name : L"nothing");
        FreeText(Name);
    }
    RegDeleteKeyW(HKEY_CURRENT_USER, ARTIFACT_KEY);
    if (Id)
    {
        ok(FAILED(Resolve(Id, &Name)), "the dependency outlives its key\n");
        ok_hex(Find(&Criteria, &Count, &Ids), S_OK);
        ok_int(Count, 0);
        FreeText(Id);
    }
}

START_TEST(PackageDependency)
{
    HMODULE KernelBase = GetModuleHandleW(L"kernelbase.dll");
    TEMPORARY_PACKAGE Package;

    Create = (PFN_CREATE)GetProcAddress(KernelBase, "TryCreatePackageDependency");
    Delete = (PFN_DELETE)GetProcAddress(KernelBase, "DeletePackageDependency");
    Add = (PFN_ADD)GetProcAddress(KernelBase, "AddPackageDependency");
    Remove = (PFN_REMOVE)GetProcAddress(KernelBase, "RemovePackageDependency");
    Resolve = (PFN_RESOLVE)GetProcAddress(KernelBase, "GetResolvedPackageFullNameForPackageDependency");
    ContextId = (PFN_CONTEXT_ID)GetProcAddress(KernelBase, "GetIdForPackageDependencyContext");
    Revision = (PFN_REVISION)GetProcAddress(KernelBase, "GetPackageGraphRevisionId");
    Find = (PFN_FIND)GetProcAddress(KernelBase, "FindPackageDependency");
    Users = (PFN_USERS)GetProcAddress(KernelBase, "GetProcessesUsingPackageDependency");
    ok(Create && Delete && Add && Remove && Resolve && ContextId && Revision && Find && Users,
       "kernelbase lacks a dependency function\n");
    if (!Create || !Delete || !Add || !Remove || !Resolve || !ContextId || !Revision || !Find || !Users)
        return;

    TestParameters();
    if (!AddTemporaryPackage(FULL_NAME, L"CN=LiberNT Test", &Package))
        return;
    TestGraph(Package.Folder);
    TestLifetime();
    RemoveTemporaryPackage(&Package);
}
