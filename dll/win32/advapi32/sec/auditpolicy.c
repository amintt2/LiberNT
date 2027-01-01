/*
 * PROJECT:     LiberNT system libraries
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Audit policy functions that build on those of sechost
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <advapi32.h>
#include <psdk/ntsecapi.h>

static
BOOLEAN
Fail(
    _In_ DWORD Error)
{
    SetLastError(Error);
    return FALSE;
}

static
BOOLEAN
ReturnAnsiName(
    _In_ PWSTR Name,
    _Outptr_ PSTR *AnsiName)
{
    INT Size = WideCharToMultiByte(CP_ACP, 0, Name, -1, NULL, 0, NULL, NULL);

    /* The caller frees the name with AuditFree, which takes local memory */
    *AnsiName = LocalAlloc(LMEM_FIXED, Size);
    if (*AnsiName != NULL)
        WideCharToMultiByte(CP_ACP, 0, Name, -1, *AnsiName, Size, NULL, NULL);
    AuditFree(Name);
    return *AnsiName != NULL ? TRUE : Fail(ERROR_NOT_ENOUGH_MEMORY);
}

BOOLEAN
WINAPI
AuditLookupCategoryNameA(
    _In_ const GUID *pAuditCategoryGuid,
    _Outptr_ PSTR *ppszCategoryName)
{
    PWSTR Name;

    if (ppszCategoryName == NULL)
        return Fail(ERROR_INVALID_PARAMETER);
    return AuditLookupCategoryNameW(pAuditCategoryGuid, &Name) && ReturnAnsiName(Name, ppszCategoryName);
}

BOOLEAN
WINAPI
AuditLookupSubCategoryNameA(
    _In_ const GUID *pAuditSubCategoryGuid,
    _Outptr_ PSTR *ppszSubCategoryName)
{
    PWSTR Name;

    if (ppszSubCategoryName == NULL)
        return Fail(ERROR_INVALID_PARAMETER);
    return AuditLookupSubCategoryNameW(pAuditSubCategoryGuid, &Name) && ReturnAnsiName(Name, ppszSubCategoryName);
}

/* The list of categories has the order of POLICY_AUDIT_EVENT_TYPE */
BOOLEAN
WINAPI
AuditLookupCategoryGuidFromCategoryId(
    _In_ POLICY_AUDIT_EVENT_TYPE AuditCategoryId,
    _Out_ GUID *pAuditCategoryGuid)
{
    GUID *Categories;
    ULONG Count;
    BOOLEAN Found;

    if (pAuditCategoryGuid == NULL)
        return Fail(ERROR_INVALID_PARAMETER);
    if (!AuditEnumerateCategories(&Categories, &Count))
        return FALSE;
    Found = (ULONG)AuditCategoryId < Count;
    if (Found)
        *pAuditCategoryGuid = Categories[AuditCategoryId];
    AuditFree(Categories);
    return Found ? TRUE : Fail(ERROR_INVALID_PARAMETER);
}

BOOLEAN
WINAPI
AuditLookupCategoryIdFromCategoryGuid(
    _In_ const GUID *pAuditCategoryGuid,
    _Out_ PPOLICY_AUDIT_EVENT_TYPE pAuditCategoryId)
{
    GUID *Categories;
    ULONG Count, Index;

    if (pAuditCategoryGuid == NULL || pAuditCategoryId == NULL)
        return Fail(ERROR_INVALID_PARAMETER);
    if (!AuditEnumerateCategories(&Categories, &Count))
        return FALSE;
    for (Index = 0; Index < Count && !IsEqualGUID(&Categories[Index], pAuditCategoryGuid); Index++);
    AuditFree(Categories);
    if (Index == Count)
        return Fail(ERROR_INVALID_PARAMETER);
    *pAuditCategoryId = (POLICY_AUDIT_EVENT_TYPE)Index;
    return TRUE;
}

BOOLEAN
WINAPI
AuditComputeEffectivePolicyByToken(
    _In_ HANDLE hTokenHandle,
    _In_reads_(dwPolicyCount) const GUID *pSubCategoryGuids,
    _In_ ULONG dwPolicyCount,
    _Outptr_ PAUDIT_POLICY_INFORMATION *ppAuditPolicy)
{
    union
    {
        TOKEN_USER User;
        BYTE Space[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    } Info;
    DWORD Size;

    if (!GetTokenInformation(hTokenHandle, TokenUser, &Info, sizeof(Info), &Size))
        return FALSE;
    return AuditComputeEffectivePolicyBySid(Info.User.User.Sid, pSubCategoryGuids, dwPolicyCount, ppAuditPolicy);
}

BOOLEAN
WINAPI
AuditQueryGlobalSaclA(
    _In_ PCSTR ObjectTypeName,
    _Outptr_ PACL *Acl)
{
    UNICODE_STRING TypeName;
    BOOLEAN Result;

    if (ObjectTypeName == NULL)
        return Fail(ERROR_INVALID_PARAMETER);
    if (!RtlCreateUnicodeStringFromAsciiz(&TypeName, ObjectTypeName))
        return Fail(ERROR_NOT_ENOUGH_MEMORY);
    Result = AuditQueryGlobalSaclW(TypeName.Buffer, Acl);
    RtlFreeUnicodeString(&TypeName);
    return Result;
}

BOOLEAN
WINAPI
AuditSetGlobalSaclA(
    _In_ PCSTR ObjectTypeName,
    _In_opt_ PACL Acl)
{
    UNICODE_STRING TypeName;
    BOOLEAN Result;

    if (ObjectTypeName == NULL)
        return Fail(ERROR_INVALID_PARAMETER);
    if (!RtlCreateUnicodeStringFromAsciiz(&TypeName, ObjectTypeName))
        return Fail(ERROR_NOT_ENOUGH_MEMORY);
    Result = AuditSetGlobalSaclW(TypeName.Buffer, Acl);
    RtlFreeUnicodeString(&TypeName);
    return Result;
}
