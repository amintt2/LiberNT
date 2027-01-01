/*
 * PROJECT:     LiberNT API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for dynamic package dependencies
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <appmodel.h>
#include <sddl.h>
#include "TemporaryPackage.h"

#define FAMILY_NAME L"LiberNT.DependencyTest_3m4fkjhr2ab88"
#define FULL_NAME L"LiberNT.DependencyTest_2.0.0.0_neutral__3m4fkjhr2ab88"
#define NEWER_FULL_NAME L"LiberNT.DependencyTest_2.1.0.0_neutral__3m4fkjhr2ab88"
#define OTHER_FAMILY_NAME L"LiberNT.DependencyOther_3m4fkjhr2ab88"
#define OTHER_FULL_NAME L"LiberNT.DependencyOther_1.0.0.0_neutral__3m4fkjhr2ab88"
#define PUBLISHER L"CN=LiberNT Test"
#define RESOURCE_FULL_NAME L"LiberNT.DependencyTest_9.0.0.0_neutral_split.fr_3m4fkjhr2ab88"
#define MISSING_FULL_NAME L"LiberNT.DependencyTest_2.5.0.0_neutral__3m4fkjhr2ab88"
#define ARTIFACT_KEY L"Software\\LiberNTDependencyTest"
#define RESOLUTION_KEY L"Software\\LiberNT\\AppModel\\Resolved"
#define LIBRARY_NAME L"LntDependency.dll"
#define CLASS_LIBRARY_NAME L"LntDependencyClass.dll"
#define CLASS_NAME L"LiberNT.DependencyTest.Class"
#define CHILD_TIMEOUT 60000

#define PACKAGE_START "<Package xmlns=\"" FOUNDATION_NAMESPACE "\"><Properties><Framework>true</Framework></Properties>"
#define CLASS_MANIFEST \
    PACKAGE_START "<Extensions><Extension Category=\"windows.activatableClass.inProcessServer\"><InProcessServer>" \
    "<Path>LntDependencyClass.dll</Path><ActivatableClass ActivatableClassId=\"LiberNT.DependencyTest.Class\" " \
    "ThreadingModel=\"both\"/></InProcessServer></Extension></Extensions></Package>"

typedef HRESULT (WINAPI *PFN_CREATE)(PSID, PCWSTR, PACKAGE_VERSION, PackageDependencyProcessorArchitectures,
                                     PackageDependencyLifetimeKind, PCWSTR, CreatePackageDependencyOptions, PWSTR *);
typedef HRESULT (WINAPI *PFN_DELETE)(PCWSTR);
typedef HRESULT (WINAPI *PFN_ADD)(PCWSTR, INT32, AddPackageDependencyOptions, PACKAGEDEPENDENCY_CONTEXT *, PWSTR *);
typedef HRESULT (WINAPI *PFN_ADD2)(PCWSTR, INT32, AddPackageDependencyOptions2, PACKAGEDEPENDENCY_CONTEXT *, PWSTR *);
typedef LONG (WINAPI *PFN_CURRENT_INFO)(UINT32, UINT32 *, BYTE *, UINT32 *);
typedef HRESULT (WINAPI *PFN_RO_INITIALIZE)(int);
typedef VOID (WINAPI *PFN_RO_UNINITIALIZE)(VOID);
typedef HRESULT (WINAPI *PFN_ACTIVATION_FACTORY)(HANDLE, REFIID, PVOID *);
typedef HRESULT (WINAPI *PFN_CREATE_STRING)(PCWSTR, UINT32, HANDLE *);
typedef HRESULT (WINAPI *PFN_DELETE_STRING)(HANDLE);
typedef HRESULT (WINAPI *PFN_REMOVE)(PACKAGEDEPENDENCY_CONTEXT);
typedef HRESULT (WINAPI *PFN_RESOLVE)(PCWSTR, PWSTR *);
typedef HRESULT (WINAPI *PFN_CONTEXT_ID)(PACKAGEDEPENDENCY_CONTEXT, PWSTR *);
typedef UINT32 (WINAPI *PFN_REVISION)(VOID);
typedef HRESULT (WINAPI *PFN_FIND)(const FindPackageDependencyCriteria *, UINT32 *, PWSTR **);
typedef HRESULT (WINAPI *PFN_USERS)(PCWSTR, PSID, BOOL, UINT32 *, DWORD **);

static PFN_CREATE Create;
static PFN_DELETE Delete;
static PFN_ADD Add;
static PFN_ADD2 Add2;
static PFN_CURRENT_INFO CurrentInfo;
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

/* A key of this run, and below it the one that keeps a dependency alive, which the test creates itself */
typedef struct _ARTIFACT
{
    WCHAR Parent[64];
    WCHAR Key[80];
    WCHAR Text[112];
} ARTIFACT, *PARTIFACT;

/* Fails if the key exists, so that only keys of this run are written and deleted later */
static
LONG
OpenNewKey(
    _In_ PCWSTR Path,
    _In_ DWORD Options,
    _In_ REGSAM Access,
    _Out_ PHKEY Key)
{
    DWORD Disposition;
    LONG Error;

    Error = RegCreateKeyExW(HKEY_CURRENT_USER, Path, 0, NULL, Options, Access, NULL, Key, &Disposition);
    if (Error != ERROR_SUCCESS || Disposition == REG_CREATED_NEW_KEY)
        return Error;
    RegCloseKey(*Key);
    return ERROR_ALREADY_EXISTS;
}

static
LONG
CreateNewKey(
    _In_ PCWSTR Path)
{
    LONG Error;
    HKEY Key;

    Error = OpenNewKey(Path, 0, KEY_READ, &Key);
    if (Error == ERROR_SUCCESS)
        RegCloseKey(Key);
    return Error;
}

