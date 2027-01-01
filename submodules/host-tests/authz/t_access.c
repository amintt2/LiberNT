/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     What the authorization framework grants, and what it never grants
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdlib.h>
#include <string.h>
#include "dll/win32/authz/access.c"
#undef NDEBUG
#include "dll/win32/authz/clictx.c"
#include <hostcheck.h>

static DWORD LastError;

DWORD WINAPI GetLastError(VOID) { return LastError; }
VOID WINAPI SetLastError(DWORD Error) { LastError = Error; }
DWORD WINAPI GetLengthSid(PSID Sid) { return RtlLengthSid(Sid); }
BOOL WINAPI IsValidSid(PSID Sid) { return RtlValidSid(Sid); }
BOOL WINAPI EqualSid(PSID Left, PSID Right) { return RtlEqualSid(Left, Right); }
HLOCAL WINAPI LocalAlloc(UINT Flags, SIZE_T Size) { return calloc(1, Size); }
HLOCAL WINAPI LocalFree(HLOCAL Memory) { free(Memory); return NULL; }
ULONG NTAPI RtlLengthRequiredSid(ULONG Count) { return FIELD_OFFSET(SID, SubAuthority) + Count * sizeof(ULONG); }
ULONG NTAPI RtlLengthSid(PSID Sid) { return RtlLengthRequiredSid(((PISID)Sid)->SubAuthorityCount); }
PULONG NTAPI RtlSubAuthoritySid(PSID Sid, ULONG Index) { return (PULONG)((PISID)Sid)->SubAuthority + Index; }

BOOLEAN NTAPI RtlValidSid(PSID Sid)
{
    return ((PISID)Sid)->Revision == SID_REVISION && ((PISID)Sid)->SubAuthorityCount <= SID_MAX_SUB_AUTHORITIES;
}

BOOLEAN NTAPI RtlEqualSid(PSID Left, PSID Right)
{
    return RtlLengthSid(Left) == RtlLengthSid(Right) && memcmp(Left, Right, RtlLengthSid(Left)) == 0;
}

LONG NTAPI RtlCompareUnicodeStrings(PCWCH Left, SIZE_T LeftLength, PCWCH Right, SIZE_T RightLength, BOOLEAN Insensitive)
{
    UNICODE_STRING LeftString = {LeftLength * sizeof(WCHAR), LeftLength * sizeof(WCHAR), (PWCH)Left};
    UNICODE_STRING RightString = {RightLength * sizeof(WCHAR), RightLength * sizeof(WCHAR), (PWCH)Right};

    return RtlCompareUnicodeString(&LeftString, &RightString, Insensitive);
}

/* Descriptors here are absolute */
BOOLEAN NTAPI RtlValidSecurityDescriptor(PSECURITY_DESCRIPTOR Descriptor)
{
    return ((PISECURITY_DESCRIPTOR)Descriptor)->Revision == SECURITY_DESCRIPTOR_REVISION;
}

