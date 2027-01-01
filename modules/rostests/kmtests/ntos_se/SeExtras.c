/*
 * PROJECT:     LiberNT kernel-mode tests
 * LICENSE:     See COPYING in the top-level directory
 * PURPOSE:     Test token-state access checks, critical ACE removal, auto-inherit flags, logon session and image callbacks
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <kmt_test.h>

#define NDEBUG
#include <debug.h>

static
NTSTATUS
NTAPI
TestLogonTerminated(
    _In_ PLUID LogonId,
    _In_ PESILO Silo,
    _In_ PVOID Context)
{
    UNREFERENCED_PARAMETER(LogonId);
    UNREFERENCED_PARAMETER(Silo);
    UNREFERENCED_PARAMETER(Context);
    return STATUS_SUCCESS;
}

static
VOID
NTAPI
TestImageCallback(
    _In_opt_ PVOID CallbackContext,
    _In_ SE_IMAGE_TYPE ImageType,
    _Inout_ PBDCB_IMAGE_INFORMATION ImageInformation)
{
    UNREFERENCED_PARAMETER(CallbackContext);
    UNREFERENCED_PARAMETER(ImageType);
    UNREFERENCED_PARAMETER(ImageInformation);
}

static
PSECURITY_DESCRIPTOR
BuildDescriptor(
    _In_ PSID Sid,
    _In_ BOOLEAN Critical,
    _In_ SECURITY_DESCRIPTOR_CONTROL Control)
{
    ULONG AclSize = sizeof(ACL) + FIELD_OFFSET(ACCESS_ALLOWED_ACE, SidStart) + RtlLengthSid(Sid);
    PSECURITY_DESCRIPTOR Sd;
    PACL Acl;
    PACE_HEADER Ace;

    Sd = ExAllocatePoolZero(PagedPool, sizeof(SECURITY_DESCRIPTOR) + AclSize, 'dsTK');
    if (Sd == NULL) return NULL;
    Acl = (PACL)((PUCHAR)Sd + sizeof(SECURITY_DESCRIPTOR));
    RtlCreateSecurityDescriptor(Sd, SECURITY_DESCRIPTOR_REVISION);
    RtlCreateAcl(Acl, AclSize, ACL_REVISION);
    RtlAddAccessAllowedAce(Acl, ACL_REVISION, GENERIC_ALL, Sid);
    if (Critical && NT_SUCCESS(RtlGetAce(Acl, 0, (PVOID *)&Ace)))
        Ace->AceFlags |= CRITICAL_ACE_FLAG;
    RtlSetDaclSecurityDescriptor(Sd, TRUE, Acl, FALSE);
    ((PISECURITY_DESCRIPTOR)Sd)->Control |= Control;
    return Sd;
}

static const UCHAR MissingAttributeExists[] =
{
    'a', 'r', 't', 'x', 0xF8, 8, 0, 0, 0, 'N', 0, 'o', 0, 'p', 0, 'e', 0, 0x87, 0, 0
};

static
PSECURITY_DESCRIPTOR
BuildSaclDescriptor(
    _In_ UCHAR AceType,
    _In_ UCHAR AceFlags,
    _In_ ACCESS_MASK Mask,
    _In_ PSID Sid,
    _In_reads_bytes_opt_(ConditionLength) const UCHAR *Condition,
    _In_ ULONG ConditionLength)
{
    USHORT AceSize = (USHORT)(FIELD_OFFSET(ACCESS_ALLOWED_ACE, SidStart) + RtlLengthSid(Sid) + ConditionLength);
    ULONG AclSize = sizeof(ACL) + AceSize;
    PSECURITY_DESCRIPTOR Sd;
    PACCESS_ALLOWED_ACE Ace;
    PACL Acl;

    Sd = ExAllocatePoolZero(PagedPool, sizeof(SECURITY_DESCRIPTOR) + AclSize, 'dsTK');
    if (Sd == NULL) return NULL;
    Acl = (PACL)((PUCHAR)Sd + sizeof(SECURITY_DESCRIPTOR));
    RtlCreateSecurityDescriptor(Sd, SECURITY_DESCRIPTOR_REVISION);
    RtlCreateAcl(Acl, AclSize, ACL_REVISION);
    Ace = (PACCESS_ALLOWED_ACE)(Acl + 1);
    Ace->Header.AceType = AceType;
    Ace->Header.AceFlags = AceFlags;
    Ace->Header.AceSize = AceSize;
    Ace->Mask = Mask;
    RtlCopySid(RtlLengthSid(Sid), &Ace->SidStart, Sid);
    if (Condition != NULL)
        RtlCopyMemory((PUCHAR)&Ace->SidStart + RtlLengthSid(Sid), Condition, ConditionLength);
    Acl->AceCount = 1;
    RtlSetSaclSecurityDescriptor(Sd, TRUE, Acl, FALSE);
    return Sd;
}

static
ACCESS_MASK
AdjustedAccess(
    _In_ PVOID AuxData,
    _In_ POBJECT_TYPE ObjectType,
    _In_opt_ PSECURITY_DESCRIPTOR Sd,
    _In_ ULONG PrivilegeFlags,
    _In_ BOOLEAN Constraints)
{
    GENERIC_MAPPING Mapping = { FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE, FILE_ALL_ACCESS };
    ACCESS_STATE AccessState;
    ACCESS_MASK Granted;
    NTSTATUS Status;

    if (Sd == NULL) return 0xDEADBEEF;
    RtlZeroMemory(&AccessState, sizeof(AccessState));
    Status = SeCreateAccessState(&AccessState, AuxData, READ_CONTROL, &Mapping);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status)) return 0xDEADBEEF;
    AccessState.Flags = (AccessState.Flags & ~(TOKEN_HAS_BACKUP_PRIVILEGE | TOKEN_HAS_RESTORE_PRIVILEGE)) | PrivilegeFlags;
    AccessState.PreviouslyGrantedAccess = 0x11F01FF;
    if (Constraints)
        SeAdjustAccessStateForAccessConstraints(ObjectType, Sd, &AccessState);
    else
        SeAdjustAccessStateForTrustLabel(ObjectType, Sd, &AccessState);
    Granted = AccessState.PreviouslyGrantedAccess;
    SeDeleteAccessState(&AccessState);
    return Granted;
}

static
BOOLEAN
ShouldCheckParent(
    _In_ PVOID AuxData,
    _In_opt_ PSECURITY_DESCRIPTOR Sd,
    _In_ ACCESS_MASK Remaining)
{
    GENERIC_MAPPING Mapping = { FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE, FILE_ALL_ACCESS };
    ACCESS_STATE AccessState;
    BOOLEAN Result;
    NTSTATUS Status;

    if (Sd == NULL) return 2;
    RtlZeroMemory(&AccessState, sizeof(AccessState));
    Status = SeCreateAccessState(&AccessState, AuxData, READ_CONTROL, &Mapping);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status)) return 2;
    AccessState.RemainingDesiredAccess = Remaining;
    Result = SeShouldCheckForAccessRightsFromParent(*IoFileObjectType, Sd, &AccessState);
    SeDeleteAccessState(&AccessState);
    return Result;
}

static
VOID
TestTrustAndFilter(VOID)
{
    static SID_IDENTIFIER_AUTHORITY TrustAuthority = {SECURITY_PROCESS_TRUST_AUTHORITY};
    UCHAR ProtectedBuffer[SECURITY_MAX_SID_SIZE], NoneBuffer[SECURITY_MAX_SID_SIZE];
    PSID ProtectedSid = (PSID)ProtectedBuffer, NoneSid = (PSID)NoneBuffer;
    PSECURITY_DESCRIPTOR Trust, TrustNone, Filter, FilterProtected, Empty;
    const ULONG Both = TOKEN_HAS_BACKUP_PRIVILEGE | TOKEN_HAS_RESTORE_PRIVILEGE;
    PVOID AuxData;

    AuxData = ExAllocatePoolZero(PagedPool, 0xE0, 'SAmK');
    if (!AuxData)
    {
        skip(0, "no memory\n");
        return;
    }
    RtlInitializeSid(ProtectedSid, &TrustAuthority, 2);
    *RtlSubAuthoritySid(ProtectedSid, 0) = 1024;
    *RtlSubAuthoritySid(ProtectedSid, 1) = 8192;
    RtlInitializeSid(NoneSid, &TrustAuthority, 2);
    *RtlSubAuthoritySid(NoneSid, 0) = 0;
    *RtlSubAuthoritySid(NoneSid, 1) = 0;

    Trust = BuildSaclDescriptor(SYSTEM_PROCESS_TRUST_LABEL_ACE_TYPE, 0, READ_CONTROL, ProtectedSid, NULL, 0);
    TrustNone = BuildSaclDescriptor(SYSTEM_PROCESS_TRUST_LABEL_ACE_TYPE, 0, READ_CONTROL, NoneSid, NULL, 0);
    Filter = BuildSaclDescriptor(SYSTEM_ACCESS_FILTER_ACE_TYPE, 0, READ_CONTROL, SeExports->SeWorldSid,
                                 MissingAttributeExists, sizeof(MissingAttributeExists));
    FilterProtected = BuildSaclDescriptor(SYSTEM_ACCESS_FILTER_ACE_TYPE, TRUST_PROTECTED_FILTER_ACE_FLAG, READ_CONTROL,
                                          SeExports->SeWorldSid, MissingAttributeExists, sizeof(MissingAttributeExists));
    Empty = BuildSaclDescriptor(SYSTEM_PROCESS_TRUST_LABEL_ACE_TYPE, INHERIT_ONLY_ACE | OBJECT_INHERIT_ACE,
                                READ_CONTROL, ProtectedSid, NULL, 0);

    ok_eq_hex(AdjustedAccess(AuxData, *IoFileObjectType, Trust, Both, FALSE), 0x20060UL);
    ok_eq_hex(AdjustedAccess(AuxData, *IoFileObjectType, Trust, TOKEN_HAS_BACKUP_PRIVILEGE, FALSE), 0xF0176UL);
    ok_eq_hex(AdjustedAccess(AuxData, *IoFileObjectType, Trust, 0, FALSE), 0x11F01FFUL);
    ok_eq_hex(AdjustedAccess(AuxData, *PsProcessType, Trust, Both, FALSE), 0x11F01FFUL);
    ok_eq_hex(AdjustedAccess(AuxData, *IoFileObjectType, TrustNone, Both, FALSE), 0x11F01FFUL);
    ok_eq_hex(AdjustedAccess(AuxData, *IoFileObjectType, Empty, Both, FALSE), 0x11F01FFUL);
    ok_eq_hex(AdjustedAccess(AuxData, *IoFileObjectType, Trust, Both, TRUE), 0x20060UL);
    ok_eq_hex(AdjustedAccess(AuxData, *IoFileObjectType, FilterProtected, Both, FALSE), 0x11F01FFUL);
    ok_eq_hex(AdjustedAccess(AuxData, *IoFileObjectType, FilterProtected, Both, TRUE), 0x1020060UL);
    ok_eq_hex(AdjustedAccess(AuxData, *IoFileObjectType, Filter, Both, TRUE), 0x11F01FFUL);

    ok_eq_bool(ShouldCheckParent(AuxData, Empty, FILE_READ_DATA), TRUE);
    ok_eq_bool(ShouldCheckParent(AuxData, TrustNone, FILE_READ_DATA), TRUE);
    ok_eq_bool(ShouldCheckParent(AuxData, Trust, READ_CONTROL), FALSE);
    ok_eq_bool(ShouldCheckParent(AuxData, Filter, READ_CONTROL), TRUE);
    ok_eq_bool(ShouldCheckParent(AuxData, Filter, READ_CONTROL | ACCESS_SYSTEM_SECURITY), TRUE);
    ok_eq_bool(ShouldCheckParent(AuxData, Filter, FILE_READ_DATA), FALSE);
    ok_eq_bool(ShouldCheckParent(AuxData, FilterProtected, FILE_READ_DATA), FALSE);

    if (Trust) ExFreePoolWithTag(Trust, 'dsTK');
    if (TrustNone) ExFreePoolWithTag(TrustNone, 'dsTK');
    if (Filter) ExFreePoolWithTag(Filter, 'dsTK');
    if (FilterProtected) ExFreePoolWithTag(FilterProtected, 'dsTK');
    if (Empty) ExFreePoolWithTag(Empty, 'dsTK');
    ExFreePoolWithTag(AuxData, 'SAmK');
}

/* Only a descriptor with an owner is checked for a user mode caller, and the rights of its entries must be specific */
static
PSECURITY_DESCRIPTOR
BuildOwnedDescriptor(
    _In_ PSID Sid)
{
    PSECURITY_DESCRIPTOR Descriptor = BuildDescriptor(Sid, FALSE, 0);
    PACCESS_ALLOWED_ACE Ace;

    if (Descriptor == NULL)
        return NULL;
    ok_eq_hex(RtlSetOwnerSecurityDescriptor(Descriptor, SeExports->SeLocalSystemSid, FALSE), STATUS_SUCCESS);
    ok_eq_hex(RtlSetGroupSecurityDescriptor(Descriptor, SeExports->SeLocalSystemSid, FALSE), STATUS_SUCCESS);
    ok_eq_hex(RtlGetAce(((PISECURITY_DESCRIPTOR)Descriptor)->Dacl, 0, (PVOID *)&Ace), STATUS_SUCCESS);
    Ace->Mask = FILE_ALL_ACCESS;
    return Descriptor;
}

