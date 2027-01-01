/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Swap the VPB of a device around the end of a mount, as a removal does
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ntos/io/iomgr/iovolume.c"
#include <hostrt.h>

typedef enum { NoRemoval, RemoveBeforeCompletion, RemoveAfterCompletion, PutKnownVpbBack } SCENARIO;

ERESOURCE IopDatabaseResource;
static SCENARIO Scenario;
static DRIVER_OBJECT Driver;
static DEVICE_OBJECT Storage, FileSystem, Volume;
static EXTENDED_DEVOBJ_EXTENSION VolumeExtension;
static VPB First, Spare;
static ULONG Mounts;

BOOLEAN NTAPI RawFsIsRawFileSystemDeviceObject(PDEVICE_OBJECT DeviceObject) { return FALSE; }
PDEVICE_OBJECT NTAPI IoGetAttachedDevice(PDEVICE_OBJECT DeviceObject) { return DeviceObject; }

/* What a removal leaves: the volume keeps the old VPB, the device gets one without a volume */
static VOID SwapVpb(VOID)
{
    First.Flags = (First.Flags & ~VPB_MOUNTED) | VPB_PERSISTENT;
    Storage.Vpb = &Spare;
}

VOID NTAPI KeReleaseSpinLock(PKSPIN_LOCK SpinLock, KIRQL NewIrql)
{
    KeReleaseSpinLockFromDpcLevel(SpinLock);
    KeLowerIrql(NewIrql);
    /* The first moment at which a removal can take the lock after the mount is complete */
    if (SpinLock == &IopVpbSpinLock && Scenario == RemoveAfterCompletion && (First.Flags & VPB_MOUNTED))
        SwapVpb();
}

static NTSTATUS NTAPI Mount(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    PVPB Vpb = IoGetCurrentIrpStackLocation(Irp)->Parameters.MountVolume.Vpb;

    HOST_CHECK(DeviceObject == &FileSystem && Vpb == Storage.Vpb);
    Mounts++;
    if (Scenario == PutKnownVpbBack)
        Storage.Vpb = &First;
    else
        Vpb->DeviceObject = &Volume;
    if (Scenario == RemoveBeforeCompletion)
        SwapVpb();
    Irp->IoStatus.Status = STATUS_SUCCESS;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static VOID Reset(SCENARIO Next)
{
    Scenario = Next;
    Mounts = 0;
    RtlZeroMemory(&First, sizeof(First));
    RtlZeroMemory(&Spare, sizeof(Spare));
    First.RealDevice = Spare.RealDevice = &Storage;
    Storage.Vpb = &First;
    VolumeExtension.Vpb = NULL;
    KeInitializeEvent(&Storage.DeviceLock, SynchronizationEvent, TRUE);
}

static NTSTATUS Open(PVPB *Vpb)
{
    OPEN_PACKET Packet = { 0 };
    UNICODE_STRING Name = RTL_CONSTANT_STRING(L"\\file");
    NTSTATUS Status;

    *Vpb = IopCheckVpbMounted(&Packet, &Storage, &Name, &Status);
    HOST_CHECK(Storage.Vpb == NULL || Storage.DeviceLock.Header.SignalState == 1);
    return Status;
}

int main(void)
{
    PVPB Vpb, Detached;
    ULONG Frees;

    KeInitializeSpinLock(&IopVpbSpinLock);
    ExInitializeResourceLite(&IopDatabaseResource);
    InitializeListHead(&IopDiskFileSystemQueueHead);
    Driver.MajorFunction[IRP_MJ_FILE_SYSTEM_CONTROL] = Mount;
    FileSystem.DriverObject = &Driver;
    FileSystem.StackSize = 1;
    InsertTailList(&IopDiskFileSystemQueueHead, &FileSystem.Queue.ListEntry);
    Storage.DeviceType = FILE_DEVICE_DISK;
    Volume.DeviceObjectExtension = (PDEVOBJ_EXTENSION)&VolumeExtension;

    Reset(NoRemoval);
    HOST_CHECK(Open(&Vpb) == STATUS_SUCCESS && Vpb == &First);
    HOST_CHECK(First.ReferenceCount == 1 && First.Flags == VPB_MOUNTED && VolumeExtension.Vpb == &First);
    HOST_CHECK(Open(&Vpb) == STATUS_SUCCESS && Vpb == &First);
    HOST_CHECK(First.ReferenceCount == 2 && Mounts == 1);

    /* The empty VPB is not the one that was mounted, so it is not marked and not returned */
    Reset(RemoveBeforeCompletion);
    HOST_CHECK(Open(&Vpb) == STATUS_VOLUME_DISMOUNTED && Vpb == NULL);
    HOST_CHECK(Storage.Vpb == &Spare && Spare.Flags == 0 && Spare.ReferenceCount == 0);
    HOST_CHECK(First.ReferenceCount == 0 && !(First.Flags & VPB_MOUNTED) && First.DeviceObject == &Volume);

    /* The open goes on with the VPB it holds a reference to */
    Reset(RemoveAfterCompletion);
    HOST_CHECK(Open(&Vpb) == STATUS_SUCCESS && Vpb == &First);
    HOST_CHECK(Storage.Vpb == &Spare && Spare.Flags == 0 && Spare.ReferenceCount == 0);
    HOST_CHECK(First.ReferenceCount == 1 && First.DeviceObject == &Volume);
    /* The volume still points to it, so the last reference does not free it */
    Frees = HostPoolFrees;
    IopDereferenceVpbAndFree(&First);
    HOST_CHECK(First.ReferenceCount == 0 && HostPoolFrees == Frees);

    /* FAT and CDFS recognize a volume they know and put its VPB back on the device */
    Reset(PutKnownVpbBack);
    First.DeviceObject = &Volume;
    First.ReferenceCount = 3;
    Storage.Vpb = &Spare;
    HOST_CHECK(Open(&Vpb) == STATUS_SUCCESS && Vpb == &First);
    HOST_CHECK(First.ReferenceCount == 4 && (First.Flags & VPB_MOUNTED));
    HOST_CHECK(Spare.ReferenceCount == 0 && Spare.Flags == 0);

    Reset(NoRemoval);
    Storage.Vpb = NULL;
    HOST_CHECK(Open(&Vpb) == STATUS_SUCCESS && Vpb == NULL && Mounts == 0);

    /* A VPB that no volume owns is freed whatever tag its file system gave it */
    Storage.Vpb = &Spare;
    Detached = ExAllocatePoolZero(NonPagedPool, sizeof(*Detached), 'tseT');
    HOST_CHECK(Detached != NULL);
    if (Detached)
    {
        Detached->RealDevice = &Storage;
        Detached->ReferenceCount = 1;
        Frees = HostPoolFrees;
        IopDereferenceVpbAndFree(Detached);
        HOST_CHECK(HostPoolFrees == Frees + 1);
    }
    return HOST_CHECK_DONE();
}
