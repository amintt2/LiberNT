/*
 * PROJECT:     ReactOS Kernel Transaction Manager API
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Transaction API entry points
 * COPYRIGHT:   Copyright 2010 Vincent Povirk for CodeWeavers
 * COPYRIGHT:   Adapted from Wine dlls/ktmw32/ktmw32_main.c
 */

#include <stdarg.h>

#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <ndk/rtlfuncs.h>
#include <ndk/obfuncs.h>
#include <xdk/nttmapi.h>
#include <ktmw32.h>

#include <wine/debug.h>

WINE_DEFAULT_DEBUG_CHANNEL(ktmw32);

static BOOL SetStatus(NTSTATUS Status)
{
    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }
    return TRUE;
}

static HANDLE ReturnHandle(NTSTATUS Status, HANDLE Handle)
{
    return SetStatus(Status) ? Handle : INVALID_HANDLE_VALUE;
}

static VOID InitializeAttributes(POBJECT_ATTRIBUTES ObjectAttributes, LPSECURITY_ATTRIBUTES SecurityAttributes)
{
    ULONG Attributes = OBJ_CASE_INSENSITIVE;

    if (SecurityAttributes && SecurityAttributes->bInheritHandle)
        Attributes |= OBJ_INHERIT;
    InitializeObjectAttributes(ObjectAttributes, NULL, Attributes, NULL,
                               SecurityAttributes ? SecurityAttributes->lpSecurityDescriptor : NULL);
}

static PLARGE_INTEGER MillisecondsToTimeout(PLARGE_INTEGER Timeout, DWORD Milliseconds)
{
    if (Milliseconds == INFINITE)
        return NULL;
    Timeout->QuadPart = (LONGLONG)Milliseconds * -10000;
    return Timeout;
}

HANDLE
WINAPI
CreateTransactionManager(
    _In_opt_ LPSECURITY_ATTRIBUTES TransactionAttributes,
    _In_opt_ LPWSTR LogFileName,
    _In_opt_ ULONG CreateOptions,
    _In_opt_ ULONG CommitStrength)
{
    OBJECT_ATTRIBUTES ObjectAttributes;
    UNICODE_STRING LogFileNameString;
    PUNICODE_STRING LogFileNamePointer = NULL;
    HANDLE Handle = NULL;
    ULONG Attributes = OBJ_CASE_INSENSITIVE;
    NTSTATUS Status;

    TRACE("(%p %s %lu %lu)\n", TransactionAttributes,
          debugstr_w(LogFileName), CreateOptions, CommitStrength);

    if (TransactionAttributes && TransactionAttributes->bInheritHandle)
        Attributes |= OBJ_INHERIT;
    InitializeObjectAttributes(&ObjectAttributes, NULL, Attributes, NULL,
                               TransactionAttributes ?
                                   TransactionAttributes->lpSecurityDescriptor : NULL);

    if (LogFileName)
    {
        RtlInitUnicodeString(&LogFileNameString, LogFileName);
        LogFileNamePointer = &LogFileNameString;
    }

    Status = NtCreateTransactionManager(&Handle, TRANSACTIONMANAGER_ALL_ACCESS,
                                        &ObjectAttributes, LogFileNamePointer,
                                        CreateOptions, CommitStrength);
    if (!SetStatus(Status))
        return INVALID_HANDLE_VALUE;

    return Handle;
}