static
BOOL
CreateArtifact(
    _Out_ PARTIFACT Artifact)
{
    LONG Error = ERROR_ALREADY_EXISTS;
    ULONG Number;

    for (Number = 0; Number < 100 && Error == ERROR_ALREADY_EXISTS; Number++)
    {
        StringCchPrintfW(Artifact->Parent, ARRAYSIZE(Artifact->Parent), ARTIFACT_KEY L".%lu.%lu",
                         GetCurrentProcessId(), Number);
        Error = CreateNewKey(Artifact->Parent);
    }
    ok(Error == ERROR_SUCCESS, "no test key: %ld\n", Error);
    StringCchPrintfW(Artifact->Key, ARRAYSIZE(Artifact->Key), L"%s\\Artifact", Artifact->Parent);
    StringCchPrintfW(Artifact->Text, ARRAYSIZE(Artifact->Text), L"HKEY_CURRENT_USER\\%s", Artifact->Key);
    return Error == ERROR_SUCCESS;
}

/* If this fails, the test may not go on: the parent is gone, unless there is a key of somebody else in it */
static
BOOL
CreateArtifactKey(
    _In_ const ARTIFACT *Artifact)
{
    LONG Error = CreateNewKey(Artifact->Key);

    ok(Error == ERROR_SUCCESS, "no key %ls: %ld\n", Artifact->Key, Error);
    if (Error == ERROR_SUCCESS)
        return TRUE;
    RegDeleteKeyW(HKEY_CURRENT_USER, Artifact->Parent);
    return FALSE;
}

/* The fixture itself: a key that exists is neither used nor deleted */
static
VOID
TestArtifact(VOID)
{
    DWORD Sentinel = 0x4c4e5400, Value = 0, Size = sizeof(Value);
    ARTIFACT Existing, Artifact;

    if (!CreateArtifact(&Existing))
        return;
    ok_long(RegSetKeyValueW(HKEY_CURRENT_USER, Existing.Parent, L"Sentinel", REG_DWORD, &Sentinel, sizeof(Sentinel)),
            ERROR_SUCCESS);
    ok_long(CreateNewKey(Existing.Parent), ERROR_ALREADY_EXISTS);
    if (CreateArtifact(&Artifact))
    {
        ok(_wcsicmp(Artifact.Parent, Existing.Parent), "%ls was used again\n", Existing.Parent);
        if (CreateArtifactKey(&Artifact))
        {
            ok_long(RegDeleteKeyW(HKEY_CURRENT_USER, Artifact.Key), ERROR_SUCCESS);
            ok_long(RegDeleteKeyW(HKEY_CURRENT_USER, Artifact.Parent), ERROR_SUCCESS);
        }
    }
    ok_long(RegGetValueW(HKEY_CURRENT_USER, Existing.Parent, L"Sentinel", RRF_RT_REG_DWORD, NULL, &Value, &Size),
            ERROR_SUCCESS);
    ok_hex(Value, Sentinel);
    ok_long(RegDeleteKeyW(HKEY_CURRENT_USER, Existing.Parent), ERROR_SUCCESS);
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
TestGraph(VOID)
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
        ok(!wcscmp(Path, OldPath), "PATH changed\n");
        ok_hex(Users(Id, NULL, FALSE, &Count, &Processes), S_OK);
        ok(Count == 1 && Processes && Processes[0] == GetCurrentProcessId(), "%u processes\n", Count);
        FreeText(Processes);
        OldRevision = Revision();
        ok_hex(Remove(Context), S_OK);
        ok(Revision() != OldRevision, "the revision stays %u\n", OldRevision);
    }
    ok_hex(Delete(Id), S_OK);
    FreeText(Id);
}

/* Checks that a search by name finds the library in this folder, or nowhere */
static
VOID
CheckLibrary(
    _In_opt_ const TEMPORARY_PACKAGE *Package)
{
    WCHAR Path[MAX_PATH] = L"", Expected[MAX_PATH + 32];
    HMODULE Module = LoadLibraryW(LIBRARY_NAME);

    if (!Package)
    {
        ok(Module == NULL, "the library is found without its package\n");
    }
    else
    {
        ok(Module != NULL, "no library: %lu\n", GetLastError());
        StringCchPrintfW(Expected, ARRAYSIZE(Expected), L"%s\\" LIBRARY_NAME, Package->Folder);
        GetLongPathNameW(Expected, Expected, ARRAYSIZE(Expected));
        if (Module && GetModuleFileNameW(Module, Path, ARRAYSIZE(Path)))
            GetLongPathNameW(Path, Path, ARRAYSIZE(Path));
        ok(!_wcsicmp(Path, Expected), "%ls instead of %ls\n", Path, Expected);
    }
    if (Module)
        FreeLibrary(Module);
}

/* Puts a copy of a system library into the package under a name that exists nowhere else */
static
VOID
AddLibrary(
    _In_ const TEMPORARY_PACKAGE *Package,
    _In_ PCWSTR Source,
    _In_ PCWSTR Name)
{
    WCHAR From[MAX_PATH], To[MAX_PATH + 32];

    GetSystemDirectoryW(From, ARRAYSIZE(From));
    StringCchCatW(From, ARRAYSIZE(From), L"\\");
    StringCchCatW(From, ARRAYSIZE(From), Source);
    StringCchPrintfW(To, ARRAYSIZE(To), L"%s\\%s", Package->Folder, Name);
    ok(CopyFileW(From, To, TRUE), "no copy of %ls: %lu\n", Source, GetLastError());
}

static
VOID
RemovePackage(
    _In_ const TEMPORARY_PACKAGE *Package)
{
    static const PCWSTR Names[] = { LIBRARY_NAME, CLASS_LIBRARY_NAME };
    WCHAR Path[MAX_PATH + 32];
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Names); Index++)
    {
        StringCchPrintfW(Path, ARRAYSIZE(Path), L"%s\\%s", Package->Folder, Names[Index]);
        DeleteFileW(Path);
    }
    RemoveTemporaryPackage(Package);
}

