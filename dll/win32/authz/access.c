/*
 * PROJECT:     LiberNT Authorization Framework
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Deciding what a client context may do with an object
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#define NDEBUG
#include <debug.h>

#define AUTHZP_OPERANDS 128
/* [MS-LSAD] 3.1.1.2.1 */
#define AUTHZP_SECURITY_PRIVILEGE 8
#define AUTHZP_TAKE_OWNERSHIP_PRIVILEGE 9
#define AUTHZP_NEVER_FROM_ACE (ACCESS_SYSTEM_SECURITY | MAXIMUM_ALLOWED)

typedef enum _AUTHZP_TRUTH
{
    AuthzpFalse,
    AuthzpTrue,
    AuthzpUnknown
} AUTHZP_TRUTH;

typedef enum _AUTHZP_SID_SET
{
    AuthzpSetGroups,
    AuthzpSetRestricted,
    AuthzpSetPackage
} AUTHZP_SID_SET;

typedef enum _AUTHZP_ACE_KIND
{
    AuthzpAceOther,
    AuthzpAceAllow,
    AuthzpAceDeny,
    AuthzpAceAudit
} AUTHZP_ACE_KIND;

typedef struct _AUTHZP_ACE
{
    AUTHZP_ACE_KIND Kind;
    BOOL Callback;
    ACCESS_MASK Mask;
    PISID Sid;
    GUID ObjectType;
    BOOL HasObjectType;
    PUCHAR Condition;
    ULONG ConditionLength;
} AUTHZP_ACE, *PAUTHZP_ACE;

typedef struct _AUTHZP_NODE
{
    ACCESS_MASK Granted;
    ACCESS_MASK Denied;
    ACCESS_MASK Result;
} AUTHZP_NODE, *PAUTHZP_NODE;

typedef struct _AUTHZP_CHECK
{
    PAUTHZ_CLIENT_CONTEXT Context;
    PAUTHZ_ACCESS_REQUEST Request;
    PACL ResourceSacl;
    PAUTHZP_NODE Nodes;
    ULONG NodeCount;
    AUTHZP_SID_SET Set;
    BOOL CallerIsOwner;
} AUTHZP_CHECK, *PAUTHZP_CHECK;

typedef enum _AUTHZP_OPERAND_KIND
{
    AuthzpOperandTruth,
    AuthzpOperandLiteral,
    AuthzpOperandAttribute,
    AuthzpOperandResource,
    AuthzpOperandMissing,
    AuthzpOperandUnknown
} AUTHZP_OPERAND_KIND;

typedef struct _AUTHZP_OPERAND
{
    AUTHZP_OPERAND_KIND Kind;
    AUTHZP_TRUTH Truth;
    PUCHAR Data;
    ULONG Length;
    PAUTHZP_ATTRIBUTE Attribute;
} AUTHZP_OPERAND, *PAUTHZP_OPERAND;

typedef struct _AUTHZP_SCALAR
{
    USHORT Type;
    BOOL Negative;
    BOOL CaseSensitive;
    AUTHZP_VALUE Value;
} AUTHZP_SCALAR, *PAUTHZP_SCALAR;

typedef enum _AUTHZP_NEXT
{
    AuthzpNextValue,
    AuthzpNextEnd,
    AuthzpNextInvalid
} AUTHZP_NEXT;

static const SID AuthzpOwnerRightsSid =
    {SID_REVISION, 1, {SECURITY_CREATOR_SID_AUTHORITY}, {SECURITY_CREATOR_OWNER_RIGHTS_RID}};
static const SID AuthzpSelfSid = {SID_REVISION, 1, {SECURITY_NT_AUTHORITY}, {SECURITY_PRINCIPAL_SELF_RID}};
static const SID AuthzpSystemSid = {SID_REVISION, 1, {SECURITY_NT_AUTHORITY}, {SECURITY_LOCAL_SYSTEM_RID}};

static
BOOL
AuthzpIsSid(
    _In_ PSID Sid,
    _In_ const SID *Known)
{
    return RtlEqualSid(Sid, (PSID)Known);
}

static
BOOL
AuthzpIsTwoPartSid(
    _In_ PISID Sid,
    _In_ UCHAR Authority,
    _In_ ULONG First,
    _In_ ULONG Second)
{
    static const UCHAR Zero[5] = {0};

    return Sid->SubAuthorityCount == 2 && Sid->IdentifierAuthority.Value[5] == Authority &&
           RtlEqualMemory(Sid->IdentifierAuthority.Value, Zero, sizeof(Zero)) &&
           *RtlSubAuthoritySid(Sid, 0) == First && *RtlSubAuthoritySid(Sid, 1) == Second;
}

static
BOOL
AuthzpAttributesMatch(
    _In_ DWORD Attributes,
    _In_ BOOL Deny)
{
    if (Attributes & SE_GROUP_USE_FOR_DENY_ONLY)
        return Deny;
    return (Attributes & SE_GROUP_ENABLED) != 0;
}

static
BOOL
AuthzpSidInList(
    _In_ PAUTHZP_SIDS List,
    _In_ PSID Sid,
    _In_ BOOL Deny)
{
    ULONG Index;

    for (Index = 0; Index < List->Count; Index++)
    {
        if (AuthzpAttributesMatch(List->Items[Index].Attributes, Deny) &&
            RtlEqualSid(List->Items[Index].Sid, Sid))
        {
            return TRUE;
        }
    }
    return FALSE;
}

static
BOOL
AuthzpClientHasSid(
    _In_ PAUTHZ_CLIENT_CONTEXT Context,
    _In_ PSID Sid,
    _In_ BOOL Deny)
{
    if (RtlEqualSid(Context->UserSid, Sid) &&
        (Deny || !(Context->UserAttributes & SE_GROUP_USE_FOR_DENY_ONLY)))
    {
        return TRUE;
    }
    return AuthzpSidInList(&Context->Groups, Sid, Deny);
}

static
BOOL
AuthzpSidMatches(
    _In_ PAUTHZP_CHECK Check,
    _In_ PSID Sid,
    _In_ BOOL Deny)
{
    PAUTHZ_CLIENT_CONTEXT Context = Check->Context;

    if (AuthzpIsSid(Sid, &AuthzpOwnerRightsSid))
        return Check->CallerIsOwner;

    if (AuthzpIsSid(Sid, &AuthzpSelfSid))
    {
        Sid = Check->Request->PrincipalSelfSid;
        if (Sid == NULL)
            return FALSE;
    }

    switch (Check->Set)
    {
        case AuthzpSetGroups:
            return AuthzpClientHasSid(Context, Sid, Deny);

        case AuthzpSetRestricted:
            return AuthzpSidInList(&Context->RestrictedSids, Sid, Deny);

        case AuthzpSetPackage:
            return RtlEqualSid(Context->AppContainerSid, Sid) ||
                   AuthzpIsTwoPartSid(Sid, 15, SECURITY_APP_PACKAGE_BASE_RID, SECURITY_BUILTIN_PACKAGE_ANY_PACKAGE) ||
                   AuthzpSidInList(&Context->CapabilitySids, Sid, Deny);
    }
    return FALSE;
}

/* CONDITIONAL EXPRESSIONS ([MS-DTYP] 2.4.4.17) *******************************/

static
BOOL
AuthzpReadUlong(
    _In_reads_bytes_(Length) PUCHAR Data,
    _In_ ULONG Length,
    _Inout_ PULONG Offset,
    _Out_ PULONG Value)
{
    if (Length - *Offset < sizeof(ULONG))
        return FALSE;
    RtlCopyMemory(Value, Data + *Offset, sizeof(ULONG));
    *Offset += sizeof(ULONG);
    return TRUE;
}

