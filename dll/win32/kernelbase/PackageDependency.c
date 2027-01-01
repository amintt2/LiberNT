/*
 * PROJECT:     LiberNT KernelBase
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Dynamic package dependencies and the package graph of the process
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define WIN32_NO_STATUS
#include <windows.h>
#undef WIN32_NO_STATUS
#include <ntstatus.h>
#include <winternl.h>
#include <appmodel.h>
#include <appxindex.h>
#include <packagegraph.h>
#include <strsafe.h>
#include "PackageGraph.h"
#include "PackageManifest.h"
#include "PackageNames.h"
#include "PackageNode.h"
#include "PackageResolution.h"

VOID WINAPI RaiseFailFastException(EXCEPTION_RECORD *Record, CONTEXT *Context, DWORD Flags);

#define DEPENDENCY_ID_SIZE 64
#define DEPENDENCY_USER_KEY L"Software\\LiberNT\\AppModel\\Dependencies"
#define DEPENDENCY_VALUE_CRITERIA L"Criteria"
#define DEPENDENCY_VALUE_ARTIFACT L"Artifact"
#define DEPENDENCY_EVENT_FORMAT L"Global\\LiberNT.PackageDependency.%s.%lu"

#define VALID_ARCHITECTURES \
    (PackageDependencyProcessorArchitectures_Neutral | PackageDependencyProcessorArchitectures_X86 | \
     PackageDependencyProcessorArchitectures_X64 | PackageDependencyProcessorArchitectures_Arm | \
     PackageDependencyProcessorArchitectures_Arm64 | PackageDependencyProcessorArchitectures_X86A64)
#define VALID_CREATE_OPTIONS \
    (CreatePackageDependencyOptions_DoNotVerifyDependencyResolution | CreatePackageDependencyOptions_ScopeIsSystem)

/* The part of a dependency that the registry keeps as one value, so that a reader never sees half of it */
typedef struct _DEPENDENCY_CRITERIA
{
    ULONGLONG MinVersion;
    FILETIME Expiration;
    ULONG Architectures;
    ULONG LifetimeKind;
    ULONG Options;
    BYTE User[SECURITY_MAX_SID_SIZE];
    WCHAR Family[APPX_FAMILY_NAME_SIZE];
} DEPENDENCY_CRITERIA, *PDEPENDENCY_CRITERIA;

typedef struct _DEPENDENCY
{
    struct _DEPENDENCY *Next;
    PWSTR Artifact;
    DEPENDENCY_CRITERIA Criteria;
    WCHAR Id[DEPENDENCY_ID_SIZE];
} DEPENDENCY, *PDEPENDENCY;

/* The user for whom a dependency is resolved */
typedef struct _DEPENDENCY_USER
{
    BYTE Sid[SECURITY_MAX_SID_SIZE];
    WCHAR Text[APPX_INDEX_NAME_SIZE];
} DEPENDENCY_USER, *PDEPENDENCY_USER;

/* A member of the package graph; its address is the context that the caller gets */
typedef struct _GRAPH_ENTRY
{
    struct _GRAPH_ENTRY *Next;
    INT32 Rank;
    /* Other processes can use the dependency too */
    BOOL Shared;
    HANDLE UseEvent;
    PPACKAGE_NODE Node;
    PPACKAGE_MANIFEST Manifest;
    DEPENDENCY_USER User;
    WCHAR Id[DEPENDENCY_ID_SIZE];
} GRAPH_ENTRY, *PGRAPH_ENTRY;

/* Held while a dependency is resolved and the result recorded; taken before the lock of the user and DependencyLock */
static SRWLOCK ResolutionLock = SRWLOCK_INIT;
/* Guards the lists below. The loader takes it for every search, so nothing is loaded while it is held */
static SRWLOCK DependencyLock = SRWLOCK_INIT;
static PDEPENDENCY ProcessDependencies;
static PGRAPH_ENTRY PackageGraph;
static UINT32 GraphRevision;
static LONG IdCounter;

static
PWSTR
CopyToHeap(
    _In_ PCWSTR Text)
{
    SIZE_T Size = (lstrlenW(Text) + 1) * sizeof(WCHAR);
    PWSTR Copy = HeapAlloc(GetProcessHeap(), 0, Size);

    if (Copy)
        CopyMemory(Copy, Text, Size);
    return Copy;
}

static
VOID
FreeDependency(
    _In_opt_ PDEPENDENCY Dependency)
{
    if (!Dependency)
        return;
    AppxIndexFree(Dependency->Artifact);
    HeapFree(GetProcessHeap(), 0, Dependency);
}

static
LONG
SidToText(
    _In_ PSID User,
    _Out_writes_(APPX_INDEX_NAME_SIZE) PWSTR Sid)
{
    UNICODE_STRING Text;
    NTSTATUS Status;

    Text.Buffer = Sid;
    Text.Length = 0;
    Text.MaximumLength = APPX_INDEX_NAME_SIZE * sizeof(WCHAR);
    Status = RtlConvertSidToUnicodeString(&Text, User, FALSE);
    return NT_SUCCESS(Status) ? ERROR_SUCCESS : RtlNtStatusToDosError(Status);
}

static
LONG
ReadCurrentUser(
    _Out_writes_bytes_(SECURITY_MAX_SID_SIZE) PBYTE User)
{
    union
    {
        TOKEN_USER User;
        BYTE Space[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    } Buffer;
    LONG Error = ERROR_SUCCESS;
    HANDLE Token;
    DWORD Size;

    if (!OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &Token))
    {
        if (GetLastError() != ERROR_NO_TOKEN)
            return GetLastError();
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &Token))
            return GetLastError();
    }
    if (!GetTokenInformation(Token, TokenUser, &Buffer, sizeof(Buffer), &Size) ||
        !CopySid(SECURITY_MAX_SID_SIZE, User, Buffer.User.User.Sid))
    {
        Error = GetLastError();
    }
    CloseHandle(Token);
    return Error;
}

/*
 * The package graph belongs to the process, so its user alone decides which packages and dependencies there are,
 * whatever user the thread impersonates. Gives the token of the thread, or NULL. A token that the process may not open
 * could not be given back, so then the call fails.
 */
static
HRESULT
LeaveImpersonation(
    _Out_ PHANDLE Token)
{
    DWORD Error;

    *Token = NULL;
    if (!OpenThreadToken(GetCurrentThread(), TOKEN_IMPERSONATE, TRUE, Token))
    {
        Error = GetLastError();
        *Token = NULL;
        return Error == ERROR_NO_TOKEN ? S_OK : HRESULT_FROM_WIN32(Error);
    }
    if (SetThreadToken(NULL, NULL))
        return S_OK;
    Error = GetLastError();
    CloseHandle(*Token);
    *Token = NULL;
    return HRESULT_FROM_WIN32(Error);
}

static
VOID
ReturnToImpersonation(
    _In_opt_ HANDLE Token)
{
    if (!Token)
        return;
    /* The caller would go on with the rights of the process and not know it */
    if (!SetThreadToken(NULL, Token))
        RaiseFailFastException(NULL, NULL, 0);
    CloseHandle(Token);
}

/* Opens the key of a dependency, or with an empty Id the key that holds all of them */
static
LONG
OpenDependencyKey(
    _In_opt_ PCWSTR Sid,
    _In_ PCWSTR Id,
    _In_ BOOL Create,
    _In_ REGSAM Access,
    _Out_ PHKEY Key)
{
    WCHAR Path[APPX_INDEX_NAME_SIZE + ARRAYSIZE(DEPENDENCY_USER_KEY) + DEPENDENCY_ID_SIZE + 2];
    DWORD Disposition;
    LONG Error;

    *Key = NULL;
    if (wcschr(Id, L'\\') ||
        FAILED(StringCchPrintfW(Path, ARRAYSIZE(Path), L"%s%s%s%s%s", Sid ? Sid : L"", Sid ? L"\\" : L"",
                                DEPENDENCY_USER_KEY, *Id ? L"\\" : L"", Id)))
    {
        return ERROR_INVALID_PARAMETER;
    }
    if (!Create)
        return RegOpenKeyExW(Sid ? HKEY_USERS : HKEY_LOCAL_MACHINE, Path, 0, Access | KEY_WOW64_64KEY, Key);

    Error = RegCreateKeyExW(Sid ? HKEY_USERS : HKEY_LOCAL_MACHINE, Path, 0, NULL, 0, Access | KEY_WOW64_64KEY, NULL,
                            Key, &Disposition);
    if (Error == ERROR_SUCCESS && Disposition != REG_CREATED_NEW_KEY)
    {
        RegCloseKey(*Key);
        *Key = NULL;
        Error = ERROR_ALREADY_EXISTS;
    }
    return Error;
}

