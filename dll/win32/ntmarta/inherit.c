/*
 * PROJECT:     LiberNT MARTA provider
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Find the objects that access control entries were inherited from
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ntmarta.h"

#define ACE_AUDIT_FLAGS (SUCCESSFUL_ACCESS_ACE_FLAG | FAILED_ACCESS_ACE_FLAG)
#define ACE_CHILD_FLAGS (OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE)

static BOOL
AccpSplitAce(PACE_HEADER Ace, PSID *Sid, PBYTE *Tail, ULONG *TailLength)
{
    ULONG Offset, SidLength;

    if (Ace->AceSize < FIELD_OFFSET(ACCESS_ALLOWED_OBJECT_ACE, ObjectType))
        return FALSE;
    Offset = AccpGetAceStructureSize(Ace);
    if (Offset == 0 || Offset + FIELD_OFFSET(SID, SubAuthority) > Ace->AceSize)
        return FALSE;
    *Sid = (PSID)((PBYTE)Ace + Offset);
    SidLength = GetSidLengthRequired(((PISID)*Sid)->SubAuthorityCount);
    if (SidLength > Ace->AceSize - Offset || !IsValidSid(*Sid))
        return FALSE;
    *Tail = (PBYTE)*Sid + SidLength;
    *TailLength = Ace->AceSize - Offset - SidLength;
    return TRUE;
}

static ACCESS_MASK
AccpMapMask(ACCESS_MASK Mask, PGENERIC_MAPPING Mapping)
{
    if (Mapping != NULL)
        RtlMapGenericMask(&Mask, Mapping);
    return Mask;
}

BOOL
AccpIsAceInheritedFrom(
    _In_ PACE_HEADER Child,
    _In_ PACE_HEADER Parent,
    _In_ BOOL Container,
    _In_ LONG Generation,
    _In_opt_ PSID Owner,
    _In_opt_ PSID Group,
    _In_opt_ PGENERIC_MAPPING Mapping)
{
    static SID CreatorOwner = {SID_REVISION, 1, {SECURITY_CREATOR_SID_AUTHORITY}, {SECURITY_CREATOR_OWNER_RID}};
    static SID CreatorGroup = {SID_REVISION, 1, {SECURITY_CREATOR_SID_AUTHORITY}, {SECURITY_CREATOR_GROUP_RID}};
    BYTE ParentFlags = Parent->AceFlags & ACE_CHILD_FLAGS, ChildFlags = Child->AceFlags & ACE_CHILD_FLAGS;
    BOOL Propagates = !(Parent->AceFlags & NO_PROPAGATE_INHERIT_ACE);
    BOOL Effective = !(Child->AceFlags & INHERIT_ONLY_ACE);
    ULONG ChildTailLength, ParentTailLength, HeadLength;
    PBYTE ChildTail, ParentTail;
    PSID ChildSid, ParentSid;

    if (Child->AceType != Parent->AceType || (Parent->AceFlags & INHERITED_ACE) ||
        (Child->AceFlags & ACE_AUDIT_FLAGS) != (Parent->AceFlags & ACE_AUDIT_FLAGS) ||
        (Generation > 1 && !Propagates))
        return FALSE;

    if (!Container)
    {
        if (!(ParentFlags & OBJECT_INHERIT_ACE) || ChildFlags != 0 || !Effective)
            return FALSE;
    }
    else
    {
        if (Effective && !(ParentFlags & CONTAINER_INHERIT_ACE))
            return FALSE;
        /* An entry for a creator or with generic rights is kept in two parts, one for the container itself */
        if (ChildFlags != 0 ? (!Propagates || ChildFlags != ParentFlags) : !Effective)
            return FALSE;
    }

    if (!AccpSplitAce(Child, &ChildSid, &ChildTail, &ChildTailLength) ||
        !AccpSplitAce(Parent, &ParentSid, &ParentTail, &ParentTailLength))
        return FALSE;
    if (AccpMapMask(((PACCESS_ALLOWED_ACE)Child)->Mask, Mapping) !=
        AccpMapMask(((PACCESS_ALLOWED_ACE)Parent)->Mask, Mapping))
        return FALSE;

    HeadLength = (ULONG)((PBYTE)ParentSid - (PBYTE)Parent) - FIELD_OFFSET(ACCESS_ALLOWED_ACE, SidStart);
    if (HeadLength != (ULONG)((PBYTE)ChildSid - (PBYTE)Child) - FIELD_OFFSET(ACCESS_ALLOWED_ACE, SidStart) ||
        memcmp(&((PACCESS_ALLOWED_ACE)Child)->SidStart, &((PACCESS_ALLOWED_ACE)Parent)->SidStart, HeadLength) != 0)
        return FALSE;
    if (ChildTailLength != ParentTailLength || memcmp(ChildTail, ParentTail, ChildTailLength) != 0)
        return FALSE;

    if (Effective && EqualSid(ParentSid, &CreatorOwner))
        return Owner != NULL && EqualSid(ChildSid, Owner);
    if (Effective && EqualSid(ParentSid, &CreatorGroup))
        return Group != NULL && EqualSid(ChildSid, Group);
    return EqualSid(ChildSid, ParentSid);
}

