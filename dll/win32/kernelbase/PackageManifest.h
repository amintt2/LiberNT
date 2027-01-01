/*
 * PROJECT:     LiberNT KernelBase
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     What the package queries need from the manifest of a package
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define APPLICATION_ID_SIZE 65

typedef struct _MANIFEST_DEPENDENCY
{
    ULONGLONG MinVersion;
    /* PACKAGE_PROPERTY_HOSTRUNTIME for the package that runs this one, otherwise zero */
    UINT32 Property;
    WCHAR Family[APPX_FAMILY_NAME_SIZE];
} MANIFEST_DEPENDENCY, *PMANIFEST_DEPENDENCY;

/* A Windows Runtime class and the library of the package that implements it, relative to the folder of the package */
typedef struct _MANIFEST_CLASS
{
    PWSTR Name;
    PWSTR Library;
} MANIFEST_CLASS, *PMANIFEST_CLASS;

typedef struct _PACKAGE_MANIFEST
{
    UINT32 Properties;
    ULONG ApplicationCount;
    ULONG DependencyCount;
    ULONG ClassCount;
    WCHAR (*Applications)[APPLICATION_ID_SIZE];
    PMANIFEST_DEPENDENCY Dependencies;
    PMANIFEST_CLASS Classes;
    /* The package that an optional package extends; the family is empty when the manifest names no publisher */
    WCHAR MainName[APPX_FAMILY_NAME_SIZE];
    WCHAR MainFamily[APPX_FAMILY_NAME_SIZE];
} PACKAGE_MANIFEST, *PPACKAGE_MANIFEST;

LONG ReadPackageManifest(_In_ PCWSTR Folder, _Outptr_ PPACKAGE_MANIFEST *Manifest);
VOID FreePackageManifest(_In_opt_ PPACKAGE_MANIFEST Manifest);
BOOL IsFrameworkManifest(_In_ const PACKAGE_MANIFEST *Manifest);
LONG CheckDependencyTarget(_In_ PCWSTR FullName, _In_ BOOL HostRuntime, _Out_ PBOOL Suitable);
