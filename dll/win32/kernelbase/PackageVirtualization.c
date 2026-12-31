/*
 * PROJECT:     LiberNT KernelBase
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Package virtualization contexts
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <windows.h>
#include <appmodel.h>
#include "PackageNames.h"

/* No package has a virtual registry or file system here, so a context never exists and every handle is invalid */

HRESULT
WINAPI
CreatePackageVirtualizationContext(
    _In_ PCWSTR PackageFamilyName,
    _Outptr_ PACKAGE_VIRTUALIZATION_CONTEXT_HANDLE *Context)
{
    UINT32 Count = 0, Length = 0;
    LONG Error;

    if (!Context)
        return E_INVALIDARG;
    *Context = NULL;
    if (!PackageFamilyName || !IsValidPackageFamilyName(PackageFamilyName, lstrlenW(PackageFamilyName)))
        return E_INVALIDARG;
    Error = GetPackagesByPackageFamily(PackageFamilyName, &Count, NULL, &Length, NULL);
    if (Error == ERROR_SUCCESS)
        return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    /* TODO: virtualize the registry and the files of packaged desktop programs */
    return HRESULT_FROM_WIN32(Error == ERROR_INSUFFICIENT_BUFFER ? ERROR_NOT_SUPPORTED : Error);
}

HRESULT
WINAPI
ActivatePackageVirtualizationContext(
    _In_ PACKAGE_VIRTUALIZATION_CONTEXT_HANDLE Context,
    _Out_ ULONG_PTR *Cookie)
{
    UNREFERENCED_PARAMETER(Context);

    if (Cookie)
        *Cookie = 0;
    return E_INVALIDARG;
}

VOID
WINAPI
DeactivatePackageVirtualizationContext(
    _In_ ULONG_PTR Cookie)
{
    UNREFERENCED_PARAMETER(Cookie);
}

HRESULT
WINAPI
DuplicatePackageVirtualizationContext(
    _In_ PACKAGE_VIRTUALIZATION_CONTEXT_HANDLE SourceContext,
    _Outptr_ PACKAGE_VIRTUALIZATION_CONTEXT_HANDLE *DestinationContext)
{
    UNREFERENCED_PARAMETER(SourceContext);

    if (DestinationContext)
        *DestinationContext = NULL;
    return E_INVALIDARG;
}

PACKAGE_VIRTUALIZATION_CONTEXT_HANDLE
WINAPI
GetCurrentPackageVirtualizationContext(VOID)
{
    return NULL;
}

VOID
WINAPI
ReleasePackageVirtualizationContext(
    _In_ PACKAGE_VIRTUALIZATION_CONTEXT_HANDLE Context)
{
    UNREFERENCED_PARAMETER(Context);
}

HRESULT
WINAPI
GetProcessesInVirtualizationContext(
    _In_ PCWSTR PackageFamilyName,
    _Out_ UINT32 *Count,
    _Outptr_result_maybenull_ HANDLE **Processes)
{
    if (!Count || !Processes)
        return E_INVALIDARG;
    *Count = 0;
    *Processes = NULL;
    return PackageFamilyName && IsValidPackageFamilyName(PackageFamilyName, lstrlenW(PackageFamilyName)) ? S_OK
                                                                                                        : E_INVALIDARG;
}