static
VOID
CheckAdded(
    _In_ UINT32 Expected,
    _In_opt_ PCWSTR First,
    _In_opt_ PCWSTR Second)
{
    BYTE Buffer[4096];
    PACKAGE_INFO *Info = (PACKAGE_INFO *)Buffer;
    UINT32 Size = sizeof(Buffer), Count = 0;
    LONG Error;

    Error = CurrentInfo(PACKAGE_FILTER_HEAD, &Size, Buffer, &Count);
    ok(Error == APPMODEL_ERROR_NO_PACKAGE, "the static graph gives %ld\n", Error);
    Size = sizeof(Buffer);
    Error = CurrentInfo(PACKAGE_FILTER_DYNAMIC, &Size, Buffer, &Count);
    if (!Expected)
    {
        ok(Error == APPMODEL_ERROR_NO_PACKAGE, "an empty graph gives %ld\n", Error);
        return;
    }
    ok(Error == ERROR_SUCCESS && Count == Expected, "error %ld, %u packages\n", Error, Count);
    if (Error != ERROR_SUCCESS || Count != Expected)
        return;
    ok_wstr(Info[0].packageFullName, First);
    ok_hex(Info[0].flags, PACKAGE_PROPERTY_FRAMEWORK | PACKAGE_PROPERTY_DYNAMIC);
    if (Second)
        ok_wstr(Info[1].packageFullName, Second);
}

static
VOID
TestSearch(
    _In_ const TEMPORARY_PACKAGE *Package)
{
    PACKAGEDEPENDENCY_CONTEXT Context = NULL, OtherContext = NULL;
    PACKAGE_VERSION Version = { { 0 } };
    PWSTR Id = NULL, OtherId = NULL;
    TEMPORARY_PACKAGE Other;

    if (!AddTemporaryPackage(OTHER_FULL_NAME, PUBLISHER, &Other))
        return;
    WriteTemporaryManifest(&Other, PACKAGE_START "</Package>");
    AddLibrary(Package, L"version.dll", LIBRARY_NAME);
    AddLibrary(&Other, L"version.dll", LIBRARY_NAME);

    CheckLibrary(NULL);
    CheckAdded(0, NULL, NULL);
    ok_hex(Create(NULL, FAMILY_NAME, Version, 0, PackageDependencyLifetimeKind_Process, NULL, 0, &Id), S_OK);
    ok_hex(Create(NULL, OTHER_FAMILY_NAME, Version, 0, PackageDependencyLifetimeKind_Process, NULL, 0, &OtherId), S_OK);
    if (Id && OtherId)
    {
        ok_hex(Add(Id, 0, 0, &Context, NULL), S_OK);
        CheckLibrary(Package);
        CheckAdded(1, FULL_NAME, NULL);
        ok_hex(Add(OtherId, -1, 0, &OtherContext, NULL), S_OK);
        CheckLibrary(&Other);
        CheckAdded(2, OTHER_FULL_NAME, FULL_NAME);
        ok_hex(Remove(OtherContext), S_OK);
        CheckLibrary(Package);
        ok_hex(Add(OtherId, 0, 0, &OtherContext, NULL), S_OK);
        CheckLibrary(Package);
        ok_hex(Remove(OtherContext), S_OK);
        ok_hex(Add(OtherId, 0, AddPackageDependencyOptions_PrependIfRankCollision, &OtherContext, NULL), S_OK);
        CheckLibrary(&Other);
        ok_hex(Remove(OtherContext), S_OK);
        ok_hex(Remove(Context), S_OK);
        CheckLibrary(NULL);
        CheckAdded(0, NULL, NULL);

        /* LiberNT does not add the packages that a package needs itself, and says so */
        WriteTemporaryManifest(&Other,
                               PACKAGE_START "<Dependencies><PackageDependency Name=\"LiberNT.DependencyTest\" "
                               "MinVersion=\"1.0.0.0\" Publisher=\"CN=LiberNT Test\"/></Dependencies></Package>");
        ok_hex(Add(OtherId, 0, 0, &OtherContext, NULL), HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED));
        CheckAdded(0, NULL, NULL);
        ok_hex(Add2(OtherId, 0, AddPackageDependencyOptions2_SpecifiedPackageFamilyOnly, &OtherContext, NULL), S_OK);
        CheckAdded(1, OTHER_FULL_NAME, NULL);
        ok_hex(Remove(OtherContext), S_OK);
    }
    if (Id)
        ok_hex(Delete(Id), S_OK);
    if (OtherId)
        ok_hex(Delete(OtherId), S_OK);
    FreeText(Id);
    FreeText(OtherId);
    RemovePackage(&Other);
}

/* The library is a copy of wintypes.dll, which answers for a class that it does not know */
static
VOID
TestActivation(
    _In_ const TEMPORARY_PACKAGE *Package)
{
    static const GUID IActivationFactoryId = { 0x35, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };
    HMODULE ComBase = LoadLibraryW(L"combase.dll");
    PFN_RO_INITIALIZE Initialize = (PFN_RO_INITIALIZE)GetProcAddress(ComBase, "RoInitialize");
    PFN_RO_UNINITIALIZE Uninitialize = (PFN_RO_UNINITIALIZE)GetProcAddress(ComBase, "RoUninitialize");
    PFN_ACTIVATION_FACTORY GetFactory = (PFN_ACTIVATION_FACTORY)GetProcAddress(ComBase, "RoGetActivationFactory");
    PFN_CREATE_STRING CreateString = (PFN_CREATE_STRING)GetProcAddress(ComBase, "WindowsCreateString");
    PFN_DELETE_STRING DeleteString = (PFN_DELETE_STRING)GetProcAddress(ComBase, "WindowsDeleteString");
    PACKAGEDEPENDENCY_CONTEXT Context = NULL;
    PACKAGE_VERSION Version = { { 0 } };
    PWSTR Id = NULL;
    PVOID Factory;
    HANDLE Class;

    ok(Initialize && Uninitialize && GetFactory && CreateString && DeleteString, "combase lacks a function\n");
    if (!Initialize || !Uninitialize || !GetFactory || !CreateString || !DeleteString)
        return;
    AddLibrary(Package, L"wintypes.dll", CLASS_LIBRARY_NAME);
    ok_hex(Initialize(1), S_OK);
    ok_hex(CreateString(CLASS_NAME, ARRAYSIZE(CLASS_NAME) - 1, &Class), S_OK);

    ok_hex(GetFactory(Class, &IActivationFactoryId, &Factory), REGDB_E_CLASSNOTREG);
    ok_hex(Create(NULL, FAMILY_NAME, Version, 0, PackageDependencyLifetimeKind_Process, NULL, 0, &Id), S_OK);
    if (Id)
    {
        ok_hex(Add(Id, 0, 0, &Context, NULL), S_OK);
        ok_hex(GetFactory(Class, &IActivationFactoryId, &Factory), CLASS_E_CLASSNOTAVAILABLE);
        if (Context)
            ok_hex(Remove(Context), S_OK);
        ok_hex(GetFactory(Class, &IActivationFactoryId, &Factory), REGDB_E_CLASSNOTREG);
        ok_hex(Delete(Id), S_OK);
        FreeText(Id);
    }
    DeleteString(Class);
    Uninitialize();
    FreeLibrary(ComBase);
}

