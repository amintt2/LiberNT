/*
 * PROJECT:     LiberNT KernelBase
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     References to installed packages and the information behind them
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <windows.h>
#include <winternl.h>
#include <appmodel.h>
#include <appxindex.h>
#include <strsafe.h>
#include "PackageManifest.h"
#include "PackageNames.h"
#include "PackageNode.h"

#define REFERENCE_MAGIC 0x52676B50

typedef struct _PACKAGE_REFERENCE
{
    ULONG Magic;
    PPACKAGE_NODE Node;
    /* The user whose packages the graph of this one is made of */
    WCHAR Sid[APPX_INDEX_NAME_SIZE];
} PACKAGE_REFERENCE, *PPACKAGE_REFERENCE;

typedef struct _NODE_LIST
{
    UINT32 Count;
    UINT32 Capacity;
    PPACKAGE_NODE *Nodes;
} NODE_LIST, *PNODE_LIST;

static
VOID
FreeReference(
    _In_ PPACKAGE_REFERENCE Reference)
{
    FreePackageNode(Reference->Node);
    Reference->Magic = 0;
    HeapFree(GetProcessHeap(), 0, Reference);
}

static
PPACKAGE_REFERENCE
ReferenceFromHandle(
    _In_opt_ PACKAGE_INFO_REFERENCE Handle)
{
    PPACKAGE_REFERENCE Reference = (PPACKAGE_REFERENCE)Handle;

    return Reference && Reference->Magic == REFERENCE_MAGIC ? Reference : NULL;
}

static
LONG
OpenReference(
    _In_ PCWSTR Sid,
    _In_ PCWSTR FullName,
    _Out_ PACKAGE_INFO_REFERENCE *Handle)
{
    PPACKAGE_REFERENCE Reference;
    LONG Error;

    if (!AppxIndexHasUser(Sid, FullName))
        return ERROR_NOT_FOUND;

    Reference = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Reference));
    if (!Reference)
        return ERROR_NOT_ENOUGH_MEMORY;
    StringCchCopyW(Reference->Sid, ARRAYSIZE(Reference->Sid), Sid);
    Error = CreatePackageNode(FullName, &Reference->Node);
    if (Error != ERROR_SUCCESS)
    {
        FreeReference(Reference);
        return Error;
    }
    Reference->Magic = REFERENCE_MAGIC;
    *Handle = (PACKAGE_INFO_REFERENCE)Reference;
    return ERROR_SUCCESS;
}

LONG
WINAPI
OpenPackageInfoByFullNameForUser(
    _In_opt_ PSID UserSid,
    _In_ PCWSTR PackageFullName,
    _Reserved_ const UINT32 Reserved,
    _Out_ PACKAGE_INFO_REFERENCE *PackageInfoReference)
{
    WCHAR Sid[APPX_INDEX_NAME_SIZE];
    UNICODE_STRING Text;
    NTSTATUS Status;
    LONG Error;

    UNREFERENCED_PARAMETER(Reserved);

    if (!PackageFullName || !PackageInfoReference || !IsValidPackageFullName(PackageFullName))
        return ERROR_INVALID_PARAMETER;

    if (!UserSid)
    {
        Error = AppxIndexCurrentUser(Sid);
        if (Error != ERROR_SUCCESS)
            return Error;
    }
    else
    {
        if (!IsValidSid(UserSid))
            return ERROR_INVALID_PARAMETER;
        Text.Buffer = Sid;
        Text.Length = 0;
        Text.MaximumLength = sizeof(Sid);
        Status = RtlConvertSidToUnicodeString(&Text, UserSid, FALSE);
        if (!NT_SUCCESS(Status))
            return RtlNtStatusToDosError(Status);
    }
    return OpenReference(Sid, PackageFullName, PackageInfoReference);
}

LONG
WINAPI
OpenPackageInfoByFullName(
    _In_ PCWSTR PackageFullName,
    _Reserved_ const UINT32 Reserved,
    _Out_ PACKAGE_INFO_REFERENCE *PackageInfoReference)
{
    return OpenPackageInfoByFullNameForUser(NULL, PackageFullName, Reserved, PackageInfoReference);
}

LONG
WINAPI
ClosePackageInfo(
    _In_ PACKAGE_INFO_REFERENCE PackageInfoReference)
{
    PPACKAGE_REFERENCE Reference = ReferenceFromHandle(PackageInfoReference);

    if (!Reference)
        return ERROR_INVALID_PARAMETER;
    FreeReference(Reference);
    return ERROR_SUCCESS;
}

