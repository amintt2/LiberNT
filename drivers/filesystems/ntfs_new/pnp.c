/*
 * PROJECT:     LiberNT NTFS File System Driver
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Plug and Play requests sent to a mounted volume
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ntfspch.h"

#ifdef ALLOC_PRAGMA
#pragma alloc_text(PAGE, NtfsFsdPnp)
#endif

static
VOID
NtfsUnlockVolumeForPnp(
    _In_ PDEVICE_OBJECT VolumeDeviceObject,
    _In_ PVolumeContextBlock VolCB)
{
    KIRQL OldIrql;

    ExAcquireFastMutex(&VolCB->VolumeStateMutex);
    if (VolCB->VolumeLockOwner &&
        VolCB->VolumeLockOwner == VolCB->StreamFileObject)
    {
        NtfsDropVolumeLock(VolCB);
        IoAcquireVpbSpinLock(&OldIrql);
        VolumeDeviceObject->Vpb->Flags &= ~VPB_LOCKED;
        IoReleaseVpbSpinLock(OldIrql);
    }
    ExReleaseFastMutex(&VolCB->VolumeStateMutex);
}

static
NTSTATUS
NtfsLockVolumeForPnp(
    _In_ PDEVICE_OBJECT VolumeDeviceObject,
    _In_ PVolumeContextBlock VolCB)
{
    KIRQL OldIrql;
    NTSTATUS Status;

    ExAcquireFastMutex(&VolCB->VolumeStateMutex);
    if (VolCB->Dismounted)
        Status = STATUS_VOLUME_DISMOUNTED;
    else if (VolCB->Dismounting ||
             !VolCB->StreamFileObject ||
             !NtfsClaimVolumeLock(VolCB, VolCB->StreamFileObject, 0))
        Status = STATUS_ACCESS_DENIED;
    else
    {
        IoAcquireVpbSpinLock(&OldIrql);
        VolumeDeviceObject->Vpb->Flags |= VPB_LOCKED;
        IoReleaseVpbSpinLock(OldIrql);
        Status = STATUS_SUCCESS;
    }
    ExReleaseFastMutex(&VolCB->VolumeStateMutex);

    if (Status == STATUS_VOLUME_DISMOUNTED)
        return STATUS_SUCCESS;
    if (!NT_SUCCESS(Status))
        return Status;

    Status = NtfsFlushVolume(VolCB, TRUE);
    if (!NT_SUCCESS(Status))
        NtfsUnlockVolumeForPnp(VolumeDeviceObject, VolCB);
    return Status;
}

static
VOID
NtfsMarkVolumeRemoved(
    _In_ PDEVICE_OBJECT VolumeDeviceObject,
    _In_ PVolumeContextBlock VolCB)
{
    PVPB OldVpb = VolumeDeviceObject->Vpb;
    PVPB NewVpb;
    KIRQL OldIrql;

    ExAcquireFastMutex(&VolCB->VolumeStateMutex);
    WriteBooleanRelease(&VolCB->DeviceRemoved, TRUE);
    WriteBooleanRelease(&VolCB->Dismounted, TRUE);
    IoAcquireVpbSpinLock(&OldIrql);
    OldVpb->Flags &= ~(VPB_MOUNTED | VPB_DIRECT_WRITES_ALLOWED);
    /*
     * Files that are still open reach this volume through the old VPB. An open
     * of the removed device tries to mount it again, and a file system names
     * its own volume in the VPB before it has recognized the disk, so the
     * device gets a new VPB. From then on the old one belongs to this volume
     * device, and a second removal finds no spare and leaves the device alone.
     */
    NewVpb = VolCB->RemovalVpb;
    if (NewVpb != NULL && OldVpb->RealDevice->Vpb == OldVpb)
    {
        NewVpb->Type = IO_TYPE_VPB;
        NewVpb->Size = sizeof(VPB);
        NewVpb->RealDevice = OldVpb->RealDevice;
        NewVpb->Flags = OldVpb->Flags & VPB_REMOVE_PENDING;
        OldVpb->RealDevice->Vpb = NewVpb;
        OldVpb->Flags |= VPB_PERSISTENT;
        VolCB->RemovalVpb = NULL;
    }
    IoReleaseVpbSpinLock(OldIrql);
    ExReleaseFastMutex(&VolCB->VolumeStateMutex);

    ExWaitForRundownProtectionRelease(&VolCB->ShutdownFlushes);
    KeEnterCriticalRegion();
    NtfsAcquireMetadata(VolCB);
    NtfsReleaseMetadata(VolCB);
    KeLeaveCriticalRegion();
    NtfsUsnDismountVolume(VolCB);
}

VOID
NtfsReleaseDismountedVolume(
    _In_ PDEVICE_OBJECT VolumeDeviceObject)
{
    PVolumeContextBlock VolCB =
        (PVolumeContextBlock)VolumeDeviceObject->DeviceExtension;
    PFILE_OBJECT StreamFileObject = NULL;
    KIRQL OldIrql;

    ExAcquireFastMutex(&VolCB->VolumeStateMutex);
    if (VolCB->Dismounted && ReadAcquire(&VolCB->OpenHandleCount) == 0)
    {
        StreamFileObject = VolCB->StreamFileObject;
        VolCB->StreamFileObject = NULL;
        if (StreamFileObject && VolCB->VolumeLockOwner == StreamFileObject)
        {
            NtfsDropVolumeLock(VolCB);
            IoAcquireVpbSpinLock(&OldIrql);
            VolumeDeviceObject->Vpb->Flags &= ~VPB_LOCKED;
            IoReleaseVpbSpinLock(OldIrql);
        }
    }
    ExReleaseFastMutex(&VolCB->VolumeStateMutex);

    if (StreamFileObject)
    {
        NtfsDiskReleaseKm(VolCB->StorageDevice);
        ObDereferenceObject(StreamFileObject);
        /* FIXME: Delete the volume device and free the volume context once its last file object is closed. */
    }
}