static
LONG
DeleteStored(
    _In_opt_ PCWSTR Sid,
    _In_ PCWSTR Id)
{
    HKEY Parent;
    LONG Error;

    Error = OpenDependencyKey(Sid, L"", FALSE, KEY_ENUMERATE_SUB_KEYS, &Parent);
    if (Error != ERROR_SUCCESS)
        return Error;
    Error = RegDeleteKeyExW(Parent, Id, KEY_WOW64_64KEY, 0);
    RegCloseKey(Parent);
    return Error;
}

static
LONG
WriteStored(
    _In_opt_ PCWSTR Sid,
    _In_ const DEPENDENCY *Dependency)
{
    HKEY Key;
    LONG Error;

    Error = OpenDependencyKey(Sid, Dependency->Id, TRUE, KEY_SET_VALUE, &Key);
    if (Error != ERROR_SUCCESS)
        return Error;
    Error = RegSetValueExW(Key, DEPENDENCY_VALUE_ARTIFACT, 0, REG_SZ, (const BYTE *)Dependency->Artifact,
                           (lstrlenW(Dependency->Artifact) + 1) * sizeof(WCHAR));
    /* A reader ignores an entry without this value */
    if (Error == ERROR_SUCCESS)
    {
        Error = RegSetValueExW(Key, DEPENDENCY_VALUE_CRITERIA, 0, REG_BINARY, (const BYTE *)&Dependency->Criteria,
                               sizeof(Dependency->Criteria));
    }
    RegCloseKey(Key);
    if (Error != ERROR_SUCCESS)
        DeleteStored(Sid, Dependency->Id);
    return Error;
}

static
BOOL
IsAbsolutePath(
    _In_ PCWSTR Path)
{
    return (Path[0] == L'\\' && Path[1] == L'\\') || (Path[0] && Path[1] == L':' && Path[2] == L'\\');
}

/*
 * Checks what TryCreatePackageDependency2 checked, because every process of the user can write to the key. An elevated
 * process would otherwise act on values that no call accepts.
 */
static
BOOL
IsStoredCriteriaValid(
    _In_opt_ PCWSTR Sid,
    _In_ const DEPENDENCY_CRITERIA *Criteria)
{
    BOOL SystemScope = (Criteria->Options & CreatePackageDependencyOptions_ScopeIsSystem) != 0;
    WCHAR User[APPX_INDEX_NAME_SIZE];

    if ((Criteria->Architectures & ~VALID_ARCHITECTURES) || (Criteria->Options & ~VALID_CREATE_OPTIONS) ||
        (Criteria->LifetimeKind != PackageDependencyLifetimeKind_FilePath &&
         Criteria->LifetimeKind != PackageDependencyLifetimeKind_RegistryKey) ||
        Criteria->Family[APPX_FAMILY_NAME_SIZE - 1] ||
        !IsValidPackageFamilyName(Criteria->Family, lstrlenW(Criteria->Family)) ||
        SystemScope != !Sid || SystemScope != !Criteria->User[0])
    {
        return FALSE;
    }
    /* A dependency belongs to the user in whose key it is */
    return SystemScope ||
           (IsValidSid((PSID)Criteria->User) && GetLengthSid((PSID)Criteria->User) <= sizeof(Criteria->User) &&
            SidToText((PSID)Criteria->User, User) == ERROR_SUCCESS &&
            CompareStringOrdinal(User, -1, Sid, -1, TRUE) == CSTR_EQUAL);
}

static
LONG
ReadStored(
    _In_opt_ PCWSTR Sid,
    _In_ PCWSTR Id,
    _Outptr_ PDEPENDENCY *Result)
{
    PDEPENDENCY Dependency;
    PDEPENDENCY_CRITERIA Criteria;
    DWORD Type, Size;
    HKEY Key;
    LONG Error;

    *Result = NULL;
    Error = OpenDependencyKey(Sid, Id, FALSE, KEY_QUERY_VALUE, &Key);
    if (Error != ERROR_SUCCESS)
        return Error;

    Dependency = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Dependency));
    if (!Dependency)
    {
        RegCloseKey(Key);
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    Criteria = &Dependency->Criteria;
    StringCchCopyW(Dependency->Id, ARRAYSIZE(Dependency->Id), Id);
    Size = sizeof(*Criteria);
    Error = RegQueryValueExW(Key, DEPENDENCY_VALUE_CRITERIA, NULL, &Type, (PBYTE)Criteria, &Size);
    if (Error == ERROR_MORE_DATA ||
        (Error == ERROR_SUCCESS &&
         (Type != REG_BINARY || Size != sizeof(*Criteria) || !IsStoredCriteriaValid(Sid, Criteria))))
    {
        Error = ERROR_INVALID_DATA;
    }
    if (Error == ERROR_SUCCESS)
        Error = RegQueryValueExW(Key, DEPENDENCY_VALUE_ARTIFACT, NULL, &Type, NULL, &Size);
    if (Error == ERROR_SUCCESS)
    {
        Dependency->Artifact = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Size + sizeof(WCHAR));
        if (!Dependency->Artifact)
            Error = ERROR_NOT_ENOUGH_MEMORY;
        else
            Error = RegQueryValueExW(Key, DEPENDENCY_VALUE_ARTIFACT, NULL, &Type, (PBYTE)Dependency->Artifact, &Size);
        if (Error == ERROR_SUCCESS &&
            (Type != REG_SZ || (Criteria->LifetimeKind == PackageDependencyLifetimeKind_FilePath &&
                                !IsAbsolutePath(Dependency->Artifact))))
        {
            Error = ERROR_INVALID_DATA;
        }
    }
    RegCloseKey(Key);
    if (Error != ERROR_SUCCESS)
    {
        FreeDependency(Dependency);
        return Error;
    }
    *Result = Dependency;
    return ERROR_SUCCESS;
}

/* Tells whether the thing that keeps the dependency alive is gone; an unreadable one still counts as present */
static
BOOL
IsArtifactGone(
    _In_opt_ PCWSTR Sid,
    _In_ ULONG LifetimeKind,
    _In_opt_ PCWSTR Artifact)
{
    static const struct
    {
        PCWSTR Name;
        HKEY Root;
    } Roots[] =
    {
        { L"HKEY_LOCAL_MACHINE\\", HKEY_LOCAL_MACHINE },
        { L"HKEY_CURRENT_USER\\", HKEY_CURRENT_USER },
        { L"HKEY_CLASSES_ROOT\\", HKEY_CLASSES_ROOT },
        { L"HKEY_USERS\\", HKEY_USERS },
    };
    ULONG Index;
    DWORD Error;
    INT Length;
    HKEY Root, Key;

    if (LifetimeKind == PackageDependencyLifetimeKind_Process)
        return FALSE;
    if (LifetimeKind == PackageDependencyLifetimeKind_FilePath)
    {
        if (GetFileAttributesW(Artifact) != INVALID_FILE_ATTRIBUTES)
            return FALSE;
        Error = GetLastError();
        return Error == ERROR_FILE_NOT_FOUND || Error == ERROR_PATH_NOT_FOUND;
    }

    for (Index = 0; Index < ARRAYSIZE(Roots); Index++)
    {
        Length = lstrlenW(Roots[Index].Name);
        if (lstrlenW(Artifact) <= Length ||
            CompareStringOrdinal(Artifact, Length, Roots[Index].Name, Length, TRUE) != CSTR_EQUAL)
        {
            continue;
        }
        Root = Roots[Index].Root;
        if (Root == HKEY_CURRENT_USER && Sid)
        {
            Error = RegOpenKeyExW(HKEY_USERS, Sid, 0, KEY_QUERY_VALUE, &Root);
            if (Error != ERROR_SUCCESS)
                return FALSE;
        }
        Error = RegOpenKeyExW(Root, Artifact + Length, 0, KEY_QUERY_VALUE, &Key);
        if (Root != Roots[Index].Root)
            RegCloseKey(Root);
        if (Error == ERROR_SUCCESS)
            RegCloseKey(Key);
        return Error == ERROR_FILE_NOT_FOUND;
    }
    return TRUE;
}

static
BOOL
IsDependencyExpired(
    _In_opt_ PCWSTR Sid,
    _In_ const DEPENDENCY *Dependency)
{
    const FILETIME *Expiration = &Dependency->Criteria.Expiration;
    FILETIME Now;

    if (Expiration->dwLowDateTime || Expiration->dwHighDateTime)
    {
        GetSystemTimeAsFileTime(&Now);
        if (CompareFileTime(Expiration, &Now) <= 0)
            return TRUE;
    }
    return IsArtifactGone(Sid, Dependency->Criteria.LifetimeKind, Dependency->Artifact);
}

static
PDEPENDENCY
CopyDependency(
    _In_ const DEPENDENCY *Source)
{
    PDEPENDENCY Copy = HeapAlloc(GetProcessHeap(), 0, sizeof(*Copy));

    if (Copy)
    {
        *Copy = *Source;
        Copy->Next = NULL;
        Copy->Artifact = NULL;
    }
    return Copy;
}