NTSTATUS NTAPI RtlGetOwnerSecurityDescriptor(PSECURITY_DESCRIPTOR Descriptor, PSID *Owner, PBOOLEAN Defaulted)
{
    *Owner = ((PISECURITY_DESCRIPTOR)Descriptor)->Owner;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI RtlGetDaclSecurityDescriptor(PSECURITY_DESCRIPTOR Descriptor, PBOOLEAN Present, PACL *Acl, PBOOLEAN Defaulted)
{
    *Present = (((PISECURITY_DESCRIPTOR)Descriptor)->Control & SE_DACL_PRESENT) != 0;
    *Acl = ((PISECURITY_DESCRIPTOR)Descriptor)->Dacl;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI RtlGetSaclSecurityDescriptor(PSECURITY_DESCRIPTOR Descriptor, PBOOLEAN Present, PACL *Acl, PBOOLEAN Defaulted)
{
    *Present = (((PISECURITY_DESCRIPTOR)Descriptor)->Control & SE_SACL_PRESENT) != 0;
    *Acl = ((PISECURITY_DESCRIPTOR)Descriptor)->Sacl;
    return STATUS_SUCCESS;
}

typedef struct { UCHAR Revision, Count; SID_IDENTIFIER_AUTHORITY Authority; ULONG Sub[4]; } TEST_SID;

static TEST_SID User = {1, 4, {{0, 0, 0, 0, 0, 5}}, {21, 1, 2, 1000}}, Group = {1, 4, {{0, 0, 0, 0, 0, 5}}, {21, 1, 2, 2000}};
static TEST_SID Other = {1, 4, {{0, 0, 0, 0, 0, 5}}, {21, 1, 2, 3000}}, World = {1, 1, {{0, 0, 0, 0, 0, 1}}, {0}};
static TEST_SID Self = {1, 1, {{0, 0, 0, 0, 0, 5}}, {10}}, OwnerRights = {1, 1, {{0, 0, 0, 0, 0, 3}}, {4}};
static TEST_SID Package = {1, 4, {{0, 0, 0, 0, 0, 15}}, {2, 5, 6, 7}}, AllPackages = {1, 2, {{0, 0, 0, 0, 0, 15}}, {2, 1}};
static TEST_SID Admins = {1, 2, {{0, 0, 0, 0, 0, 5}}, {32, 544}};

static ULONG Acl[2][4096], Lengths[2];
static SECURITY_DESCRIPTOR Descriptor, Second;
static AUTHZ_CLIENT_CONTEXT Context;
static AUTHZ_RESMAN Manager;
static SID_AND_ATTRIBUTES Groups[4], Restricted[2], Device[1];
static AUTHZ_ACCESS_REQUEST Request;
static ACCESS_MASK Masks[8];
static DWORD Errors[8], Audits[8];
static AUTHZ_ACCESS_REPLY Reply = {1, Masks, Audits, Errors};
static struct { TOKEN_PRIVILEGES Head; LUID_AND_ATTRIBUTES More; } Privileges;

static VOID Reset(VOID)
{
    ULONG Index;

    memset(Acl, 0, sizeof(Acl));
    for (Index = 0; Index < 2; Index++)
    {
        PACL List = (PACL)Acl[Index];

        List->AclRevision = ACL_REVISION_DS;
        List->AclSize = Lengths[Index] = sizeof(ACL);
    }
    memset(&Descriptor, 0, sizeof(Descriptor));
    Descriptor.Revision = SECURITY_DESCRIPTOR_REVISION;
    Descriptor.Control = SE_DACL_PRESENT | SE_SACL_PRESENT;
    Descriptor.Owner = &Other;
    Descriptor.Dacl = (PACL)Acl[0];
    Descriptor.Sacl = (PACL)Acl[1];
    memset(&Context, 0, sizeof(Context));
    memset(&Manager, 0, sizeof(Manager));
    Context.UserSid = &User;
    Context.AuthzResourceManager = (AUTHZ_RESOURCE_MANAGER_HANDLE)&Manager;
    Groups[0] = (SID_AND_ATTRIBUTES){&World, SE_GROUP_ENABLED};
    Groups[1] = (SID_AND_ATTRIBUTES){&Group, SE_GROUP_ENABLED};
    Context.Groups.Count = 2;
    Context.Groups.Items = Groups;
    memset(&Request, 0, sizeof(Request));
    Reply.ResultListLength = 1;
}

static PACE_HEADER Ace(ULONG List, UCHAR Type, UCHAR Flags, ACCESS_MASK Mask, const GUID *Object, PVOID Sid,
                       const void *Data, ULONG Size)
{
    PUCHAR Start = (PUCHAR)Acl[List] + Lengths[List], Next = Start + sizeof(ACE_HEADER);
    PACE_HEADER Header = (PACE_HEADER)Start;

    Header->AceType = Type;
    Header->AceFlags = Flags;
    memcpy(Next, &Mask, sizeof(Mask));
    Next += sizeof(Mask);
    if (Object != NULL)
    {
        *(PULONG)Next = ACE_OBJECT_TYPE_PRESENT;
        memcpy(Next + 4, Object, sizeof(*Object));
        Next += 4 + sizeof(*Object);
    }
    memcpy(Next, Sid, RtlLengthSid(Sid));
    Next += RtlLengthSid(Sid);
    if (Size != 0)
        memcpy(Next, Data, Size);
    Header->AceSize = (USHORT)ALIGN_UP_BY(Next + Size - Start, 4);
    Lengths[List] += Header->AceSize;
    ((PACL)Acl[List])->AclSize = (USHORT)Lengths[List];
    ((PACL)Acl[List])->AceCount++;
    return Header;
}

#define ALLOW(Mask, Sid) Ace(0, ACCESS_ALLOWED_ACE_TYPE, 0, Mask, NULL, Sid, NULL, 0)
#define DENY(Mask, Sid) Ace(0, ACCESS_DENIED_ACE_TYPE, 0, Mask, NULL, Sid, NULL, 0)

static DWORD Check(ACCESS_MASK Desired)
{
    memset(Masks, 0xCC, sizeof(Masks));
    memset(Errors, 0xCC, sizeof(Errors));
    Request.DesiredAccess = Desired;
    return AuthzpCheckAccess(&Context, &Request, &Descriptor, NULL, 0, NULL, &Reply);
}

#define GRANTED(Desired, Expected) do { HOST_CHECK(Check(Desired) == ERROR_SUCCESS); \
    HOST_CHECK_MSG(Errors[0] == ERROR_SUCCESS && Masks[0] == (Expected), "error %u mask %x", Errors[0], Masks[0]); } while (0)
#define REFUSED(Desired, Expected) do { HOST_CHECK(Check(Desired) == ERROR_SUCCESS); \
    HOST_CHECK_MSG(Errors[0] == (Expected) && Masks[0] == 0, "error %u mask %x", Errors[0], Masks[0]); } while (0)

static void TestPlain(void)
{
    Reset();
    REFUSED(1, ERROR_ACCESS_DENIED);
    REFUSED(MAXIMUM_ALLOWED, ERROR_ACCESS_DENIED);
    ALLOW(3, &User);
    ALLOW(4, &Group);
    ALLOW(8, &Other);
    GRANTED(1, 1);
    GRANTED(7, 7);
    GRANTED(MAXIMUM_ALLOWED, 7);
    GRANTED(MAXIMUM_ALLOWED | 1, 7);
    REFUSED(MAXIMUM_ALLOWED | 8, ERROR_ACCESS_DENIED);
    REFUSED(8, ERROR_ACCESS_DENIED);
    REFUSED(9, ERROR_ACCESS_DENIED);
    REFUSED(0, ERROR_ACCESS_DENIED);

    /* the first entry that speaks of a right settles it */
    Reset();
    DENY(1, &Group);
    ALLOW(3, &User);
    DENY(2, &User);
    REFUSED(1, ERROR_ACCESS_DENIED);
    GRANTED(2, 2);
    GRANTED(MAXIMUM_ALLOWED, 2);

    Reset();
    Ace(0, ACCESS_ALLOWED_ACE_TYPE, INHERIT_ONLY_ACE, 1, NULL, &User, NULL, 0);
    REFUSED(1, ERROR_ACCESS_DENIED);

    /* a group for denying only, and a disabled one */
    Reset();
    ALLOW(1, &Group);
    DENY(2, &Group);
    ALLOW(2, &User);
    Groups[1].Attributes = SE_GROUP_USE_FOR_DENY_ONLY;
    REFUSED(1, ERROR_ACCESS_DENIED);
    REFUSED(2, ERROR_ACCESS_DENIED);
    Groups[1].Attributes = 0;
    REFUSED(1, ERROR_ACCESS_DENIED);
    GRANTED(2, 2);
    Context.UserAttributes = SE_GROUP_USE_FOR_DENY_ONLY;
    REFUSED(2, ERROR_ACCESS_DENIED);

    /* no list allows everything but the right to read the audit list */
    Reset();
    Descriptor.Dacl = NULL;
    GRANTED(0x12345, 0x12345);
    GRANTED(MAXIMUM_ALLOWED, STANDARD_RIGHTS_ALL | SPECIFIC_RIGHTS_ALL);
    REFUSED(ACCESS_SYSTEM_SECURITY, ERROR_PRIVILEGE_NOT_HELD);
    Descriptor.Owner = NULL;
    HOST_CHECK(Check(1) == ERROR_INVALID_PARAMETER);
}