static
AUTHZP_NEXT
AuthzpReadLiteral(
    _In_reads_bytes_(Length) PUCHAR Data,
    _In_ ULONG Length,
    _Inout_ PULONG Offset,
    _Out_ PAUTHZP_SCALAR Scalar)
{
    UCHAR Token;
    PISID Sid;

    RtlZeroMemory(Scalar, sizeof(*Scalar));
    if (*Offset >= Length)
        return AuthzpNextEnd;

    Token = Data[(*Offset)++];
    switch (Token)
    {
        case 0x01:
        case 0x02:
        case 0x03:
        case 0x04:
            if (Length - *Offset < sizeof(ULONG64) + 2)
                return AuthzpNextInvalid;
            RtlCopyMemory(&Scalar->Value.Integer, Data + *Offset, sizeof(ULONG64));
            *Offset += sizeof(ULONG64);
            Scalar->Type = AUTHZ_SECURITY_ATTRIBUTE_TYPE_INT64;
            Scalar->Negative = Data[*Offset] == 0x02 && (LONG64)Scalar->Value.Integer < 0;
            *Offset += 2;
            return AuthzpNextValue;

        case 0x10:
            Scalar->Type = AUTHZ_SECURITY_ATTRIBUTE_TYPE_STRING;
            break;

        case 0x18:
            Scalar->Type = AUTHZ_SECURITY_ATTRIBUTE_TYPE_OCTET_STRING;
            break;

        case 0x51:
            Scalar->Type = AUTHZ_SECURITY_ATTRIBUTE_TYPE_SID;
            break;

        default:
            return AuthzpNextInvalid;
    }

    if (!AuthzpReadUlong(Data, Length, Offset, &Scalar->Value.Length) ||
        Length - *Offset < Scalar->Value.Length)
    {
        return AuthzpNextInvalid;
    }
    Scalar->Value.Data = Data + *Offset;
    *Offset += Scalar->Value.Length;

    if (Token == 0x10 && Scalar->Value.Length % sizeof(WCHAR) != 0)
        return AuthzpNextInvalid;

    if (Token == 0x51)
    {
        Sid = Scalar->Value.Data;
        if (Scalar->Value.Length < (ULONG)FIELD_OFFSET(SID, SubAuthority) || !RtlValidSid(Sid) ||
            RtlLengthSid(Sid) > Scalar->Value.Length)
        {
            return AuthzpNextInvalid;
        }
        Scalar->Value.Length = RtlLengthSid(Sid);
    }
    return AuthzpNextValue;
}

static
BOOL
AuthzpRelativeText(
    _In_reads_bytes_(Length) PUCHAR Data,
    _In_ ULONG Length,
    _In_ ULONG Offset,
    _Out_ PULONG TextLength)
{
    ULONG Position;
    WCHAR Character;

    for (Position = Offset; Position < Length && Length - Position >= sizeof(WCHAR); Position += sizeof(WCHAR))
    {
        RtlCopyMemory(&Character, Data + Position, sizeof(WCHAR));
        if (Character == UNICODE_NULL)
        {
            *TextLength = Position - Offset;
            return TRUE;
        }
    }
    return FALSE;
}

/* A CLAIM_SECURITY_ATTRIBUTE_RELATIVE_V1, whose offsets count from its own start */
static
AUTHZP_NEXT
AuthzpReadResourceValue(
    _In_reads_bytes_(Length) PUCHAR Data,
    _In_ ULONG Length,
    _In_ ULONG Index,
    _Out_ PAUTHZP_SCALAR Scalar)
{
    CLAIM_SECURITY_ATTRIBUTE_RELATIVE_V1 Claim;
    ULONG Offset, Slot;

    RtlZeroMemory(Scalar, sizeof(*Scalar));
    RtlCopyMemory(&Claim, Data, FIELD_OFFSET(CLAIM_SECURITY_ATTRIBUTE_RELATIVE_V1, Values));
    if (Index >= Claim.ValueCount)
        return AuthzpNextEnd;
    if (Index >= Length / sizeof(ULONG))
        return AuthzpNextInvalid;

    Slot = FIELD_OFFSET(CLAIM_SECURITY_ATTRIBUTE_RELATIVE_V1, Values) + Index * sizeof(ULONG);
    if (Slot > Length || !AuthzpReadUlong(Data, Length, &Slot, &Offset) || Offset > Length)
        return AuthzpNextInvalid;

    Scalar->Type = Claim.ValueType;
    Scalar->CaseSensitive = (Claim.Flags & CLAIM_SECURITY_ATTRIBUTE_VALUE_CASE_SENSITIVE) != 0;
    switch (Claim.ValueType)
    {
        case CLAIM_SECURITY_ATTRIBUTE_TYPE_INT64:
        case CLAIM_SECURITY_ATTRIBUTE_TYPE_UINT64:
        case CLAIM_SECURITY_ATTRIBUTE_TYPE_BOOLEAN:
            if (Length - Offset < sizeof(ULONG64))
                return AuthzpNextInvalid;
            RtlCopyMemory(&Scalar->Value.Integer, Data + Offset, sizeof(ULONG64));
            Scalar->Negative = Claim.ValueType == CLAIM_SECURITY_ATTRIBUTE_TYPE_INT64 &&
                               (LONG64)Scalar->Value.Integer < 0;
            return AuthzpNextValue;

        case CLAIM_SECURITY_ATTRIBUTE_TYPE_STRING:
            if (!AuthzpRelativeText(Data, Length, Offset, &Scalar->Value.Length))
                return AuthzpNextInvalid;
            Scalar->Value.Data = Data + Offset;
            return AuthzpNextValue;

        case CLAIM_SECURITY_ATTRIBUTE_TYPE_SID:
        case CLAIM_SECURITY_ATTRIBUTE_TYPE_OCTET_STRING:
            if (!AuthzpReadUlong(Data, Length, &Offset, &Scalar->Value.Length) ||
                Length - Offset < Scalar->Value.Length)
            {
                return AuthzpNextInvalid;
            }
            Scalar->Value.Data = Data + Offset;
            if (Claim.ValueType == CLAIM_SECURITY_ATTRIBUTE_TYPE_SID &&
                (Scalar->Value.Length < (ULONG)FIELD_OFFSET(SID, SubAuthority) ||
                 !RtlValidSid(Scalar->Value.Data) ||
                 RtlLengthSid(Scalar->Value.Data) != Scalar->Value.Length))
            {
                return AuthzpNextInvalid;
            }
            return AuthzpNextValue;

        default:
            return AuthzpNextInvalid;
    }
}

static
AUTHZP_NEXT
AuthzpNextScalar(
    _In_ PAUTHZP_OPERAND Operand,
    _Inout_ PULONG Position,
    _Out_ PAUTHZP_SCALAR Scalar)
{
    PAUTHZP_ATTRIBUTE Attribute;

    switch (Operand->Kind)
    {
        case AuthzpOperandLiteral:
            return AuthzpReadLiteral(Operand->Data, Operand->Length, Position, Scalar);

        case AuthzpOperandResource:
            return AuthzpReadResourceValue(Operand->Data, Operand->Length, (*Position)++, Scalar);

        case AuthzpOperandAttribute:
            Attribute = Operand->Attribute;
            RtlZeroMemory(Scalar, sizeof(*Scalar));
            if (*Position >= Attribute->ValueCount)
                return AuthzpNextEnd;
            Scalar->Type = Attribute->ValueType;
            Scalar->CaseSensitive = (Attribute->Flags & CLAIM_SECURITY_ATTRIBUTE_VALUE_CASE_SENSITIVE) != 0;
            Scalar->Value = Attribute->Values[(*Position)++];
            Scalar->Negative = Attribute->ValueType == AUTHZ_SECURITY_ATTRIBUTE_TYPE_INT64 &&
                               (LONG64)Scalar->Value.Integer < 0;
            return AuthzpNextValue;

        default:
            RtlZeroMemory(Scalar, sizeof(*Scalar));
            return AuthzpNextInvalid;
    }
}

static
BOOL
AuthzpIsNumber(
    _In_ USHORT Type)
{
    return Type == AUTHZ_SECURITY_ATTRIBUTE_TYPE_INT64 || Type == AUTHZ_SECURITY_ATTRIBUTE_TYPE_UINT64 ||
           Type == AUTHZ_SECURITY_ATTRIBUTE_TYPE_BOOLEAN;
}

/* FALSE when the two cannot be compared */
static
BOOL
AuthzpCompareScalars(
    _In_ PAUTHZP_SCALAR Left,
    _In_ PAUTHZP_SCALAR Right,
    _Out_ PLONG Order)
{
    ULONG Common, Index;

    *Order = 0;
    if (AuthzpIsNumber(Left->Type) && AuthzpIsNumber(Right->Type))
    {
        if (Left->Negative != Right->Negative)
            *Order = Left->Negative ? -1 : 1;
        else if (Left->Value.Integer != Right->Value.Integer)
            *Order = Left->Value.Integer < Right->Value.Integer ? -1 : 1;
        return TRUE;
    }

    if (Left->Type != Right->Type)
        return FALSE;

    switch (Left->Type)
    {
        case AUTHZ_SECURITY_ATTRIBUTE_TYPE_STRING:
            *Order = RtlCompareUnicodeStrings(Left->Value.Data, Left->Value.Length / sizeof(WCHAR),
                                              Right->Value.Data, Right->Value.Length / sizeof(WCHAR),
                                              !Left->CaseSensitive && !Right->CaseSensitive);
            return TRUE;

        case AUTHZ_SECURITY_ATTRIBUTE_TYPE_SID:
            *Order = RtlEqualSid(Left->Value.Data, Right->Value.Data) ? 0 : 1;
            return TRUE;

        case AUTHZ_SECURITY_ATTRIBUTE_TYPE_OCTET_STRING:
            Common = min(Left->Value.Length, Right->Value.Length);
            for (Index = 0; Index < Common && *Order == 0; Index++)
                *Order = (LONG)((PUCHAR)Left->Value.Data)[Index] - (LONG)((PUCHAR)Right->Value.Data)[Index];
            if (*Order == 0 && Left->Value.Length != Right->Value.Length)
                *Order = Left->Value.Length < Right->Value.Length ? -1 : 1;
            return TRUE;

        default:
            return FALSE;
    }
}