static
LONG
ReadLive(
    _In_opt_ PCWSTR Sid,
    _In_ PCWSTR Id,
    _Outptr_ PDEPENDENCY *Result)
{
    LONG Error = ReadStored(Sid, Id, Result);

    if (Error == ERROR_SUCCESS && IsDependencyExpired(Sid, *Result))
    {
        FreeDependency(*Result);
        *Result = NULL;
        DeleteStored(Sid, Id);
        Error = ERROR_FILE_NOT_FOUND;
    }
    return Error;
}

/* Looks for a dependency of this process, then of the user, then of the system. The caller frees the copy */
static
LONG
LookupDependency(
    _In_ PCWSTR Id,
    _Outptr_ PDEPENDENCY *Result)
{
    WCHAR Sid[APPX_INDEX_NAME_SIZE];
    PDEPENDENCY Current;
    LONG Error = ERROR_NOT_FOUND;

    *Result = NULL;
    if (!*Id || lstrlenW(Id) >= DEPENDENCY_ID_SIZE)
        return ERROR_INVALID_PARAMETER;

    AcquireSRWLockShared(&DependencyLock);
    for (Current = ProcessDependencies; Current && lstrcmpW(Current->Id, Id); Current = Current->Next)
        ;
    if (Current && !IsDependencyExpired(NULL, Current))
    {
        *Result = CopyDependency(Current);
        Error = *Result ? ERROR_SUCCESS : ERROR_NOT_ENOUGH_MEMORY;
    }
    ReleaseSRWLockShared(&DependencyLock);
    if (Current)
        return Error;

    Error = AppxIndexCurrentUser(Sid);
    if (Error == ERROR_SUCCESS)
        Error = ReadLive(Sid, Id, Result);
    if (Error == ERROR_FILE_NOT_FOUND)
        Error = ReadLive(NULL, Id, Result);
    return Error == ERROR_FILE_NOT_FOUND ? ERROR_NOT_FOUND : Error;
}

static
ULONG
ArchitectureFlag(
    _In_ UINT32 Architecture)
{
    switch (Architecture)
    {
        case PROCESSOR_ARCHITECTURE_NEUTRAL: return PackageDependencyProcessorArchitectures_Neutral;
        case PROCESSOR_ARCHITECTURE_INTEL: return PackageDependencyProcessorArchitectures_X86;
        case PROCESSOR_ARCHITECTURE_AMD64: return PackageDependencyProcessorArchitectures_X64;
        case PROCESSOR_ARCHITECTURE_ARM: return PackageDependencyProcessorArchitectures_Arm;
        case PROCESSOR_ARCHITECTURE_ARM64: return PackageDependencyProcessorArchitectures_Arm64;
        case PROCESSOR_ARCHITECTURE_IA32_ON_ARM64: return PackageDependencyProcessorArchitectures_X86A64;
        default: return 0;
    }
}

/* A dependency of the system is resolved for the user who asks */
static
LONG
ReadDependencyUser(
    _In_ const DEPENDENCY_CRITERIA *Criteria,
    _Out_ PDEPENDENCY_USER User)
{
    LONG Error = ERROR_SUCCESS;

    if (!Criteria->User[0])
        Error = ReadCurrentUser(User->Sid);
    else if (!CopySid(sizeof(User->Sid), User->Sid, (PSID)Criteria->User))
        Error = GetLastError();
    return Error == ERROR_SUCCESS ? SidToText(User->Sid, User->Text) : Error;
}

/* An elevated process, a service or one that may control elevated windows has rights that others of its user lack */
static
BOOL
IsPrivilegedProcess(VOID)
{
    union
    {
        TOKEN_MANDATORY_LABEL Label;
        BYTE Space[sizeof(TOKEN_MANDATORY_LABEL) + SECURITY_MAX_SID_SIZE];
    } Buffer;
    TOKEN_ELEVATION Elevation;
    BOOL Privileged = TRUE;
    DWORD UIAccess;
    HANDLE Token;
    DWORD Size;
    PSID Level;

    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &Token))
        return TRUE;
    if (GetTokenInformation(Token, TokenElevation, &Elevation, sizeof(Elevation), &Size) &&
        GetTokenInformation(Token, TokenUIAccess, &UIAccess, sizeof(UIAccess), &Size) &&
        GetTokenInformation(Token, TokenIntegrityLevel, &Buffer, sizeof(Buffer), &Size))
    {
        Level = Buffer.Label.Label.Sid;
        Privileged = Elevation.TokenIsElevated || UIAccess ||
                     *GetSidSubAuthority(Level, *GetSidSubAuthorityCount(Level) - 1) >= SECURITY_MANDATORY_HIGH_RID;
    }
    CloseHandle(Token);
    return Privileged;
}

/*
 * Every process of a user can register an unpacked package of any family in developer mode and change its files later.
 * The libraries of the graph are found before all others, so a privileged process must not take such a package.
 * TODO: compare with Windows, which may accept it there.
 */
static
LONG
CheckOrigin(
    _In_ PCWSTR FullName)
{
    BOOL Unpacked;
    LONG Error;

    if (!IsPrivilegedProcess())
        return ERROR_SUCCESS;
    Error = AppxIndexReadUnpacked(FullName, &Unpacked);
    if (Error != ERROR_SUCCESS)
        return Error;
    return Unpacked ? ERROR_ACCESS_DISABLED_BY_POLICY : ERROR_SUCCESS;
}

/* Tells whether the name alone allows the package for the criteria, and gives its version */
static
BOOL
MatchesCriteria(
    _In_ PCWSTR FullName,
    _In_ const DEPENDENCY_CRITERIA *Criteria,
    _Out_ PULONGLONG Version)
{
    ULONG Architectures = Criteria->Architectures;
    WCHAR Family[APPX_FAMILY_NAME_SIZE];
    PACKAGE_ID_BUFFER Buffer;
    SYSTEM_INFO Info;

    *Version = 0;
    if (!Architectures)
    {
        GetSystemInfo(&Info);
        Architectures = PackageDependencyProcessorArchitectures_Neutral | ArchitectureFlag(Info.wProcessorArchitecture);
    }
    if (!IsValidPackageFullName(FullName) || !AppxNameFamily(FullName, Family) ||
        CompareStringOrdinal(Family, -1, Criteria->Family, -1, TRUE) != CSTR_EQUAL ||
        ParsePackageId(FullName, &Buffer) != ERROR_SUCCESS ||
        !(ArchitectureFlag(Buffer.Id.processorArchitecture) & Architectures) ||
        Buffer.Id.version.Version < Criteria->MinVersion)
    {
        return FALSE;
    }
    *Version = Buffer.Id.version.Version;
    return TRUE;
}

static
BOOL
IsPossibleResolution(
    _In_ PCWSTR FullName,
    _In_ const VOID *Context)
{
    ULONGLONG Version;

    return MatchesCriteria(FullName, Context, &Version);
}

/*
 * Finds the newest framework package of the family that meets the criteria and that this process may use. Without one
 * *FullName is NULL.
 */
static
LONG
ResolveCriteria(
    _In_ const DEPENDENCY_CRITERIA *Criteria,
    _In_ const DEPENDENCY_USER *User,
    _Outptr_result_maybenull_ PWSTR *FullName)
{
    ULONGLONG Version, BestVersion = 0;
    PCWSTR Best = NULL;
    PAPPX_NAME_LIST Names;
    BOOL Suitable;
    ULONG Index;
    LONG Error;

    *FullName = NULL;
    Error = AppxIndexListUser(User->Text, &Names);
    if (Error != ERROR_SUCCESS)
        return Error;
    for (Index = 0; Index < Names->Count; Index++)
    {
        if (!MatchesCriteria(Names->Names[Index], Criteria, &Version) || (Best && Version <= BestVersion) ||
            CheckOrigin(Names->Names[Index]) != ERROR_SUCCESS)
        {
            continue;
        }
        Error = CheckDependencyTarget(Names->Names[Index], FALSE, &Suitable);
        if (Error != ERROR_SUCCESS)
            break;
        if (!Suitable)
            continue;
        Best = Names->Names[Index];
        BestVersion = Version;
    }
    if (Best && Error == ERROR_SUCCESS)
    {
        *FullName = CopyToHeap(Best);
        if (!*FullName)
            Error = ERROR_NOT_ENOUGH_MEMORY;
    }
    AppxIndexFree(Names);
    return Error;
}

/* Gives the graph entry of this process for the dependency, or NULL. The caller holds DependencyLock */
static
PGRAPH_ENTRY
FindUse(
    _In_ PCWSTR Id,
    _In_ const DEPENDENCY_USER *User)
{
    PGRAPH_ENTRY Entry;

    for (Entry = PackageGraph; Entry; Entry = Entry->Next)
    {
        if (!wcscmp(Entry->Id, Id) && EqualSid(Entry->User.Sid, (PSID)User->Sid))
            break;
    }
    return Entry;
}

