/*
 * PROJECT:     LiberNT Authorization Framework
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Access checks, audit events and security event sources
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#define NDEBUG
#include <debug.h>

#define AUTHZP_TEXT_TYPES (RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND)
#define SECURITY_SOURCES L"SYSTEM\\CurrentControlSet\\Services\\EventLog\\Security"

typedef struct _AUTHZP_RESULTS
{
    PAUTHZ_CLIENT_CONTEXT Context;
    BOOL Copied;
    DWORD OptionalCount;
    PSECURITY_DESCRIPTOR Descriptors[ANYSIZE_ARRAY];
} AUTHZP_RESULTS, *PAUTHZP_RESULTS;

typedef struct _AUTHZP_CAP_SUBSCRIPTION
{
    LPTHREAD_START_ROUTINE Callback;
    PVOID CallbackContext;
} AUTHZP_CAP_SUBSCRIPTION, *PAUTHZP_CAP_SUBSCRIPTION;

static
BOOL
AuthzpResult(
    _In_ DWORD Error)
{
    if (Error != ERROR_SUCCESS)
        SetLastError(Error);
    return Error == ERROR_SUCCESS;
}

/* ACCESS CHECKS **************************************************************/

static
VOID
AuthzpFreeResults(
    _In_ PAUTHZP_RESULTS Results)
{
    DWORD Index;

    for (Index = 0; Results->Copied && Index <= Results->OptionalCount; Index++)
        LocalFree(Results->Descriptors[Index]);
    LocalFree(Results);
}