/* Whether every value of Inner is one of Outer, or with Any whether one of them is */
static
AUTHZP_TRUTH
AuthzpHoldsValues(
    _In_ PAUTHZP_OPERAND Outer,
    _In_ PAUTHZP_OPERAND Inner,
    _In_ BOOL Any)
{
    AUTHZP_SCALAR Wanted, Held;
    ULONG InnerPosition = 0, OuterPosition;
    BOOL Empty = TRUE, Found, AllFound = TRUE, OneFound = FALSE;
    AUTHZP_NEXT Next, OuterNext;
    LONG Order;

    while ((Next = AuthzpNextScalar(Inner, &InnerPosition, &Wanted)) == AuthzpNextValue)
    {
        Empty = FALSE;
        Found = FALSE;
        OuterPosition = 0;
        while ((OuterNext = AuthzpNextScalar(Outer, &OuterPosition, &Held)) == AuthzpNextValue)
        {
            if (!AuthzpCompareScalars(&Held, &Wanted, &Order))
                return AuthzpUnknown;
            if (Order == 0)
                Found = TRUE;
        }
        if (OuterNext == AuthzpNextInvalid || OuterPosition == 0)
            return AuthzpUnknown;
        if (Found)
            OneFound = TRUE;
        else
            AllFound = FALSE;
    }

    if (Next == AuthzpNextInvalid || Empty)
        return AuthzpUnknown;
    return (Any ? OneFound : AllFound) ? AuthzpTrue : AuthzpFalse;
}

static
AUTHZP_TRUTH
AuthzpNot(
    _In_ AUTHZP_TRUTH Truth)
{
    if (Truth == AuthzpUnknown)
        return AuthzpUnknown;
    return Truth == AuthzpTrue ? AuthzpFalse : AuthzpTrue;
}

static
AUTHZP_TRUTH
AuthzpAnd(
    _In_ AUTHZP_TRUTH Left,
    _In_ AUTHZP_TRUTH Right)
{
    if (Left == AuthzpFalse || Right == AuthzpFalse)
        return AuthzpFalse;
    return (Left == AuthzpTrue && Right == AuthzpTrue) ? AuthzpTrue : AuthzpUnknown;
}

static
AUTHZP_TRUTH
AuthzpSingleOrder(
    _In_ PAUTHZP_OPERAND Left,
    _In_ PAUTHZP_OPERAND Right,
    _Out_ PLONG Order)
{
    AUTHZP_SCALAR LeftValue, RightValue, More;
    ULONG LeftPosition = 0, RightPosition = 0;

    *Order = 0;
    if (AuthzpNextScalar(Left, &LeftPosition, &LeftValue) != AuthzpNextValue ||
        AuthzpNextScalar(Right, &RightPosition, &RightValue) != AuthzpNextValue ||
        AuthzpNextScalar(Left, &LeftPosition, &More) != AuthzpNextEnd ||
        AuthzpNextScalar(Right, &RightPosition, &More) != AuthzpNextEnd ||
        LeftValue.Type == AUTHZ_SECURITY_ATTRIBUTE_TYPE_SID ||
        !AuthzpCompareScalars(&LeftValue, &RightValue, Order))
    {
        return AuthzpUnknown;
    }
    return AuthzpTrue;
}

static
AUTHZP_TRUTH
AuthzpOperandTruthOf(
    _In_ PAUTHZP_OPERAND Operand)
{
    AUTHZP_SCALAR Value, More;
    ULONG Position = 0;

    if (Operand->Kind == AuthzpOperandTruth)
        return Operand->Truth;

    if ((Operand->Kind != AuthzpOperandAttribute && Operand->Kind != AuthzpOperandResource) ||
        AuthzpNextScalar(Operand, &Position, &Value) != AuthzpNextValue ||
        AuthzpNextScalar(Operand, &Position, &More) != AuthzpNextEnd)
    {
        return AuthzpUnknown;
    }
    if (AuthzpIsNumber(Value.Type))
        return Value.Value.Integer != 0 ? AuthzpTrue : AuthzpFalse;
    if (Value.Type == AUTHZ_SECURITY_ATTRIBUTE_TYPE_STRING)
        return Value.Value.Length != 0 ? AuthzpTrue : AuthzpFalse;
    return AuthzpUnknown;
}

static
AUTHZP_TRUTH
AuthzpMemberOf(
    _In_ PAUTHZP_CHECK Check,
    _In_ PAUTHZP_OPERAND Operand,
    _In_ BOOL Device,
    _In_ BOOL Any,
    _In_ BOOL Deny)
{
    AUTHZP_SCALAR Value;
    ULONG Position = 0;
    BOOL Empty = TRUE, All = TRUE, One = FALSE, Member;
    AUTHZP_NEXT Next;

    if (Operand->Kind != AuthzpOperandLiteral)
        return AuthzpUnknown;

    while ((Next = AuthzpNextScalar(Operand, &Position, &Value)) == AuthzpNextValue)
    {
        if (Value.Type != AUTHZ_SECURITY_ATTRIBUTE_TYPE_SID)
            return AuthzpUnknown;
        Empty = FALSE;
        if (Device)
            Member = AuthzpSidInList(&Check->Context->DeviceSids, Value.Value.Data, Deny);
        else
            Member = AuthzpClientHasSid(Check->Context, Value.Value.Data, Deny);
        if (Member)
            One = TRUE;
        else
            All = FALSE;
    }
    if (Next == AuthzpNextInvalid || Empty)
        return AuthzpUnknown;
    return (Any ? One : All) ? AuthzpTrue : AuthzpFalse;
}

static
PACE_HEADER
AuthzpNextAce(
    _In_ PACL Acl,
    _Inout_ PULONG Index,
    _Inout_ PULONG Offset)
{
    PACE_HEADER Ace;

    if (*Index >= Acl->AceCount)
        return NULL;
    if (*Index == 0)
        *Offset = sizeof(ACL);
    if (*Offset > Acl->AclSize || Acl->AclSize - *Offset < sizeof(ACE_HEADER))
        return NULL;
    Ace = (PACE_HEADER)((PUCHAR)Acl + *Offset);
    if (Ace->AceSize < sizeof(ACE_HEADER) || Ace->AceSize > Acl->AclSize - *Offset)
        return NULL;
    *Offset += Ace->AceSize;
    (*Index)++;
    return Ace;
}

static
BOOL
AuthzpSidFits(
    _In_ PUCHAR Data,
    _In_ ULONG Length)
{
    return Length >= (ULONG)FIELD_OFFSET(SID, SubAuthority) &&
           ((PISID)Data)->SubAuthorityCount <= SID_MAX_SUB_AUTHORITIES &&
           RtlLengthRequiredSid(((PISID)Data)->SubAuthorityCount) <= Length && RtlValidSid(Data);
}

