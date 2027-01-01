/*
 * PROJECT:     LiberNT Ancillary Function Driver
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Accept only names of transports for a new socket
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "afd.h"
#include "endpoint.h"

#include <ntstrsafe.h>

static const UNICODE_STRING DevicePrefix = RTL_CONSTANT_STRING(L"\\Device\\");

static const UNICODE_STRING OwnTransports[] =
{
    RTL_CONSTANT_STRING(L"Tcp"),
    RTL_CONSTANT_STRING(L"Udp"),
    RTL_CONSTANT_STRING(L"Tcp6"),
    RTL_CONSTANT_STRING(L"Udp6"),
    RTL_CONSTANT_STRING(L"RawIp"),
    RTL_CONSTANT_STRING(L"RawIp6"),
    RTL_CONSTANT_STRING(L"Afunix"),
    RTL_CONSTANT_STRING(L"BthTdi"),
};

static NTSTATUS
AfdCheckTransportDriver(PDRIVER_OBJECT DriverObject)
{
    static const UNICODE_STRING Tcpip = RTL_CONSTANT_STRING(L"Tcpip");
    PUNICODE_STRING Service = &DriverObject->DriverExtension->ServiceKeyName;
    WCHAR Path[128];

    /* Its other devices configure the network, and a socket needs none of them */
    if (RtlEqualUnicodeString(Service, &Tcpip, TRUE))
        return STATUS_NO_SUCH_DEVICE;

    /* A transport with a Winsock helper has this key, and only administrators can add it */
    if (Service->Length == 0 ||
        !NT_SUCCESS(RtlStringCchPrintfW(Path, RTL_NUMBER_OF(Path), L"%wZ\\Parameters\\Winsock", Service)) ||
        !NT_SUCCESS(RtlCheckRegistryKey(RTL_REGISTRY_SERVICES, Path)))
    {
        return STATUS_NO_SUCH_DEVICE;
    }

    return STATUS_SUCCESS;
}

static NTSTATUS
AfdCheckTransportAccess(PDEVICE_OBJECT DeviceObject)
{
    ACCESS_MASK Desired = GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE;
    PSECURITY_DESCRIPTOR Descriptor;
    SECURITY_SUBJECT_CONTEXT Subject;
    ACCESS_MASK Granted;
    BOOLEAN Allocated;
    NTSTATUS Status;

    Status = ObGetObjectSecurity(DeviceObject, &Descriptor, &Allocated);
    if (!NT_SUCCESS(Status))
        return Status;

    /* The driver opens the transport with these rights for the caller */
    RtlMapGenericMask(&Desired, IoGetFileObjectGenericMapping());
    SeCaptureSubjectContext(&Subject);
    if (SeAccessCheck(Descriptor, &Subject, FALSE, Desired, 0, NULL, IoGetFileObjectGenericMapping(), UserMode,
                      &Granted, &Status))
    {
        Status = STATUS_SUCCESS;
    }
    SeReleaseSubjectContext(&Subject);
    ObReleaseObjectSecurity(Descriptor, Allocated);
    return Status;
}

/* The second look, at the device that answered. Afunix has the type of a transport, the others that of a network */
BOOLEAN
AfdIsTransportFile(PFILE_OBJECT FileObject)
{
    const DEVICE_TYPE Type = FileObject->DeviceObject->DeviceType;

    return Type == FILE_DEVICE_NETWORK || Type == FILE_DEVICE_TRANSPORT;
}

NTSTATUS
AfdCheckTransportName(PCUNICODE_STRING Name)
{
    OBJECT_ATTRIBUTES Attributes;
    UNICODE_STRING Device;
    IO_STATUS_BLOCK IoStatus;
    PFILE_OBJECT FileObject;
    NTSTATUS Status;
    HANDLE Handle;
    USHORT i;

    PAGED_CODE();

    if (!RtlPrefixUnicodeString(&DevicePrefix, Name, TRUE))
        return STATUS_NO_SUCH_DEVICE;

    Device.Buffer = Name->Buffer + DevicePrefix.Length / sizeof(WCHAR);
    Device.Length = Name->Length - DevicePrefix.Length;
    for (i = 0; i < Device.Length / sizeof(WCHAR); i++)
    {
        if (Device.Buffer[i] == OBJ_NAME_PATH_SEPARATOR)
            break;
    }
    Device.Length = Device.MaximumLength = i * sizeof(WCHAR);
    if (Device.Length == 0)
        return STATUS_NO_SUCH_DEVICE;

    for (i = 0; i < RTL_NUMBER_OF(OwnTransports); i++)
    {
        if (RtlEqualUnicodeString(&Device, &OwnTransports[i], TRUE))
            return STATUS_SUCCESS;
    }

    /* Without the rest of the name and with this access only, the open stays away from a file system */
    Device.Buffer = Name->Buffer;
    Device.Length = Device.MaximumLength = Device.Length + DevicePrefix.Length;
    InitializeObjectAttributes(&Attributes, &Device,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE | OBJ_FORCE_ACCESS_CHECK, NULL, NULL);
    Status = IoCreateFile(&Handle, FILE_READ_ATTRIBUTES, &Attributes, &IoStatus, NULL, 0,
                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_OPEN, 0, NULL, 0,
                          CreateFileTypeNone, NULL, IO_NO_PARAMETER_CHECKING | IO_FORCE_ACCESS_CHECK);
    if (!NT_SUCCESS(Status))
        return Status;

    Status = ObReferenceObjectByHandle(Handle, 0, *IoFileObjectType, KernelMode, (PVOID *)&FileObject, NULL);
    if (NT_SUCCESS(Status))
    {
        Status = AfdCheckTransportDriver(FileObject->DeviceObject->DriverObject);
        if (NT_SUCCESS(Status) && !AfdIsTransportFile(FileObject))
            Status = STATUS_NO_SUCH_DEVICE;
        if (NT_SUCCESS(Status))
            Status = AfdCheckTransportAccess(FileObject->DeviceObject);
        ObDereferenceObject(FileObject);
    }
    ZwClose(Handle);
    return Status;
}
