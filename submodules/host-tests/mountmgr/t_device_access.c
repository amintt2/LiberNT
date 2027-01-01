/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     A caller without write access to the mount manager changes nothing
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "drivers/storage/mountmgr/device.c"
#include <hostrt.h>

static DEVICE_EXTENSION Extension;
static DEVICE_OBJECT Device;
static SECURITY_DESCRIPTOR DeviceSd;
static ULONG Arrivals, Checks, Captured, SdReferences;
static BOOLEAN MayWrite, HasSd = TRUE;

NTSTATUS NTAPI ObGetObjectSecurity(PVOID Object, PSECURITY_DESCRIPTOR *Sd, PBOOLEAN Allocated)
{
    HOST_CHECK(Object == &Device);
    *Sd = HasSd ? &DeviceSd : NULL;
    *Allocated = FALSE;
    SdReferences += HasSd;
    return STATUS_SUCCESS;
}

VOID NTAPI ObReleaseObjectSecurity(PSECURITY_DESCRIPTOR Sd, BOOLEAN Allocated)
{
    HOST_CHECK(Sd == &DeviceSd && !Allocated);
    SdReferences--;
}

VOID NTAPI SeCaptureSubjectContext(PSECURITY_SUBJECT_CONTEXT Subject)
{
    RtlZeroMemory(Subject, sizeof(*Subject));
    Captured++;
}

VOID NTAPI SeReleaseSubjectContext(PSECURITY_SUBJECT_CONTEXT Subject)
{
    Captured--;
}

PGENERIC_MAPPING NTAPI IoGetFileObjectGenericMapping(VOID)
{
    static GENERIC_MAPPING Mapping = { FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE, FILE_ALL_ACCESS };

    return &Mapping;
}

BOOLEAN NTAPI SeAccessCheck(PSECURITY_DESCRIPTOR Sd, PSECURITY_SUBJECT_CONTEXT Subject, BOOLEAN Locked,
                            ACCESS_MASK Desired, ACCESS_MASK Previous, PPRIVILEGE_SET *Privileges,
                            PGENERIC_MAPPING Mapping, KPROCESSOR_MODE Mode, PACCESS_MASK Granted, PNTSTATUS Status)
{
    HOST_CHECK(Sd == &DeviceSd && Captured == 1 && !Locked && !Previous && Mode == UserMode);
    HOST_CHECK(Desired & FILE_WRITE_DATA);
    Checks++;
    *Status = MayWrite ? STATUS_SUCCESS : STATUS_ACCESS_DENIED;
    *Granted = MayWrite ? Desired : 0;
    return MayWrite;
}

BOOLEAN NTAPI PsGetThreadHardErrorsAreDisabled(PETHREAD Thread)
{
    return FALSE;
}

VOID NTAPI PsSetThreadHardErrorsAreDisabled(PETHREAD Thread, BOOLEAN Disabled)
{
}

NTSTATUS
MountMgrMountedDeviceArrival(PDEVICE_EXTENSION DeviceExtension, PUNICODE_STRING Name, BOOLEAN Manual)
{
    Arrivals++;
    return STATUS_SUCCESS;
}

VOID MountMgrFreeDeadDeviceInfo(PDEVICE_INFORMATION DeviceInformation)
{
}

static NTSTATUS Send(ULONG Code, KPROCESSOR_MODE Mode)
{
    static const WCHAR Name[] = L"\\Device\\Evil";
    UCHAR Buffer[sizeof(MOUNTMGR_TARGET_NAME) + sizeof(Name)] = { 0 };
    PMOUNTMGR_TARGET_NAME Target = (PMOUNTMGR_TARGET_NAME)Buffer;
    PIRP Irp = HostAllocateIrp(1);
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
    NTSTATUS Status;

    Target->DeviceNameLength = sizeof(Name) - sizeof(WCHAR);
    RtlCopyMemory(Target->DeviceName, Name, Target->DeviceNameLength);
    Irp->RequestorMode = Mode;
    Irp->AssociatedIrp.SystemBuffer = Buffer;
    Stack->MajorFunction = IRP_MJ_DEVICE_CONTROL;
    Stack->Parameters.DeviceIoControl.IoControlCode = Code;
    Stack->Parameters.DeviceIoControl.InputBufferLength = sizeof(Buffer);
    Stack->Parameters.DeviceIoControl.OutputBufferLength = sizeof(Buffer);
    Status = MountMgrDeviceControl(&Device, Irp);
    HOST_CHECK(KeReadStateMutex(&Extension.DeviceLock) == 1);
    HOST_CHECK(Irp->IoStatus.Status == Status);
    HOST_CHECK(Captured == 0 && SdReferences == 0);
    free(Irp);
    return Status;
}

