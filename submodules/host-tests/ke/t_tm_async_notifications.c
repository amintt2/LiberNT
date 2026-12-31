/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Asynchronous notifications of a resource manager reach their buffer once, and are never lost
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ntos/tm/rm.c"
#include <hostrt.h>

#define PORT_KEY ((PVOID)0x77)

static ULONG64 ProcessBuffer[(sizeof(EPROCESS) + 7) / 8], RmBuffer[(sizeof(KRESOURCEMANAGER) + 7) / 8];
static ULONG Attached, Packets, MutexDepth;
static PVOID LastContext;
static NTSTATUS LastStatus, PortResult;
static ULONG_PTR LastInformation;
static int PortObject;

POBJECT_TYPE TmTransactionManagerObjectType, TmResourceManagerObjectType, IoCompletionType;

VOID TmpAcquireMutex(PKMUTANT Mutex) { HOST_CHECK(MutexDepth == 0); MutexDepth++; }
VOID TmpReleaseMutex(PKMUTANT Mutex) { HOST_CHECK(MutexDepth == 1); MutexDepth--; }
PVOID NTAPI PsGetProcessWow64Process(PEPROCESS Process) { return NULL; }
BOOLEAN FASTCALL ExfAcquireRundownProtection(PEX_RUNDOWN_REF RunRef) { return FALSE; }

VOID NTAPI KeStackAttachProcess(PRKPROCESS Process, PRKAPC_STATE ApcState)
{
    HOST_CHECK(Process == &((PEPROCESS)ProcessBuffer)->Pcb);
    HOST_CHECK(((PEPROCESS)ProcessBuffer)->RundownProtect.Count != 0);
    Attached++;
}

VOID NTAPI KeUnstackDetachProcess(PRKAPC_STATE ApcState)
{
    HOST_CHECK(Attached == 1);
    Attached--;
}

NTSTATUS NTAPI IoSetIoCompletion(PVOID Port, PVOID Key, PVOID Context, NTSTATUS Status, ULONG_PTR Information, BOOLEAN Quota)
{
    HOST_CHECK(Port == &PortObject);
    HOST_CHECK(Key == PORT_KEY);
    HOST_CHECK(Attached == 0);
    if (!NT_SUCCESS(PortResult))
        return PortResult;
    Packets++;
    LastContext = Context;
    LastStatus = Status;
    LastInformation = Information;
    return STATUS_SUCCESS;
}

VOID NTAPI KeInitializeQueue(PKQUEUE Queue, ULONG Count) { InitializeListHead(&Queue->EntryListHead); Queue->Header.SignalState = 0; }
LONG NTAPI KeReadStateQueue(PKQUEUE Queue) { return Queue->Header.SignalState; }
LONG NTAPI KeInsertQueue(PKQUEUE Queue, PLIST_ENTRY Entry) { InsertTailList(&Queue->EntryListHead, Entry); return Queue->Header.SignalState++; }
LONG NTAPI KeInsertHeadQueue(PKQUEUE Queue, PLIST_ENTRY Entry) { InsertHeadList(&Queue->EntryListHead, Entry); return Queue->Header.SignalState++; }

PLIST_ENTRY NTAPI KeRemoveQueue(PKQUEUE Queue, KPROCESSOR_MODE WaitMode, PLARGE_INTEGER Timeout)
{
    HOST_CHECK_MSG(MutexDepth == 0 || (Timeout != NULL && Timeout->QuadPart == 0), "waits with the mutex held");
    if (Queue->Header.SignalState == 0)
        return (PLIST_ENTRY)(ULONG_PTR)STATUS_TIMEOUT;
    Queue->Header.SignalState--;
    return RemoveHeadList(&Queue->EntryListHead);
}