static
VOID
FreeNodes(
    _In_ PNODE_LIST List)
{
    UINT32 Index;

    for (Index = 0; Index < List->Count; Index++)
        FreePackageNode(List->Nodes[Index]);
    AppxIndexFree(List->Nodes);
}

/* Adds a package with the properties of its manifest and with those that its place in the graph gives it */
static
LONG
AddPackage(
    _Inout_ PNODE_LIST List,
    _In_ PCWSTR FullName,
    _In_ UINT32 Properties)
{
    PPACKAGE_MANIFEST Manifest;
    PPACKAGE_NODE Node, *Nodes;
    UINT32 Capacity;
    LONG Error;

    if (List->Count == List->Capacity)
    {
        Capacity = List->Capacity ? List->Capacity * 2 : 8;
        Nodes = List->Nodes ? HeapReAlloc(GetProcessHeap(), 0, List->Nodes, Capacity * sizeof(*Nodes))
                            : HeapAlloc(GetProcessHeap(), 0, Capacity * sizeof(*Nodes));
        if (!Nodes)
            return ERROR_NOT_ENOUGH_MEMORY;
        List->Nodes = Nodes;
        List->Capacity = Capacity;
    }

    Error = CreatePackageNode(FullName, &Node);
    if (Error != ERROR_SUCCESS)
        return Error;
    Error = ReadPackageManifest(Node->Path, &Manifest);
    if (Error != ERROR_SUCCESS)
    {
        FreePackageNode(Node);
        return Error;
    }
    Node->Properties = Manifest->Properties | Properties;
    FreePackageManifest(Manifest);
    List->Nodes[List->Count++] = Node;
    return ERROR_SUCCESS;
}

static
BOOL
SameText(
    _In_ PCWSTR First,
    _In_ PCWSTR Second)
{
    return CompareStringOrdinal(First, -1, Second, -1, TRUE) == CSTR_EQUAL;
}

/* Gives the newest package that satisfies the dependency and runs in a process of this architecture, or NULL */
static
LONG
FindDependency(
    _In_ const APPX_NAME_LIST *Names,
    _In_ const MANIFEST_DEPENDENCY *Dependency,
    _In_ UINT32 Architecture,
    _Outptr_result_maybenull_ PCWSTR *FullName)
{
    WCHAR Family[APPX_FAMILY_NAME_SIZE];
    ULONGLONG BestVersion = 0;
    PACKAGE_ID_BUFFER Id;
    PCWSTR Best = NULL;
    BOOL Suitable;
    ULONG Index;
    LONG Error;

    *FullName = NULL;
    for (Index = 0; Index < Names->Count; Index++)
    {
        if (!AppxNameFamily(Names->Names[Index], Family) || !SameText(Family, Dependency->Family) ||
            ParsePackageId(Names->Names[Index], &Id) != ERROR_SUCCESS ||
            (Id.Id.processorArchitecture != Architecture &&
             Id.Id.processorArchitecture != PROCESSOR_ARCHITECTURE_NEUTRAL) ||
            Id.Id.version.Version < Dependency->MinVersion || (Best && Id.Id.version.Version <= BestVersion))
        {
            continue;
        }
        Error = CheckDependencyTarget(Names->Names[Index], Dependency->Property == PACKAGE_PROPERTY_HOSTRUNTIME,
                                      &Suitable);
        if (Error != ERROR_SUCCESS)
            return Error;
        if (!Suitable)
            continue;
        Best = Names->Names[Index];
        BestVersion = Id.Id.version.Version;
    }
    *FullName = Best;
    return ERROR_SUCCESS;
}

static
BOOL
ExtendsPackage(
    _In_ const PACKAGE_MANIFEST *Manifest,
    _In_ PCWSTR Family,
    _In_ PCWSTR MainFamily)
{
    WCHAR Expected[APPX_FAMILY_NAME_SIZE];
    PCWSTR Publisher;

    if (!(Manifest->Properties & PACKAGE_PROPERTY_OPTIONAL))
        return FALSE;
    if (Manifest->MainFamily[0])
        return SameText(Manifest->MainFamily, MainFamily);
    /* Without a publisher the main package has the one of the optional package */
    Publisher = wcsrchr(Family, L'_');
    return Publisher &&
           SUCCEEDED(StringCchPrintfW(Expected, ARRAYSIZE(Expected), L"%s%s", Manifest->MainName, Publisher)) &&
           SameText(Expected, MainFamily);
}

