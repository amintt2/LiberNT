/*
 * PROJECT:     LiberNT kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Shows what a driver finds in the system buffer of a buffered control request
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <kmt_test.h>
#include "IoBufferedControl.h"

static KMT_IRP_HANDLER TestControlIrpHandler;
static PDEVICE_OBJECT ControlDevice;

NTSTATUS
TestEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PCUNICODE_STRING RegistryPath,
    _Out_ PCWSTR *DeviceName,
    _Inout_ INT *Flags)
{
    UNICODE_STRING Name = RTL_CONSTANT_STRING(L"\\Device\\" IO_BUFFERED_DEVICE);
    NTSTATUS Status;

    PAGED_CODE();

    UNREFERENCED_PARAMETER(RegistryPath);
    UNREFERENCED_PARAMETER(Flags);

    *DeviceName = L"IoBufferedControl";

    Status = IoCreateDevice(DriverObject, 0, &Name, FILE_DEVICE_UNKNOWN, FILE_DEVICE_SECURE_OPEN, FALSE, &ControlDevice);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        return Status;
    ControlDevice->Flags &= ~DO_DEVICE_INITIALIZING;

    Status = KmtRegisterIrpHandler(IRP_MJ_DEVICE_CONTROL, ControlDevice, TestControlIrpHandler);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
    {
        IoDeleteDevice(ControlDevice);
        ControlDevice = NULL;
    }
    return Status;
}

VOID
TestUnload(
    _In_ PDRIVER_OBJECT DriverObject)
{
    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);

    if (ControlDevice != NULL)
    {
        KmtUnregisterIrpHandler(IRP_MJ_DEVICE_CONTROL, ControlDevice, TestControlIrpHandler);
        IoDeleteDevice(ControlDevice);
        ControlDevice = NULL;
    }
}

static
NTSTATUS
TestControlIrpHandler(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ PIRP Irp,
    _In_ PIO_STACK_LOCATION IoStackLocation)
{
    ULONG InputLength = IoStackLocation->Parameters.DeviceIoControl.InputBufferLength;
    ULONG OutputLength = IoStackLocation->Parameters.DeviceIoControl.OutputBufferLength;
    PUCHAR Buffer = Irp->AssociatedIrp.SystemBuffer;
    NTSTATUS Status = STATUS_SUCCESS;
    ULONG_PTR Information = 0;
    ULONG Index;

    UNREFERENCED_PARAMETER(DeviceObject);

    switch (IoStackLocation->Parameters.DeviceIoControl.IoControlCode)
    {
        case IOCTL_IO_BUFFERED_ECHO:
            Information = OutputLength;
            break;

        case IOCTL_IO_BUFFERED_ZERO:
            for (Index = 0; Index < max(InputLength, OutputLength); Index++)
            {
                if (Buffer[Index] != 0)
                    Status = STATUS_DATA_ERROR;
            }
            break;

        default:
            Status = STATUS_INVALID_DEVICE_REQUEST;
            break;
    }

    Irp->IoStatus.Status = Status;
    Irp->IoStatus.Information = Information;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return Status;
}