static
VOID
CheckResolved(
    _In_ PCWSTR Id,
    _In_ PCWSTR Expected)
{
    PWSTR Name = NULL;

    ok_hex(Resolve(Id, &Name), S_OK);
    ok(Name && !wcscmp(Name, Expected), "resolved to %ls instead of %ls\n", Name ? Name : L"nothing", Expected);
    FreeText(Name);
}

static
PACKAGEDEPENDENCY_CONTEXT
AddAs(
    _In_ PCWSTR Id,
    _In_ PCWSTR Expected)
{
    PACKAGEDEPENDENCY_CONTEXT Context = NULL;
    PWSTR Name = NULL;

    ok_hex(Add(Id, 0, 0, &Context, &Name), S_OK);
    ok(Name && !wcscmp(Name, Expected), "added %ls instead of %ls\n", Name ? Name : L"nothing", Expected);
    FreeText(Name);
    return Context;
}

/* The resource packages of a family have its name, but a dependency needs a framework */
static
VOID
TestFramework(
    _In_ const TEMPORARY_PACKAGE *Package)
{
    PACKAGEDEPENDENCY_CONTEXT Context;
    PACKAGE_VERSION Version = { { 0 } };
    TEMPORARY_PACKAGE Resource;
    PWSTR Id = NULL, Other = NULL;

    if (!AddTemporaryPackage(RESOURCE_FULL_NAME, PUBLISHER, &Resource))
        return;
    WriteTemporaryManifest(&Resource,
                           "<Package xmlns=\"" FOUNDATION_NAMESPACE "\"><Properties><ResourcePackage>true"
                           "</ResourcePackage></Properties></Package>");
    ok_hex(Create(NULL, FAMILY_NAME, Version, 0, PackageDependencyLifetimeKind_Process, NULL, 0, &Id), S_OK);
    Version.Major = 3;
    ok_hex(Create(NULL, FAMILY_NAME, Version, 0, PackageDependencyLifetimeKind_Process, NULL, 0, &Other),
           STATEREPOSITORY_E_DEPENDENCY_NOT_RESOLVED);
    if (Id)
    {
        CheckResolved(Id, FULL_NAME);
        Context = AddAs(Id, FULL_NAME);
        if (Context)
            ok_hex(Remove(Context), S_OK);

        WriteTemporaryManifest(Package, "<Package xmlns=\"" FOUNDATION_NAMESPACE "\"/>");
        ok_hex(Add(Id, 0, 0, &Context, NULL), STATEREPOSITORY_E_DEPENDENCY_NOT_RESOLVED);
        WriteTemporaryManifest(Package, CLASS_MANIFEST);
        ok_hex(Delete(Id), S_OK);
        FreeText(Id);
    }
    RemovePackage(&Resource);
}

/* Fails when the token does not tell */
static
BOOL
ReadPrivileged(
    _Out_ PBOOL Privileged)
{
    union
    {
        TOKEN_MANDATORY_LABEL Label;
        BYTE Space[sizeof(TOKEN_MANDATORY_LABEL) + SECURITY_MAX_SID_SIZE];
    } Buffer;
    TOKEN_ELEVATION Elevation;
    DWORD UIAccess, Size;
    BOOL Success;
    HANDLE Token;
    PSID Level;

    *Privileged = TRUE;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &Token))
        return FALSE;
    Success = GetTokenInformation(Token, TokenElevation, &Elevation, sizeof(Elevation), &Size) &&
              GetTokenInformation(Token, TokenUIAccess, &UIAccess, sizeof(UIAccess), &Size) &&
              GetTokenInformation(Token, TokenIntegrityLevel, &Buffer, sizeof(Buffer), &Size);
    CloseHandle(Token);
    if (Success)
    {
        Level = Buffer.Label.Label.Sid;
        *Privileged = Elevation.TokenIsElevated || UIAccess ||
                      *GetSidSubAuthority(Level, *GetSidSubAuthorityCount(Level) - 1) >= SECURITY_MANDATORY_HIGH_RID;
    }
    return Success;
}

/* Without a mark the value goes away, as in the index of an older LiberNT */
static
VOID
MarkPackage(
    _In_ const TEMPORARY_PACKAGE *Package,
    _In_opt_ const DWORD *Unpacked)
{
    HKEY Key;
    LONG Error;

    Error = RegOpenKeyExW(HKEY_LOCAL_MACHINE, Package->PackageKey, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &Key);
    ok_long(Error, ERROR_SUCCESS);
    if (Error != ERROR_SUCCESS)
        return;
    if (Unpacked)
        Error = RegSetValueExW(Key, L"Unpacked", 0, REG_DWORD, (const BYTE *)Unpacked, sizeof(*Unpacked));
    else
        Error = RegDeleteValueW(Key, L"Unpacked");
    ok_long(Error, ERROR_SUCCESS);
    RegCloseKey(Key);
}

