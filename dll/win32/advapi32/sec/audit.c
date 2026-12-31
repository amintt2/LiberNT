/*
 * COPYRIGHT:       See COPYING in the top level directory
 * PROJECT:         ReactOS system libraries
 * FILE:            lib/advapi32/sec/audit.c
 * PURPOSE:         Audit functions
 * PROGRAMMER:      Eric Kohl
 * UPDATE HISTORY:
 *                  Created 07/19/2003
 */

/* INCLUDES *****************************************************************/

#include <advapi32.h>

/* FUNCTIONS ****************************************************************/

NTSYSCALLAPI
NTSTATUS
NTAPI
NtAccessCheckByTypeAndAuditAlarm(
    PUNICODE_STRING, PVOID, PUNICODE_STRING, PUNICODE_STRING, PSECURITY_DESCRIPTOR, PSID, ACCESS_MASK,
    AUDIT_EVENT_TYPE, ULONG, POBJECT_TYPE_LIST, ULONG, PGENERIC_MAPPING, BOOLEAN, PACCESS_MASK, PNTSTATUS,
    PBOOLEAN);

NTSYSCALLAPI
NTSTATUS
NTAPI
NtAccessCheckByTypeResultListAndAuditAlarm(
    PUNICODE_STRING, PVOID, PUNICODE_STRING, PUNICODE_STRING, PSECURITY_DESCRIPTOR, PSID, ACCESS_MASK,
    AUDIT_EVENT_TYPE, ULONG, POBJECT_TYPE_LIST, ULONG, PGENERIC_MAPPING, BOOLEAN, PACCESS_MASK, PNTSTATUS,
    PBOOLEAN);

NTSYSCALLAPI
NTSTATUS
NTAPI
NtAccessCheckByTypeResultListAndAuditAlarmByHandle(
    PUNICODE_STRING, PVOID, HANDLE, PUNICODE_STRING, PUNICODE_STRING, PSECURITY_DESCRIPTOR, PSID, ACCESS_MASK,
    AUDIT_EVENT_TYPE, ULONG, POBJECT_TYPE_LIST, ULONG, PGENERIC_MAPPING, BOOLEAN, PACCESS_MASK, PNTSTATUS,
    PBOOLEAN);

typedef struct _AUDITED_NAMES
{
    UNICODE_STRING Subsystem;
    UNICODE_STRING ObjectType;
    UNICODE_STRING Object;
} AUDITED_NAMES, *PAUDITED_NAMES;

static
VOID
InitAuditedNames(
    _Out_ PAUDITED_NAMES Names,
    _In_ PCWSTR Subsystem,
    _In_ PCWSTR ObjectType,
    _In_opt_ PCWSTR Object)
{
    RtlInitUnicodeString(&Names->Subsystem, Subsystem);
    RtlInitUnicodeString(&Names->ObjectType, ObjectType);
    RtlInitUnicodeString(&Names->Object, Object);
}

static
VOID
FreeAuditedNames(
    _Inout_ PAUDITED_NAMES Names)
{
    RtlFreeUnicodeString(&Names->Subsystem);
    RtlFreeUnicodeString(&Names->ObjectType);
    RtlFreeUnicodeString(&Names->Object);
}

static
BOOL
CreateAuditedNames(
    _Out_ PAUDITED_NAMES Names,
    _In_ PCSTR Subsystem,
    _In_ PCSTR ObjectType,
    _In_opt_ PCSTR Object)
{
    RtlZeroMemory(Names, sizeof(*Names));
    if (RtlCreateUnicodeStringFromAsciiz(&Names->Subsystem, Subsystem) &&
        RtlCreateUnicodeStringFromAsciiz(&Names->ObjectType, ObjectType) &&
        (Object == NULL || RtlCreateUnicodeStringFromAsciiz(&Names->Object, Object)))
    {
        return TRUE;
    }
    FreeAuditedNames(Names);
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return FALSE;
}

/*
 * @implemented
 */