static void TestOwnerAndPrivileges(void)
{
    Reset();
    Descriptor.Owner = &User;
    GRANTED(READ_CONTROL | WRITE_DAC, READ_CONTROL | WRITE_DAC);
    GRANTED(MAXIMUM_ALLOWED, READ_CONTROL | WRITE_DAC);
    REFUSED(WRITE_OWNER, ERROR_ACCESS_DENIED);
    ALLOW(READ_CONTROL, &OwnerRights);
    GRANTED(READ_CONTROL, READ_CONTROL);
    REFUSED(WRITE_DAC, ERROR_ACCESS_DENIED);
    Descriptor.Owner = &Other;
    REFUSED(READ_CONTROL, ERROR_ACCESS_DENIED);

    Reset();
    ALLOW(ACCESS_SYSTEM_SECURITY | 1, &User);
    REFUSED(ACCESS_SYSTEM_SECURITY, ERROR_PRIVILEGE_NOT_HELD);
    REFUSED(ACCESS_SYSTEM_SECURITY | 1, ERROR_PRIVILEGE_NOT_HELD);
    GRANTED(MAXIMUM_ALLOWED, 1);
    Privileges.Head.PrivilegeCount = 2;
    Privileges.Head.Privileges[0].Luid.LowPart = 8;
    Privileges.Head.Privileges[1].Luid.LowPart = 9;
    Privileges.Head.Privileges[0].Attributes = Privileges.Head.Privileges[1].Attributes = 0;
    Context.Privileges = &Privileges.Head;
    REFUSED(ACCESS_SYSTEM_SECURITY, ERROR_PRIVILEGE_NOT_HELD);
    REFUSED(WRITE_OWNER, ERROR_ACCESS_DENIED);
    Privileges.Head.Privileges[0].Attributes = Privileges.Head.Privileges[1].Attributes = SE_PRIVILEGE_ENABLED;
    GRANTED(ACCESS_SYSTEM_SECURITY | 1, ACCESS_SYSTEM_SECURITY | 1);
    REFUSED(ACCESS_SYSTEM_SECURITY | 2, ERROR_ACCESS_DENIED);
    GRANTED(WRITE_OWNER, WRITE_OWNER);

    Reset();
    ALLOW(1, &Self);
    REFUSED(1, ERROR_ACCESS_DENIED);
    Request.PrincipalSelfSid = &Other;
    REFUSED(1, ERROR_ACCESS_DENIED);
    Request.PrincipalSelfSid = &Group;
    GRANTED(1, 1);
}

static void TestNarrowed(void)
{
    /* both the client and its restriction have to be allowed */
    Reset();
    ALLOW(3, &User);
    ALLOW(5, &Other);
    Restricted[0] = (SID_AND_ATTRIBUTES){&Other, SE_GROUP_ENABLED};
    Context.RestrictedSids.Items = Restricted;
    Context.RestrictedSids.Count = 1;
    GRANTED(1, 1);
    REFUSED(2, ERROR_ACCESS_DENIED);
    REFUSED(4, ERROR_ACCESS_DENIED);
    GRANTED(MAXIMUM_ALLOWED, 1);

    Reset();
    ALLOW(7, &World);
    ALLOW(1, &Package);
    ALLOW(2, &AllPackages);
    ALLOW(8, &AllPackages);
    GRANTED(MAXIMUM_ALLOWED, 7);
    Context.AppContainerSid = &Package;
    GRANTED(MAXIMUM_ALLOWED, 3);
    REFUSED(4, ERROR_ACCESS_DENIED);
    REFUSED(8, ERROR_ACCESS_DENIED);
}

static const GUID Object = {1}, SetA = {2}, PropertyA1 = {3}, PropertyA2 = {4}, SetB = {5}, NoSuchType = {9};
static OBJECT_TYPE_LIST Tree[] = {{0, 0, (GUID *)&Object}, {1, 0, (GUID *)&SetA}, {2, 0, (GUID *)&PropertyA1},
                                  {2, 0, (GUID *)&PropertyA2}, {1, 0, (GUID *)&SetB}};

static void Tree5(ACCESS_MASK Desired, ACCESS_MASK A, ACCESS_MASK B, ACCESS_MASK C, ACCESS_MASK D, ACCESS_MASK E)
{
    ACCESS_MASK Expected[5] = {A, B, C, D, E};
    ULONG Index;

    HOST_CHECK(Check(Desired) == ERROR_SUCCESS);
    for (Index = 0; Index < 5; Index++)
    {
        HOST_CHECK_MSG(Masks[Index] == Expected[Index] && (Errors[Index] == ERROR_SUCCESS) == (Expected[Index] != 0),
                       "entry %u mask %x error %u", Index, Masks[Index], Errors[Index]);
    }
}

static void TestObjects(void)
{
    Reset();
    Request.ObjectTypeList = Tree;
    Request.ObjectTypeListLength = 5;
    Reply.ResultListLength = 5;
    Ace(0, ACCESS_ALLOWED_OBJECT_ACE_TYPE, 0, 1, &PropertyA1, &User, NULL, 0);
    Tree5(1, 0, 0, 1, 0, 0);
    /* both properties make the set, both sets make the object */
    Ace(0, ACCESS_ALLOWED_OBJECT_ACE_TYPE, 0, 1, &PropertyA2, &User, NULL, 0);
    Tree5(1, 0, 1, 1, 1, 0);
    Ace(0, ACCESS_ALLOWED_OBJECT_ACE_TYPE, 0, 1, &SetB, &User, NULL, 0);
    Tree5(1, 1, 1, 1, 1, 1);
    Ace(0, ACCESS_ALLOWED_OBJECT_ACE_TYPE, 0, 2, &NoSuchType, &User, NULL, 0);
    Tree5(MAXIMUM_ALLOWED, 1, 1, 1, 1, 1);
    Reply.ResultListLength = 1;
    GRANTED(1, 1);
    Reply.ResultListLength = 2;
    HOST_CHECK(Check(1) == ERROR_INVALID_PARAMETER);

    /* what is refused on a property is refused on all that holds it */
    Reset();
    Request.ObjectTypeList = Tree;
    Request.ObjectTypeListLength = 5;
    Reply.ResultListLength = 5;
    Ace(0, ACCESS_DENIED_OBJECT_ACE_TYPE, 0, 1, &PropertyA2, &User, NULL, 0);
    ALLOW(1, &User);
    Tree5(1, 0, 0, 1, 0, 1);

    /* without a list an entry for one type decides nothing */
    Request.ObjectTypeList = NULL;
    Request.ObjectTypeListLength = 0;
    Reply.ResultListLength = 1;
    GRANTED(1, 1);

    Request.ObjectTypeList = Tree + 1;
    Request.ObjectTypeListLength = 1;
    HOST_CHECK(Check(1) == ERROR_INVALID_PARAMETER);
}