static PWSTR
AccpSkipComponent(PWSTR Name)
{
    while (*Name != 0 && *Name != L'\\')
        Name++;
    return *Name != 0 ? Name + 1 : Name;
}

BOOL
AccpCutToParent(
    _Inout_ PWSTR Name,
    _In_ BOOL File)
{
    PWSTR Root = Name, End = Name + wcslen(Name), Cut;

    if (File && wcsncmp(Root, L"\\\\?\\", 4) == 0)
    {
        Root += 4;
        if (_wcsnicmp(Root, L"UNC\\", 4) == 0)
            Root = AccpSkipComponent(AccpSkipComponent(Root + 4));
        else
            Root = AccpSkipComponent(Root);
    }
    else if (Root[0] == L'\\' && Root[1] == L'\\')
    {
        Root = AccpSkipComponent(AccpSkipComponent(Root + 2));
    }
    else
    {
        Root = AccpSkipComponent(Root);
    }

    while (End > Root && End[-1] == L'\\')
        End--;
    if (End <= Root)
        return FALSE;
    for (Cut = End; Cut > Root && Cut[-1] != L'\\'; Cut--);
    /* Only the root of a drive keeps its separator */
    if (Cut > Root || !File || Cut < Name + 2 || Cut[-2] != L':')
        Cut--;
    *Cut = 0;
    return TRUE;
}