static
VOID
AuthzpFindResourceAttribute(
    _In_ PAUTHZP_CHECK Check,
    _In_reads_bytes_(NameLength) PUCHAR Name,
    _In_ ULONG NameLength,
    _Inout_ PAUTHZP_OPERAND Operand)
{
    CLAIM_SECURITY_ATTRIBUTE_RELATIVE_V1 Claim;
    ULONG Index = 0, Offset = 0, Length, TextLength;
    PACE_HEADER Ace;
    PUCHAR Data;

    if (Check->ResourceSacl == NULL)
        return;

    while ((Ace = AuthzpNextAce(Check->ResourceSacl, &Index, &Offset)) != NULL)
    {
        if (Ace->AceType != SYSTEM_RESOURCE_ATTRIBUTE_ACE_TYPE || (Ace->AceFlags & INHERIT_ONLY_ACE) ||
            Ace->AceSize < FIELD_OFFSET(SYSTEM_RESOURCE_ATTRIBUTE_ACE, SidStart))
        {
            continue;
        }
        Data = (PUCHAR)&((PSYSTEM_RESOURCE_ATTRIBUTE_ACE)Ace)->SidStart;
        Length = Ace->AceSize - FIELD_OFFSET(SYSTEM_RESOURCE_ATTRIBUTE_ACE, SidStart);
        if (!AuthzpSidFits(Data, Length))
            continue;
        Length -= RtlLengthSid(Data);
        Data += RtlLengthSid(Data);
        if (Length < (ULONG)FIELD_OFFSET(CLAIM_SECURITY_ATTRIBUTE_RELATIVE_V1, Values))
            continue;
        RtlCopyMemory(&Claim, Data, FIELD_OFFSET(CLAIM_SECURITY_ATTRIBUTE_RELATIVE_V1, Values));
        if (Claim.ValueCount == 0 || (Claim.Flags & CLAIM_SECURITY_ATTRIBUTE_DISABLED) ||
            !AuthzpRelativeText(Data, Length, Claim.Name, &TextLength) || TextLength != NameLength ||
            RtlCompareUnicodeStrings((PWCH)(Data + Claim.Name), TextLength / sizeof(WCHAR),
                                     (PWCH)Name, NameLength / sizeof(WCHAR), TRUE) != 0)
        {
            continue;
        }
        Operand->Kind = AuthzpOperandResource;
        Operand->Data = Data;
        Operand->Length = Length;
        return;
    }
}

static
VOID
AuthzpFindAttribute(
    _In_ PAUTHZP_ATTRIBUTES List,
    _In_reads_bytes_(NameLength) PUCHAR Name,
    _In_ ULONG NameLength,
    _In_ BOOL Deny,
    _Inout_ PAUTHZP_OPERAND Operand)
{
    PAUTHZP_ATTRIBUTE Attribute;
    ULONG Index;

    for (Index = 0; Index < List->Count; Index++)
    {
        Attribute = &List->Items[Index];
        if (Attribute->ValueCount == 0 || (Attribute->Flags & CLAIM_SECURITY_ATTRIBUTE_DISABLED) ||
            (!Deny && (Attribute->Flags & CLAIM_SECURITY_ATTRIBUTE_USE_FOR_DENY_ONLY)) ||
            RtlCompareUnicodeStrings(Attribute->Name, wcslen(Attribute->Name),
                                     (PWCH)Name, NameLength / sizeof(WCHAR), TRUE) != 0)
        {
            continue;
        }
        Operand->Kind = AuthzpOperandAttribute;
        Operand->Attribute = Attribute;
        return;
    }
}

static
AUTHZP_TRUTH
AuthzpRelation(
    _In_ UCHAR Token,
    _In_ PAUTHZP_OPERAND Left,
    _In_ PAUTHZP_OPERAND Right)
{
    AUTHZP_TRUTH Truth;
    LONG Order;

    if (Left->Kind == AuthzpOperandTruth || Left->Kind == AuthzpOperandLiteral ||
        Left->Kind == AuthzpOperandMissing || Left->Kind == AuthzpOperandUnknown ||
        Right->Kind == AuthzpOperandTruth || Right->Kind == AuthzpOperandMissing ||
        Right->Kind == AuthzpOperandUnknown)
    {
        return AuthzpUnknown;
    }

    switch (Token)
    {
        case 0x80:
        case 0x81:
            Truth = AuthzpAnd(AuthzpHoldsValues(Left, Right, FALSE), AuthzpHoldsValues(Right, Left, FALSE));
            return Token == 0x80 ? Truth : AuthzpNot(Truth);

        case 0x86:
        case 0x8E:
            Truth = AuthzpHoldsValues(Left, Right, FALSE);
            return Token == 0x86 ? Truth : AuthzpNot(Truth);

        case 0x88:
        case 0x8F:
            Truth = AuthzpHoldsValues(Left, Right, TRUE);
            return Token == 0x88 ? Truth : AuthzpNot(Truth);

        default:
            break;
    }

    if (AuthzpSingleOrder(Left, Right, &Order) != AuthzpTrue)
        return AuthzpUnknown;
    switch (Token)
    {
        case 0x82: return Order < 0 ? AuthzpTrue : AuthzpFalse;
        case 0x83: return Order <= 0 ? AuthzpTrue : AuthzpFalse;
        case 0x84: return Order > 0 ? AuthzpTrue : AuthzpFalse;
        case 0x85: return Order >= 0 ? AuthzpTrue : AuthzpFalse;
        default: return AuthzpUnknown;
    }
}

static
BOOL
AuthzpIsExpression(
    _In_reads_bytes_(Length) PUCHAR Data,
    _In_ ULONG Length)
{
    return Length >= 4 && Data[0] == 'a' && Data[1] == 'r' && Data[2] == 't' && Data[3] == 'x';
}

static
AUTHZP_TRUTH
AuthzpEvaluateExpression(
    _In_ PAUTHZP_CHECK Check,
    _In_reads_bytes_(Length) PUCHAR Data,
    _In_ ULONG Length,
    _In_ BOOL Deny)
{
    AUTHZP_OPERAND Stack[AUTHZP_OPERANDS];
    AUTHZP_OPERAND Result;
    AUTHZP_SCALAR Scalar;
    AUTHZP_TRUTH Left, Right;
    ULONG Depth = 0, Offset = 4, Start, Size;
    UCHAR Token;

    while (Offset < Length)
    {
        Token = Data[Offset];
        if (Token == 0)
        {
            Offset++;
            continue;
        }

        RtlZeroMemory(&Result, sizeof(Result));
        Result.Kind = AuthzpOperandTruth;
        Start = Offset++;

        if (Token < 0x80 || Token >= 0xF8)
        {
            if (Token >= 0xF8 || Token == 0x50)
            {
                if (!AuthzpReadUlong(Data, Length, &Offset, &Size) || Length - Offset < Size)
                    return AuthzpUnknown;
                if (Token == 0x50)
                {
                    Result.Kind = AuthzpOperandLiteral;
                    Result.Data = Data + Offset;
                    Result.Length = Size;
                }
                else
                {
                    if (Size == 0 || Size % sizeof(WCHAR) != 0)
                        return AuthzpUnknown;
                    Result.Kind = AuthzpOperandMissing;
                    switch (Token)
                    {
                        case 0xF8:
                            if (Check->Context->LocalAttributesUnknown)
                                Result.Kind = AuthzpOperandUnknown;
                            AuthzpFindAttribute(&Check->Context->LocalAttributes, Data + Offset, Size, Deny, &Result);
                            break;
                        case 0xF9:
                            AuthzpFindAttribute(&Check->Context->UserClaims, Data + Offset, Size, Deny, &Result);
                            break;
                        case 0xFA:
                            AuthzpFindResourceAttribute(Check, Data + Offset, Size, &Result);
                            break;
                        case 0xFB:
                            AuthzpFindAttribute(&Check->Context->DeviceClaims, Data + Offset, Size, Deny, &Result);
                            break;
                        default:
                            return AuthzpUnknown;
                    }
                }
                Offset += Size;
            }
            else
            {
                Offset = Start;
                if (AuthzpReadLiteral(Data, Length, &Offset, &Scalar) != AuthzpNextValue)
                    return AuthzpUnknown;
                Result.Kind = AuthzpOperandLiteral;
                Result.Data = Data + Start;
                Result.Length = Offset - Start;
            }
        }
        else if (Token == 0x87 || Token == 0x8D || Token == 0xA2 ||
                 (Token >= 0x89 && Token <= 0x8C) || (Token >= 0x90 && Token <= 0x93))
        {
            if (Depth < 1)
                return AuthzpUnknown;
            Depth--;
            switch (Token)
            {
                case 0x87:
                case 0x8D:
                    if (Stack[Depth].Kind == AuthzpOperandMissing)
                        Result.Truth = AuthzpFalse;
                    else if (Stack[Depth].Kind == AuthzpOperandAttribute || Stack[Depth].Kind == AuthzpOperandResource)
                        Result.Truth = AuthzpTrue;
                    else
                        Result.Truth = AuthzpUnknown;
                    if (Token == 0x8D)
                        Result.Truth = AuthzpNot(Result.Truth);
                    break;

                case 0xA2:
                    Result.Truth = AuthzpNot(AuthzpOperandTruthOf(&Stack[Depth]));
                    break;

                default:
                {
                    UCHAR Operation = Token >= 0x90 ? Token - 0x90 : Token - 0x89;

                    Result.Truth = AuthzpMemberOf(Check, &Stack[Depth], (Operation & 1) != 0,
                                                  (Operation & 2) != 0, Deny);
                    if (Token >= 0x90)
                        Result.Truth = AuthzpNot(Result.Truth);
                    break;
                }
            }
        }
        else
        {
            if (Depth < 2)
                return AuthzpUnknown;
            Depth -= 2;
            if (Token == 0xA0 || Token == 0xA1)
            {
                Left = AuthzpOperandTruthOf(&Stack[Depth]);
                Right = AuthzpOperandTruthOf(&Stack[Depth + 1]);
                if (Token == 0xA0)
                    Result.Truth = AuthzpAnd(Left, Right);
                else
                    Result.Truth = AuthzpNot(AuthzpAnd(AuthzpNot(Left), AuthzpNot(Right)));
            }
            else if ((Token >= 0x80 && Token <= 0x86) || Token == 0x88 || Token == 0x8E || Token == 0x8F)
            {
                Result.Truth = AuthzpRelation(Token, &Stack[Depth], &Stack[Depth + 1]);
            }
            else
            {
                return AuthzpUnknown;
            }
        }

        if (Depth >= AUTHZP_OPERANDS)
            return AuthzpUnknown;
        Stack[Depth++] = Result;
    }

    return Depth == 1 ? AuthzpOperandTruthOf(&Stack[0]) : AuthzpUnknown;
}