static UCHAR Code[1024];
static ULONG CodeLength;

static void Begin(void) { memcpy(Code, "artx", 4); CodeLength = 4; }
static void Token(UCHAR Value) { Code[CodeLength++] = Value; }
static void Bytes(const void *Data, ULONG Size) { memcpy(Code + CodeLength, Data, Size); CodeLength += Size; }
static void Counted(UCHAR Type, const void *Data, ULONG Size) { Token(Type); Bytes(&Size, 4); Bytes(Data, Size); }
static void Name(UCHAR Type, const WCHAR *Text) { Counted(Type, Text, wcslen(Text) * sizeof(WCHAR)); }

static void Number(LONG64 Value)
{
    Token(4);
    Bytes(&Value, 8);
    Token(Value < 0 ? 2 : 3);
    Token(2);
}

/* Allowed by a condition that is true, refused by one that is not false */
static void UseCondition(void)
{
    Reset();
    Ace(0, ACCESS_ALLOWED_CALLBACK_ACE_TYPE, 0, 1, NULL, &User, Code, CodeLength);
    Ace(0, ACCESS_DENIED_CALLBACK_ACE_TYPE, 0, 2, NULL, &User, Code, CodeLength);
    ALLOW(2, &User);
}

static AUTHZP_VALUE NumberValue[] = {{5}, {0}, {(ULONG64)-3}};
static AUTHZP_VALUE TextValues[] = {{0, L"Finance", 14}, {0, L"Sales", 10}};
static AUTHZP_ATTRIBUTE Claims[] =
{
    {L"Level", AUTHZ_SECURITY_ATTRIBUTE_TYPE_INT64, 0, 1, &NumberValue[0]},
    {L"Zero", AUTHZ_SECURITY_ATTRIBUTE_TYPE_INT64, 0, 1, &NumberValue[1]},
    {L"Below", AUTHZ_SECURITY_ATTRIBUTE_TYPE_INT64, 0, 1, &NumberValue[2]},
    {L"Team", AUTHZ_SECURITY_ATTRIBUTE_TYPE_STRING, 0, 2, TextValues},
    {L"Exact", AUTHZ_SECURITY_ATTRIBUTE_TYPE_STRING, AUTHZ_SECURITY_ATTRIBUTE_VALUE_CASE_SENSITIVE, 1, TextValues},
    {L"Off", AUTHZ_SECURITY_ATTRIBUTE_TYPE_INT64, CLAIM_SECURITY_ATTRIBUTE_DISABLED, 1, &NumberValue[0]},
};

static void Condition(AUTHZP_TRUTH Truth, int Line)
{
    UseCondition();
    Context.UserClaims.Count = RTL_NUMBER_OF(Claims);
    Context.UserClaims.Items = Claims;
    Device[0] = (SID_AND_ATTRIBUTES){&Other, SE_GROUP_ENABLED};
    Context.DeviceSids.Count = 1;
    Context.DeviceSids.Items = Device;
    HOST_CHECK(Check(MAXIMUM_ALLOWED) == ERROR_SUCCESS);
    HOST_CHECK_MSG(Masks[0] == (Truth == AuthzpTrue ? 1u : Truth == AuthzpFalse ? 2u : 0u), "line %d mask %x", Line, Masks[0]);
}

#define IS(Truth) Condition(Truth, __LINE__)

static void Compare(const WCHAR *Claim, LONG64 Value, UCHAR Operator)
{
    Begin();
    Name(0xF9, Claim);
    Number(Value);
    Token(Operator);
}

static void CompareText(const WCHAR *Claim, const WCHAR *First, const WCHAR *Next, UCHAR Operator)
{
    ULONG Size = 5 + wcslen(First) * 2 + (Next ? 5 + wcslen(Next) * 2 : 0);

    Begin();
    Name(0xF9, Claim);
    Token(0x50);
    Bytes(&Size, 4);
    Name(0x10, First);
    if (Next)
        Name(0x10, Next);
    Token(Operator);
}

