/*
 * PROJECT:     LiberNT KernelBase
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A package of a package graph and the form in which callers get it
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <windows.h>
#include <appmodel.h>
#include <appxindex.h>
#include <strsafe.h>
#include "PackageNode.h"

VOID
FreePackageNode(
    _In_opt_ PPACKAGE_NODE Node)
{
    if (!Node)
        return;
    AppxIndexFree(Node->Path);
    AppxIndexFree(Node->Publisher);
    HeapFree(GetProcessHeap(), 0, Node);
}

/* The properties stay zero; they are in the manifest, which not every caller needs */
LONG
CreatePackageNode(
    _In_ PCWSTR FullName,
    _Outptr_ PPACKAGE_NODE *Node)
{
    PPACKAGE_NODE Result;
    LONG Error;

    *Node = NULL;
    Result = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Result));
    if (!Result)
        return ERROR_NOT_ENOUGH_MEMORY;
    if (FAILED(StringCchCopyW(Result->FullName, ARRAYSIZE(Result->FullName), FullName)) ||
        !AppxNameFamily(FullName, Result->FamilyName))
    {
        FreePackageNode(Result);
        return ERROR_INVALID_PARAMETER;
    }

    Error = AppxIndexReadStagedPath(FullName, &Result->Path);
    if (Error == ERROR_SUCCESS)
    {
        Error = AppxIndexReadString(FullName, APPX_VALUE_PUBLISHER, &Result->Publisher);
        /* Only the caller that asks for full information needs the publisher */
        if (Error == ERROR_FILE_NOT_FOUND)
            Error = ERROR_SUCCESS;
    }
    if (Error != ERROR_SUCCESS)
    {
        FreePackageNode(Result);
        return Error;
    }
    *Node = Result;
    return ERROR_SUCCESS;
}

LONG
ParsePackageId(
    _In_ PCWSTR FullName,
    _Out_ PPACKAGE_ID_BUFFER Buffer)
{
    UINT32 Size = sizeof(*Buffer);

    return PackageIdFromFullName(FullName, 0, &Size, Buffer->Space);
}

static
SIZE_T
TextSize(
    _In_opt_ PCWSTR Text)
{
    return Text ? ((SIZE_T)lstrlenW(Text) + 1) * sizeof(WCHAR) : 0;
}

static
PWSTR
AppendString(
    _Inout_ PBYTE *Position,
    _In_opt_ PCWSTR Text)
{
    SIZE_T Size = TextSize(Text);
    PWSTR Start = (PWSTR)*Position;

    if (!Text)
        return NULL;
    CopyMemory(Start, Text, Size);
    *Position += Size;
    return Start;
}

/* Gives the array of PACKAGE_INFO structures that the package queries return, followed by their strings */
LONG
WritePackageNodes(
    _In_reads_(NodeCount) const PPACKAGE_NODE *Nodes,
    _In_ UINT32 NodeCount,
    _In_ UINT32 Flags,
    _Inout_ UINT32 *BufferLength,
    _Out_writes_bytes_opt_(*BufferLength) BYTE *Buffer,
    _Out_opt_ UINT32 *Count)
{
    PACKAGE_INFO *Info = (PACKAGE_INFO *)Buffer;
    BOOL Full = (Flags & PACKAGE_INFORMATION_FULL) != 0;
    PBYTE Position = Buffer + NodeCount * sizeof(*Info);
    SIZE_T Required = NodeCount * sizeof(*Info);
    PACKAGE_ID_BUFFER Id;
    UINT32 Index, Available;
    LONG Error;

    for (Index = 0; Index < NodeCount; Index++)
    {
        Error = ParsePackageId(Nodes[Index]->FullName, &Id);
        if (Error != ERROR_SUCCESS)
            return Error;
        Required += TextSize(Nodes[Index]->Path) + TextSize(Nodes[Index]->FullName) +
                    TextSize(Nodes[Index]->FamilyName) + TextSize(Id.Id.name) + TextSize(Id.Id.resourceId) +
                    TextSize(Id.Id.publisherId) + (Full ? TextSize(Nodes[Index]->Publisher) : 0);
        if (Required > MAXLONG)
            return ERROR_ARITHMETIC_OVERFLOW;
    }

    Available = *BufferLength;
    *BufferLength = (UINT32)Required;
    if (Count)
        *Count = NodeCount;
    if (Available < Required)
        return ERROR_INSUFFICIENT_BUFFER;

    for (Index = 0; Index < NodeCount; Index++, Info++)
    {
        Error = ParsePackageId(Nodes[Index]->FullName, &Id);
        if (Error != ERROR_SUCCESS)
            return Error;
        Info->reserved = 0;
        Info->flags = Nodes[Index]->Properties;
        Info->path = AppendString(&Position, Nodes[Index]->Path);
        Info->packageFullName = AppendString(&Position, Nodes[Index]->FullName);
        Info->packageFamilyName = AppendString(&Position, Nodes[Index]->FamilyName);
        Info->packageId = Id.Id;
        Info->packageId.name = AppendString(&Position, Id.Id.name);
        Info->packageId.resourceId = AppendString(&Position, Id.Id.resourceId);
        Info->packageId.publisherId = AppendString(&Position, Id.Id.publisherId);
        Info->packageId.publisher = AppendString(&Position, Full ? Nodes[Index]->Publisher : NULL);
    }
    return ERROR_SUCCESS;
}