/* A check against captured access information answers as one against the token it was captured from */
static
VOID
TestAccessCheckFromState(
    _In_ PACCESS_TOKEN Token)
{
    static GENERIC_MAPPING Mapping = { FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE, FILE_ALL_ACCESS };
    PSECURITY_DESCRIPTOR Descriptors[3];
    PTOKEN_ACCESS_INFORMATION Information = NULL;
    TOKEN_ACCESS_INFORMATION Broken;
    ACCESS_MASK Granted, ExpectedGranted;
    NTSTATUS AccessStatus, ExpectedStatus, Status;
    BOOLEAN Allowed, Expected;
    ULONG Index;

    Status = SeQueryInformationToken(Token, TokenAccessInformation, (PVOID *)&Information);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (skip(NT_SUCCESS(Status), "no access information\n"))
        return;

    Descriptors[0] = BuildOwnedDescriptor(SeExports->SeWorldSid);
    Descriptors[1] = BuildOwnedDescriptor(SeExports->SeLocalSystemSid);
    Descriptors[2] = BuildOwnedDescriptor(SeExports->SeNullSid);
    for (Index = 0; Index < RTL_NUMBER_OF(Descriptors); Index++)
    {
        if (skip(Descriptors[Index] != NULL, "no descriptor %lu\n", Index))
            continue;
        ExpectedGranted = Granted = 0x5A5A5A5A;
        ExpectedStatus = AccessStatus = STATUS_PENDING;
        Expected = SeAccessCheckFromStateEx(Descriptors[Index], Token, NULL, FILE_READ_DATA, 0, NULL, &Mapping,
                                            UserMode, &ExpectedGranted, &ExpectedStatus);
        Allowed = SeAccessCheckFromState(Descriptors[Index], Information, NULL, FILE_READ_DATA, 0, NULL, &Mapping,
                                         UserMode, &Granted, &AccessStatus);
        ok(Allowed == Expected, "descriptor %lu: allowed %u, expected %u\n", Index, Allowed, Expected);
        ok_eq_hex(Granted, ExpectedGranted);
        ok_eq_hex(AccessStatus, ExpectedStatus);
        if (Index == 0)
            ok_eq_bool(Allowed, TRUE);
        if (Index == 2)
            ok_eq_bool(Allowed, FALSE);
    }

    if (Descriptors[0] != NULL)
    {
        Broken = *Information;
        Broken.SidHash = NULL;
        Allowed = SeAccessCheckFromState(Descriptors[0], &Broken, NULL, FILE_READ_DATA, 0, NULL, &Mapping,
                                         UserMode, &Granted, &AccessStatus);
        ok_eq_bool(Allowed, FALSE);
        ok_eq_hex(Granted, 0UL);
    }
    for (Index = 0; Index < RTL_NUMBER_OF(Descriptors); Index++)
    {
        if (Descriptors[Index] != NULL)
            ExFreePoolWithTag(Descriptors[Index], 'dsTK');
    }
    ExFreePool(Information);
}