static PKRESOURCEMANAGER Reset(void)
{
    PKRESOURCEMANAGER Rm = (PKRESOURCEMANAGER)RmBuffer;

    memset(RmBuffer, 0, sizeof(RmBuffer));
    memset(ProcessBuffer, 0, sizeof(ProcessBuffer));
    KeInitializeQueue(&Rm->NotificationQueue, MAXLONG);
    KeInitializeEvent(&Rm->NotificationAvailable, NotificationEvent, FALSE);
    InitializeListHead(&Rm->CompletionBinding.NotificationListHead);
    Rm->State = KResourceManagerOnline;
    Rm->CompletionBinding.Port = &PortObject;
    Rm->CompletionBinding.Key = (ULONG_PTR)PORT_KEY;
    Rm->CompletionBinding.BindingProcess = PsGetCurrentProcess();
    Packets = 0;
    PortResult = STATUS_SUCCESS;
    LastContext = NULL;
    return Rm;
}

static void SetProcess(PVOID Process)
{
    KeGetCurrentThread()->ApcState.Process = Process;
}

static BOOLEAN Notify(PKRESOURCEMANAGER Rm, ULONG_PTR Key, ULONG Notification)
{
    LARGE_INTEGER Clock = {.QuadPart = 9};
    BOOLEAN Result;

    TmpAcquireMutex(&Rm->NotificationMutex);
    Result = TmpQueueNotification(Rm, (PVOID)Key, Notification, Clock);
    TmpReleaseMutex(&Rm->NotificationMutex);
    return Result;
}