BOOL WINAPI
AccessCheckAndAuditAlarmA(LPCSTR SubsystemName,
                          LPVOID HandleId,
                          LPSTR ObjectTypeName,
                          LPSTR ObjectName,
                          PSECURITY_DESCRIPTOR SecurityDescriptor,
                          DWORD DesiredAccess,
                          PGENERIC_MAPPING GenericMapping,
                          BOOL ObjectCreation,
                          LPDWORD GrantedAccess,
                          LPBOOL AccessStatus,
                          LPBOOL pfGenerateOnClose)
{
    AUDITED_NAMES Names;
    BOOL Result;

    if (!CreateAuditedNames(&Names, SubsystemName, ObjectTypeName, ObjectName))
        return FALSE;
    Result = AccessCheckAndAuditAlarmW(Names.Subsystem.Buffer, HandleId, Names.ObjectType.Buffer, Names.Object.Buffer,
                                       SecurityDescriptor, DesiredAccess, GenericMapping, ObjectCreation,
                                       GrantedAccess, AccessStatus, pfGenerateOnClose);
    FreeAuditedNames(&Names);
    return Result;
}


/*
 * @implemented
 */
BOOL WINAPI
AccessCheckAndAuditAlarmW(LPCWSTR SubsystemName,
                          LPVOID HandleId,
                          LPWSTR ObjectTypeName,
                          LPWSTR ObjectName,
                          PSECURITY_DESCRIPTOR SecurityDescriptor,
                          DWORD DesiredAccess,
                          PGENERIC_MAPPING GenericMapping,
                          BOOL ObjectCreation,
                          LPDWORD GrantedAccess,
                          LPBOOL AccessStatus,
                          LPBOOL pfGenerateOnClose)
{
    UNICODE_STRING SubsystemNameU;
    UNICODE_STRING ObjectTypeNameU;
    UNICODE_STRING ObjectNameU;
    NTSTATUS LocalAccessStatus;
    BOOLEAN GenerateOnClose;
    NTSTATUS Status;

    RtlInitUnicodeString(&SubsystemNameU,
                         (PWSTR)SubsystemName);
    RtlInitUnicodeString(&ObjectTypeNameU,
                         (PWSTR)ObjectTypeName);
    RtlInitUnicodeString(&ObjectNameU,
                         (PWSTR)ObjectName);

    Status = NtAccessCheckAndAuditAlarm(&SubsystemNameU,
                                        HandleId,
                                        &ObjectTypeNameU,
                                        &ObjectNameU,
                                        SecurityDescriptor,
                                        DesiredAccess,
                                        GenericMapping,
                                        ObjectCreation,
                                        GrantedAccess,
                                        &LocalAccessStatus,
                                        &GenerateOnClose);

    *pfGenerateOnClose = (BOOL)GenerateOnClose;

    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    if (!NT_SUCCESS(LocalAccessStatus))
    {
        *AccessStatus = FALSE;
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    *AccessStatus = TRUE;

    return TRUE;
}


/*
 * @implemented
 */
BOOL WINAPI
ObjectCloseAuditAlarmA(LPCSTR SubsystemName,
                       LPVOID HandleId,
                       BOOL GenerateOnClose)
{
    UNICODE_STRING Name;
    NTSTATUS Status;

    if (!RtlCreateUnicodeStringFromAsciiz(&Name, SubsystemName))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }

    Status = NtCloseObjectAuditAlarm(&Name,
                                     HandleId,
                                     GenerateOnClose);
    RtlFreeUnicodeString(&Name);
    if (!NT_SUCCESS (Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}


/*
 * @implemented
 */
BOOL WINAPI
ObjectCloseAuditAlarmW(LPCWSTR SubsystemName,
                       LPVOID HandleId,
                       BOOL GenerateOnClose)
{
    UNICODE_STRING Name;
    NTSTATUS Status;

    RtlInitUnicodeString(&Name,
                         (PWSTR)SubsystemName);

    Status = NtCloseObjectAuditAlarm(&Name,
                                     HandleId,
                                     GenerateOnClose);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}


/*
 * @implemented
 */
BOOL WINAPI
ObjectDeleteAuditAlarmA(LPCSTR SubsystemName,
                        LPVOID HandleId,
                        BOOL GenerateOnClose)
{
    UNICODE_STRING Name;
    NTSTATUS Status;

    if (!RtlCreateUnicodeStringFromAsciiz(&Name, SubsystemName))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }

    Status = NtDeleteObjectAuditAlarm(&Name,
                                      HandleId,
                                      GenerateOnClose);
    RtlFreeUnicodeString(&Name);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}


/*
 * @implemented
 */
BOOL WINAPI
ObjectDeleteAuditAlarmW(LPCWSTR SubsystemName,
                        LPVOID HandleId,
                        BOOL GenerateOnClose)
{
    UNICODE_STRING Name;
    NTSTATUS Status;

    RtlInitUnicodeString(&Name,
                         (PWSTR)SubsystemName);

    Status = NtDeleteObjectAuditAlarm(&Name,
                                      HandleId,
                                      GenerateOnClose);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}


/*
 * @implemented
 */
BOOL WINAPI
ObjectOpenAuditAlarmA(LPCSTR SubsystemName,
                      LPVOID HandleId,
                      LPSTR ObjectTypeName,
                      LPSTR ObjectName,
                      PSECURITY_DESCRIPTOR pSecurityDescriptor,
                      HANDLE ClientToken,
                      DWORD DesiredAccess,
                      DWORD GrantedAccess,
                      PPRIVILEGE_SET Privileges,
                      BOOL ObjectCreation,
                      BOOL AccessGranted,
                      LPBOOL GenerateOnClose)
{
    UNICODE_STRING SubsystemNameU;
    UNICODE_STRING ObjectTypeNameU;
    UNICODE_STRING ObjectNameU;
    NTSTATUS Status;

    RtlCreateUnicodeStringFromAsciiz(&SubsystemNameU,
                                     (PCHAR)SubsystemName);
    RtlCreateUnicodeStringFromAsciiz(&ObjectTypeNameU,
                                     (PCHAR)ObjectTypeName);
    RtlCreateUnicodeStringFromAsciiz(&ObjectNameU,
                                     (PCHAR)ObjectName);

    Status = NtOpenObjectAuditAlarm(&SubsystemNameU,
                                    HandleId,
                                    &ObjectTypeNameU,
                                    &ObjectNameU,
                                    pSecurityDescriptor,
                                    ClientToken,
                                    DesiredAccess,
                                    GrantedAccess,
                                    Privileges,
                                    ObjectCreation,
                                    AccessGranted,
                                    (PBOOLEAN)GenerateOnClose);
    RtlFreeUnicodeString(&SubsystemNameU);
    RtlFreeUnicodeString(&ObjectTypeNameU);
    RtlFreeUnicodeString(&ObjectNameU);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}


/*
 * @implemented
 */
BOOL WINAPI
ObjectOpenAuditAlarmW(LPCWSTR SubsystemName,
                      LPVOID HandleId,
                      LPWSTR ObjectTypeName,
                      LPWSTR ObjectName,
                      PSECURITY_DESCRIPTOR pSecurityDescriptor,
                      HANDLE ClientToken,
                      DWORD DesiredAccess,
                      DWORD GrantedAccess,
                      PPRIVILEGE_SET Privileges,
                      BOOL ObjectCreation,
                      BOOL AccessGranted,
                      LPBOOL GenerateOnClose)
{
    UNICODE_STRING SubsystemNameU;
    UNICODE_STRING ObjectTypeNameU;
    UNICODE_STRING ObjectNameU;
    NTSTATUS Status;

    RtlInitUnicodeString(&SubsystemNameU,
                         (PWSTR)SubsystemName);
    RtlInitUnicodeString(&ObjectTypeNameU,
                         (PWSTR)ObjectTypeName);
    RtlInitUnicodeString(&ObjectNameU,
                         (PWSTR)ObjectName);

    Status = NtOpenObjectAuditAlarm(&SubsystemNameU,
                                    HandleId,
                                    &ObjectTypeNameU,
                                    &ObjectNameU,
                                    pSecurityDescriptor,
                                    ClientToken,
                                    DesiredAccess,
                                    GrantedAccess,
                                    Privileges,
                                    ObjectCreation,
                                    AccessGranted,
                                    (PBOOLEAN)GenerateOnClose);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}


/*
 * @implemented
 */
BOOL WINAPI
ObjectPrivilegeAuditAlarmA(LPCSTR SubsystemName,
                           LPVOID HandleId,
                           HANDLE ClientToken,
                           DWORD DesiredAccess,
                           PPRIVILEGE_SET Privileges,
                           BOOL AccessGranted)
{
    UNICODE_STRING SubsystemNameU;
    NTSTATUS Status;

    RtlCreateUnicodeStringFromAsciiz(&SubsystemNameU,
                                     (PCHAR)SubsystemName);

    Status = NtPrivilegeObjectAuditAlarm(&SubsystemNameU,
                                         HandleId,
                                         ClientToken,
                                         DesiredAccess,
                                         Privileges,
                                         AccessGranted);
    RtlFreeUnicodeString (&SubsystemNameU);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}


/*
 * @implemented
 */
BOOL WINAPI
ObjectPrivilegeAuditAlarmW(LPCWSTR SubsystemName,
                           LPVOID HandleId,
                           HANDLE ClientToken,
                           DWORD DesiredAccess,
                           PPRIVILEGE_SET Privileges,
                           BOOL AccessGranted)
{
    UNICODE_STRING SubsystemNameU;
    NTSTATUS Status;

    RtlInitUnicodeString(&SubsystemNameU,
                         (PWSTR)SubsystemName);

    Status = NtPrivilegeObjectAuditAlarm(&SubsystemNameU,
                                         HandleId,
                                         ClientToken,
                                         DesiredAccess,
                                         Privileges,
                                         AccessGranted);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}


/*
 * @implemented
 */
BOOL WINAPI
PrivilegedServiceAuditAlarmA(LPCSTR SubsystemName,
                             LPCSTR ServiceName,
                             HANDLE ClientToken,
                             PPRIVILEGE_SET Privileges,
                             BOOL AccessGranted)
{
    UNICODE_STRING SubsystemNameU;
    UNICODE_STRING ServiceNameU;
    NTSTATUS Status;

    RtlCreateUnicodeStringFromAsciiz(&SubsystemNameU,
                                     (PCHAR)SubsystemName);
    RtlCreateUnicodeStringFromAsciiz(&ServiceNameU,
                                     (PCHAR)ServiceName);

    Status = NtPrivilegedServiceAuditAlarm(&SubsystemNameU,
                                           &ServiceNameU,
                                           ClientToken,
                                           Privileges,
                                           AccessGranted);
    RtlFreeUnicodeString(&SubsystemNameU);
    RtlFreeUnicodeString(&ServiceNameU);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}


/*
 * @implemented
 */
BOOL WINAPI
PrivilegedServiceAuditAlarmW(LPCWSTR SubsystemName,
                             LPCWSTR ServiceName,
                             HANDLE ClientToken,
                             PPRIVILEGE_SET Privileges,
                             BOOL AccessGranted)
{
    UNICODE_STRING SubsystemNameU;
    UNICODE_STRING ServiceNameU;
    NTSTATUS Status;

    RtlInitUnicodeString(&SubsystemNameU,
                         (PWSTR)SubsystemName);
    RtlInitUnicodeString(&ServiceNameU,
                         (PWSTR)ServiceName);

    Status = NtPrivilegedServiceAuditAlarm(&SubsystemNameU,
                                           &ServiceNameU,
                                           ClientToken,
                                           Privileges,
                                           AccessGranted);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}


typedef struct _AUDITED_CHECK
{
    PVOID HandleId;
    HANDLE ClientToken;
    PSECURITY_DESCRIPTOR SecurityDescriptor;
    PSID PrincipalSelfSid;
    ACCESS_MASK DesiredAccess;
    AUDIT_EVENT_TYPE AuditType;
    ULONG Flags;
    POBJECT_TYPE_LIST ObjectTypeList;
    ULONG ObjectTypeListLength;
    PGENERIC_MAPPING GenericMapping;
    BOOL ObjectCreation;
} AUDITED_CHECK, *PAUDITED_CHECK;

static
BOOL
CheckAudited(
    _In_ PAUDITED_NAMES Names,
    _In_ const AUDITED_CHECK *Check,
    _Out_ LPDWORD GrantedAccess,
    _Out_ LPBOOL AccessStatus,
    _Out_ LPBOOL GenerateOnClose)
{
    ACCESS_MASK Granted;
    NTSTATUS Status, Result;
    BOOLEAN Generate;

    Status = NtAccessCheckByTypeAndAuditAlarm(&Names->Subsystem, Check->HandleId, &Names->ObjectType, &Names->Object,
                                              Check->SecurityDescriptor, Check->PrincipalSelfSid, Check->DesiredAccess,
                                              Check->AuditType, Check->Flags, Check->ObjectTypeList,
                                              Check->ObjectTypeListLength, Check->GenericMapping,
                                              Check->ObjectCreation != FALSE, &Granted, &Result, &Generate);
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    *GrantedAccess = Granted;
    *GenerateOnClose = Generate;
    *AccessStatus = NT_SUCCESS(Result);
    /* The check itself worked, so a refusal is a result and not a failure */
    if (!NT_SUCCESS(Result))
        SetLastError(RtlNtStatusToDosError(Result));
    return TRUE;
}

static
BOOL
CheckAuditedList(
    _In_ PAUDITED_NAMES Names,
    _In_ const AUDITED_CHECK *Check,
    _In_ BOOL ByHandle,
    _Out_ LPDWORD GrantedAccess,
    _Out_ LPDWORD AccessStatusList,
    _Out_ LPBOOL GenerateOnClose)
{
    PNTSTATUS Results = (PNTSTATUS)AccessStatusList;
    NTSTATUS Status;
    BOOLEAN Generate;
    ULONG Index;

    if (ByHandle)
    {
        Status = NtAccessCheckByTypeResultListAndAuditAlarmByHandle(&Names->Subsystem, Check->HandleId,
                                                                    Check->ClientToken, &Names->ObjectType,
                                                                    &Names->Object, Check->SecurityDescriptor,
                                                                    Check->PrincipalSelfSid, Check->DesiredAccess,
                                                                    Check->AuditType, Check->Flags,
                                                                    Check->ObjectTypeList, Check->ObjectTypeListLength,
                                                                    Check->GenericMapping,
                                                                    Check->ObjectCreation != FALSE, GrantedAccess,
                                                                    Results, &Generate);
    }
    else
    {
        Status = NtAccessCheckByTypeResultListAndAuditAlarm(&Names->Subsystem, Check->HandleId, &Names->ObjectType,
                                                            &Names->Object, Check->SecurityDescriptor,
                                                            Check->PrincipalSelfSid, Check->DesiredAccess,
                                                            Check->AuditType, Check->Flags, Check->ObjectTypeList,
                                                            Check->ObjectTypeListLength, Check->GenericMapping,
                                                            Check->ObjectCreation != FALSE, GrantedAccess, Results,
                                                            &Generate);
    }
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    for (Index = 0; Index < Check->ObjectTypeListLength; Index++)
        AccessStatusList[Index] = RtlNtStatusToDosError(Results[Index]);
    *GenerateOnClose = Generate;
    return TRUE;
}

BOOL
WINAPI
AccessCheckByTypeResultListAndAuditAlarmByHandleW(
    _In_ LPCWSTR SubsystemName,
    _In_opt_ LPVOID HandleId,
    _In_ HANDLE ClientToken,
    _In_ LPCWSTR ObjectTypeName,
    _In_opt_ LPCWSTR ObjectName,
    _In_ PSECURITY_DESCRIPTOR pSecurityDescriptor,
    _In_opt_ PSID PrincipalSelfSid,
    _In_ DWORD DesiredAccess,
    _In_ AUDIT_EVENT_TYPE AuditType,
    _In_ DWORD Flags,
    _Inout_updates_opt_(ObjectTypeListLength) POBJECT_TYPE_LIST ObjectTypeList,
    _In_ DWORD ObjectTypeListLength,
    _In_ PGENERIC_MAPPING GenericMapping,
    _In_ BOOL ObjectCreation,
    _Out_writes_(ObjectTypeListLength) LPDWORD GrantedAccess,
    _Out_writes_(ObjectTypeListLength) LPDWORD AccessStatusList,
    _Out_ LPBOOL pfGenerateOnClose)
{
    const AUDITED_CHECK Check =
    {
        HandleId, ClientToken, pSecurityDescriptor, PrincipalSelfSid, DesiredAccess, AuditType, Flags, ObjectTypeList,
        ObjectTypeListLength, GenericMapping, ObjectCreation
    };
    AUDITED_NAMES Names;

    InitAuditedNames(&Names, SubsystemName, ObjectTypeName, ObjectName);
    return CheckAuditedList(&Names, &Check, TRUE, GrantedAccess, AccessStatusList, pfGenerateOnClose);
}

BOOL
WINAPI
AccessCheckByTypeResultListAndAuditAlarmByHandleA(
    _In_ LPCSTR SubsystemName,
    _In_opt_ LPVOID HandleId,
    _In_ HANDLE ClientToken,
    _In_ LPCSTR ObjectTypeName,
    _In_opt_ LPCSTR ObjectName,
    _In_ PSECURITY_DESCRIPTOR pSecurityDescriptor,
    _In_opt_ PSID PrincipalSelfSid,
    _In_ DWORD DesiredAccess,
    _In_ AUDIT_EVENT_TYPE AuditType,
    _In_ DWORD Flags,
    _Inout_updates_opt_(ObjectTypeListLength) POBJECT_TYPE_LIST ObjectTypeList,
    _In_ DWORD ObjectTypeListLength,
    _In_ PGENERIC_MAPPING GenericMapping,
    _In_ BOOL ObjectCreation,
    _Out_writes_(ObjectTypeListLength) LPDWORD GrantedAccess,
    _Out_writes_(ObjectTypeListLength) LPDWORD AccessStatusList,
    _Out_ LPBOOL pfGenerateOnClose)
{
    const AUDITED_CHECK Check =
    {
        HandleId, ClientToken, pSecurityDescriptor, PrincipalSelfSid, DesiredAccess, AuditType, Flags, ObjectTypeList,
        ObjectTypeListLength, GenericMapping, ObjectCreation
    };
    AUDITED_NAMES Names;
    BOOL Result;

    if (!CreateAuditedNames(&Names, SubsystemName, ObjectTypeName, ObjectName))
        return FALSE;
    Result = CheckAuditedList(&Names, &Check, TRUE, GrantedAccess, AccessStatusList, pfGenerateOnClose);
    FreeAuditedNames(&Names);
    return Result;
}

BOOL
WINAPI
AccessCheckByTypeResultListAndAuditAlarmW(
    _In_ LPCWSTR SubsystemName,
    _In_opt_ LPVOID HandleId,
    _In_ LPCWSTR ObjectTypeName,
    _In_opt_ LPCWSTR ObjectName,
    _In_ PSECURITY_DESCRIPTOR pSecurityDescriptor,
    _In_opt_ PSID PrincipalSelfSid,
    _In_ DWORD DesiredAccess,
    _In_ AUDIT_EVENT_TYPE AuditType,
    _In_ DWORD Flags,
    _Inout_updates_opt_(ObjectTypeListLength) POBJECT_TYPE_LIST ObjectTypeList,
    _In_ DWORD ObjectTypeListLength,
    _In_ PGENERIC_MAPPING GenericMapping,
    _In_ BOOL ObjectCreation,
    _Out_writes_(ObjectTypeListLength) LPDWORD GrantedAccess,
    _Out_writes_(ObjectTypeListLength) LPDWORD AccessStatusList,
    _Out_ LPBOOL pfGenerateOnClose)
{
    const AUDITED_CHECK Check =
    {
        HandleId, NULL, pSecurityDescriptor, PrincipalSelfSid, DesiredAccess, AuditType, Flags, ObjectTypeList,
        ObjectTypeListLength, GenericMapping, ObjectCreation
    };
    AUDITED_NAMES Names;

    InitAuditedNames(&Names, SubsystemName, ObjectTypeName, ObjectName);
    return CheckAuditedList(&Names, &Check, FALSE, GrantedAccess, AccessStatusList, pfGenerateOnClose);
}

BOOL
WINAPI
AccessCheckByTypeResultListAndAuditAlarmA(
    _In_ LPCSTR SubsystemName,
    _In_opt_ LPVOID HandleId,
    _In_ LPCSTR ObjectTypeName,
    _In_opt_ LPCSTR ObjectName,
    _In_ PSECURITY_DESCRIPTOR pSecurityDescriptor,
    _In_opt_ PSID PrincipalSelfSid,
    _In_ DWORD DesiredAccess,
    _In_ AUDIT_EVENT_TYPE AuditType,
    _In_ DWORD Flags,
    _Inout_updates_opt_(ObjectTypeListLength) POBJECT_TYPE_LIST ObjectTypeList,
    _In_ DWORD ObjectTypeListLength,
    _In_ PGENERIC_MAPPING GenericMapping,
    _In_ BOOL ObjectCreation,
    _Out_writes_(ObjectTypeListLength) LPDWORD GrantedAccess,
    _Out_writes_(ObjectTypeListLength) LPDWORD AccessStatusList,
    _Out_ LPBOOL pfGenerateOnClose)
{
    const AUDITED_CHECK Check =
    {
        HandleId, NULL, pSecurityDescriptor, PrincipalSelfSid, DesiredAccess, AuditType, Flags, ObjectTypeList,
        ObjectTypeListLength, GenericMapping, ObjectCreation
    };
    AUDITED_NAMES Names;
    BOOL Result;

    if (!CreateAuditedNames(&Names, SubsystemName, ObjectTypeName, ObjectName))
        return FALSE;
    Result = CheckAuditedList(&Names, &Check, FALSE, GrantedAccess, AccessStatusList, pfGenerateOnClose);
    FreeAuditedNames(&Names);
    return Result;
}

BOOL
WINAPI
AccessCheckByTypeAndAuditAlarmW(
    _In_ LPCWSTR SubsystemName,
    _In_opt_ LPVOID HandleId,
    _In_ LPCWSTR ObjectTypeName,
    _In_opt_ LPCWSTR ObjectName,
    _In_ PSECURITY_DESCRIPTOR pSecurityDescriptor,
    _In_opt_ PSID PrincipalSelfSid,
    _In_ DWORD DesiredAccess,
    _In_ AUDIT_EVENT_TYPE AuditType,
    _In_ DWORD Flags,
    _Inout_updates_opt_(ObjectTypeListLength) POBJECT_TYPE_LIST ObjectTypeList,
    _In_ DWORD ObjectTypeListLength,
    _In_ PGENERIC_MAPPING GenericMapping,
    _In_ BOOL ObjectCreation,
    _Out_ LPDWORD GrantedAccess,
    _Out_ LPBOOL AccessStatus,
    _Out_ LPBOOL pfGenerateOnClose)
{
    const AUDITED_CHECK Check =
    {
        HandleId, NULL, pSecurityDescriptor, PrincipalSelfSid, DesiredAccess, AuditType, Flags, ObjectTypeList,
        ObjectTypeListLength, GenericMapping, ObjectCreation
    };
    AUDITED_NAMES Names;

    InitAuditedNames(&Names, SubsystemName, ObjectTypeName, ObjectName);
    return CheckAudited(&Names, &Check, GrantedAccess, AccessStatus, pfGenerateOnClose);
}

BOOL
WINAPI
AccessCheckByTypeAndAuditAlarmA(
    _In_ LPCSTR SubsystemName,
    _In_opt_ LPVOID HandleId,
    _In_ LPCSTR ObjectTypeName,
    _In_opt_ LPCSTR ObjectName,
    _In_ PSECURITY_DESCRIPTOR pSecurityDescriptor,
    _In_opt_ PSID PrincipalSelfSid,
    _In_ DWORD DesiredAccess,
    _In_ AUDIT_EVENT_TYPE AuditType,
    _In_ DWORD Flags,
    _Inout_updates_opt_(ObjectTypeListLength) POBJECT_TYPE_LIST ObjectTypeList,
    _In_ DWORD ObjectTypeListLength,
    _In_ PGENERIC_MAPPING GenericMapping,
    _In_ BOOL ObjectCreation,
    _Out_ LPDWORD GrantedAccess,
    _Out_ LPBOOL AccessStatus,
    _Out_ LPBOOL pfGenerateOnClose)
{
    const AUDITED_CHECK Check =
    {
        HandleId, NULL, pSecurityDescriptor, PrincipalSelfSid, DesiredAccess, AuditType, Flags, ObjectTypeList,
        ObjectTypeListLength, GenericMapping, ObjectCreation
    };
    AUDITED_NAMES Names;
    BOOL Result;

    if (!CreateAuditedNames(&Names, SubsystemName, ObjectTypeName, ObjectName))
        return FALSE;
    Result = CheckAudited(&Names, &Check, GrantedAccess, AccessStatus, pfGenerateOnClose);
    FreeAuditedNames(&Names);
    return Result;
}

/* EOF */