typedef struct _TEST_ATTRIBUTE
{
    UNICODE_STRING Name;
    USHORT ValueType;
    USHORT Reserved;
    ULONG Flags;
    ULONG ValueCount;
    PULONG64 Values;
} TEST_ATTRIBUTE, *PTEST_ATTRIBUTE;

typedef struct _TEST_ATTRIBUTES
{
    USHORT Version;
    USHORT Reserved;
    ULONG AttributeCount;
    PTEST_ATTRIBUTE Attributes;
} TEST_ATTRIBUTES, *PTEST_ATTRIBUTES;

typedef NTSTATUS (NTAPI *PSE_QUERY_ATTRIBUTES)(PACCESS_TOKEN, PUNICODE_STRING, ULONG, PVOID, ULONG, PULONG);

#define TEST_ACL_SIZE 512

/* Grants everything to everyone and to the package, after a denial with a condition */
static
PSECURITY_DESCRIPTOR
BuildPackageDescriptor(
    _In_opt_ PSID Package,
    _In_reads_bytes_opt_(ConditionLength) const UCHAR *Condition,
    _In_ ULONG ConditionLength)
{
    ULONG SidLength = RtlLengthSid(SeExports->SeWorldSid);
    PSECURITY_DESCRIPTOR Descriptor;
    PACCESS_DENIED_ACE Ace;
    PACL Acl;

    Descriptor = ExAllocatePoolZero(PagedPool, sizeof(SECURITY_DESCRIPTOR) + TEST_ACL_SIZE, 'dsTK');
    if (Descriptor == NULL)
        return NULL;
    Acl = (PACL)((PUCHAR)Descriptor + sizeof(SECURITY_DESCRIPTOR));
    RtlCreateSecurityDescriptor(Descriptor, SECURITY_DESCRIPTOR_REVISION);
    RtlCreateAcl(Acl, TEST_ACL_SIZE, ACL_REVISION);
    if (Condition != NULL)
    {
        Ace = (PACCESS_DENIED_ACE)(Acl + 1);
        Ace->Header.AceType = ACCESS_DENIED_CALLBACK_ACE_TYPE;
        Ace->Header.AceSize = (USHORT)(FIELD_OFFSET(ACCESS_DENIED_ACE, SidStart) + SidLength + ConditionLength);
        Ace->Mask = FILE_ALL_ACCESS;
        RtlCopySid(SidLength, &Ace->SidStart, SeExports->SeWorldSid);
        RtlCopyMemory((PUCHAR)&Ace->SidStart + SidLength, Condition, ConditionLength);
        Acl->AceCount = 1;
    }
    ok_eq_hex(RtlAddAccessAllowedAce(Acl, ACL_REVISION, FILE_ALL_ACCESS, SeExports->SeWorldSid), STATUS_SUCCESS);
    if (Package != NULL)
        ok_eq_hex(RtlAddAccessAllowedAce(Acl, ACL_REVISION, FILE_ALL_ACCESS, Package), STATUS_SUCCESS);
    ok_eq_hex(RtlSetDaclSecurityDescriptor(Descriptor, TRUE, Acl, FALSE), STATUS_SUCCESS);
    ok_eq_hex(RtlSetOwnerSecurityDescriptor(Descriptor, SeExports->SeLocalSystemSid, FALSE), STATUS_SUCCESS);
    ok_eq_hex(RtlSetGroupSecurityDescriptor(Descriptor, SeExports->SeLocalSystemSid, FALSE), STATUS_SUCCESS);
    return Descriptor;
}

