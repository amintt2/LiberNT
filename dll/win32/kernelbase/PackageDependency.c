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
#include <strsafe.h>
#include "PackageNames.h"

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

/* A member of the package graph; its address is the context that the caller gets */
typedef struct _GRAPH_ENTRY
{
    struct _GRAPH_ENTRY *Next;
    INT32 Rank;
    PVOID DirectoryCookie;
    HANDLE UseEvent;
    PWSTR Path;
    WCHAR Id[DEPENDENCY_ID_SIZE];
} GRAPH_ENTRY, *PGRAPH_ENTRY;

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
    if (Error == ERROR_SUCCESS)
    {
        Criteria->Family[APPX_FAMILY_NAME_SIZE - 1] = UNICODE_NULL;
        if (Type != REG_BINARY || Size != sizeof(*Criteria) ||
            (Criteria->User[0] &&
             (!IsValidSid(Criteria->User) || GetLengthSid(Criteria->User) > sizeof(Criteria->User))) ||
            !IsValidPackageFamilyName(Criteria->Family, lstrlenW(Criteria->Family)))
        {
            Error = ERROR_INVALID_DATA;
        }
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
        if (Error == ERROR_SUCCESS && Type != REG_SZ)
            Error = ERROR_INVALID_DATA;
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
IsAbsolutePath(
    _In_ PCWSTR Path)
{
    return (Path[0] == L'\\' && Path[1] == L'\\') || (Path[0] && Path[1] == L':' && Path[2] == L'\\');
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

/* Finds the newest package of the family that meets the criteria; without one *FullName is NULL */
static
LONG
ResolveCriteria(
    _In_ const DEPENDENCY_CRITERIA *Criteria,
    _Outptr_result_maybenull_ PWSTR *FullName)
{
    union
    {
        PACKAGE_ID Id;
        BYTE Space[1024];
    } Buffer;
    WCHAR Sid[APPX_INDEX_NAME_SIZE], Family[APPX_FAMILY_NAME_SIZE];
    ULONG Architectures = Criteria->Architectures, Index;
    PCWSTR Best = NULL;
    ULONGLONG BestVersion = 0;
    PAPPX_NAME_LIST Names;
    SYSTEM_INFO Info;
    UINT32 Size;
    LONG Error;

    *FullName = NULL;
    if (!Architectures)
    {
        GetSystemInfo(&Info);
        Architectures = PackageDependencyProcessorArchitectures_Neutral | ArchitectureFlag(Info.wProcessorArchitecture);
    }

    Error = Criteria->User[0] ? SidToText((PSID)Criteria->User, Sid) : AppxIndexCurrentUser(Sid);
    if (Error == ERROR_SUCCESS)
        Error = AppxIndexListUser(Sid, &Names);
    if (Error != ERROR_SUCCESS)
        return Error;
    for (Index = 0; Index < Names->Count; Index++)
    {
        Size = sizeof(Buffer);
        if (!AppxNameFamily(Names->Names[Index], Family) ||
            CompareStringOrdinal(Family, -1, Criteria->Family, -1, TRUE) != CSTR_EQUAL ||
            PackageIdFromFullName(Names->Names[Index], 0, &Size, Buffer.Space) != ERROR_SUCCESS ||
            !(ArchitectureFlag(Buffer.Id.processorArchitecture) & Architectures) ||
            Buffer.Id.version.Version < Criteria->MinVersion ||
            (Best && Buffer.Id.version.Version <= BestVersion))
        {
            continue;
        }
        Best = Names->Names[Index];
        BestVersion = Buffer.Id.version.Version;
    }
    if (Best)
    {
        *FullName = CopyToHeap(Best);
        if (!*FullName)
            Error = ERROR_NOT_ENOUGH_MEMORY;
    }
    AppxIndexFree(Names);
    return Error;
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
    WCHAR Sid[APPX_INDEX_NAME_SIZE];
    BOOL SystemScope = (Options & CreatePackageDependencyOptions_ScopeIsSystem) != 0;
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
        Error = ResolveCriteria(&Dependency->Criteria, &FullName);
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

HRESULT
WINAPI
DeletePackageDependency(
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
GetResolvedPackageFullNameForPackageDependency(
    _In_ PCWSTR PackageDependencyId,
    _Outptr_result_maybenull_ PWSTR *PackageFullName)
{
    PDEPENDENCY Dependency;
    LONG Error;

    if (!PackageFullName)
        return E_INVALIDARG;
    *PackageFullName = NULL;
    if (!PackageDependencyId)
        return E_INVALIDARG;
    Error = LookupDependency(PackageDependencyId, &Dependency);
    if (Error != ERROR_SUCCESS)
        return HRESULT_FROM_WIN32(Error);
    Error = ResolveCriteria(&Dependency->Criteria, PackageFullName);
    FreeDependency(Dependency);
    return HRESULT_FROM_WIN32(Error);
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
PWSTR
ReadPathVariable(
    _In_ DWORD Extra)
{
    DWORD Size = GetEnvironmentVariableW(L"PATH", NULL, 0), Read;
    PWSTR Text;

    for (;;)
    {
        Text = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, ((SIZE_T)Size + Extra + 1) * sizeof(WCHAR));
        if (!Text)
            return NULL;
        Read = GetEnvironmentVariableW(L"PATH", Text + Extra, Size);
        if (Read <= Size)
            return Text;
        HeapFree(GetProcessHeap(), 0, Text);
        Size = Read;
    }
}

/* The loader searches PATH for every program, so the folders of the graph stand at its start, in graph order */
static
VOID
PrependToPath(
    _In_ PCWSTR Folder)
{
    DWORD Length = lstrlenW(Folder);
    PWSTR Text = ReadPathVariable(Length + 1);

    if (!Text)
        return;
    CopyMemory(Text, Folder, Length * sizeof(WCHAR));
    Text[Length] = L';';
    SetEnvironmentVariableW(L"PATH", Text);
    HeapFree(GetProcessHeap(), 0, Text);
}

static
VOID
RemoveFromPath(
    _In_ PCWSTR Folder)
{
    INT Length = lstrlenW(Folder), Part;
    PWSTR Text = ReadPathVariable(0), Position, End;

    if (!Text)
        return;
    for (Position = Text; *Position; Position = End)
    {
        End = wcschr(Position, L';');
        Part = End ? (INT)(End - Position) : lstrlenW(Position);
        End = Position + Part + (End ? 1 : 0);
        if (Part == Length && CompareStringOrdinal(Position, Part, Folder, Length, TRUE) == CSTR_EQUAL)
        {
            MoveMemory(Position, End, (lstrlenW(End) + 1) * sizeof(WCHAR));
            SetEnvironmentVariableW(L"PATH", Text);
            break;
        }
    }
    HeapFree(GetProcessHeap(), 0, Text);
}

/* Puts the entries from First up to End, which is not included, before the rest of PATH */
static
VOID
PrependGraphRange(
    _In_opt_ PGRAPH_ENTRY First,
    _In_opt_ PGRAPH_ENTRY End)
{
    PGRAPH_ENTRY Current;

    /* From the last entry to the first one; a graph has a handful of entries */
    while (End != First)
    {
        for (Current = First; Current->Next != End; Current = Current->Next)
            ;
        PrependToPath(Current->Path);
        End = Current;
    }
}

static
VOID
FreeGraphEntry(
    _In_ PGRAPH_ENTRY Entry)
{
    if (Entry->DirectoryCookie)
        LdrRemoveDllDirectory(Entry->DirectoryCookie);
    if (Entry->UseEvent)
        CloseHandle(Entry->UseEvent);
    AppxIndexFree(Entry->Path);
    HeapFree(GetProcessHeap(), 0, Entry);
}

static
LONG
CreateGraphEntry(
    _In_ PCWSTR Id,
    _In_ PCWSTR FullName,
    _In_ INT32 Rank,
    _Outptr_ PGRAPH_ENTRY *Result)
{
    WCHAR EventName[ARRAYSIZE(DEPENDENCY_EVENT_FORMAT) + DEPENDENCY_ID_SIZE + 10];
    UNICODE_STRING Folder;
    PGRAPH_ENTRY Entry;
    NTSTATUS Status;
    LONG Error;

    *Result = NULL;
    Entry = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Entry));
    if (!Entry)
        return ERROR_NOT_ENOUGH_MEMORY;
    Entry->Rank = Rank;
    StringCchCopyW(Entry->Id, ARRAYSIZE(Entry->Id), Id);
    Error = AppxIndexReadStagedPath(FullName, &Entry->Path);
    if (Error == ERROR_SUCCESS)
    {
        RtlInitUnicodeString(&Folder, Entry->Path);
        Status = LdrAddDllDirectory(&Folder, &Entry->DirectoryCookie);
        if (!NT_SUCCESS(Status))
        {
            Entry->DirectoryCookie = NULL;
            Error = RtlNtStatusToDosError(Status);
        }
    }
    if (Error != ERROR_SUCCESS)
    {
        FreeGraphEntry(Entry);
        return Error;
    }

    /* Other processes see by this event that the dependency is in use; the system removes it with the process */
    StringCchPrintfW(EventName, ARRAYSIZE(EventName), DEPENDENCY_EVENT_FORMAT, Id, GetCurrentProcessId());
    Entry->UseEvent = CreateEventW(NULL, TRUE, FALSE, EventName);
    *Result = Entry;
    return ERROR_SUCCESS;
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
    PGRAPH_ENTRY Entry, Current, *Link;
    PDEPENDENCY Dependency;
    PWSTR FullName;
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
    Error = ResolveCriteria(&Dependency->Criteria, &FullName);
    FreeDependency(Dependency);
    if (Error != ERROR_SUCCESS)
        return HRESULT_FROM_WIN32(Error);
    if (!FullName)
        return STATEREPOSITORY_E_DEPENDENCY_NOT_RESOLVED;
    Error = CreateGraphEntry(PackageDependencyId, FullName, Rank, &Entry);
    if (Error != ERROR_SUCCESS)
    {
        AppxIndexFree(FullName);
        return HRESULT_FROM_WIN32(Error);
    }

    AcquireSRWLockExclusive(&DependencyLock);
    for (Link = &PackageGraph; *Link; Link = &(*Link)->Next)
    {
        if ((*Link)->Rank > Rank ||
            ((*Link)->Rank == Rank && (Options & AddPackageDependencyOptions2_PrependIfRankCollision)))
        {
            break;
        }
    }
    for (Current = PackageGraph; Current != *Link; Current = Current->Next)
        RemoveFromPath(Current->Path);
    Entry->Next = *Link;
    *Link = Entry;
    PrependGraphRange(PackageGraph, Entry->Next);
    GraphRevision++;
    ReleaseSRWLockExclusive(&DependencyLock);

    *PackageDependencyContext = (PACKAGEDEPENDENCY_CONTEXT)Entry;
    if (PackageFullName)
        *PackageFullName = FullName;
    else
        AppxIndexFree(FullName);
    return S_OK;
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

HRESULT
WINAPI
RemovePackageDependency(
    _In_ PACKAGEDEPENDENCY_CONTEXT PackageDependencyContext)
{
    PGRAPH_ENTRY *Link, Entry;

    if (!PackageDependencyContext)
        return E_INVALIDARG;
    AcquireSRWLockExclusive(&DependencyLock);
    for (Link = &PackageGraph; *Link && *Link != (PGRAPH_ENTRY)PackageDependencyContext; Link = &(*Link)->Next)
        ;
    Entry = *Link;
    if (Entry)
    {
        *Link = Entry->Next;
        RemoveFromPath(Entry->Path);
        GraphRevision++;
    }
    ReleaseSRWLockExclusive(&DependencyLock);
    if (!Entry)
        return E_INVALIDARG;
    FreeGraphEntry(Entry);
    return S_OK;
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

HRESULT
WINAPI
FindPackageDependency(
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

static
LONG
QueryProcesses(
    _Outptr_ PSYSTEM_PROCESS_INFORMATION *Processes)
{
    ULONG Size = 0x10000;
    PVOID Buffer;
    NTSTATUS Status;

    for (;;)
    {
        Buffer = HeapAlloc(GetProcessHeap(), 0, Size);
        if (!Buffer)
            return ERROR_NOT_ENOUGH_MEMORY;
        Status = NtQuerySystemInformation(SystemProcessInformation, Buffer, Size, NULL);
        if (NT_SUCCESS(Status))
        {
            *Processes = Buffer;
            return ERROR_SUCCESS;
        }
        HeapFree(GetProcessHeap(), 0, Buffer);
        if (Status != STATUS_INFO_LENGTH_MISMATCH || Size > MAXLONG / 2)
            return RtlNtStatusToDosError(Status);
        Size *= 2;
    }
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