/* ACCESS CONTROL LISTS *******************************************************/

static
BOOL
AuthzpParseAce(
    _In_ PACE_HEADER Header,
    _Out_ PAUTHZP_ACE Ace)
{
    BOOL Object = FALSE;
    ULONG Offset = FIELD_OFFSET(ACCESS_ALLOWED_ACE, SidStart), Flags;
    PUCHAR Data = (PUCHAR)Header;

    RtlZeroMemory(Ace, sizeof(*Ace));
    switch (Header->AceType)
    {
        case ACCESS_ALLOWED_CALLBACK_ACE_TYPE:
            Ace->Callback = TRUE;
        case ACCESS_ALLOWED_ACE_TYPE:
            Ace->Kind = AuthzpAceAllow;
            break;
        case ACCESS_ALLOWED_CALLBACK_OBJECT_ACE_TYPE:
            Ace->Callback = TRUE;
        case ACCESS_ALLOWED_OBJECT_ACE_TYPE:
            Ace->Kind = AuthzpAceAllow;
            Object = TRUE;
            break;
        case ACCESS_DENIED_CALLBACK_ACE_TYPE:
            Ace->Callback = TRUE;
        case ACCESS_DENIED_ACE_TYPE:
            Ace->Kind = AuthzpAceDeny;
            break;
        case ACCESS_DENIED_CALLBACK_OBJECT_ACE_TYPE:
            Ace->Callback = TRUE;
        case ACCESS_DENIED_OBJECT_ACE_TYPE:
            Ace->Kind = AuthzpAceDeny;
            Object = TRUE;
            break;
        case SYSTEM_AUDIT_CALLBACK_ACE_TYPE:
            Ace->Callback = TRUE;
        case SYSTEM_AUDIT_ACE_TYPE:
            Ace->Kind = AuthzpAceAudit;
            break;
        case SYSTEM_AUDIT_CALLBACK_OBJECT_ACE_TYPE:
            Ace->Callback = TRUE;
        case SYSTEM_AUDIT_OBJECT_ACE_TYPE:
            Ace->Kind = AuthzpAceAudit;
            Object = TRUE;
            break;
        default:
            Ace->Kind = AuthzpAceOther;
            return TRUE;
    }

    if (Header->AceSize < Offset)
        return FALSE;
    Ace->Mask = ((PACCESS_ALLOWED_ACE)Header)->Mask;

    if (Object)
    {
        Offset = FIELD_OFFSET(ACCESS_ALLOWED_OBJECT_ACE, ObjectType);
        if (Header->AceSize < Offset)
            return FALSE;
        Flags = ((PACCESS_ALLOWED_OBJECT_ACE)Header)->Flags;
        if (Flags & ACE_OBJECT_TYPE_PRESENT)
        {
            if (Header->AceSize - Offset < sizeof(GUID))
                return FALSE;
            RtlCopyMemory(&Ace->ObjectType, Data + Offset, sizeof(GUID));
            Ace->HasObjectType = TRUE;
            Offset += sizeof(GUID);
        }
        if (Flags & ACE_INHERITED_OBJECT_TYPE_PRESENT)
        {
            if (Header->AceSize - Offset < sizeof(GUID))
                return FALSE;
            Offset += sizeof(GUID);
        }
    }

    if (!AuthzpSidFits(Data + Offset, Header->AceSize - Offset))
        return FALSE;
    Ace->Sid = (PISID)(Data + Offset);
    Offset += RtlLengthSid(Ace->Sid);
    Ace->Condition = Data + Offset;
    Ace->ConditionLength = Header->AceSize - Offset;
    return TRUE;
}

/* The entries of the object type list an ACE speaks for, FALSE when there is none */
static
BOOL
AuthzpAceScope(
    _In_ PAUTHZP_CHECK Check,
    _In_ PAUTHZP_ACE Ace,
    _Out_ PULONG First,
    _Out_ PULONG End)
{
    POBJECT_TYPE_LIST List = Check->Request->ObjectTypeList;
    ULONG Index;

    *First = 0;
    *End = Check->NodeCount;
    if (!Ace->HasObjectType)
        return TRUE;
    if (List == NULL || Check->Request->ObjectTypeListLength == 0)
        return FALSE;

    for (Index = 0; Index < Check->NodeCount; Index++)
    {
        if (!RtlEqualMemory(List[Index].ObjectType, &Ace->ObjectType, sizeof(GUID)))
            continue;
        *First = Index;
        for (Index++; Index < Check->NodeCount && List[Index].Level > List[*First].Level; Index++);
        *End = Index;
        return TRUE;
    }
    return FALSE;
}

static
DWORD
AuthzpAceApplies(
    _In_ PAUTHZP_CHECK Check,
    _In_ PACE_HEADER Header,
    _In_ PAUTHZP_ACE Ace,
    _Out_ PBOOL Applies)
{
    PAUTHZ_RESMAN Manager = (PAUTHZ_RESMAN)Check->Context->AuthzResourceManager;
    BOOL Restricting = Ace->Kind != AuthzpAceAllow;
    AUTHZP_TRUTH Truth;
    DWORD Error;

    *Applies = FALSE;
    if (!AuthzpSidMatches(Check, Ace->Sid, Restricting))
        return ERROR_SUCCESS;

    if (!Ace->Callback)
    {
        *Applies = TRUE;
        return ERROR_SUCCESS;
    }

    if (AuthzpIsExpression(Ace->Condition, Ace->ConditionLength))
    {
        Truth = AuthzpEvaluateExpression(Check, Ace->Condition, Ace->ConditionLength, Restricting);
        *Applies = Restricting ? Truth != AuthzpFalse : Truth == AuthzpTrue;
        return ERROR_SUCCESS;
    }

    if (Manager == NULL || Manager->pfnAccessCheck == NULL)
    {
        *Applies = Restricting;
        return ERROR_SUCCESS;
    }

    SetLastError(ERROR_SUCCESS);
    if (!Manager->pfnAccessCheck((AUTHZ_CLIENT_CONTEXT_HANDLE)Check->Context, Header,
                                 Check->Request->OptionalArguments, Applies))
    {
        Error = GetLastError();
        *Applies = FALSE;
        return Error != ERROR_SUCCESS ? Error : ERROR_ACCESS_DENIED;
    }
    return ERROR_SUCCESS;
}

/* A right is held on an entry above when all entries below hold it, and refused there when one below refuses it */
static
VOID
AuthzpUpdateParents(
    _In_ PAUTHZP_CHECK Check,
    _In_ ULONG Index,
    _In_ ACCESS_MASK Denied)
{
    POBJECT_TYPE_LIST List = Check->Request->ObjectTypeList;
    ACCESS_MASK Common;
    ULONG Child;

    while (Index > 0)
    {
        ULONG Level = List[Index].Level;

        do
            Index--;
        while (List[Index].Level >= Level);

        Check->Nodes[Index].Denied |= Denied & ~Check->Nodes[Index].Granted;

        Common = MAXULONG;
        for (Child = Index + 1; Child < Check->NodeCount && List[Child].Level > List[Index].Level; Child++)
        {
            if (List[Child].Level == Level)
                Common &= Check->Nodes[Child].Granted;
        }
        Check->Nodes[Index].Granted |= Common & ~Check->Nodes[Index].Denied;
    }
}

