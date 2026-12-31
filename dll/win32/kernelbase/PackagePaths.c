/*
 * PROJECT:     LiberNT KernelBase
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Package locations by type and other queries about one package
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <windows.h>
#include <appmodel.h>
#include "PackageNames.h"

/* Packages have their install location only: the index knows neither mutable nor external ones */
LONG
CheckPackagePathType(
    _In_ PackagePathType PathType)
{
    switch (PathType)
    {
        case PackagePathType_Install:
        case PackagePathType_Effective:
            return ERROR_SUCCESS;
        case PackagePathType_Mutable:
            return APPMODEL_ERROR_NO_MUTABLE_DIRECTORY;
        case PackagePathType_MachineExternal:
        case PackagePathType_UserExternal:
        case PackagePathType_EffectiveExternal:
            return ERROR_NOT_FOUND;
        default:
            return ERROR_INVALID_PARAMETER;
    }
}

typedef LONG (WINAPI *PFN_PATH_BY_NAME)(PCWSTR, UINT32 *, PWSTR);

/* An unknown package is reported before a location that the package does not have */
static
LONG
PathByType(
    _In_ PFN_PATH_BY_NAME Query,
    _In_ PCWSTR FullName,
    _In_ PackagePathType PathType,
    _Inout_ UINT32 *PathLength,
    _Out_writes_opt_(*PathLength) PWSTR Path)
{
    LONG TypeError = CheckPackagePathType(PathType), Error;
    UINT32 Length = 0;

    if (TypeError == ERROR_SUCCESS)
        return Query(FullName, PathLength, Path);
    if (TypeError == ERROR_INVALID_PARAMETER || !PathLength || (!Path && *PathLength))
        return ERROR_INVALID_PARAMETER;
    Error = Query(FullName, &Length, NULL);
    return Error == ERROR_INSUFFICIENT_BUFFER ? TypeError : Error;
}

LONG
WINAPI
GetPackagePathByFullName2(
    _In_ PCWSTR PackageFullName,
    _In_ PackagePathType PathType,
    _Inout_ UINT32 *PathLength,
    _Out_writes_opt_(*PathLength) PWSTR Path)
{
    return PathByType(GetPackagePathByFullName, PackageFullName, PathType, PathLength, Path);
}

LONG
WINAPI
GetStagedPackagePathByFullName2(
    _In_ PCWSTR PackageFullName,
    _In_ PackagePathType PathType,
    _Inout_ UINT32 *PathLength,
    _Out_writes_opt_(*PathLength) PWSTR Path)
{
    return PathByType(GetStagedPackagePathByFullName, PackageFullName, PathType, PathLength, Path);
}

LONG
WINAPI
GetPackagePath(
    _In_ const PACKAGE_ID *PackageId,
    _Reserved_ const UINT32 Reserved,
    _Inout_ UINT32 *PathLength,
    _Out_writes_opt_(*PathLength) PWSTR Path)
{
    WCHAR FullName[PACKAGE_FULL_NAME_MAX_LENGTH + 1];
    UINT32 Length = ARRAYSIZE(FullName);
    LONG Error;

    if (Reserved || !PathLength || (!Path && *PathLength))
        return ERROR_INVALID_PARAMETER;
    Error = PackageFullNameFromId(PackageId, &Length, FullName);
    if (Error != ERROR_SUCCESS)
        return Error;
    return GetPackagePathByFullName(FullName, PathLength, Path);
}

LONG
WINAPI
GetCurrentPackagePath2(
    _In_ PackagePathType PathType,
    _Inout_ UINT32 *PathLength,
    _Out_writes_opt_(*PathLength) PWSTR Path)
{
    LONG TypeError = CheckPackagePathType(PathType), Error;
    UINT32 Length = 0;

    if (TypeError == ERROR_SUCCESS)
        return GetCurrentPackagePath(PathLength, Path);
    if (TypeError == ERROR_INVALID_PARAMETER || !PathLength || (!Path && *PathLength))
        return ERROR_INVALID_PARAMETER;
    Error = GetCurrentPackagePath(&Length, NULL);
    return Error == ERROR_INSUFFICIENT_BUFFER ? TypeError : Error;
}

LONG
WINAPI
GetCurrentPackageInfo2(
    _In_ const UINT32 Flags,
    _In_ PackagePathType PathType,
    _Inout_ UINT32 *BufferLength,
    _Out_writes_bytes_opt_(*BufferLength) BYTE *Buffer,
    _Out_opt_ UINT32 *Count)
{
    LONG TypeError = CheckPackagePathType(PathType), Error;
    UINT32 Length = 0;

    if (TypeError == ERROR_SUCCESS)
        return GetCurrentPackageInfo(Flags, BufferLength, Buffer, Count);
    if (TypeError == ERROR_INVALID_PARAMETER || !BufferLength || (!Buffer && *BufferLength))
        return ERROR_INVALID_PARAMETER;
    Error = GetCurrentPackageInfo(Flags, &Length, NULL, NULL);
    return Error == ERROR_INSUFFICIENT_BUFFER ? TypeError : Error;
}

static
LONG
CheckStaged(
    _In_opt_ PCWSTR FullName)
{
    UINT32 Length = 0;
    LONG Error = GetStagedPackagePathByFullName(FullName, &Length, NULL);

    return Error == ERROR_INSUFFICIENT_BUFFER ? ERROR_SUCCESS : Error;
}

LONG
WINAPI
GetStagedPackageOrigin(
    _In_ PCWSTR PackageFullName,
    _Out_ PackageOrigin *Origin)
{
    LONG Error;

    if (!Origin)
        return ERROR_INVALID_PARAMETER;
    Error = CheckStaged(PackageFullName);
    /* TODO: the package index does not record who signed a package */
    if (Error == ERROR_SUCCESS)
        *Origin = PackageOrigin_Unknown;
    return Error;
}

HRESULT
WINAPI
GetStagedPackageOrigin2(
    _In_ PCWSTR PackageFullName,
    _Out_ PackageOrigin2 *Origin)
{
    PackageOrigin Value;
    LONG Error;

    if (!Origin)
        return E_INVALIDARG;
    Error = GetStagedPackageOrigin(PackageFullName, &Value);
    if (Error == ERROR_SUCCESS)
        *Origin = (PackageOrigin2)Value;
    return HRESULT_FROM_WIN32(Error);
}

/* A signed bill of materials is the only feature so far, and the package service does not read it */
BOOL
WINAPI
IsPackageFeatureSupported(
    _In_ AppModelPackageFeature Feature)
{
    UNREFERENCED_PARAMETER(Feature);

    return FALSE;
}

HRESULT
WINAPI
CheckIsMSIXPackage(
    _In_ PCWSTR PackageFullName,
    _Out_ BOOL *IsMsixPackage)
{
    LONG Error;

    if (!IsMsixPackage)
        return E_INVALIDARG;
    *IsMsixPackage = FALSE;
    Error = CheckStaged(PackageFullName);
    if (Error != ERROR_SUCCESS)
        return HRESULT_FROM_WIN32(Error);
    *IsMsixPackage = TRUE;
    return S_OK;
}
