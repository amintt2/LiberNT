/*
 * PROJECT:     LiberNT KernelBase
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Package names built from package identifiers
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <windows.h>
#include <appmodel.h>
#include <strsafe.h>
#include "PackageNames.h"
#include "rsna_sha256.h"

#define PUBLISHER_ID_LENGTH 13

static
VOID
ComputePublisherId(
    _In_ PCWSTR Publisher,
    _Out_writes_(PUBLISHER_ID_LENGTH) PWSTR PublisherId)
{
    static const WCHAR Alphabet[] = L"0123456789abcdefghjkmnpqrstvwxyz";
    rsna_u8 Digest[RSNA_SHA256_DIGEST_LEN];
    ULONGLONG Value = 0;
    ULONG Index;

    RsnaSha256(Publisher, lstrlenW(Publisher) * sizeof(WCHAR), Digest);
    for (Index = 0; Index < 8; Index++)
        Value = (Value << 8) | Digest[Index];

    for (Index = 0; Index < PUBLISHER_ID_LENGTH - 1; Index++)
        PublisherId[Index] = Alphabet[(Value >> (59 - 5 * Index)) & 31];
    PublisherId[PUBLISHER_ID_LENGTH - 1] = Alphabet[(Value << 1) & 31];
}

LONG
WINAPI
PackageFamilyNameFromId(
    _In_ const PACKAGE_ID *PackageId,
    _Inout_ UINT32 *PackageFamilyNameLength,
    _Out_writes_opt_(*PackageFamilyNameLength) PWSTR PackageFamilyName)
{
    UINT32 NameLength, Required;

    if (!PackageId || !PackageFamilyNameLength || !PackageId->name || !PackageId->publisher)
        return ERROR_INVALID_PARAMETER;

    NameLength = lstrlenW(PackageId->name);
    Required = NameLength + 1 + PUBLISHER_ID_LENGTH + 1;
    if (*PackageFamilyNameLength < Required)
    {
        *PackageFamilyNameLength = Required;
        return ERROR_INSUFFICIENT_BUFFER;
    }
    if (!PackageFamilyName)
        return ERROR_INVALID_PARAMETER;

    CopyMemory(PackageFamilyName, PackageId->name, NameLength * sizeof(WCHAR));
    PackageFamilyName[NameLength] = L'_';
    ComputePublisherId(PackageId->publisher, PackageFamilyName + NameLength + 1);
    PackageFamilyName[Required - 1] = UNICODE_NULL;
    *PackageFamilyNameLength = Required;
    return ERROR_SUCCESS;
}

static
PCWSTR
ArchitectureName(
    _In_ UINT32 Architecture)
{
    switch (Architecture)
    {
        case PROCESSOR_ARCHITECTURE_INTEL: return L"x86";
        case PROCESSOR_ARCHITECTURE_ARM: return L"arm";
        case PROCESSOR_ARCHITECTURE_AMD64: return L"x64";
        case PROCESSOR_ARCHITECTURE_NEUTRAL: return L"neutral";
        case PROCESSOR_ARCHITECTURE_ARM64: return L"arm64";
        case PROCESSOR_ARCHITECTURE_IA32_ON_ARM64: return L"x86a64";
        case PROCESSOR_ARCHITECTURE_UNKNOWN: return L"unknown";
        default: return NULL;
    }
}

static
LONG
BuildFullName(
    _In_opt_ const PACKAGE_ID *PackageId,
    _Out_writes_(PACKAGE_FULL_NAME_MAX_LENGTH + 1) PWSTR FullName)
{
    WCHAR PublisherId[PUBLISHER_ID_LENGTH + 1];
    PCWSTR Architecture, Publisher = PublisherId;

    if (!PackageId || !PackageId->name || (!PackageId->publisher && !PackageId->publisherId))
        return ERROR_INVALID_PARAMETER;
    Architecture = ArchitectureName(PackageId->processorArchitecture);
    if (!Architecture)
        return ERROR_INVALID_PARAMETER;

    if (PackageId->publisher)
    {
        if (!*PackageId->publisher)
            return ERROR_INVALID_PARAMETER;
        ComputePublisherId(PackageId->publisher, PublisherId);
        PublisherId[PUBLISHER_ID_LENGTH] = UNICODE_NULL;
    }
    else
    {
        Publisher = PackageId->publisherId;
    }

    if (FAILED(StringCchPrintfW(FullName, PACKAGE_FULL_NAME_MAX_LENGTH + 1, L"%s_%u.%u.%u.%u_%s_%s_%s", PackageId->name,
                                PackageId->version.Major, PackageId->version.Minor, PackageId->version.Build,
                                PackageId->version.Revision, Architecture,
                                PackageId->resourceId ? PackageId->resourceId : L"", Publisher)) ||
        !IsValidPackageFullName(FullName))
    {
        return ERROR_INVALID_PARAMETER;
    }
    return ERROR_SUCCESS;
}

LONG
WINAPI
PackageFullNameFromId(
    _In_ const PACKAGE_ID *PackageId,
    _Inout_ UINT32 *PackageFullNameLength,
    _Out_writes_opt_(*PackageFullNameLength) PWSTR PackageFullName)
{
    WCHAR FullName[PACKAGE_FULL_NAME_MAX_LENGTH + 1];
    UINT32 Required;
    LONG Error;

    if (!PackageFullNameLength || (!PackageFullName && *PackageFullNameLength))
        return ERROR_INVALID_PARAMETER;
    Error = BuildFullName(PackageId, FullName);
    if (Error != ERROR_SUCCESS)
        return Error;

    Required = lstrlenW(FullName) + 1;
    if (*PackageFullNameLength < Required)
        Error = ERROR_INSUFFICIENT_BUFFER;
    else
        CopyMemory(PackageFullName, FullName, Required * sizeof(WCHAR));
    *PackageFullNameLength = Required;
    return Error;
}

LONG
WINAPI
VerifyPackageId(
    _In_ const PACKAGE_ID *PackageId)
{
    WCHAR FullName[PACKAGE_FULL_NAME_MAX_LENGTH + 1];

    return BuildFullName(PackageId, FullName);
}

LONG
WINAPI
PackageNameAndPublisherIdFromFamilyName(
    _In_ PCWSTR PackageFamilyName,
    _Inout_ UINT32 *PackageNameLength,
    _Out_writes_opt_(*PackageNameLength) PWSTR PackageName,
    _Inout_ UINT32 *PackagePublisherIdLength,
    _Out_writes_opt_(*PackagePublisherIdLength) PWSTR PackagePublisherId)
{
    UINT32 NameLength;
    LONG Error = ERROR_SUCCESS;

    if (!PackageFamilyName || !PackageNameLength || !PackagePublisherIdLength ||
        (!PackageName && *PackageNameLength) || (!PackagePublisherId && *PackagePublisherIdLength) ||
        !IsValidPackageFamilyName(PackageFamilyName, lstrlenW(PackageFamilyName)))
    {
        return ERROR_INVALID_PARAMETER;
    }

    NameLength = wcschr(PackageFamilyName, L'_') - PackageFamilyName;
    if (*PackageNameLength < NameLength + 1 || *PackagePublisherIdLength < PUBLISHER_ID_LENGTH + 1)
    {
        Error = ERROR_INSUFFICIENT_BUFFER;
    }
    else
    {
        CopyMemory(PackageName, PackageFamilyName, NameLength * sizeof(WCHAR));
        PackageName[NameLength] = UNICODE_NULL;
        CopyMemory(PackagePublisherId, PackageFamilyName + NameLength + 1, (PUBLISHER_ID_LENGTH + 1) * sizeof(WCHAR));
    }
    *PackageNameLength = NameLength + 1;
    *PackagePublisherIdLength = PUBLISHER_ID_LENGTH + 1;
    return Error;
}