/*
 * Plug and Play sends a removal to the volume only once VPB_MOUNTED is set.
 * It decides that under the VPB lock and sets VPB_REMOVE_PENDING there, so
 * either it finds the volume or this finds the removal. In the second case
 * nobody else would release the stream file, which keeps the disk open.
 * The system hears only of a volume that was mounted, so the event comes last.
 */
NTSTATUS
NtfsPublishMount(
    _In_ PDEVICE_OBJECT VolumeDeviceObject)
{
    PVolumeContextBlock VolCB =
        (PVolumeContextBlock)VolumeDeviceObject->DeviceExtension;
    PFILE_OBJECT StreamFileObject = VolCB->StreamFileObject;
    PVPB Vpb = VolumeDeviceObject->Vpb;
    BOOLEAN Removed;
    KIRQL OldIrql;

    /* From the publication on, a removal can release the stream file at any time */
    ObReferenceObject(StreamFileObject);
    IoAcquireVpbSpinLock(&OldIrql);
    Removed = (Vpb->Flags & VPB_REMOVE_PENDING) != 0;
    if (!Removed)
        Vpb->Flags |= VPB_MOUNTED;
    IoReleaseVpbSpinLock(OldIrql);

    if (!Removed)
    {
        FsRtlNotifyVolumeEvent(StreamFileObject, FSRTL_VOLUME_MOUNT);
    }
    else
    {
        NtfsMarkVolumeRemoved(VolumeDeviceObject, VolCB);
        NtfsReleaseDismountedVolume(VolumeDeviceObject);
    }
    ObDereferenceObject(StreamFileObject);
    return Removed ? STATUS_VOLUME_DISMOUNTED : STATUS_SUCCESS;
}

static
NTSTATUS
NtfsForwardPnpSynchronously(_In_ PVolumeContextBlock VolCB,
                            _Inout_ PIRP Irp)
{
    ASSERT(VolCB->StorageDevice != NULL);
    ASSERT(KeGetCurrentIrql() == PASSIVE_LEVEL);
    Irp->IoStatus.Status = STATUS_SUCCESS;
    if (!IoForwardIrpSynchronously(VolCB->StorageDevice, Irp) &&
        IoGetCurrentIrpStackLocation(Irp)->MinorFunction == IRP_MN_QUERY_REMOVE_DEVICE)
    {
        return STATUS_UNSUCCESSFUL;
    }
    return Irp->IoStatus.Status;
}

_Function_class_(IRP_MJ_PNP)
_Function_class_(DRIVER_DISPATCH)
NTSTATUS
NTAPI
NtfsFsdPnp(_In_ PDEVICE_OBJECT VolumeDeviceObject,
           _Inout_ PIRP Irp)
{
    PVolumeContextBlock VolCB;
    NTSTATUS Status;

    PAGED_CODE();

    if (VolumeDeviceObject == NtfsDiskFileSystemDeviceObject)
    {
        Irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
        Irp->IoStatus.Information = 0;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return STATUS_INVALID_DEVICE_REQUEST;
    }

    VolCB = (PVolumeContextBlock)VolumeDeviceObject->DeviceExtension;
    ASSERT(VolCB != NULL);
    switch (IoGetCurrentIrpStackLocation(Irp)->MinorFunction)
    {
        case IRP_MN_QUERY_REMOVE_DEVICE:
            Status = NtfsLockVolumeForPnp(VolumeDeviceObject, VolCB);
            if (!NT_SUCCESS(Status))
                break;
            Status = NtfsForwardPnpSynchronously(VolCB, Irp);
            if (!NT_SUCCESS(Status))
                NtfsUnlockVolumeForPnp(VolumeDeviceObject, VolCB);
            break;

        case IRP_MN_CANCEL_REMOVE_DEVICE:
            Status = NtfsForwardPnpSynchronously(VolCB, Irp);
            NtfsUnlockVolumeForPnp(VolumeDeviceObject, VolCB);
            break;

        case IRP_MN_SURPRISE_REMOVAL:
        case IRP_MN_REMOVE_DEVICE:
            NtfsMarkVolumeRemoved(VolumeDeviceObject, VolCB);
#if DBG
            DbgPrint("NTFS: removed volume %p vpb %p disk %p disk vpb %p\n",
                     VolumeDeviceObject, VolumeDeviceObject->Vpb, VolumeDeviceObject->Vpb->RealDevice,
                     VolumeDeviceObject->Vpb->RealDevice ? VolumeDeviceObject->Vpb->RealDevice->Vpb : NULL);
#endif
            Status = NtfsForwardPnpSynchronously(VolCB, Irp);
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            NtfsReleaseDismountedVolume(VolumeDeviceObject);
            return Status;

        default:
            IoSkipCurrentIrpStackLocation(Irp);
            return IoCallDriver(VolCB->StorageDevice, Irp);
    }

    Irp->IoStatus.Status = Status;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return Status;
}