static void TestConditions(void)
{
    static const struct { UCHAR Left, Right, And, Or; } Logic[] =
    {
        {1, 1, 1, 1}, {1, 0, 0, 1}, {1, 2, 2, 1}, {0, 1, 0, 1}, {0, 0, 0, 0},
        {0, 2, 0, 2}, {2, 1, 2, 1}, {2, 0, 0, 2}, {2, 2, 2, 2},
    };
    static const WCHAR *Truths[] = {L"Zero", L"Level", L"Absent"};
    ULONG Index, Size;

    Compare(L"level", 5, 0x80); IS(AuthzpTrue);
    Compare(L"Level", 4, 0x80); IS(AuthzpFalse);
    Compare(L"Level", 4, 0x81); IS(AuthzpTrue);
    Compare(L"Level", 6, 0x82); IS(AuthzpTrue);
    Compare(L"Level", 5, 0x82); IS(AuthzpFalse);
    Compare(L"Level", 5, 0x83); IS(AuthzpTrue);
    Compare(L"Level", 5, 0x84); IS(AuthzpFalse);
    Compare(L"Level", 5, 0x85); IS(AuthzpTrue);
    Compare(L"Below", 0, 0x82); IS(AuthzpTrue);
    Compare(L"Below", -4, 0x84); IS(AuthzpTrue);
    Compare(L"Below", -3, 0x80); IS(AuthzpTrue);
    Compare(L"Absent", 5, 0x80); IS(AuthzpUnknown);
    Compare(L"Absent", 5, 0x81); IS(AuthzpUnknown);
    Compare(L"Off", 5, 0x80); IS(AuthzpUnknown);
    Compare(L"Team", 5, 0x80); IS(AuthzpUnknown);
    Compare(L"Team", 5, 0x81); IS(AuthzpUnknown);

    CompareText(L"Team", L"SALES", L"finance", 0x80); IS(AuthzpTrue);
    CompareText(L"Team", L"Sales", NULL, 0x80); IS(AuthzpFalse);
    CompareText(L"Team", L"Sales", NULL, 0x86); IS(AuthzpTrue);
    CompareText(L"Team", L"Sales", L"Law", 0x86); IS(AuthzpFalse);
    CompareText(L"Team", L"Sales", L"Law", 0x88); IS(AuthzpTrue);
    CompareText(L"Team", L"Law", NULL, 0x88); IS(AuthzpFalse);
    CompareText(L"Team", L"Law", NULL, 0x8F); IS(AuthzpTrue);
    CompareText(L"Team", L"Law", NULL, 0x8E); IS(AuthzpTrue);
    CompareText(L"Team", L"Law", NULL, 0x82); IS(AuthzpUnknown);
    CompareText(L"Exact", L"Finance", NULL, 0x80); IS(AuthzpTrue);
    CompareText(L"Exact", L"finance", NULL, 0x80); IS(AuthzpFalse);

    Begin(); Name(0xF9, L"Level"); Token(0x87); IS(AuthzpTrue);
    Begin(); Name(0xF9, L"Absent"); Token(0x87); IS(AuthzpFalse);
    Begin(); Name(0xF9, L"Absent"); Token(0x8D); IS(AuthzpTrue);
    Begin(); Name(0xF9, L"Level"); IS(AuthzpTrue);
    Begin(); Name(0xF9, L"Zero"); Token(0xA2); IS(AuthzpTrue);

    for (Index = 0; Index < RTL_NUMBER_OF(Logic); Index++)
    {
        Begin(); Name(0xF9, Truths[Logic[Index].Left]); Name(0xF9, Truths[Logic[Index].Right]); Token(0xA0);
        IS(Logic[Index].And);
        Begin(); Name(0xF9, Truths[Logic[Index].Left]); Name(0xF9, Truths[Logic[Index].Right]); Token(0xA1);
        IS(Logic[Index].Or);
    }

    Begin(); Counted(0x51, &Group, RtlLengthSid(&Group)); Token(0x89); IS(AuthzpTrue);
    Begin(); Counted(0x51, &Other, RtlLengthSid(&Other)); Token(0x89); IS(AuthzpFalse);
    Begin(); Counted(0x51, &Other, RtlLengthSid(&Other)); Token(0x8A); IS(AuthzpTrue);
    Begin(); Counted(0x51, &Other, RtlLengthSid(&Other)); Token(0x90); IS(AuthzpTrue);
    Size = 2 * (5 + RtlLengthSid(&Other));
    for (Index = 0; Index < 4; Index++)
    {
        static const UCHAR Operators[] = {0x89, 0x8B, 0x90, 0x92};

        Begin(); Token(0x50); Bytes(&Size, 4);
        Counted(0x51, &Group, RtlLengthSid(&Group)); Counted(0x51, &Other, RtlLengthSid(&Other));
        Token(Operators[Index]);
        IS(Index == 1 || Index == 2 ? AuthzpTrue : AuthzpFalse);
    }

    /* damaged expressions are unknown at every length, never true */
    CompareText(L"Team", L"Sales", L"Finance", 0x80);
    Size = CodeLength;
    for (Index = 4; Index < Size; Index++)
    {
        CodeLength = Index;
        UseCondition();
        Context.UserClaims.Count = RTL_NUMBER_OF(Claims);
        Context.UserClaims.Items = Claims;
        HOST_CHECK(Check(MAXIMUM_ALLOWED) == ERROR_SUCCESS);
        HOST_CHECK_MSG(!(Masks[0] & 1), "length %u", Index);
    }
    Begin(); IS(AuthzpUnknown);
    Begin(); Token(0x80); IS(AuthzpUnknown);
    Begin(); Token(0xA0); IS(AuthzpUnknown);
    Begin(); Number(1); IS(AuthzpUnknown);
    Begin(); Name(0xF9, L"Level"); Name(0xF9, L"Level"); IS(AuthzpUnknown);
    Begin(); for (Index = 0; Index < 200; Index++) { Token(0x18); Bytes("\0\0\0\0", 4); } IS(AuthzpUnknown);
}

static void TestResource(void)
{
    struct { CLAIM_SECURITY_ATTRIBUTE_RELATIVE_V1 Claim; ULONG Second; WCHAR Name[8]; WCHAR One[8], Two[6]; } Data;
    AUTHZP_TRUTH Expected;
    ULONG Trial;

    for (Trial = 0; Trial < 4; Trial++)
    {
        memset(&Data, 0, sizeof(Data));
        Data.Claim.Name = FIELD_OFFSET(__typeof__(Data), Name);
        Data.Claim.ValueType = CLAIM_SECURITY_ATTRIBUTE_TYPE_STRING;
        Data.Claim.ValueCount = 2;
        Data.Claim.Values.ppString[0] = FIELD_OFFSET(__typeof__(Data), One);
        Data.Second = FIELD_OFFSET(__typeof__(Data), Two);
        memcpy(Data.Name, L"Project", 16);
        memcpy(Data.One, L"Finance", 16);
        memcpy(Data.Two, Trial == 1 ? L"Maths" : L"Sales", 12);
        Expected = Trial == 0 ? AuthzpTrue : Trial == 1 ? AuthzpFalse : AuthzpUnknown;
        if (Trial == 2) Data.Second = 0xFFFFFFF0;
        if (Trial == 3) Data.Claim.ValueCount = 0x40000001;

        Begin();
        Name(0xF9, L"Team");
        Name(0xFA, L"project");
        Token(0x80);
        UseCondition();
        Context.UserClaims.Count = RTL_NUMBER_OF(Claims);
        Context.UserClaims.Items = Claims;
        Ace(1, SYSTEM_RESOURCE_ATTRIBUTE_ACE_TYPE, 0, 0, NULL, &World, &Data, sizeof(Data));
        HOST_CHECK(Check(MAXIMUM_ALLOWED) == ERROR_SUCCESS);
        HOST_CHECK_MSG(Masks[0] == (Expected == AuthzpTrue ? 1u : Expected == AuthzpFalse ? 2u : 0u),
                       "trial %u mask %x", Trial, Masks[0]);
    }
}

