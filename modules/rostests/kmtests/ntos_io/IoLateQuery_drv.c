/*
 * PROJECT:     LiberNT kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Driver that holds a query or set request until its test lets it go
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <kmt_test.h>

#include "IoLateQuery.h"

static KMT_IRP_HANDLER HoldRequest;
static KMT_MESSAGE_HANDLER ControlRequest;

static KEVENT Arrived;
static PIRP Held;

static
NTSTATUS
HoldRequest(
    IN PDEVICE_OBJECT DeviceObject,
    IN PIRP Irp,
    IN PIO_STACK_LOCATION IoStackLocation)
{
    UNREFERENCED_PARAMETER(DeviceObject);
    UNREFERENCED_PARAMETER(IoStackLocation);

    IoMarkIrpPending(Irp);
    if (InterlockedCompareExchangePointer((PVOID *)&Held, Irp, NULL) != NULL)
    {
        Irp->IoStatus.Status = STATUS_DEVICE_BUSY;
        Irp->IoStatus.Information = 0;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return STATUS_PENDING;
    }
    KeSetEvent(&Arrived, IO_NO_INCREMENT, FALSE);
    return STATUS_PENDING;
}

static
VOID
Release(
    _In_ NTSTATUS Status)
{
    PIRP Irp = InterlockedExchangePointer((PVOID *)&Held, NULL);
    PIO_STACK_LOCATION Stack;
    ULONG Length = 0;

    if (Irp == NULL)
        return;

    Stack = IoGetCurrentIrpStackLocation(Irp);
    if (NT_SUCCESS(Status))
    {
        if (Stack->MajorFunction == IRP_MJ_QUERY_INFORMATION)
            Length = Stack->Parameters.QueryFile.Length;
        else if (Stack->MajorFunction == IRP_MJ_QUERY_VOLUME_INFORMATION)
            Length = Stack->Parameters.QueryVolume.Length;
        RtlFillMemory(Irp->AssociatedIrp.SystemBuffer, Length, LATE_QUERY_FILL);
    }
    Irp->IoStatus.Status = Status;
    Irp->IoStatus.Information = Length;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
}

static
NTSTATUS
ControlRequest(
    IN PDEVICE_OBJECT DeviceObject,
    IN ULONG ControlCode,
    IN PVOID Buffer OPTIONAL,
    IN SIZE_T InLength,
    IN OUT PSIZE_T OutLength)
{
    LARGE_INTEGER Timeout;

    UNREFERENCED_PARAMETER(DeviceObject);
    UNREFERENCED_PARAMETER(Buffer);
    UNREFERENCED_PARAMETER(InLength);
    UNREFERENCED_PARAMETER(OutLength);

    switch (ControlCode)
    {
        case IOCTL_LATE_QUERY_WAIT:
            Timeout.QuadPart = -10 * 1000 * 1000 * 10LL;
            return KeWaitForSingleObject(&Arrived, Executive, KernelMode, FALSE, &Timeout) == STATUS_SUCCESS ?
                   STATUS_SUCCESS : STATUS_IO_TIMEOUT;

        case IOCTL_LATE_QUERY_SUCCEED:
            Release(STATUS_SUCCESS);
            return STATUS_SUCCESS;

        case IOCTL_LATE_QUERY_FAIL:
            Release(STATUS_OBJECT_NAME_NOT_FOUND);
            return STATUS_SUCCESS;
    }
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS
TestEntry(
    IN PDRIVER_OBJECT DriverObject,
    IN PCUNICODE_STRING RegistryPath,
    OUT PCWSTR *DeviceName,
    IN OUT INT *Flags)
{
    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
    UNREFERENCED_PARAMETER(RegistryPath);

    KeInitializeEvent(&Arrived, SynchronizationEvent, FALSE);
    *DeviceName = L"IoLateQuery";
    *Flags = TESTENTRY_NO_EXCLUSIVE_DEVICE | TESTENTRY_NO_READONLY_DEVICE;

    KmtRegisterIrpHandler(IRP_MJ_QUERY_INFORMATION, NULL, HoldRequest);
    KmtRegisterIrpHandler(IRP_MJ_SET_INFORMATION, NULL, HoldRequest);
    KmtRegisterIrpHandler(IRP_MJ_QUERY_VOLUME_INFORMATION, NULL, HoldRequest);
    KmtRegisterIrpHandler(IRP_MJ_SET_VOLUME_INFORMATION, NULL, HoldRequest);
    KmtRegisterMessageHandler(0, NULL, ControlRequest);
    return STATUS_SUCCESS;
}

VOID
TestUnload(
    IN PDRIVER_OBJECT DriverObject)
{
    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
}
