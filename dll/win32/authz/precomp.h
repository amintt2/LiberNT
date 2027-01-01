#ifndef __AUTHZ_PRECOMP_H
#define __AUTHZ_PRECOMP_H

#define _AUTHZ_

#include <stdarg.h>

#define WIN32_NO_STATUS
#define _INC_WINDOWS
#define COM_NO_WINDOWS_H

#include <windef.h>
#include <winbase.h>
#include <winreg.h>
#define NTOS_MODE_USER
#include <ndk/rtlfuncs.h>
#include <ndk/sefuncs.h>
#include <ntsecapi.h>

#include <authz.h>

#if DBG

#define RESMAN_TAG  0x89ABCDEF
#define CLIENTCTX_TAG  0x789ABCDE
#define VALIDATE_RESMAN_HANDLE(handle) ASSERT(((PAUTHZ_RESMAN)handle)->Tag == RESMAN_TAG)
#define VALIDATE_CLIENTCTX_HANDLE(handle) ASSERT(((PAUTHZ_CLIENT_CONTEXT)handle)->Tag == CLIENTCTX_TAG)

#else

#define VALIDATE_RESMAN_HANDLE(handle)
#define VALIDATE_CLIENTCTX_HANDLE(handle)

#endif

typedef struct _AUTHZ_RESMAN
{
#if DBG
    DWORD Tag;
#endif

    PFN_AUTHZ_DYNAMIC_ACCESS_CHECK pfnAccessCheck;
    PFN_AUTHZ_COMPUTE_DYNAMIC_GROUPS pfnComputeDynamicGroups;
    PFN_AUTHZ_FREE_DYNAMIC_GROUPS pfnFreeDynamicGroups;
    PFN_AUTHZ_GET_CENTRAL_ACCESS_POLICY pfnGetCentralAccessPolicy;
    PFN_AUTHZ_FREE_CENTRAL_ACCESS_POLICY pfnFreeCentralAccessPolicy;

    DWORD flags;
    PSID UserSid;
    LUID AuthenticationId;

    WCHAR ResourceManagerName[1];
} AUTHZ_RESMAN, *PAUTHZ_RESMAN;

typedef struct _AUTHZP_SIDS
{
    ULONG Count;
    PSID_AND_ATTRIBUTES Items;
} AUTHZP_SIDS, *PAUTHZP_SIDS;

/* A number (the version of an FQBN), or Length bytes at Data: text without its end, octets or a SID */
typedef struct _AUTHZP_VALUE
{
    ULONG64 Integer;
    PVOID Data;
    ULONG Length;
} AUTHZP_VALUE, *PAUTHZP_VALUE;

typedef struct _AUTHZP_ATTRIBUTE
{
    PWSTR Name;
    USHORT ValueType;
    ULONG Flags;
    ULONG ValueCount;
    PAUTHZP_VALUE Values;
} AUTHZP_ATTRIBUTE, *PAUTHZP_ATTRIBUTE;

typedef struct _AUTHZP_ATTRIBUTES
{
    ULONG Count;
    PAUTHZP_ATTRIBUTE Items;
} AUTHZP_ATTRIBUTES, *PAUTHZP_ATTRIBUTES;

typedef struct _AUTHZ_CLIENT_CONTEXT
{
#if DBG
    DWORD Tag;
#endif

    PSID UserSid;
    DWORD UserAttributes;

    AUTHZP_SIDS Groups;
    AUTHZP_SIDS RestrictedSids;
    AUTHZP_SIDS DeviceSids;
    AUTHZP_SIDS CapabilitySids;
    PSID AppContainerSid;

    AUTHZP_ATTRIBUTES LocalAttributes;
    BOOL LocalAttributesUnknown;
    AUTHZP_ATTRIBUTES UserClaims;
    AUTHZP_ATTRIBUTES DeviceClaims;

    PTOKEN_PRIVILEGES Privileges;

    AUTHZ_RESOURCE_MANAGER_HANDLE AuthzResourceManager;
    LUID Luid;
    LARGE_INTEGER ExpirationTime;
    AUTHZ_CLIENT_CONTEXT_HANDLE ServerContext;
    PVOID DynamicGroupArgs;
} AUTHZ_CLIENT_CONTEXT, *PAUTHZ_CLIENT_CONTEXT;

typedef struct _AUTHZP_AUDIT_EVENT
{
    DWORD Flags;
    PCWSTR Strings[5];
} AUTHZP_AUDIT_EVENT, *PAUTHZP_AUDIT_EVENT;

/* access.c */

DWORD
AuthzpCheckAccess(
    _In_ PAUTHZ_CLIENT_CONTEXT Context,
    _In_ PAUTHZ_ACCESS_REQUEST Request,
    _In_ PSECURITY_DESCRIPTOR SecurityDescriptor,
    _In_reads_opt_(OptionalCount) PSECURITY_DESCRIPTOR *OptionalDescriptors,
    _In_ DWORD OptionalCount,
    _In_opt_ PAUTHZP_AUDIT_EVENT AuditEvent,
    _Inout_ PAUTHZ_ACCESS_REPLY Reply);

DWORD
AuthzpAuditObject(
    _In_ PAUTHZ_CLIENT_CONTEXT Context,
    _In_ PAUTHZ_ACCESS_REQUEST Request,
    _In_opt_ PAUTHZP_AUDIT_EVENT AuditEvent,
    _In_ PSECURITY_DESCRIPTOR SecurityDescriptor,
    _In_reads_opt_(OptionalCount) PSECURITY_DESCRIPTOR *OptionalDescriptors,
    _In_ DWORD OptionalCount,
    _Inout_ PAUTHZ_ACCESS_REPLY Reply);

DWORD
AuthzpEvaluateSacl(
    _In_ PAUTHZ_CLIENT_CONTEXT Context,
    _In_ PAUTHZ_ACCESS_REQUEST Request,
    _In_opt_ PACL Sacl,
    _In_ ACCESS_MASK Access,
    _In_ BOOL Granted,
    _Out_ PBOOL GenerateAudit);

#endif /* __AUTHZ_PRECOMP_H */