/* Checks the descriptor with the tokens and with their captured state, both must give the expected answer */
static
VOID
CheckBothWays(
    _In_ PCSTR Which,
    _In_opt_ PSECURITY_DESCRIPTOR Descriptor,
    _In_ PACCESS_TOKEN Primary,
    _In_opt_ PACCESS_TOKEN Client,
    _In_ BOOLEAN Expected)
{
    static GENERIC_MAPPING Mapping = { FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE, FILE_ALL_ACCESS };
    PTOKEN_ACCESS_INFORMATION PrimaryState = NULL, ClientState = NULL;
    NTSTATUS Status, TokenStatus = STATUS_PENDING, StateStatus = STATUS_PENDING;
    ACCESS_MASK TokenGranted = 0, StateGranted = 0;
    BOOLEAN Allowed;

    if (skip(Descriptor != NULL, "%s: no descriptor\n", Which))
        return;
    Status = SeQueryInformationToken(Primary, TokenAccessInformation, (PVOID *)&PrimaryState);
    if (NT_SUCCESS(Status) && Client != NULL)
        Status = SeQueryInformationToken(Client, TokenAccessInformation, (PVOID *)&ClientState);
    ok(Status == STATUS_SUCCESS, "%s: no access information: %08lx\n", Which, Status);
    if (NT_SUCCESS(Status))
    {
        Allowed = SeAccessCheckFromStateEx(Descriptor, Primary, Client, FILE_READ_DATA, 0, NULL, &Mapping, UserMode,
                                           &TokenGranted, &TokenStatus);
        ok(Allowed == Expected, "%s, token: allowed %u, status %08lx\n", Which, Allowed, TokenStatus);
        Allowed = SeAccessCheckFromState(Descriptor, PrimaryState, ClientState, FILE_READ_DATA, 0, NULL, &Mapping,
                                         UserMode, &StateGranted, &StateStatus);
        ok(Allowed == Expected, "%s, state: allowed %u, status %08lx\n", Which, Allowed, StateStatus);
        ok(StateGranted == TokenGranted, "%s: granted %lx, expected %lx\n", Which, StateGranted, TokenGranted);
        ok(StateStatus == TokenStatus, "%s: status %08lx, expected %08lx\n", Which, StateStatus, TokenStatus);
    }
    if (ClientState != NULL)
        ExFreePool(ClientState);
    if (PrimaryState != NULL)
        ExFreePool(PrimaryState);
    ExFreePoolWithTag(Descriptor, 'dsTK');
}