/* A normal process could have registered an unpacked package, so LiberNT keeps it out of privileged processes */
static
VOID
TestUnpacked(
    _In_ const TEMPORARY_PACKAGE *Package)
{
    static const DWORD Packed = 0, Unpacked = 1;
    const DWORD *Marks[] = { &Unpacked, NULL };
    PACKAGEDEPENDENCY_CONTEXT Context, Other;
    PACKAGE_VERSION Version = { { 0 } };
    PWSTR Id = NULL, OtherId, Name;
    HRESULT Result;
    BOOL Privileged;
    ULONG Index;

    if (!ReadPrivileged(&Privileged))
    {
        skip("The rights of the process are not known: %lu\n", GetLastError());
        return;
    }
    ok_hex(Create(NULL, FAMILY_NAME, Version, 0, PackageDependencyLifetimeKind_Process, NULL, 0, &Id), S_OK);
    if (!Id)
        return;
    for (Index = 0; Index < ARRAYSIZE(Marks); Index++)
    {
        MarkPackage(Package, Marks[Index]);
        OtherId = NULL;
        Result = Create(NULL, FAMILY_NAME, Version, 0, PackageDependencyLifetimeKind_Process, NULL, 0, &OtherId);
        ok(Result == (Privileged ? STATEREPOSITORY_E_DEPENDENCY_NOT_RESOLVED : S_OK), "mark %lu: %lx\n", Index, Result);
        if (OtherId)
            ok_hex(Delete(OtherId), S_OK);
        FreeText(OtherId);
        Name = NULL;
        ok_hex(Resolve(Id, &Name), S_OK);
        ok((Name == NULL) == Privileged, "mark %lu: resolved to %ls\n", Index, Name ? Name : L"nothing");
        FreeText(Name);
        Context = NULL;
        Result = Add(Id, 0, 0, &Context, NULL);
        ok(Result == (Privileged ? STATEREPOSITORY_E_DEPENDENCY_NOT_RESOLVED : S_OK), "mark %lu: %lx\n", Index, Result);
        if (Context)
            ok_hex(Remove(Context), S_OK);
        MarkPackage(Package, &Packed);
    }

    /* Nor is it added a second time when the package in use was replaced by such a one */
    Context = AddAs(Id, FULL_NAME);
    MarkPackage(Package, &Unpacked);
    Other = NULL;
    Result = Add(Id, 0, 0, &Other, NULL);
    ok(Result == (Privileged ? HRESULT_FROM_WIN32(ERROR_ACCESS_DISABLED_BY_POLICY) : S_OK), "got %lx\n", Result);
    if (Other)
        ok_hex(Remove(Other), S_OK);
    MarkPackage(Package, &Packed);
    if (Context)
        ok_hex(Remove(Context), S_OK);
    ok_hex(Delete(Id), S_OK);
    FreeText(Id);
}

static
HANDLE
OpenChildEvent(
    _In_ PCWSTR Name,
    _In_ PCSTR Parent)
{
    WCHAR FullName[64];

    StringCchPrintfW(FullName, ARRAYSIZE(FullName), L"LntDependency%s.%S", Name, Parent);
    return CreateEventW(NULL, TRUE, FALSE, FullName);
}

/*
 * A child uses the older package. With "hold" it ends without giving it up, once the parent has looked. With "gone"
 * the parent uses the newer package, which is not installed any more.
 */
static
VOID
RunChild(
    _In_ PCSTR Mode,
    _In_ PCSTR IdText,
    _In_ PCSTR Parent)
{
    HANDLE Ready = OpenChildEvent(L"Ready", Parent), Leave = OpenChildEvent(L"Leave", Parent);
    PACKAGEDEPENDENCY_CONTEXT Context;
    WCHAR Id[64], Path[4096] = L"";

    GetEnvironmentVariableW(L"PATH", Path, ARRAYSIZE(Path));
    ok(!wcsstr(Path, L"LiberNT.Dependency"), "the child inherits %ls\n", Path);
    CheckAdded(0, NULL, NULL);
    CheckLibrary(NULL);

    StringCchPrintfW(Id, ARRAYSIZE(Id), L"%S", IdText);
    if (!strcmp(Mode, "gone"))
    {
        CheckResolved(Id, NEWER_FULL_NAME);
        ok_hex(Add(Id, 0, 0, &Context, NULL), HRESULT_FROM_WIN32(ERROR_NOT_FOUND));
    }
    else
    {
        CheckResolved(Id, FULL_NAME);
        Context = AddAs(Id, FULL_NAME);
        SetEvent(Ready);
        if (!strcmp(Mode, "hold"))
            ok_long(WaitForSingleObject(Leave, CHILD_TIMEOUT), WAIT_OBJECT_0);
        else if (Context)
            ok_hex(Remove(Context), S_OK);
    }
    CloseHandle(Ready);
    CloseHandle(Leave);
}

static
HANDLE
StartChild(
    _In_ PCSTR Mode,
    _In_ PCWSTR Id)
{
    PROCESS_INFORMATION Information;
    STARTUPINFOA Startup = { sizeof(Startup) };
    CHAR Command[MAX_PATH + 160];
    PSTR *Arguments;

    winetest_get_mainargs(&Arguments);
    StringCchPrintfA(Command, ARRAYSIZE(Command), "\"%s\" PackageDependency %s %S %lu", Arguments[0], Mode, Id,
                     GetCurrentProcessId());
    if (!CreateProcessA(NULL, Command, NULL, NULL, FALSE, 0, NULL, NULL, &Startup, &Information))
    {
        ok(FALSE, "no child: %lu\n", GetLastError());
        return NULL;
    }
    CloseHandle(Information.hThread);
    return Information.hProcess;
}

static
VOID
EndChild(
    _In_opt_ HANDLE Child)
{
    DWORD Failures = MAXDWORD;

    if (!Child)
        return;
    ok_long(WaitForSingleObject(Child, CHILD_TIMEOUT), WAIT_OBJECT_0);
    GetExitCodeProcess(Child, &Failures);
    ok(Failures == 0, "%lu failures in the child\n", Failures);
    CloseHandle(Child);
}