/*
 * Resolves the dependency to the package that is in use for it, and only without one to the newest package. A package
 * in use stays the result when it was removed meanwhile: two versions must not meet in one dependency, so it cannot
 * be added again until its last user gives it up. The caller holds ResolutionLock and for a shared dependency the
 * lock of the user.
 */
static
LONG
ResolveDependency(
    _In_ const DEPENDENCY *Dependency,
    _In_ const DEPENDENCY_USER *User,
    _Outptr_result_maybenull_ PWSTR *FullName)
{
    PGRAPH_ENTRY Entry;
    LONG Error = ERROR_SUCCESS;

    *FullName = NULL;
    AcquireSRWLockShared(&DependencyLock);
    Entry = FindUse(Dependency->Id, User);
    if (Entry && !(*FullName = CopyToHeap(Entry->Node->FullName)))
        Error = ERROR_NOT_ENOUGH_MEMORY;
    ReleaseSRWLockShared(&DependencyLock);
    if (Error != ERROR_SUCCESS || *FullName)
        return Error;

    if (Dependency->Criteria.LifetimeKind != PackageDependencyLifetimeKind_Process)
    {
        Error = ReadResolution(User->Text, Dependency->Id, IsPossibleResolution, &Dependency->Criteria, FullName);
        if (Error != ERROR_SUCCESS)
            return Error;
        if (*FullName)
        {
            /* What other processes use but this one may not leaves the dependency unresolved here */
            if (CheckOrigin(*FullName) == ERROR_ACCESS_DISABLED_BY_POLICY)
            {
                AppxIndexFree(*FullName);
                *FullName = NULL;
            }
            return ERROR_SUCCESS;
        }
    }
    return ResolveCriteria(&Dependency->Criteria, User, FullName);
}

static
LONG
LockDependency(
    _In_ const DEPENDENCY *Dependency,
    _In_ PDEPENDENCY_USER User,
    _Out_ PHANDLE Lock)
{
    LONG Error = ERROR_SUCCESS;

    *Lock = NULL;
    AcquireSRWLockExclusive(&ResolutionLock);
    if (Dependency->Criteria.LifetimeKind != PackageDependencyLifetimeKind_Process)
        Error = LockResolutions(User->Sid, Lock);
    if (Error != ERROR_SUCCESS)
        ReleaseSRWLockExclusive(&ResolutionLock);
    return Error;
}

static
VOID
UnlockDependency(
    _In_opt_ HANDLE Lock)
{
    if (Lock)
        UnlockResolutions(Lock);
    ReleaseSRWLockExclusive(&ResolutionLock);
}

static
HRESULT
TryCreatePackageDependency2AsProcess(
    _In_opt_ PSID User,
    _In_ PCWSTR PackageFamilyName,
    _In_ PACKAGE_VERSION MinVersion,
    _In_ PackageDependencyProcessorArchitectures Architectures,
    _In_ PackageDependencyLifetimeKind LifetimeKind,
    _In_opt_ PCWSTR LifetimeArtifact,
    _In_ CreatePackageDependencyOptions Options,
    _In_opt_ const FILETIME *LifetimeExpiration,
    _Outptr_ PWSTR *PackageDependencyId)
{
    WCHAR Sid[APPX_INDEX_NAME_SIZE];
    BOOL SystemScope = (Options & CreatePackageDependencyOptions_ScopeIsSystem) != 0;
    DEPENDENCY_USER Resolver;
    PDEPENDENCY Dependency;
    PWSTR FullName, Id;
    FILETIME Now;
    LONG Error;

    if (!PackageDependencyId)
        return E_INVALIDARG;
    *PackageDependencyId = NULL;
    if (!PackageFamilyName || !IsValidPackageFamilyName(PackageFamilyName, lstrlenW(PackageFamilyName)) ||
        (Architectures & ~VALID_ARCHITECTURES) || (Options & ~VALID_CREATE_OPTIONS) || (SystemScope && User) ||
        (User && !IsValidSid(User)) ||
        (ULONG)LifetimeKind > PackageDependencyLifetimeKind_RegistryKey ||
        (LifetimeKind == PackageDependencyLifetimeKind_Process) != !LifetimeArtifact ||
        (LifetimeKind == PackageDependencyLifetimeKind_FilePath && !IsAbsolutePath(LifetimeArtifact)))
    {
        return E_INVALIDARG;
    }

    Dependency = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Dependency));
    if (!Dependency)
        return E_OUTOFMEMORY;
    StringCchCopyW(Dependency->Criteria.Family, ARRAYSIZE(Dependency->Criteria.Family), PackageFamilyName);
    Dependency->Criteria.MinVersion = MinVersion.Version;
    Dependency->Criteria.Architectures = Architectures;
    Dependency->Criteria.LifetimeKind = LifetimeKind;
    Dependency->Criteria.Options = Options;
    if (LifetimeExpiration)
        Dependency->Criteria.Expiration = *LifetimeExpiration;
    GetSystemTimeAsFileTime(&Now);
    StringCchPrintfW(Dependency->Id, ARRAYSIZE(Dependency->Id), L"LNT-%08lx%08lx-%08lx-%08lx", Now.dwHighDateTime,
                     Now.dwLowDateTime, GetCurrentProcessId(), InterlockedIncrement(&IdCounter));

    Error = ERROR_SUCCESS;
    if (LifetimeArtifact && !(Dependency->Artifact = CopyToHeap(LifetimeArtifact)))
        Error = ERROR_NOT_ENOUGH_MEMORY;
    if (Error == ERROR_SUCCESS && !SystemScope)
    {
        if (!User)
            Error = ReadCurrentUser(Dependency->Criteria.User);
        else if (!CopySid(sizeof(Dependency->Criteria.User), Dependency->Criteria.User, User))
            Error = GetLastError();
        if (Error == ERROR_SUCCESS)
            Error = SidToText(Dependency->Criteria.User, Sid);
    }
    if (Error == ERROR_SUCCESS && IsDependencyExpired(SystemScope ? NULL : Sid, Dependency))
        Error = LifetimeArtifact ? ERROR_FILE_NOT_FOUND : ERROR_INVALID_PARAMETER;
    if (Error == ERROR_SUCCESS && !(Options & CreatePackageDependencyOptions_DoNotVerifyDependencyResolution))
    {
        FullName = NULL;
        Error = ReadDependencyUser(&Dependency->Criteria, &Resolver);
        if (Error == ERROR_SUCCESS)
            Error = ResolveCriteria(&Dependency->Criteria, &Resolver, &FullName);
        if (Error == ERROR_SUCCESS && !FullName)
        {
            FreeDependency(Dependency);
            return STATEREPOSITORY_E_DEPENDENCY_NOT_RESOLVED;
        }
        if (Error == ERROR_SUCCESS)
            AppxIndexFree(FullName);
    }
    if (Error != ERROR_SUCCESS)
    {
        FreeDependency(Dependency);
        return HRESULT_FROM_WIN32(Error);
    }

    Id = CopyToHeap(Dependency->Id);
    if (!Id)
    {
        FreeDependency(Dependency);
        return E_OUTOFMEMORY;
    }
    if (LifetimeKind == PackageDependencyLifetimeKind_Process)
    {
        AcquireSRWLockExclusive(&DependencyLock);
        Dependency->Next = ProcessDependencies;
        ProcessDependencies = Dependency;
        ReleaseSRWLockExclusive(&DependencyLock);
    }
    else
    {
        Error = WriteStored(SystemScope ? NULL : Sid, Dependency);
        FreeDependency(Dependency);
        if (Error != ERROR_SUCCESS)
        {
            HeapFree(GetProcessHeap(), 0, Id);
            return HRESULT_FROM_WIN32(Error);
        }
    }
    *PackageDependencyId = Id;
    return S_OK;
}

HRESULT
WINAPI
TryCreatePackageDependency2(
    _In_opt_ PSID User,
    _In_ PCWSTR PackageFamilyName,
    _In_ PACKAGE_VERSION MinVersion,
    _In_ PackageDependencyProcessorArchitectures Architectures,
    _In_ PackageDependencyLifetimeKind LifetimeKind,
    _In_opt_ PCWSTR LifetimeArtifact,
    _In_ CreatePackageDependencyOptions Options,
    _In_opt_ const FILETIME *LifetimeExpiration,
    _Outptr_ PWSTR *PackageDependencyId)
{
    HANDLE Token;
    HRESULT Result;

    Result = LeaveImpersonation(&Token);
    if (FAILED(Result))
        return Result;
    Result = TryCreatePackageDependency2AsProcess(User, PackageFamilyName, MinVersion, Architectures, LifetimeKind,
                                                  LifetimeArtifact, Options, LifetimeExpiration, PackageDependencyId);
    ReturnToImpersonation(Token);
    return Result;
}

