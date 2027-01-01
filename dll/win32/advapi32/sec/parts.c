/*
 * PROJECT:     LiberNT Advanced API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Describe a security descriptor with account names
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <advapi32.h>

static TRUSTEE_TYPE
GetTrusteeTypeOfUse(SID_NAME_USE Use)
{
    switch (Use)
    {
        case SidTypeUser: return TRUSTEE_IS_USER;
        case SidTypeGroup: return TRUSTEE_IS_GROUP;
        case SidTypeDomain: return TRUSTEE_IS_DOMAIN;
        case SidTypeAlias: return TRUSTEE_IS_ALIAS;
        case SidTypeWellKnownGroup: return TRUSTEE_IS_WELL_KNOWN_GROUP;
        case SidTypeDeletedAccount: return TRUSTEE_IS_DELETED;
        case SidTypeInvalid: return TRUSTEE_IS_INVALID;
        case SidTypeComputer: return TRUSTEE_IS_COMPUTER;
        default: return TRUSTEE_IS_UNKNOWN;
    }
}

static DWORD
GetAccountText(PSID Sid, BOOL Ansi, PVOID *Text, DWORD *Size, TRUSTEE_TYPE *Type)
{
    DWORD NameLength = 0, DomainLength = 0, Error;
    PWSTR Domain, Name;
    SID_NAME_USE Use;
    int Length;

    *Text = NULL;
    if (LookupAccountSidW(NULL, Sid, NULL, &NameLength, NULL, &DomainLength, &Use))
        return ERROR_NONE_MAPPED;
    Error = GetLastError();
    if (Error != ERROR_INSUFFICIENT_BUFFER)
        return Error;

    Domain = LocalAlloc(LMEM_FIXED, ((SIZE_T)DomainLength + NameLength + 2) * sizeof(WCHAR));
    if (Domain == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;
    Name = Domain + DomainLength + 1;
    if (!LookupAccountSidW(NULL, Sid, Name, &NameLength, Domain, &DomainLength, &Use))
    {
        Error = GetLastError();
        LocalFree(Domain);
        return Error;
    }
    if (*Domain != 0)
    {
        Domain[DomainLength] = L'\\';
        MoveMemory(Domain + DomainLength + 1, Name, (NameLength + 1) * sizeof(WCHAR));
    }
    else
    {
        MoveMemory(Domain, Name, (NameLength + 1) * sizeof(WCHAR));
    }
    *Type = GetTrusteeTypeOfUse(Use);
    *Text = Domain;
    *Size = (lstrlenW(Domain) + 1) * sizeof(WCHAR);
    if (!Ansi)
        return ERROR_SUCCESS;

    *Text = NULL;
    Length = WideCharToMultiByte(CP_ACP, 0, Domain, -1, NULL, 0, NULL, NULL);
    if (Length > 0)
        *Text = LocalAlloc(LMEM_FIXED, Length);
    if (*Text != NULL)
        Length = WideCharToMultiByte(CP_ACP, 0, Domain, -1, *Text, Length, NULL, NULL);
    LocalFree(Domain);
    if (*Text == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;
    *Size = Length;
    return ERROR_SUCCESS;
}

static DWORD
GetNamedTrustee(PSID Sid, BOOL Ansi, PTRUSTEE_W *Trustee)
{
    TRUSTEE_TYPE Type;
    PVOID Text;
    DWORD Size, Error;

    *Trustee = NULL;
    if (Sid == NULL)
        return ERROR_SUCCESS;
    Error = GetAccountText(Sid, Ansi, &Text, &Size, &Type);
    if (Error != ERROR_SUCCESS)
        return Error;
    *Trustee = LocalAlloc(LPTR, sizeof(**Trustee) + Size);
    if (*Trustee != NULL)
    {
        (*Trustee)->TrusteeForm = TRUSTEE_IS_NAME;
        (*Trustee)->TrusteeType = Type;
        (*Trustee)->ptstrName = (PWSTR)(*Trustee + 1);
        CopyMemory(*Trustee + 1, Text, Size);
    }
    LocalFree(Text);
    return *Trustee != NULL ? ERROR_SUCCESS : ERROR_NOT_ENOUGH_MEMORY;
}

static DWORD
GetNamedEntries(PACL Acl, BOOL Ansi, PULONG Count, PEXPLICIT_ACCESS_W *List)
{
    PEXPLICIT_ACCESS_W Entries = NULL, Result = NULL;
    ULONG EntryCount = 0, Index;
    PVOID *Texts = NULL;
    SIZE_T Total;
    PBYTE Position;
    DWORD *Sizes, Error;

    *Count = 0;
    *List = NULL;
    Error = GetExplicitEntriesFromAclW(Acl, &EntryCount, &Entries);
    if (Error != ERROR_SUCCESS || EntryCount == 0)
        goto Cleanup;

    Total = EntryCount * sizeof(*Entries);
    Texts = LocalAlloc(LPTR, EntryCount * (sizeof(PVOID) + sizeof(DWORD)));
    if (Texts == NULL)
    {
        Error = ERROR_NOT_ENOUGH_MEMORY;
        goto Cleanup;
    }
    Sizes = (DWORD *)(Texts + EntryCount);
    for (Index = 0; Index < EntryCount; Index++)
    {
        /* TODO: Return the object types as TRUSTEE_IS_OBJECTS_AND_NAME */
        if (Entries[Index].Trustee.TrusteeForm != TRUSTEE_IS_SID)
        {
            Error = ERROR_NOT_SUPPORTED;
            goto Cleanup;
        }
        Error = GetAccountText(Entries[Index].Trustee.ptstrName, Ansi, &Texts[Index], &Sizes[Index],
                               &Entries[Index].Trustee.TrusteeType);
        if (Error != ERROR_SUCCESS)
            goto Cleanup;
        Total += Sizes[Index];
    }

    Result = LocalAlloc(LMEM_FIXED, Total);
    if (Result == NULL)
    {
        Error = ERROR_NOT_ENOUGH_MEMORY;
        goto Cleanup;
    }
    Position = (PBYTE)(Result + EntryCount);
    for (Index = 0; Index < EntryCount; Index++)
    {
        Result[Index] = Entries[Index];
        Result[Index].Trustee.TrusteeForm = TRUSTEE_IS_NAME;
        Result[Index].Trustee.ptstrName = (PWSTR)Position;
        CopyMemory(Position, Texts[Index], Sizes[Index]);
        Position += Sizes[Index];
    }
    *Count = EntryCount;
    *List = Result;

