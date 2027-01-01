/*
 * ReactOS Authorization Framework
 * Copyright (C) 2005 - 2006 ReactOS Team
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 */
/*
 * PROJECT:         ReactOS Authorization Framework
 * FILE:            lib/authz/resman.c
 * PURPOSE:         Authorization Framework
 * PROGRAMMER:      Thomas Weidenmueller <w3seek@reactos.com>
 *
 * UPDATE HISTORY:
 *      10/07/2005  Created
 */

#include "precomp.h"

#define NDEBUG
#include <debug.h>

static BOOL
AuthzpHasEnabledAuditPrivilege(IN HANDLE hToken)
{
    TOKEN_PRIVILEGES *Privileges;
    LUID AuditLuid;
    DWORD BufLen = 0, Error, i;

    if (!LookupPrivilegeValueW(NULL, SE_AUDIT_NAME, &AuditLuid))
        return FALSE;

    if (GetTokenInformation(hToken, TokenPrivileges, NULL, 0, &BufLen) ||
        GetLastError() != ERROR_INSUFFICIENT_BUFFER || !BufLen)
        return FALSE;

    Privileges = LocalAlloc(LMEM_FIXED, BufLen);
    if (!Privileges)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }

    if (!GetTokenInformation(hToken, TokenPrivileges, Privileges, BufLen, &BufLen))
    {
        Error = GetLastError();
    }
    else
    {
        Error = ERROR_PRIVILEGE_NOT_HELD;
        for (i = 0; i < Privileges->PrivilegeCount; ++i)
        {
            if (Privileges->Privileges[i].Luid.LowPart == AuditLuid.LowPart &&
                Privileges->Privileges[i].Luid.HighPart == AuditLuid.HighPart &&
                (Privileges->Privileges[i].Attributes & SE_PRIVILEGE_ENABLED))
            {
                Error = ERROR_SUCCESS;
                break;
            }
        }
    }

    LocalFree(Privileges);
    if (Error != ERROR_SUCCESS)
        SetLastError(Error);
    return Error == ERROR_SUCCESS;
}

static BOOL
AuthzpQueryToken(IN OUT PAUTHZ_RESMAN ResMan,
                 IN HANDLE hToken,
                 IN BOOL RequireAuditPrivilege)
{
    TOKEN_STATISTICS Statistics;
    PTOKEN_USER User = NULL;
    DWORD BufLen = 0, Error;
    PSID UserSid = NULL;
    BOOL Ret = FALSE;

    /* query information about the user */
    GetTokenInformation(hToken,
                        TokenUser,
                        NULL,
                        0,
                        &BufLen);
    if (BufLen != 0)
    {
        User = (PTOKEN_USER)LocalAlloc(LMEM_FIXED,
                                       BufLen);
        if (User != NULL)
        {
            Ret = GetTokenInformation(hToken,
                                      TokenUser,
                                      User,
                                      BufLen,
                                      &BufLen);
        }
    }

    if (Ret)
    {
        BufLen = GetLengthSid(User->User.Sid);
        if (BufLen != 0)
        {
            UserSid = (PSID)LocalAlloc(LMEM_FIXED,
                                       BufLen);
            if (UserSid != NULL)
            {
                CopyMemory(UserSid,
                           User->User.Sid,
                           BufLen);
            }
            else
                Ret = FALSE;
        }
        else
            Ret = FALSE;
    }

    if (Ret)
    {
        /* query general information */
        BufLen = sizeof(Statistics);
        Ret = GetTokenInformation(hToken,
                                  TokenStatistics,
                                  &Statistics,
                                  BufLen,
                                  &BufLen);
    }

    if (Ret && RequireAuditPrivilege)
        Ret = AuthzpHasEnabledAuditPrivilege(hToken);

    Error = Ret ? ERROR_SUCCESS : GetLastError();
    if (Ret)
    {
        ResMan->UserSid = UserSid;
        ResMan->AuthenticationId = Statistics.AuthenticationId;
        Ret = TRUE;
    }
    else
    {
        if (UserSid != NULL)
        {
            LocalFree((HLOCAL)UserSid);
        }
    }

    if (User != NULL)
    {
        LocalFree((HLOCAL)User);
    }

    if (!Ret)
        SetLastError(Error);
    return Ret;
}

static BOOL
AuthzpInitUnderImpersonation(IN OUT PAUTHZ_RESMAN ResMan,
                                  IN BOOL RequireAuditPrivilege)
{
    HANDLE hToken;
    DWORD Error;
    BOOL Ret;

    Ret = OpenThreadToken(GetCurrentThread(),
                          TOKEN_QUERY,
                          TRUE,
                          &hToken);
    if (Ret)
    {
        Ret = AuthzpQueryToken(ResMan,
                               hToken,
                               RequireAuditPrivilege);
        Error = Ret ? ERROR_SUCCESS : GetLastError();
        CloseHandle(hToken);
        if (!Ret)
            SetLastError(Error);
    }

    return Ret;
}