/* A process denies its objects to itself, or to others, by the number of its token */
static
VOID
TestProcUniqueFromState(
    _In_ PACCESS_TOKEN Token)
{
    static const WCHAR Name[] = L"TSA://ProcUnique";
    UNICODE_STRING Routine = RTL_CONSTANT_STRING(L"SeQuerySecurityAttributesToken");
    UNICODE_STRING Wanted = RTL_CONSTANT_STRING(L"TSA://ProcUnique");
    UCHAR Condition[96] = { 'a', 'r', 't', 'x', 0xF8 };
    ULONG Length = sizeof(Name) - sizeof(WCHAR), Size = 0, Used, Index;
    PSE_QUERY_ATTRIBUTES Query = MmGetSystemRoutineAddress(&Routine);
    PTEST_ATTRIBUTES Held;
    ULONG64 Number;
    NTSTATUS Status;
    ULONG Pass;

    if (skip(Query != NULL, "no SeQuerySecurityAttributesToken\n"))
        return;
    ok_eq_hex(Query(Token, &Wanted, 1, NULL, 0, &Size), STATUS_BUFFER_TOO_SMALL);
    Held = Size ? ExAllocatePoolZero(PagedPool, Size, 'tsAK') : NULL;
    if (skip(Held != NULL, "no room for the attribute\n"))
        return;
    Status = Query(Token, &Wanted, 1, Held, Size, &Size);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (NT_SUCCESS(Status) && Held->AttributeCount == 1 && Held->Attributes[0].ValueCount == 2)
    {
        for (Pass = 0; Pass < 2; Pass++)
        {
            Used = 5;
            RtlCopyMemory(&Condition[Used], &Length, sizeof(Length));
            Used += sizeof(Length);
            RtlCopyMemory(&Condition[Used], Name, Length);
            Used += Length;
            Condition[Used++] = 0x50;
            Size = 2 * (3 + sizeof(Number));
            RtlCopyMemory(&Condition[Used], &Size, sizeof(Size));
            Used += sizeof(Size);
            for (Index = 0; Index < 2; Index++)
            {
                /* The second pass asks for a number that the token does not have */
                Number = Held->Attributes[0].Values[Index] + (Pass ? 0x10000 : 0);
                Condition[Used++] = 0x04;
                RtlCopyMemory(&Condition[Used], &Number, sizeof(Number));
                Used += sizeof(Number);
                Condition[Used++] = 0x03;
                Condition[Used++] = 0x02;
            }
            Condition[Used++] = 0x80;
            while (Used % sizeof(ULONG))
                Condition[Used++] = 0;
            ok(Used <= sizeof(Condition), "condition of %lu bytes\n", Used);
            CheckBothWays(Pass ? "denied to another process" : "denied to this process",
                          BuildPackageDescriptor(NULL, Condition, Used), Token, NULL, Pass != 0);
        }
    }
    else
    {
        ok(FALSE, "the token has no usable TSA://ProcUnique\n");
    }
    ExFreePoolWithTag(Held, 'tsAK');
}