HRESULT
WINAPI
TryCreatePackageDependency(
    _In_opt_ PSID User,
    _In_ PCWSTR PackageFamilyName,
    _In_ PACKAGE_VERSION MinVersion,
    _In_ PackageDependencyProcessorArchitectures Architectures,
    _In_ PackageDependencyLifetimeKind LifetimeKind,
    _In_opt_ PCWSTR LifetimeArtifact,
    _In_ CreatePackageDependencyOptions Options,
    _Outptr_ PWSTR *PackageDependencyId)
{
    return TryCreatePackageDependency2(User, PackageFamilyName, MinVersion, Architectures, LifetimeKind,
                                       LifetimeArtifact, Options, NULL, PackageDependencyId);
}

static
HRESULT
DeletePackageDependencyAsProcess(
    _In_ PCWSTR PackageDependencyId)
{
    WCHAR Sid[APPX_INDEX_NAME_SIZE];
    PDEPENDENCY *Link, Found;
    LONG Error;

    if (!PackageDependencyId || !*PackageDependencyId || lstrlenW(PackageDependencyId) >= DEPENDENCY_ID_SIZE ||
        wcschr(PackageDependencyId, L'\\'))
    {
        return E_INVALIDARG;
    }

    AcquireSRWLockExclusive(&DependencyLock);
    for (Link = &ProcessDependencies; *Link && lstrcmpW((*Link)->Id, PackageDependencyId); Link = &(*Link)->Next)
        ;
    Found = *Link;
    if (Found)
        *Link = Found->Next;
    ReleaseSRWLockExclusive(&DependencyLock);
    if (Found)
    {
        FreeDependency(Found);
        return S_OK;
    }

    Error = AppxIndexCurrentUser(Sid);
    if (Error == ERROR_SUCCESS)
        Error = DeleteStored(Sid, PackageDependencyId);
    if (Error == ERROR_FILE_NOT_FOUND)
        Error = DeleteStored(NULL, PackageDependencyId);
    return HRESULT_FROM_WIN32(Error == ERROR_FILE_NOT_FOUND ? ERROR_NOT_FOUND : Error);
}

HRESULT
WINAPI
DeletePackageDependency(
    _In_ PCWSTR PackageDependencyId)
{
    HANDLE Token;
    HRESULT Result;

    Result = LeaveImpersonation(&Token);
    if (FAILED(Result))
        return Result;
    Result = DeletePackageDependencyAsProcess(PackageDependencyId);
    ReturnToImpersonation(Token);
    return Result;
}

static
HRESULT
GetResolvedPackageFullNameForPackageDependencyAsProcess(
    _In_ PCWSTR PackageDependencyId,
    _Outptr_result_maybenull_ PWSTR *PackageFullName)
{
    PDEPENDENCY Dependency;
    DEPENDENCY_USER User;
    HANDLE Lock;
    LONG Error;

    if (!PackageFullName)
        return E_INVALIDARG;
    *PackageFullName = NULL;
    if (!PackageDependencyId)
        return E_INVALIDARG;
    Error = LookupDependency(PackageDependencyId, &Dependency);
    if (Error != ERROR_SUCCESS)
        return HRESULT_FROM_WIN32(Error);
    Error = ReadDependencyUser(&Dependency->Criteria, &User);
    if (Error == ERROR_SUCCESS)
        Error = LockDependency(Dependency, &User, &Lock);
    if (Error == ERROR_SUCCESS)
    {
        Error = ResolveDependency(Dependency, &User, PackageFullName);
        UnlockDependency(Lock);
    }
    FreeDependency(Dependency);
    return HRESULT_FROM_WIN32(Error);
}

HRESULT
WINAPI
GetResolvedPackageFullNameForPackageDependency(
    _In_ PCWSTR PackageDependencyId,
    _Outptr_result_maybenull_ PWSTR *PackageFullName)
{
    HANDLE Token;
    HRESULT Result;

    Result = LeaveImpersonation(&Token);
    if (FAILED(Result))
        return Result;
    Result = GetResolvedPackageFullNameForPackageDependencyAsProcess(PackageDependencyId, PackageFullName);
    ReturnToImpersonation(Token);
    return Result;
}

HRESULT
WINAPI
GetResolvedPackageFullNameForPackageDependency2(
    _In_ PCWSTR PackageDependencyId,
    _Outptr_result_maybenull_ PWSTR *PackageFullName)
{
    return GetResolvedPackageFullNameForPackageDependency(PackageDependencyId, PackageFullName);
}

static
BOOL
PrefersSystem32(VOID)
{
    struct
    {
        ULONG Policy;
        ULONG Flags;
    } ImageLoadPolicy = { ProcessImageLoadPolicy, 0 };

    return NT_SUCCESS(NtQueryInformationProcess(NtCurrentProcess(), ProcessMitigationPolicy, &ImageLoadPolicy,
                                                sizeof(ImageLoadPolicy), NULL)) &&
           (ImageLoadPolicy.Flags & 4);
}

/* Puts the folders of the graph, in its order, before the other folders that the loader searches for a library */
BOOL
PrependPackageGraph(
    _Inout_ PWSTR *SearchPath)
{
    WCHAR System32[MAX_PATH] = L"";
    PGRAPH_ENTRY Entry;
    SIZE_T Length;
    PWSTR Result;

    /* Most processes never add a package; the lists under the lock decide, this only saves taking it */
    if (!ReadPointerNoFence((PVOID *)&PackageGraph))
        return TRUE;
    if (PrefersSystem32())
        GetSystemDirectoryW(System32, ARRAYSIZE(System32));

    AcquireSRWLockShared(&DependencyLock);
    Length = wcslen(System32) + 1 + wcslen(*SearchPath) + 1;
    for (Entry = PackageGraph; Entry; Entry = Entry->Next)
        Length += wcslen(Entry->Node->Path) + 1;
    Result = HeapAlloc(GetProcessHeap(), 0, Length * sizeof(WCHAR));
    if (Result)
    {
        StringCchCopyW(Result, Length, System32);
        if (System32[0])
            StringCchCatW(Result, Length, L";");
        for (Entry = PackageGraph; Entry; Entry = Entry->Next)
        {
            StringCchCatW(Result, Length, Entry->Node->Path);
            StringCchCatW(Result, Length, L";");
        }
        StringCchCatW(Result, Length, *SearchPath);
    }
    ReleaseSRWLockShared(&DependencyLock);
    if (!Result)
        return FALSE;
    RtlReleasePath(*SearchPath);
    *SearchPath = Result;
    return TRUE;
}

LONG
WINAPI
LntFindPackageGraphClass(
    _In_ PCWSTR ClassId,
    _Outptr_ PWSTR *Library)
{
    LONG Error = ERROR_NOT_FOUND;
    PGRAPH_ENTRY Entry;
    PMANIFEST_CLASS Class;
    SIZE_T Length;
    ULONG Index;

    *Library = NULL;
    AcquireSRWLockShared(&DependencyLock);
    for (Entry = PackageGraph; Entry && Error == ERROR_NOT_FOUND; Entry = Entry->Next)
    {
        for (Index = 0; Index < Entry->Manifest->ClassCount; Index++)
        {
            Class = &Entry->Manifest->Classes[Index];
            if (wcscmp(Class->Name, ClassId))
                continue;
            Length = wcslen(Entry->Node->Path) + 1 + wcslen(Class->Library) + 1;
            *Library = HeapAlloc(GetProcessHeap(), 0, Length * sizeof(WCHAR));
            if (*Library)
                StringCchPrintfW(*Library, Length, L"%s\\%s", Entry->Node->Path, Class->Library);
            Error = *Library ? ERROR_SUCCESS : ERROR_NOT_ENOUGH_MEMORY;
            break;
        }
    }
    ReleaseSRWLockShared(&DependencyLock);
    return Error;
}

/* Gives the packages that AddPackageDependency added, in the order of the graph */
LONG
GetDynamicPackageInfo(
    _In_ UINT32 Flags,
    _Inout_ UINT32 *BufferLength,
    _Out_writes_bytes_opt_(*BufferLength) BYTE *Buffer,
    _Out_opt_ UINT32 *Count)
{
    PPACKAGE_NODE *Nodes;
    PGRAPH_ENTRY Entry;
    UINT32 Total = 0;
    LONG Error;

    if (!Buffer && *BufferLength)
        return ERROR_INVALID_PARAMETER;
    AcquireSRWLockShared(&DependencyLock);
    for (Entry = PackageGraph; Entry; Entry = Entry->Next)
        Total++;
    Nodes = HeapAlloc(GetProcessHeap(), 0, max(Total, 1) * sizeof(*Nodes));
    if (!Total)
    {
        Error = APPMODEL_ERROR_NO_PACKAGE;
    }
    else if (!Nodes)
    {
        Error = ERROR_NOT_ENOUGH_MEMORY;
    }
    else
    {
        for (Entry = PackageGraph, Total = 0; Entry; Entry = Entry->Next)
            Nodes[Total++] = Entry->Node;
        Error = WritePackageNodes(Nodes, Total, Flags, BufferLength, Buffer, Count);
    }
    ReleaseSRWLockShared(&DependencyLock);
    AppxIndexFree(Nodes);
    return Error;
}