/* A newer package arrives while processes use the older one; they keep it until the last of them gives it up */
static
VOID
TestUpgrade(VOID)
{
    PACKAGEDEPENDENCY_CONTEXT First, Second;
    PACKAGE_VERSION Version = { { 0 } };
    HANDLE Ready, Leave, Child;
    TEMPORARY_PACKAGE Newer;
    ARTIFACT Artifact;
    CHAR Parent[16];
    PWSTR Id = NULL;

    if (!CreateArtifact(&Artifact) || !CreateArtifactKey(&Artifact))
        return;
    StringCchPrintfA(Parent, ARRAYSIZE(Parent), "%lu", GetCurrentProcessId());
    Ready = OpenChildEvent(L"Ready", Parent);
    Leave = OpenChildEvent(L"Leave", Parent);
    ok_hex(Create(NULL, FAMILY_NAME, Version, 0, PackageDependencyLifetimeKind_RegistryKey, Artifact.Text, 0, &Id),
           S_OK);
    if (Id)
    {
        First = AddAs(Id, FULL_NAME);
        if (AddTemporaryPackage(NEWER_FULL_NAME, PUBLISHER, &Newer))
        {
            WriteTemporaryManifest(&Newer, PACKAGE_START "</Package>");
            CheckResolved(Id, FULL_NAME);
            EndChild(StartChild("use", Id));
            CheckResolved(Id, FULL_NAME);
            Second = AddAs(Id, FULL_NAME);
            ok_hex(Remove(First), S_OK);
            CheckResolved(Id, FULL_NAME);

            /* Now the child is the only one left, and it ends without a call */
            ResetEvent(Ready);
            Child = StartChild("hold", Id);
            if (Child)
                ok_long(WaitForSingleObject(Ready, CHILD_TIMEOUT), WAIT_OBJECT_0);
            ok_hex(Remove(Second), S_OK);
            if (Child)
                CheckResolved(Id, FULL_NAME);
            SetEvent(Leave);
            EndChild(Child);
            CheckResolved(Id, NEWER_FULL_NAME);

            /* A package that goes away while it is in use is not exchanged for another one */
            First = AddAs(Id, NEWER_FULL_NAME);
            RemovePackage(&Newer);
            CheckResolved(Id, NEWER_FULL_NAME);
            ok_hex(Add(Id, 0, 0, &Second, NULL), HRESULT_FROM_WIN32(ERROR_NOT_FOUND));
            EndChild(StartChild("gone", Id));
            ok_hex(Remove(First), S_OK);
            CheckResolved(Id, FULL_NAME);
        }
        else
        {
            ok_hex(Remove(First), S_OK);
        }
        ok_hex(Delete(Id), S_OK);
        FreeText(Id);
    }
    ok_long(RegDeleteKeyW(HKEY_CURRENT_USER, Artifact.Key), ERROR_SUCCESS);
    ok_long(RegDeleteKeyW(HKEY_CURRENT_USER, Artifact.Parent), ERROR_SUCCESS);
    CloseHandle(Ready);
    CloseHandle(Leave);
}

/* The user can write to the key with the packages in use; a name that does not fit the dependency has no effect */
static
VOID
CheckRecords(
    _In_ PCWSTR Id)
{
    static const PCWSTR Foreign[] =
    {
        L"LiberNT.DependencyTest_1.0.0.0_neutral__3m4fkjhr2ab88",
        L"LiberNT.DependencyTest_2.5.0.0_arm__3m4fkjhr2ab88",
        L"LiberNT.DependencyOther_2.5.0.0_neutral__3m4fkjhr2ab88",
        L"..\\LiberNT",
        L"",
    };
    PACKAGEDEPENDENCY_CONTEXT Context;
    FILETIME Start, Exit, Kernel, User;
    DWORD Sentinel = 0x4c4e5400, Found = 0, Size = sizeof(Found);
    WCHAR Path[160], Value[32];
    PWSTR Name = NULL;
    ULONG Index;
    LONG Error;
    HKEY Key, Other;

    StringCchPrintfW(Path, ARRAYSIZE(Path), RESOLUTION_KEY L"\\%s", Id);
    Error = OpenNewKey(Path, REG_OPTION_VOLATILE, KEY_QUERY_VALUE | KEY_SET_VALUE | KEY_WOW64_64KEY, &Key);
    ok(Error == ERROR_SUCCESS, "no key %ls: %ld\n", Path, Error);
    if (Error != ERROR_SUCCESS)
        return;

    /* The key of another dependency would stay as it is */
    ok_long(RegSetValueExW(Key, L"Sentinel", 0, REG_DWORD, (const BYTE *)&Sentinel, sizeof(Sentinel)), ERROR_SUCCESS);
    Error = OpenNewKey(Path, REG_OPTION_VOLATILE, KEY_SET_VALUE | KEY_WOW64_64KEY, &Other);
    ok_long(Error, ERROR_ALREADY_EXISTS);
    if (Error == ERROR_SUCCESS)
        RegCloseKey(Other);
    ok_long(RegQueryValueExW(Key, L"Sentinel", NULL, NULL, (BYTE *)&Found, &Size), ERROR_SUCCESS);
    ok_hex(Found, Sentinel);
    ok_long(RegDeleteValueW(Key, L"Sentinel"), ERROR_SUCCESS);

    GetProcessTimes(GetCurrentProcess(), &Start, &Exit, &Kernel, &User);
    StringCchPrintfW(Value, ARRAYSIZE(Value), L"%08lx.%08lx%08lx", GetCurrentProcessId(), Start.dwHighDateTime,
                     Start.dwLowDateTime);
    for (Index = 0; Index < ARRAYSIZE(Foreign); Index++)
    {
        ok_long(RegSetValueExW(Key, Value, 0, REG_SZ, (const BYTE *)Foreign[Index],
                               (lstrlenW(Foreign[Index]) + 1) * sizeof(WCHAR)), ERROR_SUCCESS);
        CheckResolved(Id, FULL_NAME);
    }

    /* One that fits looks like a package in use, but what the user does not have cannot be added */
    ok_long(RegSetValueExW(Key, Value, 0, REG_SZ, (const BYTE *)MISSING_FULL_NAME, sizeof(MISSING_FULL_NAME)),
            ERROR_SUCCESS);
    ok_hex(Resolve(Id, &Name), S_OK);
    FreeText(Name);
    ok_hex(Add(Id, 0, 0, &Context, NULL), HRESULT_FROM_WIN32(ERROR_NOT_FOUND));
    RegCloseKey(Key);
    ok_long(RegDeleteKeyExW(HKEY_CURRENT_USER, Path, KEY_WOW64_64KEY, 0), ERROR_SUCCESS);
}