static
VOID
TestPackageFromState(
    _In_ BOOLEAN AllPackages)
{
    static SID_IDENTIFIER_AUTHORITY Authority = { SECURITY_APP_PACKAGE_AUTHORITY };
    UCHAR Buffer[SECURITY_MAX_SID_SIZE];
    SECURITY_SUBJECT_CONTEXT Subject;
    PSID Restricted = (PSID)Buffer;

    RtlInitializeSid(Restricted, &Authority, 2);
    *RtlSubAuthoritySid(Restricted, 0) = SECURITY_APP_PACKAGE_BASE_RID;
    *RtlSubAuthoritySid(Restricted, 1) = 2;

    SeCaptureSubjectContext(&Subject);
    ok(Subject.ClientToken != NULL, "the thread does not impersonate\n");
    if (Subject.ClientToken != NULL)
    {
        CheckBothWays("every package", BuildPackageDescriptor(SeExports->SeAllAppPackagesSid, NULL, 0),
                      Subject.PrimaryToken, Subject.ClientToken, AllPackages);
        CheckBothWays("every restricted package", BuildPackageDescriptor(Restricted, NULL, 0),
                      Subject.PrimaryToken, Subject.ClientToken, TRUE);
        CheckBothWays("no package", BuildPackageDescriptor(NULL, NULL, 0),
                      Subject.PrimaryToken, Subject.ClientToken, FALSE);
    }
    SeReleaseSubjectContext(&Subject);
}