/* Adds the packages of the user that say themselves that they belong to this one */
static
LONG
AddAttachedPackages(
    _In_ const PACKAGE_REFERENCE *Reference,
    _In_ const APPX_NAME_LIST *Names,
    _In_ UINT32 Flags,
    _Inout_ PNODE_LIST List)
{
    WCHAR Family[APPX_FAMILY_NAME_SIZE];
    PPACKAGE_MANIFEST Manifest;
    LONG Error = ERROR_SUCCESS;
    BOOL Same, Member;
    PWSTR Path;
    ULONG Index;

    for (Index = 0; Index < Names->Count && Error == ERROR_SUCCESS; Index++)
    {
        if (!AppxNameFamily(Names->Names[Index], Family) || SameText(Names->Names[Index], Reference->Node->FullName))
            continue;
        Same = SameText(Family, Reference->Node->FamilyName);
        if (!(Flags & (Same ? PACKAGE_FILTER_RESOURCE : PACKAGE_FILTER_OPTIONAL)))
            continue;
        /* A damaged package elsewhere on the computer says nothing about this one */
        if (AppxIndexReadStagedPath(Names->Names[Index], &Path) != ERROR_SUCCESS)
            continue;
        if (ReadPackageManifest(Path, &Manifest) == ERROR_SUCCESS)
        {
            Member = Same ? (Manifest->Properties & PACKAGE_PROPERTY_RESOURCE) != 0
                          : ExtendsPackage(Manifest, Family, Reference->Node->FamilyName);
            FreePackageManifest(Manifest);
            if (Member)
                Error = AddPackage(List, Names->Names[Index], 0);
        }
        AppxIndexFree(Path);
    }
    return Error;
}

static
LONG
CollectGraph(
    _In_ const PACKAGE_REFERENCE *Reference,
    _In_ UINT32 Flags,
    _Inout_ PNODE_LIST List)
{
    PPACKAGE_MANIFEST Manifest;
    PAPPX_NAME_LIST Names;
    PACKAGE_ID_BUFFER Id;
    SYSTEM_INFO System;
    UINT32 Architecture, Property;
    PCWSTR FullName;
    ULONG Index;
    LONG Error = ERROR_SUCCESS;

    if (Flags & PACKAGE_FILTER_HEAD)
        Error = AddPackage(List, Reference->Node->FullName, 0);
    if (Error != ERROR_SUCCESS || !(Flags & (PACKAGE_FILTER_DIRECT | PACKAGE_FILTER_HOSTRUNTIME |
                                             PACKAGE_FILTER_RESOURCE | PACKAGE_FILTER_OPTIONAL)))
    {
        return Error;
    }

    Error = ParsePackageId(Reference->Node->FullName, &Id);
    if (Error == ERROR_SUCCESS)
        Error = ReadPackageManifest(Reference->Node->Path, &Manifest);
    if (Error != ERROR_SUCCESS)
        return Error;
    Error = AppxIndexListUser(Reference->Sid, &Names);
    if (Error != ERROR_SUCCESS)
    {
        FreePackageManifest(Manifest);
        return Error;
    }

    Architecture = Id.Id.processorArchitecture;
    if (Architecture == PROCESSOR_ARCHITECTURE_NEUTRAL)
    {
        GetNativeSystemInfo(&System);
        Architecture = System.wProcessorArchitecture;
    }
    for (Index = 0; Index < Manifest->DependencyCount && Error == ERROR_SUCCESS; Index++)
    {
        Property = Manifest->Dependencies[Index].Property;
        if (!(Flags & (Property ? PACKAGE_FILTER_HOSTRUNTIME : PACKAGE_FILTER_DIRECT)))
            continue;
        Error = FindDependency(Names, &Manifest->Dependencies[Index], Architecture, &FullName);
        if (Error == ERROR_SUCCESS && FullName)
            Error = AddPackage(List, FullName, Property);
    }
    if (Error == ERROR_SUCCESS && (Flags & (PACKAGE_FILTER_RESOURCE | PACKAGE_FILTER_OPTIONAL)))
        Error = AddAttachedPackages(Reference, Names, Flags, List);
    AppxIndexFree(Names);
    FreePackageManifest(Manifest);
    return Error;
}

