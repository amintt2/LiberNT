/*
 * PROJECT:     LiberNT Headers
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Private interface between kernelbase and combase for the package graph of the process
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Gives the full path of the library that implements a Windows Runtime class of a package that AddPackageDependency
 * added to this process. The caller frees it with HeapFree. ERROR_NOT_FOUND: no added package has the class.
 */
LONG
WINAPI
LntFindPackageGraphClass(
    _In_ PCWSTR ClassId,
    _Outptr_ PWSTR *Library);

#ifdef __cplusplus
}
#endif