HANDLE
WINAPI
CreateTransaction(
    _In_opt_ LPSECURITY_ATTRIBUTES SecurityAttributes,
    _In_opt_ LPGUID Uow,
    _In_opt_ DWORD CreateOptions,
    _In_opt_ DWORD IsolationLevel,
    _In_opt_ DWORD IsolationFlags,
    _In_opt_ DWORD Timeout,
    _In_opt_ LPWSTR Description)
{
    NTSTATUS Status;
    OBJECT_ATTRIBUTES ObjectAttributes;
    UNICODE_STRING DescriptionString;
    LARGE_INTEGER TimeoutValue;
    PLARGE_INTEGER TimeoutPointer = NULL;
    HANDLE Handle = NULL;
    ULONG Attributes = OBJ_CASE_INSENSITIVE;

    TRACE("(%p %p %lu %lu %lu %lu %s)\n", SecurityAttributes, Uow, CreateOptions, IsolationLevel, IsolationFlags, Timeout, debugstr_w(Description));

    if (SecurityAttributes && SecurityAttributes->bInheritHandle)
        Attributes |= OBJ_INHERIT;

    InitializeObjectAttributes(&ObjectAttributes, NULL, Attributes, NULL, SecurityAttributes ? SecurityAttributes->lpSecurityDescriptor : NULL);

    if (Description)
        RtlInitUnicodeString(&DescriptionString, Description);

    if (Timeout != INFINITE)
    {
        TimeoutValue.QuadPart = (LONGLONG)Timeout * -10000;
        TimeoutPointer = &TimeoutValue;
    }

    Status = NtCreateTransaction(&Handle, TRANSACTION_ALL_ACCESS, &ObjectAttributes, Uow, NULL, CreateOptions, IsolationLevel, IsolationFlags, TimeoutPointer, Description ? &DescriptionString : NULL);
    if (!SetStatus(Status))
        return INVALID_HANDLE_VALUE;

    return Handle;
}

BOOL
WINAPI
CommitTransaction(
    _In_ HANDLE TransactionHandle)
{
    TRACE("(%p)\n", TransactionHandle);
    return SetStatus(NtCommitTransaction(TransactionHandle, TRUE));
}

BOOL
WINAPI
RollbackTransaction(
    _In_ HANDLE TransactionHandle)
{
    TRACE("(%p)\n", TransactionHandle);
    return SetStatus(NtRollbackTransaction(TransactionHandle, TRUE));
}

BOOL
WINAPI
CommitComplete(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock)
{
    TRACE("(%p %p)\n", EnlistmentHandle, TmVirtualClock);
    return SetStatus(NtCommitComplete(EnlistmentHandle, TmVirtualClock));
}

BOOL
WINAPI
CommitEnlistment(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock)
{
    TRACE("(%p %p)\n", EnlistmentHandle, TmVirtualClock);
    return SetStatus(NtCommitEnlistment(EnlistmentHandle, TmVirtualClock));
}

BOOL
WINAPI
PrePrepareComplete(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock)
{
    TRACE("(%p %p)\n", EnlistmentHandle, TmVirtualClock);
    return SetStatus(NtPrePrepareComplete(EnlistmentHandle, TmVirtualClock));
}

BOOL
WINAPI
PrePrepareEnlistment(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock)
{
    TRACE("(%p %p)\n", EnlistmentHandle, TmVirtualClock);
    return SetStatus(NtPrePrepareEnlistment(EnlistmentHandle, TmVirtualClock));
}

BOOL
WINAPI
PrepareComplete(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock)
{
    TRACE("(%p %p)\n", EnlistmentHandle, TmVirtualClock);
    return SetStatus(NtPrepareComplete(EnlistmentHandle, TmVirtualClock));
}

BOOL
WINAPI
PrepareEnlistment(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock)
{
    TRACE("(%p %p)\n", EnlistmentHandle, TmVirtualClock);
    return SetStatus(NtPrepareEnlistment(EnlistmentHandle, TmVirtualClock));
}

BOOL
WINAPI
ReadOnlyEnlistment(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock)
{
    TRACE("(%p %p)\n", EnlistmentHandle, TmVirtualClock);
    return SetStatus(NtReadOnlyEnlistment(EnlistmentHandle, TmVirtualClock));
}

BOOL
WINAPI
RollbackComplete(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock)
{
    TRACE("(%p %p)\n", EnlistmentHandle, TmVirtualClock);
    return SetStatus(NtRollbackComplete(EnlistmentHandle, TmVirtualClock));
}

