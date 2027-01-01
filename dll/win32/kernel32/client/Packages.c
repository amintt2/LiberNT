/*
 * PROJECT:     LiberNT Win32 Base API
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Packaged application queries
 * COPYRIGHT:   Adapted from Wine dlls/kernelbase/version.c
 *              Copyright 1996,1997 Marcus Meissner
 *              Copyright 1997 David Cuthbert
 *              Copyright 1999 Ulrich Weigand
 *              Copyright 2005 Paul Vriens
 */

#include "k32_api.h"
#include <appmodel.h>

/* Public symbols: GetSystemMetadataPathForPackage@12 (kernel.appcore); the Windows App SDK framework imports it. */
LONG
WINAPI
GetSystemMetadataPathForPackage(
    _In_opt_ PVOID Arg1,
    _In_opt_ PVOID Arg2,
    _In_opt_ PVOID Arg3)
{
    UNREFERENCED_PARAMETER(Arg1);
    UNREFERENCED_PARAMETER(Arg2);
    UNREFERENCED_PARAMETER(Arg3);

    /* TODO: report the package's system metadata folder once a package repository exists; its parameters are
     * undocumented */
    return APPMODEL_ERROR_NO_PACKAGE;
}

/* Public symbols: GetEffectivePackageStatusForUserSid@12 (kernel.appcore). */
LONG
WINAPI
GetEffectivePackageStatusForUserSid(
    _In_opt_ PVOID Arg1,
    _In_opt_ PVOID Arg2,
    _In_opt_ PVOID Arg3)
{
    UNREFERENCED_PARAMETER(Arg1);
    UNREFERENCED_PARAMETER(Arg2);
    UNREFERENCED_PARAMETER(Arg3);

    /* TODO: report a package's status for a user once a package repository exists; its parameters are
     * undocumented */
    return APPMODEL_ERROR_NO_PACKAGE;
}