static BOOL Answer, Fails;
static ULONG Calls;

static BOOL CALLBACK Callback(AUTHZ_CLIENT_CONTEXT_HANDLE Client, PACE_HEADER Header, PVOID Arguments, PBOOL Applicable)
{
    Calls++;
    HOST_CHECK(Client == (AUTHZ_CLIENT_CONTEXT_HANDLE)&Context && Arguments == &Calls);
    if (Fails)
    {
        SetLastError(ERROR_BAD_ENVIRONMENT);
        return FALSE;
    }
    *Applicable = Answer;
    return TRUE;
}

static void TestCallback(void)
{
    Reset();
    Ace(0, ACCESS_ALLOWED_CALLBACK_ACE_TYPE, 0, 1, NULL, &User, "data", 4);
    Ace(0, ACCESS_DENIED_CALLBACK_ACE_TYPE, 0, 2, NULL, &User, "data", 4);
    Ace(0, ACCESS_ALLOWED_CALLBACK_ACE_TYPE, 0, 4, NULL, &Other, "data", 4);
    ALLOW(2, &User);
    Request.OptionalArguments = &Calls;
    REFUSED(MAXIMUM_ALLOWED, ERROR_ACCESS_DENIED);
    Manager.pfnAccessCheck = Callback;
    Answer = TRUE;
    GRANTED(MAXIMUM_ALLOWED, 1);
    HOST_CHECK(Calls == 2);
    Answer = FALSE;
    GRANTED(MAXIMUM_ALLOWED, 2);
    Fails = TRUE;
    HOST_CHECK(Check(2) == ERROR_BAD_ENVIRONMENT);
    HOST_CHECK(Masks[0] == 0 && Errors[0] == ERROR_ACCESS_DENIED);
}

static void TestSeveral(void)
{
    PSECURITY_DESCRIPTOR Optional[1] = {&Second};

    /* one list after the other; an optional descriptor without a list adds nothing */
    Reset();
    ALLOW(1, &User);
    Second = Descriptor;
    Second.Dacl = (PACL)Acl[1];
    Ace(1, ACCESS_DENIED_ACE_TYPE, 0, 3, NULL, &User, NULL, 0);
    Ace(1, ACCESS_ALLOWED_ACE_TYPE, 0, 6, NULL, &User, NULL, 0);
    Descriptor.Sacl = NULL;
    Request.DesiredAccess = MAXIMUM_ALLOWED;
    HOST_CHECK(AuthzpCheckAccess(&Context, &Request, &Descriptor, Optional, 1, NULL, &Reply) == ERROR_SUCCESS);
    HOST_CHECK(Masks[0] == 5);
    Second.Dacl = NULL;
    HOST_CHECK(AuthzpCheckAccess(&Context, &Request, &Descriptor, Optional, 1, NULL, &Reply) == ERROR_SUCCESS);
    HOST_CHECK(Masks[0] == 1);
    HOST_CHECK(AuthzpCheckAccess(&Context, &Request, &Descriptor, NULL, 1, NULL, &Reply) == ERROR_INVALID_PARAMETER);
}

static void TestDamagedList(void)
{
    PACE_HEADER Header;

    Reset();
    ALLOW(1, &User);
    Header = ALLOW(2, &User);
    ((PISID)((PUCHAR)Header + 8))->SubAuthorityCount = 15;
    HOST_CHECK(Check(1) == ERROR_INVALID_ACL);
    HOST_CHECK(Masks[0] == 0 && Errors[0] == ERROR_ACCESS_DENIED);
    Reset();
    ALLOW(1, &User);
    ((PACL)Acl[0])->AceCount = 2;
    HOST_CHECK(Check(1) == ERROR_INVALID_ACL);
    HOST_CHECK(Masks[0] == 0);
}

static void TestAudit(void)
{
    AUTHZP_AUDIT_EVENT Event = {0};
    BOOL Generate;

    Reset();
    ALLOW(1, &User);
    Ace(1, SYSTEM_AUDIT_ACE_TYPE, SUCCESSFUL_ACCESS_ACE_FLAG, 1, NULL, &World, NULL, 0);
    Ace(1, SYSTEM_AUDIT_ACE_TYPE, FAILED_ACCESS_ACE_FLAG, 2, NULL, &User, NULL, 0);
    Request.DesiredAccess = 1;
    Audits[0] = 7;
    AuthzpCheckAccess(&Context, &Request, &Descriptor, NULL, 0, NULL, &Reply);
    HOST_CHECK(Audits[0] == 0);
    AuthzpCheckAccess(&Context, &Request, &Descriptor, NULL, 0, &Event, &Reply);
    HOST_CHECK(Audits[0] == AUTHZ_GENERATE_SUCCESS_AUDIT);
    Request.DesiredAccess = 2;
    AuthzpCheckAccess(&Context, &Request, &Descriptor, NULL, 0, &Event, &Reply);
    HOST_CHECK(Audits[0] == AUTHZ_GENERATE_FAILURE_AUDIT);
    Request.DesiredAccess = 4;
    AuthzpCheckAccess(&Context, &Request, &Descriptor, NULL, 0, &Event, &Reply);
    HOST_CHECK(Audits[0] == 0);
    Event.Flags = AUTHZ_NO_FAILURE_AUDIT;
    Request.DesiredAccess = 2;
    AuthzpCheckAccess(&Context, &Request, &Descriptor, NULL, 0, &Event, &Reply);
    HOST_CHECK(Audits[0] == 0);
    HOST_CHECK(AuthzpEvaluateSacl(&Context, &Request, (PACL)Acl[1], 2, FALSE, &Generate) == ERROR_SUCCESS && Generate);
    HOST_CHECK(AuthzpEvaluateSacl(&Context, &Request, (PACL)Acl[1], 2, TRUE, &Generate) == ERROR_SUCCESS && !Generate);
}

static CENTRAL_ACCESS_POLICY_ENTRY Entry;
static PCENTRAL_ACCESS_POLICY_ENTRY EntryList[] = {&Entry};
static CENTRAL_ACCESS_POLICY Policy;
static BOOL HasPolicy, Applicable;
static ULONG Freed;