BOOL
WINAPI
RollbackEnlistment(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock)
{
    TRACE("(%p %p)\n", EnlistmentHandle, TmVirtualClock);
    return SetStatus(NtRollbackEnlistment(EnlistmentHandle, TmVirtualClock));
}

BOOL
WINAPI
SinglePhaseReject(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock)
{
    TRACE("(%p %p)\n", EnlistmentHandle, TmVirtualClock);
    return SetStatus(NtSinglePhaseReject(EnlistmentHandle, TmVirtualClock));
}

BOOL
WINAPI
CommitTransactionAsync(
    _In_ HANDLE TransactionHandle)
{
    NTSTATUS Status;

    TRACE("(%p)\n", TransactionHandle);

    Status = NtCommitTransaction(TransactionHandle, FALSE);
    if (Status == STATUS_PENDING)
    {
        SetLastError(ERROR_IO_PENDING);
        return FALSE;
    }
    return SetStatus(Status);
}

BOOL
WINAPI
RollbackTransactionAsync(
    _In_ HANDLE TransactionHandle)
{
    NTSTATUS Status;

    TRACE("(%p)\n", TransactionHandle);

    Status = NtRollbackTransaction(TransactionHandle, FALSE);
    if (!SetStatus(Status))
        return FALSE;
    SetLastError(ERROR_IO_PENDING);
    return TRUE;
}

HANDLE
WINAPI
CreateResourceManager(
    _In_opt_ LPSECURITY_ATTRIBUTES ResourceManagerAttributes,
    _In_ LPGUID ResourceManagerId,
    _In_opt_ DWORD CreateOptions,
    _In_ HANDLE TmHandle,
    _In_opt_ LPWSTR Description)
{
    OBJECT_ATTRIBUTES ObjectAttributes;
    UNICODE_STRING DescriptionString;
    HANDLE Handle = NULL;
    NTSTATUS Status;

    TRACE("(%p %s %lu %p %s)\n", ResourceManagerAttributes, debugstr_guid(ResourceManagerId),
          CreateOptions, TmHandle, debugstr_w(Description));

    InitializeAttributes(&ObjectAttributes, ResourceManagerAttributes);
    RtlInitUnicodeString(&DescriptionString, Description);
    Status = NtCreateResourceManager(&Handle, RESOURCEMANAGER_ALL_ACCESS, TmHandle, ResourceManagerId,
                                     &ObjectAttributes, CreateOptions,
                                     Description ? &DescriptionString : NULL);
    return ReturnHandle(Status, Handle);
}

HANDLE
WINAPI
CreateEnlistment(
    _In_opt_ LPSECURITY_ATTRIBUTES EnlistmentAttributes,
    _In_ HANDLE ResourceManagerHandle,
    _In_ HANDLE TransactionHandle,
    _In_ NOTIFICATION_MASK NotificationMask,
    _In_opt_ DWORD CreateOptions,
    _In_opt_ PVOID EnlistmentKey)
{
    OBJECT_ATTRIBUTES ObjectAttributes;
    HANDLE Handle = NULL;
    NTSTATUS Status;

    TRACE("(%p %p %p %#lx %lu %p)\n", EnlistmentAttributes, ResourceManagerHandle,
          TransactionHandle, NotificationMask, CreateOptions, EnlistmentKey);

    InitializeAttributes(&ObjectAttributes, EnlistmentAttributes);
    Status = NtCreateEnlistment(&Handle, ENLISTMENT_ALL_ACCESS, ResourceManagerHandle, TransactionHandle,
                                &ObjectAttributes, CreateOptions, NotificationMask, EnlistmentKey);
    return ReturnHandle(Status, Handle);
}