static
DWORD
AuthzpWalkDacl(
    _In_ PAUTHZP_CHECK Check,
    _In_ PACL Dacl)
{
    ULONG Index = 0, Offset = 0, First, End, Node;
    PACE_HEADER Header;
    ACCESS_MASK Mask, Denied;
    AUTHZP_ACE Ace;
    BOOL Applies;
    DWORD Error;

    while ((Header = AuthzpNextAce(Dacl, &Index, &Offset)) != NULL)
    {
        if (Header->AceFlags & INHERIT_ONLY_ACE)
            continue;
        if (!AuthzpParseAce(Header, &Ace))
            return ERROR_INVALID_ACL;
        if ((Ace.Kind != AuthzpAceAllow && Ace.Kind != AuthzpAceDeny) ||
            !AuthzpAceScope(Check, &Ace, &First, &End))
        {
            continue;
        }
        Error = AuthzpAceApplies(Check, Header, &Ace, &Applies);
        if (Error != ERROR_SUCCESS)
            return Error;
        if (!Applies)
            continue;

        Mask = Ace.Mask & ~AUTHZP_NEVER_FROM_ACE;
        Denied = 0;
        for (Node = First; Node < End; Node++)
        {
            if (Ace.Kind == AuthzpAceAllow)
            {
                Check->Nodes[Node].Granted |= Mask & ~Check->Nodes[Node].Denied;
            }
            else
            {
                Check->Nodes[Node].Denied |= Mask & ~Check->Nodes[Node].Granted;
                Denied |= Check->Nodes[Node].Denied & Mask;
            }
        }
        AuthzpUpdateParents(Check, First, Denied);
    }
    return Index == Dacl->AceCount ? ERROR_SUCCESS : ERROR_INVALID_ACL;
}

static
BOOL
AuthzpNamesOwnerRights(
    _In_ PACL Dacl)
{
    ULONG Index = 0, Offset = 0;
    PACE_HEADER Header;
    AUTHZP_ACE Ace;

    while ((Header = AuthzpNextAce(Dacl, &Index, &Offset)) != NULL)
    {
        if (!(Header->AceFlags & INHERIT_ONLY_ACE) && AuthzpParseAce(Header, &Ace) &&
            (Ace.Kind == AuthzpAceAllow || Ace.Kind == AuthzpAceDeny) &&
            AuthzpIsSid(Ace.Sid, &AuthzpOwnerRightsSid))
        {
            return TRUE;
        }
    }
    return FALSE;
}

static
DWORD
AuthzpGetDacl(
    _In_ PSECURITY_DESCRIPTOR SecurityDescriptor,
    _Out_ PACL *Dacl)
{
    BOOLEAN Present = FALSE, Defaulted;

    *Dacl = NULL;
    if (SecurityDescriptor == NULL || !RtlValidSecurityDescriptor(SecurityDescriptor) ||
        !NT_SUCCESS(RtlGetDaclSecurityDescriptor(SecurityDescriptor, &Present, Dacl, &Defaulted)))
    {
        return ERROR_INVALID_PARAMETER;
    }
    if (!Present)
        *Dacl = NULL;
    return ERROR_SUCCESS;
}

static
PACL
AuthzpGetSacl(
    _In_ PSECURITY_DESCRIPTOR SecurityDescriptor)
{
    BOOLEAN Present = FALSE, Defaulted;
    PACL Sacl = NULL;

    if (!NT_SUCCESS(RtlGetSaclSecurityDescriptor(SecurityDescriptor, &Present, &Sacl, &Defaulted)) || !Present)
        return NULL;
    return Sacl;
}

/* Takes out of Result what one object description does not give to each set of SIDs that has to agree */
static
DWORD
AuthzpApplyDescriptors(
    _In_ PAUTHZP_CHECK Check,
    _In_ PSID Owner,
    _In_ PSECURITY_DESCRIPTOR SecurityDescriptor,
    _In_reads_opt_(OptionalCount) PSECURITY_DESCRIPTOR *OptionalDescriptors,
    _In_ DWORD OptionalCount)
{
    static const AUTHZP_SID_SET Sets[] = {AuthzpSetGroups, AuthzpSetRestricted, AuthzpSetPackage};
    PACL Dacl, Optional;
    ULONG Pass, Node;
    ACCESS_MASK Initial;
    BOOL OwnerRights;
    DWORD Index, Error;

    Error = AuthzpGetDacl(SecurityDescriptor, &Dacl);
    if (Error != ERROR_SUCCESS)
        return Error;

    OwnerRights = Dacl != NULL && AuthzpNamesOwnerRights(Dacl);
    for (Index = 0; Index < OptionalCount; Index++)
    {
        Error = AuthzpGetDacl(OptionalDescriptors[Index], &Optional);
        if (Error != ERROR_SUCCESS)
            return Error;
        if (Optional != NULL && AuthzpNamesOwnerRights(Optional))
            OwnerRights = TRUE;
    }

    if (Dacl == NULL)
        return ERROR_SUCCESS;

    for (Pass = 0; Pass < RTL_NUMBER_OF(Sets); Pass++)
    {
        if ((Sets[Pass] == AuthzpSetRestricted && Check->Context->RestrictedSids.Count == 0) ||
            (Sets[Pass] == AuthzpSetPackage && Check->Context->AppContainerSid == NULL))
        {
            continue;
        }

        Check->Set = Sets[Pass];
        Check->CallerIsOwner = FALSE;
        Check->CallerIsOwner = AuthzpSidMatches(Check, Owner, FALSE);
        Initial = (Check->CallerIsOwner && !OwnerRights) ? READ_CONTROL | WRITE_DAC : 0;
        for (Node = 0; Node < Check->NodeCount; Node++)
        {
            Check->Nodes[Node].Granted = Initial;
            Check->Nodes[Node].Denied = 0;
        }

        Error = AuthzpWalkDacl(Check, Dacl);
        for (Index = 0; Index < OptionalCount && Error == ERROR_SUCCESS; Index++)
        {
            Error = AuthzpGetDacl(OptionalDescriptors[Index], &Optional);
            if (Error == ERROR_SUCCESS && Optional != NULL)
                Error = AuthzpWalkDacl(Check, Optional);
        }
        if (Error != ERROR_SUCCESS)
            return Error;

        for (Node = 0; Node < Check->NodeCount; Node++)
            Check->Nodes[Node].Result &= Check->Nodes[Node].Granted;
    }
    return ERROR_SUCCESS;
}

/* CENTRAL ACCESS POLICIES ****************************************************/

/* What applies when the policy an object names cannot be found: the owner, administrators and the system */
static
VOID
AuthzpApplyRecoveryPolicy(
    _In_ PAUTHZP_CHECK Check,
    _In_ PSID Owner)
{
    PAUTHZ_CLIENT_CONTEXT Context = Check->Context;
    ULONG Node, Index;

    if (AuthzpClientHasSid(Context, Owner, FALSE) || AuthzpClientHasSid(Context, (PSID)&AuthzpSystemSid, FALSE))
        return;
    for (Index = 0; Index < Context->Groups.Count; Index++)
    {
        if (AuthzpAttributesMatch(Context->Groups.Items[Index].Attributes, FALSE) &&
            AuthzpIsTwoPartSid(Context->Groups.Items[Index].Sid, 5, SECURITY_BUILTIN_DOMAIN_RID,
                               DOMAIN_ALIAS_RID_ADMINS))
        {
            return;
        }
    }
    for (Node = 0; Node < Check->NodeCount; Node++)
        Check->Nodes[Node].Result = 0;
}

static
DWORD
AuthzpApplyPolicy(
    _In_ PAUTHZP_CHECK Check,
    _In_ PSID Owner,
    _In_opt_ PCENTRAL_ACCESS_POLICY Policy)
{
    PCENTRAL_ACCESS_POLICY_ENTRY Entry;
    ULONG Index;
    DWORD Error;

    if (Policy == NULL)
    {
        AuthzpApplyRecoveryPolicy(Check, Owner);
        return ERROR_SUCCESS;
    }

    for (Index = 0; Index < Policy->CAPECount; Index++)
    {
        Entry = Policy->CAPEs[Index];
        if (Entry->LengthAppliesTo != 0 && AuthzpIsExpression(Entry->AppliesTo, Entry->LengthAppliesTo) &&
            AuthzpEvaluateExpression(Check, Entry->AppliesTo, Entry->LengthAppliesTo, TRUE) == AuthzpFalse)
        {
            continue;
        }
        Error = AuthzpApplyDescriptors(Check, Owner, Entry->SD, NULL, 0);
        if (Error != ERROR_SUCCESS)
            return Error;
    }
    return ERROR_SUCCESS;
}

