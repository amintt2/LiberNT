/*
 * PROJECT:     LiberNT Kernel
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Kernel Transaction Manager: resource manager objects and notifications
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <ntoskrnl.h>
#include <internal/tm.h>
#define NDEBUG
#include <debug.h>

static
VOID
TmpRecordEnlistmentHistory(
    _Inout_ PKENLISTMENT Enlistment,
    _In_ ULONG Notification)
{
    ULONG Index = Enlistment->NextHistory % RTL_NUMBER_OF(Enlistment->History);

    Enlistment->History[Index].Notification = Notification;
    Enlistment->History[Index].NewState = Enlistment->State;
    Enlistment->NextHistory++;
}

typedef struct _TMP_ASYNC_REQUEST
{
    LIST_ENTRY ListEntry;
    PVOID Buffer;
    PVOID Context;
    BOOLEAN Wow64;
} TMP_ASYNC_REQUEST, *PTMP_ASYNC_REQUEST;

typedef struct _TMP_NOTIFICATION32
{
    ULONG TransactionKey;
    ULONG TransactionNotification;
    LARGE_INTEGER TmVirtualClock;
    ULONG ArgumentLength;
} TMP_NOTIFICATION32;

C_ASSERT(sizeof(TMP_NOTIFICATION32) == 24);

static
ULONG
TmpNotificationSize(
    _In_ BOOLEAN Wow64)
{
    return Wow64 ? sizeof(TMP_NOTIFICATION32) : sizeof(TRANSACTION_NOTIFICATION);
}

static
BOOLEAN
TmpCompleteRequest(
    _In_ PKRESOURCEMANAGER ResourceManager,
    _In_ PTMP_ASYNC_REQUEST Request,
    _In_opt_ PVOID Key,
    _In_ ULONG Notification,
    _In_ LARGE_INTEGER Clock)
{
    PKRESOURCEMANAGER_COMPLETION_BINDING Binding = &ResourceManager->CompletionBinding;
    TRANSACTION_NOTIFICATION Native;
    TMP_NOTIFICATION32 Short;
    KAPC_STATE ApcState;
    NTSTATUS Status = STATUS_SUCCESS;
    NTSTATUS PortStatus;

    ASSERT(KeGetCurrentIrql() <= APC_LEVEL);
    ASSERT(Binding->Port != NULL);
    ASSERT(Binding->BindingProcess != NULL);

    RtlZeroMemory(&Native, sizeof(Native));
    Native.TransactionKey = Key;
    Native.TransactionNotification = Notification;
    Native.TmVirtualClock = Clock;

    RtlZeroMemory(&Short, sizeof(Short));
    Short.TransactionKey = PtrToUlong(Key);
    Short.TransactionNotification = Notification;
    Short.TmVirtualClock = Clock;

    if (!ExAcquireRundownProtection(&Binding->BindingProcess->RundownProtect))
    {
        return FALSE;
    }

    KeStackAttachProcess(&Binding->BindingProcess->Pcb, &ApcState);
    _SEH2_TRY
    {
        RtlCopyMemory(Request->Buffer,
                      Request->Wow64 ? (PVOID)&Short : (PVOID)&Native,
                      TmpNotificationSize(Request->Wow64));
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;
    KeUnstackDetachProcess(&ApcState);
    ExReleaseRundownProtection(&Binding->BindingProcess->RundownProtect);

    PortStatus = IoSetIoCompletion(Binding->Port,
                                   (PVOID)Binding->Key,
                                   Request->Context,
                                   Status,
                                   NT_SUCCESS(Status) ? TmpNotificationSize(Request->Wow64) : 0,
                                   FALSE);
    return NT_SUCCESS(Status) && NT_SUCCESS(PortStatus);
}

static
BOOLEAN
TmpCompletePendingRequest(
    _Inout_ PKRESOURCEMANAGER ResourceManager,
    _In_opt_ PVOID Key,
    _In_ ULONG Notification,
    _In_ LARGE_INTEGER Clock)
{
    PLIST_ENTRY Head = &ResourceManager->CompletionBinding.NotificationListHead;
    PTMP_ASYNC_REQUEST Request;
    BOOLEAN Completed = FALSE;

    while (!Completed && !IsListEmpty(Head))
    {
        Request = CONTAINING_RECORD(RemoveHeadList(Head), TMP_ASYNC_REQUEST, ListEntry);
        Completed = TmpCompleteRequest(ResourceManager, Request, Key, Notification, Clock);
        ExFreePoolWithTag(Request, TAG_TM);
    }
    return Completed;
}

static
VOID
TmpReleaseCompletionBinding(
    _Inout_ PKRESOURCEMANAGER ResourceManager)
{
    PKRESOURCEMANAGER_COMPLETION_BINDING Binding = &ResourceManager->CompletionBinding;
    PEPROCESS Process;
    PVOID Port;

    TmpAcquireMutex(&ResourceManager->NotificationMutex);
    while (!IsListEmpty(&Binding->NotificationListHead))
    {
        ExFreePoolWithTag(CONTAINING_RECORD(RemoveHeadList(&Binding->NotificationListHead),
                                            TMP_ASYNC_REQUEST,
                                            ListEntry),
                          TAG_TM);
    }
    Port = Binding->Port;
    Process = Binding->BindingProcess;
    Binding->Port = NULL;
    Binding->Key = 0;
    Binding->BindingProcess = NULL;
    TmpReleaseMutex(&ResourceManager->NotificationMutex);

    if (Port != NULL)
    {
        ASSERT(Process != NULL);
        ObDereferenceObject(Port);
        ObDereferenceObject(Process);
    }
}

static
BOOLEAN
TmpQueueNotification(
    _Inout_ PKRESOURCEMANAGER ResourceManager,
    _In_opt_ PVOID Key,
    _In_ ULONG Notification,
    _In_ LARGE_INTEGER Clock)
{
    PKTMNOTIFICATION_PACKET Packet;

    if (TmpCompletePendingRequest(ResourceManager, Key, Notification, Clock))
    {
        return TRUE;
    }

    Packet = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Packet), TAG_TM);
    if (Packet == NULL)
    {
        return FALSE;
    }

    Packet->Key = Key;
    Packet->Notification = Notification;
    Packet->VirtualClock = Clock;
    KeInsertQueue(&ResourceManager->NotificationQueue, &Packet->ListEntry);
    KeSetEvent(&ResourceManager->NotificationAvailable, IO_NO_INCREMENT, FALSE);
    return TRUE;
}

BOOLEAN
TmpDeliverNotification(
    _In_ PKENLISTMENT Enlistment,
    _In_ ULONG Notification)
{
    PKRESOURCEMANAGER ResourceManager = Enlistment->ResourceManager;
    PTM_RM_NOTIFICATION Routine = NULL;
    BOOLEAN Pending = FALSE;
    LARGE_INTEGER Clock;
    NTSTATUS Status;
    PVOID Key = NULL;

    Clock = TmpNextVirtualClock(ResourceManager->Tm);

    TmpAcquireMutex(&ResourceManager->NotificationMutex);
    TmpRecordEnlistmentHistory(Enlistment, Notification);
    if (ResourceManager->State != KResourceManagerOnline)
    {
        Status = STATUS_TRANSACTIONMANAGER_NOT_ONLINE;
    }
    else if (ResourceManager->NotificationRoutine != NULL)
    {
        Routine = ResourceManager->NotificationRoutine;
        Key = ResourceManager->Key;
        Status = STATUS_SUCCESS;
    }
    else if (TmpQueueNotification(ResourceManager, Enlistment->Key, Notification, Clock))
    {
        Status = STATUS_SUCCESS;
        Pending = TRUE;
    }
    else
    {
        Status = STATUS_INSUFFICIENT_RESOURCES;
    }
    TmpReleaseMutex(&ResourceManager->NotificationMutex);

    if (Routine != NULL)
    {
        Status = Routine(Enlistment, Key, Enlistment->Key, Notification, &Clock, 0, NULL);
        TmpAdvanceVirtualClock(ResourceManager->Tm, &Clock);
        Pending = (Status == STATUS_PENDING);
    }

    if (!NT_SUCCESS(Status))
    {
        TmpAbandonEnlistment(Enlistment, Notification);
    }
    return Pending;
}

NTSTATUS
NTAPI
TmEnableCallbacks(
    _In_ PKRESOURCEMANAGER ResourceManager,
    _In_ PTM_RM_NOTIFICATION CallbackRoutine,
    _In_opt_ PVOID RMKey)
{
    if (CallbackRoutine == NULL)
    {
        return STATUS_UNSUCCESSFUL;
    }

    TmpAcquireMutex(&ResourceManager->NotificationMutex);
    ResourceManager->Key = RMKey;
    ResourceManager->NotificationRoutine = CallbackRoutine;
    TmpReleaseMutex(&ResourceManager->NotificationMutex);

    return STATUS_SUCCESS;
}

NTSTATUS
NTAPI
TmRecoverResourceManager(
    _In_ PKRESOURCEMANAGER ResourceManager)
{
    NTSTATUS Status = STATUS_SUCCESS;
    LARGE_INTEGER Clock;

    if (ResourceManager->Tm->State != KKtmOnline)
    {
        return STATUS_TRANSACTIONMANAGER_NOT_ONLINE;
    }

    Clock = TmpNextVirtualClock(ResourceManager->Tm);
    TmpAcquireMutex(&ResourceManager->NotificationMutex);
    if (ResourceManager->State == KResourceManagerOnline &&
        ResourceManager->NotificationRoutine == NULL)
    {
        if (TmpQueueNotification(ResourceManager, NULL, TRANSACTION_NOTIFY_LAST_RECOVER, Clock))
        {
            Status = STATUS_PENDING;
        }
        else
        {
            Status = STATUS_INSUFFICIENT_RESOURCES;
        }
    }
    TmpReleaseMutex(&ResourceManager->NotificationMutex);

    return Status;
}

NTSTATUS
NTAPI
TmPropagationComplete(
    _In_ PKRESOURCEMANAGER ResourceManager,
    _In_ ULONG RequestCookie,
    _In_ ULONG BufferLength,
    _In_ PVOID Buffer)
{
    UNREFERENCED_PARAMETER(ResourceManager);
    UNREFERENCED_PARAMETER(RequestCookie);
    UNREFERENCED_PARAMETER(BufferLength);
    UNREFERENCED_PARAMETER(Buffer);

    return STATUS_NOT_SUPPORTED;
}

NTSTATUS
NTAPI
TmPropagationFailed(
    _In_ PKRESOURCEMANAGER ResourceManager,
    _In_ ULONG RequestCookie,
    _In_ NTSTATUS Status)
{
    UNREFERENCED_PARAMETER(ResourceManager);
    UNREFERENCED_PARAMETER(RequestCookie);
    UNREFERENCED_PARAMETER(Status);

    return STATUS_NOT_SUPPORTED;
}

VOID
NTAPI
TmpCloseResourceManager(
    _In_opt_ PEPROCESS Process,
    _In_ PVOID Object,
    _In_ ULONG_PTR ProcessHandleCount,
    _In_ ULONG_PTR SystemHandleCount)
{
    PKRESOURCEMANAGER ResourceManager = Object;
    PKENLISTMENT Enlistment;
    PLIST_ENTRY Entry;

    UNREFERENCED_PARAMETER(Process);
    UNREFERENCED_PARAMETER(ProcessHandleCount);

    if (SystemHandleCount != 1 || ResourceManager->cookie != KRESOURCEMANAGER_COOKIE)
    {
        return;
    }

    TmpAcquireMutex(&ResourceManager->NotificationMutex);
    ResourceManager->State = KResourceManagerOffline;
    ResourceManager->NotificationRoutine = NULL;
    ResourceManager->Key = NULL;
    TmpReleaseMutex(&ResourceManager->NotificationMutex);
    TmpReleaseCompletionBinding(ResourceManager);

    for (;;)
    {
        Enlistment = NULL;

        TmpAcquireMutex(&ResourceManager->Mutex);
        for (Entry = ResourceManager->EnlistmentHead.Flink;
             Entry != &ResourceManager->EnlistmentHead;
             Entry = Entry->Flink)
        {
            Enlistment = CONTAINING_RECORD(Entry, KENLISTMENT, NextSameRm);
            if (!(Enlistment->Flags & KENLISTMENT_FLAG_OFFLINE))
            {
                InterlockedOr((PLONG)&Enlistment->Flags, KENLISTMENT_FLAG_OFFLINE);
                if (ObReferenceObjectSafe(Enlistment))
                {
                    break;
                }
            }
            Enlistment = NULL;
        }
        TmpReleaseMutex(&ResourceManager->Mutex);

        if (Enlistment == NULL)
        {
            break;
        }

        TmpAbandonEnlistment(Enlistment, 0);
        ObDereferenceObject(Enlistment);
    }
}

VOID
NTAPI
TmpDeleteResourceManager(
    _In_ PVOID Object)
{
    PKRESOURCEMANAGER ResourceManager = Object;
    PLIST_ENTRY First, Entry, Next;

    if (ResourceManager->cookie != KRESOURCEMANAGER_COOKIE)
    {
        return;
    }

    TmpRemoveNamespace(&ResourceManager->Tm->ResourceManagers, ResourceManager);

    First = KeRundownQueue(&ResourceManager->NotificationQueue);
    if (First != NULL)
    {
        Entry = First;
        do
        {
            Next = Entry->Flink;
            ExFreePoolWithTag(CONTAINING_RECORD(Entry, KTMNOTIFICATION_PACKET, ListEntry), TAG_TM);
            Entry = Next;
        } while (Entry != First);
    }

    TmpReleaseCompletionBinding(ResourceManager);
    if (ResourceManager->Description.Buffer != NULL)
    {
        ExFreePoolWithTag(ResourceManager->Description.Buffer, TAG_TM);
    }
    ObDereferenceObject(ResourceManager->Tm);
    ResourceManager->cookie = 0;
}

NTSTATUS
NTAPI
NtCreateResourceManager(
    _Out_ PHANDLE ResourceManagerHandle,
    _In_ ACCESS_MASK DesiredAccess,
    _In_ HANDLE TmHandle,
    _In_ LPGUID RmGuid,
    _In_opt_ POBJECT_ATTRIBUTES ObjectAttributes,
    _In_opt_ ULONG CreateOptions,
    _In_opt_ PUNICODE_STRING Description)
{
    KPROCESSOR_MODE PreviousMode = ExGetPreviousMode();
    PKRESOURCEMANAGER ResourceManager;
    UNICODE_STRING SafeDescription;
    BOOLEAN Present;
    HANDLE Handle;
    NTSTATUS Status;
    GUID Guid;
    PKTM Tm;
    PAGED_CODE();

    if (CreateOptions & ~RESOURCE_MANAGER_MAXIMUM_OPTION)
    {
        return STATUS_INVALID_PARAMETER;
    }

    Status = TmpCaptureGuid(PreviousMode, RmGuid, &Guid, &Present);
    if (!NT_SUCCESS(Status))
    {
        return Status;
    }
    if (!Present)
    {
        return STATUS_INVALID_PARAMETER;
    }

    Status = TmpCaptureDescription(PreviousMode,
                                   Description,
                                   MAX_RESOURCEMANAGER_DESCRIPTION_LENGTH,
                                   &SafeDescription);
    if (!NT_SUCCESS(Status))
    {
        return Status;
    }

    Status = ObReferenceObjectByHandle(TmHandle,
                                       TRANSACTIONMANAGER_CREATE_RM,
                                       TmTransactionManagerObjectType,
                                       PreviousMode,
                                       (PVOID *)&Tm,
                                       NULL);
    if (!NT_SUCCESS(Status))
    {
        goto FreeDescription;
    }

    if (!(CreateOptions & RESOURCE_MANAGER_VOLATILE))
    {
        Status = STATUS_TM_VOLATILE;
        goto DereferenceTm;
    }
    if (Tm->State != KKtmOnline)
    {
        Status = STATUS_TRANSACTIONMANAGER_NOT_ONLINE;
        goto DereferenceTm;
    }

    Status = ObCreateObject(PreviousMode,
                            TmResourceManagerObjectType,
                            ObjectAttributes,
                            PreviousMode,
                            NULL,
                            sizeof(KRESOURCEMANAGER),
                            0,
                            0,
                            (PVOID *)&ResourceManager);
    if (!NT_SUCCESS(Status))
    {
        goto DereferenceTm;
    }

    RtlZeroMemory(ResourceManager, sizeof(*ResourceManager));
    KeInitializeEvent(&ResourceManager->NotificationAvailable, NotificationEvent, FALSE);
    ResourceManager->State = KResourceManagerOnline;
    ResourceManager->Flags = CreateOptions;
    KeInitializeMutex(&ResourceManager->Mutex, 0);
    ResourceManager->RmId = Guid;
    KeInitializeQueue(&ResourceManager->NotificationQueue, MAXLONG);
    KeInitializeMutex(&ResourceManager->NotificationMutex, 0);
    InitializeListHead(&ResourceManager->EnlistmentHead);
    InitializeListHead(&ResourceManager->ProtocolListHead);
    InitializeListHead(&ResourceManager->PendingPropReqListHead);
    InitializeListHead(&ResourceManager->CRMListEntry);
    InitializeListHead(&ResourceManager->CompletionBinding.NotificationListHead);
    TmpInitializeNamespace(&ResourceManager->Enlistments,
                           FIELD_OFFSET(KENLISTMENT, NamespaceLink),
                           FIELD_OFFSET(KENLISTMENT, EnlistmentId));
    ResourceManager->Tm = Tm;
    ResourceManager->cookie = KRESOURCEMANAGER_COOKIE;

    Status = TmpInsertNamespace(&Tm->ResourceManagers, ResourceManager);
    if (!NT_SUCCESS(Status))
    {
        ResourceManager->cookie = 0;
        KeRundownQueue(&ResourceManager->NotificationQueue);
        ObDereferenceObject(ResourceManager);
        goto DereferenceTm;
    }

    ResourceManager->Description = SafeDescription;
    RtlInitEmptyUnicodeString(&SafeDescription, NULL, 0);

    Status = ObInsertObject(ResourceManager, NULL, DesiredAccess, 0, NULL, &Handle);
    if (NT_SUCCESS(Status))
    {
        Status = TmpWriteHandle(PreviousMode, ResourceManagerHandle, Handle);
        if (!NT_SUCCESS(Status))
        {
            ObCloseHandle(Handle, PreviousMode);
        }
    }
    return Status;

DereferenceTm:
    ObDereferenceObject(Tm);
FreeDescription:
    if (SafeDescription.Buffer != NULL)
    {
        ExFreePoolWithTag(SafeDescription.Buffer, TAG_TM);
    }
    return Status;
}

NTSTATUS
NTAPI
NtOpenResourceManager(
    _Out_ PHANDLE ResourceManagerHandle,
    _In_ ACCESS_MASK DesiredAccess,
    _In_ HANDLE TmHandle,
    _In_opt_ LPGUID ResourceManagerGuid,
    _In_opt_ POBJECT_ATTRIBUTES ObjectAttributes)
{
    KPROCESSOR_MODE PreviousMode = ExGetPreviousMode();
    PKRESOURCEMANAGER ResourceManager;
    BOOLEAN Present;
    HANDLE Handle;
    NTSTATUS Status;
    GUID Guid;
    PKTM Tm;
    PAGED_CODE();

    UNREFERENCED_PARAMETER(ObjectAttributes);

    Status = TmpCaptureGuid(PreviousMode, ResourceManagerGuid, &Guid, &Present);
    if (!NT_SUCCESS(Status))
    {
        return Status;
    }
    if (DesiredAccess == 0 || !Present)
    {
        return STATUS_INVALID_PARAMETER;
    }

    Status = ObReferenceObjectByHandle(TmHandle,
                                       TRANSACTIONMANAGER_QUERY_INFORMATION,
                                       TmTransactionManagerObjectType,
                                       PreviousMode,
                                       (PVOID *)&Tm,
                                       NULL);
    if (!NT_SUCCESS(Status))
    {
        return Status;
    }

    if (Tm->State != KKtmOnline)
    {
        ObDereferenceObject(Tm);
        return STATUS_TRANSACTIONMANAGER_NOT_ONLINE;
    }

    ResourceManager = TmpLookupNamespace(&Tm->ResourceManagers, &Guid);
    ObDereferenceObject(Tm);
    if (ResourceManager == NULL)
    {
        return STATUS_RESOURCEMANAGER_NOT_FOUND;
    }

    Status = ObOpenObjectByPointer(ResourceManager,
                                   (PreviousMode == KernelMode) ? OBJ_KERNEL_HANDLE : 0,
                                   NULL,
                                   DesiredAccess,
                                   TmResourceManagerObjectType,
                                   PreviousMode,
                                   &Handle);
    ObDereferenceObject(ResourceManager);
    if (!NT_SUCCESS(Status))
    {
        return Status;
    }

    Status = TmpWriteHandle(PreviousMode, ResourceManagerHandle, Handle);
    if (!NT_SUCCESS(Status))
    {
        ObCloseHandle(Handle, PreviousMode);
    }
    return Status;
}

NTSTATUS
NTAPI
NtRecoverResourceManager(
    _In_ HANDLE ResourceManagerHandle)
{
    PKRESOURCEMANAGER ResourceManager;
    NTSTATUS Status;
    PAGED_CODE();

    Status = ObReferenceObjectByHandle(ResourceManagerHandle,
                                       RESOURCEMANAGER_RECOVER,
                                       TmResourceManagerObjectType,
                                       ExGetPreviousMode(),
                                       (PVOID *)&ResourceManager,
                                       NULL);
    if (!NT_SUCCESS(Status))
    {
        return Status;
    }

    Status = TmRecoverResourceManager(ResourceManager);
    ObDereferenceObject(ResourceManager);
    return Status;
}

static
NTSTATUS
TmpGetNotificationAsync(
    _In_ PKRESOURCEMANAGER ResourceManager,
    _In_ PVOID Buffer,
    _In_ BOOLEAN Wow64,
    _In_ PVOID Context)
{
    PKRESOURCEMANAGER_COMPLETION_BINDING Binding = &ResourceManager->CompletionBinding;
    PKTMNOTIFICATION_PACKET Packet;
    PTMP_ASYNC_REQUEST Request;
    LARGE_INTEGER NoWait;
    PLIST_ENTRY Entry;
    NTSTATUS Status = STATUS_PENDING;

    Request = ExAllocatePoolWithQuotaTag(PagedPool | POOL_QUOTA_FAIL_INSTEAD_OF_RAISE,
                                         sizeof(*Request),
                                         TAG_TM);
    if (Request == NULL)
    {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    Request->Buffer = Buffer;
    Request->Context = Context;
    Request->Wow64 = Wow64;

    TmpAcquireMutex(&ResourceManager->NotificationMutex);
    if (ResourceManager->State != KResourceManagerOnline)
    {
        Status = STATUS_TRANSACTIONMANAGER_NOT_ONLINE;
    }
    else if (Binding->Port == NULL || Binding->BindingProcess != PsGetCurrentProcess())
    {
        Status = STATUS_INVALID_PARAMETER;
    }
    else
    {
        InsertTailList(&Binding->NotificationListHead, &Request->ListEntry);
        Request = NULL;

        NoWait.QuadPart = 0;
        while (!IsListEmpty(&Binding->NotificationListHead))
        {
            Entry = KeRemoveQueue(&ResourceManager->NotificationQueue, KernelMode, &NoWait);
            if ((ULONG_PTR)Entry == (ULONG_PTR)STATUS_TIMEOUT ||
                (ULONG_PTR)Entry == (ULONG_PTR)STATUS_ABANDONED)
            {
                break;
            }

            Packet = CONTAINING_RECORD(Entry, KTMNOTIFICATION_PACKET, ListEntry);
            if (!TmpCompletePendingRequest(ResourceManager,
                                           Packet->Key,
                                           Packet->Notification,
                                           Packet->VirtualClock))
            {
                KeInsertHeadQueue(&ResourceManager->NotificationQueue, &Packet->ListEntry);
                break;
            }
            ExFreePoolWithTag(Packet, TAG_TM);
        }
        if (KeReadStateQueue(&ResourceManager->NotificationQueue) == 0)
        {
            KeClearEvent(&ResourceManager->NotificationAvailable);
        }
    }
    TmpReleaseMutex(&ResourceManager->NotificationMutex);

    if (Request != NULL)
    {
        ExFreePoolWithTag(Request, TAG_TM);
    }
    return Status;
}

NTSTATUS
NTAPI
NtGetNotificationResourceManager(
    _In_ HANDLE ResourceManagerHandle,
    _Out_ PTRANSACTION_NOTIFICATION TransactionNotification,
    _In_ ULONG NotificationLength,
    _In_opt_ PLARGE_INTEGER Timeout,
    _Out_opt_ PULONG ReturnLength,
    _In_ ULONG Asynchronous,
    _In_opt_ ULONG_PTR AsynchronousContext)
{
    KPROCESSOR_MODE PreviousMode = ExGetPreviousMode();
    PKRESOURCEMANAGER ResourceManager;
    TRANSACTION_NOTIFICATION Notification;
    PKTMNOTIFICATION_PACKET Packet;
    LARGE_INTEGER SafeTimeout;
    PLIST_ENTRY Entry;
    ULONG RequiredLength;
    BOOLEAN Wow64;
    NTSTATUS Status = STATUS_SUCCESS;
    PAGED_CODE();

    if ((Asynchronous != 0) != (AsynchronousContext != 0))
    {
        return STATUS_INVALID_PARAMETER;
    }
    Wow64 = (Asynchronous != 0 &&
             PreviousMode != KernelMode &&
             PsGetProcessWow64Process(PsGetCurrentProcess()) != NULL);
    RequiredLength = TmpNotificationSize(Wow64);

    _SEH2_TRY
    {
        if (PreviousMode != KernelMode)
        {
            ProbeForWrite(TransactionNotification, NotificationLength, sizeof(ULONG));
            if (ReturnLength != NULL)
            {
                ProbeForWriteUlong(ReturnLength);
            }
            if (Timeout != NULL)
            {
                ProbeForRead(Timeout, sizeof(LARGE_INTEGER), sizeof(ULONG));
            }
        }
        if (Timeout != NULL)
        {
            SafeTimeout = *Timeout;
            Timeout = &SafeTimeout;
        }
        if (ReturnLength != NULL &&
            (Asynchronous != 0 || NotificationLength < RequiredLength))
        {
            *ReturnLength = RequiredLength;
        }
        if (NotificationLength < RequiredLength)
        {
            Status = STATUS_BUFFER_TOO_SMALL;
        }
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;

    if (!NT_SUCCESS(Status))
    {
        return Status;
    }

    Status = ObReferenceObjectByHandle(ResourceManagerHandle,
                                       RESOURCEMANAGER_GET_NOTIFICATION,
                                       TmResourceManagerObjectType,
                                       PreviousMode,
                                       (PVOID *)&ResourceManager,
                                       NULL);
    if (!NT_SUCCESS(Status))
    {
        return Status;
    }

    if (Asynchronous != 0)
    {
        Status = TmpGetNotificationAsync(ResourceManager,
                                         TransactionNotification,
                                         Wow64,
                                         (PVOID)AsynchronousContext);
        ObDereferenceObject(ResourceManager);
        return Status;
    }

    Entry = KeRemoveQueue(&ResourceManager->NotificationQueue, PreviousMode, Timeout);
    if ((ULONG_PTR)Entry == (ULONG_PTR)STATUS_TIMEOUT ||
        (ULONG_PTR)Entry == (ULONG_PTR)STATUS_USER_APC ||
        (ULONG_PTR)Entry == (ULONG_PTR)STATUS_ABANDONED)
    {
        Status = (NTSTATUS)(ULONG_PTR)Entry;
        ObDereferenceObject(ResourceManager);
        return Status;
    }

    TmpAcquireMutex(&ResourceManager->NotificationMutex);
    if (KeReadStateQueue(&ResourceManager->NotificationQueue) == 0)
    {
        KeClearEvent(&ResourceManager->NotificationAvailable);
    }
    TmpReleaseMutex(&ResourceManager->NotificationMutex);

    Packet = CONTAINING_RECORD(Entry, KTMNOTIFICATION_PACKET, ListEntry);
    RtlZeroMemory(&Notification, sizeof(Notification));
    Notification.TransactionKey = Packet->Key;
    Notification.TransactionNotification = Packet->Notification;
    Notification.TmVirtualClock = Packet->VirtualClock;
    Notification.ArgumentLength = 0;
    ExFreePoolWithTag(Packet, TAG_TM);

    _SEH2_TRY
    {
        *TransactionNotification = Notification;
        if (ReturnLength != NULL)
        {
            *ReturnLength = sizeof(TRANSACTION_NOTIFICATION);
        }
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;

    ObDereferenceObject(ResourceManager);
    return Status;
}

NTSTATUS
NTAPI
NtQueryInformationResourceManager(
    _In_ HANDLE ResourceManagerHandle,
    _In_ RESOURCEMANAGER_INFORMATION_CLASS ResourceManagerInformationClass,
    _Out_writes_bytes_(ResourceManagerInformationLength) PVOID ResourceManagerInformation,
    _In_ ULONG ResourceManagerInformationLength,
    _Out_opt_ PULONG ReturnLength)
{
    KPROCESSOR_MODE PreviousMode = ExGetPreviousMode();
    PRESOURCEMANAGER_BASIC_INFORMATION Basic;
    PKRESOURCEMANAGER ResourceManager;
    NTSTATUS Status;
    ULONG Length;
    PAGED_CODE();

    if (ResourceManagerInformationClass != ResourceManagerBasicInformation)
    {
        return STATUS_INVALID_INFO_CLASS;
    }

    Status = ObReferenceObjectByHandle(ResourceManagerHandle,
                                       RESOURCEMANAGER_QUERY_INFORMATION,
                                       TmResourceManagerObjectType,
                                       PreviousMode,
                                       (PVOID *)&ResourceManager,
                                       NULL);
    if (!NT_SUCCESS(Status))
    {
        return Status;
    }

    Length = FIELD_OFFSET(RESOURCEMANAGER_BASIC_INFORMATION, Description) +
             ResourceManager->Description.Length;
    Basic = ExAllocatePoolWithTag(PagedPool, Length, TAG_TM);
    if (Basic == NULL)
    {
        ObDereferenceObject(ResourceManager);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    Basic->ResourceManagerId = ResourceManager->RmId;
    Basic->DescriptionLength = ResourceManager->Description.Length;
    RtlCopyMemory(Basic->Description,
                  ResourceManager->Description.Buffer,
                  ResourceManager->Description.Length);
    Status = TmpReturnInformation(PreviousMode,
                                  ResourceManagerInformation,
                                  ResourceManagerInformationLength,
                                  ReturnLength,
                                  Basic,
                                  Length,
                                  FIELD_OFFSET(RESOURCEMANAGER_BASIC_INFORMATION, Description));
    ExFreePoolWithTag(Basic, TAG_TM);
    ObDereferenceObject(ResourceManager);
    return Status;
}

NTSTATUS
NTAPI
NtSetInformationResourceManager(
    _In_ HANDLE ResourceManagerHandle,
    _In_ RESOURCEMANAGER_INFORMATION_CLASS ResourceManagerInformationClass,
    _In_reads_bytes_(ResourceManagerInformationLength) PVOID ResourceManagerInformation,
    _In_ ULONG ResourceManagerInformationLength)
{
    KPROCESSOR_MODE PreviousMode = ExGetPreviousMode();
    RESOURCEMANAGER_COMPLETION_INFORMATION Completion;
    PKRESOURCEMANAGER_COMPLETION_BINDING Binding;
    PKRESOURCEMANAGER ResourceManager;
    PVOID Port, OldPort = NULL;
    PEPROCESS OldProcess = NULL;
    NTSTATUS Status = STATUS_SUCCESS;
    PAGED_CODE();

    if (ResourceManagerInformationClass != ResourceManagerCompletionInformation)
    {
        return STATUS_INVALID_INFO_CLASS;
    }
    if (ResourceManagerInformationLength != sizeof(Completion))
    {
        return STATUS_INFO_LENGTH_MISMATCH;
    }

    _SEH2_TRY
    {
        if (PreviousMode != KernelMode)
        {
            ProbeForRead(ResourceManagerInformation, sizeof(Completion), sizeof(ULONG));
        }
        Completion = *(PRESOURCEMANAGER_COMPLETION_INFORMATION)ResourceManagerInformation;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;

    if (!NT_SUCCESS(Status))
    {
        return Status;
    }

    Status = ObReferenceObjectByHandle(ResourceManagerHandle,
                                       RESOURCEMANAGER_SET_INFORMATION,
                                       TmResourceManagerObjectType,
                                       PreviousMode,
                                       (PVOID *)&ResourceManager,
                                       NULL);
    if (!NT_SUCCESS(Status))
    {
        return Status;
    }

    Status = ObReferenceObjectByHandle(Completion.IoCompletionPortHandle,
                                       IO_COMPLETION_MODIFY_STATE,
                                       IoCompletionType,
                                       PreviousMode,
                                       &Port,
                                       NULL);
    if (!NT_SUCCESS(Status))
    {
        ObDereferenceObject(ResourceManager);
        return Status;
    }

    Binding = &ResourceManager->CompletionBinding;
    TmpAcquireMutex(&ResourceManager->NotificationMutex);
    if (ResourceManager->State != KResourceManagerOnline)
    {
        Status = STATUS_TRANSACTIONMANAGER_NOT_ONLINE;
    }
    else if (Binding->Port != NULL && Binding->BindingProcess != PsGetCurrentProcess())
    {
        Status = STATUS_INVALID_PARAMETER;
    }
    else
    {
        OldPort = Binding->Port;
        OldProcess = Binding->BindingProcess;
        Binding->Port = Port;
        Binding->Key = Completion.CompletionKey;
        Binding->BindingProcess = PsGetCurrentProcess();
        ObReferenceObject(Binding->BindingProcess);
        Port = NULL;
    }
    TmpReleaseMutex(&ResourceManager->NotificationMutex);

    if (Port != NULL)
    {
        ObDereferenceObject(Port);
    }
    if (OldPort != NULL)
    {
        ObDereferenceObject(OldPort);
        ObDereferenceObject(OldProcess);
    }
    ObDereferenceObject(ResourceManager);
    return Status;
}

NTSTATUS
NTAPI
NtRegisterProtocolAddressInformation(
    _In_ HANDLE ResourceManager,
    _In_ PCRM_PROTOCOL_ID ProtocolId,
    _In_ ULONG ProtocolInformationSize,
    _In_ PVOID ProtocolInformation,
    _In_opt_ ULONG CreateOptions)
{
    UNREFERENCED_PARAMETER(ResourceManager);
    UNREFERENCED_PARAMETER(ProtocolId);
    UNREFERENCED_PARAMETER(ProtocolInformationSize);
    UNREFERENCED_PARAMETER(ProtocolInformation);
    UNREFERENCED_PARAMETER(CreateOptions);

    return STATUS_NOT_SUPPORTED;
}

NTSTATUS
NTAPI
NtPropagationComplete(
    _In_ HANDLE ResourceManagerHandle,
    _In_ ULONG RequestCookie,
    _In_ ULONG BufferLength,
    _In_ PVOID Buffer)
{
    UNREFERENCED_PARAMETER(ResourceManagerHandle);
    UNREFERENCED_PARAMETER(RequestCookie);
    UNREFERENCED_PARAMETER(BufferLength);
    UNREFERENCED_PARAMETER(Buffer);

    return STATUS_NOT_SUPPORTED;
}

NTSTATUS
NTAPI
NtPropagationFailed(
    _In_ HANDLE ResourceManagerHandle,
    _In_ ULONG RequestCookie,
    _In_ NTSTATUS PropStatus)
{
    UNREFERENCED_PARAMETER(ResourceManagerHandle);
    UNREFERENCED_PARAMETER(RequestCookie);
    UNREFERENCED_PARAMETER(PropStatus);

    return STATUS_NOT_SUPPORTED;
}
