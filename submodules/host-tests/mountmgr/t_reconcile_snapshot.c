/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A reconcile creates a missing remote database with the mount manager's own device object
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "drivers/storage/mountmgr/database.c"
#include <hostrt.h>

#define VOLUME_NAME L"\\Device\\HarddiskVolume7"
#define REPARSE_DIRECTORY ((HANDLE)(ULONG_PTR)0x40)

LONG Unloading;
UNICODE_STRING ReparseIndex = RTL_CONSTANT_STRING(L"\\$Extend\\$Reparse:$R:$INDEX_ALLOCATION");

static DEVICE_OBJECT DeviceObject;
static DEVICE_EXTENSION DeviceExtension;
static DEVICE_INFORMATION DeviceInformation;
static ULONG DatabaseOpens, WorkItems;
static PDEVICE_OBJECT WorkItemDevice;

NTSTATUS NTAPI IoGetDeviceObjectPointer(PUNICODE_STRING ObjectName, ACCESS_MASK DesiredAccess, PFILE_OBJECT *FileObject,
                                        PDEVICE_OBJECT *Device)
{
    static FILE_OBJECT File;

    UNREFERENCED_PARAMETER(ObjectName);
    UNREFERENCED_PARAMETER(DesiredAccess);

    *FileObject = &File;
    *Device = &DeviceObject;
    return STATUS_SUCCESS;
}

LONG_PTR FASTCALL ObfDereferenceObject(PVOID Object)
{
    UNREFERENCED_PARAMETER(Object);
    return 1;
}

BOOLEAN NTAPI IoSetThreadHardErrorMode(BOOLEAN EnableHardErrors)
{
    UNREFERENCED_PARAMETER(EnableHardErrors);
    return TRUE;
}

/* The volume has no remote database yet */
NTSTATUS NTAPI IoCreateFile(PHANDLE FileHandle, ACCESS_MASK DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes,
                            PIO_STATUS_BLOCK IoStatusBlock, PLARGE_INTEGER AllocationSize, ULONG FileAttributes, ULONG ShareAccess,
                            ULONG Disposition, ULONG CreateOptions, PVOID EaBuffer, ULONG EaLength, CREATE_FILE_TYPE CreateFileType,
                            PVOID InternalParameters, ULONG Options)
{
    UNREFERENCED_PARAMETER(FileHandle);
    UNREFERENCED_PARAMETER(DesiredAccess);
    UNREFERENCED_PARAMETER(IoStatusBlock);
    UNREFERENCED_PARAMETER(AllocationSize);
    UNREFERENCED_PARAMETER(FileAttributes);
    UNREFERENCED_PARAMETER(ShareAccess);
    UNREFERENCED_PARAMETER(CreateOptions);
    UNREFERENCED_PARAMETER(EaBuffer);
    UNREFERENCED_PARAMETER(EaLength);
    UNREFERENCED_PARAMETER(CreateFileType);
    UNREFERENCED_PARAMETER(InternalParameters);
    UNREFERENCED_PARAMETER(Options);

    HOST_CHECK(DeviceExtension.DeviceLock.Header.SignalState == 1);
    HOST_CHECK(Disposition == FILE_OPEN);
    HOST_CHECK(ObjectAttributes->ObjectName->Length > sizeof(VOLUME_NAME) - sizeof(WCHAR));
    DatabaseOpens++;
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

/* But it has mount points */
NTSTATUS NTAPI ZwOpenFile(PHANDLE FileHandle, ACCESS_MASK DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes,
                          PIO_STATUS_BLOCK IoStatusBlock, ULONG ShareAccess, ULONG OpenOptions)
{
    UNREFERENCED_PARAMETER(DesiredAccess);
    UNREFERENCED_PARAMETER(ObjectAttributes);
    UNREFERENCED_PARAMETER(IoStatusBlock);
    UNREFERENCED_PARAMETER(ShareAccess);
    UNREFERENCED_PARAMETER(OpenOptions);

    *FileHandle = REPARSE_DIRECTORY;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI ZwQueryDirectoryFile(HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
                                    PIO_STATUS_BLOCK IoStatusBlock, PVOID FileInformation, ULONG Length,
                                    FILE_INFORMATION_CLASS FileInformationClass, BOOLEAN ReturnSingleEntry, PUNICODE_STRING FileName,
                                    BOOLEAN RestartScan)
{
    PFILE_REPARSE_POINT_INFORMATION Information = FileInformation;

    UNREFERENCED_PARAMETER(Event);
    UNREFERENCED_PARAMETER(ApcRoutine);
    UNREFERENCED_PARAMETER(ApcContext);
    UNREFERENCED_PARAMETER(IoStatusBlock);
    UNREFERENCED_PARAMETER(Length);
    UNREFERENCED_PARAMETER(FileInformationClass);
    UNREFERENCED_PARAMETER(ReturnSingleEntry);
    UNREFERENCED_PARAMETER(FileName);
    UNREFERENCED_PARAMETER(RestartScan);

    HOST_CHECK(FileHandle == REPARSE_DIRECTORY);
    Information->Tag = IO_REPARSE_TAG_MOUNT_POINT;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI ZwClose(HANDLE Handle)
{
    HOST_CHECK(Handle == REPARSE_DIRECTORY);
    return STATUS_SUCCESS;
}

PIO_WORKITEM NTAPI IoAllocateWorkItem(PDEVICE_OBJECT Device)
{
    WorkItems++;
    WorkItemDevice = Device;
    return NULL;
}

int main(void)
{
    RECONCILE_WORK_ITEM_CONTEXT Context = { &DeviceExtension, &DeviceInformation };

    DeviceExtension.DeviceObject = &DeviceObject;
    KeInitializeMutex(&DeviceExtension.DeviceLock, 0);
    KeInitializeSemaphore(&DeviceExtension.RemoteDatabaseLock, 1, 1);
    InitializeListHead(&DeviceExtension.DeviceListHead);

    DeviceInformation.DeviceExtension = &DeviceExtension;
    DeviceInformation.Migrated = 1;
    RtlInitUnicodeString(&DeviceInformation.DeviceName, VOLUME_NAME);
    InitializeListHead(&DeviceInformation.AssociatedDevicesHead);
    InsertTailList(&DeviceExtension.DeviceListHead, &DeviceInformation.DeviceListEntry);

    ReconcileThisDatabaseWithMasterWorker(&Context);

    HOST_CHECK(DatabaseOpens == 2);
    HOST_CHECK(WorkItems == 1);
    HOST_CHECK(WorkItemDevice == &DeviceObject);
    HOST_CHECK(DeviceExtension.DeviceLock.Header.SignalState == 1);
    HOST_CHECK(DeviceExtension.RemoteDatabaseLock.Header.SignalState == 1);

    return HOST_CHECK_DONE();
}
