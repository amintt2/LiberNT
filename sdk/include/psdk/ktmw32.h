/*
 * PROJECT:     LiberNT PSDK
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Kernel Transaction Manager user-mode functions
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#ifndef _KTMW32_H_
#define _KTMW32_H_

#include <ktmtypes.h>

#ifdef __cplusplus
extern "C" {
#endif

BOOL
WINAPI
CommitComplete(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock);

BOOL
WINAPI
CommitEnlistment(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock);

BOOL
WINAPI
CommitTransaction(
    _In_ HANDLE TransactionHandle);

BOOL
WINAPI
CommitTransactionAsync(
    _In_ HANDLE TransactionHandle);

HANDLE
WINAPI
CreateEnlistment(
    _In_opt_ LPSECURITY_ATTRIBUTES EnlistmentAttributes,
    _In_ HANDLE ResourceManagerHandle,
    _In_ HANDLE TransactionHandle,
    _In_ NOTIFICATION_MASK NotificationMask,
    _In_opt_ DWORD CreateOptions,
    _In_opt_ PVOID EnlistmentKey);

HANDLE
WINAPI
CreateResourceManager(
    _In_opt_ LPSECURITY_ATTRIBUTES ResourceManagerAttributes,
    _In_ LPGUID ResourceManagerId,
    _In_opt_ DWORD CreateOptions,
    _In_ HANDLE TmHandle,
    _In_opt_ LPWSTR Description);

HANDLE
WINAPI
CreateTransaction(
    _In_opt_ LPSECURITY_ATTRIBUTES SecurityAttributes,
    _In_opt_ LPGUID Uow,
    _In_opt_ DWORD CreateOptions,
    _In_opt_ DWORD IsolationLevel,
    _In_opt_ DWORD IsolationFlags,
    _In_opt_ DWORD Timeout,
    _In_opt_ LPWSTR Description);

HANDLE
WINAPI
CreateTransactionManager(
    _In_opt_ LPSECURITY_ATTRIBUTES TransactionAttributes,
    _In_opt_ LPWSTR LogFileName,
    _In_opt_ ULONG CreateOptions,
    _In_opt_ ULONG CommitStrength);

BOOL
WINAPI
GetCurrentClockTransactionManager(
    _In_ HANDLE TransactionManagerHandle,
    _Out_ PLARGE_INTEGER TmVirtualClock);

BOOL
WINAPI
GetEnlistmentId(
    _In_ HANDLE EnlistmentHandle,
    _Out_ LPGUID EnlistmentId);

BOOL
WINAPI
GetEnlistmentRecoveryInformation(
    _In_ HANDLE EnlistmentHandle,
    _In_ ULONG BufferSize,
    _Out_writes_bytes_to_(BufferSize, *BufferUsed) PVOID Buffer,
    _Out_ PULONG BufferUsed);

BOOL
WINAPI
GetNotificationResourceManager(
    _In_ HANDLE ResourceManagerHandle,
    _Out_ PTRANSACTION_NOTIFICATION TransactionNotification,
    _In_ ULONG NotificationLength,
    _In_opt_ DWORD Milliseconds,
    _Out_opt_ PULONG ReturnLength);

BOOL
WINAPI
GetNotificationResourceManagerAsync(
    _In_ HANDLE ResourceManagerHandle,
    _Out_ PTRANSACTION_NOTIFICATION TransactionNotification,
    _In_ ULONG TransactionNotificationLength,
    _Out_ PULONG ReturnLength,
    _In_ LPOVERLAPPED Overlapped);

BOOL
WINAPI
GetTransactionId(
    _In_ HANDLE TransactionHandle,
    _Out_ LPGUID TransactionId);

BOOL
WINAPI
GetTransactionInformation(
    _In_ HANDLE TransactionHandle,
    _Out_opt_ PDWORD Outcome,
    _Out_opt_ PDWORD IsolationLevel,
    _Out_opt_ PDWORD IsolationFlags,
    _Out_opt_ PDWORD Timeout,
    _In_ DWORD BufferLength,
    _Out_writes_bytes_opt_(BufferLength) LPWSTR Description);

BOOL
WINAPI
GetTransactionManagerId(
    _In_ HANDLE TransactionManagerHandle,
    _Out_ LPGUID TransactionManagerId);

HANDLE
WINAPI
OpenEnlistment(
    _In_ DWORD DesiredAccess,
    _In_ HANDLE ResourceManagerHandle,
    _In_ LPGUID EnlistmentId);

HANDLE
WINAPI
OpenResourceManager(
    _In_ DWORD DesiredAccess,
    _In_ HANDLE TmHandle,
    _In_ LPGUID ResourceManagerId);

HANDLE
WINAPI
OpenTransaction(
    _In_ DWORD DesiredAccess,
    _In_ LPGUID TransactionId);

HANDLE
WINAPI
OpenTransactionManager(
    _In_opt_ LPWSTR LogFileName,
    _In_ ACCESS_MASK DesiredAccess,
    _In_opt_ ULONG OpenOptions);

HANDLE
WINAPI
OpenTransactionManagerById(
    _In_ LPGUID TransactionManagerId,
    _In_ ACCESS_MASK DesiredAccess,
    _In_opt_ ULONG OpenOptions);

BOOL
WINAPI
PrePrepareComplete(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock);

BOOL
WINAPI
PrePrepareEnlistment(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock);

BOOL
WINAPI
PrepareComplete(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock);

BOOL
WINAPI
PrepareEnlistment(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock);

BOOL
WINAPI
ReadOnlyEnlistment(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock);

BOOL
WINAPI
RecoverEnlistment(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PVOID EnlistmentKey);

BOOL
WINAPI
RecoverResourceManager(
    _In_ HANDLE ResourceManagerHandle);

BOOL
WINAPI
RecoverTransactionManager(
    _In_ HANDLE TransactionManagerHandle);

BOOL
WINAPI
RenameTransactionManager(
    _In_ LPWSTR LogFileName,
    _In_ LPGUID ExistingTransactionManagerGuid);

BOOL
WINAPI
RollbackComplete(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock);

BOOL
WINAPI
RollbackEnlistment(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock);

BOOL
WINAPI
RollbackTransaction(
    _In_ HANDLE TransactionHandle);

BOOL
WINAPI
RollbackTransactionAsync(
    _In_ HANDLE TransactionHandle);

BOOL
WINAPI
RollforwardTransactionManager(
    _In_ HANDLE TransactionManagerHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock);

BOOL
WINAPI
SetEnlistmentRecoveryInformation(
    _In_ HANDLE EnlistmentHandle,
    _In_ ULONG BufferSize,
    _In_reads_bytes_(BufferSize) PVOID Buffer);

BOOL
WINAPI
SetResourceManagerCompletionPort(
    _In_ HANDLE ResourceManagerHandle,
    _In_ HANDLE IoCompletionPortHandle,
    _In_ ULONG_PTR CompletionKey);

BOOL
WINAPI
SetTransactionInformation(
    _In_ HANDLE TransactionHandle,
    _In_opt_ DWORD IsolationLevel,
    _In_opt_ DWORD IsolationFlags,
    _In_opt_ DWORD Timeout,
    _In_opt_ LPWSTR Description);

BOOL
WINAPI
SinglePhaseReject(
    _In_ HANDLE EnlistmentHandle,
    _In_opt_ PLARGE_INTEGER TmVirtualClock);

#ifdef __cplusplus
}
#endif

#endif /* _KTMW32_H_ */
