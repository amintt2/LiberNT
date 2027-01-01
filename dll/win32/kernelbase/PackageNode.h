/*
 * PROJECT:     LiberNT KernelBase
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A package of a package graph and the form in which callers get it
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define PACKAGE_ID_BUFFER_SIZE 1024

/* Large enough for the identifier of any full name together with its strings */
typedef union _PACKAGE_ID_BUFFER
{
    PACKAGE_ID Id;
    BYTE Space[PACKAGE_ID_BUFFER_SIZE];
} PACKAGE_ID_BUFFER, *PPACKAGE_ID_BUFFER;

typedef struct _PACKAGE_NODE
{
    UINT32 Properties;
    PWSTR Path;
    PWSTR Publisher;
    WCHAR FullName[APPX_FULL_NAME_SIZE];
    WCHAR FamilyName[APPX_FAMILY_NAME_SIZE];
} PACKAGE_NODE, *PPACKAGE_NODE;

LONG CreatePackageNode(_In_ PCWSTR FullName, _Outptr_ PPACKAGE_NODE *Node);
VOID FreePackageNode(_In_opt_ PPACKAGE_NODE Node);
LONG ParsePackageId(_In_ PCWSTR FullName, _Out_ PPACKAGE_ID_BUFFER Buffer);
LONG WritePackageNodes(_In_reads_(NodeCount) const PPACKAGE_NODE *Nodes, _In_ UINT32 NodeCount, _In_ UINT32 Flags,
                       _Inout_ UINT32 *BufferLength, _Out_writes_bytes_opt_(*BufferLength) BYTE *Buffer,
                       _Out_opt_ UINT32 *Count);