static
VOID
TestLifetime(VOID)
{
    FindPackageDependencyCriteria Criteria = { NULL, FALSE, FAMILY_NAME };
    PACKAGE_VERSION Version = { { 0 } };
    PWSTR Id = NULL, Name = NULL, *Ids = NULL;
    UINT32 Count = 0;
    ARTIFACT Artifact;

    if (!CreateArtifact(&Artifact))
        return;
    Version.Major = 2;
    ok(FAILED(Create(NULL, FAMILY_NAME, Version, 0, PackageDependencyLifetimeKind_RegistryKey, Artifact.Text, 0, &Id)),
       "a missing key keeps a dependency alive\n");
    if (!CreateArtifactKey(&Artifact))
        return;
    ok_hex(Create(NULL, FAMILY_NAME, Version, 0, PackageDependencyLifetimeKind_RegistryKey, Artifact.Text, 0, &Id),
           S_OK);
    if (Id)
    {
        ok_hex(Find(&Criteria, &Count, &Ids), S_OK);
        ok(Count == 1 && Ids && !wcscmp(Ids[0], Id), "%u dependencies\n", Count);
        FreeText(Ids);
        ok_hex(Resolve(Id, &Name), S_OK);
        ok(Name && !wcscmp(Name, FULL_NAME), "resolved to %ls\n", Name ? Name : L"nothing");
        FreeText(Name);
        CheckRecords(Id);
    }
    ok_long(RegDeleteKeyW(HKEY_CURRENT_USER, Artifact.Key), ERROR_SUCCESS);
    if (Id)
    {
        ok(FAILED(Resolve(Id, &Name)), "the dependency outlives its key\n");
        ok_hex(Find(&Criteria, &Count, &Ids), S_OK);
        ok_int(Count, 0);
        FreeText(Id);
    }
    ok_long(RegDeleteKeyW(HKEY_CURRENT_USER, Artifact.Parent), ERROR_SUCCESS);
}

/* Every process of the user can write the values of a dependency, so they are checked again when they are used */
static
VOID
CheckStoredCriteria(
    _In_ PCWSTR Id)
{
    static const struct
    {
        PCSTR Name;
        DWORD Offset;
        DWORD Toggled;
    } Changes[] =
    {
        { "architectures", 16, 0x80000000 },
        { "no lifetime", 20, PackageDependencyLifetimeKind_RegistryKey },
        { "key as a file", 20, PackageDependencyLifetimeKind_RegistryKey ^ PackageDependencyLifetimeKind_FilePath },
        { "lifetime", 20, 0x100 },
        { "options", 24, 0x80000000 },
        { "scope", 24, CreatePackageDependencyOptions_ScopeIsSystem },
        { "no user", 28, SID_REVISION },
        { "other user", 28 + FIELD_OFFSET(SID, SubAuthority), 1 },
    };
    BYTE Saved[1024], Changed[1024];
    DWORD Size = sizeof(Saved), Type;
    WCHAR Path[MAX_PATH];
    PWSTR Name;
    ULONG Index;
    HRESULT Result;
    LONG Error;
    HKEY Key;

    StringCchPrintfW(Path, ARRAYSIZE(Path), L"Software\\LiberNT\\AppModel\\Dependencies\\%s", Id);
    Error = RegOpenKeyExW(HKEY_CURRENT_USER, Path, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &Key);
    if (Error != ERROR_SUCCESS)
    {
        skip("The dependency is stored elsewhere: %ld\n", Error);
        return;
    }
    Error = RegQueryValueExW(Key, L"Criteria", NULL, &Type, Saved, &Size);
    ok(Error == ERROR_SUCCESS && Type == REG_BINARY && Size > 64, "error %ld, type %lu, size %lu\n", Error, Type, Size);
    if (Error == ERROR_SUCCESS && Type == REG_BINARY && Size > 64)
    {
        for (Index = 0; Index < ARRAYSIZE(Changes); Index++)
        {
            CopyMemory(Changed, Saved, Size);
            *(DWORD UNALIGNED *)(Changed + Changes[Index].Offset) ^= Changes[Index].Toggled;
            ok_long(RegSetValueExW(Key, L"Criteria", 0, REG_BINARY, Changed, Size), ERROR_SUCCESS);
            Name = NULL;
            Result = Resolve(Id, &Name);
            ok(FAILED(Result), "%s: resolved to %ls\n", Changes[Index].Name, Name ? Name : L"nothing");
            if (SUCCEEDED(Result))
                FreeText(Name);
        }
        ok_long(RegSetValueExW(Key, L"Criteria", 0, REG_BINARY, Saved, Size - 1), ERROR_SUCCESS);
        ok(FAILED(Resolve(Id, &Name)), "a cut value resolves\n");
        ok_long(RegSetValueExW(Key, L"Criteria", 0, REG_BINARY, Saved, Size), ERROR_SUCCESS);
        CheckResolved(Id, FULL_NAME);
    }
    RegCloseKey(Key);
}