static
DWORD
AuthzpApplyCentralPolicies(
    _In_ PAUTHZP_CHECK Check,
    _In_ PSID Owner)
{
    PAUTHZ_RESMAN Manager = (PAUTHZ_RESMAN)Check->Context->AuthzResourceManager;
    ULONG Index = 0, Offset = 0;
    PACE_HEADER Header;
    PVOID Policy;
    PUCHAR Sid;
    BOOL Applicable;
    DWORD Error;

    /* TODO: the policies of the local security authority are not asked for without a callback */
    if (Manager == NULL || Manager->pfnGetCentralAccessPolicy == NULL || Check->ResourceSacl == NULL ||
        (Manager->flags & AUTHZ_RM_FLAG_NO_CENTRAL_ACCESS_POLICIES))
    {
        return ERROR_SUCCESS;
    }

    while ((Header = AuthzpNextAce(Check->ResourceSacl, &Index, &Offset)) != NULL)
    {
        if (Header->AceType != SYSTEM_SCOPED_POLICY_ID_ACE_TYPE || (Header->AceFlags & INHERIT_ONLY_ACE))
            continue;
        if (Header->AceSize < FIELD_OFFSET(SYSTEM_SCOPED_POLICY_ID_ACE, SidStart))
            return ERROR_INVALID_ACL;
        Sid = (PUCHAR)&((PSYSTEM_SCOPED_POLICY_ID_ACE)Header)->SidStart;
        if (!AuthzpSidFits(Sid, Header->AceSize - FIELD_OFFSET(SYSTEM_SCOPED_POLICY_ID_ACE, SidStart)))
            return ERROR_INVALID_ACL;

        Applicable = TRUE;
        Policy = NULL;
        SetLastError(ERROR_SUCCESS);
        if (!Manager->pfnGetCentralAccessPolicy((AUTHZ_CLIENT_CONTEXT_HANDLE)Check->Context, Sid,
                                                Check->Request->OptionalArguments, &Applicable, &Policy))
        {
            Error = GetLastError();
            return Error != ERROR_SUCCESS ? Error : ERROR_ACCESS_DENIED;
        }
        Error = Applicable ? AuthzpApplyPolicy(Check, Owner, Policy) : ERROR_SUCCESS;
        if (Policy != NULL && Manager->pfnFreeCentralAccessPolicy != NULL)
            Manager->pfnFreeCentralAccessPolicy(Policy);
        if (Error != ERROR_SUCCESS || !Applicable)
            return Error;
    }
    return ERROR_SUCCESS;
}

/* AUDITING *******************************************************************/

static
DWORD
AuthzpWalkSacl(
    _In_ PAUTHZP_CHECK Check,
    _In_opt_ PACL Sacl,
    _In_ ULONG Node,
    _In_ ACCESS_MASK Access,
    _In_ BOOL Granted,
    _Out_ PBOOL GenerateAudit)
{
    ULONG Index = 0, Offset = 0, First, End;
    UCHAR Wanted = Granted ? SUCCESSFUL_ACCESS_ACE_FLAG : FAILED_ACCESS_ACE_FLAG;
    PACE_HEADER Header;
    AUTHZP_ACE Ace;
    BOOL Applies;
    DWORD Error;

    *GenerateAudit = FALSE;
    if (Sacl == NULL)
        return ERROR_SUCCESS;

    Check->Set = AuthzpSetGroups;
    while ((Header = AuthzpNextAce(Sacl, &Index, &Offset)) != NULL)
    {
        if ((Header->AceFlags & INHERIT_ONLY_ACE) || !(Header->AceFlags & Wanted))
            continue;
        if (!AuthzpParseAce(Header, &Ace))
            return ERROR_INVALID_ACL;
        if (Ace.Kind != AuthzpAceAudit || !(Ace.Mask & Access) ||
            !AuthzpAceScope(Check, &Ace, &First, &End) || Node < First || Node >= End)
        {
            continue;
        }
        Error = AuthzpAceApplies(Check, Header, &Ace, &Applies);
        if (Error != ERROR_SUCCESS)
            return Error;
        if (Applies)
        {
            *GenerateAudit = TRUE;
            return ERROR_SUCCESS;
        }
    }
    return Index == Sacl->AceCount ? ERROR_SUCCESS : ERROR_INVALID_ACL;
}

/* TODO: no audit reaches the security log, the local security authority has no audit writer yet */
static
DWORD
AuthzpAuditReply(
    _In_ PAUTHZP_CHECK Check,
    _In_opt_ PAUTHZP_AUDIT_EVENT AuditEvent,
    _In_ PSECURITY_DESCRIPTOR SecurityDescriptor,
    _In_reads_opt_(OptionalCount) PSECURITY_DESCRIPTOR *OptionalDescriptors,
    _In_ DWORD OptionalCount,
    _Inout_ PAUTHZ_ACCESS_REPLY Reply)
{
    PAUTHZ_RESMAN Manager = (PAUTHZ_RESMAN)Check->Context->AuthzResourceManager;
    PSECURITY_DESCRIPTOR Descriptor;
    ACCESS_MASK Access;
    BOOL Granted, Generate;
    ULONG Entry;
    DWORD Index, Error;

    if (Reply->SaclEvaluationResults == NULL)
        return ERROR_SUCCESS;
    RtlZeroMemory(Reply->SaclEvaluationResults, Reply->ResultListLength * sizeof(DWORD));
    if (AuditEvent == NULL || Manager == NULL || (Manager->flags & AUTHZ_RM_FLAG_NO_AUDIT))
        return ERROR_SUCCESS;

    for (Entry = 0; Entry < Reply->ResultListLength; Entry++)
    {
        Granted = Reply->Error[Entry] == ERROR_SUCCESS;
        if (AuditEvent->Flags & (Granted ? AUTHZ_NO_SUCCESS_AUDIT : AUTHZ_NO_FAILURE_AUDIT))
            continue;
        Access = Granted ? Reply->GrantedAccessMask[Entry] : Check->Request->DesiredAccess;
        for (Index = 0; Index <= OptionalCount; Index++)
        {
            Descriptor = Index == 0 ? SecurityDescriptor : OptionalDescriptors[Index - 1];
            Error = AuthzpWalkSacl(Check, AuthzpGetSacl(Descriptor), Entry, Access, Granted, &Generate);
            if (Error != ERROR_SUCCESS)
                return Error;
            if (Generate)
            {
                Reply->SaclEvaluationResults[Entry] =
                    Granted ? AUTHZ_GENERATE_SUCCESS_AUDIT : AUTHZ_GENERATE_FAILURE_AUDIT;
                break;
            }
        }
    }
    return ERROR_SUCCESS;
}

/* THE CHECK ******************************************************************/

static
BOOL
AuthzpHoldsPrivilege(
    _In_ PAUTHZ_CLIENT_CONTEXT Context,
    _In_ ULONG Privilege)
{
    ULONG Index;

    if (Context->Privileges == NULL)
        return FALSE;
    for (Index = 0; Index < Context->Privileges->PrivilegeCount; Index++)
    {
        PLUID_AND_ATTRIBUTES Item = &Context->Privileges->Privileges[Index];

        if (Item->Luid.HighPart == 0 && Item->Luid.LowPart == Privilege)
            return (Item->Attributes & SE_PRIVILEGE_ENABLED) != 0;
    }
    return FALSE;
}