static void TestAnnounce(ULONG Code, ULONG Expected)
{
    Arrivals = 0;
    MayWrite = FALSE;
    HOST_CHECK(Send(Code, UserMode) == STATUS_ACCESS_DENIED);
    HasSd = FALSE;
    HOST_CHECK(Send(Code, UserMode) == STATUS_ACCESS_DENIED);
    HasSd = TRUE;
    HOST_CHECK_MSG(Arrivals == 0, "request %#x took in a volume for a caller who may only read", (unsigned)Code);
    MayWrite = TRUE;
    HOST_CHECK(Send(Code, UserMode) == STATUS_SUCCESS);
    MayWrite = FALSE;
    Checks = 0;
    HOST_CHECK(Send(Code, KernelMode) == STATUS_SUCCESS);
    HOST_CHECK_MSG(Checks == 0, "a driver was checked");
    HOST_CHECK(Arrivals == Expected);
}

/* The I/O manager compares these bits with the access of the handle */
static void TestCodes(void)
{
    static const ULONG Changing[] =
    {
        IOCTL_MOUNTMGR_CREATE_POINT, IOCTL_MOUNTMGR_DELETE_POINTS, IOCTL_MOUNTMGR_DELETE_POINTS_DBONLY,
        IOCTL_MOUNTMGR_NEXT_DRIVE_LETTER, IOCTL_MOUNTMGR_AUTO_DL_ASSIGNMENTS, IOCTL_MOUNTMGR_VOLUME_MOUNT_POINT_CREATED,
        IOCTL_MOUNTMGR_VOLUME_MOUNT_POINT_DELETED, IOCTL_MOUNTMGR_KEEP_LINKS_WHEN_OFFLINE,
        IOCTL_MOUNTMGR_SCRUB_REGISTRY, IOCTL_MOUNTMGR_SET_AUTO_MOUNT,
    };
    static const ULONG Asking[] =
    {
        IOCTL_MOUNTMGR_QUERY_POINTS, IOCTL_MOUNTMGR_QUERY_DOS_VOLUME_PATH, IOCTL_MOUNTMGR_QUERY_DOS_VOLUME_PATHS,
        IOCTL_MOUNTMGR_QUERY_AUTO_MOUNT,
    };
    ULONG Index, Function, Access;

    for (Index = 0; Index < RTL_NUMBER_OF(Changing); Index++)
    {
        HOST_CHECK_MSG((Changing[Index] >> 14 & 3) == (FILE_READ_ACCESS | FILE_WRITE_ACCESS), "request %#x",
                       (unsigned)Changing[Index]);
    }
    for (Index = 0; Index < RTL_NUMBER_OF(Asking); Index++)
        HOST_CHECK_MSG((Asking[Index] >> 14 & 3) == FILE_ANY_ACCESS, "request %#x", (unsigned)Asking[Index]);

    /* A request the lists do not know, and a known one with weaker access bits, is no request */
    MayWrite = TRUE;
    for (Function = 0; Function < 64; Function++)
    {
        for (Access = 0; Access < 4; Access++)
        {
            ULONG Code = CTL_CODE(MOUNTMGRCONTROLTYPE, Function, METHOD_BUFFERED, Access);
            BOOLEAN Known = Code == IOCTL_MOUNTMGR_CHANGE_NOTIFY || Code == IOCTL_MOUNTMGR_CHECK_UNPROCESSED_VOLUMES ||
                            Code == IOCTL_MOUNTMGR_VOLUME_ARRIVAL_NOTIFICATION;

            for (Index = 0; Index < RTL_NUMBER_OF(Changing); Index++)
                Known |= Code == Changing[Index];
            for (Index = 0; Index < RTL_NUMBER_OF(Asking); Index++)
                Known |= Code == Asking[Index];
            if (!Known)
                HOST_CHECK_MSG(Send(Code, UserMode) == STATUS_INVALID_DEVICE_REQUEST, "request %#x", (unsigned)Code);
        }
    }
}

int main(void)
{
    static DEVICE_INFORMATION Offline;

    Device.DeviceExtension = &Extension;
    Extension.DeviceObject = &Device;
    KeInitializeMutex(&Extension.DeviceLock, 0);
    InitializeListHead(&Extension.DeviceListHead);
    InitializeListHead(&Extension.OfflineDeviceListHead);

    TestAnnounce(IOCTL_MOUNTMGR_VOLUME_ARRIVAL_NOTIFICATION, 2);
    InsertTailList(&Extension.OfflineDeviceListHead, &Offline.DeviceListEntry);
    TestAnnounce(IOCTL_MOUNTMGR_CHECK_UNPROCESSED_VOLUMES, 1);
    TestCodes();
    return HOST_CHECK_DONE();
}