static BOOL WINAPI GetPolicy(AUTHZ_CLIENT_CONTEXT_HANDLE Client, PSID Id, PVOID Arguments, PBOOL Applies, PVOID *Result)
{
    HOST_CHECK(RtlEqualSid(Id, &Other));
    *Applies = Applicable;
    *Result = HasPolicy ? &Policy : NULL;
    return TRUE;
}

static void WINAPI FreePolicy(PVOID Data) { HOST_CHECK(Data == &Policy); Freed++; }

static void TestPolicy(void)
{
    static ULONG List[64];

    Reset();
    ALLOW(1, &User);
    memcpy(List, Acl[0], Lengths[0]);
    Reset();
    ALLOW(3, &User);
    Ace(1, SYSTEM_SCOPED_POLICY_ID_ACE_TYPE, 0, 0, NULL, &Other, NULL, 0);
    GRANTED(MAXIMUM_ALLOWED, 3);
    Manager.pfnGetCentralAccessPolicy = GetPolicy;
    Manager.pfnFreeCentralAccessPolicy = FreePolicy;
    GRANTED(MAXIMUM_ALLOWED, 3);
    Applicable = TRUE;
    REFUSED(MAXIMUM_ALLOWED, ERROR_ACCESS_DENIED);
    Groups[2] = (SID_AND_ATTRIBUTES){&Admins, SE_GROUP_ENABLED};
    Context.Groups.Count = 3;
    GRANTED(MAXIMUM_ALLOWED, 3);
    HasPolicy = TRUE;
    Policy.CAPECount = 1;
    Policy.CAPEs = EntryList;
    Second = Descriptor;
    Second.Dacl = (PACL)List;
    Entry.SD = &Second;
    GRANTED(MAXIMUM_ALLOWED, 1);
    REFUSED(2, ERROR_ACCESS_DENIED);
    HOST_CHECK(Freed == 2);
    Compare(L"Zero", 1, 0x80);
    Entry.AppliesTo = Code;
    Entry.LengthAppliesTo = CodeLength;
    Context.UserClaims.Count = RTL_NUMBER_OF(Claims);
    Context.UserClaims.Items = Claims;
    GRANTED(MAXIMUM_ALLOWED, 3);
    Entry.LengthAppliesTo = 0;
    Manager.flags = AUTHZ_RM_FLAG_NO_CENTRAL_ACCESS_POLICIES;
    GRANTED(MAXIMUM_ALLOWED, 3);
}

/* The token that GetTokenInformation reads */
static AUTHZP_TOKEN_ATTRIBUTES TokenLocal = {1};
static DWORD TokenSize, TokenError;
static ULONG Conversions;

BOOL WINAPI GetTokenInformation(HANDLE Token, TOKEN_INFORMATION_CLASS Class, LPVOID Buffer, DWORD Size, PDWORD Needed)
{
    static DWORD No;
    static TOKEN_GROUPS NoGroups;
    static CLAIM_SECURITY_ATTRIBUTES_INFORMATION NoClaims = {1};
    TOKEN_USER Owner = {{&User, 0}};
    const void *Answer = &NoGroups;

    *Needed = FIELD_OFFSET(TOKEN_GROUPS, Groups);
    if (Class == TokenUser)
        Answer = &Owner, *Needed = sizeof(Owner);
    else if (Class == TokenUserClaimAttributes || Class == TokenDeviceClaimAttributes)
        Answer = &NoClaims, *Needed = sizeof(NoClaims);
    else if (Class == TokenIsAppContainer)
        Answer = &No, *Needed = sizeof(No);
    else if (Class == TokenSecurityAttributes)
        Answer = &TokenLocal, *Needed = TokenSize;
    if (Class == TokenSecurityAttributes && TokenError != ERROR_SUCCESS)
        return SetLastError(TokenError), FALSE;
    if (Size < *Needed)
        return SetLastError(ERROR_INSUFFICIENT_BUFFER), FALSE;
    memcpy(Buffer, Answer, *Needed);
    return TRUE;
}

static AUTHZ_CLIENT_CONTEXT_HANDLE FromToken(void)
{
    AUTHZ_CLIENT_CONTEXT_HANDLE Made = NULL, Copy = NULL;
    LUID Id = {0};

#if DBG
    Manager.Tag = RESMAN_TAG;
#endif
    TokenSize = sizeof(TokenLocal);
    HOST_CHECK(AuthzInitializeContextFromToken(0, (HANDLE)1, (AUTHZ_RESOURCE_MANAGER_HANDLE)&Manager, NULL, Id, NULL,
                                               &Made));
    if (Made == NULL)
        return NULL;
    /* what is known, and what is not, goes into a copy */
    if (Conversions++ % 2 == 0)
        return Made;
    HOST_CHECK(AuthzInitializeContextFromAuthzContext(0, Made, NULL, Id, NULL, &Copy));
    AuthzFreeContext(Made);
    return Copy;
}

/* The mask tells how the condition in Code ends, see UseCondition */
static void CheckLocal(AUTHZ_CLIENT_CONTEXT_HANDLE Made, AUTHZP_TRUTH Truth, int Line)
{
    if (Made == NULL)
        return;
    UseCondition();
    memset(Masks, 0xCC, sizeof(Masks));
    Request.DesiredAccess = MAXIMUM_ALLOWED;
    HOST_CHECK(AuthzpCheckAccess((PAUTHZ_CLIENT_CONTEXT)Made, &Request, &Descriptor, NULL, 0, NULL, &Reply) ==
               ERROR_SUCCESS);
    HOST_CHECK_MSG(Masks[0] == (Truth == AuthzpTrue ? 1u : Truth == AuthzpFalse ? 2u : 0u), "line %d mask %x", Line,
                   Masks[0]);
}

#define LOCAL(Made, Truth) CheckLocal(Made, Truth, __LINE__)