static
DWORD
AuthzpValidateRequest(
    _In_ PAUTHZ_ACCESS_REQUEST Request,
    _In_ PSECURITY_DESCRIPTOR SecurityDescriptor,
    _In_reads_opt_(OptionalCount) PSECURITY_DESCRIPTOR *OptionalDescriptors,
    _In_ DWORD OptionalCount,
    _In_ PAUTHZ_ACCESS_REPLY Reply,
    _Out_ PULONG NodeCount,
    _Out_ PSID *Owner)
{
    POBJECT_TYPE_LIST List = Request->ObjectTypeList;
    BOOLEAN Defaulted;
    ULONG Index;

    *NodeCount = 1;
    *Owner = NULL;
    if (Reply->ResultListLength == 0 || Reply->GrantedAccessMask == NULL || Reply->Error == NULL ||
        (OptionalCount != 0 && OptionalDescriptors == NULL) ||
        (Request->PrincipalSelfSid != NULL && !RtlValidSid(Request->PrincipalSelfSid)))
    {
        return ERROR_INVALID_PARAMETER;
    }

    if (Request->ObjectTypeListLength != 0)
    {
        if (List == NULL)
            return ERROR_INVALID_PARAMETER;
        for (Index = 0; Index < Request->ObjectTypeListLength; Index++)
        {
            if (List[Index].ObjectType == NULL || List[Index].Level > ACCESS_MAX_LEVEL ||
                (Index == 0 ? List[Index].Level != 0
                            : (List[Index].Level == 0 || List[Index].Level > List[Index - 1].Level + 1)))
            {
                return ERROR_INVALID_PARAMETER;
            }
        }
        *NodeCount = Request->ObjectTypeListLength;
    }
    if (Reply->ResultListLength != 1 && Reply->ResultListLength != *NodeCount)
        return ERROR_INVALID_PARAMETER;

    if (SecurityDescriptor == NULL || !RtlValidSecurityDescriptor(SecurityDescriptor) ||
        !NT_SUCCESS(RtlGetOwnerSecurityDescriptor(SecurityDescriptor, Owner, &Defaulted)) || *Owner == NULL)
    {
        return ERROR_INVALID_PARAMETER;
    }
    for (Index = 0; Index < OptionalCount; Index++)
    {
        if (OptionalDescriptors[Index] == NULL || !RtlValidSecurityDescriptor(OptionalDescriptors[Index]))
            return ERROR_INVALID_PARAMETER;
    }
    return ERROR_SUCCESS;
}

/* TODO: mandatory labels are not applied, the request carries no generic mapping to tell a write from a read */
DWORD
AuthzpCheckAccess(
    _In_ PAUTHZ_CLIENT_CONTEXT Context,
    _In_ PAUTHZ_ACCESS_REQUEST Request,
    _In_ PSECURITY_DESCRIPTOR SecurityDescriptor,
    _In_reads_opt_(OptionalCount) PSECURITY_DESCRIPTOR *OptionalDescriptors,
    _In_ DWORD OptionalCount,
    _In_opt_ PAUTHZP_AUDIT_EVENT AuditEvent,
    _Inout_ PAUTHZ_ACCESS_REPLY Reply)
{
    ACCESS_MASK Desired = Request->DesiredAccess, Wanted = Desired & ~MAXIMUM_ALLOWED;
    ACCESS_MASK Privileged = 0, Everything, Granted;
    AUTHZP_NODE SingleNode;
    AUTHZP_CHECK Check;
    ULONG Entry, Node;
    DWORD Error, Failure = ERROR_ACCESS_DENIED;
    PSID Owner;

    RtlZeroMemory(&Check, sizeof(Check));
    Check.Context = Context;
    Check.Request = Request;

    Error = AuthzpValidateRequest(Request, SecurityDescriptor, OptionalDescriptors, OptionalCount, Reply,
                                  &Check.NodeCount, &Owner);
    if (Error != ERROR_SUCCESS)
        return Error;

    for (Entry = 0; Entry < Reply->ResultListLength; Entry++)
    {
        Reply->GrantedAccessMask[Entry] = 0;
        Reply->Error[Entry] = ERROR_ACCESS_DENIED;
    }

    Check.ResourceSacl = AuthzpGetSacl(SecurityDescriptor);
    Check.Nodes = &SingleNode;
    if (Check.NodeCount > 1)
    {
        if (Check.NodeCount > MAXLONG / sizeof(AUTHZP_NODE))
            return ERROR_INVALID_PARAMETER;
        Check.Nodes = LocalAlloc(LMEM_FIXED, Check.NodeCount * sizeof(AUTHZP_NODE));
        if (Check.Nodes == NULL)
            return ERROR_NOT_ENOUGH_MEMORY;
    }

    Everything = (Desired & MAXIMUM_ALLOWED) ? Wanted | STANDARD_RIGHTS_ALL | SPECIFIC_RIGHTS_ALL : MAXULONG;
    for (Node = 0; Node < Check.NodeCount; Node++)
        Check.Nodes[Node].Result = Everything & ~AUTHZP_NEVER_FROM_ACE;

    Error = AuthzpApplyDescriptors(&Check, Owner, SecurityDescriptor, OptionalDescriptors, OptionalCount);
    if (Error == ERROR_SUCCESS)
        Error = AuthzpApplyCentralPolicies(&Check, Owner);

    if (Error == ERROR_SUCCESS)
    {
        if (Wanted & ACCESS_SYSTEM_SECURITY)
        {
            if (AuthzpHoldsPrivilege(Context, AUTHZP_SECURITY_PRIVILEGE))
                Privileged |= ACCESS_SYSTEM_SECURITY;
            else
                Failure = ERROR_PRIVILEGE_NOT_HELD;
        }
        if ((Wanted & WRITE_OWNER) && AuthzpHoldsPrivilege(Context, AUTHZP_TAKE_OWNERSHIP_PRIVILEGE))
            Privileged |= WRITE_OWNER;

        for (Entry = 0; Entry < Reply->ResultListLength; Entry++)
        {
            Granted = Check.Nodes[Entry].Result | Privileged;
            if ((Granted & Wanted) != Wanted)
                Granted = 0;
            else if (!(Desired & MAXIMUM_ALLOWED))
                Granted = Wanted;
            Reply->GrantedAccessMask[Entry] = Granted;
            Reply->Error[Entry] = Granted != 0 ? ERROR_SUCCESS : Failure;
        }
        Check.CallerIsOwner = AuthzpClientHasSid(Context, Owner, FALSE);
        Error = AuthzpAuditReply(&Check, AuditEvent, SecurityDescriptor, OptionalDescriptors, OptionalCount, Reply);
    }

    if (Error != ERROR_SUCCESS)
    {
        for (Entry = 0; Entry < Reply->ResultListLength; Entry++)
        {
            Reply->GrantedAccessMask[Entry] = 0;
            Reply->Error[Entry] = ERROR_ACCESS_DENIED;
        }
    }
    if (Check.Nodes != &SingleNode)
        LocalFree(Check.Nodes);
    return Error;
}

DWORD
AuthzpAuditObject(
    _In_ PAUTHZ_CLIENT_CONTEXT Context,
    _In_ PAUTHZ_ACCESS_REQUEST Request,
    _In_opt_ PAUTHZP_AUDIT_EVENT AuditEvent,
    _In_ PSECURITY_DESCRIPTOR SecurityDescriptor,
    _In_reads_opt_(OptionalCount) PSECURITY_DESCRIPTOR *OptionalDescriptors,
    _In_ DWORD OptionalCount,
    _Inout_ PAUTHZ_ACCESS_REPLY Reply)
{
    AUTHZP_CHECK Check;
    DWORD Error;
    PSID Owner;

    RtlZeroMemory(&Check, sizeof(Check));
    Check.Context = Context;
    Check.Request = Request;
    Error = AuthzpValidateRequest(Request, SecurityDescriptor, OptionalDescriptors, OptionalCount, Reply,
                                  &Check.NodeCount, &Owner);
    if (Error != ERROR_SUCCESS)
        return Error;
    if (Reply->SaclEvaluationResults == NULL)
        return ERROR_INVALID_PARAMETER;
    Check.ResourceSacl = AuthzpGetSacl(SecurityDescriptor);
    Check.CallerIsOwner = AuthzpClientHasSid(Context, Owner, FALSE);
    return AuthzpAuditReply(&Check, AuditEvent, SecurityDescriptor, OptionalDescriptors, OptionalCount, Reply);
}

DWORD
AuthzpEvaluateSacl(
    _In_ PAUTHZ_CLIENT_CONTEXT Context,
    _In_ PAUTHZ_ACCESS_REQUEST Request,
    _In_opt_ PACL Sacl,
    _In_ ACCESS_MASK Access,
    _In_ BOOL Granted,
    _Out_ PBOOL GenerateAudit)
{
    AUTHZP_CHECK Check;

    RtlZeroMemory(&Check, sizeof(Check));
    Check.Context = Context;
    Check.Request = Request;
    Check.ResourceSacl = Sacl;
    Check.NodeCount = max(Request->ObjectTypeListLength, 1);
    if (Request->ObjectTypeListLength != 0 && Request->ObjectTypeList == NULL)
        return ERROR_INVALID_PARAMETER;
    return AuthzpWalkSacl(&Check, Sacl, 0, Access, Granted, GenerateAudit);
}