/* The user mode part SeAccessStatePackage starts these two while it impersonates a package */
START_TEST(SeAccessStatePackage)
{
#ifdef _WIN64
    TestPackageFromState(TRUE);
#endif
}

START_TEST(SeAccessStateLpac)
{
#ifdef _WIN64
    TestPackageFromState(FALSE);
#endif
}

static
VOID
TestCveEvent(VOID)
{
    UNICODE_STRING Cve = RTL_CONSTANT_STRING(L"CVE-2015-0000");
    UNICODE_STRING Details = RTL_CONSTANT_STRING(L"kmtest");
    UNICODE_STRING Empty = { 0 };

    ok_eq_hex(SeEtwWriteKMCveEvent(&Cve, &Details), STATUS_SUCCESS);
    ok_eq_hex(SeEtwWriteKMCveEvent(&Cve, NULL), STATUS_SUCCESS);
    ok_eq_hex(SeEtwWriteKMCveEvent(NULL, &Details), STATUS_INVALID_PARAMETER);
    ok_eq_hex(SeEtwWriteKMCveEvent(&Empty, NULL), STATUS_INVALID_PARAMETER);
}

START_TEST(SeExtras)
{
    SECURITY_SUBJECT_CONTEXT Subject;
    PSECURITY_DESCRIPTOR Critical = NULL, Plain = NULL, Adjusted = (PSECURITY_DESCRIPTOR)1;
    GENERIC_MAPPING Mapping = { FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE, FILE_ALL_ACCESS };
    ACCESS_MASK Granted = 0;
    NTSTATUS AccessStatus = STATUS_PENDING, Status;
    BOOLEAN Removed = TRUE, Apply = TRUE, Staging = TRUE, Ok;
    ULONG SessionId = MAXULONG, Flags;
    BOOLEAN Service = 2;
    PVOID Handle = NULL;

    Status = SeRegisterLogonSessionTerminatedRoutineEx(TestLogonTerminated, (PVOID)1);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (NT_SUCCESS(Status))
    {
        ok_eq_hex(SeUnregisterLogonSessionTerminatedRoutineEx(TestLogonTerminated, (PVOID)2), STATUS_NOT_FOUND);
        ok_eq_hex(SeUnregisterLogonSessionTerminatedRoutineEx(TestLogonTerminated, (PVOID)1), STATUS_SUCCESS);
    }

    SeCaptureSubjectContext(&Subject);
    Status = SeQuerySessionIdTokenEx(SeQuerySubjectContextToken(&Subject), &SessionId, &Service);
    ok_eq_hex(Status, STATUS_SUCCESS);
    ok(Service == TRUE || Service == FALSE, "IsServiceSession %u\n", Service);
    trace("session %lu, service session %u\n", SessionId, Service);

#ifdef _WIN64
    TestAccessCheckFromState(SeQuerySubjectContextToken(&Subject));
    TestProcUniqueFromState(SeQuerySubjectContextToken(&Subject));
    TestCveEvent();
#endif

    Critical = BuildDescriptor(SeExports->SeWorldSid, TRUE, SE_DACL_AUTO_INHERITED);
    Plain = BuildDescriptor(SeExports->SeLocalSystemSid, FALSE, 0);
    if (Critical && Plain)
    {
        Ok = SeAccessCheckFromStateEx(Critical, Subject.PrimaryToken, NULL, FILE_READ_DATA, 0, NULL, &Mapping,
                                      KernelMode, &Granted, &AccessStatus);
        ok(Ok && AccessStatus == STATUS_SUCCESS && (Granted & FILE_READ_DATA), "access check: %d %lx %lx\n", Ok, AccessStatus, Granted);

        SeCheckForCriticalAceRemoval(Critical, Plain, &Subject, &Removed);
        ok(Removed == FALSE, "removing a critical ACE: reported %u\n", Removed);
        Removed = TRUE;
        SeCheckForCriticalAceRemoval(Critical, Critical, &Subject, &Removed);
        ok(Removed == FALSE, "keeping the critical ACE was reported as removal\n");
        Removed = TRUE;
        SeCheckForCriticalAceRemoval(Plain, Critical, &Subject, &Removed);
        ok(Removed == FALSE, "a descriptor without critical ACEs reported a removal\n");

        Flags = SeComputeAutoInheritByObjectType(*IoFileObjectType, NULL, Critical);
        ok(Flags & SEF_DACL_AUTO_INHERIT, "auto-inherit flags %lx from an auto-inherited parent\n", Flags);
        Flags = SeComputeAutoInheritByObjectType(*IoFileObjectType, NULL, Plain);
        ok(!(Flags & SEF_DACL_AUTO_INHERIT), "auto-inherit flags %lx from a plain parent\n", Flags);

        Status = SeAdjustObjectSecurity(NULL, Plain, Critical, &Subject, &Adjusted, &Apply);
        ok_eq_hex(Status, STATUS_NOT_IMPLEMENTED);
        trace("SeAdjustObjectSecurity: apply %u, adjusted %p\n", Apply, Adjusted);
        if (NT_SUCCESS(Status) && Apply && Adjusted) ExFreePool(Adjusted);
    }
    if (Critical) ExFreePoolWithTag(Critical, 'dsTK');
    if (Plain) ExFreePoolWithTag(Plain, 'dsTK');

    SeAuditingAnyFileEventsWithContextEx(NULL, &Subject, &Staging);
    trace("audit staging %u\n", Staging);
    SeReleaseSubjectContext(&Subject);

    Status = SeRegisterImageVerificationCallback(SeImageTypeDriver, SeImageVerificationCallbackInformational,
                                                 TestImageCallback, NULL, NULL, &Handle);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (NT_SUCCESS(Status)) SeUnregisterImageVerificationCallback(Handle);

    TestTrustAndFilter();
}