int main(void)
{
    TRANSACTION_NOTIFICATION One, Two;
    PKRESOURCEMANAGER Rm;
    LONG References;
    ULONG Live;

    SetProcess(ProcessBuffer);
    Live = HostPoolAllocations - HostPoolFrees;

    Rm = Reset();
    memset(&One, 0, sizeof(One));
    memset(&Two, 0, sizeof(Two));
    HOST_CHECK(TmpGetNotificationAsync(Rm, &One, FALSE, (PVOID)1) == STATUS_PENDING);
    HOST_CHECK(TmpGetNotificationAsync(Rm, &Two, FALSE, (PVOID)2) == STATUS_PENDING);
    HOST_CHECK(Packets == 0);
    HOST_CHECK(Notify(Rm, 0x10, TRANSACTION_NOTIFY_PREPARE));
    HOST_CHECK(Packets == 1 && LastContext == (PVOID)1 && LastStatus == STATUS_SUCCESS);
    HOST_CHECK(LastInformation == sizeof(TRANSACTION_NOTIFICATION));
    HOST_CHECK(One.TransactionKey == (PVOID)0x10 && One.TransactionNotification == TRANSACTION_NOTIFY_PREPARE);
    HOST_CHECK(One.TmVirtualClock.QuadPart == 9 && Two.TransactionNotification == 0);
    HOST_CHECK(Notify(Rm, 0x20, TRANSACTION_NOTIFY_COMMIT));
    HOST_CHECK(Packets == 2 && LastContext == (PVOID)2 && Two.TransactionKey == (PVOID)0x20);
    HOST_CHECK(KeReadStateQueue(&Rm->NotificationQueue) == 0);

    HOST_CHECK(Notify(Rm, 0x30, TRANSACTION_NOTIFY_ROLLBACK));
    HOST_CHECK(Packets == 2 && KeReadStateQueue(&Rm->NotificationQueue) == 1);
    HOST_CHECK(KeReadStateEvent(&Rm->NotificationAvailable) != 0);
    HOST_CHECK(TmpGetNotificationAsync(Rm, &One, FALSE, (PVOID)3) == STATUS_PENDING);
    HOST_CHECK(Packets == 3 && LastContext == (PVOID)3 && One.TransactionKey == (PVOID)0x30);
    HOST_CHECK(KeReadStateEvent(&Rm->NotificationAvailable) == 0);
    HOST_CHECK(HostPoolAllocations - HostPoolFrees == Live);

    HOST_CHECK(TmpGetNotificationAsync(Rm, &One, TRUE, (PVOID)4) == STATUS_PENDING);
    memset(&One, 0xcc, sizeof(One));
    HOST_CHECK(Notify(Rm, 0x40, TRANSACTION_NOTIFY_COMMIT));
    HOST_CHECK(((TMP_NOTIFICATION32 *)&One)->TransactionKey == 0x40);
    HOST_CHECK(((TMP_NOTIFICATION32 *)&One)->TransactionNotification == TRANSACTION_NOTIFY_COMMIT);
    HOST_CHECK(((PUCHAR)&One)[sizeof(TMP_NOTIFICATION32)] == 0xcc);
    HOST_CHECK(LastInformation == sizeof(TMP_NOTIFICATION32));

    HOST_CHECK(TmpGetNotificationAsync(Rm, (PVOID)8, FALSE, (PVOID)5) == STATUS_PENDING);
    HOST_CHECK(TmpGetNotificationAsync(Rm, &Two, FALSE, (PVOID)6) == STATUS_PENDING);
    Packets = 0;
    HOST_CHECK(Notify(Rm, 0x50, TRANSACTION_NOTIFY_COMMIT));
    HOST_CHECK_MSG(Packets == 2, "a bad buffer ends with an error and the next buffer gets the notification");
    HOST_CHECK(LastContext == (PVOID)6 && Two.TransactionKey == (PVOID)0x50);

    Rm = Reset();
    HOST_CHECK(TmpGetNotificationAsync(Rm, &One, FALSE, (PVOID)7) == STATUS_PENDING);
    PortResult = STATUS_INSUFFICIENT_RESOURCES;
    HOST_CHECK(Notify(Rm, 0x60, TRANSACTION_NOTIFY_COMMIT));
    HOST_CHECK_MSG(KeReadStateQueue(&Rm->NotificationQueue) == 1, "the notification is kept when the port takes no packet");
    HOST_CHECK(TmpGetNotificationAsync(Rm, &One, FALSE, (PVOID)8) == STATUS_PENDING);
    HOST_CHECK(KeReadStateQueue(&Rm->NotificationQueue) == 1);
    PortResult = STATUS_SUCCESS;
    HOST_CHECK(TmpGetNotificationAsync(Rm, &One, FALSE, (PVOID)9) == STATUS_PENDING);
    HOST_CHECK(Packets == 1 && LastContext == (PVOID)9 && One.TransactionKey == (PVOID)0x60);

    HOST_CHECK(TmpGetNotificationAsync(Rm, &One, FALSE, (PVOID)10) == STATUS_PENDING);
    ((PEPROCESS)ProcessBuffer)->RundownProtect.Count = 1;
    HOST_CHECK(Notify(Rm, 0x70, TRANSACTION_NOTIFY_COMMIT));
    HOST_CHECK_MSG(Packets == 1 && KeReadStateQueue(&Rm->NotificationQueue) == 1, "an ended process is not written to");
    ExFreePoolWithTag(CONTAINING_RECORD(KeRemoveQueue(&Rm->NotificationQueue, KernelMode, NULL),
                                        KTMNOTIFICATION_PACKET, ListEntry), TAG_TM);

    SetProcess(NULL);
    HOST_CHECK(TmpGetNotificationAsync(Rm, &One, FALSE, (PVOID)11) == STATUS_INVALID_PARAMETER);
    SetProcess(ProcessBuffer);
    HOST_CHECK(TmpGetNotificationAsync(Rm, &One, FALSE, (PVOID)12) == STATUS_PENDING);
    References = HostObjectReferences;
    TmpReleaseCompletionBinding(Rm);
    HOST_CHECK_MSG(HostObjectReferences == References - 2, "the port and the process are released");
    TmpReleaseCompletionBinding(Rm);
    HOST_CHECK(HostObjectReferences == References - 2);
    HOST_CHECK(TmpGetNotificationAsync(Rm, &One, FALSE, (PVOID)13) == STATUS_INVALID_PARAMETER);
    Rm->State = KResourceManagerOffline;
    HOST_CHECK(TmpGetNotificationAsync(Rm, &One, FALSE, (PVOID)14) == STATUS_TRANSACTIONMANAGER_NOT_ONLINE);
    HOST_CHECK_MSG(HostPoolAllocations - HostPoolFrees == Live, "no request or packet is leaked");
    return HOST_CHECK_DONE();
}