LONG
WINAPI
GetPackageInfo2(
    _In_ PACKAGE_INFO_REFERENCE PackageInfoReference,
    _In_ const UINT32 Flags,
    _In_ PackagePathType PathType,
    _Inout_ UINT32 *BufferLength,
    _Out_writes_bytes_opt_(*BufferLength) BYTE *Buffer,
    _Out_opt_ UINT32 *Count)
{
    static const UINT32 Members = PACKAGE_FILTER_HEAD | PACKAGE_FILTER_DIRECT | PACKAGE_FILTER_RESOURCE |
                                  PACKAGE_FILTER_BUNDLE | PACKAGE_FILTER_OPTIONAL | PACKAGE_FILTER_IS_IN_RELATED_SET |
                                  PACKAGE_FILTER_HOSTRUNTIME;
    PPACKAGE_REFERENCE Reference = ReferenceFromHandle(PackageInfoReference);
    UINT32 Wanted = Flags & Members;
    NODE_LIST List = { 0 };
    LONG Error;

    if (!Reference || !BufferLength || (!Buffer && *BufferLength))
        return ERROR_INVALID_PARAMETER;
    Error = CheckPackagePathType(PathType);
    if (Error != ERROR_SUCCESS)
        return Error;

    /* Only a process has dynamic members. Bundles and related sets are not in the package index, so they stay empty */
    if (!Wanted && ((Flags & PACKAGE_FILTER_STATIC) || !(Flags & PACKAGE_FILTER_DYNAMIC)))
        Wanted = PACKAGE_FILTER_HEAD | PACKAGE_FILTER_DIRECT;
    Error = CollectGraph(Reference, Wanted, &List);
    if (Error == ERROR_SUCCESS)
        Error = WritePackageNodes(List.Nodes, List.Count, Flags, BufferLength, Buffer, Count);
    FreeNodes(&List);
    return Error;
}

LONG
WINAPI
GetPackageInfo(
    _In_ PACKAGE_INFO_REFERENCE PackageInfoReference,
    _In_ const UINT32 Flags,
    _Inout_ UINT32 *BufferLength,
    _Out_writes_bytes_opt_(*BufferLength) BYTE *Buffer,
    _Out_opt_ UINT32 *Count)
{
    return GetPackageInfo2(PackageInfoReference, Flags, PackagePathType_Install, BufferLength, Buffer, Count);
}

LONG
WINAPI
GetPackageApplicationIds(
    _In_ PACKAGE_INFO_REFERENCE PackageInfoReference,
    _Inout_ UINT32 *BufferLength,
    _Out_writes_bytes_opt_(*BufferLength) BYTE *Buffer,
    _Out_opt_ UINT32 *Count)
{
    PPACKAGE_REFERENCE Reference = ReferenceFromHandle(PackageInfoReference);
    PPACKAGE_MANIFEST Manifest;
    PWSTR Position, *Pointers;
    UINT32 Required, Available, Length, FamilyLength;
    ULONG Index;
    LONG Error;

    if (!Reference || !BufferLength || (!Buffer && *BufferLength))
        return ERROR_INVALID_PARAMETER;
    Error = ReadPackageManifest(Reference->Node->Path, &Manifest);
    if (Error != ERROR_SUCCESS)
        return Error;

    FamilyLength = lstrlenW(Reference->Node->FamilyName);
    Required = Manifest->ApplicationCount * sizeof(PWSTR);
    for (Index = 0; Index < Manifest->ApplicationCount; Index++)
        Required += (FamilyLength + 1 + lstrlenW(Manifest->Applications[Index]) + 1) * sizeof(WCHAR);

    Available = *BufferLength;
    *BufferLength = Required;
    if (Count)
        *Count = Manifest->ApplicationCount;
    if (Available < Required)
    {
        Error = ERROR_INSUFFICIENT_BUFFER;
    }
    else
    {
        Pointers = (PWSTR *)Buffer;
        Position = (PWSTR)(Buffer + Manifest->ApplicationCount * sizeof(PWSTR));
        for (Index = 0; Index < Manifest->ApplicationCount; Index++)
        {
            Length = lstrlenW(Manifest->Applications[Index]) + 1;
            Pointers[Index] = Position;
            CopyMemory(Position, Reference->Node->FamilyName, FamilyLength * sizeof(WCHAR));
            Position[FamilyLength] = L'!';
            CopyMemory(Position + FamilyLength + 1, Manifest->Applications[Index], Length * sizeof(WCHAR));
            Position += FamilyLength + 1 + Length;
        }
    }
    FreePackageManifest(Manifest);
    return Error;
}
