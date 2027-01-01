/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A disk that is removed while NTFS mounts it
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "mounted_volume.h"

/* What iovolume.c and pnpquery.c, which are the real ones here, need from the kernel */
ERESOURCE IopDatabaseResource;
KSPIN_LOCK IopDeviceTreeLock;
extern KSPIN_LOCK IopVpbSpinLock;
extern LIST_ENTRY IopDiskFileSystemQueueHead;

NTSTATUS NTAPI IopMountVolume(PDEVICE_OBJECT DeviceObject, BOOLEAN AllowRawMount, BOOLEAN DeviceIsLocked,
                              BOOLEAN Alertable, PVPB *MountedVpb);
NTSTATUS IopSynchronousCall(PDEVICE_OBJECT DeviceObject, PIO_STACK_LOCATION IoStackLocation, PVOID *Information);

BOOLEAN NTAPI RawFsIsRawFileSystemDeviceObject(PDEVICE_OBJECT DeviceObject) { return FALSE; }
VOID NtfsUsnDismountVolume(PVolumeContextBlock VolCB) { }

typedef enum { Never, InTheMount, InTheRemoval, BeforeThePublication } ORDER;

static DRIVER_OBJECT StorageDriver;
static FILE_OBJECT *StreamFile;
static ORDER Order;
static NTSTATUS MountStatus;
static ULONG Removals, FileSystemRemovals, StreamReferences, MountEvents;
static __declspec(align(16)) UCHAR VolumeExtension[512];

static VOID Mount(VOID)
{
    PVPB Mounted;

    MountStatus = IopMountVolume(&Storage, FALSE, FALSE, FALSE, &Mounted);
    HOST_CHECK((Mounted != NULL) == NT_SUCCESS(MountStatus));
}

static VOID Remove(UCHAR MinorFunction)
{
    IO_STACK_LOCATION Stack = {0};

    Stack.MinorFunction = MinorFunction;
    HOST_CHECK(IopSynchronousCall(&Storage, &Stack, NULL) == STATUS_SUCCESS);
}

/* The stream file is an open of the disk, and a removal waits until there is none */
static VOID StreamCreated(PFILE_OBJECT File)
{
    StreamFile = File;
    StreamReferences = 1;
    Storage.ReferenceCount++;
    if (Order == InTheMount)
        Remove(IRP_MN_SURPRISE_REMOVAL);
}

/* The mount manager and others act on this event, so it has to name a volume that was mounted */
static VOID VolumeEvent(PFILE_OBJECT File, ULONG Event)
{
    HOST_CHECK(Event == FSRTL_VOLUME_MOUNT);
    HOST_CHECK(File != NULL && File == StreamFile);
    HOST_CHECK(KeGetCurrentIrql() == PASSIVE_LEVEL);
    MountEvents++;
}

LONG_PTR FASTCALL ObfReferenceObject(PVOID Object)
{
    if (Object == StreamFile)
        StreamReferences++;
    return 2;
}

LONG_PTR FASTCALL ObfDereferenceObject(PVOID Object)
{
    if (Object == StreamFile && --StreamReferences == 0)
    {
        HOST_CHECK(Storage.ReferenceCount == 1);
        Storage.ReferenceCount--;
        StreamFile = NULL;
    }
    return 1;
}

VOID NTAPI KeReleaseSpinLock(PKSPIN_LOCK Lock, KIRQL OldIrql)
{
    KeReleaseSpinLockFromDpcLevel(Lock);
    KeLowerIrql(OldIrql);
    if (Order == BeforeThePublication && Lock == &IopVpbSpinLock && (Storage.Vpb->Flags & VPB_MOUNTED))
    {
        Order = Never;
        Remove(IRP_MN_SURPRISE_REMOVAL);
    }
}

static NTSTATUS Complete(PIRP Irp, NTSTATUS Status)
{
    Irp->IoStatus.Status = Status;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return Status;
}

static NTSTATUS NTAPI FileSystemControl(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
    PVPB MountVpb = Stack->Parameters.MountVolume.Vpb;
    NTSTATUS Status;

    HOST_CHECK(Stack->MinorFunction == IRP_MN_MOUNT_VOLUME && DeviceObject == &Control);
    Status = NtfsMountVolume(Stack->Parameters.MountVolume.DeviceObject, MountVpb, DeviceObject);
    if (MountVpb->DeviceObject)
        MountVpb->DeviceObject->DeviceObjectExtension = (PVOID)VolumeExtension;
    return Complete(Irp, Status);
}

static NTSTATUS NTAPI FileSystemPnp(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    FileSystemRemovals++;
    return NtfsFsdPnp(DeviceObject, Irp);
}

static NTSTATUS NTAPI StoragePnp(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    Removals++;
    if (Order == InTheRemoval)
    {
        Order = Never;
        Mount();
    }
    return Complete(Irp, STATUS_SUCCESS);
}

static VOID Prepare(ORDER NewOrder)
{
    PVPB NewVpb = calloc(1, sizeof(VPB));

    HOST_CHECK(NewVpb != NULL);
    NewVpb->Type = IO_TYPE_VPB;
    NewVpb->Size = sizeof(VPB);
    NewVpb->RealDevice = &Storage;
    Storage.Vpb = NewVpb;
    Storage.ReferenceCount = 0;
    StreamFile = NULL;
    Removals = FileSystemRemovals = StreamReferences = MountEvents = 0;
    MountStatus = STATUS_PENDING;
    Order = NewOrder;
}