static
VOID
FreeGraphEntry(
    _In_ PGRAPH_ENTRY Entry)
{
    if (Entry->UseEvent)
        CloseHandle(Entry->UseEvent);
    FreePackageNode(Entry->Node);
    FreePackageManifest(Entry->Manifest);
    HeapFree(GetProcessHeap(), 0, Entry);
}

static
LONG
CreateGraphEntry(
    _In_ const DEPENDENCY *Dependency,
    _In_ const DEPENDENCY_USER *User,
    _In_ PCWSTR FullName,
    _In_ INT32 Rank,
    _In_ AddPackageDependencyOptions2 Options,
    _Outptr_ PGRAPH_ENTRY *Result)
{
    WCHAR EventName[ARRAYSIZE(DEPENDENCY_EVENT_FORMAT) + DEPENDENCY_ID_SIZE + 10];
    PGRAPH_ENTRY Entry;
    LONG Error;

    *Result = NULL;
    Entry = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Entry));
    if (!Entry)
        return ERROR_NOT_ENOUGH_MEMORY;
    Entry->Rank = Rank;
    Entry->Shared = Dependency->Criteria.LifetimeKind != PackageDependencyLifetimeKind_Process;
    Entry->User = *User;
    StringCchCopyW(Entry->Id, ARRAYSIZE(Entry->Id), Dependency->Id);
    /* The name can come from a record. An older version whose successor is registered too still belongs to the user */
    if (AppxIndexReadState(APPX_INDEX_USERS, User->Text, FullName) != APPX_STATE_READY)
        Error = ERROR_NOT_FOUND;
    else
        Error = CreatePackageNode(FullName, &Entry->Node);
    /* After the path was read, so that it cannot be the path of a package that replaced the checked one */
    if (Error == ERROR_SUCCESS)
        Error = CheckOrigin(FullName);
    if (Error == ERROR_SUCCESS)
        Error = ReadPackageManifest(Entry->Node->Path, &Entry->Manifest);
    if (Error == ERROR_SUCCESS && !IsFrameworkManifest(Entry->Manifest))
        Error = ERROR_NOT_FOUND;
    /* TODO: add the packages that a package with dependencies of its own needs; a framework package has none */
    if (Error == ERROR_SUCCESS && Entry->Manifest->DependencyCount &&
        !(Options & AddPackageDependencyOptions2_SpecifiedPackageFamilyOnly))
    {
        Error = ERROR_NOT_SUPPORTED;
    }
    if (Error != ERROR_SUCCESS)
    {
        FreeGraphEntry(Entry);
        return Error;
    }
    Entry->Node->Properties = Entry->Manifest->Properties | PACKAGE_PROPERTY_DYNAMIC;

    /* Other processes see by this event that the dependency is in use; the system removes it with the process */
    StringCchPrintfW(EventName, ARRAYSIZE(EventName), DEPENDENCY_EVENT_FORMAT, Dependency->Id, GetCurrentProcessId());
    Entry->UseEvent = CreateEventW(NULL, TRUE, FALSE, EventName);
    *Result = Entry;
    return ERROR_SUCCESS;
}

static
HRESULT
AddPackageDependency2AsProcess(
    _In_ PCWSTR PackageDependencyId,
    _In_ INT32 Rank,
    _In_ AddPackageDependencyOptions2 Options,
    _Out_ PACKAGEDEPENDENCY_CONTEXT *PackageDependencyContext,
    _Outptr_opt_result_maybenull_ PWSTR *PackageFullName)
{
    PGRAPH_ENTRY Entry = NULL, *Link;
    PWSTR FullName = NULL;
    PDEPENDENCY Dependency;
    BYTE ProcessUser[SECURITY_MAX_SID_SIZE];
    DEPENDENCY_USER User;
    HANDLE Lock;
    LONG Error;

    if (PackageDependencyContext)
        *PackageDependencyContext = NULL;
    if (PackageFullName)
        *PackageFullName = NULL;
    if (!PackageDependencyId || !PackageDependencyContext ||
        (Options & ~(AddPackageDependencyOptions2_PrependIfRankCollision |
                     AddPackageDependencyOptions2_SpecifiedPackageFamilyOnly)))
    {
        return E_INVALIDARG;
    }

    Error = LookupDependency(PackageDependencyId, &Dependency);
    if (Error != ERROR_SUCCESS)
        return HRESULT_FROM_WIN32(Error);
    Error = ReadDependencyUser(&Dependency->Criteria, &User);
    if (Error == ERROR_SUCCESS)
        Error = ReadCurrentUser(ProcessUser);
    /* A process can create a dependency for another user, but the libraries of that user are not for it */
    if (Error == ERROR_SUCCESS && !EqualSid(ProcessUser, User.Sid))
        Error = ERROR_ACCESS_DENIED;
    if (Error == ERROR_SUCCESS)
        Error = LockDependency(Dependency, &User, &Lock);
    if (Error != ERROR_SUCCESS)
    {
        FreeDependency(Dependency);
        return HRESULT_FROM_WIN32(Error);
    }

    Error = ResolveDependency(Dependency, &User, &FullName);
    if (Error == ERROR_SUCCESS && FullName)
        Error = CreateGraphEntry(Dependency, &User, FullName, Rank, Options, &Entry);
    if (Error == ERROR_SUCCESS && Entry && Entry->Shared)
    {
        Error = WriteResolution(User.Text, Entry->Id, FullName);
        if (Error != ERROR_SUCCESS)
        {
            FreeGraphEntry(Entry);
            Entry = NULL;
        }
    }
    if (Entry)
    {
        AcquireSRWLockExclusive(&DependencyLock);
        for (Link = &PackageGraph; *Link; Link = &(*Link)->Next)
        {
            if ((*Link)->Rank > Rank ||
                ((*Link)->Rank == Rank && (Options & AddPackageDependencyOptions2_PrependIfRankCollision)))
            {
                break;
            }
        }
        Entry->Next = *Link;
        *Link = Entry;
        GraphRevision++;
        ReleaseSRWLockExclusive(&DependencyLock);
    }
    UnlockDependency(Lock);
    FreeDependency(Dependency);
    if (!Entry)
    {
        AppxIndexFree(FullName);
        return Error == ERROR_SUCCESS ? STATEREPOSITORY_E_DEPENDENCY_NOT_RESOLVED : HRESULT_FROM_WIN32(Error);
    }

    *PackageDependencyContext = (PACKAGEDEPENDENCY_CONTEXT)Entry;
    if (PackageFullName)
        *PackageFullName = FullName;
    else
        AppxIndexFree(FullName);
    return S_OK;
}

HRESULT
WINAPI
AddPackageDependency2(
    _In_ PCWSTR PackageDependencyId,
    _In_ INT32 Rank,
    _In_ AddPackageDependencyOptions2 Options,
    _Out_ PACKAGEDEPENDENCY_CONTEXT *PackageDependencyContext,
    _Outptr_opt_result_maybenull_ PWSTR *PackageFullName)
{
    HANDLE Token;
    HRESULT Result;

    Result = LeaveImpersonation(&Token);
    if (FAILED(Result))
        return Result;
    Result = AddPackageDependency2AsProcess(PackageDependencyId, Rank, Options, PackageDependencyContext,
                                           PackageFullName);
    ReturnToImpersonation(Token);
    return Result;
}

HRESULT
WINAPI
AddPackageDependency(
    _In_ PCWSTR PackageDependencyId,
    _In_ INT32 Rank,
    _In_ AddPackageDependencyOptions Options,
    _Out_ PACKAGEDEPENDENCY_CONTEXT *PackageDependencyContext,
    _Outptr_opt_result_maybenull_ PWSTR *PackageFullName)
{
    if (Options & ~AddPackageDependencyOptions_PrependIfRankCollision)
        return E_INVALIDARG;
    return AddPackageDependency2(PackageDependencyId, Rank, (AddPackageDependencyOptions2)Options,
                                 PackageDependencyContext, PackageFullName);
}