HANDLE
WINAPI
OpenTransaction(
    _In_ DWORD DesiredAccess,
    _In_ LPGUID TransactionId)
{
    OBJECT_ATTRIBUTES ObjectAttributes;
    HANDLE Handle = NULL;
    NTSTATUS Status;

    TRACE("(%#lx %s)\n", DesiredAccess, debugstr_guid(TransactionId));

    InitializeAttributes(&ObjectAttributes, NULL);
    Status = NtOpenTransaction(&Handle, DesiredAccess, &ObjectAttributes, TransactionId, NULL);
    return ReturnHandle(Status, Handle);
}

HANDLE
WINAPI
OpenResourceManager(
    _In_ DWORD DesiredAccess,
    _In_ HANDLE TmHandle,
    _In_ LPGUID ResourceManagerId)
{
    OBJECT_ATTRIBUTES ObjectAttributes;
    HANDLE Handle = NULL;
    NTSTATUS Status;

    TRACE("(%#lx %p %s)\n", DesiredAccess, TmHandle, debugstr_guid(ResourceManagerId));

    InitializeAttributes(&ObjectAttributes, NULL);
    Status = NtOpenResourceManager(&Handle, DesiredAccess, TmHandle, ResourceManagerId, &ObjectAttributes);
    return ReturnHandle(Status, Handle);
}

HANDLE
WINAPI
OpenEnlistment(
    _In_ DWORD DesiredAccess,
    _In_ HANDLE ResourceManagerHandle,
    _In_ LPGUID EnlistmentId)
{
    OBJECT_ATTRIBUTES ObjectAttributes;
    HANDLE Handle = NULL;
    NTSTATUS Status;

    TRACE("(%#lx %p %s)\n", DesiredAccess, ResourceManagerHandle, debugstr_guid(EnlistmentId));

    InitializeAttributes(&ObjectAttributes, NULL);
    Status = NtOpenEnlistment(&Handle, DesiredAccess, ResourceManagerHandle, EnlistmentId, &ObjectAttributes);
    return ReturnHandle(Status, Handle);
}

HANDLE
WINAPI
OpenTransactionManager(
    _In_opt_ LPWSTR LogFileName,
    _In_ ACCESS_MASK DesiredAccess,
    _In_opt_ ULONG OpenOptions)
{
    OBJECT_ATTRIBUTES ObjectAttributes;
    UNICODE_STRING LogFileNameString;
    HANDLE Handle = NULL;
    NTSTATUS Status;

    TRACE("(%s %#lx %lu)\n", debugstr_w(LogFileName), DesiredAccess, OpenOptions);

    InitializeAttributes(&ObjectAttributes, NULL);
    RtlInitUnicodeString(&LogFileNameString, LogFileName);
    Status = NtOpenTransactionManager(&Handle, DesiredAccess, &ObjectAttributes, &LogFileNameString,
                                      NULL, OpenOptions);
    return ReturnHandle(Status, Handle);
}

HANDLE
WINAPI
OpenTransactionManagerById(
    _In_ LPGUID TransactionManagerId,
    _In_ ACCESS_MASK DesiredAccess,
    _In_opt_ ULONG OpenOptions)
{
    OBJECT_ATTRIBUTES ObjectAttributes;
    HANDLE Handle = NULL;
    NTSTATUS Status;

    TRACE("(%s %#lx %lu)\n", debugstr_guid(TransactionManagerId), DesiredAccess, OpenOptions);

    InitializeAttributes(&ObjectAttributes, NULL);
    Status = NtOpenTransactionManager(&Handle, DesiredAccess, &ObjectAttributes, NULL,
                                      TransactionManagerId, OpenOptions);
    return ReturnHandle(Status, Handle);
}

BOOL
WINAPI
RenameTransactionManager(
    _In_ LPWSTR LogFileName,
    _In_ LPGUID ExistingTransactionManagerGuid)
{
    UNICODE_STRING LogFileNameString;

    TRACE("(%s %s)\n", debugstr_w(LogFileName), debugstr_guid(ExistingTransactionManagerGuid));

    RtlInitUnicodeString(&LogFileNameString, LogFileName);
    return SetStatus(NtRenameTransactionManager(&LogFileNameString, ExistingTransactionManagerGuid));
}