static void TestTokenAttributes(void)
{
    static WCHAR NameText[] = L"Cleared?", TextValue[] = L"Sales?";
    static ULONG64 One[] = {1, 1};
    static BYTE Bytes3[] = {1, 2, 3};
    static UNICODE_STRING Texts[] = {{10, 10, TextValue}, {0, 0, NULL}};
    static AUTHZP_TOKEN_FQBN Product = {7, {10, 10, TextValue}};
    static CLAIM_SECURITY_ATTRIBUTE_OCTET_STRING_VALUE Octets = {Bytes3, sizeof(Bytes3)};
    AUTHZ_SECURITY_ATTRIBUTE_OPERATION Operation;
    AUTHZP_TOKEN_ATTRIBUTE Attributes[] =
    {
        {{14, 14, NameText}, AUTHZ_SECURITY_ATTRIBUTE_TYPE_UINT64, 0, 0, 2, One},
        {RTL_CONSTANT_STRING(L"Team"), AUTHZ_SECURITY_ATTRIBUTE_TYPE_STRING, 0, 0, 2, Texts},
        {RTL_CONSTANT_STRING(L"Product"), AUTHZ_SECURITY_ATTRIBUTE_TYPE_FQBN, 0, 0, 1, &Product},
        {RTL_CONSTANT_STRING(L"Bytes"), AUTHZ_SECURITY_ATTRIBUTE_TYPE_OCTET_STRING, 0, 0, 1, &Octets},
    };
    AUTHZ_CLIENT_CONTEXT_HANDLE Made;
    PAUTHZP_ATTRIBUTES List;
    DWORD Size;
    ULONG Trial, Damage;

    Reset();
    for (Trial = 0; Trial < 2; Trial++)
    {
        TokenLocal.Version = 1;
        TokenLocal.AttributeCount = RTL_NUMBER_OF(Attributes);
        TokenLocal.Attributes = Attributes;
        Made = FromToken();
        if (Made == NULL)
            return;
        List = &((PAUTHZ_CLIENT_CONTEXT)Made)->LocalAttributes;
        HOST_CHECK(List->Count == 4 && List->Items[0].ValueCount == 1 && List->Items[1].ValueCount == 2);
        HOST_CHECK(List->Items[2].Values[0].Integer == 7 && List->Items[2].Values[0].Length == 10);
        HOST_CHECK(List->Items[3].Values[0].Length == 3 && memcmp(List->Items[3].Values[0].Data, Bytes3, 3) == 0);
        Begin(); Name(0xF8, L"cleared"); Token(0x87); LOCAL(Made, AuthzpTrue);
        Begin(); Name(0xF8, L"cleared"); Token(0x8D); LOCAL(Made, AuthzpFalse);
        Begin(); Name(0xF8, L"Other"); Token(0x8D); LOCAL(Made, AuthzpTrue);
        Begin(); Name(0xF8, L"Cleared"); Number(1); Token(0x80); LOCAL(Made, AuthzpTrue);
        Begin(); Name(0xF8, L"Team"); Name(0x10, L"sales"); Token(0x86); LOCAL(Made, AuthzpTrue);
        HOST_CHECK(!AuthzGetInformationFromContext(Made, AuthzContextInfoSecurityAttributes, 0, &Size, NULL) &&
                   LastError == ERROR_INSUFFICIENT_BUFFER);
        AuthzFreeContext(Made);

        TokenLocal.AttributeCount = 0;
        TokenLocal.Attributes = NULL;
        Made = FromToken();
        Begin(); Name(0xF8, L"Cleared"); Token(0x8D); LOCAL(Made, AuthzpTrue);
        if (Made != NULL)
            AuthzFreeContext(Made);
    }

    /* a token that does not tell its attributes */
    for (Trial = 0; Trial < 12; Trial++)
    {
        Damage = Trial / 2;
        TokenError = Damage == 0 ? ERROR_INVALID_PARAMETER : ERROR_SUCCESS;
        TokenLocal.Version = Damage == 1 ? 2 : 1;
        TokenLocal.AttributeCount = 2;
        TokenLocal.Attributes = Damage == 2 ? NULL : Attributes;
        Attributes[1].ValueType = Damage == 3 ? 0x77 : AUTHZ_SECURITY_ATTRIBUTE_TYPE_STRING;
        Attributes[1].Values = Damage == 4 ? NULL : Texts;
        Attributes[1].Name.Length = Damage == 5 ? 0 : 8;
        Made = FromToken();
        if (Made == NULL)
            continue;
        HOST_CHECK_MSG(((PAUTHZ_CLIENT_CONTEXT)Made)->LocalAttributes.Count == 0, "damage %u", Damage);
        Begin(); Name(0xF8, L"Cleared"); Token(0x87); LOCAL(Made, AuthzpUnknown);
        Begin(); Name(0xF8, L"Cleared"); Token(0x8D); LOCAL(Made, AuthzpUnknown);
        Begin(); Name(0xF8, L"Cleared"); Token(0xA2); LOCAL(Made, AuthzpUnknown);
        Begin(); Name(0xF8, L"Cleared"); Number(1); Token(0x81); LOCAL(Made, AuthzpUnknown);
        Begin(); Name(0xF9, L"Cleared"); Token(0x8D); LOCAL(Made, AuthzpTrue);
        HOST_CHECK(!AuthzGetInformationFromContext(Made, AuthzContextInfoSecurityAttributes, 0, &Size, NULL) &&
                   LastError == ERROR_NOT_SUPPORTED);
        Operation = AUTHZ_SECURITY_ATTRIBUTE_OPERATION_ADD;
        HOST_CHECK(!AuthzModifySecurityAttributes(Made, &Operation, NULL) && LastError == ERROR_NOT_SUPPORTED);
        Operation = AUTHZ_SECURITY_ATTRIBUTE_OPERATION_REPLACE_ALL;
        HOST_CHECK(AuthzModifySecurityAttributes(Made, &Operation, NULL));
        Begin(); Name(0xF8, L"Cleared"); Token(0x8D); LOCAL(Made, AuthzpTrue);
        AuthzFreeContext(Made);
    }
    TokenError = ERROR_SUCCESS;
}

int main(void)
{
#if DBG
    Context.Tag = CLIENTCTX_TAG;
#endif
    TestPlain();
    TestOwnerAndPrivileges();
    TestNarrowed();
    TestObjects();
    TestConditions();
    TestResource();
    TestCallback();
    TestSeveral();
    TestDamagedList();
    TestAudit();
    TestPolicy();
    TestTokenAttributes();
    return HOST_CHECK_DONE();
}