/* Nothing keeps the disk open, and its VPB names no volume */
static VOID CheckRemoved(PCSTR Name, ULONG ExpectedEvents)
{
    printf("%s: mount %08x, disk opens %d, VPB flags %x, mount events %u\n", Name, (unsigned)MountStatus,
           (int)Storage.ReferenceCount, Storage.Vpb->Flags, (unsigned)MountEvents);
    HOST_CHECK(Removals == 1);
    HOST_CHECK(MountEvents == ExpectedEvents);
    HOST_CHECK(MountStatus == STATUS_VOLUME_DISMOUNTED);
    HOST_CHECK(Storage.ReferenceCount == 0 && StreamFile == NULL);
    HOST_CHECK(!(Storage.Vpb->Flags & VPB_MOUNTED));
    HOST_CHECK(Storage.Vpb->DeviceObject == NULL && Storage.Vpb->RealDevice == &Storage);
    HOST_CHECK(Storage.Vpb->Flags & VPB_REMOVE_PENDING);

    /* The request that follows a surprise removal finds no volume to send it to */
    FileSystemRemovals = 0;
    Remove(IRP_MN_REMOVE_DEVICE);
    HOST_CHECK(Removals == 2 && FileSystemRemovals == 0);
}

static VOID TestPlainMount(VOID)
{
    Prepare(Never);
    Mount();
    HOST_CHECK(MountStatus == STATUS_SUCCESS);
    HOST_CHECK((Storage.Vpb->Flags & VPB_MOUNTED) && Storage.ReferenceCount == 1);
    HOST_CHECK(Storage.Vpb->DeviceObject != NULL && Storage.Vpb->ReferenceCount == 1);
    HOST_CHECK(MountEvents == 1);

    Remove(IRP_MN_SURPRISE_REMOVAL);
    HOST_CHECK(FileSystemRemovals == 1 && Removals == 1);
    HOST_CHECK(Storage.ReferenceCount == 0 && Storage.Vpb->DeviceObject == NULL);

    /* No volume is mounted until the disk starts again */
    Mount();
    HOST_CHECK(MountStatus == STATUS_VOLUME_DISMOUNTED && Storage.ReferenceCount == 0 && MountEvents == 1);
    Storage.Vpb->Flags &= ~VPB_REMOVE_PENDING;
    Mount();
    HOST_CHECK(MountStatus == STATUS_SUCCESS && Storage.ReferenceCount == 1 && MountEvents == 2);
}

int main(int argc, char **argv)
{
    HOST_CHECK(RamVolumeFormat() == STATUS_SUCCESS);

    Driver.MajorFunction[IRP_MJ_FILE_SYSTEM_CONTROL] = FileSystemControl;
    Driver.MajorFunction[IRP_MJ_PNP] = FileSystemPnp;
    StorageDriver.MajorFunction[IRP_MJ_PNP] = StoragePnp;
    Control.DriverObject = &Driver;
    Control.StackSize = 1;
    Storage.DriverObject = &StorageDriver;
    Storage.DeviceType = FILE_DEVICE_DISK;
    Storage.StackSize = 1;
    Storage.SectorSize = 512;
    KeInitializeEvent(&Storage.DeviceLock, SynchronizationEvent, TRUE);
    NtfsDriverObject = &Driver;
    NtfsDiskFileSystemDeviceObject = &Control;
    InitializeListHead(&IopDiskFileSystemQueueHead);
    InsertTailList(&IopDiskFileSystemQueueHead, &Control.Queue.ListEntry);
    Kernel.OnStreamFile = StreamCreated;
    Kernel.OnVolumeEvent = VolumeEvent;
    KeEnterCriticalRegion();

    /* One order alone, by its number, or all of them */
    if (argc < 2 || atoi(argv[1]) == Never)
        TestPlainMount();
    if (argc < 2 || atoi(argv[1]) == InTheMount)
    {
        /* Plug and Play finds no mounted volume because the mount is not complete */
        Prepare(InTheMount);
        Mount();
        HOST_CHECK(FileSystemRemovals == 0);
        CheckRemoved("removal during the mount", 0);
    }
    if (argc < 2 || atoi(argv[1]) == InTheRemoval)
    {
        /* The request is on its way to the disk when the whole mount happens */
        Prepare(InTheRemoval);
        Remove(IRP_MN_SURPRISE_REMOVAL);
        HOST_CHECK(FileSystemRemovals == 0);
        CheckRemoved("mount during the removal", 0);
    }
    if (argc < 2 || atoi(argv[1]) == BeforeThePublication)
    {
        /* NTFS has just mounted the volume: the event is still to come, and the I/O manager has not taken it over */
        Prepare(BeforeThePublication);
        Mount();
        CheckRemoved("removal after the mount", 1);
    }

    KeLeaveCriticalRegion();
    HOST_CHECK(HeldCount == 0 && Critical == 0);
    return 0;
}