static BOOL
AuthzpInitSelf(IN OUT PAUTHZ_RESMAN ResMan,
                     IN BOOL RequireAuditPrivilege)
{
    HANDLE hToken;
    DWORD Error;
    BOOL Ret;

    Ret = OpenProcessToken(GetCurrentProcess(),
                           TOKEN_QUERY,
                           &hToken);
    if (Ret)
    {
        Ret = AuthzpQueryToken(ResMan,
                               hToken,
                               RequireAuditPrivilege);
        Error = Ret ? ERROR_SUCCESS : GetLastError();
        CloseHandle(hToken);
        if (!Ret)
            SetLastError(Error);
    }

    return Ret;
}


BOOL
WINAPI
AuthzInitializeResourceManagerEx(
    _In_ DWORD Flags,
    _In_opt_ PAUTHZ_INIT_INFO pAuthzInitInfo,
    _Out_ PAUTHZ_RESOURCE_MANAGER_HANDLE phAuthzResourceManager)
{
    static const AUTHZ_INIT_INFO NoInfo = {AUTHZ_INIT_INFO_VERSION_V1};
    const AUTHZ_INIT_INFO *Info = pAuthzInitInfo != NULL ? pAuthzInitInfo : &NoInfo;
    PCWSTR Name = Info->szResourceManagerName != NULL ? Info->szResourceManagerName : L"";
    PAUTHZ_RESMAN Manager;
    SIZE_T NameSize = (wcslen(Name) + 1) * sizeof(WCHAR);
    BOOL NeedAudit = !(Flags & AUTHZ_RM_FLAG_NO_AUDIT);
    BOOL Success;
    DWORD Error;

    if (phAuthzResourceManager == NULL || Info->version != AUTHZ_INIT_INFO_VERSION_V1 ||
        (Flags & ~AUTHZ_VALID_RM_INIT_FLAGS))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    Manager = LocalAlloc(LPTR, FIELD_OFFSET(AUTHZ_RESMAN, ResourceManagerName) + NameSize);
    if (Manager == NULL)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
#if DBG
    Manager->Tag = RESMAN_TAG;
#endif
    Manager->flags = Flags;
    Manager->pfnAccessCheck = Info->pfnDynamicAccessCheck;
    Manager->pfnComputeDynamicGroups = Info->pfnComputeDynamicGroups;
    Manager->pfnFreeDynamicGroups = Info->pfnFreeDynamicGroups;
    Manager->pfnGetCentralAccessPolicy = Info->pfnGetCentralAccessPolicy;
    Manager->pfnFreeCentralAccessPolicy = Info->pfnFreeCentralAccessPolicy;
    CopyMemory(Manager->ResourceManagerName, Name, NameSize);

    if (Flags & AUTHZ_RM_FLAG_INITIALIZE_UNDER_IMPERSONATION)
        Success = AuthzpInitUnderImpersonation(Manager, NeedAudit);
    else
        Success = AuthzpInitSelf(Manager, NeedAudit);
    if (!Success)
    {
        Error = GetLastError();
        LocalFree(Manager);
        SetLastError(Error);
        return FALSE;
    }

    *phAuthzResourceManager = (AUTHZ_RESOURCE_MANAGER_HANDLE)Manager;
    return TRUE;
}

BOOL
WINAPI
AuthzInitializeResourceManager(
    _In_ DWORD flags,
    _In_opt_ PFN_AUTHZ_DYNAMIC_ACCESS_CHECK pfnAccessCheck,
    _In_opt_ PFN_AUTHZ_COMPUTE_DYNAMIC_GROUPS pfnComputeDynamicGroups,
    _In_opt_ PFN_AUTHZ_FREE_DYNAMIC_GROUPS pfnFreeDynamicGroups,
    _In_opt_ PCWSTR ResourceManagerName,
    _Out_ PAUTHZ_RESOURCE_MANAGER_HANDLE pAuthzResourceManager)
{
    AUTHZ_INIT_INFO Info = {AUTHZ_INIT_INFO_VERSION_V1};

    Info.szResourceManagerName = ResourceManagerName;
    Info.pfnDynamicAccessCheck = pfnAccessCheck;
    Info.pfnComputeDynamicGroups = pfnComputeDynamicGroups;
    Info.pfnFreeDynamicGroups = pfnFreeDynamicGroups;
    return AuthzInitializeResourceManagerEx(flags, &Info, pAuthzResourceManager);
}


/*
 * @implemented
 */
AUTHZAPI
BOOL
WINAPI
AuthzFreeResourceManager(IN AUTHZ_RESOURCE_MANAGER_HANDLE AuthzResourceManager)
{
    BOOL Ret = FALSE;

    if (AuthzResourceManager != NULL)
    {
        PAUTHZ_RESMAN ResMan = (PAUTHZ_RESMAN)AuthzResourceManager;

        VALIDATE_RESMAN_HANDLE(AuthzResourceManager);

        if (ResMan->UserSid != NULL)
        {
            LocalFree((HLOCAL)ResMan->UserSid);
        }

        LocalFree((HLOCAL)AuthzResourceManager);
        Ret = TRUE;
    }
    else
        SetLastError(ERROR_INVALID_PARAMETER);

    return Ret;
}