BOOL
WINAPI
RecoverTransactionManager(
    _In_ HANDLE TransactionManagerHandle)
{
    TRACE("(%p)\n", TransactionManagerHandle);
    return SetStatus(NtRecoverTransactionManager(TransactionManagerHandle));
}

BOOL
WINAPI
RollforwardTransactionManager(
    _In_ HANDLE TransactionManagerHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock)
{
    TRACE("(%p %p)\n", TransactionManagerHandle, TmVirtualClock);
    return SetStatus(NtRollforwardTransactionManager(TransactionManagerHandle, TmVirtualClock));
}

BOOL
WINAPI
RecoverResourceManager(
    _In_ HANDLE ResourceManagerHandle)
{
    TRACE("(%p)\n", ResourceManagerHandle);
    return SetStatus(NtRecoverResourceManager(ResourceManagerHandle));
}

BOOL
WINAPI
RecoverEnlistment(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PVOID EnlistmentKey)
{
    TRACE("(%p %p)\n", EnlistmentHandle, EnlistmentKey);
    return SetStatus(NtRecoverEnlistment(EnlistmentHandle, EnlistmentKey));
}

static NTSTATUS QueryTransactionManager(HANDLE Handle, PTRANSACTIONMANAGER_BASIC_INFORMATION Basic)
{
    ULONG ReturnLength;

    return NtQueryInformationTransactionManager(Handle, TransactionManagerBasicInformation,
                                                Basic, sizeof(*Basic), &ReturnLength);
}

BOOL
WINAPI
GetCurrentClockTransactionManager(
    _In_ HANDLE TransactionManagerHandle,
    _Out_ PLARGE_INTEGER TmVirtualClock)
{
    TRANSACTIONMANAGER_BASIC_INFORMATION Basic;

    TRACE("(%p %p)\n", TransactionManagerHandle, TmVirtualClock);

    if (!SetStatus(QueryTransactionManager(TransactionManagerHandle, &Basic)))
        return FALSE;
    *TmVirtualClock = Basic.VirtualClock;
    return TRUE;
}

BOOL
WINAPI
GetTransactionManagerId(
    _In_ HANDLE TransactionManagerHandle,
    _Out_ LPGUID TransactionManagerId)
{
    TRANSACTIONMANAGER_BASIC_INFORMATION Basic;

    TRACE("(%p %p)\n", TransactionManagerHandle, TransactionManagerId);

    if (!SetStatus(QueryTransactionManager(TransactionManagerHandle, &Basic)))
        return FALSE;
    *TransactionManagerId = Basic.TmIdentity;
    return TRUE;
}

BOOL
WINAPI
GetTransactionId(
    _In_ HANDLE TransactionHandle,
    _Out_ LPGUID TransactionId)
{
    TRANSACTION_BASIC_INFORMATION Basic;

    TRACE("(%p %p)\n", TransactionHandle, TransactionId);

    if (!SetStatus(NtQueryInformationTransaction(TransactionHandle, TransactionBasicInformation,
                                                 &Basic, sizeof(Basic), NULL)))
        return FALSE;
    *TransactionId = Basic.TransactionId;
    return TRUE;
}

BOOL
WINAPI
GetEnlistmentId(
    _In_ HANDLE EnlistmentHandle,
    _Out_ LPGUID EnlistmentId)
{
    ENLISTMENT_BASIC_INFORMATION Basic;
    ULONG ReturnLength;

    TRACE("(%p %p)\n", EnlistmentHandle, EnlistmentId);

    if (!SetStatus(NtQueryInformationEnlistment(EnlistmentHandle, EnlistmentBasicInformation,
                                                &Basic, sizeof(Basic), &ReturnLength)))
        return FALSE;
    *EnlistmentId = Basic.EnlistmentId;
    return TRUE;
}

