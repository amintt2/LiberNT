/*
 * PROJECT:     LiberNT Authorization Framework
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Client contexts: who asks for access
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#include <lmcons.h>
#include <lmaccess.h>
#include <lmapibuf.h>
#include <lmerr.h>
#include <sddl.h>

#define NDEBUG
#include <debug.h>

#define GROUP_ATTRIBUTES (SE_GROUP_MANDATORY | SE_GROUP_ENABLED_BY_DEFAULT | SE_GROUP_ENABLED)

static
BOOL
AuthzpResult(
    _In_ DWORD Error)
{
    if (Error != ERROR_SUCCESS)
        SetLastError(Error);
    return Error == ERROR_SUCCESS;
}

/* LISTS **********************************************************************/

static
PSID
AuthzpCopySid(
    _In_ PSID Sid)
{
    DWORD Length = GetLengthSid(Sid);
    PSID Copy = LocalAlloc(LMEM_FIXED, Length);

    if (Copy != NULL)
        CopyMemory(Copy, Sid, Length);
    return Copy;
}

static
VOID
AuthzpFreeSids(
    _Inout_ PAUTHZP_SIDS List)
{
    ULONG Index;

    for (Index = 0; Index < List->Count; Index++)
        LocalFree(List->Items[Index].Sid);
    LocalFree(List->Items);
    ZeroMemory(List, sizeof(*List));
}