static
HRESULT
RemovePackageDependencyAsProcess(
    _In_ PACKAGEDEPENDENCY_CONTEXT PackageDependencyContext)
{
    PGRAPH_ENTRY *Link, Entry;
    BOOL LastUse = FALSE;
    HANDLE Lock;

    if (!PackageDependencyContext)
        return E_INVALIDARG;
    AcquireSRWLockExclusive(&ResolutionLock);
    AcquireSRWLockExclusive(&DependencyLock);
    for (Link = &PackageGraph; *Link && *Link != (PGRAPH_ENTRY)PackageDependencyContext; Link = &(*Link)->Next)
        ;
    Entry = *Link;
    if (Entry)
    {
        *Link = Entry->Next;
        LastUse = !FindUse(Entry->Id, &Entry->User);
        GraphRevision++;
    }
    ReleaseSRWLockExclusive(&DependencyLock);
    /* Without the lock the record stays until the process ends, which only keeps the version longer */
    if (LastUse && Entry->Shared && LockResolutions(Entry->User.Sid, &Lock) == ERROR_SUCCESS)
    {
        RemoveResolution(Entry->User.Text, Entry->Id);
        UnlockResolutions(Lock);
    }
    ReleaseSRWLockExclusive(&ResolutionLock);
    if (!Entry)
        return E_INVALIDARG;
    FreeGraphEntry(Entry);
    return S_OK;
}

HRESULT
WINAPI
RemovePackageDependency(
    _In_ PACKAGEDEPENDENCY_CONTEXT PackageDependencyContext)
{
    HANDLE Token;
    HRESULT Result;

    Result = LeaveImpersonation(&Token);
    if (FAILED(Result))
        return Result;
    Result = RemovePackageDependencyAsProcess(PackageDependencyContext);
    ReturnToImpersonation(Token);
    return Result;
}

HRESULT
WINAPI
GetIdForPackageDependencyContext(
    _In_ PACKAGEDEPENDENCY_CONTEXT PackageDependencyContext,
    _Outptr_result_maybenull_ PWSTR *PackageDependencyId)
{
    HRESULT Result = E_INVALIDARG;
    PGRAPH_ENTRY Entry;

    if (!PackageDependencyId)
        return E_INVALIDARG;
    *PackageDependencyId = NULL;
    if (!PackageDependencyContext)
        return E_INVALIDARG;
    AcquireSRWLockShared(&DependencyLock);
    for (Entry = PackageGraph; Entry && Entry != (PGRAPH_ENTRY)PackageDependencyContext; Entry = Entry->Next)
        ;
    if (Entry)
    {
        *PackageDependencyId = CopyToHeap(Entry->Id);
        Result = *PackageDependencyId ? S_OK : E_OUTOFMEMORY;
    }
    ReleaseSRWLockShared(&DependencyLock);
    return Result;
}

UINT32
WINAPI
GetPackageGraphRevisionId(VOID)
{
    UINT32 Revision;

    AcquireSRWLockShared(&DependencyLock);
    Revision = GraphRevision;
    ReleaseSRWLockShared(&DependencyLock);
    return Revision;
}

static
HRESULT
GetPackageDependencyInformationAsProcess(
    _In_ PCWSTR PackageDependencyId,
    _Outptr_opt_result_maybenull_ PSID *User,
    _Outptr_opt_result_maybenull_ PWSTR *PackageFamilyName,
    _Out_opt_ PACKAGE_VERSION *MinVersion,
    _Out_opt_ PackageDependencyProcessorArchitectures *Architectures,
    _Out_opt_ PackageDependencyLifetimeKind *LifetimeKind,
    _Outptr_opt_result_maybenull_ PWSTR *LifetimeArtifact,
    _Out_opt_ CreatePackageDependencyOptions *Options,
    _Out_opt_ FILETIME *LifetimeExpiration)
{
    PWSTR Family = NULL, Artifact = NULL;
    PDEPENDENCY Dependency;
    PSID Sid = NULL;
    LONG Error;

    if (User)
        *User = NULL;
    if (PackageFamilyName)
        *PackageFamilyName = NULL;
    if (LifetimeArtifact)
        *LifetimeArtifact = NULL;
    if (!PackageDependencyId)
        return E_INVALIDARG;
    Error = LookupDependency(PackageDependencyId, &Dependency);
    if (Error != ERROR_SUCCESS)
        return HRESULT_FROM_WIN32(Error);

    if ((User && Dependency->Criteria.User[0] &&
         !(Sid = HeapAlloc(GetProcessHeap(), 0, GetLengthSid(Dependency->Criteria.User)))) ||
        (PackageFamilyName && !(Family = CopyToHeap(Dependency->Criteria.Family))) ||
        (LifetimeArtifact && Dependency->Artifact && !(Artifact = CopyToHeap(Dependency->Artifact))))
    {
        AppxIndexFree(Sid);
        AppxIndexFree(Family);
        FreeDependency(Dependency);
        return E_OUTOFMEMORY;
    }
    if (Sid)
        CopyMemory(Sid, Dependency->Criteria.User, GetLengthSid(Dependency->Criteria.User));

    if (User)
        *User = Sid;
    if (PackageFamilyName)
        *PackageFamilyName = Family;
    if (LifetimeArtifact)
        *LifetimeArtifact = Artifact;
    if (MinVersion)
        MinVersion->Version = Dependency->Criteria.MinVersion;
    if (Architectures)
        *Architectures = Dependency->Criteria.Architectures;
    if (LifetimeKind)
        *LifetimeKind = Dependency->Criteria.LifetimeKind;
    if (Options)
        *Options = Dependency->Criteria.Options;
    if (LifetimeExpiration)
        *LifetimeExpiration = Dependency->Criteria.Expiration;
    FreeDependency(Dependency);
    return S_OK;
}

HRESULT
WINAPI
GetPackageDependencyInformation(
    _In_ PCWSTR PackageDependencyId,
    _Outptr_opt_result_maybenull_ PSID *User,
    _Outptr_opt_result_maybenull_ PWSTR *PackageFamilyName,
    _Out_opt_ PACKAGE_VERSION *MinVersion,
    _Out_opt_ PackageDependencyProcessorArchitectures *Architectures,
    _Out_opt_ PackageDependencyLifetimeKind *LifetimeKind,
    _Outptr_opt_result_maybenull_ PWSTR *LifetimeArtifact,
    _Out_opt_ CreatePackageDependencyOptions *Options,
    _Out_opt_ FILETIME *LifetimeExpiration)
{
    HANDLE Token;
    HRESULT Result;

    Result = LeaveImpersonation(&Token);
    if (FAILED(Result))
        return Result;
    Result = GetPackageDependencyInformationAsProcess(PackageDependencyId, User, PackageFamilyName, MinVersion,
                                                     Architectures, LifetimeKind, LifetimeArtifact, Options,
                                                     LifetimeExpiration);
    ReturnToImpersonation(Token);
    return Result;
}

typedef struct _ID_LIST
{
    ULONG Count;
    ULONG Capacity;
    WCHAR (*Ids)[DEPENDENCY_ID_SIZE];
} ID_LIST, *PID_LIST;

static
LONG
AppendId(
    _Inout_ PID_LIST List,
    _In_ PCWSTR Id)
{
    ULONG Capacity;
    PVOID Memory;

    if (List->Count == List->Capacity)
    {
        Capacity = List->Capacity ? List->Capacity * 2 : 16;
        Memory = List->Ids ? HeapReAlloc(GetProcessHeap(), 0, List->Ids, Capacity * sizeof(List->Ids[0]))
                           : HeapAlloc(GetProcessHeap(), 0, Capacity * sizeof(List->Ids[0]));
        if (!Memory)
            return ERROR_NOT_ENOUGH_MEMORY;
        List->Ids = Memory;
        List->Capacity = Capacity;
    }
    StringCchCopyW(List->Ids[List->Count++], DEPENDENCY_ID_SIZE, Id);
    return ERROR_SUCCESS;
}

static
LONG
ListStored(
    _In_opt_ PCWSTR Sid,
    _In_opt_ PCWSTR Family,
    _Inout_ PID_LIST List)
{
    ID_LIST Names = { 0 };
    WCHAR Name[DEPENDENCY_ID_SIZE];
    PDEPENDENCY Dependency;
    DWORD Index, Length;
    HKEY Key;
    LONG Error;

    Error = OpenDependencyKey(Sid, L"", FALSE, KEY_ENUMERATE_SUB_KEYS, &Key);
    if (Error != ERROR_SUCCESS)
        return Error == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : Error;
    /* Reading an entry can delete it, so the names are collected first */
    for (Index = 0; Error == ERROR_SUCCESS; Index++)
    {
        Length = ARRAYSIZE(Name);
        Error = RegEnumKeyExW(Key, Index, Name, &Length, NULL, NULL, NULL, NULL);
        if (Error == ERROR_SUCCESS)
            Error = AppendId(&Names, Name);
        else if (Error == ERROR_MORE_DATA)
            Error = ERROR_SUCCESS;
    }
    RegCloseKey(Key);
    if (Error == ERROR_NO_MORE_ITEMS)
        Error = ERROR_SUCCESS;

    for (Index = 0; Error == ERROR_SUCCESS && Index < Names.Count; Index++)
    {
        if (ReadLive(Sid, Names.Ids[Index], &Dependency) != ERROR_SUCCESS)
            continue;
        if (!Family || CompareStringOrdinal(Dependency->Criteria.Family, -1, Family, -1, TRUE) == CSTR_EQUAL)
            Error = AppendId(List, Names.Ids[Index]);
        FreeDependency(Dependency);
    }
    AppxIndexFree(Names.Ids);
    return Error;
}