BOOL
WINAPI
GetEnlistmentRecoveryInformation(
    _In_ HANDLE EnlistmentHandle,
    _In_ ULONG BufferSize,
    _Out_writes_bytes_to_(BufferSize, *BufferUsed) PVOID Buffer,
    _Out_ PULONG BufferUsed)
{
    ULONG ReturnLength = 0;

    TRACE("(%p %lu %p %p)\n", EnlistmentHandle, BufferSize, Buffer, BufferUsed);

    if (!SetStatus(NtQueryInformationEnlistment(EnlistmentHandle, EnlistmentRecoveryInformation,
                                                Buffer, BufferSize, &ReturnLength)))
        return FALSE;
    if (BufferUsed)
        *BufferUsed = ReturnLength;
    return TRUE;
}

BOOL
WINAPI
SetEnlistmentRecoveryInformation(
    _In_ HANDLE EnlistmentHandle,
    _In_ ULONG BufferSize,
    _In_reads_bytes_(BufferSize) PVOID Buffer)
{
    TRACE("(%p %lu %p)\n", EnlistmentHandle, BufferSize, Buffer);
    return SetStatus(NtSetInformationEnlistment(EnlistmentHandle, EnlistmentRecoveryInformation,
                                                Buffer, BufferSize));
}

BOOL
WINAPI
GetNotificationResourceManager(
    _In_ HANDLE ResourceManagerHandle,
    _Out_ PTRANSACTION_NOTIFICATION TransactionNotification,
    _In_ ULONG NotificationLength,
    _In_opt_ DWORD Milliseconds,
    _Out_opt_ PULONG ReturnLength)
{
    LARGE_INTEGER Timeout;
    NTSTATUS Status;

    TRACE("(%p %p %lu %lu %p)\n", ResourceManagerHandle, TransactionNotification,
          NotificationLength, Milliseconds, ReturnLength);

    Status = NtGetNotificationResourceManager(ResourceManagerHandle, TransactionNotification,
                                              NotificationLength,
                                              MillisecondsToTimeout(&Timeout, Milliseconds),
                                              ReturnLength, 0, 0);
    if (Status == STATUS_TIMEOUT)
    {
        SetLastError(ERROR_TIMEOUT);
        return FALSE;
    }
    if (NT_SUCCESS(Status) && Status != STATUS_SUCCESS)
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }
    return SetStatus(Status);
}

BOOL
WINAPI
GetNotificationResourceManagerAsync(
    _In_ HANDLE ResourceManagerHandle,
    _Out_ PTRANSACTION_NOTIFICATION TransactionNotification,
    _In_ ULONG TransactionNotificationLength,
    _Out_ PULONG ReturnLength,
    _In_ LPOVERLAPPED Overlapped)
{
    NTSTATUS Status;

    TRACE("(%p %p %lu %p %p)\n", ResourceManagerHandle, TransactionNotification,
          TransactionNotificationLength, ReturnLength, Overlapped);

    Status = NtGetNotificationResourceManager(ResourceManagerHandle, TransactionNotification,
                                              TransactionNotificationLength, NULL,
                                              ReturnLength, 1, (ULONG_PTR)Overlapped);
    if (!SetStatus(Status))
        return FALSE;
    if (Status == STATUS_PENDING)
        SetLastError(ERROR_IO_PENDING);
    return TRUE;
}

BOOL
WINAPI
SetResourceManagerCompletionPort(
    _In_ HANDLE ResourceManagerHandle,
    _In_ HANDLE IoCompletionPortHandle,
    _In_ ULONG_PTR CompletionKey)
{
    RESOURCEMANAGER_COMPLETION_INFORMATION Completion;

    TRACE("(%p %p %#Ix)\n", ResourceManagerHandle, IoCompletionPortHandle, CompletionKey);

    Completion.IoCompletionPortHandle = IoCompletionPortHandle;
    Completion.CompletionKey = CompletionKey;
    return SetStatus(NtSetInformationResourceManager(ResourceManagerHandle,
                                                     ResourceManagerCompletionInformation,
                                                     &Completion, sizeof(Completion)));
}