/* The thread impersonates already; the graph belongs to the process, so that makes no difference */
static
VOID
CheckImpersonating(
    _In_ PCWSTR Id,
    _In_ PCSTR User)
{
    PACKAGEDEPENDENCY_CONTEXT Context = NULL;
    HRESULT Resolved, Added, Removed = S_OK;
    PWSTR Name = NULL;
    HANDLE Token;
    BOOL Same;

    if (!OpenThreadToken(GetCurrentThread(), TOKEN_IMPERSONATE, TRUE, &Token))
    {
        RevertToSelf();
        skip("No access to the token of %s\n", User);
        return;
    }
    CloseHandle(Token);
    Resolved = Resolve(Id, &Name);
    Added = Add(Id, 0, 0, &Context, NULL);
    if (SUCCEEDED(Added))
        Removed = Remove(Context);
    Same = OpenThreadToken(GetCurrentThread(), TOKEN_IMPERSONATE, TRUE, &Token);
    if (Same)
        CloseHandle(Token);
    RevertToSelf();
    ok(Resolved == S_OK, "%s: %lx\n", User, Resolved);
    if (Resolved == S_OK)
    {
        ok(Name && !wcscmp(Name, FULL_NAME), "%s: resolved to %ls\n", User, Name ? Name : L"nothing");
        FreeText(Name);
    }
    ok(Added == S_OK, "%s: %lx\n", User, Added);
    ok(Removed == S_OK, "%s: %lx\n", User, Removed);
    ok(Same, "the thread no longer impersonates %s\n", User);
}

/* Any user can take a name that all share, so the lock of a user is not found under one */
static
HANDLE
TakeSharedName(VOID)
{
    union
    {
        TOKEN_USER User;
        BYTE Space[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    } Buffer;
    HANDLE Token, Event = NULL;
    WCHAR Name[256];
    PWSTR Sid;
    DWORD Size;

    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &Token))
        return NULL;
    if (GetTokenInformation(Token, TokenUser, &Buffer, sizeof(Buffer), &Size) &&
        ConvertSidToStringSidW(Buffer.User.User.Sid, &Sid))
    {
        StringCchPrintfW(Name, ARRAYSIZE(Name), L"Global\\LiberNT.PackageResolution.%s", Sid);
        Event = CreateEventW(NULL, TRUE, FALSE, Name);
        LocalFree(Sid);
    }
    CloseHandle(Token);
    return Event;
}

static
VOID
TestStored(VOID)
{
    PACKAGEDEPENDENCY_CONTEXT Context;
    PACKAGE_VERSION Version = { { 0 } };
    ARTIFACT Artifact;
    PWSTR Id = NULL;
    HANDLE Event;

    if (!CreateArtifact(&Artifact) || !CreateArtifactKey(&Artifact))
        return;
    Event = TakeSharedName();
    ok(Event != NULL, "no event: %lu\n", GetLastError());
    ok_hex(Create(NULL, FAMILY_NAME, Version, 0, PackageDependencyLifetimeKind_RegistryKey, Artifact.Text, 0, &Id),
           S_OK);
    if (Id)
    {
        Context = AddAs(Id, FULL_NAME);
        if (Context)
            ok_hex(Remove(Context), S_OK);
        CheckStoredCriteria(Id);

        if (ImpersonateSelf(SecurityImpersonation))
            CheckImpersonating(Id, "the same user");
        else
            ok(FALSE, "no impersonation: %lu\n", GetLastError());
        if (ImpersonateAnonymousToken(GetCurrentThread()))
            CheckImpersonating(Id, "nobody");
        else
            skip("No anonymous token: %lu\n", GetLastError());
        ok_hex(Delete(Id), S_OK);
        FreeText(Id);
    }
    if (Event)
        CloseHandle(Event);
    ok_long(RegDeleteKeyW(HKEY_CURRENT_USER, Artifact.Key), ERROR_SUCCESS);
    ok_long(RegDeleteKeyW(HKEY_CURRENT_USER, Artifact.Parent), ERROR_SUCCESS);
}

START_TEST(PackageDependency)
{
    HMODULE KernelBase = GetModuleHandleW(L"kernelbase.dll");
    TEMPORARY_PACKAGE Package;
    PSTR *Arguments;
    INT ArgumentCount;

    Create = (PFN_CREATE)GetProcAddress(KernelBase, "TryCreatePackageDependency");
    Delete = (PFN_DELETE)GetProcAddress(KernelBase, "DeletePackageDependency");
    Add = (PFN_ADD)GetProcAddress(KernelBase, "AddPackageDependency");
    Add2 = (PFN_ADD2)GetProcAddress(KernelBase, "AddPackageDependency2");
    CurrentInfo = (PFN_CURRENT_INFO)GetProcAddress(KernelBase, "GetCurrentPackageInfo");
    Remove = (PFN_REMOVE)GetProcAddress(KernelBase, "RemovePackageDependency");
    Resolve = (PFN_RESOLVE)GetProcAddress(KernelBase, "GetResolvedPackageFullNameForPackageDependency");
    ContextId = (PFN_CONTEXT_ID)GetProcAddress(KernelBase, "GetIdForPackageDependencyContext");
    Revision = (PFN_REVISION)GetProcAddress(KernelBase, "GetPackageGraphRevisionId");
    Find = (PFN_FIND)GetProcAddress(KernelBase, "FindPackageDependency");
    Users = (PFN_USERS)GetProcAddress(KernelBase, "GetProcessesUsingPackageDependency");
    ok(Create && Delete && Add && Add2 && CurrentInfo && Remove && Resolve && ContextId && Revision && Find && Users,
       "kernelbase lacks a dependency function\n");
    if (!Create || !Delete || !Add || !Add2 || !CurrentInfo || !Remove || !Resolve || !ContextId || !Revision ||
        !Find || !Users)
    {
        return;
    }

    ArgumentCount = winetest_get_mainargs(&Arguments);
    if (ArgumentCount >= 5)
    {
        RunChild(Arguments[2], Arguments[3], Arguments[4]);
        return;
    }

    TestArtifact();
    TestParameters();
    if (!AddTemporaryPackage(FULL_NAME, PUBLISHER, &Package))
        return;
    WriteTemporaryManifest(&Package, CLASS_MANIFEST);
    TestGraph();
    TestSearch(&Package);
    TestActivation(&Package);
    TestFramework(&Package);
    TestUnpacked(&Package);
    TestLifetime();
    TestStored();
    TestUpgrade();
    RemovePackage(&Package);
}
