/*
 * PROJECT:     LiberNT API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     An installed package that exists for one test only
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

typedef struct _TEMPORARY_PACKAGE
{
    WCHAR Folder[MAX_PATH];
    WCHAR PackageKey[256];
    WCHAR UserKey[256];
} TEMPORARY_PACKAGE, *PTEMPORARY_PACKAGE;

BOOL AddTemporaryPackage(_In_ PCWSTR FullName, _In_ PCWSTR Publisher, _Out_ PTEMPORARY_PACKAGE Package);
VOID RemoveTemporaryPackage(_In_ const TEMPORARY_PACKAGE *Package);