Cleanup:
    for (Index = 0; Texts != NULL && Index < EntryCount; Index++)
        LocalFree(Texts[Index]);
    LocalFree(Texts);
    LocalFree(Entries);
    return Error;
}

static DWORD
LookupParts(PTRUSTEE_W *Owner, PTRUSTEE_W *Group, PULONG AccessCount, PEXPLICIT_ACCESS_W *AccessList,
            PULONG AuditCount, PEXPLICIT_ACCESS_W *AuditList, PSECURITY_DESCRIPTOR Descriptor, BOOL Ansi)
{
    SECURITY_DESCRIPTOR_CONTROL Control;
    BOOL Present, Defaulted;
    DWORD Revision, Error;
    PACL Acl;
    PSID Sid;

    if (Owner != NULL)
        *Owner = NULL;
    if (Group != NULL)
        *Group = NULL;
    if (AccessCount != NULL)
        *AccessCount = 0;
    if (AccessList != NULL)
        *AccessList = NULL;
    if (AuditCount != NULL)
        *AuditCount = 0;
    if (AuditList != NULL)
        *AuditList = NULL;
    if (Descriptor == NULL || (AccessCount == NULL) != (AccessList == NULL) ||
        (AuditCount == NULL) != (AuditList == NULL))
        return ERROR_INVALID_PARAMETER;
    if (!IsValidSecurityDescriptor(Descriptor) ||
        !GetSecurityDescriptorControl(Descriptor, &Control, &Revision) || !(Control & SE_SELF_RELATIVE))
        return ERROR_INVALID_SECURITY_DESCR;

    Error = ERROR_SUCCESS;
    if (Owner != NULL)
        Error = GetSecurityDescriptorOwner(Descriptor, &Sid, &Defaulted) ?
                GetNamedTrustee(Sid, Ansi, Owner) : GetLastError();
    if (Error == ERROR_SUCCESS && Group != NULL)
        Error = GetSecurityDescriptorGroup(Descriptor, &Sid, &Defaulted) ?
                GetNamedTrustee(Sid, Ansi, Group) : GetLastError();
    if (Error == ERROR_SUCCESS && AccessList != NULL)
        Error = GetSecurityDescriptorDacl(Descriptor, &Present, &Acl, &Defaulted) ?
                GetNamedEntries(Present ? Acl : NULL, Ansi, AccessCount, AccessList) : GetLastError();
    if (Error == ERROR_SUCCESS && AuditList != NULL)
        Error = GetSecurityDescriptorSacl(Descriptor, &Present, &Acl, &Defaulted) ?
                GetNamedEntries(Present ? Acl : NULL, Ansi, AuditCount, AuditList) : GetLastError();
    if (Error == ERROR_SUCCESS)
        return ERROR_SUCCESS;

    if (Owner != NULL)
    {
        LocalFree(*Owner);
        *Owner = NULL;
    }
    if (Group != NULL)
    {
        LocalFree(*Group);
        *Group = NULL;
    }
    if (AccessList != NULL)
    {
        LocalFree(*AccessList);
        *AccessList = NULL;
        *AccessCount = 0;
    }
    return Error;
}