static
DWORD
AuthzpAppendSids(
    _Inout_ PAUTHZP_SIDS List,
    _In_reads_opt_(Count) PSID_AND_ATTRIBUTES Sids,
    _In_ ULONG Count)
{
    PSID_AND_ATTRIBUTES Items;
    ULONG Index;

    if (Count == 0)
        return ERROR_SUCCESS;
    if (Sids == NULL || Count > MAXLONG / sizeof(*Items) - List->Count)
        return ERROR_INVALID_PARAMETER;
    for (Index = 0; Index < Count; Index++)
    {
        if (Sids[Index].Sid == NULL || !IsValidSid(Sids[Index].Sid))
            return ERROR_INVALID_SID;
    }

    Items = LocalAlloc(LMEM_FIXED, (List->Count + Count) * sizeof(*Items));
    if (Items == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;
    if (List->Count != 0)
        CopyMemory(Items, List->Items, List->Count * sizeof(*Items));
    LocalFree(List->Items);
    List->Items = Items;

    for (Index = 0; Index < Count; Index++)
    {
        Items[List->Count].Sid = AuthzpCopySid(Sids[Index].Sid);
        if (Items[List->Count].Sid == NULL)
            return ERROR_NOT_ENOUGH_MEMORY;
        Items[List->Count].Attributes = Sids[Index].Attributes;
        List->Count++;
    }
    return ERROR_SUCCESS;
}

static
VOID
AuthzpFreeAttribute(
    _Inout_ PAUTHZP_ATTRIBUTE Attribute)
{
    ULONG Index;

    for (Index = 0; Index < Attribute->ValueCount; Index++)
        LocalFree(Attribute->Values[Index].Data);
    LocalFree(Attribute->Values);
    LocalFree(Attribute->Name);
    ZeroMemory(Attribute, sizeof(*Attribute));
}

static
VOID
AuthzpFreeAttributes(
    _Inout_ PAUTHZP_ATTRIBUTES List)
{
    ULONG Index;

    for (Index = 0; Index < List->Count; Index++)
        AuthzpFreeAttribute(&List->Items[Index]);
    LocalFree(List->Items);
    ZeroMemory(List, sizeof(*List));
}

static
DWORD
AuthzpCopyValue(
    _In_ USHORT Type,
    _In_ const AUTHZP_VALUE *Source,
    _Out_ PAUTHZP_VALUE Value)
{
    ULONG End = (Type == AUTHZ_SECURITY_ATTRIBUTE_TYPE_STRING || Type == AUTHZ_SECURITY_ATTRIBUTE_TYPE_FQBN)
                    ? sizeof(WCHAR) : 0;

    *Value = *Source;
    Value->Data = NULL;
    if (Source->Data == NULL)
        return ERROR_SUCCESS;
    if (Source->Length > MAXLONG)
        return ERROR_INVALID_PARAMETER;
    Value->Data = LocalAlloc(LPTR, Source->Length + End);
    if (Value->Data == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;
    CopyMemory(Value->Data, Source->Data, Source->Length);
    return ERROR_SUCCESS;
}

static
BOOL
AuthzpSameValue(
    _In_ PAUTHZP_ATTRIBUTE Attribute,
    _In_ const AUTHZP_VALUE *Left,
    _In_ const AUTHZP_VALUE *Right)
{
    if (Left->Integer != Right->Integer || Left->Length != Right->Length)
        return FALSE;
    if (Left->Length == 0)
        return TRUE;
    if (Attribute->ValueType == AUTHZ_SECURITY_ATTRIBUTE_TYPE_STRING ||
        Attribute->ValueType == AUTHZ_SECURITY_ATTRIBUTE_TYPE_FQBN)
    {
        return RtlCompareUnicodeStrings(Left->Data, Left->Length / sizeof(WCHAR), Right->Data,
                                        Right->Length / sizeof(WCHAR),
                                        !(Attribute->Flags & AUTHZ_SECURITY_ATTRIBUTE_VALUE_CASE_SENSITIVE)) == 0;
    }
    return RtlEqualMemory(Left->Data, Right->Data, Left->Length);
}

static
ULONG
AuthzpFindValue(
    _In_ PAUTHZP_ATTRIBUTE Attribute,
    _In_ const AUTHZP_VALUE *Value)
{
    ULONG Index;

    for (Index = 0; Index < Attribute->ValueCount; Index++)
    {
        if (AuthzpSameValue(Attribute, &Attribute->Values[Index], Value))
            break;
    }
    return Index;
}

static
DWORD
AuthzpAddValue(
    _Inout_ PAUTHZP_ATTRIBUTE Attribute,
    _In_ const AUTHZP_VALUE *Value)
{
    PAUTHZP_VALUE Values;
    DWORD Error;

    if (AuthzpFindValue(Attribute, Value) != Attribute->ValueCount)
        return ERROR_ALREADY_EXISTS;
    if (Attribute->ValueCount >= MAXLONG / sizeof(*Values) - 1)
        return ERROR_INVALID_PARAMETER;
    Values = LocalAlloc(LMEM_FIXED, (Attribute->ValueCount + 1) * sizeof(*Values));
    if (Values == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;
    Error = AuthzpCopyValue(Attribute->ValueType, Value, &Values[Attribute->ValueCount]);
    if (Error != ERROR_SUCCESS)
    {
        LocalFree(Values);
        return Error;
    }
    if (Attribute->ValueCount != 0)
        CopyMemory(Values, Attribute->Values, Attribute->ValueCount * sizeof(*Values));
    LocalFree(Attribute->Values);
    Attribute->Values = Values;
    Attribute->ValueCount++;
    return ERROR_SUCCESS;
}

static
DWORD
AuthzpNewAttribute(
    _Inout_ PAUTHZP_ATTRIBUTES List,
    _In_ PCWSTR Name,
    _In_ USHORT ValueType,
    _In_ ULONG Flags,
    _Outptr_ PAUTHZP_ATTRIBUTE *Attribute)
{
    PAUTHZP_ATTRIBUTE Items;
    SIZE_T Size = (wcslen(Name) + 1) * sizeof(WCHAR);

    *Attribute = NULL;
    if (List->Count >= MAXLONG / sizeof(*Items) - 1)
        return ERROR_INVALID_PARAMETER;
    Items = LocalAlloc(LPTR, (List->Count + 1) * sizeof(*Items));
    if (Items == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;
    Items[List->Count].Name = LocalAlloc(LMEM_FIXED, Size);
    if (Items[List->Count].Name == NULL)
    {
        LocalFree(Items);
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    CopyMemory(Items[List->Count].Name, Name, Size);
    Items[List->Count].ValueType = ValueType;
    Items[List->Count].Flags = Flags;
    if (List->Count != 0)
        CopyMemory(Items, List->Items, List->Count * sizeof(*Items));
    LocalFree(List->Items);
    List->Items = Items;
    *Attribute = &Items[List->Count++];
    return ERROR_SUCCESS;
}

static
DWORD
AuthzpCopyAttributes(
    _Inout_ PAUTHZP_ATTRIBUTES List,
    _In_ PAUTHZP_ATTRIBUTES Source)
{
    PAUTHZP_ATTRIBUTE Attribute;
    ULONG Index, Value;
    DWORD Error;

    for (Index = 0; Index < Source->Count; Index++)
    {
        Error = AuthzpNewAttribute(List, Source->Items[Index].Name, Source->Items[Index].ValueType,
                                   Source->Items[Index].Flags, &Attribute);
        for (Value = 0; Value < Source->Items[Index].ValueCount && Error == ERROR_SUCCESS; Value++)
            Error = AuthzpAddValue(Attribute, &Source->Items[Index].Values[Value]);
        if (Error != ERROR_SUCCESS)
            return Error;
    }
    return ERROR_SUCCESS;
}

/* The claims of a token have the same layout as those of authz.h */
C_ASSERT(sizeof(AUTHZ_SECURITY_ATTRIBUTE_V1) == sizeof(CLAIM_SECURITY_ATTRIBUTE_V1));
C_ASSERT(FIELD_OFFSET(AUTHZ_SECURITY_ATTRIBUTE_V1, Values) == FIELD_OFFSET(CLAIM_SECURITY_ATTRIBUTE_V1, Values));
C_ASSERT(sizeof(AUTHZ_SECURITY_ATTRIBUTES_INFORMATION) == sizeof(CLAIM_SECURITY_ATTRIBUTES_INFORMATION));

static
DWORD
AuthzpReadValue(
    _In_ PAUTHZ_SECURITY_ATTRIBUTE_V1 Source,
    _In_ ULONG Index,
    _Out_ PAUTHZP_VALUE Value)
{
    ZeroMemory(Value, sizeof(*Value));
    if (Source->Values.pInt64 == NULL)
        return ERROR_INVALID_PARAMETER;

    switch (Source->ValueType)
    {
        case AUTHZ_SECURITY_ATTRIBUTE_TYPE_BOOLEAN:
            if (Source->Values.pUint64[Index] > 1)
                return ERROR_INVALID_PARAMETER;
        case AUTHZ_SECURITY_ATTRIBUTE_TYPE_INT64:
        case AUTHZ_SECURITY_ATTRIBUTE_TYPE_UINT64:
            Value->Integer = Source->Values.pUint64[Index];
            return ERROR_SUCCESS;

        case AUTHZ_SECURITY_ATTRIBUTE_TYPE_STRING:
            Value->Data = Source->Values.ppString[Index];
            break;

        case AUTHZ_SECURITY_ATTRIBUTE_TYPE_FQBN:
            Value->Integer = Source->Values.pFqbn[Index].Version;
            Value->Data = Source->Values.pFqbn[Index].pName;
            break;

        case AUTHZ_SECURITY_ATTRIBUTE_TYPE_SID:
        case AUTHZ_SECURITY_ATTRIBUTE_TYPE_OCTET_STRING:
            Value->Data = Source->Values.pOctetString[Index].pValue;
            Value->Length = Source->Values.pOctetString[Index].ValueLength;
            if ((Value->Data == NULL && Value->Length != 0) ||
                (Source->ValueType == AUTHZ_SECURITY_ATTRIBUTE_TYPE_SID &&
                 (Value->Length < (ULONG)FIELD_OFFSET(SID, SubAuthority) || !IsValidSid(Value->Data) ||
                  GetLengthSid(Value->Data) != Value->Length)))
            {
                return ERROR_INVALID_PARAMETER;
            }
            return ERROR_SUCCESS;

        default:
            return ERROR_INVALID_PARAMETER;
    }

    if (Value->Data == NULL || wcslen(Value->Data) > MAXLONG / sizeof(WCHAR))
        return ERROR_INVALID_PARAMETER;
    Value->Length = (ULONG)(wcslen(Value->Data) * sizeof(WCHAR));
    return ERROR_SUCCESS;
}

static
VOID
AuthzpRemoveAttribute(
    _Inout_ PAUTHZP_ATTRIBUTES List,
    _In_ PAUTHZP_ATTRIBUTE Attribute)
{
    AuthzpFreeAttribute(Attribute);
    *Attribute = List->Items[--List->Count];
}

static
DWORD
AuthzpModifyAttribute(
    _Inout_ PAUTHZP_ATTRIBUTES List,
    _In_ AUTHZ_SECURITY_ATTRIBUTE_OPERATION Operation,
    _In_ PAUTHZ_SECURITY_ATTRIBUTE_V1 Source)
{
    PAUTHZP_ATTRIBUTE Attribute = NULL;
    AUTHZP_VALUE Value;
    ULONG Index, Found;
    DWORD Error;

    if (Operation == AUTHZ_SECURITY_ATTRIBUTE_OPERATION_NONE)
        return ERROR_SUCCESS;
    if (Source->pName == NULL || Source->pName[0] == UNICODE_NULL ||
        (Source->Flags & ~(CLAIM_SECURITY_ATTRIBUTE_VALID_FLAGS | CLAIM_SECURITY_ATTRIBUTE_CUSTOM_FLAGS)))
    {
        return ERROR_INVALID_PARAMETER;
    }

    for (Index = 0; Index < List->Count && Attribute == NULL; Index++)
    {
        if (_wcsicmp(List->Items[Index].Name, Source->pName) == 0)
            Attribute = &List->Items[Index];
    }

    switch (Operation)
    {
        case AUTHZ_SECURITY_ATTRIBUTE_OPERATION_DELETE:
            if (Attribute == NULL)
                return ERROR_NOT_FOUND;
            if (Source->ValueCount == 0)
            {
                AuthzpRemoveAttribute(List, Attribute);
                return ERROR_SUCCESS;
            }
            if (Attribute->ValueType != Source->ValueType)
                return ERROR_INVALID_PARAMETER;
            for (Index = 0; Index < Source->ValueCount; Index++)
            {
                Error = AuthzpReadValue(Source, Index, &Value);
                if (Error != ERROR_SUCCESS)
                    return Error;
                Found = AuthzpFindValue(Attribute, &Value);
                if (Found == Attribute->ValueCount)
                    return ERROR_NOT_FOUND;
                LocalFree(Attribute->Values[Found].Data);
                Attribute->Values[Found] = Attribute->Values[--Attribute->ValueCount];
            }
            if (Attribute->ValueCount == 0)
                AuthzpRemoveAttribute(List, Attribute);
            return ERROR_SUCCESS;

        case AUTHZ_SECURITY_ATTRIBUTE_OPERATION_REPLACE:
            if (Attribute != NULL)
                AuthzpRemoveAttribute(List, Attribute);
            Attribute = NULL;
            if (Source->ValueCount == 0)
                return ERROR_SUCCESS;
            break;

        case AUTHZ_SECURITY_ATTRIBUTE_OPERATION_ADD:
            if (Source->ValueCount == 0 || (Attribute != NULL && Attribute->ValueType != Source->ValueType))
                return ERROR_INVALID_PARAMETER;
            break;

        default:
            return ERROR_INVALID_PARAMETER;
    }

    if (Attribute == NULL)
    {
        Error = AuthzpNewAttribute(List, Source->pName, Source->ValueType, Source->Flags, &Attribute);
        if (Error != ERROR_SUCCESS)
            return Error;
    }
    for (Index = 0; Index < Source->ValueCount; Index++)
    {
        Error = AuthzpReadValue(Source, Index, &Value);
        if (Error == ERROR_SUCCESS)
            Error = AuthzpAddValue(Attribute, &Value);
        if (Error != ERROR_SUCCESS)
            return Error;
    }
    return ERROR_SUCCESS;
}

/* All operations take effect, or none */
static
DWORD
AuthzpModifyAttributes(
    _Inout_ PAUTHZP_ATTRIBUTES List,
    _In_ PAUTHZ_SECURITY_ATTRIBUTE_OPERATION Operations,
    _In_opt_ PAUTHZ_SECURITY_ATTRIBUTES_INFORMATION Information)
{
    ULONG Count = Information != NULL ? Information->AttributeCount : 0, Index;
    AUTHZP_ATTRIBUTES New = {0, NULL};
    DWORD Error = ERROR_SUCCESS;
    BOOL ReplaceAll;

    if (Operations == NULL ||
        (Information != NULL && Information->Version != AUTHZ_SECURITY_ATTRIBUTES_INFORMATION_VERSION_V1) ||
        (Count != 0 && Information->Attribute.pAttributeV1 == NULL))
    {
        return ERROR_INVALID_PARAMETER;
    }

    ReplaceAll = Operations[0] == AUTHZ_SECURITY_ATTRIBUTE_OPERATION_REPLACE_ALL;
    if (!ReplaceAll)
    {
        if (Information == NULL)
            return ERROR_INVALID_PARAMETER;
        Error = AuthzpCopyAttributes(&New, List);
    }
    for (Index = 0; Index < Count && Error == ERROR_SUCCESS; Index++)
    {
        Error = AuthzpModifyAttribute(&New,
                                      ReplaceAll ? AUTHZ_SECURITY_ATTRIBUTE_OPERATION_ADD : Operations[Index],
                                      &Information->Attribute.pAttributeV1[Index]);
    }
    if (Error != ERROR_SUCCESS)
    {
        AuthzpFreeAttributes(&New);
        return Error;
    }
    AuthzpFreeAttributes(List);
    *List = New;
    return ERROR_SUCCESS;
}

/* CONTEXTS *******************************************************************/

static
VOID
AuthzpFreeContext(
    _In_ PAUTHZ_CLIENT_CONTEXT Context)
{
    AuthzpFreeSids(&Context->Groups);
    AuthzpFreeSids(&Context->RestrictedSids);
    AuthzpFreeSids(&Context->DeviceSids);
    AuthzpFreeSids(&Context->CapabilitySids);
    AuthzpFreeAttributes(&Context->LocalAttributes);
    AuthzpFreeAttributes(&Context->UserClaims);
    AuthzpFreeAttributes(&Context->DeviceClaims);
    LocalFree(Context->Privileges);
    LocalFree(Context->AppContainerSid);
    LocalFree(Context->UserSid);
    LocalFree(Context);
}

static
PAUTHZ_CLIENT_CONTEXT
AuthzpNewContext(
    _In_opt_ AUTHZ_RESOURCE_MANAGER_HANDLE Manager,
    _In_opt_ PLARGE_INTEGER ExpirationTime,
    _In_ LUID Identifier,
    _In_opt_ PVOID DynamicGroupArgs)
{
    PAUTHZ_CLIENT_CONTEXT Context = LocalAlloc(LPTR, sizeof(*Context));

    if (Context == NULL)
        return NULL;
#if DBG
    Context->Tag = CLIENTCTX_TAG;
#endif
    Context->AuthzResourceManager = Manager;
    Context->Luid = Identifier;
    Context->ExpirationTime.QuadPart = ExpirationTime != NULL ? ExpirationTime->QuadPart : MAXLONGLONG;
    Context->DynamicGroupArgs = DynamicGroupArgs;
    return Context;
}

static
DWORD
AuthzpCopyPrivileges(
    _Inout_ PAUTHZ_CLIENT_CONTEXT Context,
    _In_opt_ PTOKEN_PRIVILEGES Source)
{
    SIZE_T Size;

    if (Source == NULL)
        return ERROR_SUCCESS;
    Size = FIELD_OFFSET(TOKEN_PRIVILEGES, Privileges) + Source->PrivilegeCount * sizeof(LUID_AND_ATTRIBUTES);
    Context->Privileges = LocalAlloc(LMEM_FIXED, Size);
    if (Context->Privileges == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;
    CopyMemory(Context->Privileges, Source, Size);
    return ERROR_SUCCESS;
}

static
DWORD
AuthzpCopyContext(
    _In_ PAUTHZ_CLIENT_CONTEXT Source,
    _In_ PLARGE_INTEGER ExpirationTime,
    _In_ LUID Identifier,
    _In_opt_ PVOID DynamicGroupArgs,
    _Outptr_ PAUTHZ_CLIENT_CONTEXT *NewContext)
{
    PAUTHZ_CLIENT_CONTEXT Context;
    DWORD Error;

    *NewContext = NULL;
    Context = AuthzpNewContext(Source->AuthzResourceManager, ExpirationTime, Identifier, DynamicGroupArgs);
    if (Context == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;

    Error = ERROR_NOT_ENOUGH_MEMORY;
    Context->UserAttributes = Source->UserAttributes;
    Context->ServerContext = Source->ServerContext;
    Context->UserSid = AuthzpCopySid(Source->UserSid);
    if (Source->AppContainerSid != NULL)
        Context->AppContainerSid = AuthzpCopySid(Source->AppContainerSid);
    if (Context->UserSid != NULL && (Source->AppContainerSid == NULL || Context->AppContainerSid != NULL))
        Error = AuthzpAppendSids(&Context->Groups, Source->Groups.Items, Source->Groups.Count);
    if (Error == ERROR_SUCCESS)
        Error = AuthzpAppendSids(&Context->RestrictedSids, Source->RestrictedSids.Items, Source->RestrictedSids.Count);
    if (Error == ERROR_SUCCESS)
        Error = AuthzpAppendSids(&Context->DeviceSids, Source->DeviceSids.Items, Source->DeviceSids.Count);
    if (Error == ERROR_SUCCESS)
        Error = AuthzpAppendSids(&Context->CapabilitySids, Source->CapabilitySids.Items, Source->CapabilitySids.Count);
    if (Error == ERROR_SUCCESS)
        Error = AuthzpCopyAttributes(&Context->LocalAttributes, &Source->LocalAttributes);
    Context->LocalAttributesUnknown = Source->LocalAttributesUnknown;
    if (Error == ERROR_SUCCESS)
        Error = AuthzpCopyAttributes(&Context->UserClaims, &Source->UserClaims);
    if (Error == ERROR_SUCCESS)
        Error = AuthzpCopyAttributes(&Context->DeviceClaims, &Source->DeviceClaims);
    if (Error == ERROR_SUCCESS)
        Error = AuthzpCopyPrivileges(Context, Source->Privileges);

    if (Error != ERROR_SUCCESS)
    {
        AuthzpFreeContext(Context);
        return Error;
    }
    *NewContext = Context;
    return ERROR_SUCCESS;
}

static
DWORD
AuthzpComputeDynamicGroups(
    _Inout_ PAUTHZ_CLIENT_CONTEXT Context)
{
    PAUTHZ_RESMAN Manager = (PAUTHZ_RESMAN)Context->AuthzResourceManager;
    PSID_AND_ATTRIBUTES Sids = NULL, RestrictedSids = NULL;
    DWORD Count = 0, RestrictedCount = 0, Error;

    if (Manager == NULL || Manager->pfnComputeDynamicGroups == NULL || Context->DynamicGroupArgs == NULL)
        return ERROR_SUCCESS;

    SetLastError(ERROR_SUCCESS);
    if (!Manager->pfnComputeDynamicGroups((AUTHZ_CLIENT_CONTEXT_HANDLE)Context, Context->DynamicGroupArgs,
                                          &Sids, &Count, &RestrictedSids, &RestrictedCount))
    {
        Error = GetLastError();
        return Error != ERROR_SUCCESS ? Error : ERROR_INVALID_FUNCTION;
    }

    Error = AuthzpAppendSids(&Context->Groups, Sids, Count);
    if (Error == ERROR_SUCCESS)
        Error = AuthzpAppendSids(&Context->RestrictedSids, RestrictedSids, RestrictedCount);
    if (Manager->pfnFreeDynamicGroups != NULL)
    {
        if (Sids != NULL)
            Manager->pfnFreeDynamicGroups(Sids);
        if (RestrictedSids != NULL)
            Manager->pfnFreeDynamicGroups(RestrictedSids);
    }
    return Error;
}

static
BOOL
AuthzpFinishContext(
    _In_ PAUTHZ_CLIENT_CONTEXT Context,
    _In_ DWORD Error,
    _Out_ PAUTHZ_CLIENT_CONTEXT_HANDLE NewContext)
{
    if (Error == ERROR_SUCCESS)
        Error = AuthzpComputeDynamicGroups(Context);
    if (Error == ERROR_SUCCESS)
        *NewContext = (AUTHZ_CLIENT_CONTEXT_HANDLE)Context;
    else
        AuthzpFreeContext(Context);
    return AuthzpResult(Error);
}

/* TOKENS *********************************************************************/

static
DWORD
AuthzpQueryToken(
    _In_ HANDLE Token,
    _In_ TOKEN_INFORMATION_CLASS Class,
    _Outptr_result_maybenull_ PVOID *Buffer)
{
    DWORD Size = 0, Error;

    *Buffer = NULL;
    if (GetTokenInformation(Token, Class, NULL, 0, &Size))
        return ERROR_SUCCESS;
    Error = GetLastError();
    while (Error == ERROR_INSUFFICIENT_BUFFER || Error == ERROR_BAD_LENGTH)
    {
        if (Size == 0)
            return Error;
        *Buffer = LocalAlloc(LMEM_FIXED, Size);
        if (*Buffer == NULL)
            return ERROR_NOT_ENOUGH_MEMORY;
        if (GetTokenInformation(Token, Class, *Buffer, Size, &Size))
            return ERROR_SUCCESS;
        Error = GetLastError();
        LocalFree(*Buffer);
        *Buffer = NULL;
        if (Error == ERROR_BAD_LENGTH)
            break;
    }
    return Error;
}

static
DWORD
AuthzpCopyTokenGroups(
    _In_ HANDLE Token,
    _In_ TOKEN_INFORMATION_CLASS Class,
    _Inout_ PAUTHZP_SIDS List)
{
    PTOKEN_GROUPS Groups;
    DWORD Error = AuthzpQueryToken(Token, Class, (PVOID *)&Groups);

    if (Error == ERROR_SUCCESS && Groups != NULL)
        Error = AuthzpAppendSids(List, Groups->Groups, Groups->GroupCount);
    LocalFree(Groups);
    return Error;
}

static
DWORD
AuthzpCopyTokenClaims(
    _In_ HANDLE Token,
    _In_ TOKEN_INFORMATION_CLASS Class,
    _Inout_ PAUTHZP_ATTRIBUTES List)
{
    AUTHZ_SECURITY_ATTRIBUTE_OPERATION Operation = AUTHZ_SECURITY_ATTRIBUTE_OPERATION_REPLACE_ALL;
    PAUTHZ_SECURITY_ATTRIBUTES_INFORMATION Claims;
    DWORD Error = AuthzpQueryToken(Token, Class, (PVOID *)&Claims);

    if (Error == ERROR_SUCCESS && Claims != NULL && Claims->AttributeCount != 0)
        Error = AuthzpModifyAttributes(List, &Operation, Claims);
    LocalFree(Claims);
    return Error;
}

/* The kernel counts the text of TokenSecurityAttributes, the claims of winnt.h end with a zero */
typedef struct _AUTHZP_TOKEN_ATTRIBUTE
{
    UNICODE_STRING Name;
    USHORT ValueType;
    USHORT Reserved;
    ULONG Flags;
    ULONG ValueCount;
    PVOID Values;
} AUTHZP_TOKEN_ATTRIBUTE, *PAUTHZP_TOKEN_ATTRIBUTE;

typedef struct _AUTHZP_TOKEN_ATTRIBUTES
{
    USHORT Version;
    USHORT Reserved;
    ULONG AttributeCount;
    PAUTHZP_TOKEN_ATTRIBUTE Attributes;
} AUTHZP_TOKEN_ATTRIBUTES, *PAUTHZP_TOKEN_ATTRIBUTES;

typedef struct _AUTHZP_TOKEN_FQBN
{
    ULONG64 Version;
    UNICODE_STRING Name;
} AUTHZP_TOKEN_FQBN, *PAUTHZP_TOKEN_FQBN;

static
DWORD
AuthzpReadTokenValue(
    _In_ PAUTHZP_TOKEN_ATTRIBUTE Source,
    _In_ ULONG Index,
    _Out_ PAUTHZP_VALUE Value)
{
    PAUTHZ_SECURITY_ATTRIBUTE_OCTET_STRING_VALUE Octets;
    PUNICODE_STRING Text;

    ZeroMemory(Value, sizeof(*Value));
    if (Source->Values == NULL)
        return ERROR_INVALID_DATA;

    switch (Source->ValueType)
    {
        case AUTHZ_SECURITY_ATTRIBUTE_TYPE_INT64:
        case AUTHZ_SECURITY_ATTRIBUTE_TYPE_UINT64:
        case AUTHZ_SECURITY_ATTRIBUTE_TYPE_BOOLEAN:
            Value->Integer = ((PULONG64)Source->Values)[Index];
            return ERROR_SUCCESS;

        case AUTHZ_SECURITY_ATTRIBUTE_TYPE_STRING:
            Text = &((PUNICODE_STRING)Source->Values)[Index];
            break;

        case AUTHZ_SECURITY_ATTRIBUTE_TYPE_FQBN:
            Value->Integer = ((PAUTHZP_TOKEN_FQBN)Source->Values)[Index].Version;
            Text = &((PAUTHZP_TOKEN_FQBN)Source->Values)[Index].Name;
            break;

        case AUTHZ_SECURITY_ATTRIBUTE_TYPE_SID:
        case AUTHZ_SECURITY_ATTRIBUTE_TYPE_OCTET_STRING:
            Octets = &((PAUTHZ_SECURITY_ATTRIBUTE_OCTET_STRING_VALUE)Source->Values)[Index];
            Value->Data = Octets->pValue;
            Value->Length = Octets->ValueLength;
            return Value->Data == NULL && Value->Length != 0 ? ERROR_INVALID_DATA : ERROR_SUCCESS;

        default:
            return ERROR_INVALID_DATA;
    }

    if (Text->Buffer == NULL && Text->Length != 0)
        return ERROR_INVALID_DATA;
    Value->Data = Text->Buffer != NULL ? Text->Buffer : L"";
    Value->Length = Text->Length;
    return ERROR_SUCCESS;
}

static
DWORD
AuthzpCopyTokenAttribute(
    _Inout_ PAUTHZP_ATTRIBUTES List,
    _In_ PAUTHZP_TOKEN_ATTRIBUTE Source)
{
    PAUTHZP_ATTRIBUTE Attribute;
    AUTHZP_VALUE Value;
    DWORD Error;
    ULONG Index;
    PWSTR Name;

    if (Source->Name.Buffer == NULL || Source->Name.Length == 0)
        return ERROR_INVALID_DATA;
    Name = LocalAlloc(LPTR, Source->Name.Length + sizeof(WCHAR));
    if (Name == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;
    CopyMemory(Name, Source->Name.Buffer, Source->Name.Length);
    if (wcslen(Name) * sizeof(WCHAR) != Source->Name.Length)
        Error = ERROR_INVALID_DATA;
    else
        Error = AuthzpNewAttribute(List, Name, Source->ValueType, Source->Flags, &Attribute);
    LocalFree(Name);

    for (Index = 0; Index < Source->ValueCount && Error == ERROR_SUCCESS; Index++)
    {
        Error = AuthzpReadTokenValue(Source, Index, &Value);
        if (Error == ERROR_SUCCESS)
            Error = AuthzpAddValue(Attribute, &Value);
        if (Error == ERROR_ALREADY_EXISTS)
            Error = ERROR_SUCCESS;
    }
    return Error;
}

/* Attributes that cannot be read are unknown, which is not the same as absent */
static
DWORD
AuthzpCopyTokenAttributes(
    _Inout_ PAUTHZ_CLIENT_CONTEXT Context,
    _In_ HANDLE Token)
{
    PAUTHZP_TOKEN_ATTRIBUTES Information;
    DWORD Error = AuthzpQueryToken(Token, TokenSecurityAttributes, (PVOID *)&Information);
    ULONG Index;

    if (Error == ERROR_SUCCESS &&
        (Information == NULL || Information->Version != AUTHZ_SECURITY_ATTRIBUTES_INFORMATION_VERSION_V1 ||
         (Information->AttributeCount != 0 && Information->Attributes == NULL)))
    {
        Error = ERROR_INVALID_DATA;
    }
    for (Index = 0; Error == ERROR_SUCCESS && Index < Information->AttributeCount; Index++)
        Error = AuthzpCopyTokenAttribute(&Context->LocalAttributes, &Information->Attributes[Index]);
    LocalFree(Information);

    if (Error == ERROR_SUCCESS || Error == ERROR_NOT_ENOUGH_MEMORY)
        return Error;
    AuthzpFreeAttributes(&Context->LocalAttributes);
    Context->LocalAttributesUnknown = TRUE;
    return ERROR_SUCCESS;
}

static
DWORD
AuthzpReadToken(
    _Inout_ PAUTHZ_CLIENT_CONTEXT Context,
    _In_ HANDLE Token,
    _In_ BOOL Privileges)
{
    PTOKEN_APPCONTAINER_INFORMATION Package;
    DWORD IsAppContainer = 0, Size, Error;
    PTOKEN_USER User;

    Error = AuthzpQueryToken(Token, TokenUser, (PVOID *)&User);
    if (Error != ERROR_SUCCESS)
        return Error;
    if (User == NULL)
        return ERROR_INVALID_PARAMETER;
    Context->UserAttributes = User->User.Attributes;
    Context->UserSid = AuthzpCopySid(User->User.Sid);
    LocalFree(User);
    if (Context->UserSid == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;

    Error = AuthzpCopyTokenGroups(Token, TokenGroups, &Context->Groups);
    if (Error == ERROR_SUCCESS)
        Error = AuthzpCopyTokenGroups(Token, TokenRestrictedSids, &Context->RestrictedSids);
    if (Error == ERROR_SUCCESS)
        Error = AuthzpCopyTokenGroups(Token, TokenDeviceGroups, &Context->DeviceSids);
    if (Error == ERROR_SUCCESS)
        Error = AuthzpCopyTokenClaims(Token, TokenUserClaimAttributes, &Context->UserClaims);
    if (Error == ERROR_SUCCESS)
        Error = AuthzpCopyTokenClaims(Token, TokenDeviceClaimAttributes, &Context->DeviceClaims);
    if (Error == ERROR_SUCCESS)
        Error = AuthzpCopyTokenAttributes(Context, Token);
    if (Error == ERROR_SUCCESS && Privileges)
        Error = AuthzpQueryToken(Token, TokenPrivileges, (PVOID *)&Context->Privileges);
    if (Error != ERROR_SUCCESS)
        return Error;

    if (!GetTokenInformation(Token, TokenIsAppContainer, &IsAppContainer, sizeof(IsAppContainer), &Size))
        return GetLastError();
    if (!IsAppContainer)
        return ERROR_SUCCESS;

    Error = AuthzpQueryToken(Token, TokenAppContainerSid, (PVOID *)&Package);
    if (Error != ERROR_SUCCESS)
        return Error;
    if (Package != NULL && Package->TokenAppContainer != NULL)
        Context->AppContainerSid = AuthzpCopySid(Package->TokenAppContainer);
    LocalFree(Package);
    if (Context->AppContainerSid == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;
    return AuthzpCopyTokenGroups(Token, TokenCapabilities, &Context->CapabilitySids);
}

BOOL
WINAPI
AuthzInitializeContextFromToken(
    _In_ DWORD Flags,
    _In_ HANDLE TokenHandle,
    _In_ AUTHZ_RESOURCE_MANAGER_HANDLE AuthzResourceManager,
    _In_opt_ PLARGE_INTEGER pExpirationTime,
    _In_ LUID Identifier,
    _In_opt_ PVOID DynamicGroupArgs,
    _Out_ PAUTHZ_CLIENT_CONTEXT_HANDLE pAuthzClientContext)
{
    PAUTHZ_CLIENT_CONTEXT Context;

    if (Flags != 0 || TokenHandle == NULL || AuthzResourceManager == NULL || pAuthzClientContext == NULL)
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    VALIDATE_RESMAN_HANDLE(AuthzResourceManager);
    *pAuthzClientContext = NULL;

    Context = AuthzpNewContext(AuthzResourceManager, pExpirationTime, Identifier, DynamicGroupArgs);
    if (Context == NULL)
        return AuthzpResult(ERROR_NOT_ENOUGH_MEMORY);
    return AuthzpFinishContext(Context, AuthzpReadToken(Context, TokenHandle, TRUE), pAuthzClientContext);
}

/* ACCOUNTS *******************************************************************/

static
DWORD
AuthzpS4uLogon(
    _In_ PCWSTR User,
    _In_ PCWSTR Domain,
    _Out_ PHANDLE Token)
{
    TOKEN_SOURCE Source = {{'A', 'u', 't', 'h', 'z', ' ', ' ', ' '}, {0, 0}};
    USHORT UserSize = (USHORT)(wcslen(User) * sizeof(WCHAR)), DomainSize = (USHORT)(wcslen(Domain) * sizeof(WCHAR));
    ULONG Size = sizeof(MSV1_0_S4U_LOGON) + UserSize + DomainSize, Package, ProfileSize;
    PMSV1_0_S4U_LOGON Logon;
    LSA_STRING Name;
    PVOID Profile = NULL;
    QUOTA_LIMITS Quotas;
    NTSTATUS Status, SubStatus;
    HANDLE Lsa;
    LUID LogonId;

    *Token = NULL;
    Status = LsaConnectUntrusted(&Lsa);
    if (!NT_SUCCESS(Status))
        return LsaNtStatusToWinError(Status);

    Name.Buffer = MSV1_0_PACKAGE_NAME;
    Name.Length = sizeof(MSV1_0_PACKAGE_NAME) - 1;
    Name.MaximumLength = sizeof(MSV1_0_PACKAGE_NAME);
    Status = LsaLookupAuthenticationPackage(Lsa, &Name, &Package);
    if (NT_SUCCESS(Status))
    {
        Logon = LocalAlloc(LPTR, Size);
        if (Logon == NULL)
        {
            Status = STATUS_NO_MEMORY;
        }
        else
        {
            Logon->MessageType = MsV1_0S4ULogon;
            Logon->UserPrincipalName.Length = Logon->UserPrincipalName.MaximumLength = UserSize;
            Logon->UserPrincipalName.Buffer = (PWSTR)(Logon + 1);
            CopyMemory(Logon->UserPrincipalName.Buffer, User, UserSize);
            Logon->DomainName.Length = Logon->DomainName.MaximumLength = DomainSize;
            Logon->DomainName.Buffer = (PWSTR)((PUCHAR)(Logon + 1) + UserSize);
            CopyMemory(Logon->DomainName.Buffer, Domain, DomainSize);

            Name.Buffer = "Authz";
            Name.Length = Name.MaximumLength = 5;
            AllocateLocallyUniqueId(&Source.SourceIdentifier);
            Status = LsaLogonUser(Lsa, &Name, Network, Package, Logon, Size, NULL, &Source, &Profile, &ProfileSize,
                                  &LogonId, Token, &Quotas, &SubStatus);
            if (Profile != NULL)
                LsaFreeReturnBuffer(Profile);
            LocalFree(Logon);
        }
    }
    LsaDeregisterLogonProcess(Lsa);
    return NT_SUCCESS(Status) ? ERROR_SUCCESS : LsaNtStatusToWinError(Status);
}

static
DWORD
AuthzpAppendSidText(
    _Inout_ PAUTHZP_SIDS List,
    _In_ PCWSTR Text,
    _In_ DWORD Attributes)
{
    SID_AND_ATTRIBUTES Item;
    DWORD Error;

    if (!ConvertStringSidToSidW(Text, &Item.Sid))
        return GetLastError();
    Item.Attributes = Attributes;
    Error = AuthzpAppendSids(List, &Item, 1);
    LocalFree(Item.Sid);
    return Error;
}

static
DWORD
AuthzpAppendAccount(
    _Inout_ PAUTHZP_SIDS List,
    _In_ PCWSTR Name)
{
    UCHAR Buffer[SECURITY_MAX_SID_SIZE];
    WCHAR Domain[DNLEN + 1 + MAX_COMPUTERNAME_LENGTH];
    DWORD SidSize = sizeof(Buffer), DomainSize = RTL_NUMBER_OF(Domain);
    SID_AND_ATTRIBUTES Item = {(PSID)Buffer, GROUP_ATTRIBUTES};
    SID_NAME_USE Use;

    if (!LookupAccountNameW(NULL, Name, Item.Sid, &SidSize, Domain, &DomainSize, &Use))
        return GetLastError();
    if (Use != SidTypeAlias && Use != SidTypeGroup && Use != SidTypeWellKnownGroup)
        return ERROR_NO_SUCH_GROUP;
    return AuthzpAppendSids(List, &Item, 1);
}

/* The account's own groups, for an account that cannot log on, a disabled one for example */
static
DWORD
AuthzpReadAccountGroups(
    _Inout_ PAUTHZ_CLIENT_CONTEXT Context,
    _In_ PCWSTR User)
{
    PLOCALGROUP_USERS_INFO_0 Aliases = NULL;
    PGROUP_USERS_INFO_0 Groups = NULL;
    DWORD Count = 0, Total, Index, Error;

    Error = AuthzpAppendSidText(&Context->Groups, L"S-1-1-0", GROUP_ATTRIBUTES);
    if (Error != ERROR_SUCCESS)
        return Error;

    Error = NetUserGetGroups(NULL, User, 0, (LPBYTE *)&Groups, MAX_PREFERRED_LENGTH, &Count, &Total);
    for (Index = 0; Index < Count && Error == ERROR_SUCCESS; Index++)
        Error = AuthzpAppendAccount(&Context->Groups, Groups[Index].grui0_name);
    NetApiBufferFree(Groups);
    if (Error != ERROR_SUCCESS)
        return Error;

    Count = 0;
    Error = NetUserGetLocalGroups(NULL, User, 0, LG_INCLUDE_INDIRECT, (LPBYTE *)&Aliases, MAX_PREFERRED_LENGTH,
                                  &Count, &Total);
    for (Index = 0; Index < Count && Error == ERROR_SUCCESS; Index++)
        Error = AuthzpAppendAccount(&Context->Groups, Aliases[Index].lgrui0_name);
    NetApiBufferFree(Aliases);
    return Error;
}

/* The accounts of the system have no logon of their own to ask for; their groups are documented */
static
BOOL
AuthzpReadServiceGroups(
    _Inout_ PAUTHZ_CLIENT_CONTEXT Context,
    _Out_ PDWORD Error)
{
    *Error = ERROR_SUCCESS;
    if (IsWellKnownSid(Context->UserSid, WinLocalSystemSid))
    {
        *Error = AuthzpAppendSidText(&Context->Groups, L"S-1-5-32-544",
                                     SE_GROUP_ENABLED_BY_DEFAULT | SE_GROUP_ENABLED | SE_GROUP_OWNER);
    }
    else if (IsWellKnownSid(Context->UserSid, WinLocalServiceSid) ||
             IsWellKnownSid(Context->UserSid, WinNetworkServiceSid))
    {
        *Error = AuthzpAppendSidText(&Context->Groups, L"S-1-5-32-545", GROUP_ATTRIBUTES);
    }
    else
    {
        return FALSE;
    }
    if (*Error == ERROR_SUCCESS)
        *Error = AuthzpAppendSidText(&Context->Groups, L"S-1-1-0", GROUP_ATTRIBUTES);
    if (*Error == ERROR_SUCCESS)
        *Error = AuthzpAppendSidText(&Context->Groups, L"S-1-5-11", GROUP_ATTRIBUTES);
    return TRUE;
}

static
DWORD
AuthzpAddPrivilege(
    _Inout_ PAUTHZ_CLIENT_CONTEXT Context,
    _In_ PLSA_UNICODE_STRING Name)
{
    WCHAR Text[128];
    PTOKEN_PRIVILEGES Privileges;
    ULONG Count = Context->Privileges->PrivilegeCount, Index;
    LUID Luid;

    if (Name->Length >= sizeof(Text))
        return ERROR_SUCCESS;
    CopyMemory(Text, Name->Buffer, Name->Length);
    Text[Name->Length / sizeof(WCHAR)] = UNICODE_NULL;
    /* Logon rights are listed too and have no privilege value */
    if (!LookupPrivilegeValueW(NULL, Text, &Luid))
        return ERROR_SUCCESS;
    for (Index = 0; Index < Count; Index++)
    {
        if (RtlEqualLuid(&Context->Privileges->Privileges[Index].Luid, &Luid))
            return ERROR_SUCCESS;
    }

    Privileges = LocalAlloc(LMEM_FIXED, FIELD_OFFSET(TOKEN_PRIVILEGES, Privileges) +
                                        (Count + 1) * sizeof(LUID_AND_ATTRIBUTES));
    if (Privileges == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;
    CopyMemory(Privileges->Privileges, Context->Privileges->Privileges, Count * sizeof(LUID_AND_ATTRIBUTES));
    Privileges->Privileges[Count].Luid = Luid;
    Privileges->Privileges[Count].Attributes = SE_PRIVILEGE_ENABLED | SE_PRIVILEGE_ENABLED_BY_DEFAULT;
    Privileges->PrivilegeCount = Count + 1;
    LocalFree(Context->Privileges);
    Context->Privileges = Privileges;
    return ERROR_SUCCESS;
}

static
DWORD
AuthzpComputePrivileges(
    _Inout_ PAUTHZ_CLIENT_CONTEXT Context)
{
    LSA_OBJECT_ATTRIBUTES Attributes = {sizeof(Attributes)};
    PLSA_UNICODE_STRING Rights;
    ULONG Index, Right, Count;
    LSA_HANDLE Policy;
    NTSTATUS Status;
    DWORD Error = ERROR_SUCCESS;

    Context->Privileges = LocalAlloc(LPTR, sizeof(TOKEN_PRIVILEGES));
    if (Context->Privileges == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;

    Status = LsaOpenPolicy(NULL, &Attributes, POLICY_LOOKUP_NAMES | POLICY_VIEW_LOCAL_INFORMATION, &Policy);
    if (!NT_SUCCESS(Status))
        return LsaNtStatusToWinError(Status);
    for (Index = 0; Index <= Context->Groups.Count && Error == ERROR_SUCCESS; Index++)
    {
        PSID Sid = Index == 0 ? Context->UserSid : Context->Groups.Items[Index - 1].Sid;

        Status = LsaEnumerateAccountRights(Policy, Sid, &Rights, &Count);
        if (Status == STATUS_OBJECT_NAME_NOT_FOUND)
            continue;
        if (!NT_SUCCESS(Status))
        {
            Error = LsaNtStatusToWinError(Status);
            break;
        }
        for (Right = 0; Right < Count && Error == ERROR_SUCCESS; Right++)
            Error = AuthzpAddPrivilege(Context, &Rights[Right]);
        LsaFreeMemory(Rights);
    }
    LsaClose(Policy);
    return Error;
}

static
DWORD
AuthzpReadAccount(
    _Inout_ PAUTHZ_CLIENT_CONTEXT Context,
    _In_ PSID UserSid,
    _In_ DWORD Flags)
{
    WCHAR User[UNLEN + 1], Domain[DNLEN + 1 + MAX_COMPUTERNAME_LENGTH], Computer[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD UserSize = RTL_NUMBER_OF(User), DomainSize = RTL_NUMBER_OF(Domain);
    DWORD ComputerSize = RTL_NUMBER_OF(Computer), Error;
    SID_NAME_USE Use;
    HANDLE Token;

    Context->UserSid = AuthzpCopySid(UserSid);
    if (Context->UserSid == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;
    if (Flags & AUTHZ_SKIP_TOKEN_GROUPS)
        return (Flags & AUTHZ_COMPUTE_PRIVILEGES) ? AuthzpComputePrivileges(Context) : ERROR_SUCCESS;

    if (!(Flags & AUTHZ_REQUIRE_S4U_LOGON) && AuthzpReadServiceGroups(Context, &Error))
    {
        if (Error == ERROR_SUCCESS && (Flags & AUTHZ_COMPUTE_PRIVILEGES))
            Error = AuthzpComputePrivileges(Context);
        return Error;
    }

    if (!LookupAccountSidW(NULL, UserSid, User, &UserSize, Domain, &DomainSize, &Use))
        return GetLastError();
    if (Use != SidTypeUser && Use != SidTypeComputer)
        return ERROR_NO_SUCH_USER;

    Error = AuthzpS4uLogon(User, Domain, &Token);
    if (Error == ERROR_SUCCESS)
    {
        LocalFree(Context->UserSid);
        Context->UserSid = NULL;
        Error = AuthzpReadToken(Context, Token, (Flags & AUTHZ_COMPUTE_PRIVILEGES) != 0);
        CloseHandle(Token);
        return Error;
    }
    if (Flags & AUTHZ_REQUIRE_S4U_LOGON)
        return Error;

    /* TODO: the groups of a domain account need the directory service */
    if (!GetComputerNameW(Computer, &ComputerSize))
        return GetLastError();
    if (_wcsicmp(Computer, Domain) != 0)
        return Error;
    Error = AuthzpReadAccountGroups(Context, User);
    if (Error == ERROR_SUCCESS && (Flags & AUTHZ_COMPUTE_PRIVILEGES))
        Error = AuthzpComputePrivileges(Context);
    return Error;
}

BOOL
WINAPI
AuthzInitializeContextFromSid(
    _In_ DWORD Flags,
    _In_ PSID UserSid,
    _In_opt_ AUTHZ_RESOURCE_MANAGER_HANDLE AuthzResourceManager,
    _In_opt_ PLARGE_INTEGER pExpirationTime,
    _In_ LUID Identifier,
    _In_opt_ PVOID DynamicGroupArgs,
    _Out_ PAUTHZ_CLIENT_CONTEXT_HANDLE pAuthzClientContext)
{
    PAUTHZ_CLIENT_CONTEXT Context;

    if (pAuthzClientContext == NULL || UserSid == NULL || !IsValidSid(UserSid) ||
        (Flags & ~(AUTHZ_SKIP_TOKEN_GROUPS | AUTHZ_REQUIRE_S4U_LOGON | AUTHZ_COMPUTE_PRIVILEGES)))
    {
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    }
    *pAuthzClientContext = NULL;

    Context = AuthzpNewContext(AuthzResourceManager, pExpirationTime, Identifier, DynamicGroupArgs);
    if (Context == NULL)
        return AuthzpResult(ERROR_NOT_ENOUGH_MEMORY);
    return AuthzpFinishContext(Context, AuthzpReadAccount(Context, UserSid, Flags), pAuthzClientContext);
}

/* CONTEXTS MADE FROM OTHERS **************************************************/

BOOL
WINAPI
AuthzInitializeContextFromAuthzContext(
    _In_ DWORD flags,
    _In_ AUTHZ_CLIENT_CONTEXT_HANDLE AuthzHandle,
    _In_opt_ PLARGE_INTEGER ExpirationTime,
    _In_ LUID Identifier,
    _In_opt_ PVOID DynamicGroupArgs,
    _Out_ PAUTHZ_CLIENT_CONTEXT_HANDLE phNewAuthzHandle)
{
    PAUTHZ_CLIENT_CONTEXT Context;
    LARGE_INTEGER Never;
    DWORD Error;

    if (flags != 0 || AuthzHandle == NULL || phNewAuthzHandle == NULL)
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    VALIDATE_CLIENTCTX_HANDLE(AuthzHandle);
    *phNewAuthzHandle = NULL;

    Never.QuadPart = MAXLONGLONG;
    Error = AuthzpCopyContext((PAUTHZ_CLIENT_CONTEXT)AuthzHandle, ExpirationTime != NULL ? ExpirationTime : &Never,
                              Identifier, DynamicGroupArgs, &Context);
    if (Error != ERROR_SUCCESS)
        return AuthzpResult(Error);
    return AuthzpFinishContext(Context, ERROR_SUCCESS, phNewAuthzHandle);
}

BOOL
WINAPI
AuthzAddSidsToContext(
    _In_ AUTHZ_CLIENT_CONTEXT_HANDLE OrigClientContext,
    _In_opt_ PSID_AND_ATTRIBUTES Sids,
    _In_ DWORD SidCount,
    _In_opt_ PSID_AND_ATTRIBUTES RestrictedSids,
    _In_ DWORD RestrictedSidCount,
    _Out_ PAUTHZ_CLIENT_CONTEXT_HANDLE pNewClientContext)
{
    PAUTHZ_CLIENT_CONTEXT Original = (PAUTHZ_CLIENT_CONTEXT)OrigClientContext, Context;
    DWORD Error;

    if (Original == NULL || pNewClientContext == NULL)
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    VALIDATE_CLIENTCTX_HANDLE(OrigClientContext);
    *pNewClientContext = NULL;

    Error = AuthzpCopyContext(Original, &Original->ExpirationTime, Original->Luid, Original->DynamicGroupArgs,
                              &Context);
    if (Error != ERROR_SUCCESS)
        return AuthzpResult(Error);
    Error = AuthzpAppendSids(&Context->Groups, Sids, SidCount);
    if (Error == ERROR_SUCCESS)
        Error = AuthzpAppendSids(&Context->RestrictedSids, RestrictedSids, RestrictedSidCount);
    if (Error == ERROR_SUCCESS)
        *pNewClientContext = (AUTHZ_CLIENT_CONTEXT_HANDLE)Context;
    else
        AuthzpFreeContext(Context);
    return AuthzpResult(Error);
}

BOOL
WINAPI
AuthzInitializeCompoundContext(
    _In_ AUTHZ_CLIENT_CONTEXT_HANDLE UserContext,
    _In_ AUTHZ_CLIENT_CONTEXT_HANDLE DeviceContext,
    _Out_ PAUTHZ_CLIENT_CONTEXT_HANDLE phCompoundContext)
{
    PAUTHZ_CLIENT_CONTEXT User = (PAUTHZ_CLIENT_CONTEXT)UserContext, Context;
    PAUTHZ_CLIENT_CONTEXT Device = (PAUTHZ_CLIENT_CONTEXT)DeviceContext;
    SID_AND_ATTRIBUTES DeviceUser;
    DWORD Error;

    if (User == NULL || Device == NULL || User == Device || phCompoundContext == NULL)
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    VALIDATE_CLIENTCTX_HANDLE(UserContext);
    VALIDATE_CLIENTCTX_HANDLE(DeviceContext);
    *phCompoundContext = NULL;

    Error = AuthzpCopyContext(User, &User->ExpirationTime, User->Luid, User->DynamicGroupArgs, &Context);
    if (Error != ERROR_SUCCESS)
        return AuthzpResult(Error);

    AuthzpFreeSids(&Context->DeviceSids);
    AuthzpFreeAttributes(&Context->DeviceClaims);
    DeviceUser.Sid = Device->UserSid;
    DeviceUser.Attributes = (Device->UserAttributes & SE_GROUP_USE_FOR_DENY_ONLY) ? SE_GROUP_USE_FOR_DENY_ONLY
                                                                                 : GROUP_ATTRIBUTES;
    Error = AuthzpAppendSids(&Context->DeviceSids, &DeviceUser, 1);
    if (Error == ERROR_SUCCESS)
        Error = AuthzpAppendSids(&Context->DeviceSids, Device->Groups.Items, Device->Groups.Count);
    if (Error == ERROR_SUCCESS)
        Error = AuthzpCopyAttributes(&Context->DeviceClaims, &Device->UserClaims);
    if (Error == ERROR_SUCCESS)
        *phCompoundContext = (AUTHZ_CLIENT_CONTEXT_HANDLE)Context;
    else
        AuthzpFreeContext(Context);
    return AuthzpResult(Error);
}

BOOL
WINAPI
AuthzFreeContext(
    _In_ AUTHZ_CLIENT_CONTEXT_HANDLE AuthzClientContext)
{
    if (AuthzClientContext == NULL)
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    VALIDATE_CLIENTCTX_HANDLE(AuthzClientContext);
    AuthzpFreeContext((PAUTHZ_CLIENT_CONTEXT)AuthzClientContext);
    return TRUE;
}

/* CHANGING A CONTEXT *********************************************************/

BOOL
WINAPI
AuthzModifySids(
    _In_ AUTHZ_CLIENT_CONTEXT_HANDLE hAuthzClientContext,
    _In_ AUTHZ_CONTEXT_INFORMATION_CLASS SidClass,
    _In_ PAUTHZ_SID_OPERATION pSidOperations,
    _In_opt_ PTOKEN_GROUPS pSids)
{
    PAUTHZ_CLIENT_CONTEXT Context = (PAUTHZ_CLIENT_CONTEXT)hAuthzClientContext;
    ULONG Count = pSids != NULL ? pSids->GroupCount : 0, Index, Found;
    AUTHZP_SIDS New = {0, NULL};
    PAUTHZP_SIDS List;
    DWORD Error = ERROR_SUCCESS;

    if (Context == NULL || pSidOperations == NULL)
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    VALIDATE_CLIENTCTX_HANDLE(hAuthzClientContext);
    switch (SidClass)
    {
        case AuthzContextInfoGroupsSids: List = &Context->Groups; break;
        case AuthzContextInfoRestrictedSids: List = &Context->RestrictedSids; break;
        case AuthzContextInfoDeviceSids: List = &Context->DeviceSids; break;
        default: return AuthzpResult(ERROR_INVALID_PARAMETER);
    }

    if (pSidOperations[0] == AUTHZ_SID_OPERATION_REPLACE_ALL)
    {
        Error = AuthzpAppendSids(&New, Count != 0 ? pSids->Groups : NULL, Count);
        Count = 0;
    }
    else if (pSids == NULL)
    {
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    }
    else
    {
        Error = AuthzpAppendSids(&New, List->Items, List->Count);
    }

    for (Index = 0; Index < Count && Error == ERROR_SUCCESS; Index++)
    {
        if (pSidOperations[Index] == AUTHZ_SID_OPERATION_NONE)
            continue;
        if (pSids->Groups[Index].Sid == NULL || !IsValidSid(pSids->Groups[Index].Sid))
        {
            Error = ERROR_INVALID_SID;
            break;
        }
        for (Found = 0; Found < New.Count; Found++)
        {
            if (EqualSid(New.Items[Found].Sid, pSids->Groups[Index].Sid))
                break;
        }
        switch (pSidOperations[Index])
        {
            case AUTHZ_SID_OPERATION_ADD:
                if (Found != New.Count)
                    Error = ERROR_ALREADY_EXISTS;
                else
                    Error = AuthzpAppendSids(&New, &pSids->Groups[Index], 1);
                break;
            case AUTHZ_SID_OPERATION_DELETE:
                if (Found == New.Count)
                {
                    Error = ERROR_NOT_FOUND;
                    break;
                }
                LocalFree(New.Items[Found].Sid);
                New.Items[Found] = New.Items[--New.Count];
                break;
            case AUTHZ_SID_OPERATION_REPLACE:
                if (Found != New.Count)
                    New.Items[Found].Attributes = pSids->Groups[Index].Attributes;
                else
                    Error = AuthzpAppendSids(&New, &pSids->Groups[Index], 1);
                break;
            default:
                Error = ERROR_INVALID_PARAMETER;
                break;
        }
    }

    if (Error != ERROR_SUCCESS)
    {
        AuthzpFreeSids(&New);
        return AuthzpResult(Error);
    }
    AuthzpFreeSids(List);
    *List = New;
    return TRUE;
}

BOOL
WINAPI
AuthzModifyClaims(
    _In_ AUTHZ_CLIENT_CONTEXT_HANDLE hAuthzClientContext,
    _In_ AUTHZ_CONTEXT_INFORMATION_CLASS ClaimClass,
    _In_ PAUTHZ_SECURITY_ATTRIBUTE_OPERATION pClaimOperations,
    _In_opt_ PAUTHZ_SECURITY_ATTRIBUTES_INFORMATION pClaims)
{
    PAUTHZ_CLIENT_CONTEXT Context = (PAUTHZ_CLIENT_CONTEXT)hAuthzClientContext;

    if (Context == NULL || (ClaimClass != AuthzContextInfoUserClaims && ClaimClass != AuthzContextInfoDeviceClaims))
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    VALIDATE_CLIENTCTX_HANDLE(hAuthzClientContext);
    return AuthzpResult(AuthzpModifyAttributes(ClaimClass == AuthzContextInfoUserClaims ? &Context->UserClaims
                                                                                       : &Context->DeviceClaims,
                                               pClaimOperations, pClaims));
}

BOOL
WINAPI
AuthzModifySecurityAttributes(
    _In_ AUTHZ_CLIENT_CONTEXT_HANDLE hAuthzClientContext,
    _In_ PAUTHZ_SECURITY_ATTRIBUTE_OPERATION pOperations,
    _In_opt_ PAUTHZ_SECURITY_ATTRIBUTES_INFORMATION pAttributes)
{
    PAUTHZ_CLIENT_CONTEXT Context = (PAUTHZ_CLIENT_CONTEXT)hAuthzClientContext;
    DWORD Error;

    if (Context == NULL)
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    VALIDATE_CLIENTCTX_HANDLE(hAuthzClientContext);

    /* Only a complete replacement says something about attributes that are not known */
    if (Context->LocalAttributesUnknown && pOperations != NULL &&
        pOperations[0] != AUTHZ_SECURITY_ATTRIBUTE_OPERATION_REPLACE_ALL)
    {
        return AuthzpResult(ERROR_NOT_SUPPORTED);
    }
    Error = AuthzpModifyAttributes(&Context->LocalAttributes, pOperations, pAttributes);
    if (Error == ERROR_SUCCESS)
        Context->LocalAttributesUnknown = FALSE;
    return AuthzpResult(Error);
}

BOOL
WINAPI
AuthzSetAppContainerInformation(
    _In_ AUTHZ_CLIENT_CONTEXT_HANDLE hAuthzClientContext,
    _In_ PSID pAppContainerSid,
    _In_ DWORD CapabilityCount,
    _In_reads_opt_(CapabilityCount) PSID_AND_ATTRIBUTES pCapabilitySids)
{
    static const SID_IDENTIFIER_AUTHORITY PackageAuthority = {SECURITY_APP_PACKAGE_AUTHORITY};
    PAUTHZ_CLIENT_CONTEXT Context = (PAUTHZ_CLIENT_CONTEXT)hAuthzClientContext;
    AUTHZP_SIDS Capabilities = {0, NULL};
    DWORD Error;
    PSID Sid;

    if (Context == NULL || Context->AppContainerSid != NULL || pAppContainerSid == NULL ||
        !IsValidSid(pAppContainerSid) || (CapabilityCount == 0) != (pCapabilitySids == NULL) ||
        !RtlEqualMemory(GetSidIdentifierAuthority(pAppContainerSid), &PackageAuthority, sizeof(PackageAuthority)) ||
        *GetSidSubAuthorityCount(pAppContainerSid) < SECURITY_APP_PACKAGE_RID_COUNT ||
        *GetSidSubAuthority(pAppContainerSid, 0) != SECURITY_APP_PACKAGE_BASE_RID)
    {
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    }
    VALIDATE_CLIENTCTX_HANDLE(hAuthzClientContext);

    Sid = AuthzpCopySid(pAppContainerSid);
    Error = Sid != NULL ? AuthzpAppendSids(&Capabilities, pCapabilitySids, CapabilityCount)
                        : ERROR_NOT_ENOUGH_MEMORY;
    if (Error != ERROR_SUCCESS)
    {
        AuthzpFreeSids(&Capabilities);
        LocalFree(Sid);
        return AuthzpResult(Error);
    }
    AuthzpFreeSids(&Context->CapabilitySids);
    Context->CapabilitySids = Capabilities;
    Context->AppContainerSid = Sid;
    return TRUE;
}

/* READING A CONTEXT **********************************************************/

typedef struct _AUTHZP_WRITER
{
    PUCHAR Buffer;
    SIZE_T Size;
    SIZE_T Used;
} AUTHZP_WRITER, *PAUTHZP_WRITER;

/* Room for data, NULL when it does not fit; the size needed is counted on */
static
PVOID
AuthzpReserve(
    _Inout_ PAUTHZP_WRITER Writer,
    _In_ SIZE_T Length)
{
    SIZE_T Start = ALIGN_UP_BY(Writer->Used, sizeof(ULONG64));

    Writer->Used = Start + Length;
    if (Writer->Buffer == NULL || Writer->Used > Writer->Size)
        return NULL;
    return Writer->Buffer + Start;
}

static
PVOID
AuthzpWrite(
    _Inout_ PAUTHZP_WRITER Writer,
    _In_reads_bytes_(Length) const VOID *Data,
    _In_ SIZE_T Length)
{
    PVOID Target = AuthzpReserve(Writer, Length);

    if (Target != NULL)
        CopyMemory(Target, Data, Length);
    return Target;
}

static
VOID
AuthzpWriteGroups(
    _Inout_ PAUTHZP_WRITER Writer,
    _In_ PAUTHZP_SIDS List)
{
    PTOKEN_GROUPS Groups;
    ULONG Index;
    PSID Sid;

    Groups = AuthzpReserve(Writer, max(sizeof(TOKEN_GROUPS), FIELD_OFFSET(TOKEN_GROUPS, Groups) +
                                                                  List->Count * sizeof(SID_AND_ATTRIBUTES)));
    if (Groups != NULL)
        Groups->GroupCount = List->Count;
    for (Index = 0; Index < List->Count; Index++)
    {
        Sid = AuthzpWrite(Writer, List->Items[Index].Sid, GetLengthSid(List->Items[Index].Sid));
        if (Groups != NULL)
        {
            Groups->Groups[Index].Sid = Sid;
            Groups->Groups[Index].Attributes = List->Items[Index].Attributes;
        }
    }
}

static
VOID
AuthzpWriteAttribute(
    _Inout_ PAUTHZP_WRITER Writer,
    _In_ PAUTHZP_ATTRIBUTE Source,
    _Out_opt_ PAUTHZ_SECURITY_ATTRIBUTE_V1 Target)
{
    SIZE_T ValueSize = sizeof(ULONG64);
    PUCHAR Values;
    PVOID Data;
    ULONG Index;

    Data = AuthzpWrite(Writer, Source->Name, (wcslen(Source->Name) + 1) * sizeof(WCHAR));
    if (Target != NULL)
    {
        Target->pName = Data;
        Target->ValueType = Source->ValueType;
        Target->Reserved = 0;
        Target->Flags = Source->Flags;
        Target->ValueCount = Source->ValueCount;
    }

    switch (Source->ValueType)
    {
        case AUTHZ_SECURITY_ATTRIBUTE_TYPE_STRING: ValueSize = sizeof(PWSTR); break;
        case AUTHZ_SECURITY_ATTRIBUTE_TYPE_FQBN: ValueSize = sizeof(AUTHZ_SECURITY_ATTRIBUTE_FQBN_VALUE); break;
        case AUTHZ_SECURITY_ATTRIBUTE_TYPE_SID:
        case AUTHZ_SECURITY_ATTRIBUTE_TYPE_OCTET_STRING:
            ValueSize = sizeof(AUTHZ_SECURITY_ATTRIBUTE_OCTET_STRING_VALUE);
            break;
    }
    Values = AuthzpReserve(Writer, Source->ValueCount * ValueSize);
    if (Target != NULL)
        Target->Values.pInt64 = (PLONG64)Values;

    for (Index = 0; Index < Source->ValueCount; Index++)
    {
        PAUTHZP_VALUE Value = &Source->Values[Index];

        switch (Source->ValueType)
        {
            case AUTHZ_SECURITY_ATTRIBUTE_TYPE_STRING:
            case AUTHZ_SECURITY_ATTRIBUTE_TYPE_FQBN:
                Data = AuthzpWrite(Writer, Value->Data, Value->Length + sizeof(WCHAR));
                if (Values == NULL)
                    break;
                if (Source->ValueType == AUTHZ_SECURITY_ATTRIBUTE_TYPE_STRING)
                {
                    ((PWSTR *)Values)[Index] = Data;
                    break;
                }
                ((PAUTHZ_SECURITY_ATTRIBUTE_FQBN_VALUE)Values)[Index].Version = Value->Integer;
                ((PAUTHZ_SECURITY_ATTRIBUTE_FQBN_VALUE)Values)[Index].pName = Data;
                break;

            case AUTHZ_SECURITY_ATTRIBUTE_TYPE_SID:
            case AUTHZ_SECURITY_ATTRIBUTE_TYPE_OCTET_STRING:
                Data = AuthzpWrite(Writer, Value->Data, Value->Length);
                if (Values == NULL)
                    break;
                ((PAUTHZ_SECURITY_ATTRIBUTE_OCTET_STRING_VALUE)Values)[Index].pValue = Data;
                ((PAUTHZ_SECURITY_ATTRIBUTE_OCTET_STRING_VALUE)Values)[Index].ValueLength = Value->Length;
                break;

            default:
                if (Values != NULL)
                    ((PULONG64)Values)[Index] = Value->Integer;
                break;
        }
    }
}

static
VOID
AuthzpWriteAttributes(
    _Inout_ PAUTHZP_WRITER Writer,
    _In_ PAUTHZP_ATTRIBUTES List)
{
    PAUTHZ_SECURITY_ATTRIBUTES_INFORMATION Information = AuthzpReserve(Writer, sizeof(*Information));
    PAUTHZ_SECURITY_ATTRIBUTE_V1 Attributes = NULL;
    ULONG Index;

    if (List->Count != 0)
        Attributes = AuthzpReserve(Writer, List->Count * sizeof(*Attributes));
    if (Information != NULL)
    {
        Information->Version = AUTHZ_SECURITY_ATTRIBUTES_INFORMATION_VERSION_V1;
        Information->Reserved = 0;
        Information->AttributeCount = List->Count;
        Information->Attribute.pAttributeV1 = Attributes;
    }
    for (Index = 0; Index < List->Count; Index++)
        AuthzpWriteAttribute(Writer, &List->Items[Index], Attributes != NULL ? &Attributes[Index] : NULL);
}

BOOL
WINAPI
AuthzGetInformationFromContext(
    _In_ AUTHZ_CLIENT_CONTEXT_HANDLE hAuthzClientContext,
    _In_ AUTHZ_CONTEXT_INFORMATION_CLASS InfoClass,
    _In_ DWORD BufferSize,
    _Out_ PDWORD pSizeRequired,
    _Out_writes_bytes_opt_(BufferSize) PVOID Buffer)
{
    PAUTHZ_CLIENT_CONTEXT Context = (PAUTHZ_CLIENT_CONTEXT)hAuthzClientContext;
    AUTHZP_WRITER Writer = {Buffer, BufferSize, 0};
    TOKEN_PRIVILEGES NoPrivileges = {0};
    PTOKEN_PRIVILEGES Privileges;
    PSID *SidField;
    PTOKEN_USER User;
    PSID Sid;

    if (Context == NULL || pSizeRequired == NULL)
        return AuthzpResult(ERROR_INVALID_PARAMETER);
    VALIDATE_CLIENTCTX_HANDLE(hAuthzClientContext);

    switch (InfoClass)
    {
        case AuthzContextInfoUserSid:
            User = AuthzpReserve(&Writer, sizeof(*User));
            Sid = AuthzpWrite(&Writer, Context->UserSid, GetLengthSid(Context->UserSid));
            if (User != NULL)
            {
                User->User.Sid = Sid;
                User->User.Attributes = Context->UserAttributes;
            }
            break;

        case AuthzContextInfoGroupsSids:
            AuthzpWriteGroups(&Writer, &Context->Groups);
            break;

        case AuthzContextInfoRestrictedSids:
            AuthzpWriteGroups(&Writer, &Context->RestrictedSids);
            break;

        case AuthzContextInfoDeviceSids:
            AuthzpWriteGroups(&Writer, &Context->DeviceSids);
            break;

        case AuthzContextInfoCapabilitySids:
            AuthzpWriteGroups(&Writer, &Context->CapabilitySids);
            break;

        case AuthzContextInfoPrivileges:
            Privileges = Context->Privileges != NULL ? Context->Privileges : &NoPrivileges;
            AuthzpWrite(&Writer, Privileges, FIELD_OFFSET(TOKEN_PRIVILEGES, Privileges) +
                                             Privileges->PrivilegeCount * sizeof(LUID_AND_ATTRIBUTES));
            break;

        case AuthzContextInfoExpirationTime:
            AuthzpWrite(&Writer, &Context->ExpirationTime, sizeof(Context->ExpirationTime));
            break;

        case AuthzContextInfoServerContext:
            AuthzpWrite(&Writer, &Context->ServerContext, sizeof(Context->ServerContext));
            break;

        case AuthzContextInfoIdentifier:
            AuthzpWrite(&Writer, &Context->Luid, sizeof(Context->Luid));
            break;

        case AuthzContextInfoSecurityAttributes:
            if (Context->LocalAttributesUnknown)
                return AuthzpResult(ERROR_NOT_SUPPORTED);
            AuthzpWriteAttributes(&Writer, &Context->LocalAttributes);
            break;

        case AuthzContextInfoUserClaims:
            AuthzpWriteAttributes(&Writer, &Context->UserClaims);
            break;

        case AuthzContextInfoDeviceClaims:
            AuthzpWriteAttributes(&Writer, &Context->DeviceClaims);
            break;

        case AuthzContextInfoAppContainerSid:
            SidField = AuthzpReserve(&Writer, sizeof(TOKEN_APPCONTAINER_INFORMATION));
            Sid = NULL;
            if (Context->AppContainerSid != NULL)
                Sid = AuthzpWrite(&Writer, Context->AppContainerSid, GetLengthSid(Context->AppContainerSid));
            if (SidField != NULL)
                *SidField = Sid;
            break;

        default:
            return AuthzpResult(ERROR_INVALID_PARAMETER);
    }

    if (Writer.Used > MAXULONG)
        return AuthzpResult(ERROR_ARITHMETIC_OVERFLOW);
    *pSizeRequired = (DWORD)Writer.Used;
    return AuthzpResult(Buffer == NULL || Writer.Used > BufferSize ? ERROR_INSUFFICIENT_BUFFER : ERROR_SUCCESS);
}