static
HRESULT
FindPackageDependencyAsProcess(
    _In_ const FindPackageDependencyCriteria *Criteria,
    _Out_ UINT32 *Count,
    _Outptr_result_maybenull_ PWSTR **PackageDependencyIds)
{
    BYTE CurrentUser[SECURITY_MAX_SID_SIZE];
    WCHAR Sid[APPX_INDEX_NAME_SIZE];
    ID_LIST List = { 0 };
    PSID User = NULL;
    PDEPENDENCY Current;
    PWSTR *Pointers, Text;
    ULONG Index;
    BOOL Matches;
    LONG Error = ERROR_SUCCESS;

    if (Count)
        *Count = 0;
    if (PackageDependencyIds)
        *PackageDependencyIds = NULL;
    if (!Criteria || !Count || !PackageDependencyIds || (Criteria->ScopeIsSystem && Criteria->User) ||
        (Criteria->User && !IsValidSid(Criteria->User)))
    {
        return E_INVALIDARG;
    }

    if (!Criteria->ScopeIsSystem)
    {
        User = Criteria->User ? Criteria->User : CurrentUser;
        if (!Criteria->User)
            Error = ReadCurrentUser(CurrentUser);
        if (Error == ERROR_SUCCESS)
            Error = SidToText(User, Sid);
        if (Error != ERROR_SUCCESS)
            return HRESULT_FROM_WIN32(Error);
    }

    AcquireSRWLockShared(&DependencyLock);
    for (Current = ProcessDependencies; Current && Error == ERROR_SUCCESS; Current = Current->Next)
    {
        Matches = !User == !Current->Criteria.User[0] && (!User || EqualSid(Current->Criteria.User, User));
        if (Matches && !IsDependencyExpired(NULL, Current) &&
            (!Criteria->PackageFamilyName ||
             CompareStringOrdinal(Current->Criteria.Family, -1, Criteria->PackageFamilyName, -1, TRUE) == CSTR_EQUAL))
        {
            Error = AppendId(&List, Current->Id);
        }
    }
    ReleaseSRWLockShared(&DependencyLock);
    if (Error == ERROR_SUCCESS)
        Error = ListStored(User ? Sid : NULL, Criteria->PackageFamilyName, &List);

    /* The pointers and the text are one block, which the caller frees with one call */
    if (Error == ERROR_SUCCESS && List.Count)
    {
        Pointers = HeapAlloc(GetProcessHeap(), 0, List.Count * (sizeof(PWSTR) + sizeof(List.Ids[0])));
        if (!Pointers)
        {
            Error = ERROR_NOT_ENOUGH_MEMORY;
        }
        else
        {
            Text = (PWSTR)(Pointers + List.Count);
            CopyMemory(Text, List.Ids, List.Count * sizeof(List.Ids[0]));
            for (Index = 0; Index < List.Count; Index++)
                Pointers[Index] = Text + Index * DEPENDENCY_ID_SIZE;
            *Count = List.Count;
            *PackageDependencyIds = Pointers;
        }
    }
    AppxIndexFree(List.Ids);
    return HRESULT_FROM_WIN32(Error);
}

HRESULT
WINAPI
FindPackageDependency(
    _In_ const FindPackageDependencyCriteria *Criteria,
    _Out_ UINT32 *Count,
    _Outptr_result_maybenull_ PWSTR **PackageDependencyIds)
{
    HANDLE Token;
    HRESULT Result;

    Result = LeaveImpersonation(&Token);
    if (FAILED(Result))
        return Result;
    Result = FindPackageDependencyAsProcess(Criteria, Count, PackageDependencyIds);
    ReturnToImpersonation(Token);
    return Result;
}

static
HRESULT
GetProcessesUsingPackageDependencyAsProcess(
    _In_ PCWSTR PackageDependencyId,
    _In_opt_ PSID User,
    _In_ BOOL ScopeIsSystem,
    _Out_ UINT32 *ProcessIdsCount,
    _Outptr_result_maybenull_ DWORD **ProcessIds)
{
    WCHAR EventName[ARRAYSIZE(DEPENDENCY_EVENT_FORMAT) + DEPENDENCY_ID_SIZE + 10];
    PSYSTEM_PROCESS_INFORMATION Processes, Process;
    PDEPENDENCY Dependency;
    UINT32 Total = 1, Found = 0;
    DWORD *Ids, ProcessId;
    HANDLE Event;
    LONG Error;

    if (ProcessIdsCount)
        *ProcessIdsCount = 0;
    if (ProcessIds)
        *ProcessIds = NULL;
    if (!PackageDependencyId || !ProcessIdsCount || !ProcessIds || (ScopeIsSystem && User) ||
        (User && !IsValidSid(User)))
    {
        return E_INVALIDARG;
    }

    Error = LookupDependency(PackageDependencyId, &Dependency);
    if (Error != ERROR_SUCCESS)
        return HRESULT_FROM_WIN32(Error);
    if ((ScopeIsSystem && Dependency->Criteria.User[0]) ||
        (User && (!Dependency->Criteria.User[0] || !EqualSid(User, Dependency->Criteria.User))))
    {
        Error = ERROR_NOT_FOUND;
    }
    FreeDependency(Dependency);
    if (Error == ERROR_SUCCESS)
        Error = QueryProcesses(&Processes);
    if (Error != ERROR_SUCCESS)
        return HRESULT_FROM_WIN32(Error);

    for (Process = Processes; Process->NextEntryOffset; Total++)
        Process = (PSYSTEM_PROCESS_INFORMATION)((PBYTE)Process + Process->NextEntryOffset);
    Ids = HeapAlloc(GetProcessHeap(), 0, Total * sizeof(*Ids));
    for (Process = Processes; Ids; Process = (PSYSTEM_PROCESS_INFORMATION)((PBYTE)Process + Process->NextEntryOffset))
    {
        ProcessId = HandleToUlong(Process->UniqueProcessId);
        StringCchPrintfW(EventName, ARRAYSIZE(EventName), DEPENDENCY_EVENT_FORMAT, PackageDependencyId, ProcessId);
        Event = OpenEventW(SYNCHRONIZE, FALSE, EventName);
        if (Event || GetLastError() == ERROR_ACCESS_DENIED)
            Ids[Found++] = ProcessId;
        if (Event)
            CloseHandle(Event);
        if (!Process->NextEntryOffset)
            break;
    }
    HeapFree(GetProcessHeap(), 0, Processes);
    if (!Ids)
        return E_OUTOFMEMORY;
    if (!Found)
    {
        HeapFree(GetProcessHeap(), 0, Ids);
        return S_OK;
    }
    *ProcessIdsCount = Found;
    *ProcessIds = Ids;
    return S_OK;
}

HRESULT
WINAPI
GetProcessesUsingPackageDependency(
    _In_ PCWSTR PackageDependencyId,
    _In_opt_ PSID User,
    _In_ BOOL ScopeIsSystem,
    _Out_ UINT32 *ProcessIdsCount,
    _Outptr_result_maybenull_ DWORD **ProcessIds)
{
    HANDLE Token;
    HRESULT Result;

    Result = LeaveImpersonation(&Token);
    if (FAILED(Result))
        return Result;
    Result = GetProcessesUsingPackageDependencyAsProcess(PackageDependencyId, User, ScopeIsSystem, ProcessIdsCount,
                                                        ProcessIds);
    ReturnToImpersonation(Token);
    return Result;
}

HRESULT
WINAPI
GetCurrentPackageInfo3(
    _In_ UINT32 Flags,
    _In_ PackageInfo3Type InfoType,
    _Inout_ UINT32 *BufferLength,
    _Out_writes_bytes_opt_(*BufferLength) VOID *Buffer,
    _Out_opt_ UINT32 *Count)
{
    UINT32 Available;

    UNREFERENCED_PARAMETER(Flags);

    if (!BufferLength || (!Buffer && *BufferLength) || InfoType != PackageInfo3Type_PackageInfoGeneration)
        return E_INVALIDARG;
    Available = *BufferLength;
    *BufferLength = sizeof(UINT32);
    if (Count)
        *Count = 1;
    if (Available < sizeof(UINT32))
        return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
    *(UINT32 *)Buffer = GetPackageGraphRevisionId();
    return S_OK;
}