DWORD
WINAPI
LookupSecurityDescriptorPartsW(
    _Outptr_opt_ PTRUSTEE_W *Owner,
    _Outptr_opt_ PTRUSTEE_W *Group,
    _Out_opt_ PULONG AccessCount,
    _Outptr_opt_ PEXPLICIT_ACCESS_W *AccessList,
    _Out_opt_ PULONG AuditCount,
    _Outptr_opt_ PEXPLICIT_ACCESS_W *AuditList,
    _In_ PSECURITY_DESCRIPTOR Descriptor)
{
    return LookupParts(Owner, Group, AccessCount, AccessList, AuditCount, AuditList, Descriptor, FALSE);
}

DWORD
WINAPI
LookupSecurityDescriptorPartsA(
    _Outptr_opt_ PTRUSTEE_A *Owner,
    _Outptr_opt_ PTRUSTEE_A *Group,
    _Out_opt_ PULONG AccessCount,
    _Outptr_opt_ PEXPLICIT_ACCESS_A *AccessList,
    _Out_opt_ PULONG AuditCount,
    _Outptr_opt_ PEXPLICIT_ACCESS_A *AuditList,
    _In_ PSECURITY_DESCRIPTOR Descriptor)
{
    C_ASSERT(sizeof(EXPLICIT_ACCESS_A) == sizeof(EXPLICIT_ACCESS_W));

    return LookupParts((PTRUSTEE_W *)Owner, (PTRUSTEE_W *)Group, AccessCount, (PEXPLICIT_ACCESS_W *)AccessList,
                       AuditCount, (PEXPLICIT_ACCESS_W *)AuditList, Descriptor, TRUE);
}

BOOL
WINAPI
LookupPrivilegeDisplayNameA(
    _In_opt_ LPCSTR SystemName,
    _In_ LPCSTR Name,
    _Out_writes_opt_(*DisplayLength) LPSTR DisplayName,
    _Inout_ LPDWORD DisplayLength,
    _Out_ LPDWORD LanguageId)
{
    UNICODE_STRING SystemNameW = {0}, NameW = {0};
    DWORD Length = 0, Needed, Error = ERROR_NOT_ENOUGH_MEMORY;
    PWSTR Text = NULL;

    if (!RtlCreateUnicodeStringFromAsciiz(&NameW, Name) ||
        (SystemName != NULL && !RtlCreateUnicodeStringFromAsciiz(&SystemNameW, SystemName)))
        goto Cleanup;

    if (LookupPrivilegeDisplayNameW(SystemNameW.Buffer, NameW.Buffer, NULL, &Length, LanguageId))
    {
        Error = ERROR_INVALID_DATA;
        goto Cleanup;
    }
    Error = GetLastError();
    if (Error != ERROR_INSUFFICIENT_BUFFER)
        goto Cleanup;
    Text = LocalAlloc(LMEM_FIXED, Length * sizeof(WCHAR));
    if (Text == NULL)
    {
        Error = ERROR_NOT_ENOUGH_MEMORY;
        goto Cleanup;
    }
    if (!LookupPrivilegeDisplayNameW(SystemNameW.Buffer, NameW.Buffer, Text, &Length, LanguageId))
    {
        Error = GetLastError();
        goto Cleanup;
    }

    Needed = WideCharToMultiByte(CP_ACP, 0, Text, -1, NULL, 0, NULL, NULL);
    if (Needed == 0)
        Error = GetLastError();
    else if (DisplayName == NULL || *DisplayLength < Needed)
    {
        *DisplayLength = Needed;
        Error = ERROR_INSUFFICIENT_BUFFER;
    }
    else
    {
        WideCharToMultiByte(CP_ACP, 0, Text, -1, DisplayName, Needed, NULL, NULL);
        *DisplayLength = Needed - 1;
        Error = ERROR_SUCCESS;
    }

Cleanup:
    LocalFree(Text);
    RtlFreeUnicodeString(&SystemNameW);
    RtlFreeUnicodeString(&NameW);
    if (Error != ERROR_SUCCESS)
        SetLastError(Error);
    return Error == ERROR_SUCCESS;
}