static DWORD
AccpCopyObjectName(PCWSTR Name, BOOL File, PWSTR *Copy)
{
    DWORD Length, Written;

    Length = File ? GetFullPathNameW(Name, 0, NULL, NULL) : (DWORD)wcslen(Name) + 1;
    if (Length == 0)
        return GetLastError();
    *Copy = LocalAlloc(LMEM_FIXED, Length * sizeof(WCHAR));
    if (*Copy == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;
    if (!File)
    {
        CopyMemory(*Copy, Name, Length * sizeof(WCHAR));
        return ERROR_SUCCESS;
    }
    Written = GetFullPathNameW(Name, Length, *Copy, NULL);
    if (Written != 0 && Written < Length)
        return ERROR_SUCCESS;
    LocalFree(*Copy);
    *Copy = NULL;
    return ERROR_INVALID_NAME;
}

static DWORD
AccpMatchAncestor(PACL Acl, PACL AncestorAcl, PCWSTR Name, LONG Generation, BOOL Container, PSID Owner, PSID Group,
                  PGENERIC_MAPPING Mapping, PINHERITED_FROMW Sources, PULONG Open)
{
    PACE_HEADER Child, Parent;
    ULONG Index, Candidate;
    SIZE_T Size = (wcslen(Name) + 1) * sizeof(WCHAR);

    for (Index = 0; Index < Acl->AceCount; Index++)
    {
        if (Sources[Index].GenerationGap != -1 || !GetAce(Acl, Index, (PVOID *)&Child))
            continue;
        for (Candidate = 0; Candidate < AncestorAcl->AceCount; Candidate++)
        {
            if (!GetAce(AncestorAcl, Candidate, (PVOID *)&Parent) ||
                !AccpIsAceInheritedFrom(Child, Parent, Container, Generation, Owner, Group, Mapping))
                continue;
            Sources[Index].AncestorName = LocalAlloc(LMEM_FIXED, Size);
            if (Sources[Index].AncestorName == NULL)
                return ERROR_NOT_ENOUGH_MEMORY;
            CopyMemory(Sources[Index].AncestorName, Name, Size);
            Sources[Index].GenerationGap = Generation;
            (*Open)--;
            break;
        }
    }
    return ERROR_SUCCESS;
}

DWORD
WINAPI
AccGetInheritanceSource(
    _In_ LPWSTR ObjectName,
    _In_ SE_OBJECT_TYPE ObjectType,
    _In_ SECURITY_INFORMATION Information,
    _In_ BOOL Container,
    _In_opt_ GUID **ClassGuids,
    _In_ DWORD GuidCount,
    _In_ PACL Acl,
    _In_opt_ PFN_OBJECT_MGR_FUNCTS Functions,
    _In_ PGENERIC_MAPPING Mapping,
    _Out_ PINHERITED_FROMW Sources)
{
    BOOL File = ObjectType == SE_FILE_OBJECT, Sacl = Information == SACL_SECURITY_INFORMATION;
    PSECURITY_DESCRIPTOR Descriptor = NULL, AncestorDescriptor;
    SECURITY_DESCRIPTOR_CONTROL Control;
    PSID Owner = NULL, Group = NULL;
    ULONG Index, Open = 0;
    DWORD Error, Revision;
    PACE_HEADER Ace;
    PWSTR Name = NULL;
    LONG Generation;
    PACL AncestorAcl;

    if (ObjectName == NULL || *ObjectName == 0 || Acl == NULL || Sources == NULL ||
        (!Sacl && Information != DACL_SECURITY_INFORMATION))
        return ERROR_INVALID_PARAMETER;
    if (!File && ObjectType != SE_REGISTRY_KEY && ObjectType != SE_REGISTRY_WOW64_32KEY &&
        ObjectType != SE_REGISTRY_WOW64_64KEY)
        return ERROR_NOT_SUPPORTED;
    if (!IsValidAcl(Acl))
        return ERROR_INVALID_ACL;

    for (Index = 0; Index < Acl->AceCount; Index++)
    {
        if (!GetAce(Acl, Index, (PVOID *)&Ace))
            return ERROR_INVALID_ACL;
        Sources[Index].GenerationGap = (Ace->AceFlags & INHERITED_ACE) ? -1 : 0;
        Sources[Index].AncestorName = NULL;
        if (Ace->AceFlags & INHERITED_ACE)
            Open++;
    }

    Error = AccpCopyObjectName(ObjectName, File, &Name);
    if (Error != ERROR_SUCCESS)
        return Error;
    Error = AccRewriteGetNamedRights(Name, ObjectType, OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION,
                                     &Owner, &Group, NULL, NULL, &Descriptor);
    if (Error == ERROR_ACCESS_DENIED)
    {
        Owner = Group = NULL;
        Descriptor = NULL;
        Error = ERROR_SUCCESS;
    }

    for (Generation = 1; Error == ERROR_SUCCESS && Open != 0 && AccpCutToParent(Name, File); Generation++)
    {
        AncestorAcl = NULL;
        AncestorDescriptor = NULL;
        /* An ancestor that cannot be read may be the source of every entry that is still open */
        if (AccRewriteGetNamedRights(Name, ObjectType, Information, NULL, NULL, Sacl ? NULL : &AncestorAcl,
                                     Sacl ? &AncestorAcl : NULL, &AncestorDescriptor) != ERROR_SUCCESS)
            break;
        if (AncestorAcl != NULL)
            Error = AccpMatchAncestor(Acl, AncestorAcl, Name, Generation, Container,
                                      Owner, Group, Mapping, Sources, &Open);
        if (!GetSecurityDescriptorControl(AncestorDescriptor, &Control, &Revision) ||
            (Control & (Sacl ? SE_SACL_PROTECTED : SE_DACL_PROTECTED)))
            Open = 0;
        LocalFree(AncestorDescriptor);
    }

    if (Error != ERROR_SUCCESS)
        AccFreeIndexArray(Sources, Acl->AceCount, NULL);
    LocalFree(Descriptor);
    LocalFree(Name);
    return Error;
}