typedef struct _TRANSACTION_PROPERTIES_BUFFER
{
    TRANSACTION_PROPERTIES_INFORMATION Information;
    WCHAR Description[MAX_TRANSACTION_DESCRIPTION_LENGTH];
} TRANSACTION_PROPERTIES_BUFFER;

BOOL
WINAPI
GetTransactionInformation(
    _In_ HANDLE TransactionHandle,
    _Out_opt_ PDWORD Outcome,
    _Out_opt_ PDWORD IsolationLevel,
    _Out_opt_ PDWORD IsolationFlags,
    _Out_opt_ PDWORD Timeout,
    _In_ DWORD BufferLength,
    _Out_writes_bytes_opt_(BufferLength) LPWSTR Description)
{
    TRANSACTION_PROPERTIES_BUFFER Buffer;
    PTRANSACTION_PROPERTIES_INFORMATION Properties = &Buffer.Information;

    TRACE("(%p %p %p %p %p %lu %p)\n", TransactionHandle, Outcome, IsolationLevel,
          IsolationFlags, Timeout, BufferLength, Description);

    if (!SetStatus(NtQueryInformationTransaction(TransactionHandle, TransactionPropertiesInformation,
                                                 &Buffer, sizeof(Buffer), NULL)))
        return FALSE;

    if (Description)
    {
        if (BufferLength < Properties->DescriptionLength)
        {
            SetLastError(ERROR_MORE_DATA);
            return FALSE;
        }
        memcpy(Description, Properties->Description, Properties->DescriptionLength);
        if (BufferLength - Properties->DescriptionLength >= sizeof(WCHAR))
            Description[Properties->DescriptionLength / sizeof(WCHAR)] = UNICODE_NULL;
    }
    if (Outcome)
        *Outcome = Properties->Outcome;
    if (IsolationLevel)
        *IsolationLevel = Properties->IsolationLevel;
    if (IsolationFlags)
        *IsolationFlags = Properties->IsolationFlags;
    if (Timeout)
        *Timeout = (DWORD)(Properties->Timeout.QuadPart / -10000);
    return TRUE;
}

BOOL
WINAPI
SetTransactionInformation(
    _In_ HANDLE TransactionHandle,
    _In_opt_ DWORD IsolationLevel,
    _In_opt_ DWORD IsolationFlags,
    _In_opt_ DWORD Timeout,
    _In_opt_ LPWSTR Description)
{
    TRANSACTION_PROPERTIES_BUFFER Buffer;
    PTRANSACTION_PROPERTIES_INFORMATION Properties = &Buffer.Information;
    SIZE_T Length = Description ? wcslen(Description) : 0;

    TRACE("(%p %lu %lu %lu %s)\n", TransactionHandle, IsolationLevel, IsolationFlags,
          Timeout, debugstr_w(Description));

    if (Length > MAX_TRANSACTION_DESCRIPTION_LENGTH)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    ZeroMemory(&Buffer, sizeof(Buffer));
    Properties->IsolationLevel = IsolationLevel;
    Properties->IsolationFlags = IsolationFlags;
    if (Timeout != INFINITE)
        Properties->Timeout.QuadPart = (LONGLONG)Timeout * -10000;
    Properties->DescriptionLength = (ULONG)(Length * sizeof(WCHAR));
    if (Length)
        memcpy(Properties->Description, Description, Properties->DescriptionLength);
    return SetStatus(NtSetInformationTransaction(TransactionHandle, TransactionPropertiesInformation,
                                                 &Buffer, sizeof(Buffer)));
}