static
DWORD
AuthzpCopyDescriptor(
    _In_ PSECURITY_DESCRIPTOR Source,
    _Outptr_ PSECURITY_DESCRIPTOR *Copy)
{
    SECURITY_DESCRIPTOR_CONTROL Control;
    DWORD Revision, Size = GetSecurityDescriptorLength(Source), Error;

    *Copy = NULL;
    if (!GetSecurityDescriptorControl(Source, &Control, &Revision))
        return GetLastError();
    *Copy = LocalAlloc(LMEM_FIXED, Size);
    if (*Copy == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;
    if (Control & SE_SELF_RELATIVE)
    {
        CopyMemory(*Copy, Source, Size);
        return ERROR_SUCCESS;
    }
    if (MakeSelfRelativeSD(Source, *Copy, &Size))
        return ERROR_SUCCESS;
    Error = GetLastError();
    LocalFree(*Copy);
    *Copy = NULL;
    return Error;
}

static
DWORD
AuthzpKeepResults(
    _In_ PAUTHZ_CLIENT_CONTEXT Context,
    _In_ BOOL Copy,
    _In_ PSECURITY_DESCRIPTOR SecurityDescriptor,
    _In_reads_opt_(OptionalCount) PSECURITY_DESCRIPTOR *OptionalDescriptors,
    _In_ DWORD OptionalCount,
    _Outptr_ PAUTHZP_RESULTS *NewResults)
{
    PAUTHZP_RESULTS Results;
    PSECURITY_DESCRIPTOR Descriptor;
    DWORD Index, Error;

    *NewResults = NULL;
    if (OptionalCount >= MAXLONG / sizeof(PVOID) - 8)
        return ERROR_INVALID_PARAMETER;
    Results = LocalAlloc(LPTR, FIELD_OFFSET(AUTHZP_RESULTS, Descriptors) + (OptionalCount + 1) * sizeof(PVOID));
    if (Results == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;
    Results->Context = Context;
    Results->Copied = Copy;
    Results->OptionalCount = OptionalCount;
    for (Index = 0; Index <= OptionalCount; Index++)
    {
        Descriptor = Index == 0 ? SecurityDescriptor : OptionalDescriptors[Index - 1];
        if (!Copy)
        {
            Results->Descriptors[Index] = Descriptor;
            continue;
        }
        Error = AuthzpCopyDescriptor(Descriptor, &Results->Descriptors[Index]);
        if (Error != ERROR_SUCCESS)
        {
            AuthzpFreeResults(Results);
            return Error;
        }
    }
    *NewResults = Results;
    return ERROR_SUCCESS;
}

BOOL
WINAPI
AuthzAccessCheck(
    _In_ DWORD flags,
    _In_ AUTHZ_CLIENT_CONTEXT_HANDLE AuthzClientContext,
    _In_ PAUTHZ_ACCESS_REQUEST pRequest,
    _In_opt_ AUTHZ_AUDIT_INFO_HANDLE AuditInfo,
    _In_ PSECURITY_DESCRIPTOR pSecurityDescriptor,
    _In_reads_opt_(OptionalSecurityDescriptorCount) PSECURITY_DESCRIPTOR *OptionalSecurityDescriptorArray,
    _In_opt_ DWORD OptionalSecurityDescriptorCount,
    _Inout_ PAUTHZ_ACCESS_REPLY pReply,
    _Out_opt_ PAUTHZ_ACCESS_CHECK_RESULTS_HANDLE pAuthzHandle)
{
    PAUTHZ_CLIENT_CONTEXT Context = (PAUTHZ_CLIENT_CONTEXT)AuthzClientContext;
    PAUTHZP_RESULTS Results = NULL;
    DWORD Error, Index;

    if (pAuthzHandle != NULL)
        *pAuthzHandle = NULL;
    if (Context == NULL || pRequest == NULL || pReply == NULL || (flags & ~AUTHZ_ACCESS_CHECK_NO_DEEP_COPY_SD))
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    VALIDATE_CLIENTCTX_HANDLE(AuthzClientContext);

    Error = AuthzpCheckAccess(Context, pRequest, pSecurityDescriptor, OptionalSecurityDescriptorArray,
                              OptionalSecurityDescriptorCount, (PAUTHZP_AUDIT_EVENT)AuditInfo, pReply);
    if (Error != ERROR_SUCCESS || pAuthzHandle == NULL)
        return AuthzpResult(Error);

    Error = AuthzpKeepResults(Context, !(flags & AUTHZ_ACCESS_CHECK_NO_DEEP_COPY_SD), pSecurityDescriptor,
                              OptionalSecurityDescriptorArray, OptionalSecurityDescriptorCount, &Results);
    if (Error == ERROR_SUCCESS)
    {
        *pAuthzHandle = (AUTHZ_ACCESS_CHECK_RESULTS_HANDLE)Results;
        return TRUE;
    }
    for (Index = 0; Index < pReply->ResultListLength; Index++)
    {
        pReply->GrantedAccessMask[Index] = 0;
        pReply->Error[Index] = ERROR_ACCESS_DENIED;
    }
    return AuthzpResult(Error);
}

/*
 * The entries are read again for every request: conditions, callbacks and the
 * principal itself can answer differently each time.
 */
BOOL
WINAPI
AuthzCachedAccessCheck(
    _In_ DWORD Flags,
    _In_ AUTHZ_ACCESS_CHECK_RESULTS_HANDLE AuthzHandle,
    _In_ PAUTHZ_ACCESS_REQUEST pRequest,
    _In_opt_ AUTHZ_AUDIT_EVENT_HANDLE AuditInfo,
    _Inout_ PAUTHZ_ACCESS_REPLY pReply)
{
    PAUTHZP_RESULTS Results = (PAUTHZP_RESULTS)AuthzHandle;

    if (Flags != 0 || Results == NULL || pRequest == NULL || pReply == NULL)
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    return AuthzpResult(AuthzpCheckAccess(Results->Context, pRequest, Results->Descriptors[0],
                                          Results->OptionalCount != 0 ? &Results->Descriptors[1] : NULL,
                                          Results->OptionalCount, (PAUTHZP_AUDIT_EVENT)AuditInfo, pReply));
}

BOOL
WINAPI
AuthzFreeHandle(
    _In_ AUTHZ_ACCESS_CHECK_RESULTS_HANDLE AuthzHandle)
{
    if (AuthzHandle == NULL)
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    AuthzpFreeResults((PAUTHZP_RESULTS)AuthzHandle);
    return TRUE;
}

/* AUDIT EVENTS ***************************************************************/

static
DWORD
AuthzpNewAuditEvent(
    _In_ DWORD Flags,
    _In_reads_(5) PCWSTR *Strings,
    _In_ DWORD ParameterCount,
    _Out_ PAUTHZ_AUDIT_EVENT_HANDLE Handle)
{
    SIZE_T Sizes[RTL_NUMBER_OF_FIELD(AUTHZP_AUDIT_EVENT, Strings)], Total = sizeof(AUTHZP_AUDIT_EVENT);
    PAUTHZP_AUDIT_EVENT Event;
    PUCHAR Text;
    ULONG Index;

    if (Handle == NULL)
        return ERROR_INVALID_PARAMETER;
    *Handle = NULL;
    if ((Flags & ~(AUTHZ_NO_SUCCESS_AUDIT | AUTHZ_NO_FAILURE_AUDIT | AUTHZ_NO_ALLOC_STRINGS)) || ParameterCount != 0)
        return ERROR_INVALID_PARAMETER;
    for (Index = 0; Index < RTL_NUMBER_OF(Sizes); Index++)
    {
        if (Strings[Index] == NULL)
            return ERROR_INVALID_PARAMETER;
        Sizes[Index] = (Flags & AUTHZ_NO_ALLOC_STRINGS) ? 0 : (wcslen(Strings[Index]) + 1) * sizeof(WCHAR);
        Total += Sizes[Index];
    }

    Event = LocalAlloc(LMEM_FIXED, Total);
    if (Event == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;
    Event->Flags = Flags;
    Text = (PUCHAR)(Event + 1);
    for (Index = 0; Index < RTL_NUMBER_OF(Sizes); Index++)
    {
        if (Flags & AUTHZ_NO_ALLOC_STRINGS)
        {
            Event->Strings[Index] = Strings[Index];
            continue;
        }
        CopyMemory(Text, Strings[Index], Sizes[Index]);
        Event->Strings[Index] = (PCWSTR)Text;
        Text += Sizes[Index];
    }
    *Handle = (AUTHZ_AUDIT_EVENT_HANDLE)Event;
    return ERROR_SUCCESS;
}

BOOL
WINAPIV
AuthzInitializeObjectAccessAuditEvent(
    _In_ DWORD Flags,
    _In_ AUTHZ_AUDIT_EVENT_TYPE_HANDLE hAuditEventType,
    _In_ PWSTR szOperationType,
    _In_ PWSTR szObjectType,
    _In_ PWSTR szObjectName,
    _In_ PWSTR szAdditionalInfo,
    _Out_ PAUTHZ_AUDIT_EVENT_HANDLE phAuditEvent,
    _In_ DWORD dwAdditionalParamCount,
    ...)
{
    PCWSTR Strings[] = {szOperationType, szObjectType, szObjectName, szAdditionalInfo, L""};

    return AuthzpResult(AuthzpNewAuditEvent(Flags, Strings, dwAdditionalParamCount, phAuditEvent));
}

BOOL
WINAPIV
AuthzInitializeObjectAccessAuditEvent2(
    _In_ DWORD Flags,
    _In_ AUTHZ_AUDIT_EVENT_TYPE_HANDLE hAuditEventType,
    _In_ PWSTR szOperationType,
    _In_ PWSTR szObjectType,
    _In_ PWSTR szObjectName,
    _In_ PWSTR szAdditionalInfo,
    _In_ PWSTR szAdditionalInfo2,
    _Out_ PAUTHZ_AUDIT_EVENT_HANDLE phAuditEvent,
    _In_ DWORD dwAdditionalParameterCount,
    ...)
{
    PCWSTR Strings[] = {szOperationType, szObjectType, szObjectName, szAdditionalInfo, szAdditionalInfo2};

    return AuthzpResult(AuthzpNewAuditEvent(Flags, Strings, dwAdditionalParameterCount, phAuditEvent));
}

BOOL
WINAPI
AuthzFreeAuditEvent(
    _In_ AUTHZ_AUDIT_EVENT_HANDLE pAuditEventInfo)
{
    if (pAuditEventInfo == NULL)
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    LocalFree(pAuditEventInfo);
    return TRUE;
}

BOOL
WINAPI
AuthzOpenObjectAudit(
    _In_ DWORD Flags,
    _In_ AUTHZ_CLIENT_CONTEXT_HANDLE hAuthzClientContext,
    _In_ PAUTHZ_ACCESS_REQUEST pRequest,
    _In_ AUTHZ_AUDIT_EVENT_HANDLE hAuditEvent,
    _In_ PSECURITY_DESCRIPTOR pSecurityDescriptor,
    _In_reads_opt_(SecurityDescriptorCount) PSECURITY_DESCRIPTOR *SecurityDescriptorArray,
    _In_ DWORD SecurityDescriptorCount,
    _Inout_ PAUTHZ_ACCESS_REPLY pReply)
{
    if (Flags != 0 || hAuthzClientContext == NULL || pRequest == NULL || hAuditEvent == NULL || pReply == NULL)
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    VALIDATE_CLIENTCTX_HANDLE(hAuthzClientContext);
    return AuthzpResult(AuthzpAuditObject((PAUTHZ_CLIENT_CONTEXT)hAuthzClientContext, pRequest,
                                          (PAUTHZP_AUDIT_EVENT)hAuditEvent, pSecurityDescriptor,
                                          SecurityDescriptorArray, SecurityDescriptorCount, pReply));
}

BOOL
WINAPI
AuthzEvaluateSacl(
    _In_ AUTHZ_CLIENT_CONTEXT_HANDLE AuthzClientContext,
    _In_ PAUTHZ_ACCESS_REQUEST pRequest,
    _In_ PACL Sacl,
    _In_ ACCESS_MASK GrantedAccess,
    _In_ BOOL AccessGranted,
    _Out_ PBOOL pbGenerateAudit)
{
    if (AuthzClientContext == NULL || pRequest == NULL || pbGenerateAudit == NULL ||
        (Sacl != NULL && !IsValidAcl(Sacl)))
    {
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    }
    VALIDATE_CLIENTCTX_HANDLE(AuthzClientContext);
    return AuthzpResult(AuthzpEvaluateSacl((PAUTHZ_CLIENT_CONTEXT)AuthzClientContext, pRequest, Sacl, GrantedAccess,
                                           AccessGranted, pbGenerateAudit));
}

/* CENTRAL ACCESS POLICIES ****************************************************/

/* No policy is kept between two checks */
BOOL
WINAPI
AuthzFreeCentralAccessPolicyCache(VOID)
{
    return TRUE;
}

/* TODO: no central access policy reaches this system, so the callback is never due */
BOOL
WINAPI
AuthzRegisterCapChangeNotification(
    _Out_ PAUTHZ_CAP_CHANGE_SUBSCRIPTION_HANDLE phCapChangeSubscription,
    _In_ LPTHREAD_START_ROUTINE pfnCapChangeCallback,
    _In_opt_ PVOID pCallbackContext)
{
    PAUTHZP_CAP_SUBSCRIPTION Subscription;

    if (phCapChangeSubscription == NULL || pfnCapChangeCallback == NULL)
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    *phCapChangeSubscription = NULL;
    Subscription = LocalAlloc(LMEM_FIXED, sizeof(*Subscription));
    if (Subscription == NULL)
        return AuthzpResult(ERROR_NOT_ENOUGH_MEMORY);
    Subscription->Callback = pfnCapChangeCallback;
    Subscription->CallbackContext = pCallbackContext;
    *phCapChangeSubscription = (AUTHZ_CAP_CHANGE_SUBSCRIPTION_HANDLE)Subscription;
    return TRUE;
}

BOOL
WINAPI
AuthzUnregisterCapChangeNotification(
    _In_ AUTHZ_CAP_CHANGE_SUBSCRIPTION_HANDLE hCapChangeSubscription)
{
    if (hCapChangeSubscription == NULL)
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    LocalFree(hCapChangeSubscription);
    return TRUE;
}

/* SECURITY EVENT SOURCES *****************************************************/

static
BOOL
AuthzpIsSourceName(
    _In_opt_ PCWSTR Name)
{
    return Name != NULL && Name[0] != UNICODE_NULL && wcschr(Name, L'\\') == NULL && wcslen(Name) < MAX_PATH;
}

static
DWORD
AuthzpSetText(
    _In_ HKEY Key,
    _In_ PCWSTR Name,
    _In_opt_ PCWSTR Text)
{
    if (Text == NULL)
        return ERROR_SUCCESS;
    return RegSetValueExW(Key, Name, 0, REG_SZ, (const BYTE *)Text, (DWORD)((wcslen(Text) + 1) * sizeof(WCHAR)));
}

BOOL
WINAPI
AuthzInstallSecurityEventSource(
    _In_ DWORD dwFlags,
    _In_ PAUTHZ_SOURCE_SCHEMA_REGISTRATION pRegistration)
{
    HKEY Sources, Source, Objects;
    DWORD Disposition, Index, Error;

    if (dwFlags != 0 || pRegistration == NULL || !AuthzpIsSourceName(pRegistration->szEventSourceName) ||
        (pRegistration->dwFlags & ~AUTHZ_FLAG_ALLOW_MULTIPLE_SOURCE_INSTANCES))
    {
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    }
    for (Index = 0; Index < pRegistration->dwObjectTypeNameCount; Index++)
    {
        if (pRegistration->ObjectTypeNames[Index].szObjectTypeName == NULL)
            return AuthzpResult(ERROR_INVALID_PARAMETER);
    }

    Error = RegCreateKeyExW(HKEY_LOCAL_MACHINE, SECURITY_SOURCES, 0, NULL, 0, KEY_CREATE_SUB_KEY | DELETE, NULL,
                            &Sources, NULL);
    if (Error != ERROR_SUCCESS)
        return AuthzpResult(Error);
    Error = RegCreateKeyExW(Sources, pRegistration->szEventSourceName, 0, NULL, 0,
                            KEY_SET_VALUE | KEY_CREATE_SUB_KEY, NULL, &Source, &Disposition);
    if (Error == ERROR_SUCCESS && Disposition != REG_CREATED_NEW_KEY)
    {
        RegCloseKey(Source);
        Error = ERROR_OBJECT_ALREADY_EXISTS;
    }
    else if (Error == ERROR_SUCCESS)
    {
        Error = AuthzpSetText(Source, L"EventMessageFile", pRegistration->szEventMessageFile);
        if (Error == ERROR_SUCCESS)
            Error = AuthzpSetText(Source, L"ParameterMessageFile", pRegistration->szEventAccessStringsFile);
        if (Error == ERROR_SUCCESS)
            Error = AuthzpSetText(Source, L"XmlSchemaFile", pRegistration->szEventSourceXmlSchemaFile);
        if (Error == ERROR_SUCCESS)
            Error = AuthzpSetText(Source, L"ExecutableImagePath", pRegistration->szExecutableImagePath);
        if (Error == ERROR_SUCCESS)
        {
            Error = RegSetValueExW(Source, L"EventSourceFlags", 0, REG_DWORD, (const BYTE *)&pRegistration->dwFlags,
                                   sizeof(DWORD));
        }
        if (Error == ERROR_SUCCESS && pRegistration->dwObjectTypeNameCount != 0)
        {
            Error = RegCreateKeyExW(Source, L"ObjectNames", 0, NULL, 0, KEY_SET_VALUE, NULL, &Objects, NULL);
            for (Index = 0; Index < pRegistration->dwObjectTypeNameCount && Error == ERROR_SUCCESS; Index++)
            {
                Error = RegSetValueExW(Objects, pRegistration->ObjectTypeNames[Index].szObjectTypeName, 0, REG_DWORD,
                                       (const BYTE *)&pRegistration->ObjectTypeNames[Index].dwOffset, sizeof(DWORD));
            }
            if (Error == ERROR_SUCCESS || Index != 0)
                RegCloseKey(Objects);
        }
        RegCloseKey(Source);
        if (Error != ERROR_SUCCESS)
            RegDeleteTreeW(Sources, pRegistration->szEventSourceName);
    }
    RegCloseKey(Sources);
    return AuthzpResult(Error);
}

/* A source installed through this library carries EventSourceFlags, those of the system do not */
static
BOOL
AuthzpOpenInstalledSource(
    _In_ HKEY Sources,
    _In_ PCWSTR Name,
    _Out_ PHKEY Source,
    _Out_ PDWORD Flags)
{
    DWORD Size = sizeof(*Flags), Type;

    if (RegOpenKeyExW(Sources, Name, 0, KEY_READ, Source) != ERROR_SUCCESS)
        return FALSE;
    if (RegQueryValueExW(*Source, L"EventSourceFlags", NULL, &Type, (LPBYTE)Flags, &Size) == ERROR_SUCCESS &&
        Type == REG_DWORD && Size == sizeof(*Flags))
    {
        return TRUE;
    }
    RegCloseKey(*Source);
    return FALSE;
}

BOOL
WINAPI
AuthzUninstallSecurityEventSource(
    _In_ DWORD dwFlags,
    _In_ PCWSTR szEventSourceName)
{
    HKEY Sources, Source;
    DWORD Error, Flags;

    if (dwFlags != 0 || !AuthzpIsSourceName(szEventSourceName))
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    Error = RegOpenKeyExW(HKEY_LOCAL_MACHINE, SECURITY_SOURCES, 0, KEY_READ | DELETE, &Sources);
    if (Error != ERROR_SUCCESS)
        return AuthzpResult(Error);
    if (AuthzpOpenInstalledSource(Sources, szEventSourceName, &Source, &Flags))
    {
        RegCloseKey(Source);
        Error = RegDeleteTreeW(Sources, szEventSourceName);
    }
    else
    {
        Error = ERROR_FILE_NOT_FOUND;
    }
    RegCloseKey(Sources);
    return AuthzpResult(Error);
}

typedef struct _AUTHZP_TEXTS
{
    PUCHAR Buffer;
    SIZE_T Size;
    SIZE_T Used;
} AUTHZP_TEXTS, *PAUTHZP_TEXTS;

static
PWSTR
AuthzpStoreText(
    _Inout_ PAUTHZP_TEXTS Texts,
    _In_opt_ HKEY Key,
    _In_ PCWSTR Name)
{
    PWSTR Target = NULL;
    DWORD Size;

    if (Key == NULL)
        Size = (DWORD)((wcslen(Name) + 1) * sizeof(WCHAR));
    else if (RegGetValueW(Key, NULL, Name, AUTHZP_TEXT_TYPES, NULL, NULL, &Size) != ERROR_SUCCESS)
        return NULL;

    if (Texts->Used + Size <= Texts->Size)
    {
        Target = (PWSTR)(Texts->Buffer + Texts->Used);
        if (Key == NULL)
            CopyMemory(Target, Name, Size);
        else if (RegGetValueW(Key, NULL, Name, AUTHZP_TEXT_TYPES, NULL, Target, &Size) != ERROR_SUCCESS)
            Target = NULL;
    }
    Texts->Used += ALIGN_UP_BY(Size, sizeof(WCHAR));
    return Target;
}

BOOL
WINAPI
AuthzEnumerateSecurityEventSources(
    _In_ DWORD dwFlags,
    _Out_writes_bytes_opt_(*pdwLength) PAUTHZ_SOURCE_SCHEMA_REGISTRATION Buffer,
    _Out_ PDWORD pdwCount,
    _Inout_ PDWORD pdwLength)
{
    AUTHZP_TEXTS Texts = {(PUCHAR)Buffer, 0, 0};
    AUTHZ_SOURCE_SCHEMA_REGISTRATION Entry;
    WCHAR Name[MAX_PATH];
    HKEY Sources, Source;
    DWORD Pass, Index, Count = 0, Found, Size, Error;

    if (dwFlags != 0 || pdwCount == NULL || pdwLength == NULL)
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    if (Buffer != NULL)
        Texts.Size = *pdwLength;
    Error = RegOpenKeyExW(HKEY_LOCAL_MACHINE, SECURITY_SOURCES, 0, KEY_READ, &Sources);
    if (Error != ERROR_SUCCESS)
        return AuthzpResult(Error);

    for (Pass = 0; Pass < 2 && Error == ERROR_SUCCESS; Pass++)
    {
        Texts.Used = Count * sizeof(Entry);
        Found = 0;
        for (Index = 0;; Index++)
        {
            Size = RTL_NUMBER_OF(Name);
            Error = RegEnumKeyExW(Sources, Index, Name, &Size, NULL, NULL, NULL, NULL);
            if (Error == ERROR_NO_MORE_ITEMS)
            {
                Error = ERROR_SUCCESS;
                break;
            }
            if (Error != ERROR_SUCCESS)
                break;
            ZeroMemory(&Entry, sizeof(Entry));
            if (!AuthzpOpenInstalledSource(Sources, Name, &Source, &Entry.dwFlags))
                continue;
            if (Pass != 0 && Found < Count)
            {
                Entry.szEventSourceName = AuthzpStoreText(&Texts, NULL, Name);
                Entry.szEventMessageFile = AuthzpStoreText(&Texts, Source, L"EventMessageFile");
                Entry.szEventSourceXmlSchemaFile = AuthzpStoreText(&Texts, Source, L"XmlSchemaFile");
                Entry.szEventAccessStringsFile = AuthzpStoreText(&Texts, Source, L"ParameterMessageFile");
                Entry.szExecutableImagePath = AuthzpStoreText(&Texts, Source, L"ExecutableImagePath");
                if ((Found + 1) * sizeof(Entry) <= Texts.Size)
                    CopyMemory(&Buffer[Found], &Entry, sizeof(Entry));
            }
            RegCloseKey(Source);
            Found++;
        }
        if (Pass == 0)
            Count = Found;
        else
            Count = min(Count, Found);
    }
    RegCloseKey(Sources);
    if (Error != ERROR_SUCCESS)
        return AuthzpResult(Error);

    *pdwCount = Count;
    *pdwLength = (DWORD)Texts.Used;
    return AuthzpResult(Texts.Used > Texts.Size ? ERROR_INSUFFICIENT_BUFFER : ERROR_SUCCESS);
}

/* TODO: the four functions below need an audit writer in the local security authority */
BOOL
WINAPI
AuthzRegisterSecurityEventSource(
    _In_ DWORD dwFlags,
    _In_ PCWSTR szEventSourceName,
    _Out_ PAUTHZ_SECURITY_EVENT_PROVIDER_HANDLE phEventProvider)
{
    if (dwFlags != 0 || !AuthzpIsSourceName(szEventSourceName) || phEventProvider == NULL)
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    *phEventProvider = NULL;
    return AuthzpResult(ERROR_CALL_NOT_IMPLEMENTED);
}

BOOL
WINAPI
AuthzUnregisterSecurityEventSource(
    _In_ DWORD dwFlags,
    _Inout_ PAUTHZ_SECURITY_EVENT_PROVIDER_HANDLE phEventProvider)
{
    return AuthzpResult(ERROR_INVALID_PARAMETER);
}

BOOL
WINAPIV
AuthzReportSecurityEvent(
    _In_ DWORD dwFlags,
    _In_ AUTHZ_SECURITY_EVENT_PROVIDER_HANDLE hEventProvider,
    _In_ DWORD dwAuditId,
    _In_opt_ PSID pUserSid,
    _In_ DWORD dwCount,
    ...)
{
    return AuthzpResult(ERROR_INVALID_PARAMETER);
}

BOOL
WINAPI
AuthzReportSecurityEventFromParams(
    _In_ DWORD dwFlags,
    _In_ AUTHZ_SECURITY_EVENT_PROVIDER_HANDLE hEventProvider,
    _In_ DWORD dwAuditId,
    _In_opt_ PSID pUserSid,
    _In_ PAUDIT_PARAMS pParams)
{
    return AuthzpResult(ERROR_INVALID_PARAMETER);
}

/* TODO: the remote authorization protocol [MS-RAA] is not implemented */
BOOL
WINAPI
AuthzInitializeRemoteResourceManager(
    _In_ PAUTHZ_RPC_INIT_INFO_CLIENT pRpcInitInfo,
    _Out_ PAUTHZ_RESOURCE_MANAGER_HANDLE phAuthzResourceManager)
{
    if (pRpcInitInfo == NULL || phAuthzResourceManager == NULL)
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    *phAuthzResourceManager = NULL;
    return AuthzpResult(ERROR_NOT_SUPPORTED);
}

BOOL
WINAPI
DllMain(
    _In_ HINSTANCE hinstDLL,
    _In_ DWORD dwReason,
    _In_ LPVOID lpvReserved)
{
    if (dwReason == DLL_PROCESS_ATTACH)
        DisableThreadLibraryCalls(hinstDLL);
    return TRUE;
}
